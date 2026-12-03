#include "crash.h"
/* What grew: see growth.h. */
#include <windows.h>
#include <process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "growth.h"
#include "foldersize.h"
#include "fs.h"

#define DEPTH_MAX 120
#define SCAN_WORKERS 3
#define SNAP_TOTAL_MAX (GROWTH_SNAPS_MAX * 26)

typedef struct { char *path; uint64_t size, fresh; } gfolder;
typedef struct { char letter; int64_t time; uint64_t used, total; int n; gfolder *f; } gsnap;   /* f sorted by path (strcmp); f[0] is the root "" */

static struct {
    CRITICAL_SECTION cs;
    bool inited;
    gsnap s[SNAP_TOTAL_MAX]; int n;
    struct { uint64_t fresh; int64_t time; } partial[26];
    volatile LONG version, stop;
    HANDLE thread, ev;
    growth_notify_fn notify;
    int (*drives)(fs_drive *out, int max);
    char file[MAX_PATH];
    const char *roots;
    unsigned delay_ms;
} G;
static SRWLOCK save_lock = SRWLOCK_INIT;

int64_t growth_now(void) { FILETIME ft; GetSystemTimeAsFileTime(&ft); return (int64_t)((((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000000ull) - 11644473600ll; }
static int pcmp(const void *a, const void *b) { return strcmp(((const gfolder *)a)->path, ((const gfolder *)b)->path); }
static int bigger(const void *a, const void *b) { uint64_t x = ((const gfolder *)a)->size, y = ((const gfolder *)b)->size; return x < y ? 1 : x > y ? -1 : 0; }
static void free_snap(gsnap *s) { for (int i = 0; i < s->n; i++) free(s->f[i].path); free(s->f); memset(s, 0, sizeof *s); }

/* ---- the store (lock held) ---- */

static void drop_at(int i) { free_snap(&G.s[i]); memmove(&G.s[i], &G.s[i + 1], (size_t)(G.n - i - 1) * sizeof G.s[0]); G.n--; memset(&G.s[G.n], 0, sizeof G.s[0]); }
static size_t file_bytes(void) { size_t b = 0; for (int i = 0; i < G.n; i++) { b += 64; for (int k = 0; k < G.s[i].n; k++) b += strlen(G.s[i].f[k].path) + 44; } return b; }

static void trim(int64_t now) {   /* at most 5 a drive, none over 40 days old (a drive's newest stays), the file under its size: oldest go first */
    for (int i = 0; i < G.n; ) {
        int newer = 0; for (int k = 0; k < G.n; k++) if (G.s[k].letter == G.s[i].letter && G.s[k].time > G.s[i].time) newer++;
        if (newer >= GROWTH_SNAPS_MAX || (newer && now - G.s[i].time > 40 * GROWTH_DAY)) drop_at(i); else i++;
    }
    while (file_bytes() > GROWTH_FILE_MAX) {
        int w = -1;
        for (int i = 0; i < G.n; i++) {
            int same = 0; for (int k = 0; k < G.n; k++) same += G.s[k].letter == G.s[i].letter;
            if (same > 1 && (w < 0 || G.s[i].time < G.s[w].time)) w = i;
        }
        if (w < 0) break;
        drop_at(w);
    }
}

static void thin(char letter, int64_t now) {   /* of a drive's three newest, the middle one goes when the other two are under 2 days apart, unless it is the week's start: a daily refresh keeps the start */
    int a = -1, b = -1, c = -1; int64_t start = -1;
    for (int i = 0; i < G.n; i++) if (G.s[i].letter == letter && now - G.s[i].time >= GROWTH_WEEK_MIN && G.s[i].time > start) start = G.s[i].time;
    for (int i = 0; i < G.n; i++) {
        if (G.s[i].letter != letter) continue;
        if (a < 0 || G.s[i].time > G.s[a].time) { c = b; b = a; a = i; }
        else if (b < 0 || G.s[i].time > G.s[b].time) { c = b; b = i; }
        else if (c < 0 || G.s[i].time > G.s[c].time) c = i;
    }
    if (c >= 0 && G.s[b].time - G.s[c].time < 2 * GROWTH_DAY && G.s[b].time != start) drop_at(b);
}

static void add_snap(gsnap *s) {   /* takes the folders; f is sorted */
    if (G.n >= SNAP_TOTAL_MAX) drop_at(0);
    G.s[G.n++] = *s;
    thin(s->letter, growth_now());
    trim(growth_now());
    InterlockedIncrement(&G.version);
}

static const gsnap *newest(char letter) { const gsnap *r = NULL; for (int i = 0; i < G.n; i++) if (G.s[i].letter == letter && (!r || G.s[i].time > r->time)) r = &G.s[i]; return r; }
static const gsnap *week_start(char letter, int64_t now) {   /* the newest snapshot that is 6 days old or more */
    const gsnap *r = NULL;
    for (int i = 0; i < G.n; i++) if (G.s[i].letter == letter && now - G.s[i].time >= GROWTH_WEEK_MIN && (!r || G.s[i].time > r->time)) r = &G.s[i];
    return r;
}
static const gfolder *find(const gsnap *s, const char *p) { gfolder k = { (char *)p, 0, 0 }; return bsearch(&k, s->f, (size_t)s->n, sizeof *s->f, pcmp); }

/* ---- what grew ---- */

typedef struct { const char *p; int64_t v, ex, ub; } node;   /* ub: how much an old-only folder's guessed shrink may be too big, summed into the parent */
static int ncmp(const void *a, const void *b) { return strcmp(((const node *)a)->p, ((const node *)b)->p); }

static uint64_t floor_of(const gsnap *s) {   /* a folder this snapshot does not list was no bigger than this: its smallest listed folder when the list is full, else the keep line */
    if (s->n < GROWTH_FOLDERS_MAX) return GROWTH_KEEP_BYTES;
    uint64_t m = ~0ull;
    for (int i = 0; i < s->n; i++) if (s->f[i].path[0] && s->f[i].size < m) m = s->f[i].size;
    return m == ~0ull ? GROWTH_KEEP_BYTES : m;
}

static bool make_view(char letter, int64_t now, growth_view *v, bool rows) {
    bool ok = false;
    memset(v, 0, sizeof *v);
    EnterCriticalSection(&G.cs);
    const gsnap *N = newest(letter), *B = N ? week_start(letter, now) : NULL;
    if (N == B) B = NULL;
    if (!N && letter >= 'A' && letter <= 'Z') {
        v->partial = true; v->bytes = (int64_t)G.partial[letter - 'A'].fresh;
        v->time = G.partial[letter - 'A'].time;
        ok = v->bytes >= GROWTH_TOTAL_MIN;
    }
    if (N) {
        v->net = B != NULL; v->time = N->time; v->base = B ? B->time : 0;
        v->bytes = B ? (int64_t)N->used - (int64_t)B->used : (int64_t)N->f[0].fresh;
        ok = v->bytes >= GROWTH_TOTAL_MIN;
    }
    if (ok && rows && N) {
        int m = 0;
        const uint64_t fb = B ? floor_of(B) : 0, fn = B ? floor_of(N) : 0;
        node *nd = malloc((size_t)(N->n + (B ? B->n : 0) + 1) * sizeof *nd);
        if (nd) {
            for (int i = 0; i < N->n; i++) {   /* every folder of the newest snapshot, then the ones that were only in the old */
                const gfolder *b = B ? find(B, N->f[i].path) : NULL;
                nd[m].p = N->f[i].path;
                nd[m].v = B ? (b ? (int64_t)N->f[i].size - (int64_t)b->size : N->f[i].size > fb ? (int64_t)(N->f[i].size - fb) : 0) : (int64_t)N->f[i].fresh;   /* a folder the old snapshot did not list was at most its floor */
                nd[m].ex = nd[m].v; nd[m].ub = B && !b && N->f[i].size < fb ? (int64_t)(fb - N->f[i].size) : 0; m++;
            }
            for (int i = 0; B && i < B->n; i++) if (!find(N, B->f[i].path)) { nd[m].p = B->f[i].path; nd[m].v = B->f[i].size > fn ? (int64_t)fn - (int64_t)B->f[i].size : 0; nd[m].ex = nd[m].v; nd[m].ub = (int64_t)(B->f[i].size < fn ? B->f[i].size : fn); m++; }
            qsort(nd, (size_t)m, sizeof *nd, ncmp);
            for (int i = 0; i < m; i++) {   /* a folder keeps its growth less its measured subfolders' */
                if (!nd[i].p[0]) continue;
                char par[400]; snprintf(par, sizeof par, "%s", nd[i].p);   /* the nearest ancestor that was kept (small folders between are not) */
                node *q = NULL;
                for (char *bs; !q && (bs = strrchr(par, '\\')) != NULL; ) { *bs = 0; node k = { par, 0, 0 }; q = bsearch(&k, nd, (size_t)m, sizeof *nd, ncmp); }
                if (!q) { node k = { "", 0, 0 }; q = bsearch(&k, nd, (size_t)m, sizeof *nd, ncmp); }
                if (q) { q->ex -= nd[i].v; q->ub += nd[i].ub; }
            }
            bool taken[GROWTH_FOLDERS_MAX * 2 + 2] = { false };
            for (; v->n < GROWTH_ROWS; v->n++) {
                int w = -1;
                for (int i = 0; i < m && i < (int)(sizeof taken); i++) if (!taken[i] && nd[i].ex >= GROWTH_ROW_MIN && (w < 0 || nd[i].ex > nd[w].ex)) w = i;
                if (w < 0) break;
                taken[w] = true;
                snprintf(v->rows[v->n].path, sizeof v->rows[0].path, "%s", nd[w].p); v->rows[v->n].bytes = nd[w].ex;
            }
            int w = -1;
            for (int i = 0; B && i < m; i++) if (nd[i].ex + nd[i].ub <= -GROWTH_ROW_MIN && (w < 0 || nd[i].ex < nd[w].ex)) w = i;   /* a guessed shrink below it may be too big */
            if (w >= 0) { v->has_shrunk = true; snprintf(v->shrunk.path, sizeof v->shrunk.path, "%s", nd[w].p); v->shrunk.bytes = nd[w].ex; }
            free(nd);
        }
    }
    LeaveCriticalSection(&G.cs);
    return ok;
}
bool growth_total(char letter, int64_t now, growth_view *v) { return make_view(letter, now, v, false); }
bool growth_rows(char letter, int64_t now, growth_view *v) { return make_view(letter, now, v, true); }
unsigned growth_version(void) { return (unsigned)InterlockedCompareExchange(&G.version, 0, 0); }

/* ---- the file ---- */

typedef struct { char *b; size_t n, cap; } sbuf;
static bool sput(sbuf *o, const char *fmt, ...) {
    char t[1200]; va_list ap; va_start(ap, fmt); int n = vsnprintf(t, sizeof t, fmt, ap); va_end(ap);
    if (n < 0 || n >= (int)sizeof t) return false;
    if (o->n + (size_t)n + 1 > o->cap) { size_t c = o->cap ? o->cap * 2 : 65536; while (c < o->n + (size_t)n + 1) c *= 2; char *nb = realloc(o->b, c); if (!nb) return false; o->b = nb; o->cap = c; }
    memcpy(o->b + o->n, t, (size_t)n + 1); o->n += (size_t)n; return true;
}

static sbuf serialize_locked(void) {   /* the file's text, made in memory: the lock is held only for this, never for the disk */
    sbuf o = { 0 }; bool ok = sput(&o, "dfm-growth 1\n");
    for (int i = 0; i < G.n && ok; i++) {
        ok = sput(&o, "S %c %lld %llu %llu\n", G.s[i].letter, (long long)G.s[i].time, (unsigned long long)G.s[i].used, (unsigned long long)G.s[i].total);
        for (int k = 0; k < G.s[i].n && ok; k++) ok = sput(&o, "F %llu %llu %s\n", (unsigned long long)G.s[i].f[k].size, (unsigned long long)G.s[i].f[k].fresh, G.s[i].f[k].path);
    }
    if (!ok) { free(o.b); o.b = NULL; o.n = 0; }
    return o;
}

static bool write_text(const char *file, sbuf *o) {
    wchar_t a[MAX_PATH], b[MAX_PATH + 8];
    if (!o->b || !MultiByteToWideChar(CP_UTF8, 0, file, -1, a, MAX_PATH)) return false;
    swprintf(b, MAX_PATH + 8, L"%ls.tmp", a);
    FILE *f = _wfopen(b, L"wb");
    if (!f) return false;
    bool ok = fwrite(o->b, 1, o->n, f) == o->n;
    if (fclose(f)) ok = false;
    return ok && MoveFileExW(b, a, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

static bool save_locked(const char *file) {   /* checks only: the scan writes after it has left the lock */
    sbuf o = serialize_locked(); bool ok = write_text(file, &o); free(o.b); return ok;
}

static void finish_snap(gsnap *cur) {
    qsort(cur->f, (size_t)cur->n, sizeof *cur->f, pcmp);
    if (cur->n && !cur->f[0].path[0]) add_snap(cur); else free_snap(cur);
}

static bool load_locked(const char *file) {
    wchar_t w[MAX_PATH]; FILE *f = NULL;
    if (!MultiByteToWideChar(CP_UTF8, 0, file, -1, w, MAX_PATH) || _wfopen_s(&f, w, L"rb") || !f) return false;
    char line[1100]; gsnap cur = { 0 }; bool have = false, head = false;
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line); while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
        if (!head) { if (strcmp(line, "dfm-growth 1")) break; head = true; continue; }
        if (line[0] == 'S' && line[1] == ' ') {
            if (have) finish_snap(&cur);
            memset(&cur, 0, sizeof cur); cap = 0; have = false;
            char *e; char c = line[2];
            long long t = _strtoi64(line + 4, &e, 10); unsigned long long u = _strtoui64(e, &e, 10), tt = _strtoui64(e, &e, 10);
            if (c >= 'A' && c <= 'Z' && line[3] == ' ' && !*e) { cur.letter = c; cur.time = t; cur.used = u; cur.total = tt; have = true; }
        } else if (have && line[0] == 'F' && line[1] == ' ' && cur.n <= GROWTH_FOLDERS_MAX) {
            char *e; unsigned long long sz = _strtoui64(line + 2, &e, 10), fr = _strtoui64(e, &e, 10);
            if (*e != ' ') continue;
            int at = (int)(e + 1 - (line + 2));
            if (cur.n == cap) { cap = cap ? cap * 2 : 64; gfolder *nf = realloc(cur.f, (size_t)cap * sizeof *nf); if (!nf) break; cur.f = nf; }
            char *pp = _strdup(line + 2 + at);
            if (!pp) continue;
            cur.f[cur.n].path = pp; cur.f[cur.n].size = sz; cur.f[cur.n].fresh = fr; cur.n++;
        }
    }
    if (have) finish_snap(&cur);
    fclose(f);
    return head;
}

/* ---- the walk ---- */

typedef struct { gfolder *r; int n, cap; BYTE *buf; wchar_t *scratch, *path; size_t root_len; uint64_t since, fresh; ULONGLONG published; char letter; bool partial; } scan_t;

static void progress(scan_t *c) {
    ULONGLONG now = GetTickCount64();
    if (!c->partial || now - c->published < 3000 || c->fresh < GROWTH_TOTAL_MIN || G.stop) return;
    c->published = now;
    EnterCriticalSection(&G.cs);
    bool changed = G.partial[c->letter - 'A'].fresh != c->fresh;
    G.partial[c->letter - 'A'].fresh = c->fresh;
    G.partial[c->letter - 'A'].time = (int64_t)(c->since / 10000000ull) - 11644473600ll + 7 * GROWTH_DAY;
    if (changed) InterlockedIncrement(&G.version);
    LeaveCriticalSection(&G.cs);
    if (changed && G.notify) G.notify();
}

static void prune(scan_t *c) {   /* the largest kept: a folder is never smaller than what is inside it, so parents stay with their children */
    qsort(c->r, (size_t)c->n, sizeof *c->r, bigger);
    for (int i = GROWTH_FOLDERS_MAX; i < c->n; i++) free(c->r[i].path);
    if (c->n > GROWTH_FOLDERS_MAX) c->n = GROWTH_FOLDERS_MAX;
}

static void record(scan_t *c, size_t pl, uint64_t size, uint64_t fresh, bool root) {
    if (!root && size < GROWTH_KEEP_BYTES) return;
    if (c->n == c->cap) {
        if (c->cap >= 4 * GROWTH_FOLDERS_MAX) prune(c);
        else { c->cap = c->cap ? c->cap * 2 : 64; gfolder *nf = realloc(c->r, (size_t)c->cap * sizeof *nf); if (!nf) return; c->r = nf; }
    }
    const wchar_t *rel = c->path + c->root_len; size_t rl = pl - c->root_len;
    if (root) rl = 0;
    if (rl && *rel == L'\\') { rel++; rl--; }
    int cb = rl ? WideCharToMultiByte(CP_UTF8, 0, rel, (int)rl, NULL, 0, NULL, NULL) : 0;
    char *p = malloc((size_t)cb + 1);
    if (!p) return;
    if (cb) WideCharToMultiByte(CP_UTF8, 0, rel, (int)rl, p, cb, NULL, NULL);
    p[cb] = 0;
    if (strpbrk(p, "\r\n")) { free(p); return; }
    c->r[c->n].path = p; c->r[c->n].size = size; c->r[c->n].fresh = fresh; c->n++;
}

static void walk(scan_t *c, size_t pl, int depth, uint64_t *size, uint64_t *fresh) {
    uint64_t own = 0, fr = 0; wchar_t *names = NULL; size_t nlen = 0;
    if (!InterlockedCompareExchange(&G.stop, 0, 0)) fsz_read(c->path, pl, c->since, c->buf, c->scratch, &own, &fr, &names, &nlen);
    uint64_t sum = own, fsum = fr;
    for (size_t at = 0; at < nlen && depth < DEPTH_MAX && !InterlockedCompareExchange(&G.stop, 0, 0); ) {
        size_t nl = wcslen(names + at), cl = pl;
        if (cl + 1 + nl + 8 < FSZ_READ_SCRATCH) {
            if (c->path[cl - 1] != L'\\') c->path[cl++] = L'\\';
            memcpy(c->path + cl, names + at, nl * sizeof *c->path); cl += nl; c->path[cl] = 0;
            uint64_t s = 0, f = 0; walk(c, cl, depth + 1, &s, &f);
            sum += s; fsum += f;
            c->path[pl] = 0;
        }
        at += nl + 1;
    }
    free(names);
    *size = sum; *fresh = fsum;
    if (depth) record(c, pl, sum, fsum, false);
    c->fresh += fr;   /* Each completed directory's own files once; parent totals would count children twice. */
    progress(c);
}

static bool scan_drive(const fs_drive *d, const wchar_t *root_w) {
    scan_t c = { 0 };
    c.buf = malloc(FSZ_READ_BUF); c.scratch = malloc(FSZ_READ_SCRATCH * sizeof(wchar_t)); c.path = malloc(FSZ_READ_SCRATCH * sizeof(wchar_t));
    bool ok = false;
    if (c.buf && c.scratch && c.path) {
        c.since = (uint64_t)(growth_now() - 7 * GROWTH_DAY + 11644473600ll) * 10000000ull;
        c.letter = d->root[0]; c.published = GetTickCount64();
        EnterCriticalSection(&G.cs); c.partial = newest(c.letter) == NULL; LeaveCriticalSection(&G.cs);
        size_t pl = wcslen(root_w);
        memcpy(c.path, root_w, (pl + 1) * sizeof(wchar_t));
        if (pl > 3 && c.path[pl - 1] == L'\\') c.path[--pl] = 0;   /* a folder given for a test: no trailing backslash */
        c.root_len = pl;
        uint64_t s = 0, f = 0;
        walk(&c, pl, 0, &s, &f);
        if (!InterlockedCompareExchange(&G.stop, 0, 0)) {
            record(&c, pl, s, f, true);
            prune(&c);
            qsort(c.r, (size_t)c.n, sizeof *c.r, pcmp);
            gsnap sn = { d->root[0], growth_now(), d->total - d->free, d->total, c.n, c.r };
            if (c.n && !c.r[0].path[0]) {
                EnterCriticalSection(&G.cs);
                memset(&G.partial[c.letter - 'A'], 0, sizeof G.partial[0]);
                add_snap(&sn);
                LeaveCriticalSection(&G.cs);
                c.r = NULL; c.n = 0; ok = true;
                if (G.notify) G.notify();
                if (G.file[0]) {
                    /* Take the latest state after reserving the writer, so an older save can't replace a newer one. */
                    AcquireSRWLockExclusive(&save_lock);
                    EnterCriticalSection(&G.cs);
                    sbuf o = serialize_locked();
                    LeaveCriticalSection(&G.cs);
                    if (o.b) write_text(G.file, &o);
                    free(o.b);
                    ReleaseSRWLockExclusive(&save_lock);
                }
            }
        }
    }
    for (int i = 0; i < c.n; i++) free(c.r[i].path);
    free(c.r); free(c.buf); free(c.scratch); free(c.path);
    return ok;
}

static bool test_root(char letter, wchar_t *out) {
    for (const char *p = G.roots; p && *p; ) {
        if (p[0] == letter && p[1] == '=') {
            const char *e = strchr(p, ';'); int n = (int)(e ? (size_t)(e - (p + 2)) : strlen(p + 2));
            int w = MultiByteToWideChar(CP_UTF8, 0, p + 2, n, out, MAX_PATH - 1); out[w > 0 ? w : 0] = 0; return w > 0;
        }
        p = strchr(p, ';'); if (p) p++;
    }
    return false;
}

typedef struct {
    const fs_drive *d;
    int count;
    volatile LONG next;
    struct { int drive; wchar_t root[MAX_PATH]; } jobs[26];
} scan_batch;

static unsigned __stdcall scan_worker(void *arg) {
    crash_thread_init();
    scan_batch *b = arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (!G.stop) {
        LONG i = InterlockedIncrement(&b->next) - 1;
        if (i >= b->count) break;
        scan_drive(&b->d[b->jobs[i].drive], b->jobs[i].root);
    }
    return 0;
}

static unsigned __stdcall thread_main(void *arg) {
    crash_thread_init();
    (void)arg;
    if (WaitForSingleObject(G.ev, G.delay_ms) == WAIT_OBJECT_0) return 0;
    do {
        fs_drive d[26]; int n = G.drives ? G.drives(d, 26) : 0;
        scan_batch b = { .d = d };
        for (int i = 0; i < n && !G.stop; i++) {
            if (d[i].type != DRIVE_FIXED || !d[i].total) continue;
            EnterCriticalSection(&G.cs);
            const gsnap *s = newest(d[i].root[0]);
            bool due = !s || growth_now() - s->time >= GROWTH_REFRESH;
            LeaveCriticalSection(&G.cs);
            if (!due) continue;
            wchar_t *root = b.jobs[b.count].root;
            if (G.roots) { if (!test_root(d[i].root[0], root)) continue; }
            else { root[0] = (wchar_t)d[i].root[0]; root[1] = L':'; root[2] = L'\\'; root[3] = 0; }
            b.jobs[b.count++].drive = i;
        }
        HANDLE workers[SCAN_WORKERS - 1] = { 0 };
        for (int i = 0; i < SCAN_WORKERS - 1 && i + 1 < b.count; i++)
            workers[i] = (HANDLE)_beginthreadex(NULL, 0, scan_worker, &b, 0, NULL);
        scan_worker(&b);
        for (int i = 0; i < SCAN_WORKERS - 1; i++) {
            if (!workers[i]) continue;
            WaitForSingleObject(workers[i], INFINITE);
            CloseHandle(workers[i]);
        }
    } while (WaitForSingleObject(G.ev, 6 * 3600 * 1000) == WAIT_TIMEOUT);
    return 0;
}

void growth_start(growth_notify_fn notify, int (*drives)(fs_drive *out, int max)) {
    if (G.inited) return;
    G.drives = drives;
    InitializeCriticalSection(&G.cs);
    G.inited = true; G.notify = notify; if (!G.delay_ms) G.delay_ms = 6000;
    const char *ad = getenv("APPDATA");
    if (ad) snprintf(G.file, sizeof G.file, "%s\\dio-file-manager\\growth.txt", ad);
    EnterCriticalSection(&G.cs); if (G.file[0]) load_locked(G.file); LeaveCriticalSection(&G.cs);
    G.ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (G.ev) G.thread = (HANDLE)_beginthreadex(NULL, 0, thread_main, NULL, 0, NULL);
}

void growth_stop(void) {
    if (!G.inited) return;
    InterlockedExchange(&G.stop, 1);
    if (G.ev) SetEvent(G.ev);
    if (G.thread) { WaitForSingleObject(G.thread, INFINITE); CloseHandle(G.thread); G.thread = NULL; }
}

/* ---- checks only ---- */
static void test_init(void) { if (!G.inited) { InitializeCriticalSection(&G.cs); G.inited = true; } }
void growth_test_reset(void) { test_init(); while (G.n) drop_at(0); memset(G.partial, 0, sizeof G.partial); }
bool growth_test_add(char letter, int64_t time, uint64_t used, uint64_t total, int n, const char *const *paths, const uint64_t *sizes, const uint64_t *fresh) {
    test_init();
    gsnap s = { letter, time, used, total, n, calloc((size_t)(n ? n : 1), sizeof(gfolder)) };
    for (int i = 0; i < n; i++) { s.f[i].path = _strdup(paths[i]); if (!s.f[i].path) { for (int j = 0; j < i; j++) free(s.f[j].path); free(s.f); return false; } s.f[i].size = sizes[i]; s.f[i].fresh = fresh ? fresh[i] : 0; }
    qsort(s.f, (size_t)n, sizeof *s.f, pcmp);
    EnterCriticalSection(&G.cs); add_snap(&s); LeaveCriticalSection(&G.cs);
    return true;
}
bool growth_test_save(const char *file) { test_init(); EnterCriticalSection(&G.cs); bool ok = save_locked(file); LeaveCriticalSection(&G.cs); return ok; }
bool growth_test_load(const char *file) { test_init(); EnterCriticalSection(&G.cs); bool ok = load_locked(file); LeaveCriticalSection(&G.cs); return ok; }
int growth_test_count(char letter) { int k = 0; test_init(); EnterCriticalSection(&G.cs); for (int i = 0; i < G.n; i++) k += G.s[i].letter == letter; LeaveCriticalSection(&G.cs); return k; }
void growth_test_roots(const char *spec) { G.roots = spec; }
void growth_test_delay(unsigned ms) { G.delay_ms = ms ? ms : 1; }
bool growth_test_walk(const char *folder, int *n, uint64_t *root_size, uint64_t *root_fresh) {
    wchar_t w[MAX_PATH]; fs_drive d = { "T:\\", "T", DRIVE_FIXED, 1000, 500 };
    test_init();
    if (!MultiByteToWideChar(CP_UTF8, 0, folder, -1, w, MAX_PATH)) return false;
    char file[MAX_PATH]; memcpy(file, G.file, sizeof file); G.file[0] = 0;   /* no file */
    bool ok = scan_drive(&d, w);
    memcpy(G.file, file, sizeof file);
    if (!ok) return false;
    EnterCriticalSection(&G.cs);
    const gsnap *s = newest('T');
    *n = s->n; *root_size = s->f[0].size; *root_fresh = s->f[0].fresh;
    LeaveCriticalSection(&G.cs);
    return true;
}
