/* Global default view/sort and per-folder overrides with nearest-ancestor inheritance.
 * Pure Win32 + C (no CUI) so console tests can exercise every path, inheritance and persistence edge case. */
#include <windows.h>
#include <process.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "folderview.h"

enum {
    FV_MAX = 512,
    FV_FLAG_VIEW = 1,
    FV_FLAG_SORT = 2,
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

static CRITICAL_SECTION g_lock;
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;

static fv_state g_persisted = { (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
static fv_state g_active = { (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
static int g_sidebar_w = FV_SB_DEFAULT;
static fv_entry g_entries[FV_MAX];
static int g_count;

static struct {
    HANDLE thread, wake;
    volatile LONG stop, failed;
    bool dirty_view, dirty_folders;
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

static fv_state place_default_locked(const wchar_t *w, bool use_active) {
    fv_state d = use_active ? g_active : g_persisted;
    if (is_date_virtual_w(w)) {
        d.sort_key = FS_SORT_MODIFIED;
        d.sort_desc = true;
    }
    return d;
}

static int find_exact_locked(const wchar_t *w, int wlen) {
    for (int i = 0; i < g_count; i++)
        if (same_wide(g_entries[i].wpath, g_entries[i].wlen, w, wlen)) return i;
    return -1;
}

static void inherit_view_locked(const wchar_t *w, int wlen, bool use_active, float *zv, float *last_icon_v) {
    int best = -1, best_len = -1;
    for (int i = 0; i < g_count; i++) {
        if ((g_entries[i].flags & FV_FLAG_VIEW) && g_entries[i].wlen > best_len &&
            is_strict_ancestor(g_entries[i].wpath, g_entries[i].wlen, w, wlen)) {
            best = i; best_len = g_entries[i].wlen;
        }
    }
    if (best >= 0) {
        *zv = g_entries[best].zv;
        *last_icon_v = g_entries[best].last_icon_v;
    } else {
        fv_state d = place_default_locked(w, use_active);
        *zv = d.zv;
        *last_icon_v = d.last_icon_v;
    }
}

static void inherit_sort_locked(const wchar_t *w, int wlen, bool use_active, int *key, bool *desc) {
    int best = -1, best_len = -1;
    for (int i = 0; i < g_count; i++) {
        if ((g_entries[i].flags & FV_FLAG_SORT) && g_entries[i].wlen > best_len &&
            is_strict_ancestor(g_entries[i].wpath, g_entries[i].wlen, w, wlen)) {
            best = i; best_len = g_entries[i].wlen;
        }
    }
    if (best >= 0) {
        *key = g_entries[best].sort_key;
        *desc = g_entries[best].sort_desc;
    } else {
        fv_state d = place_default_locked(w, use_active);
        *key = d.sort_key;
        *desc = d.sort_desc;
    }
}

static void free_entry(fv_entry *e) {
    free(e->path);
    free(e->wpath);
    memset(e, 0, sizeof *e);
}

static void remove_at_locked(int idx) {
    if (idx < 0 || idx >= g_count) return;
    free_entry(&g_entries[idx]);
    if (idx < g_count - 1) memmove(&g_entries[idx], &g_entries[idx + 1], (size_t)(g_count - idx - 1) * sizeof g_entries[0]);
    g_count--;
}

static int touch_or_add_locked(const wchar_t *w, int wlen, const char *u8) {
    int idx = find_exact_locked(w, wlen);
    if (idx >= 0) {
        if (idx < g_count - 1) {
            fv_entry tmp = g_entries[idx];
            memmove(&g_entries[idx], &g_entries[idx + 1], (size_t)(g_count - idx - 1) * sizeof g_entries[0]);
            g_entries[g_count - 1] = tmp;
            idx = g_count - 1;
        }
        return idx;
    }
    if (g_count == FV_MAX) remove_at_locked(0);
    char *up = _strdup(u8);
    wchar_t *wp = _wcsdup(w);
    if (!up || !wp) { free(up); free(wp); return -1; }
    fv_entry *e = &g_entries[g_count];
    memset(e, 0, sizeof *e);
    e->path = up;
    e->wpath = wp;
    e->wlen = wlen;
    e->zv = (float)FV_Z_MEDIUM;
    e->last_icon_v = (float)FV_Z_MEDIUM;
    e->sort_key = FS_SORT_NAME;
    return g_count++;
}

static fv_resolved resolve_locked(const wchar_t *w, int wlen) {
    fv_resolved r;
    memset(&r, 0, sizeof r);
    inherit_view_locked(w, wlen, true, &r.state.zv, &r.state.last_icon_v);
    inherit_sort_locked(w, wlen, true, &r.state.sort_key, &r.state.sort_desc);
    int idx = find_exact_locked(w, wlen);
    if (idx >= 0) {
        if (g_entries[idx].flags & FV_FLAG_VIEW) {
            r.state.zv = g_entries[idx].zv;
            r.state.last_icon_v = g_entries[idx].last_icon_v;
            r.own_view = true;
        }
        if (g_entries[idx].flags & FV_FLAG_SORT) {
            r.state.sort_key = g_entries[idx].sort_key;
            r.state.sort_desc = g_entries[idx].sort_desc;
            r.own_sort = true;
        }
    }
    fv_state def = place_default_locked(w, true);
    bool vdiff = !near_f(r.state.zv, def.zv);
    bool sdiff = !is_date_virtual_w(w) && (r.state.sort_key != def.sort_key || r.state.sort_desc != def.sort_desc);
    r.diff_default = vdiff || sdiff;
    return r;
}

/* ---- disk I/O on one debounced background writer thread ---- */

static bool settings_path(wchar_t *path, size_t cap, const wchar_t *name) {
    wchar_t root[FS_PATH_MAX];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", root, FS_PATH_MAX);
    if (!n || n >= FS_PATH_MAX) return false;
    swprintf_s(path, cap, L"%s\\dio-file-manager", root);
    CreateDirectoryW(path, NULL);
    swprintf_s(path, cap, L"%s\\dio-file-manager\\%s", root, name);
    return true;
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

static char *serialize_folders_locked(size_t *out_len) {
    size_t cap = 64 + (size_t)g_count * 128;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    size_t len = (size_t)snprintf(buf, cap, "fv-v1\n");
    for (int i = 0; i < g_count; i++) {
        const fv_entry *e = &g_entries[i];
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

static unsigned __stdcall writer_proc(void *unused) {
    (void)unused;
    for (;;) {
        WaitForSingleObject(g_writer.wake, INFINITE);
        /* A slider drag updates every frame: write once, 300 ms after it stops moving (or immediately on exit). */
        while (!InterlockedCompareExchange(&g_writer.stop, 0, 0) &&
               WaitForSingleObject(g_writer.wake, 300) != WAIT_TIMEOUT) {}
        for (;;) {
            bool do_view = false, do_folders = false;
            char view_buf[128] = "";
            size_t view_len = 0, fold_len = 0;
            char *fold_buf = NULL;
            bool oom = false;

            lock_enter();
            do_view = g_writer.dirty_view;
            do_folders = g_writer.dirty_folders;
            if (do_view) {
                g_writer.dirty_view = false;
                int n = snprintf(view_buf, sizeof view_buf, "view-v2 %.3f %.3f %d\nsort %d %d\n",
                                 g_persisted.zv, g_persisted.last_icon_v, g_sidebar_w,
                                 g_persisted.sort_key, g_persisted.sort_desc ? 1 : 0);
                view_len = n > 0 ? (size_t)n : 0;
            }
            if (do_folders) {
                g_writer.dirty_folders = false;
                fold_buf = serialize_folders_locked(&fold_len);
                if (!fold_buf) oom = true;
            }
            lock_leave();

            if (!do_view && !do_folders) break;
            if (oom) { InterlockedExchange(&g_writer.failed, 1); continue; }

            char delay[16];
            if (GetEnvironmentVariableA("DFM_TEST_VIEW_SAVE_DELAY_MS", delay, sizeof delay)) Sleep((DWORD)atoi(delay));

            bool ok = true;
            if (do_view) {
                bool vok = false;
                for (int t = 0; t < 4 && !vok; t++) {
                    if (t) Sleep(40);
                    vok = write_text_atomic(L"view.txt", L"view.tmp", view_buf, view_len);
                }
                if (!vok) ok = false;
            }
            if (do_folders) {
                bool fok = false;
                for (int t = 0; t < 4 && !fok; t++) {
                    if (t) Sleep(40);
                    fok = write_text_atomic(L"folder-views.txt", L"folder-views.tmp", fold_buf, fold_len);
                }
                free(fold_buf);
                if (!fok) ok = false;
            }
            if (!ok) InterlockedExchange(&g_writer.failed, 1);
        }
        lock_enter();
        bool done = InterlockedCompareExchange(&g_writer.stop, 0, 0) != 0 && !g_writer.dirty_view && !g_writer.dirty_folders;
        lock_leave();
        if (done) return 0;
    }
}

static void queue_save_locked(bool view_file, bool folders_file) {
    if (view_file) g_writer.dirty_view = true;
    if (folders_file) g_writer.dirty_folders = true;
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

static void clear_entries_locked(void) {
    for (int i = 0; i < g_count; i++) free_entry(&g_entries[i]);
    g_count = 0;
}

static void load_folder_views_locked(void) {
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
        if (sscanf(line, "%u %f %f %d %d", &flags, &zv, &icon, &sk, &sd) != 5) continue;
        flags &= (FV_FLAG_VIEW | FV_FLAG_SORT);
        if (!flags) continue;
        if (!(zv >= 0.0f && zv <= (float)(FV_Z_COUNT - 1))) continue;
        if (!(icon >= (float)FV_Z_SMALL && icon <= (float)(FV_Z_COUNT - 1))) continue;
        if (sk < FS_SORT_NAME || sk > FS_SORT_TYPE || (sd != 0 && sd != 1)) continue;
        wchar_t w[FS_WPATH_MAX];
        char u8[FS_PATH_MAX * 3];
        int wlen = 0;
        if (!canon_key(tab + 1, w, FS_WPATH_MAX, &wlen, u8, sizeof u8)) continue;
        int idx = touch_or_add_locked(w, wlen, u8);
        if (idx < 0) continue;
        g_entries[idx].flags = flags;
        g_entries[idx].zv = zv;
        g_entries[idx].last_icon_v = icon;
        g_entries[idx].sort_key = sk;
        g_entries[idx].sort_desc = sd != 0;
    }
    fclose(f);
}

void fv_load(int *sidebar_w) {
    fv_flush();
    lock_enter();
    clear_entries_locked();
    g_persisted = (fv_state){ (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
    g_sidebar_w = FV_SB_DEFAULT;
    g_writer.dirty_view = false;
    g_writer.dirty_folders = false;
    InterlockedExchange(&g_writer.failed, 0);

    wchar_t path[FS_PATH_MAX];
    if (settings_path(path, FS_PATH_MAX, L"view.txt")) {
        FILE *f = _wfopen(path, L"rb");
        if (f) {
            char line[256];
            if (fgets(line, sizeof line, f)) {
                float zv = 0, icon = 0;
                int stop = 0, istop = 0, sw = 0;
                int got = sscanf(line, "view-v2 %f %f %d", &zv, &icon, &sw);
                if (got >= 2 && zv >= 0.0f && zv <= (float)(FV_Z_COUNT - 1) && icon >= (float)FV_Z_SMALL && icon <= (float)(FV_Z_COUNT - 1)) {
                    g_persisted.zv = zv;
                    g_persisted.last_icon_v = icon;
                    if (got == 3 && sw >= FV_SB_MIN && sw <= FV_SB_MAX) g_sidebar_w = sw;
                } else if (sscanf(line, "view-v1 %d %d", &stop, &istop) == 2 &&
                           stop >= 0 && stop < FV_Z_COUNT && istop >= FV_Z_SMALL && istop < FV_Z_COUNT) {
                    g_persisted.zv = (float)stop;
                    g_persisted.last_icon_v = (float)istop;
                }
            }
            if (fgets(line, sizeof line, f)) {
                int sk = 0, sd = 0;
                if (sscanf(line, "sort %d %d", &sk, &sd) == 2 && sk >= FS_SORT_NAME && sk <= FS_SORT_TYPE && (sd == 0 || sd == 1)) {
                    g_persisted.sort_key = sk;
                    g_persisted.sort_desc = sd != 0;
                }
            }
            fclose(f);
        }
    }
    g_active = g_persisted;
    load_folder_views_locked();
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
        queue_save_locked(true, false);
    }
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
    fv_resolved r = resolve_locked(w, wlen);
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
    int idx = find_exact_locked(w, wlen);
    if (matches_inh) {
        if (idx >= 0 && (g_entries[idx].flags & FV_FLAG_VIEW)) {
            g_entries[idx].flags &= ~(unsigned)FV_FLAG_VIEW;
            if (!g_entries[idx].flags) remove_at_locked(idx);
            queue_save_locked(false, true);
        }
    } else {
        idx = touch_or_add_locked(w, wlen, u8);
        if (idx >= 0) {
            bool changed = !(g_entries[idx].flags & FV_FLAG_VIEW) ||
                           !near_f(g_entries[idx].zv, zv) || !near_f(g_entries[idx].last_icon_v, last_icon_v);
            g_entries[idx].flags |= FV_FLAG_VIEW;
            g_entries[idx].zv = zv;
            g_entries[idx].last_icon_v = last_icon_v;
            if (changed) queue_save_locked(false, true);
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
    int idx = find_exact_locked(w, wlen);
    if (matches_inh) {
        if (idx >= 0 && (g_entries[idx].flags & FV_FLAG_SORT)) {
            g_entries[idx].flags &= ~(unsigned)FV_FLAG_SORT;
            if (!g_entries[idx].flags) remove_at_locked(idx);
            queue_save_locked(false, true);
        }
    } else {
        idx = touch_or_add_locked(w, wlen, u8);
        if (idx >= 0) {
            bool changed = !(g_entries[idx].flags & FV_FLAG_SORT) ||
                           g_entries[idx].sort_key != sort_key || g_entries[idx].sort_desc != sort_desc;
            g_entries[idx].flags |= FV_FLAG_SORT;
            g_entries[idx].sort_key = sort_key;
            g_entries[idx].sort_desc = sort_desc;
            if (changed) queue_save_locked(false, true);
        }
    }
    lock_leave();
}

void fv_set_as_default(const char *loc_key, fv_state s) {
    wchar_t w[FS_WPATH_MAX];
    int wlen = 0;
    bool has_loc = canon_key(loc_key, w, FS_WPATH_MAX, &wlen, NULL, 0);

    lock_enter();
    g_persisted.zv = clamp_zv(s.zv);
    g_persisted.last_icon_v = clamp_icon_v(s.last_icon_v);
    if (!has_loc || !is_date_virtual_w(w)) {
        g_persisted.sort_key = clamp_sort_key(s.sort_key);
        g_persisted.sort_desc = s.sort_desc;
    }
    g_active = g_persisted;

    bool fold_changed = false;
    if (has_loc) {
        int idx = find_exact_locked(w, wlen);
        if (idx >= 0) {
            if (g_entries[idx].flags & FV_FLAG_VIEW) {
                float iz = 0, il = 0;
                inherit_view_locked(w, wlen, false, &iz, &il);
                if (near_f(g_entries[idx].zv, iz)) {
                    g_entries[idx].flags &= ~(unsigned)FV_FLAG_VIEW;
                    fold_changed = true;
                }
            }
            if (g_entries[idx].flags & FV_FLAG_SORT) {
                int ik = 0;
                bool id = false;
                inherit_sort_locked(w, wlen, false, &ik, &id);
                if (g_entries[idx].sort_key == ik && g_entries[idx].sort_desc == id) {
                    g_entries[idx].flags &= ~(unsigned)FV_FLAG_SORT;
                    fold_changed = true;
                }
            }
            if (!g_entries[idx].flags) {
                remove_at_locked(idx);
                fold_changed = true;
            }
        }
    }
    queue_save_locked(true, fold_changed);
    lock_leave();
}

fv_resolved fv_reset(const char *loc_key) {
    wchar_t w[FS_WPATH_MAX];
    int wlen = 0;
    if (!canon_key(loc_key, w, FS_WPATH_MAX, &wlen, NULL, 0)) return fv_resolve(loc_key);
    lock_enter();
    int idx = find_exact_locked(w, wlen);
    if (idx >= 0) {
        remove_at_locked(idx);
        queue_save_locked(false, true);
    }
    fv_resolved r = resolve_locked(w, wlen);
    lock_leave();
    return r;
}

bool fv_take_save_error(void) { return InterlockedExchange(&g_writer.failed, 0) != 0; }

int fv_entry_count(void) {
    lock_enter();
    int n = g_count;
    lock_leave();
    return n;
}

void fv_clear_all(void) {
    fv_flush();
    lock_enter();
    clear_entries_locked();
    g_persisted = (fv_state){ (float)FV_Z_MEDIUM, (float)FV_Z_MEDIUM, FS_SORT_NAME, false };
    g_active = g_persisted;
    g_sidebar_w = FV_SB_DEFAULT;
    g_writer.dirty_view = false;
    g_writer.dirty_folders = false;
    InterlockedExchange(&g_writer.failed, 0);
    lock_leave();
}
