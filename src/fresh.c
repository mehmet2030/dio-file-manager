#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "fresh.h"
#include "fs.h"

/* ---- records: one per new file, in a hash table by path ---- */

enum { RF_PENDING = 1, RF_DEAD = 2, RF_NEW = 4 };   /* RF_NEW: not stat'd yet, so not in a group; RF_PENDING: to be stat'd (again) */
typedef struct rec { char *path; uint64_t size, t, id; uint32_t flen, hnext; uint8_t flags; } rec;   /* flen: bytes of the folder part; hnext: chain, index + 1; id: the file's creation and write times at the last stat, to know it is still the file that was tracked */

enum { MAX_REC = 60000, HASH_N = 1 << 17, SETTLE_QUIET_MS = 300, SETTLE_MAX_MS = 2000, BURST_GAP_S = 600, MERGE_GAP_S = 30, MAX_GROUPS_MERGE = 4000, SETTLE_BATCH = 2048 };
#define FT_SEC 10000000ULL
#define KEEP_FT (24ULL * 3600 * FT_SEC)
#define YOUNG_FT ((uint64_t)BURST_GAP_S * FT_SEC)   /* an arriving file counts as new only when it was created within this long */

static CRITICAL_SECTION lk;
static bool lk_ready;
static rec *R;
static uint32_t Rn, Rcap, Rdead, Rlive, g_epoch;   /* g_epoch: counts compactions, which move the records */
static uint32_t *bucket;
static uint32_t *pend; static uint32_t pend_n, pend_cap;
static volatile LONG g_version, g_total, g_missed, g_running, g_refresh;
static wchar_t g_profile[260];

static uint64_t now_ft(void) { FILETIME f; GetSystemTimeAsFileTime(&f); return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }

static uint32_t hash_of(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u; return h & (HASH_N - 1); }

static int find_rec(const char *path) {
    for (uint32_t i = bucket[hash_of(path)]; i; i = R[i - 1].hnext) if (!strcmp(R[i - 1].path, path)) return (int)(i - 1);
    return -1;
}

static void push_pend(uint32_t i) {
    if (pend_n == pend_cap) { pend_cap = pend_cap ? pend_cap * 2 : 1024; pend = realloc(pend, pend_cap * sizeof *pend); }
    pend[pend_n++] = i;
}

/* lock held. A file arrived (or came back): a new record, pending until its stat. */
static void rec_add(const char *path, uint64_t t, uint64_t size, bool pending) {
    int f = find_rec(path);
    if (f >= 0) {
        rec *r = &R[f];
        if (r->flags & RF_DEAD) { r->flags = pending ? RF_NEW : 0; Rdead--; Rlive++; }
        r->t = t; r->size = size;
        if (pending && !(r->flags & RF_PENDING)) { r->flags |= RF_PENDING; push_pend((uint32_t)f); }
        return;
    }
    if (Rlive >= MAX_REC) { InterlockedExchange(&g_missed, 1); return; }
    if (Rn == Rcap) { Rcap = Rcap ? Rcap * 2 : 4096; R = realloc(R, Rcap * sizeof *R); }
    char *p = _strdup(path);
    if (!p) return;
    rec *r = &R[Rn];
    r->path = p; r->size = size; r->t = t; r->id = 0; r->flags = pending ? (RF_PENDING | RF_NEW) : 0;
    const char *sl = strrchr(p, '\\');
    r->flen = sl ? (uint32_t)(sl - p) : 0;
    uint32_t h = hash_of(p);
    r->hnext = bucket[h]; bucket[h] = ++Rn;
    Rlive++;
    if (pending) push_pend(Rn - 1);
}

static void rec_kill(int i) {
    if (i < 0 || (R[i].flags & RF_DEAD)) return;
    R[i].flags = RF_DEAD; Rdead++; Rlive--;
}

/* lock held: drop the dead records' memory and the table's chains. */
static void compact(void) {
    uint32_t w = 0;
    memset(bucket, 0, HASH_N * sizeof *bucket);
    pend_n = 0;
    for (uint32_t i = 0; i < Rn; i++) {
        if (R[i].flags & RF_DEAD) { free(R[i].path); continue; }
        R[w] = R[i];
        uint32_t h = hash_of(R[w].path);
        R[w].hnext = bucket[h]; bucket[h] = w + 1;
        if (R[w].flags & RF_PENDING) push_pend(w);
        w++;
    }
    Rn = w; Rdead = 0; g_epoch++;
}

/* ---- noise ---- */

static bool seg_is(const wchar_t *s, size_t n, const wchar_t *lit) { if (wcslen(lit) != n) return false;
    for (size_t i = 0; i < n; i++) { wchar_t a = s[i], b = lit[i]; if (a >= L'A' && a <= L'Z') a += 32; if (b >= L'A' && b <= L'Z') b += 32; if (a != b) return false; }
    return true; }

static wchar_t g_temp[2][MAX_PATH];   /* the user's %TEMP% and %TMP% (long form): the system's own scratch space, not a project's tmp folder */
static bool g_temp_ready;
static wchar_t g_test_root[1040];   /* an explicit test watch is its own sandbox, regardless of its ancestors */

enum { NOISE_ANY, NOISE_ROOT };
/* The one place to change Just Made's excluded folder names and their scope. */
static const struct { const wchar_t *name; int scope; } fresh_excluded_folders[] = {
    { L"Windows", NOISE_ROOT }, { L"Program Files", NOISE_ROOT }, { L"Program Files (x86)", NOISE_ROOT },
    { L"ProgramData", NOISE_ROOT }, { L"Recovery", NOISE_ROOT }, { L"$WinREAgent", NOISE_ROOT },
    { L"AppData", NOISE_ANY }, { L"$Recycle.Bin", NOISE_ANY }, { L"System Volume Information", NOISE_ANY },
    { L".git", NOISE_ANY }
};

static void load_temp(void) {
    static const wchar_t *const names[2] = { L"TEMP", L"TMP" };
    for (int i = 0; i < 2; i++) {
        wchar_t raw[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(names[i], raw, MAX_PATH);
        g_temp[i][0] = 0;
        if (!n || n >= MAX_PATH) continue;
        DWORD m = GetLongPathNameW(raw, g_temp[i], MAX_PATH);
        if (!m || m >= MAX_PATH) wcscpy_s(g_temp[i], MAX_PATH, raw);
        size_t l = wcslen(g_temp[i]);
        while (l > 3 && g_temp[i][l - 1] == L'\\') g_temp[i][--l] = 0;
    }
    g_temp_ready = true;
}

static bool under_temp(const wchar_t *p) {
    if (!g_temp_ready) load_temp();
    size_t plen = wcslen(p);
    for (int i = 0; i < 2; i++) {
        size_t l = wcslen(g_temp[i]);
        if (l > 3 && plen >= l && CompareStringOrdinal(p, (int)l, g_temp[i], (int)l, TRUE) == CSTR_EQUAL && (!p[l] || p[l] == L'\\')) return true;
    }
    return false;
}

bool fresh_path_excluded(const wchar_t *p) {
    if (!wcsncmp(p, L"\\\\?\\", 4)) p += 4;
    if (under_temp(p)) return true;
    size_t test_len = wcslen(g_test_root);
    if (test_len && wcslen(p) >= test_len && CompareStringOrdinal(p, (int)test_len, g_test_root, (int)test_len, TRUE) == CSTR_EQUAL && (!p[test_len] || p[test_len] == L'\\')) p += test_len;
    if (p[0] && p[1] == L':') p += 2;
    int depth = 0, users_at = -10;
    while (*p) {
        while (*p == L'\\') p++;
        if (!*p) break;
        const wchar_t *e = p;
        while (*e && *e != L'\\') e++;
        size_t n = (size_t)(e - p);
        depth++;
        if (seg_is(p, n, L"Users")) users_at = depth;
        if (depth == users_at + 2 && p[0] == L'.') return true;   /* Users, a profile, then a dot folder: the tools' own settings */
        for (size_t i = 0; i < sizeof fresh_excluded_folders / sizeof *fresh_excluded_folders; i++) {
            if (!seg_is(p, n, fresh_excluded_folders[i].name)) continue;
            int scope = fresh_excluded_folders[i].scope;
            if (scope == NOISE_ANY || (scope == NOISE_ROOT && depth == 1)) return true;
        }
        if (!*e && n > 17 && wcsstr(p, L".dfm-copy-")) return true;   /* this program's own copy temp file */
        p = e;
    }
    return false;
}

/* ---- groups ---- */

typedef struct grp { const char *folder; uint32_t flen; uint64_t start, end, bytes; uint32_t count; uint32_t *mem; uint32_t mn, mcap; } grp;

static int ci_cmp(const char *a, uint32_t al, const char *b, uint32_t bl) {
    if (al == bl && !memcmp(a, b, al)) return 0;
    uint32_t n = al < bl ? al : bl;
    for (uint32_t i = 0; i < n; i++) {
        int x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return x < y ? -1 : 1;
    }
    return al == bl ? 0 : al < bl ? -1 : 1;
}

static int cmp_rec(const void *pa, const void *pb) {
    const rec *a = &R[*(const uint32_t *)pa], *b = &R[*(const uint32_t *)pb];
    int c = ci_cmp(a->path, a->flen, b->path, b->flen);
    if (c) return c;
    return a->t < b->t ? -1 : a->t > b->t;
}

static bool gadd_mem(grp *g, uint32_t idx) {
    if (g->mn == g->mcap) {
        uint32_t cap = g->mcap ? g->mcap * 2 : 16;
        uint32_t *p = realloc(g->mem, cap * sizeof *p);
        if (!p) return false;
        g->mem = p; g->mcap = cap;
    }
    g->mem[g->mn++] = idx;
    return true;
}

static bool gmerge(grp *into, grp *from, bool mem) {
    if (mem) for (uint32_t i = 0; i < from->mn; i++) if (!gadd_mem(into, from->mem[i])) return false;
    if (from->start < into->start) into->start = from->start;
    if (from->end > into->end) into->end = from->end;
    into->bytes += from->bytes; into->count += from->count;
    free(from->mem); from->mem = NULL; from->mn = from->mcap = from->count = 0;
    return true;
}

static uint32_t parent_len(const char *f, uint32_t fl) {   /* the length of the folder above, 0 at a drive's top */
    while (fl > 0 && f[fl - 1] != '\\') fl--;
    if (fl > 0) fl--;
    return fl > 2 ? fl : 0;   /* "E:" has no parent group */
}

static bool is_profile(const char *f, uint32_t fl) {
    char u[260];
    if (!g_profile[0]) return false;
    int n = fs_w_to_u8(g_profile, u, sizeof u);
    (void)n;
    return (uint32_t)strlen(u) == fl && ci_cmp(f, fl, u, fl) == 0;
}

typedef struct sibling_key { const grp *g; uint32_t pl; } sibling_key;
static grp *cmp_base;
static int cmp_sib(const void *pa, const void *pb) {
    const grp *a = &cmp_base[*(const uint32_t *)pa], *b = &cmp_base[*(const uint32_t *)pb];
    uint32_t pa_l = parent_len(a->folder, a->flen), pb_l = parent_len(b->folder, b->flen);
    int c = ci_cmp(a->folder, pa_l, b->folder, pb_l);
    if (c) return c;
    return a->start < b->start ? -1 : a->start > b->start;
}

static int cmp_start_desc(const void *pa, const void *pb) {
    const grp *a = pa, *b = pb;
    return a->start < b->start ? 1 : a->start > b->start ? -1 : 0;
}

/* lock held. Builds the groups of all settled records; `mem` also keeps each group's record indices. Returns a malloc'd array. */
static grp *build_groups(int *out_n, bool mem, uint32_t **order_out) {
    uint32_t *ord = malloc((Rlive + 1) * sizeof *ord), n = 0;
    *out_n = 0;
    if (!ord) return NULL;
    for (uint32_t i = 0; i < Rn; i++) if (!(R[i].flags & (RF_DEAD | RF_NEW))) ord[n++] = i;
    qsort(ord, n, sizeof *ord, cmp_rec);
    grp *g = calloc(n + 1, sizeof *g);
    int gn = 0;
    if (!g) { free(ord); return NULL; }
    for (uint32_t i = 0; i < n; i++) {
        rec *r = &R[ord[i]];
        grp *c = gn ? &g[gn - 1] : NULL;
        if (!c || c->flen != r->flen || ci_cmp(c->folder, c->flen, r->path, r->flen) ||
            r->t > c->end + (uint64_t)BURST_GAP_S * FT_SEC) {
            c = &g[gn++];
            c->folder = r->path; c->flen = r->flen; c->start = c->end = r->t;
        }
        if (r->t > c->end) c->end = r->t;
        c->count++; c->bytes += r->size;
        if (mem && !gadd_mem(c, ord[i])) goto fail;
    }
    /* siblings that filled at the same time become one group in their parent folder (repeated, so it climbs) */
    for (int pass = 0; pass < 12 && gn > 1 && gn <= MAX_GROUPS_MERGE; pass++) {
        bool changed = false;
        uint32_t *idx = malloc((size_t)gn * sizeof *idx);
        if (!idx) goto fail;
        for (int i = 0; i < gn; i++) idx[i] = (uint32_t)i;
        cmp_base = g;
        qsort(idx, (size_t)gn, sizeof *idx, cmp_sib);
        for (int i = 0; i < gn;) {
            grp *a = &g[idx[i]];
            if (!a->count) { i++; continue; }   /* a parent may already have absorbed this indexed group */
            uint32_t pl = parent_len(a->folder, a->flen);
            int j = i;
            while (j < gn && parent_len(g[idx[j]].folder, g[idx[j]].flen) == pl && ci_cmp(g[idx[j]].folder, pl, a->folder, pl) == 0) j++;
            if (pl && j - i >= 2 && !is_profile(a->folder, pl)) {
                /* inside [i, j): chain the ones whose times meet; a chain of two or more becomes the parent's group */
                int k = i;
                while (k < j) {
                    grp *base = &g[idx[k]];
                    if (!base->count) { k++; continue; }
                    uint64_t end = base->end;
                    int m = k + 1, live = 1;
                    while (m < j) {
                        grp *o = &g[idx[m]];
                        if (o->count) {
                            if (o->start > end + (uint64_t)MERGE_GAP_S * FT_SEC) break;
                            if (o->end > end) end = o->end;
                            live++;
                        }
                        m++;
                    }
                    if (live >= 2) {
                        base->flen = pl;   /* the parent folder (same string, shorter) */
                        for (int q = k + 1; q < m; q++) if (g[idx[q]].count && !gmerge(base, &g[idx[q]], mem)) { free(idx); goto fail; }
                        for (int q = 0; q < gn; q++) {   /* the parent's own group, when its times meet */
                            grp *o = &g[q];
                            if (o != base && o->count && o->flen >= pl && (o->flen == pl || o->folder[pl] == '\\') && ci_cmp(o->folder, pl, base->folder, pl) == 0 &&
                                o->start <= base->end + (uint64_t)MERGE_GAP_S * FT_SEC && base->start <= o->end + (uint64_t)MERGE_GAP_S * FT_SEC) {
                                if (!gmerge(base, o, mem)) { free(idx); goto fail; }
                            }
                        }
                        changed = true;
                    }
                    k = m;
                }
            }
            i = j;
        }
        free(idx);
        /* a group inside another group's folder, filled at the same time (an unzipped folder with a subfolder), joins that group; the nearest one wins */
        for (int q = 0; q < gn; q++) {
            grp *o = &g[q];
            if (!o->count) continue;
            grp *best = NULL;
            for (int a = 0; a < gn; a++) {
                grp *c = &g[a];
                if (a == q || !c->count || c->flen >= o->flen || c->flen <= 2 || o->folder[c->flen] != '\\' || (best && c->flen <= best->flen)) continue;
                if (o->start > c->end + (uint64_t)MERGE_GAP_S * FT_SEC || c->start > o->end + (uint64_t)MERGE_GAP_S * FT_SEC) continue;
                if (ci_cmp(c->folder, c->flen, o->folder, c->flen) || is_profile(c->folder, c->flen)) continue;
                best = c;
            }
            if (best) { if (!gmerge(best, o, mem)) goto fail; changed = true; }
        }
        int w = 0;
        for (int i = 0; i < gn; i++) if (g[i].count) { if (w != i) g[w] = g[i]; w++; } else free(g[i].mem);
        gn = w;
        if (!changed) break;
    }
    qsort(g, (size_t)gn, sizeof *g, cmp_start_desc);
    *out_n = gn;
    if (order_out) *order_out = ord; else free(ord);
    return g;
fail:
    for (int i = 0; i < gn; i++) free(g[i].mem);
    free(g); free(ord);
    return NULL;
}

static void free_groups(grp *g, int n) { for (int i = 0; i < n; i++) free(g[i].mem); free(g); }

/* ---- the worker ---- */

typedef struct watch {
    OVERLAPPED ov;
    HANDLE h;
    wchar_t root[1040];
    bool recursive, top, dirs_only, split, retiring;
    DWORD size;
    BYTE *buf;
} watch;
static watch **W; static int Wn, Wcap;
static HANDLE iocp, thread;
static void (*notify_cb)(void);
static HWND g_hwnd;
static DWORD last_notify;

enum { BUSY_EVENTS = 128, BUSY_WINDOW_MS = 10000, BUSY_RETRY_MS = 90 * 60000 };
typedef struct traffic {
    struct traffic *next;
    wchar_t *root;
    ULONGLONG since, due;
    unsigned count;
    bool paused, probing;
} traffic;
static traffic *traffic_head;
static DWORD busy_retry = BUSY_RETRY_MS, busy_probe = BUSY_WINDOW_MS;
static bool seeding = true;
static unsigned probe_limit(void) { return (unsigned)(((uint64_t)BUSY_EVENTS * busy_probe + BUSY_WINDOW_MS - 1) / BUSY_WINDOW_MS); }

static bool under_dir(const wchar_t *path, const wchar_t *dir) {
    size_t n = wcslen(dir), m = wcslen(path);
    return m >= n && !_wcsnicmp(path, dir, n) && (!path[n] || path[n] == L'\\');
}

static traffic *paused_at(const wchar_t *path) {
    for (traffic *t = traffic_head; t; t = t->next) if (t->paused && under_dir(path, t->root)) return t;
    return NULL;
}

static traffic *new_traffic(const wchar_t *dir) {
    traffic *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->root = _wcsdup(dir);
    if (!t->root) { free(t); return NULL; }
    t->since = GetTickCount64(); t->next = traffic_head; traffic_head = t;
    return t;
}

static void pause_traffic(traffic *t) {
    t->paused = true; t->probing = false; t->count = 0;
    t->due = GetTickCount64() + busy_retry;
}

/* Only startup guesses: every seeded folder goes through the same activity probe. */
static bool seed_dir(const wchar_t *dir) {
    static const wchar_t *const names[] = { L".agent-work", L"node_modules", L".cache", L"__pycache__", L"_cacache",
        L"CMakeFiles", L".gradle", L".next", L".nuxt", L"build", L"out", L"obj", L"bin", L"target", L"dist" };
    const wchar_t *name = wcsrchr(dir, L'\\'); name = name ? name + 1 : dir;
    for (size_t i = 0; seeding && i < sizeof names / sizeof *names; i++) if (!_wcsicmp(name, names[i])) {
        traffic *t = new_traffic(dir);
        if (t) { pause_traffic(t); return true; }
    }
    return false;
}

/* Bound transient counters; quiet ones expire as events arrive. Paused folders keep only their retry state. */
static bool busy_event(const wchar_t *path) {
    wchar_t dir[1100]; wcscpy_s(dir, 1100, path);
    wchar_t *end = wcsrchr(dir, L'\\'); if (!end || end - dir <= 2) return false;
    *end = 0;
    ULONGLONG now = GetTickCount64(); traffic *hit = NULL; unsigned active = 0;
    for (traffic **p = &traffic_head; *p;) {
        traffic *t = *p;
        if (!t->paused && now - t->since >= BUSY_WINDOW_MS) { *p = t->next; free(t->root); free(t); continue; }
        if (!t->paused) active++;
        if (!_wcsicmp(dir, t->root)) hit = t;
        p = &t->next;
    }
    if (!hit && active < 128) hit = new_traffic(dir);
    if (!hit || hit->paused) return false;
    if (++hit->count < BUSY_EVENTS) return false;
    pause_traffic(hit);
    return true;
}

static bool watched(const wchar_t *dir) {
    for (int i = 0; i < Wn; i++) if (W[i]->h && !W[i]->retiring && !_wcsicmp(W[i]->root, dir)) return true;
    return false;
}

static void arm(watch *w) {
    memset(&w->ov, 0, sizeof w->ov);
    if (!ReadDirectoryChangesW(w->h, w->buf, w->size, w->recursive,
                               FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME,   /* names only: size and write events of a busy build would flood the buffer */
                               NULL, &w->ov, NULL)) {
        CloseHandle(w->h); w->h = NULL;
    }
}

static void scan_new(const wchar_t *dir, int *budget, uint64_t now);

static bool attach(const wchar_t *dir, bool recursive, bool top, bool dirs_only) {
    if (watched(dir)) return false;
    wchar_t at[1040];   /* "E:" names the drive's current folder: open "E:\" */
    wcsncpy_s(at, 1040, dir, _TRUNCATE);
    if (wcslen(at) == 2 && at[1] == L':') wcscat_s(at, 1040, L"\\");
    HANDLE h = CreateFileW(at, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    watch *w = calloc(1, sizeof *w);
    if (!w) { CloseHandle(h); return false; }
    w->h = h; w->recursive = recursive; w->top = top; w->dirs_only = dirs_only;
    w->size = recursive ? 262144 : 16384;
    w->buf = _aligned_malloc(w->size, 8);
    wcsncpy_s(w->root, 1040, dir, _TRUNCATE);
    size_t l = wcslen(w->root);
    while (l > 3 && w->root[l - 1] == L'\\') w->root[--l] = 0;
    if (!w->buf || !CreateIoCompletionPort(h, iocp, (ULONG_PTR)w, 0)) { CloseHandle(h); free(w); return false; }
    if (Wn == Wcap) { Wcap = Wcap ? Wcap * 2 : 64; W = realloc(W, (size_t)Wcap * sizeof *W); }
    int slot = 0;
    while (slot < Wn && W[slot]->h) slot++;
    if (slot < Wn) { free(W[slot]); W[slot] = w; }
    else W[Wn++] = w;
    arm(w);
    return w->h != NULL;
}

static bool is_plain_dir(const WIN32_FIND_DATAW *f) {
    return (f->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(f->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           wcscmp(f->cFileName, L".") && wcscmp(f->cFileName, L"..");
}

static bool excluded_dir(const wchar_t *dir) {
    wchar_t p[1100];
    if (wcslen(dir) + 2 >= 1100) return true;
    swprintf(p, 1100, L"%ls\\", dir);   /* a folder named build, not a file named build */
    return fresh_path_excluded(p) || paused_at(dir) || seed_dir(dir);
}

typedef struct watch_plan { struct watch_plan *next; wchar_t root[1040]; bool recursive; } watch_plan;

static void free_plan(watch_plan *p) { while (p) { watch_plan *next = p->next; free(p); p = next; } }

/* Collapse a subtree only when it contains no excluded folder. Otherwise its parent watches names at one level only. */
static watch_plan *make_plan(const wchar_t *dir, bool *pruned) {
    if (excluded_dir(dir)) { *pruned = paused_at(dir) != NULL; return NULL; }
    watch_plan *p = calloc(1, sizeof *p), *tail = p;
    if (!p || wcslen(dir) >= 1040) { free(p); *pruned = true; InterlockedExchange(&g_missed, 1); return NULL; }
    wcscpy_s(p->root, 1040, dir);
    if (!seeding) {
        bool below = false;
        for (traffic *t = traffic_head; t; t = t->next) if (t->paused && under_dir(t->root, dir)) { below = true; break; }
        if (!below) { p->recursive = true; *pruned = false; return p; }
    }
    bool skip = false;
    wchar_t pat[1100]; WIN32_FIND_DATAW f;
    swprintf(pat, 1100, L"%ls\\*", dir);
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, 0);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!is_plain_dir(&f)) continue;
            wchar_t child[1100]; swprintf(child, 1100, L"%ls\\%ls", dir, f.cFileName);
            bool child_skip = false;
            watch_plan *q = make_plan(child, &child_skip);
            skip |= child_skip;
            tail->next = q;
            while (tail->next) tail = tail->next;
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    p->recursive = !skip;
    if (!skip) { free_plan(p->next); p->next = NULL; }
    *pruned = skip;
    return p;
}

static void plan_recursive(const wchar_t *c, void *u) {
    (void)u;
    bool pruned = false;
    watch_plan *p = make_plan(c, &pruned);
    for (watch_plan *q = p; q; q = q->next) attach(q->root, q->recursive, !q->recursive, false);
    free_plan(p);
}

static void finish_watch(watch *w) {
    if (w->retiring) {
        CloseHandle(w->h); w->h = NULL; _aligned_free(w->buf); w->buf = NULL;
        return;
    }
    if (w->split) {
        /* This completion owns the old buffer; cover ordinary files before closing its recursive handle. */
        w->split = false; w->retiring = true; w->top = true;
        plan_recursive(w->root, NULL);
        CloseHandle(w->h); w->h = NULL; _aligned_free(w->buf); w->buf = NULL;
        return;
    }
    arm(w);
}

static void stop_subtree(const wchar_t *dir) {
    for (int i = 0; i < Wn; i++) if (W[i]->h && !W[i]->retiring && under_dir(W[i]->root, dir)) {
        W[i]->retiring = true;
        CancelIoEx(W[i]->h, &W[i]->ov);   /* its cancellation completion releases the buffer */
    }
}

static DWORD traffic_wait(void) {
    ULONGLONG now = GetTickCount64(), wait = INFINITE;
    for (traffic *t = traffic_head; t; t = t->next) if (t->paused && (t->due <= now || t->due - now < wait))
        wait = t->due > now ? t->due - now : 0;
    return (DWORD)wait;
}

static void recheck_traffic(void) {
    ULONGLONG now = GetTickCount64();
    for (traffic **p = &traffic_head; *p;) {
        traffic *t = *p;
        if (!t->paused || t->due > now) { p = &t->next; continue; }
        if (!t->probing) {
            if (attach(t->root, true, false, false)) { t->probing = true; t->count = 0; t->due = now + busy_probe; }
            else t->due = now + busy_retry;
        } else if (t->count >= probe_limit()) {
            stop_subtree(t->root); pause_traffic(t);
        } else {
            /* Discard the probe's pending buffer too, so files from the skipped interval never leak in. */
            stop_subtree(t->root);
            t->paused = false;
            plan_recursive(t->root, NULL);
            *p = t->next; free(t->root); free(t); continue;
        }
        p = &t->next;
    }
}

static void each_child_dir(const wchar_t *dir, void (*fn)(const wchar_t *child, void *u), void *u) {
    wchar_t pat[1100];
    swprintf(pat, 1100, L"%ls\\*", dir);
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!is_plain_dir(&f)) continue;
        wchar_t c[1100];
        swprintf(c, 1100, L"%ls\\%ls", dir, f.cFileName);
        if (!excluded_dir(c)) fn(c, u);
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

static void plan_profile(const wchar_t *u_dir, void *u) { (void)u; attach(u_dir, false, true, true); each_child_dir(u_dir, plan_recursive, NULL); }
static void count_dir(const wchar_t *c, void *u) { (void)c; ++*(int *)u; }

static void plan_drive(const wchar_t *root) {
    wchar_t r[8];
    swprintf(r, 8, L"%.2ls", root);   /* "E:" */
    int n = 0;
    each_child_dir(r, count_dir, &n);
    if (n > 150) { plan_recursive(r, NULL); return; }
    attach(r, false, true, false);
    wchar_t users[16];
    swprintf(users, 16, L"%ls\\Users", r);
    if (GetFileAttributesW(users) != INVALID_FILE_ATTRIBUTES) {
        attach(users, false, true, true);
        each_child_dir(users, plan_profile, NULL);
    }
    wchar_t pat[40]; WIN32_FIND_DATAW f;
    swprintf(pat, 40, L"%ls\\*", r);
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!is_plain_dir(&f)) continue;
        wchar_t c[1100];
        swprintf(c, 1100, L"%ls\\%ls", r, f.cFileName);
        if (excluded_dir(c) || !_wcsicmp(f.cFileName, L"Users")) continue;
        plan_recursive(c, NULL);
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

/* A folder that appeared where the handle is not recursive gets its own handle; what was written into it meanwhile is read once. */
static void scan_new(const wchar_t *dir, int *budget, uint64_t now) {
    wchar_t pat[1100];
    swprintf(pat, 1100, L"%ls\\*", dir);
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..") || *budget <= 0) continue;
        wchar_t c[1100];
        swprintf(c, 1100, L"%ls\\%ls", dir, f.cFileName);
        if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? excluded_dir(c) : fresh_path_excluded(c)) continue;
        --*budget;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (!(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) scan_new(c, budget, now); continue; }
        char u8[FS_PATH_MAX];
        if (fs_w_to_u8(c, u8, sizeof u8) > 0) rec_add(u8, now, 0, true);
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

static bool g_changed, owed;
static DWORD g_last_event;   /* tick of the last batch of events */
static DWORD last_build;
static volatile LONG g_open;   /* the Just Made list is on screen */
static int last_badge, shown_badge;   /* the badge number as last computed, and as the window was last woken for it (the window starts with none) */
static bool last_missed, shown_missed;

static bool on_event(watch *w, DWORD action, const wchar_t *name, size_t nlen, uint64_t now) {
    wchar_t full[1100];
    size_t rl = wcslen(w->root);
    if (rl + 1 + nlen >= 1090) return false;
    memcpy(full, w->root, rl * sizeof(wchar_t));
    full[rl] = L'\\';
    memcpy(full + rl + 1, name, nlen * sizeof(wchar_t));
    full[rl + 1 + nlen] = 0;
    traffic *paused = paused_at(full);
    if (paused) {
        if (w->recursive && !paused->probing) w->split = true;
        if (paused->probing) {
            paused->count++;
            if (paused->count >= probe_limit()) { stop_subtree(paused->root); pause_traffic(paused); }
        }
        return false;
    }
    if (w->retiring) return false;
    if (fresh_path_excluded(full)) {
        return false;
    }
    if (w->recursive && (action == FILE_ACTION_ADDED || action == FILE_ACTION_RENAMED_NEW_NAME) && excluded_dir(full) &&
        (GetFileAttributesW(full) & FILE_ATTRIBUTE_DIRECTORY)) { w->split = true; return false; }
    char u8[FS_PATH_MAX];
    if (action == FILE_ACTION_REMOVED || action == FILE_ACTION_RENAMED_OLD_NAME || action == FILE_ACTION_MODIFIED) {
        if (fs_w_to_u8(full, u8, sizeof u8) <= 0) return false;
        EnterCriticalSection(&lk);
        int i = find_rec(u8);
        if (i >= 0 && !(R[i].flags & RF_DEAD)) {
            if (action == FILE_ACTION_MODIFIED) { if (!(R[i].flags & RF_PENDING)) { R[i].flags |= RF_PENDING; push_pend((uint32_t)i); } }
            else { rec_kill(i); g_changed = true; }
        }
        LeaveCriticalSection(&lk);
        return i >= 0;
    }
    if (action != FILE_ACTION_ADDED && action != FILE_ACTION_RENAMED_NEW_NAME) return false;
    if (busy_event(full)) {
        traffic *t = paused_at(full);
        if (t) {
            for (int i = 0; i < Wn; i++) if (W[i] != w && W[i]->h && under_dir(W[i]->root, t->root)) {
                W[i]->retiring = true; CancelIoEx(W[i]->h, &W[i]->ov);
            }
        }
        if (w->recursive) w->split = true;
        else if (t && under_dir(w->root, t->root)) w->retiring = true;
        return false;
    }
    if (w->top) {   /* a new folder next to the ones that have a handle */
        DWORD a = GetFileAttributesW(full);
        if (w->dirs_only && (a == INVALID_FILE_ATTRIBUTES || (!(a & FILE_ATTRIBUTE_DIRECTORY) && (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))))) return false;   /* a profile's own top: its new folders and files count, not the system's hidden ones (ntuser.dat logs) */
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            if (!(a & FILE_ATTRIBUTE_REPARSE_POINT) && !excluded_dir(full)) {
                plan_recursive(full, NULL);
                int budget = 4000;
                EnterCriticalSection(&lk);
                scan_new(full, &budget, now);
                LeaveCriticalSection(&lk);
            }
            return true;
        }
    }
    if (fs_w_to_u8(full, u8, sizeof u8) <= 0) return false;
    EnterCriticalSection(&lk);
    rec_add(u8, now, 0, true);
    LeaveCriticalSection(&lk);
    return true;
}

/* Stat what is pending, in one call: a run of files from one folder is read with one directory listing (one open for the lot, not one per file),
 * a short run or a file the listing did not show gets its own stat. ok: 0 gone or not a file, 1 a file; then its size, creation time
 * and an id made of the creation and write times (a file that was replaced or written to since has another one). */
typedef struct nm { const wchar_t *w; uint32_t j; } nm;
static int cmp_nm(const void *a, const void *b) { return _wcsicmp(((const nm *)a)->w, ((const nm *)b)->w); }

typedef struct finfo { uint64_t size, ct, id; uint8_t ok; } finfo;
static uint64_t ft64(FILETIME f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }
static void finfo_set(finfo *o, DWORD attr, DWORD hi, DWORD lo, FILETIME created, FILETIME written, uint64_t fid) {
    o->ok = 0; o->size = 0; o->ct = 0; o->id = 0;
    if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return;
    o->ok = 1; o->size = ((uint64_t)hi << 32) | lo; o->ct = ft64(created);
    o->id = (o->ct ^ (ft64(written) * 0x9E3779B97F4A7C15ULL) ^ (fid * 0xC2B2AE3D27D4EB4FULL)) | 1;   /* the file id tells a replacement from the file even when its times and size were copied */
}

static void stat_one(const char *path, finfo *o) {
    wchar_t w[FS_WPATH_MAX];
    BY_HANDLE_FILE_INFORMATION d;
    memset(o, 0, sizeof *o);
    if (!fs_u8_to_w_long(path, w, FS_WPATH_MAX)) return;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    if (GetFileInformationByHandle(h, &d))
        finfo_set(o, d.dwFileAttributes, d.nFileSizeHigh, d.nFileSizeLow, d.ftCreationTime, d.ftLastWriteTime, ((uint64_t)d.nFileIndexHigh << 32) | d.nFileIndexLow);
    CloseHandle(h);
}

static size_t folder_len(const char *p) { const char *sl = strrchr(p, '\\'); return sl ? (size_t)(sl - p) : 0; }

static void stat_paths(const char **paths, uint32_t k, finfo *fi) {
    for (uint32_t j = 0; j < k;) {
        size_t fl = folder_len(paths[j]);
        uint32_t m = j + 1;
        while (m < k && folder_len(paths[m]) == fl && !memcmp(paths[m], paths[j], fl)) m++;
        uint32_t cnt = m - j;
        bool listed = false;
        if (cnt >= 4 && fl > 2 && fl < FS_PATH_MAX - 4) {
            nm *set = malloc(cnt * sizeof *set);
            wchar_t *wn = malloc((size_t)cnt * 260 * sizeof *wn);
            uint8_t *seen = calloc(cnt, 1);
            if (set && wn && seen) {
                char fb[FS_PATH_MAX]; wchar_t wf[FS_WPATH_MAX], pat[FS_WPATH_MAX + 4];
                memcpy(fb, paths[j], fl); fb[fl] = 0;
                uint32_t ns = 0;
                for (uint32_t q = 0; q < cnt; q++) {
                    wchar_t *dst = wn + (size_t)q * 260;
                    if (MultiByteToWideChar(CP_UTF8, 0, paths[j + q] + fl + 1, -1, dst, 260) > 0) { set[ns].w = dst; set[ns].j = j + q; ns++; }
                    memset(&fi[j + q], 0, sizeof fi[j + q]);
                }
                qsort(set, ns, sizeof *set, cmp_nm);
                if (fs_u8_to_w_long(fb, wf, FS_WPATH_MAX) > 0) {
                    (void)pat;
                    /* one handle on the folder and its listing with the file ids (FILE_ID_BOTH_DIR_INFO), in big reads */
                    HANDLE h = CreateFileW(wf, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
                    BYTE *lb = h != INVALID_HANDLE_VALUE ? malloc(65536) : NULL;
                    if (lb) {
                        listed = true;
                        FILE_INFO_BY_HANDLE_CLASS cls = FileIdBothDirectoryRestartInfo;
                        while (GetFileInformationByHandleEx(h, cls, lb, 65536)) {
                            cls = FileIdBothDirectoryInfo;
                            for (FILE_ID_BOTH_DIR_INFO *e = (FILE_ID_BOTH_DIR_INFO *)lb;;) {
                                wchar_t nb[260];
                                size_t nl = e->FileNameLength / sizeof(wchar_t);
                                if (nl < 260) {
                                    memcpy(nb, e->FileName, nl * sizeof(wchar_t)); nb[nl] = 0;
                                    nm key = { nb, 0 };
                                    nm *hit = bsearch(&key, set, ns, sizeof *set, cmp_nm);
                                    if (hit) {
                                        seen[hit->j - j] = 1;
                                        FILETIME c = { (DWORD)e->CreationTime.QuadPart, (DWORD)((uint64_t)e->CreationTime.QuadPart >> 32) };
                                        FILETIME wt = { (DWORD)e->LastWriteTime.QuadPart, (DWORD)((uint64_t)e->LastWriteTime.QuadPart >> 32) };
                                        finfo_set(&fi[hit->j], e->FileAttributes, (DWORD)((uint64_t)e->EndOfFile.QuadPart >> 32), (DWORD)e->EndOfFile.QuadPart, c, wt, (uint64_t)e->FileId.QuadPart);
                                    }
                                }
                                if (!e->NextEntryOffset) break;
                                e = (FILE_ID_BOTH_DIR_INFO *)((BYTE *)e + e->NextEntryOffset);
                            }
                        }
                    }
                    free(lb);
                    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
                }
                for (uint32_t q = 0; listed && q < cnt; q++) if (!seen[q]) stat_one(paths[j + q], &fi[j + q]);   /* not in the listing: gone, or named by another case */
            }
            free(set); free(wn); free(seen);
        }
        if (!listed) for (uint32_t q = j; q < m; q++) stat_one(paths[q], &fi[q]);
        j = m;
    }
}

/* lock held: a record a day old is gone. */
static bool expire(uint64_t now) {
    bool any = false;
    for (uint32_t i = 0; i < Rn; i++) if (!(R[i].flags & RF_DEAD) && R[i].t + KEEP_FT < now) { rec_kill((int)i); any = true; }
    return any;
}

/* ms until the oldest record turns a day old (at most an hour, so a clock change is caught), INFINITE with no records. */
static DWORD expiry_wait(void) {
    uint64_t oldest = ~0ULL, now = now_ft();
    EnterCriticalSection(&lk);
    for (uint32_t i = 0; i < Rn; i++) if (!(R[i].flags & RF_DEAD) && R[i].t < oldest) oldest = R[i].t;
    LeaveCriticalSection(&lk);
    if (oldest == ~0ULL) return INFINITE;
    uint64_t due = oldest + KEEP_FT, ms = due > now ? (due - now) / 10000 + 1000 : 1000;
    return ms > 3600000 ? 3600000 : (DWORD)ms;
}

/* Stat what is pending: a file that is gone or is a folder leaves; the rest gets its size. Up to a bounded number per call. */
static bool g_open_pass;   /* worker only: this settle is the one for a list that was just opened */
static bool settle(bool recheck) {
    bool more = false;
    uint64_t now = now_ft();
    uint32_t done = 0;
    EnterCriticalSection(&lk);
    /* the newest files may still be growing (no write events are watched): at each recheck wake, look at the last few hundred again, for two minutes.
     * Only while the list is on screen (a size is shown only there) and once when it opens (fresh_set_open): with the list closed the badge needs no size, and
     * a stat costs about 20 us, so a build's few hundred files would be read twice over for nobody. */
    for (uint32_t i = Rn, k = 0; recheck && g_open && i > 0 && k < (g_open_pass ? 2000u : 300u); i--) {
        rec *r = &R[i - 1];
        if (r->flags & RF_DEAD) continue;
        k++;
        if (!g_open_pass && r->t + 120ULL * FT_SEC < now) break;   /* the pass for a list that opens reads the newest 2,000 whatever their age: Delete skips a file whose size changed since it was shown */
        if (!(r->flags & RF_PENDING)) { r->flags |= RF_PENDING; push_pend(i - 1); }
    }
    LeaveCriticalSection(&lk);
    while (done < 20000) {
        uint32_t take[SETTLE_BATCH]; const char *paths[SETTLE_BATCH]; uint32_t k = 0;
        EnterCriticalSection(&lk);
        while (pend_n && k < SETTLE_BATCH) { uint32_t i = pend[--pend_n]; if (i < Rn && (R[i].flags & RF_PENDING) && !(R[i].flags & RF_DEAD)) { take[k++] = i; } }
        qsort(take, k, sizeof *take, cmp_rec);   /* interleaved folders still share one directory read */
        for (uint32_t j = 0; j < k; j++) paths[j] = R[take[j]].path;
        LeaveCriticalSection(&lk);
        if (!k) break;
        finfo fi[SETTLE_BATCH];
        stat_paths(paths, k, fi);
        EnterCriticalSection(&lk);
        for (uint32_t j = 0; j < k; j++) {
            rec *r = &R[take[j]];
            if (r->flags & RF_DEAD) continue;
            if (fi[j].ok && (r->flags & RF_NEW) && fi[j].ct + YOUNG_FT < now) { rec_kill((int)take[j]); g_changed = true; }   /* an old file that was moved in (it arrives as a rename or as an add) is not a new file */
            else if (fi[j].ok) { if ((r->flags & RF_NEW) || r->size != fi[j].size) g_changed = true; r->flags &= ~(RF_PENDING | RF_NEW); r->size = fi[j].size; r->id = fi[j].id; }
            else { rec_kill((int)take[j]); g_changed = true; }
        }
        LeaveCriticalSection(&lk);
        done += k;
    }
    EnterCriticalSection(&lk);
    more = pend_n > 0;
    if (expire(now)) g_changed = true;
    if (Rdead > 10000 && Rdead > Rlive) compact();
    DWORD tk = GetTickCount();
    bool rebuilt = g_changed && tk - last_build >= (Rlive > 300 ? 3000u : 1000u);   /* the group count for the badge: sorting every record, at most once a second (every 3 s with many records: a build of thousands of files) */
    if (rebuilt) {
        int gn = 0;
        grp *g = build_groups(&gn, false, NULL);
        free_groups(g, gn);
        InterlockedExchange(&g_total, gn);
        InterlockedIncrement(&g_version);
        last_build = tk;
        int badge = gn > 99 ? 99 : gn;   /* the window needs a wake-up only for what it shows: the open list, the badge, the missed note */
        last_badge = badge; last_missed = g_missed != 0;
        if (g_open || badge != shown_badge || last_missed != shown_missed) owed = true;   /* stays owed until the frame is sent: a frame drawn meanwhile may have shown the number that is gone now */
    }
    LeaveCriticalSection(&lk);
    if (rebuilt) g_changed = false;
    if (owed) {
        DWORD t = GetTickCount();
        bool now_ok = g_open ? t - last_notify >= 900 : (t - g_last_event >= 8000 || t - last_notify >= 120000);   /* each wake-up draws a frame (15 to 25 ms in the hidden-desktop checks): the open list follows within a second; the badge alone waits until nothing was written for 8 s (a build never lets it), at most 2 minutes */
        if (now_ok) { last_notify = t; owed = false; shown_badge = last_badge; shown_missed = last_missed; if (notify_cb) notify_cb(); }
    }
    return more || owed || g_changed;
}

/* With the list closed only the badge is owed, and it needs the files' folders and times, not an early look: settle later and in bigger batches (the stat of a folder's files is one listing). */
static DWORD quiet_ms(void) { return g_open ? SETTLE_QUIET_MS : 1000; }
static DWORD max_ms(void) { return g_open ? SETTLE_MAX_MS : 5000; }

static unsigned __stdcall worker(void *unused) {
    (void)unused;
    wchar_t drives[256];
    DWORD dl = GetLogicalDriveStringsW(255, drives);
    wchar_t only[1040];   /* the checks watch one sandbox only, so other programs writing on the drives cannot join their groups */
    DWORD on = GetEnvironmentVariableW(L"DFM_TEST_FRESH_ONLY", only, 1040);
    if (on && on < 1040) plan_recursive(only, NULL);
    else for (wchar_t *d = drives; dl && *d; d += wcslen(d) + 1) if (GetDriveTypeW(d) == DRIVE_FIXED) plan_drive(d);
    seeding = false;
    InterlockedExchange(&g_running, Wn > 0);
    last_notify = GetTickCount();   /* the badge's first frame waits for a pause like the others */
    DWORD first = 0, last = 0, recheck = 0;   /* recheck: the newest files may still be growing; look again after 1, 2, 4, 8, 16 s */
    bool dirty = false;
    for (;;) {
        DWORD wait = INFINITE;
        if (dirty) {
            DWORD t = GetTickCount();
            long q = (long)quiet_ms() - (long)(t - last), m = (long)max_ms() - (long)(t - first);
            wait = (DWORD)(q < m ? (q > 0 ? q : 0) : (m > 0 ? m : 0));
        }
        if (!dirty) wait = recheck && g_open ? recheck : expiry_wait();   /* idle: only the day-old expiry wakes the worker */
        recheck_traffic();
        DWORD tw = traffic_wait(); if (tw < wait) wait = tw;
        DWORD n = 0; ULONG_PTR key = 0; OVERLAPPED *ov = NULL;
        BOOL ok = GetQueuedCompletionStatus(iocp, &n, &key, &ov, wait);
        if (!ov) {   /* the wait ended with nothing: settle */
            if (key == 1) break;
            if (!ok && GetLastError() != WAIT_TIMEOUT) continue;
            bool was_dirty = dirty;
            if (key == 2) recheck = 1000;   /* the list was just opened: the sizes it is about to show are read again, whatever was pending */
            g_open_pass = key == 2;
            dirty = settle(key == 2 || !was_dirty);
            g_open_pass = false;
            if (!dirty && recheck) { recheck *= 2; if (recheck > 16000) recheck = 0; }
            first = last = GetTickCount();
            continue;
        }
        watch *w = (watch *)key;
        if (!w->h) continue;
        if (w->retiring) { finish_watch(w); continue; }
        if (!ok) { CloseHandle(w->h); w->h = NULL; continue; }   /* the folder went (deleted, drive gone): its handle ends */
        DWORD evn = 0; bool accepted = n == 0;
        if (n == 0) InterlockedExchange(&g_missed, 1);           /* the buffer overflowed: events were lost */
        else {
            uint64_t now = now_ft();
            BYTE *p = w->buf;
            for (;;) {
                FILE_NOTIFY_INFORMATION *fi = (FILE_NOTIFY_INFORMATION *)p;
                accepted |= on_event(w, fi->Action, fi->FileName, fi->FileNameLength / sizeof(wchar_t), now); evn++;
                if (!fi->NextEntryOffset) break;
                p += fi->NextEntryOffset;
            }
        }
        /* what changes meanwhile waits in the folder's own buffer: a busy writer then costs one wake-up and one re-arm per batch, not per file (measured: 60 ms of 155 ms for 2,000 files);
         * up to 255 name events (a build's compiler output) wait 200 ms, so its files come in tens, not one by one */
        Sleep(evn < 256 ? 200 : 20);
        finish_watch(w);
        if (!accepted) continue;   /* excluded batches never stat, regroup, recheck or wake the view */
        DWORD t = GetTickCount();
        if (!dirty) first = t;
        last = t; dirty = true; recheck = 1000; g_last_event = t;
        if (t - first >= max_ms()) { dirty = settle(true); first = last = GetTickCount(); }   /* events that keep arriving never let the wait time out: settle at the deadline all the same */
    }
    return 0;
}

void fresh_start(void *hwnd, void (*notify)(void)) {
    if (!lk_ready) { InitializeCriticalSection(&lk); lk_ready = true; }
    if (thread) return;
    load_temp();
    DWORD tn = GetEnvironmentVariableW(L"DFM_TEST_FRESH_ONLY", g_test_root, 1040);
    if (!tn || tn >= 1040) g_test_root[0] = 0;
    if (g_test_root[0]) {
        wchar_t value[32];
        if (GetEnvironmentVariableW(L"DFM_TEST_FRESH_RETRY_MS", value, 32)) { DWORD n = wcstoul(value, NULL, 10); if (n >= 100) busy_retry = n; }
        if (GetEnvironmentVariableW(L"DFM_TEST_FRESH_PROBE_MS", value, 32)) { DWORD n = wcstoul(value, NULL, 10); if (n >= 100) busy_probe = n; }
    }
    g_hwnd = hwnd; notify_cb = notify;
    bucket = calloc(HASH_N, sizeof *bucket);
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", g_profile, 260);
    if (n == 0 || n >= 260) g_profile[0] = 0;
    iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
    if (!iocp || !bucket) return;
    uintptr_t t = _beginthreadex(NULL, 0, worker, NULL, 0, NULL);
    if (!t) return;
    thread = (HANDLE)t;
    SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
}

void fresh_set_open(bool open) {
    LONG was = InterlockedExchange(&g_open, open);
    if (open && !was && iocp) PostQueuedCompletionStatus(iocp, 0, 2, NULL);   /* wakes the worker once: sizes of files that grew since their first look */
}
unsigned fresh_version(void) { return (unsigned)g_version; }
int fresh_group_total(void) { return (int)g_total; }
bool fresh_missed(void) { return g_missed != 0; }
bool fresh_running(void) { return g_running != 0; }
void fresh_force_refresh(void) { InterlockedExchange(&g_refresh, 1); }
bool fresh_take_refresh(void) { return InterlockedExchange(&g_refresh, 0) != 0; }

/* ---- what the window reads ---- */

/* What the window was last shown: each group's folder and start, and its files as they were then (record, size, id). Delete resolves from this,
 * so a group that merged with a sibling meanwhile still trashes what the row listed, and a file replaced or written to since is skipped. */
typedef struct snap_m { uint32_t i; uint64_t size, id; } snap_m;
typedef struct snap_g { char *folder; uint64_t start; snap_m *m; uint32_t mn; } snap_g;
static snap_g *snap; static int snap_n; static uint32_t snap_epoch;

static void snap_free(void) {   /* lock held */
    for (int i = 0; i < snap_n; i++) { free(snap[i].folder); free(snap[i].m); }
    free(snap); snap = NULL; snap_n = 0;
}

int fresh_groups(fresh_group **out) {
    *out = NULL;
    if (!lk_ready) return 0;
    /* a group whose folder was moved away whole is dropped first (checked outside the lock) */
    EnterCriticalSection(&lk);
    int pn = 0;
    uint32_t epoch = g_epoch, records = Rn, dead = Rdead;
    unsigned version = fresh_version();
    grp *pg = build_groups(&pn, true, NULL);
    fresh_group *tmp = calloc((size_t)pn + 1, sizeof *tmp);
    for (int i = 0; i < pn; i++) {
        uint32_t l = pg[i].flen < sizeof tmp[i].folder - 1 ? pg[i].flen : (uint32_t)sizeof tmp[i].folder - 1;
        memcpy(tmp[i].folder, pg[i].folder, l);
    }
    LeaveCriticalSection(&lk);
    bool dropped = false;
    for (int i = 0; i < pn; i++) {
        wchar_t w[FS_WPATH_MAX];
        DWORD a = fs_u8_to_w_long(tmp[i].folder, w, FS_WPATH_MAX) ? GetFileAttributesW(w) : 0;
        if (a == INVALID_FILE_ATTRIBUTES && (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)) {
            size_t l = strlen(tmp[i].folder);
            EnterCriticalSection(&lk);
            for (uint32_t k = 0; k < Rn; k++) {
                rec *r = &R[k];
                if (!(r->flags & RF_DEAD) && r->flen >= l && !ci_cmp(r->path, (uint32_t)l, tmp[i].folder, (uint32_t)l) && (r->flen == l || r->path[l] == '\\')) rec_kill((int)k);
            }
            LeaveCriticalSection(&lk);
            dropped = true;
        }
    }
    free(tmp);
    if (dropped) InterlockedIncrement(&g_version);
    EnterCriticalSection(&lk);
    if (expire(now_ft())) dropped = true;
    int gn = 0;
    grp *g;
    if (dropped || epoch != g_epoch || records != Rn || dead != Rdead || version != fresh_version() || g_changed) { free_groups(pg, pn); g = build_groups(&gn, true, NULL); }
    else { g = pg; gn = pn; }
    fresh_group *o = calloc((size_t)gn + 1, sizeof *o);
    snap_free();
    snap = calloc((size_t)gn + 1, sizeof *snap); snap_n = snap ? gn : 0; snap_epoch = g_epoch;
    for (int i = 0; i < gn && o; i++) {
        uint32_t l = g[i].flen < sizeof o[i].folder - 1 ? g[i].flen : (uint32_t)sizeof o[i].folder - 1;
        memcpy(o[i].folder, g[i].folder, l);
        o[i].start = g[i].start; o[i].end = g[i].end; o[i].count = g[i].count; o[i].bytes = g[i].bytes;
        if (!snap) continue;
        snap[i].folder = malloc((size_t)g[i].flen + 1);
        snap[i].m = malloc((g[i].mn + 1) * sizeof *snap[i].m);
        if (!snap[i].folder || !snap[i].m) continue;
        memcpy(snap[i].folder, g[i].folder, g[i].flen); snap[i].folder[g[i].flen] = 0;
        snap[i].start = g[i].start; snap[i].mn = g[i].mn;
        for (uint32_t k = 0; k < g[i].mn; k++) { rec *r = &R[g[i].mem[k]]; snap[i].m[k] = (snap_m){ g[i].mem[k], r->size, r->id }; }
    }
    free_groups(g, gn);
    LeaveCriticalSection(&lk);
    *out = o;
    return o ? gn : 0;
}

/* The files handed out for a trash job, each with the size and id it was validated with: the job asks again right before it recycles one. */
typedef struct armed_m { char *path; uint64_t size, id; } armed_m;
static armed_m *armed; static size_t armed_n, armed_cap; static bool armed_sorted;
static int cmp_armed(const void *a, const void *b) { return strcmp(((const armed_m *)a)->path, ((const armed_m *)b)->path); }
void fresh_armed_clear(void) {
    if (!lk_ready) return;
    EnterCriticalSection(&lk);
    for (size_t i = 0; i < armed_n; i++) free(armed[i].path);
    free(armed); armed = NULL; armed_n = armed_cap = 0; armed_sorted = false;
    LeaveCriticalSection(&lk);
}
int fresh_trash_guard(const char *path) {
    armed_m key = { (char *)path, 0, 0 }, *hit, copy = { 0 };
    if (!lk_ready) return 0;
    EnterCriticalSection(&lk);
    if (!armed_sorted && armed_n) { qsort(armed, armed_n, sizeof *armed, cmp_armed); armed_sorted = true; }
    hit = armed_n ? bsearch(&key, armed, armed_n, sizeof *armed, cmp_armed) : NULL;
    if (hit) copy = *hit;
    LeaveCriticalSection(&lk);
    if (!hit) return 0;
    finfo fi;
    stat_one(path, &fi);
    return fi.ok && fi.size == copy.size && fi.id == copy.id;
}

int fresh_group_files(const char *folder, uint64_t start, char ***paths) {
    *paths = NULL;
    if (!lk_ready) return 0;
    size_t fl = strlen(folder);
    char **cand = NULL; snap_m *want = NULL;
    uint32_t cn = 0;
    EnterCriticalSection(&lk);
    for (int i = 0; i < snap_n && snap_epoch == g_epoch; i++) {
        if (snap[i].start != start || !snap[i].folder || !snap[i].m || strlen(snap[i].folder) != fl || ci_cmp(snap[i].folder, (uint32_t)fl, folder, (uint32_t)fl)) continue;
        cand = calloc(snap[i].mn + 1, sizeof *cand); want = malloc((snap[i].mn + 1) * sizeof *want);
        for (uint32_t k = 0; cand && want && k < snap[i].mn; k++) {
            uint32_t ri = snap[i].m[k].i;
            if (ri < Rn && !(R[ri].flags & RF_DEAD)) { cand[cn] = _strdup(R[ri].path); want[cn] = snap[i].m[k]; if (cand[cn]) cn++; }
        }
        break;
    }
    LeaveCriticalSection(&lk);
    /* right before the caller recycles them: each must still be the file that was tracked (a file replaced by another, written to since, or turned into a folder stays) */
    int n = 0;
    for (uint32_t k = 0; k < cn; k++) {
        finfo fi;
        stat_one(cand[k], &fi);
        if (fi.ok && fi.size == want[k].size && fi.id == want[k].id) {
            EnterCriticalSection(&lk);
            if (armed_n == armed_cap) { armed_cap = armed_cap ? armed_cap * 2 : 256; armed = realloc(armed, armed_cap * sizeof *armed); }
            if (armed && (armed[armed_n].path = _strdup(cand[k]))) { armed[armed_n].size = want[k].size; armed[armed_n].id = want[k].id; armed_n++; armed_sorted = false; }
            LeaveCriticalSection(&lk);
            cand[n++] = cand[k];
        } else free(cand[k]);
    }
    free(want);
    *paths = cand;
    return n;
}

void fresh_free_paths(char **p, int n) { for (int i = 0; p && i < n; i++) free(p[i]); free(p); }

/* Checks only: feed a settled record, without a worker. */
void fresh_test_feed(const char *path, uint64_t t, uint64_t size);
void fresh_test_feed(const char *path, uint64_t t, uint64_t size) {
    if (!lk_ready) { InitializeCriticalSection(&lk); lk_ready = true; }
    if (!bucket) bucket = calloc(HASH_N, sizeof *bucket);
    EnterCriticalSection(&lk);
    rec_add(path, t, size, false);
    LeaveCriticalSection(&lk);
}
