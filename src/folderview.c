#include "crash.h"
/* Global default view/sort and per-folder overrides with nearest-ancestor inheritance.
 * Pure Win32 + C (no CUI) so console tests can exercise every path, inheritance, multi-process merge and LRU edge case. */
#include <windows.h>
#include <process.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "folderview.h"

enum {
    FV_MAX = 512,
    FV_FLAG_VIEW = 1,
    FV_FLAG_SORT = 2,
    FV_OP_NONE = 0,
    FV_OP_SET = 1,
    FV_OP_CLEAR = 2,
    FV_Z_COUNT = 6,
    FV_Z_SMALL = 2,
    FV_Z_MEDIUM = 3,
    FV_SB_MIN = 180,
    FV_SB_MAX = 400,
    FV_SB_DEFAULT = 240
};

typedef struct fv_entry {
    char *path;
    wchar_t *wpath;
    int wlen;
    unsigned flags;
    float zv, last_icon_v;
    int sort_key;
    bool sort_desc;
} fv_entry;

typedef struct fv_table {
    fv_entry entries[FV_MAX];
    int count;
} fv_table;

typedef struct fv_delta {
    char *path;
    wchar_t *wpath;
    int wlen;
    uint8_t view_op, sort_op;
    bool touch;
    float zv, last_icon_v;
    int sort_key;
    bool sort_desc;
} fv_delta;

typedef struct fv_delta_list {
    fv_delta *items;
    int count, cap;
} fv_delta_list;

static CRITICAL_SECTION g_lock;
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;

static fv_state g_persisted = { (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
static fv_state g_active = { (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
static int g_sidebar_w = FV_SB_DEFAULT;
static bool g_file_icons = true;
static fv_table g_tab;
static fv_delta_list g_deltas;

enum { DIRTY_VIEW = 1, DIRTY_SORT = 2, DIRTY_SB = 4, DIRTY_ICONS = 8 };
static struct {
    HANDLE thread, wake;
    volatile LONG stop, failed;
    unsigned dirty_view;
    bool dirty_folders;
    void (*icons_saved)(bool enabled);
} g_writer;

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c) {
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&g_lock);
    return TRUE;
}

static void lock_enter(void) {
    InitOnceExecuteOnce(&g_once, init_lock, NULL, NULL);
    EnterCriticalSection(&g_lock);
}

static void lock_leave(void) { LeaveCriticalSection(&g_lock); }

static float clamp_zv(float v) {
    if (!isfinite(v)) return (float)FV_Z_MEDIUM;
    if (v < 0.0f) return 0.0f;
    if (v > (float)(FV_Z_COUNT - 1)) return (float)(FV_Z_COUNT - 1);
    return v;
}

static float clamp_icon_v(float v) {
    if (!isfinite(v)) return (float)FV_Z_MEDIUM;
    if (v < (float)FV_Z_SMALL) return (float)FV_Z_SMALL;
    if (v > (float)(FV_Z_COUNT - 1)) return (float)(FV_Z_COUNT - 1);
    return v;
}

static int clamp_sort_key(int k) {
    return (k >= FS_SORT_NAME && k <= FS_SORT_TYPE) ? k : FS_SORT_NAME;
}

static int clamp_sb(int w) {
    if (w < FV_SB_MIN) return FV_SB_MIN;
    if (w > FV_SB_MAX) return FV_SB_MAX;
    return w;
}

static bool near_f(float a, float b) { return fabsf(a - b) < 0.005f; }

static bool is_date_virtual_w(const wchar_t *w) {
    return w && w[0] == L'@' && (w[1] == L'1' || w[1] == L'3') && w[2] == 0;
}

static int u8_to_w(const char *s, wchar_t *w, int cap) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap);
    if (n <= 0 && cap > 0) w[0] = 0;
    return n;
}

static int w_to_u8(const wchar_t *w, char *s, int cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, s, cap, NULL, NULL);
    if (n <= 0 && cap > 0) s[0] = 0;
    return n;
}

/* Canonicalize a location key into wide and UTF-8 forms.
 * Virtual keys "@1", "@2", "@3" stay as-is; other "@" keys return false.
 * Filesystem paths resolve separators and "." / ".." parts and strip any trailing backslash except on a drive root ("C:\"). */
static bool canon_key(const char *in, wchar_t *wout, size_t wcap, int *wlen_out, char *u8out, size_t u8cap) {
    if (!in || !in[0]) return false;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) if (*p < 0x20) return false;
    if (in[0] == '@') {
        if ((in[1] == '1' || in[1] == '2' || in[1] == '3') && in[2] == 0) {
            if (wcap < 3 || (u8out && u8cap < 3)) return false;
            wout[0] = L'@'; wout[1] = (wchar_t)in[1]; wout[2] = 0;
            if (wlen_out) *wlen_out = 2;
            if (u8out) { u8out[0] = '@'; u8out[1] = in[1]; u8out[2] = 0; }
            return true;
        }
        return false;
    }
    wchar_t raw[FS_WPATH_MAX];
    int rn = u8_to_w(in, raw, FS_WPATH_MAX);
    if (rn <= 0) return false;
    wchar_t full[FS_WPATH_MAX];
    DWORD n = GetFullPathNameW(raw, FS_WPATH_MAX, full, NULL);
    if (!n || n >= FS_WPATH_MAX) return false;

    const wchar_t *src = full;
    wchar_t plain[FS_WPATH_MAX];
    if (wcsncmp(full, L"\\\\?\\UNC\\", 8) == 0) {
        if (wcslen(full + 8) + 3 > FS_WPATH_MAX) return false;
        plain[0] = L'\\'; plain[1] = L'\\';
        wcscpy_s(plain + 2, FS_WPATH_MAX - 2, full + 8);
        src = plain;
    } else if (wcsncmp(full, L"\\\\?\\", 4) == 0 && full[4] && full[5] == L':') {
        src = full + 4;
    }
    size_t len = wcslen(src);
    if (len == 0 || len >= wcap) return false;
    memcpy(wout, src, (len + 1) * sizeof(wchar_t));
    for (size_t i = 0; i < len; i++) if (wout[i] == L'/') wout[i] = L'\\';
    bool drive_root = (len >= 3 && wout[1] == L':' && wout[2] == L'\\');
    while (len > (drive_root ? 3u : 1u) && wout[len - 1] == L'\\') {
        if (!drive_root && len <= 2 && wout[0] == L'\\' && wout[1] == L'\\') break;
        wout[--len] = 0;
    }
    if (len == 2 && wout[1] == L':') {
        if (len + 2 > wcap) return false;
        wout[2] = L'\\'; wout[3] = 0; len = 3;
    }
    if (wlen_out) *wlen_out = (int)len;
    if (u8out) {
        if (w_to_u8(wout, u8out, (int)u8cap) <= 0) return false;
    }
    return true;
}

static bool same_wide(const wchar_t *a, int alen, const wchar_t *b, int blen) {
    return alen == blen && CompareStringOrdinal(a, alen, b, blen, TRUE) == CSTR_EQUAL;
}

static bool is_strict_ancestor(const wchar_t *anc, int alen, const wchar_t *p, int plen) {
    if (alen <= 0 || alen >= plen || anc[0] == L'@' || p[0] == L'@') return false;
    if (CompareStringOrdinal(anc, alen, p, alen, TRUE) != CSTR_EQUAL) return false;
    if (alen == 3 && anc[1] == L':' && anc[2] == L'\\') return true;
    return p[alen] == L'\\';
}

/* ---- fv_table helpers (used by both live g_tab and disk-merge table) ---- */

static void free_entry(fv_entry *e) {
    free(e->path);
    free(e->wpath);
    memset(e, 0, sizeof *e);
}

static void tab_clear(fv_table *t) {
    for (int i = 0; i < t->count; i++) free_entry(&t->entries[i]);
    t->count = 0;
}

static int tab_find(const fv_table *t, const wchar_t *w, int wlen) {
    for (int i = 0; i < t->count; i++)
        if (same_wide(t->entries[i].wpath, t->entries[i].wlen, w, wlen)) return i;
    return -1;
}

static void tab_remove_at(fv_table *t, int idx) {
    if (idx < 0 || idx >= t->count) return;
    free_entry(&t->entries[idx]);
    if (idx < t->count - 1)
        memmove(&t->entries[idx], &t->entries[idx + 1], (size_t)(t->count - idx - 1) * sizeof t->entries[0]);
    t->count--;
}

static int tab_move_to_tail(fv_table *t, int idx) {
    if (idx < 0 || idx >= t->count) return idx;
    if (idx < t->count - 1) {
        fv_entry tmp = t->entries[idx];
        memmove(&t->entries[idx], &t->entries[idx + 1], (size_t)(t->count - idx - 1) * sizeof t->entries[0]);
        t->entries[t->count - 1] = tmp;
        idx = t->count - 1;
    }
    return idx;
}

static int tab_touch_or_add(fv_table *t, const wchar_t *w, int wlen, const char *u8) {
    int idx = tab_find(t, w, wlen);
    if (idx >= 0) return tab_move_to_tail(t, idx);
    if (t->count == FV_MAX) tab_remove_at(t, 0);
    char *up = _strdup(u8);
    wchar_t *wp = _wcsdup(w);
    if (!up || !wp) { free(up); free(wp); return -1; }
    fv_entry *e = &t->entries[t->count];
    memset(e, 0, sizeof *e);
    e->path = up;
    e->wpath = wp;
    e->wlen = wlen;
    e->zv = (float)FV_Z_MEDIUM;
    e->last_icon_v = (float)FV_Z_MEDIUM;
    e->sort_key = FS_SORT_NAME;
    return t->count++;
}

/* ---- coalesced delta queue for cross-process merge ---- */

static void free_delta(fv_delta *d) {
    free(d->path);
    free(d->wpath);
    memset(d, 0, sizeof *d);
}

static void deltas_clear(fv_delta_list *dl) {
    for (int i = 0; i < dl->count; i++) free_delta(&dl->items[i]);
    free(dl->items);
    dl->items = NULL;
    dl->count = dl->cap = 0;
}

static void record_delta_locked(const wchar_t *w, int wlen, const char *u8,
                                uint8_t view_op, float zv, float icon,
                                uint8_t sort_op, int sk, bool sd, bool touch) {
    int idx = -1;
    for (int i = 0; i < g_deltas.count; i++) {
        if (same_wide(g_deltas.items[i].wpath, g_deltas.items[i].wlen, w, wlen)) { idx = i; break; }
    }
    if (idx >= 0) {
        if (idx < g_deltas.count - 1) {
            fv_delta tmp = g_deltas.items[idx];
            memmove(&g_deltas.items[idx], &g_deltas.items[idx + 1], (size_t)(g_deltas.count - idx - 1) * sizeof g_deltas.items[0]);
            g_deltas.items[g_deltas.count - 1] = tmp;
            idx = g_deltas.count - 1;
        }
        fv_delta *d = &g_deltas.items[idx];
        if (view_op != FV_OP_NONE) { d->view_op = view_op; d->zv = zv; d->last_icon_v = icon; }
        if (sort_op != FV_OP_NONE) { d->sort_op = sort_op; d->sort_key = sk; d->sort_desc = sd; }
        if (touch) d->touch = true;
        return;
    }
    if (g_deltas.count >= FV_MAX * 2) {
        int drop = 0;
        for (int i = 0; i < g_deltas.count; i++) {
            if (g_deltas.items[i].view_op == FV_OP_NONE && g_deltas.items[i].sort_op == FV_OP_NONE) { drop = i; break; }
        }
        free_delta(&g_deltas.items[drop]);
        if (drop < g_deltas.count - 1)
            memmove(&g_deltas.items[drop], &g_deltas.items[drop + 1], (size_t)(g_deltas.count - drop - 1) * sizeof g_deltas.items[0]);
        g_deltas.count--;
    }
    if (g_deltas.count == g_deltas.cap) {
        int nc = g_deltas.cap ? g_deltas.cap * 2 : 16;
        fv_delta *ni = realloc(g_deltas.items, (size_t)nc * sizeof *ni);
        if (!ni) { InterlockedExchange(&g_writer.failed, 1); return; }
        g_deltas.items = ni;
        g_deltas.cap = nc;
    }
    char *up = _strdup(u8);
    wchar_t *wp = _wcsdup(w);
    if (!up || !wp) { free(up); free(wp); InterlockedExchange(&g_writer.failed, 1); return; }
    fv_delta *d = &g_deltas.items[g_deltas.count++];
    memset(d, 0, sizeof *d);
    d->path = up;
    d->wpath = wp;
    d->wlen = wlen;
    d->view_op = view_op;
    d->sort_op = sort_op;
    d->touch = touch;
    d->zv = zv;
    d->last_icon_v = icon;
    d->sort_key = sk;
    d->sort_desc = sd;
}

static void touch_entry_locked(int idx) {
    if (idx < 0 || idx >= g_tab.count) return;
    if (idx < g_tab.count - 1) {
        idx = tab_move_to_tail(&g_tab, idx);
        const fv_entry *e = &g_tab.entries[idx];
        record_delta_locked(e->wpath, e->wlen, e->path, FV_OP_NONE, 0, 0, FV_OP_NONE, 0, false, true);
    }
}

/* ---- resolution & inheritance ---- */

static fv_state place_default_locked(const wchar_t *w, bool use_active) {
    fv_state d = use_active ? g_active : g_persisted;
    if (is_date_virtual_w(w)) {
        d.sort_key = FS_SORT_MODIFIED;
        d.sort_desc = true;
    }
    return d;
}

static int inherit_view_locked(const wchar_t *w, int wlen, bool use_active, float *zv, float *last_icon_v) {
    int best = -1, best_len = -1;
    for (int i = 0; i < g_tab.count; i++) {
        if ((g_tab.entries[i].flags & FV_FLAG_VIEW) && g_tab.entries[i].wlen > best_len &&
            is_strict_ancestor(g_tab.entries[i].wpath, g_tab.entries[i].wlen, w, wlen)) {
            best = i; best_len = g_tab.entries[i].wlen;
        }
    }
    if (best >= 0) {
        *zv = g_tab.entries[best].zv;
        *last_icon_v = g_tab.entries[best].last_icon_v;
    } else {
        fv_state d = place_default_locked(w, use_active);
        *zv = d.zv;
        *last_icon_v = d.last_icon_v;
    }
    return best;
}

static int inherit_sort_locked(const wchar_t *w, int wlen, bool use_active, int *key, bool *desc) {
    int best = -1, best_len = -1;
    for (int i = 0; i < g_tab.count; i++) {
        if ((g_tab.entries[i].flags & FV_FLAG_SORT) && g_tab.entries[i].wlen > best_len &&
            is_strict_ancestor(g_tab.entries[i].wpath, g_tab.entries[i].wlen, w, wlen)) {
            best = i; best_len = g_tab.entries[i].wlen;
        }
    }
    if (best >= 0) {
        *key = g_tab.entries[best].sort_key;
        *desc = g_tab.entries[best].sort_desc;
    } else {
        fv_state d = place_default_locked(w, use_active);
        *key = d.sort_key;
        *desc = d.sort_desc;
    }
    return best;
}

static fv_resolved resolve_locked(const wchar_t *w, int wlen, bool touch_lru) {
    fv_resolved r;
    memset(&r, 0, sizeof r);
    int best_view = inherit_view_locked(w, wlen, true, &r.state.zv, &r.state.last_icon_v);
    int best_sort = inherit_sort_locked(w, wlen, true, &r.state.sort_key, &r.state.sort_desc);
    int exact = tab_find(&g_tab, w, wlen);
    if (exact >= 0) {
        if (g_tab.entries[exact].flags & FV_FLAG_VIEW) {
            r.state.zv = g_tab.entries[exact].zv;
            r.state.last_icon_v = g_tab.entries[exact].last_icon_v;
            r.own_view = true;
        }
        if (g_tab.entries[exact].flags & FV_FLAG_SORT) {
            r.state.sort_key = g_tab.entries[exact].sort_key;
            r.state.sort_desc = g_tab.entries[exact].sort_desc;
            r.own_sort = true;
        }
    }
    if (touch_lru) {
        int uv = r.own_view ? exact : best_view;
        int us = r.own_sort ? exact : best_sort;
        if (uv >= 0 && us >= 0 && us != uv) {
            if (uv < g_tab.count - 1) {
                touch_entry_locked(uv);
                if (us > uv) us--;
            }
            touch_entry_locked(us);
        } else if (uv >= 0) {
            touch_entry_locked(uv);
        } else if (us >= 0) {
            touch_entry_locked(us);
        }
    }
    fv_state def = place_default_locked(w, true);
    bool vdiff = !near_f(r.state.zv, def.zv);
    bool sdiff = !is_date_virtual_w(w) && (r.state.sort_key != def.sort_key || r.state.sort_desc != def.sort_desc);
    r.diff_default = vdiff || sdiff;
    return r;
}

/* ---- disk I/O with cross-process merge on one debounced background writer thread ---- */

static bool settings_path(wchar_t *path, size_t cap, const wchar_t *name) {
    wchar_t root[FS_PATH_MAX];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", root, FS_PATH_MAX);
    if (!n || n >= FS_PATH_MAX) return false;
    swprintf_s(path, cap, L"%s\\dio-file-manager", root);
    CreateDirectoryW(path, NULL);
    swprintf_s(path, cap, L"%s\\dio-file-manager\\%s", root, name);
    return true;
}

static HANDLE io_mutex_lock(void) {
    wchar_t root[FS_PATH_MAX];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", root, FS_PATH_MAX);
    if (!n || n >= FS_PATH_MAX) return NULL;
    while (n > 1 && (root[n - 1] == L'\\' || root[n - 1] == L'/')) root[--n] = 0;
    uint64_t h = 14695981039346656037ULL;
    for (DWORD i = 0; i < n; i++) {
        wchar_t c = root[i];
        if (c == L'/') c = L'\\';
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
        h ^= (uint64_t)(uint16_t)c;
        h *= 1099511628211ULL;
    }
    wchar_t name[64];
    swprintf_s(name, 64, L"Local\\DFM-FV-%016llx", (unsigned long long)h);
    HANDLE mx = CreateMutexW(NULL, FALSE, name);
    if (!mx) return NULL;
    DWORD w = WaitForSingleObject(mx, 5000);
    if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) { CloseHandle(mx); return NULL; }
    return mx;
}

static void io_mutex_unlock(HANDLE mx) {
    if (!mx) return;
    ReleaseMutex(mx);
    CloseHandle(mx);
}

static bool write_text_atomic(const wchar_t *file_name, const wchar_t *tmp_name, const char *buf, size_t len) {
    wchar_t path[FS_PATH_MAX], tmp[FS_PATH_MAX];
    if (!settings_path(path, FS_PATH_MAX, file_name) || !settings_path(tmp, FS_PATH_MAX, tmp_name)) return false;
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) return false;
    bool ok = (len == 0 || fwrite(buf, 1, len, f) == len);
    if (fclose(f)) ok = false;
    if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(tmp);
    return ok;
}

static void read_view_file(fv_state *st, int *sb, bool *icons) {
    *st = (fv_state){ (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
    *sb = FV_SB_DEFAULT;
    *icons = true;
    wchar_t path[FS_PATH_MAX];
    if (!settings_path(path, FS_PATH_MAX, L"view.txt")) return;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    char line[256];
    if (fgets(line, sizeof line, f)) {
        float zv = 0, icon = 0;
        int stop = 0, istop = 0, sw = 0;
        int got = sscanf_s(line, "view-v2 %f %f %d", &zv, &icon, &sw);
        if (got >= 2 && zv >= 0.0f && zv <= (float)(FV_Z_COUNT - 1) &&
            icon >= (float)FV_Z_SMALL && icon <= (float)(FV_Z_COUNT - 1)) {
            st->zv = zv;
            st->last_icon_v = icon;
            if (got == 3 && sw >= FV_SB_MIN && sw <= FV_SB_MAX) *sb = sw;
        } else if (sscanf_s(line, "view-v1 %d %d", &stop, &istop) == 2 &&
                   stop >= 0 && stop < FV_Z_COUNT && istop >= FV_Z_SMALL && istop < FV_Z_COUNT) {
            st->zv = (float)stop;
            st->last_icon_v = (float)istop;
        }
    }
    if (fgets(line, sizeof line, f)) {
        int sk = 0, sd = 0;
        if (sscanf_s(line, "sort %d %d", &sk, &sd) == 2 && sk >= FS_SORT_NAME && sk <= FS_SORT_TYPE && (sd == 0 || sd == 1)) {
            st->sort_key = sk;
            st->sort_desc = sd != 0;
        }
    }
    size_t n = fread(line, 1, 14, f);
    if (n >= 12 && !memcmp(line, "file-icons 0", 12))
        *icons = !((n == 12 && feof(f)) || (n >= 13 && line[12] == '\n') ||
                   (n == 14 && line[12] == '\r' && line[13] == '\n'));
    fclose(f);
}

static void tab_load_file(fv_table *t) {
    tab_clear(t);
    wchar_t path[FS_PATH_MAX];
    if (!settings_path(path, FS_PATH_MAX, L"folder-views.txt")) return;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    char line[FS_PATH_MAX * 3 + 96];
    if (!fgets(line, sizeof line, f) || strncmp(line, "fv-v1", 5) != 0) {
        fclose(f);
        return;
    }
    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        if (l && line[l - 1] != '\n' && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
        char *tab = strchr(line, '\t');
        if (!tab || !tab[1]) continue;
        *tab = 0;
        unsigned flags = 0;
        float zv = 0, icon = 0;
        int sk = 0, sd = 0;
        if (sscanf_s(line, "%u %f %f %d %d", &flags, &zv, &icon, &sk, &sd) != 5) continue;
        flags &= (FV_FLAG_VIEW | FV_FLAG_SORT);
        if (!flags) continue;
        if (!(zv >= 0.0f && zv <= (float)(FV_Z_COUNT - 1))) continue;
        if (!(icon >= (float)FV_Z_SMALL && icon <= (float)(FV_Z_COUNT - 1))) continue;
        if (sk < FS_SORT_NAME || sk > FS_SORT_TYPE || (sd != 0 && sd != 1)) continue;
        wchar_t w[FS_WPATH_MAX];
        char u8[FS_PATH_MAX * 3];
        int wlen = 0;
        if (!canon_key(tab + 1, w, FS_WPATH_MAX, &wlen, u8, sizeof u8)) continue;
        int idx = tab_touch_or_add(t, w, wlen, u8);
        if (idx < 0) continue;
        t->entries[idx].flags = flags;
        t->entries[idx].zv = zv;
        t->entries[idx].last_icon_v = icon;
        t->entries[idx].sort_key = sk;
        t->entries[idx].sort_desc = sd != 0;
    }
    fclose(f);
}

static char *tab_serialize(const fv_table *t, size_t *out_len) {
    size_t cap = 64 + (size_t)t->count * 128;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    size_t len = (size_t)snprintf(buf, cap, "fv-v1\n");
    for (int i = 0; i < t->count; i++) {
        const fv_entry *e = &t->entries[i];
        if (!e->flags || !e->path) continue;
        size_t need = len + strlen(e->path) + 64;
        if (need > cap) {
            size_t nc = cap * 2;
            while (nc < need) nc *= 2;
            char *nb = realloc(buf, nc);
            if (!nb) { free(buf); return NULL; }
            buf = nb; cap = nc;
        }
        int wrote = snprintf(buf + len, cap - len, "%u %.3f %.3f %d %d\t%s\n",
                             e->flags, e->zv, e->last_icon_v, e->sort_key, e->sort_desc ? 1 : 0, e->path);
        if (wrote < 0) { free(buf); return NULL; }
        len += (size_t)wrote;
    }
    *out_len = len;
    return buf;
}

static bool apply_deltas(fv_table *t, const fv_delta_list *dl) {
    /* Apply the whole batch on an uncapped staging array first so no premature eviction
     * can drop an entry before its final recency in the batch is known, then trim to FV_MAX. */
    int cap = t->count + dl->count;
    if (cap <= 0) return true;
    fv_entry *arr = malloc((size_t)cap * sizeof *arr);
    if (!arr) return false;
    int n = t->count;
    if (n > 0) memcpy(arr, t->entries, (size_t)n * sizeof *arr);
    t->count = 0;

    bool ok = true;
    for (int i = 0; i < dl->count; i++) {
        const fv_delta *d = &dl->items[i];
        int idx = -1;
        for (int j = 0; j < n; j++) {
            if (same_wide(arr[j].wpath, arr[j].wlen, d->wpath, d->wlen)) { idx = j; break; }
        }
        if (d->view_op == FV_OP_SET || d->sort_op == FV_OP_SET) {
            if (idx < 0) {
                char *up = _strdup(d->path);
                wchar_t *wp = _wcsdup(d->wpath);
                if (!up || !wp) { free(up); free(wp); ok = false; continue; }
                idx = n++;
                memset(&arr[idx], 0, sizeof arr[idx]);
                arr[idx].path = up;
                arr[idx].wpath = wp;
                arr[idx].wlen = d->wlen;
                arr[idx].zv = (float)FV_Z_MEDIUM;
                arr[idx].last_icon_v = (float)FV_Z_MEDIUM;
                arr[idx].sort_key = FS_SORT_NAME;
            }
            if (d->view_op == FV_OP_SET) {
                arr[idx].flags |= FV_FLAG_VIEW;
                arr[idx].zv = d->zv;
                arr[idx].last_icon_v = d->last_icon_v;
            }
            if (d->sort_op == FV_OP_SET) {
                arr[idx].flags |= FV_FLAG_SORT;
                arr[idx].sort_key = d->sort_key;
                arr[idx].sort_desc = d->sort_desc;
            }
        }
        if (idx >= 0) {
            if (d->view_op == FV_OP_CLEAR) arr[idx].flags &= ~(unsigned)FV_FLAG_VIEW;
            if (d->sort_op == FV_OP_CLEAR) arr[idx].flags &= ~(unsigned)FV_FLAG_SORT;
            if (!arr[idx].flags) {
                free_entry(&arr[idx]);
                if (idx < n - 1) memmove(&arr[idx], &arr[idx + 1], (size_t)(n - idx - 1) * sizeof arr[0]);
                n--;
            } else if (d->touch || d->view_op == FV_OP_SET || d->sort_op == FV_OP_SET) {
                if (idx < n - 1) {
                    fv_entry tmp = arr[idx];
                    memmove(&arr[idx], &arr[idx + 1], (size_t)(n - idx - 1) * sizeof arr[0]);
                    arr[n - 1] = tmp;
                }
            }
        }
    }

    int start = n > FV_MAX ? n - FV_MAX : 0;
    for (int i = 0; i < start; i++) free_entry(&arr[i]);
    t->count = n - start;
    if (t->count > 0) memcpy(t->entries, &arr[start], (size_t)t->count * sizeof arr[0]);
    free(arr);
    return ok;
}

static unsigned __stdcall writer_proc(void *unused) {
    crash_thread_init();
    (void)unused;
    unsigned long pid = (unsigned long)GetCurrentProcessId();
    wchar_t view_tmp[64], fold_tmp[64];
    swprintf_s(view_tmp, 64, L"view.%lu.tmp", pid);
    swprintf_s(fold_tmp, 64, L"folder-views.%lu.tmp", pid);

    for (;;) {
        WaitForSingleObject(g_writer.wake, INFINITE);
        /* File-icon toggles and exit skip the slider's debounce. */
        for (;;) {
            lock_enter();
            bool immediate = (g_writer.dirty_view & DIRTY_ICONS) != 0;
            lock_leave();
            if (immediate || InterlockedCompareExchange(&g_writer.stop, 0, 0) ||
                WaitForSingleObject(g_writer.wake, 300) != WAIT_OBJECT_0) break;
        }
        for (;;) {
            fv_state snap_s;
            int snap_sb;
            bool snap_icons, do_folders;
            void (*icons_saved)(bool);
            unsigned dirty;
            fv_delta_list batch = { NULL, 0, 0 };

            lock_enter();
            dirty = g_writer.dirty_view;
            do_folders = g_writer.dirty_folders;
            snap_s = g_persisted;
            snap_sb = g_sidebar_w;
            snap_icons = g_file_icons;
            icons_saved = g_writer.icons_saved;
            g_writer.icons_saved = NULL;
            g_writer.dirty_view = 0;
            if (do_folders) {
                g_writer.dirty_folders = false;
                batch = g_deltas;
                g_deltas.items = NULL;
                g_deltas.count = g_deltas.cap = 0;
            }
            lock_leave();

            if (!dirty && !do_folders) break;

            char delay[16];
            if (GetEnvironmentVariableA("DFM_TEST_VIEW_SAVE_DELAY_MS", delay, sizeof delay)) Sleep((DWORD)atoi(delay));

            HANDLE mx = io_mutex_lock();
            if (!mx) {
                deltas_clear(&batch);
                InterlockedExchange(&g_writer.failed, 1);
                continue;
            }
            bool ok = true;
            if (dirty) {
                fv_state disk_s;
                int disk_sb;
                bool disk_icons;
                read_view_file(&disk_s, &disk_sb, &disk_icons);
                if (dirty & DIRTY_VIEW) { disk_s.zv = snap_s.zv; disk_s.last_icon_v = snap_s.last_icon_v; }
                if (dirty & DIRTY_SORT) { disk_s.sort_key = snap_s.sort_key; disk_s.sort_desc = snap_s.sort_desc; }
                if (dirty & DIRTY_SB) disk_sb = snap_sb;
                if (dirty & DIRTY_ICONS) disk_icons = snap_icons;
                char view_buf[128] = "";
                int n = snprintf(view_buf, sizeof view_buf, "view-v2 %.3f %.3f %d\nsort %d %d\nfile-icons %d\n",
                                 disk_s.zv, disk_s.last_icon_v, disk_sb, disk_s.sort_key, disk_s.sort_desc, disk_icons);
                size_t view_len = n > 0 ? (size_t)n : 0;
                bool vok = false;
                for (int t = 0; t < 4 && !vok; t++) {
                    if (t) Sleep(40);
                    vok = write_text_atomic(L"view.txt", view_tmp, view_buf, view_len);
                }
                if (!vok) ok = false;
                else if ((dirty & DIRTY_ICONS) && icons_saved) icons_saved(snap_icons);
            }
            if (do_folders) {
                fv_table disk;
                memset(&disk, 0, sizeof disk);
                tab_load_file(&disk);
                size_t fold_len = 0;
                char *fold_buf = apply_deltas(&disk, &batch) ? tab_serialize(&disk, &fold_len) : NULL;
                tab_clear(&disk);
                deltas_clear(&batch);
                if (!fold_buf) {
                    ok = false;
                } else {
                    bool fok = false;
                    for (int t = 0; t < 4 && !fok; t++) {
                        if (t) Sleep(40);
                        fok = write_text_atomic(L"folder-views.txt", fold_tmp, fold_buf, fold_len);
                    }
                    free(fold_buf);
                    if (!fok) ok = false;
                }
            }
            io_mutex_unlock(mx);
            if (!ok) InterlockedExchange(&g_writer.failed, 1);
        }
        lock_enter();
        bool any_dirty = g_writer.dirty_view || g_writer.dirty_folders;
        bool done = InterlockedCompareExchange(&g_writer.stop, 0, 0) != 0 && !any_dirty;
        lock_leave();
        if (done) return 0;
    }
}

static void wake_writer_locked(void) {
    if (!g_writer.thread) {
        InterlockedExchange(&g_writer.stop, 0);
        g_writer.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (g_writer.wake) g_writer.thread = (HANDLE)_beginthreadex(NULL, 0, writer_proc, NULL, 0, NULL);
        if (!g_writer.thread) {
            if (g_writer.wake) CloseHandle(g_writer.wake);
            g_writer.wake = NULL;
            InterlockedExchange(&g_writer.failed, 1);
            return;
        }
    }
    SetEvent(g_writer.wake);
}

void fv_flush(void) {
    lock_enter();
    if (g_deltas.count > 0 && !g_writer.dirty_folders) {
        g_writer.dirty_folders = true;
        wake_writer_locked();
    }
    HANDLE th = g_writer.thread;
    HANDLE wk = g_writer.wake;
    if (th) InterlockedExchange(&g_writer.stop, 1);
    lock_leave();
    if (!th) return;
    SetEvent(wk);
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    CloseHandle(wk);
    lock_enter();
    g_writer.thread = NULL;
    g_writer.wake = NULL;
    InterlockedExchange(&g_writer.stop, 0);
    lock_leave();
}

void fv_load(int *sidebar_w) {
    fv_flush();
    lock_enter();
    tab_clear(&g_tab);
    deltas_clear(&g_deltas);
    g_writer.dirty_view = 0;
    g_writer.dirty_folders = false;
    InterlockedExchange(&g_writer.failed, 0);

    HANDLE mx = io_mutex_lock();
    read_view_file(&g_persisted, &g_sidebar_w, &g_file_icons);
    g_active = g_persisted;
    tab_load_file(&g_tab);
    io_mutex_unlock(mx);

    if (sidebar_w) *sidebar_w = g_sidebar_w;
    lock_leave();
}

fv_state fv_defaults(void) {
    lock_enter();
    fv_state s = g_active;
    lock_leave();
    return s;
}

void fv_set_sidebar_w(int w) {
    w = clamp_sb(w);
    lock_enter();
    if (w != g_sidebar_w) {
        g_sidebar_w = w;
        g_writer.dirty_view |= DIRTY_SB;
        wake_writer_locked();
    }
    lock_leave();
}

bool fv_file_icons_enabled(void) {
    lock_enter();
    bool enabled = g_file_icons;
    lock_leave();
    return enabled;
}

void fv_set_file_icons(bool enabled, void (*saved)(bool enabled)) {
    lock_enter();
    /* A peer window may have saved a different value since this process loaded. */
    g_file_icons = enabled;
    g_writer.icons_saved = saved;
    g_writer.dirty_view |= DIRTY_ICONS;
    wake_writer_locked();
    lock_leave();
}

void fv_override_default(float zv, float last_icon_v) {
    lock_enter();
    g_active.zv = clamp_zv(zv);
    g_active.last_icon_v = clamp_icon_v(last_icon_v);
    lock_leave();
}

fv_resolved fv_resolve(const char *loc_key) {
    wchar_t w[FS_WPATH_MAX];
    int wlen = 0;
    if (!canon_key(loc_key, w, FS_WPATH_MAX, &wlen, NULL, 0)) {
        lock_enter();
        fv_resolved r;
        memset(&r, 0, sizeof r);
        r.state = g_active;
        lock_leave();
        return r;
    }
    lock_enter();
    fv_resolved r = resolve_locked(w, wlen, true);
    lock_leave();
    return r;
}

void fv_set_view(const char *loc_key, float zv, float last_icon_v) {
    wchar_t w[FS_WPATH_MAX];
    char u8[FS_PATH_MAX * 3];
    int wlen = 0;
    if (!canon_key(loc_key, w, FS_WPATH_MAX, &wlen, u8, sizeof u8)) return;
    zv = clamp_zv(zv);
    last_icon_v = clamp_icon_v(last_icon_v);

    lock_enter();
    float iz_p = 0, il_p = 0, iz_a = 0, il_a = 0;
    inherit_view_locked(w, wlen, false, &iz_p, &il_p);
    inherit_view_locked(w, wlen, true, &iz_a, &il_a);
    bool matches_inh = near_f(zv, iz_p) && near_f(zv, iz_a);
    int idx = tab_find(&g_tab, w, wlen);
    if (matches_inh) {
        if (idx >= 0 && (g_tab.entries[idx].flags & FV_FLAG_VIEW)) {
            g_tab.entries[idx].flags &= ~(unsigned)FV_FLAG_VIEW;
            if (!g_tab.entries[idx].flags) tab_remove_at(&g_tab, idx);
            record_delta_locked(w, wlen, u8, FV_OP_CLEAR, 0, 0, FV_OP_NONE, 0, false, false);
            g_writer.dirty_folders = true;
            wake_writer_locked();
        }
    } else {
        idx = tab_touch_or_add(&g_tab, w, wlen, u8);
        if (idx >= 0) {
            bool changed = !(g_tab.entries[idx].flags & FV_FLAG_VIEW) ||
                           !near_f(g_tab.entries[idx].zv, zv) || !near_f(g_tab.entries[idx].last_icon_v, last_icon_v);
            g_tab.entries[idx].flags |= FV_FLAG_VIEW;
            g_tab.entries[idx].zv = zv;
            g_tab.entries[idx].last_icon_v = last_icon_v;
            if (changed) {
                record_delta_locked(w, wlen, u8, FV_OP_SET, zv, last_icon_v, FV_OP_NONE, 0, false, true);
                g_writer.dirty_folders = true;
                wake_writer_locked();
            }
        }
    }
    lock_leave();
}

void fv_set_sort(const char *loc_key, int sort_key, bool sort_desc) {
    wchar_t w[FS_WPATH_MAX];
    char u8[FS_PATH_MAX * 3];
    int wlen = 0;
    if (!canon_key(loc_key, w, FS_WPATH_MAX, &wlen, u8, sizeof u8)) return;
    sort_key = clamp_sort_key(sort_key);

    lock_enter();
    int ik = 0;
    bool id = false;
    inherit_sort_locked(w, wlen, false, &ik, &id);
    bool matches_inh = (sort_key == ik && sort_desc == id);
    int idx = tab_find(&g_tab, w, wlen);
    if (matches_inh) {
        if (idx >= 0 && (g_tab.entries[idx].flags & FV_FLAG_SORT)) {
            g_tab.entries[idx].flags &= ~(unsigned)FV_FLAG_SORT;
            if (!g_tab.entries[idx].flags) tab_remove_at(&g_tab, idx);
            record_delta_locked(w, wlen, u8, FV_OP_NONE, 0, 0, FV_OP_CLEAR, 0, false, false);
            g_writer.dirty_folders = true;
            wake_writer_locked();
        }
    } else {
        idx = tab_touch_or_add(&g_tab, w, wlen, u8);
        if (idx >= 0) {
            bool changed = !(g_tab.entries[idx].flags & FV_FLAG_SORT) ||
                           g_tab.entries[idx].sort_key != sort_key || g_tab.entries[idx].sort_desc != sort_desc;
            g_tab.entries[idx].flags |= FV_FLAG_SORT;
            g_tab.entries[idx].sort_key = sort_key;
            g_tab.entries[idx].sort_desc = sort_desc;
            if (changed) {
                record_delta_locked(w, wlen, u8, FV_OP_NONE, 0, 0, FV_OP_SET, sort_key, sort_desc, true);
                g_writer.dirty_folders = true;
                wake_writer_locked();
            }
        }
    }
    lock_leave();
}

void fv_set_as_default(const char *loc_key, fv_state s) {
    wchar_t w[FS_WPATH_MAX];
    char u8[FS_PATH_MAX * 3];
    int wlen = 0;
    bool has_loc = canon_key(loc_key, w, FS_WPATH_MAX, &wlen, u8, sizeof u8);

    lock_enter();
    g_persisted.zv = clamp_zv(s.zv);
    g_persisted.last_icon_v = clamp_icon_v(s.last_icon_v);
    g_writer.dirty_view |= DIRTY_VIEW;
    if (!has_loc || !is_date_virtual_w(w)) {
        g_persisted.sort_key = clamp_sort_key(s.sort_key);
        g_persisted.sort_desc = s.sort_desc;
        g_writer.dirty_view |= DIRTY_SORT;
    }
    g_active = g_persisted;

    if (has_loc) {
        int idx = tab_find(&g_tab, w, wlen);
        if (idx >= 0) {
            uint8_t vop = FV_OP_NONE, sop = FV_OP_NONE;
            if (g_tab.entries[idx].flags & FV_FLAG_VIEW) {
                float iz = 0, il = 0;
                inherit_view_locked(w, wlen, false, &iz, &il);
                if (near_f(g_tab.entries[idx].zv, iz)) {
                    g_tab.entries[idx].flags &= ~(unsigned)FV_FLAG_VIEW;
                    vop = FV_OP_CLEAR;
                }
            }
            if (g_tab.entries[idx].flags & FV_FLAG_SORT) {
                int ik = 0;
                bool id = false;
                inherit_sort_locked(w, wlen, false, &ik, &id);
                if (g_tab.entries[idx].sort_key == ik && g_tab.entries[idx].sort_desc == id) {
                    g_tab.entries[idx].flags &= ~(unsigned)FV_FLAG_SORT;
                    sop = FV_OP_CLEAR;
                }
            }
            if (!g_tab.entries[idx].flags) tab_remove_at(&g_tab, idx);
            if (vop != FV_OP_NONE || sop != FV_OP_NONE) {
                record_delta_locked(w, wlen, u8, vop, 0, 0, sop, 0, false, false);
                g_writer.dirty_folders = true;
            }
        }
    }
    wake_writer_locked();
    lock_leave();
}

fv_resolved fv_reset(const char *loc_key) {
    wchar_t w[FS_WPATH_MAX];
    char u8[FS_PATH_MAX * 3];
    int wlen = 0;
    if (!canon_key(loc_key, w, FS_WPATH_MAX, &wlen, u8, sizeof u8)) return fv_resolve(loc_key);
    lock_enter();
    int idx = tab_find(&g_tab, w, wlen);
    if (idx >= 0) {
        tab_remove_at(&g_tab, idx);
        record_delta_locked(w, wlen, u8, FV_OP_CLEAR, 0, 0, FV_OP_CLEAR, 0, false, false);
        g_writer.dirty_folders = true;
        wake_writer_locked();
    }
    fv_resolved r = resolve_locked(w, wlen, false);
    lock_leave();
    return r;
}

bool fv_take_save_error(void) { return InterlockedExchange(&g_writer.failed, 0) != 0; }

int fv_entry_count(void) {
    lock_enter();
    int n = g_tab.count;
    lock_leave();
    return n;
}

void fv_clear_all(void) {
    lock_enter();
    deltas_clear(&g_deltas);
    g_writer.dirty_view = 0;
    g_writer.dirty_folders = false;
    lock_leave();
    fv_flush();
    lock_enter();
    tab_clear(&g_tab);
    deltas_clear(&g_deltas);
    g_persisted = (fv_state){ (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
    g_active = g_persisted;
    g_sidebar_w = FV_SB_DEFAULT;
    g_file_icons = true;
    g_writer.dirty_view = 0;
    g_writer.dirty_folders = false;
    InterlockedExchange(&g_writer.failed, 0);
    lock_leave();
}
