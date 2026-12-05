/* Actions on files: context menus, rename and new-folder popovers, clipboard, trash with undo,
   the running-job button and its dialogs. The work itself is in ops, clip, trash and shell. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "ui_motion.h"
#include "fresh.h"
#include "dlgtext.h"
#include "ops.h"
#include "clip.h"
#include "trash.h"
#include "shell.h"
#include "starred.h"
#include "sidebar.h"
#include "views.h"
#include "recent.h"
#include "shortcut.h"

enum { POP_NONE = 0, POP_RENAME, POP_NEWDIR };

typedef struct file_job {
    struct file_job *next;
    char listed[1024];   /* the file whose start the folder listing last showed */
    double listed_t, again;   /* again: relist once more, in case the temp file was made after the first listing */
    bool waited;              /* a conflict question was open: the file starts after it is answered */
    ops_job *job;
    ops_state st;
    ops_kind kind;
    char title[320], dir[FS_PATH_MAX], src[FS_PATH_MAX], first[800];   /* dir: the folder the job writes into; src: the folder the first source sat in */   /* the whole leaf: 255 UTF-16 units are at most 765 bytes */
    int n, id;
    DWORD clipboard_sequence;
    cui_rect cancel_rect;
} file_job;

static struct {
    file_job *jobs, *conflict;
    int serial;
    bool conflict_open, apply_all, job_pop_open;
    bool batch_ok, batch_failed;   /* since the header last had no job: one ended well / one failed (a cancelled one counts as neither) */
    cui_status job_mark;           /* the check or cross the header holds after the last job */
    double ring_since;             /* when the busy ring first showed in this run of jobs; 0 while none runs */
    int mark_serial;               /* each mark starts its own CUI status spinner */
    cui_rect job_rect, conflict_buttons[3], delete_buttons[2], pop_create, pop_cancel;
    char dialog_text[700];   /* the text the last "Cannot move file to trash" dialog showed; for the test snapshot */
    HANDLE recent_thread;
    char **recent_paths;
    size_t recent_n;
    HRESULT recent_hr;
    volatile LONG recent_done;

    int pop;                       /* POP_* currently shown */
    int want_pop;                  /* POP_* to open at the next anchor */
    int pop_frames;
    int pop_serial;                /* counts the boxes opened: each one has a field of its own, see name_popover */
    char name[300], orig[300], target[FS_PATH_MAX];
    int sel_a, sel_b;              /* byte range selected when the popover opens */

    bool delete_open, delete_focus;
    char delete_title[300];
    char **delete_paths;
    size_t delete_n;

    int undo_toast;
    HANDLE undo_thread;
    volatile LONG undo_state;      /* 0 idle, 1 running, 2 done */
    HRESULT undo_hr;

    char reselect[1024];     /* a listed name: as long as the listing allows */

    bool shell_allowed, shell_direct;
    unsigned shell_gen;
    bool ctx_item;                 /* the open context menu is the item menu */
    shortcut_job *lnk_read;        /* the shortcut under the open item menu: where it points */
    shortcut_job *lnk_check;       /* Open File Location was chosen: does the target exist */
    unsigned lnk_gen;              /* the listing it was chosen on: a late answer must not move the window from another one */
    bool lnk_searching;
    char lnk_query[256];
    bool reselect_reveal;          /* the item to reselect also scrolls into view (Open File Location) */
    unsigned reselect_gen;         /* ...and belongs to the listing of that navigation only */
    const char *lnk_last;          /* "opened" or "missing": the last answer, for the test state */
} G = { .undo_toast = -1 };

/* ---- small helpers ---- */

static HWND hwnd(void) { return (HWND)A.hwnd; }

static void error_text(DWORD code, const char *path, char *out, size_t cap) {
    wchar_t msg[256] = L"";
    if ((code >> 16) == 0x8007) code &= 0xFFFF;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, msg, 255, NULL);
    while (n && (msg[n - 1] == L'\r' || msg[n - 1] == L'\n' || msg[n - 1] == L' ' || msg[n - 1] == L'.')) msg[--n] = 0;
    char m[512];
    if (!n || !fs_w_to_u8(msg, m, sizeof m)) snprintf(m, sizeof m, "Error %lu", (unsigned long)code);
    const char *leaf = path ? strrchr(path, '\\') : NULL;
    leaf = leaf ? leaf + 1 : path;
    if (leaf && leaf[0]) {
        char tail[520];
        snprintf(tail, sizeof tail, ": %s", m);
        dlg_quoted_leaf(leaf, tail, out, cap);   /* a long name is shortened at whole characters, never the message */
    } else snprintf(out, cap, "%s", m);
}

static void toast_error(const char *title, DWORD code, const char *path) {
    char d[DLG_TOAST_DESC_CAP];   /* CUI keeps 255 bytes of a description */
    error_text(code, path, d, sizeof d);
    cui_toast(A.ui, title, .description = d, .tone = CUI_TONE_DANGER, .duration = 7);
}

static bool files_view(void) { return A.loc != LOC_OTHER && A.loc != LOC_TRASH && A.loc != LOC_FRESH && A.list && fs_list_state(A.list) == FS_DONE; }
void act_reselect(const char *name) { snprintf(G.reselect, sizeof G.reselect, "%s", name); G.reselect_reveal = false; }
static bool in_folder(void) { return A.loc == LOC_FOLDER && !A.searching && A.list && fs_list_state(A.list) == FS_DONE; }

static int first_selected(void) {
    for (int i = 0; i < A.vis_n; i++) if (A.sel[i]) return i;
    return -1;
}

/* Absolute paths of the selection; free with free_paths. */
static char **selected_paths(size_t *n) {
    size_t count = 0;
    for (int i = 0; i < A.vis_n; i++) if (A.sel[i] && !(app_item(i)->flags & FS_INCOMING)) count++;
    char **p = calloc(count + 1, sizeof *p);
    size_t k = 0;
    for (int i = 0; p && k < count && i < A.vis_n; i++) if (A.sel[i] && !(app_item(i)->flags & FS_INCOMING)) {   /* a file still copying is not there yet */
        p[k] = malloc(FS_PATH_MAX);
        if (!p[k]) break;
        app_path_of(i, p[k], FS_PATH_MAX);
        k++;
    }
    *n = k;
    return p;
}

static void free_paths(char **p, size_t n) {
    if (!p) return;
    for (size_t i = 0; i < n; i++) free(p[i]);
    free(p);
}

static void name_of(const char *path, char *out, size_t cap) {
    const char *l = strrchr(path, '\\');
    snprintf(out, cap, "%s", l ? l + 1 : path);
}

static bool exists_path(const char *dir, const char *name) {
    char p[FS_PATH_MAX];
    size_t l = strlen(dir);
    snprintf(p, sizeof p, "%s%s%s", dir, (l && dir[l - 1] == '\\') ? "" : "\\", name);
    wchar_t w[FS_WPATH_MAX];
    return fs_u8_to_w_long(p, w, FS_WPATH_MAX) && GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
}

/* ---- jobs ---- */

static bool start_job(ops_kind kind, char **paths, size_t n, const char *dest, const char *name, const char *title) {
    ui_crash_note(CR_JOB_START, (uint16_t)kind, (uint16_t)(n > 65535 ? 65535 : n));
    file_job *j = calloc(1, sizeof *j);
    if (!j) { toast_error(title, ERROR_NOT_ENOUGH_MEMORY, NULL); return false; }
    j->job = ops_start(kind, (const char *const *)paths, n, dest, name);
    if (!j->job) { free(j); toast_error(title, GetLastError(), n ? paths[0] : name); return false; }
    j->kind = kind;
    j->clipboard_sequence = GetClipboardSequenceNumber();
    j->n = (int)n;
    j->id = ++G.serial;
    snprintf(j->title, sizeof j->title, "%s", title);
    snprintf(j->dir, sizeof j->dir, "%s", dest ? dest : A.path);
    if (n) {
        name_of(paths[0], j->first, sizeof j->first);
        snprintf(j->src, sizeof j->src, "%s", paths[0]);
        char *cut = strrchr(j->src, '\\');
        if (cut) *cut = 0;
    }
    file_job **tail = &G.jobs;
    while (*tail) tail = &(*tail)->next;
    *tail = j;
    return true;
}

static DWORD WINAPI undo_proc(LPVOID unused) {
    crash_thread_init();
    (void)unused;
    G.undo_hr = trash_undo();
    InterlockedExchange(&G.undo_state, 2);
    return 0;
}

static void start_undo(void) {
    if (InterlockedCompareExchange(&G.undo_state, 1, 0) == 0) G.undo_thread = CreateThread(NULL, 0, undo_proc, NULL, 0, NULL);
}

/* Empties the clipboard only if it still holds what this job's cut put there. clip_open may wait while another
   program has the clipboard, and that program can replace its contents meanwhile, so the check is made once the
   clipboard is open: nobody can change it from then until CloseClipboard. */
static void clear_cut_clipboard(DWORD sequence) {
    if (!sequence) return;   /* a dropped move cut nothing: the clipboard is not ours to empty */
    if (!clip_open(hwnd())) return;
    if (GetClipboardSequenceNumber() == sequence) EmptyClipboard();
    CloseClipboard();
}

/* The shown folder is the one a copy or move pastes into, or a folder inside it (a pasted folder being filled). */
static bool shows_receiving(const file_job *j) {
    size_t n = strlen(j->dir);
    if (_strnicmp(j->dir, A.path, n) != 0) return false;
    return A.path[n] == 0 || A.path[n] == '\\' || (n > 0 && j->dir[n - 1] == '\\');
}

/* Two folder paths are the same folder (case and a trailing backslash do not matter). */
static bool same_dir(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    while (la && a[la - 1] == '\\') la--;
    while (lb && b[lb - 1] == '\\') lb--;
    return la == lb && _strnicmp(a, b, la) == 0;
}

static void job_done(file_job *j) {
    ui_crash_note(CR_JOB_DONE, (uint16_t)j->kind, (uint16_t)(j->st.errors != 0 || j->st.cancelled));
    unsigned errors = j->st.errors;
    DWORD code = j->st.error_code;
    char epath[FS_PATH_MAX];
    snprintf(epath, sizeof epath, "%s", j->st.error_path);
    bool cancelled = j->st.cancelled;
    if (!cancelled) { if (errors) G.batch_failed = true; else G.batch_ok = true; }
    ops_kind kind = j->kind;
    unsigned trashed = j->st.trashed;
    ops_free(j->job);
    if (G.conflict == j) { G.conflict = NULL; G.conflict_open = false; }
    if (errors) {
        char t[DLG_TOAST_TITLE_CAP];   /* CUI keeps 127 bytes of a title */
        snprintf(t, sizeof t, errors > 1 ? "%s: %u problems" : "%s failed", j->title, errors);
        toast_error(t, code, epath);
    }
    if (kind == OPS_MOVE && !errors && !cancelled) clear_cut_clipboard(j->clipboard_sequence);
    if (kind == OPS_TRASH && trashed) {   /* only what reached the bin can be undone, also after a later failure or Cancel */
        char t[DLG_TOAST_TITLE_CAP];   /* the name gives way so " moved to Trash" fits what CUI keeps */
        if (j->n == 1) dlg_quoted_leaf(j->first, " moved to Trash", t, sizeof t);
        else snprintf(t, sizeof t, trashed == 1 ? "%u item moved to Trash" : "%u items moved to Trash", trashed);
        G.undo_toast = cui_toast(A.ui, t, .action = "Undo", .show_timer = true, .duration = 8);
    }
    /* a move (a drop on a folder, Recent, Starred or a search result too) takes its items from where the window may be showing them */
    bool left_view = kind == OPS_MOVE && A.loc != LOC_OTHER && (A.loc != LOC_FOLDER || A.searching || same_dir(j->src, A.path));
    if ((strcmp(j->dir, A.path) == 0 || ((kind == OPS_COPY || kind == OPS_MOVE) && A.loc == LOC_FOLDER && shows_receiving(j)) || left_view) && A.loc != LOC_OTHER) {
        if (A.searching && (kind == OPS_TRASH || kind == OPS_MOVE)) fsearch_refresh();
        else if ((kind == OPS_COPY || kind == OPS_MOVE) && A.loc == LOC_FOLDER && !A.searching && A.list && fs_list_state(A.list) != FS_FAILED) app_reload_after_job();   /* the open folder stays as it is while it takes the new list */
        else app_reload();
    }
    views_refresh_trash_count(A.hwnd);
}

/* ---- commands ---- */

static void do_copy(bool cut) {
    if (!files_view() || A.sel_n == 0) return;
    size_t n;
    char **p = selected_paths(&n);
    DWORD e = p ? clip_write(hwnd(), (const char *const *)p, n, cut) : ERROR_NOT_ENOUGH_MEMORY;
    if (e) toast_error(cut ? "Could not cut" : "Could not copy", e, n ? p[0] : NULL);
    free_paths(p, n);
}

static void do_paste(void) {
    if (!in_folder()) return;
    clip_files f = { 0 };
    DWORD e = clip_read(hwnd(), &f);
    if (e == ERROR_SUCCESS && f.count) {
        start_job(f.cut ? OPS_MOVE : OPS_COPY, f.paths, f.count, A.path, NULL, f.cut ? "Moving files" : "Copying files");
    } else if (e && e != ERROR_NO_MORE_ITEMS && e != ERROR_CLIPBOARD_NOT_OPEN && e != ERROR_NOT_FOUND && e != ERROR_FILE_NOT_FOUND) {
        toast_error("Could not paste", e, NULL);
    }
    clip_free(&f);
}

/* ---- drag and drop (ui_dnd.c decides; the work goes through the same jobs as paste) ---- */

char **act_selected_paths(size_t *n) { return selected_paths(n); }
void act_free_paths(char **p, size_t n) { free_paths(p, n); }

/* Files dropped on the shown folder, a folder or a sidebar place: copy or move them into dest, or (dest NULL) into the Recycle Bin. */
bool act_drop_files(char **paths, size_t n, const char *dest, bool move) {
    if (!n || !act_drop_allowed()) return false;
    bool ok = dest ? start_job(move ? OPS_MOVE : OPS_COPY, paths, n, dest, NULL, move ? "Moving files" : "Copying files")
                   : start_job(OPS_TRASH, paths, n, NULL, NULL, "Moving to Trash");
    if (ok) { file_job *j = G.jobs; while (j->next) j = j->next; j->clipboard_sequence = 0; }
    return ok;
}

bool act_drop_allowed(void) { return !act_modal_open() && !views_modal_open(); }

static DWORD WINAPI remove_recent_proc(LPVOID unused) {
    crash_thread_init();
    (void)unused;
    G.recent_hr = recent_remove((const char *const *)G.recent_paths, G.recent_n);
    InterlockedExchange(&G.recent_done, 1);
    return 0;
}

static void remove_recent(void) {
    if (G.recent_thread || A.loc != LOC_RECENT || !A.sel_n) return;
    G.recent_paths = selected_paths(&G.recent_n);
    if (!G.recent_paths || G.recent_n != (size_t)A.sel_n) {
        free_paths(G.recent_paths, G.recent_n); G.recent_paths = NULL;
        toast_error("Could not remove from Recent", ERROR_NOT_ENOUGH_MEMORY, NULL); return;
    }
    G.recent_thread = CreateThread(NULL, 0, remove_recent_proc, NULL, 0, NULL);
    if (!G.recent_thread) {
        toast_error("Could not remove from Recent", GetLastError(), NULL);
        free_paths(G.recent_paths, G.recent_n); G.recent_paths = NULL;
    }
}

/* Just Made: a row is a group, not a folder to delete: only the files that arrived in it go to the Recycle Bin (one job, one Undo). */
void act_trash_groups(void) {
    if (A.loc != LOC_FRESH || A.sel_n == 0 || !A.list || fs_list_state(A.list) != FS_DONE) return;
    char **all = NULL;
    size_t total = 0, cap = 0;
    if (!act_jobs_active()) fresh_armed_clear();   /* a job still running keeps asking for the files it was handed: only an idle moment forgets them */
    for (int i = 0; i < A.vis_n; i++) {
        if (!A.sel[i]) continue;
        char **p; int n = fresh_group_files(fs_extra(A.list, app_item(i)->path_off), app_item(i)->mtime, &p);
        for (int k = 0; k < n; k++) {
            if (total == cap) {
                cap = cap ? cap * 2 : 256;
                char **np = realloc(all, cap * sizeof *np);
                if (!np) { for (; k < n; k++) free(p[k]); free(p); free_paths(all, total); return; }   /* out of memory: trash nothing */
                all = np;
            }
            all[total++] = p[k];   /* the strings move to `all`; only the array is freed */
        }
        free(p);
    }
    if (total) { fresh_force_refresh(); ops_next_trash_guard(fresh_trash_guard); start_job(OPS_TRASH, all, total, NULL, NULL, "Moving to Trash"); ops_next_trash_guard(NULL); }
    free_paths(all, total);
}

static void do_trash(bool keyboard) {
    if (A.loc == LOC_FRESH) { act_trash_groups(); return; }
    if (A.loc == LOC_TRASH) { views_ask_delete(keyboard); return; }
    if (!files_view() || A.sel_n == 0 || A.loc == LOC_RECENT) return;
    size_t n;
    char **p = selected_paths(&n);
    if (p && n) start_job(OPS_TRASH, p, n, NULL, NULL, "Moving to Trash");
    free_paths(p, n);
}

void act_trash_selection(void) { do_trash(false); }

/* Move to Trash for one named file, whatever the selection holds now. The
 * caller verified this exact file (Ghost's Why card); the selection may have
 * moved on since. */
void act_trash_path(const char *dir, const char *name) {
    if (!dir || !name || !name[0] || A.loc == LOC_TRASH || A.loc == LOC_RECENT) return;
    size_t len = strlen(dir) + strlen(name) + 2;
    char *full = malloc(len);
    if (!full) return;
    snprintf(full, len, "%s\\%s", dir, name);
    char *paths[1] = { full };
    start_job(OPS_TRASH, paths, 1, NULL, NULL, "Moving to Trash");
    free(full);   /* start_job copies the paths: the job owns its own copies */
}

static void ask_delete_forever(void) {
    if (A.loc == LOC_TRASH) { views_ask_delete(true); return; }
    if (!files_view() || A.sel_n == 0 || A.loc == LOC_RECENT) return;
    free_paths(G.delete_paths, G.delete_n);
    G.delete_paths = selected_paths(&G.delete_n);
    if (G.delete_n == 1) {
        char nm[260];
        dlg_short_leaf(G.delete_paths[0], nm, sizeof nm);
        snprintf(G.delete_title, sizeof G.delete_title, "Delete \xE2\x80\x9C%s\xE2\x80\x9D Permanently?", nm);
    } else snprintf(G.delete_title, sizeof G.delete_title, "Delete %d Items Permanently?", (int)G.delete_n);
    G.delete_open = G.delete_focus = true;
    ui_delete_prompt_started(A.ui);
}

void app_open_vis(int i) {
    if (i < 0 || i >= A.vis_n || A.loc == LOC_TRASH || (app_item(i)->flags & FS_INCOMING)) return;
    char p[FS_PATH_MAX];
    app_path_of(i, p, sizeof p);
    if (app_item(i)->flags & FS_DIR) { app_navigate(p); return; }
    HRESULT hr = shell_open(hwnd(), p);
    if (FAILED(hr)) toast_error("Could not open the file", (DWORD)hr, p);
}

static void open_selected(void) {
    if (A.sel_n == 1) { app_open_vis(first_selected()); return; }
    size_t n, unassoc_n = 0;
    char *first_target = NULL;
    const char *unassociated = NULL, *failed = NULL;
    HRESULT error = S_OK;
    char **paths = selected_paths(&n);
    for (size_t i = 0; i < n; i++) if (!fs_is_dir(paths[i])) {
        char *target;
        HRESULT hr = shell_open_no_fallback(hwnd(), paths[i], &target);
        if (hr == HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)) {
            if (unassoc_n++ == 0) {
                first_target = target; target = NULL;
                unassociated = first_target ? first_target : paths[i];
            }
        } else if (FAILED(hr) && !failed) { failed = paths[i]; error = hr; }
        free(target);
    }
    if (unassoc_n == 1) {
        HRESULT hr = shell_open_with(hwnd(), unassociated);
        if (FAILED(hr) && !failed) { failed = unassociated; error = hr; }
    } else if (unassoc_n > 1) {
        char detail[96];
        snprintf(detail, sizeof detail, "%zu files have no default app. Open one file to choose an app.", unassoc_n);
        cui_toast(A.ui, "No default app", .description = detail, .tone = CUI_TONE_WARNING, .duration = 7);
    }
    if (failed) toast_error("Could not open the file", (DWORD)error, failed);
    free(first_target);
    free_paths(paths, n);
}

static void report(HRESULT hr, const char *title, const char *path) {
    if (FAILED(hr)) toast_error(title, (DWORD)hr, path);
}

static void open_with(void) {
    int i = first_selected();
    char p[FS_PATH_MAX];
    if (i < 0) return;
    app_path_of(i, p, sizeof p);
    report(shell_open_with(hwnd(), p), "Could not open", p);
}

/* ---- Open File Location: the folder that holds what a shortcut points to ---- */

/* The shortcut is read on a worker. The menu opens at once when the read is quick (up to 100 ms of waiting);
 * a slower read adds the item to the open menu when it finishes. */
static void lnk_menu_open(void) {
    shortcut_release(G.lnk_read);
    G.lnk_read = NULL;
    int i = A.sel_n == 1 ? first_selected() : -1;
    if (i < 0 || (app_item(i)->flags & FS_DIR) || _stricmp(fs_ext_of(app_item_name(i)), "lnk") != 0) return;
    char p[FS_PATH_MAX];
    app_path_of(i, p, sizeof p);
    G.lnk_read = shortcut_read_start(p);
    /* The completed read adds its row without holding the UI thread. */
}

/* The item shows for exactly one .lnk that has a file path (not a Store app, a Control Panel item or a web address). */
static bool lnk_item_shown(void) {
    if (!G.lnk_read || !shortcut_done(G.lnk_read) || !shortcut_target(G.lnk_read)[0]) return false;
    int i = A.sel_n == 1 ? first_selected() : -1;
    char p[FS_PATH_MAX];
    if (i < 0) return false;
    app_path_of(i, p, sizeof p);
    return !strcmp(p, shortcut_input(G.lnk_read));
}

static void open_file_location(void) {
    if (!G.lnk_read || !shortcut_done(G.lnk_read) || !shortcut_target(G.lnk_read)[0]) return;
    shortcut_release(G.lnk_check);
    G.lnk_check = shortcut_check_start(shortcut_target(G.lnk_read));
    G.lnk_gen = A.nav_gen; G.lnk_searching = A.searching;
    snprintf(G.lnk_query, sizeof G.lnk_query, "%s", A.search);
    if (!G.lnk_check) cui_toast(A.ui, "Can't find the item this shortcut points to.", .tone = CUI_TONE_DANGER, .duration = 7);
}

/* Every frame: when the target answered, open its folder with it selected, or say it is gone. */
static void lnk_poll(void) {
    if (!G.lnk_check) return;
    if (!shortcut_done(G.lnk_check)) { cui_request_wakeup(A.ui, 0.05f); return; }
    shortcut_job *j = G.lnk_check;
    G.lnk_check = NULL;
    bool same_place = G.lnk_gen == A.nav_gen && G.lnk_searching == A.searching && !strcmp(G.lnk_query, A.search);
    if (!same_place) { shortcut_release(j); return; }   /* the user went elsewhere, left and came back, or searched, while an offline path was slow */
    G.lnk_last = shortcut_exists(j) ? "opened" : "missing";
    if (!shortcut_exists(j)) {
        cui_toast(A.ui, "Can't find the item this shortcut points to.", .tone = CUI_TONE_DANGER, .duration = 7);
    } else {
        char folder[FS_PATH_MAX], leaf[FS_PATH_MAX];
        shortcut_place(shortcut_input(j), folder, sizeof folder, leaf, sizeof leaf);
        unsigned gen = A.nav_gen;
        app_navigate(folder);
        if (leaf[0] && A.nav_gen != gen) { act_reselect(leaf); G.reselect_reveal = true; G.reselect_gen = A.nav_gen; }   /* only when the folder opened: the pick waits for its listing */
    }
    shortcut_release(j);
}

static void copy_path(void) {
    int i = first_selected();
    char p[FS_PATH_MAX];
    if (i < 0) return;
    app_path_of(i, p, sizeof p);
    report(shell_copy_path(hwnd(), p), "Could not copy the path", p);
}

static void properties(bool item) {
    int i = item ? first_selected() : -1;
    char p[FS_PATH_MAX];
    if (item && i < 0) return;
    if (item) app_path_of(i, p, sizeof p); else snprintf(p, sizeof p, "%s", A.path);
    report(shell_properties(hwnd(), p), "Could not show properties", p);
}

static void begin_popover(int pop, const char *name, const char *target, int sel_a, int sel_b) {
    snprintf(G.name, sizeof G.name, "%s", name);
    snprintf(G.orig, sizeof G.orig, "%s", pop == POP_RENAME ? name : "");
    snprintf(G.target, sizeof G.target, "%s", target);
    G.sel_a = sel_a; G.sel_b = sel_b;
    G.want_pop = pop;
    ui_crash_note(CR_POPUP, (uint16_t)pop, 0);
}

void act_rename(void) {
    if (!in_folder() || A.sel_n != 1) return;
    int i = first_selected();
    if (i < 0) return;
    const char *nm = app_item_name(i);
    char p[FS_PATH_MAX];
    app_path_of(i, p, sizeof p);
    int len = (int)strlen(nm), stem = len;
    const char *dot = strrchr(nm, '.');
    if (!(app_item(i)->flags & FS_DIR) && dot && dot != nm) stem = (int)(dot - nm);
    begin_popover(POP_RENAME, nm, p, 0, stem);
    ui_ghost_f2(p, nm);   /* only when an agent is chosen and the name looks machine-made; never opens the picker */
}

/* A click on a grey suggestion: the rename box opens on that name for the file under it. */
void act_rename_edit(const char *old_name, const char *suggestion) {
    if (!in_folder()) return;
    for (int i = 0; i < A.vis_n; i++) if (!_stricmp(app_item_name(i), old_name)) {
        char p[FS_PATH_MAX];
        app_path_of(i, p, sizeof p);
        int len = (int)strlen(suggestion), stem = len;
        const char *dot = strrchr(suggestion, '.');
        if (!(app_item(i)->flags & FS_DIR) && dot && dot != suggestion) stem = (int)(dot - suggestion);
        begin_popover(POP_RENAME, old_name, p, 0, stem);
        snprintf(G.name, sizeof G.name, "%s", suggestion);
        return;
    }
}

void act_new_folder(void) {
    if (!in_folder()) return;
    begin_popover(POP_NEWDIR, "Untitled Folder", A.path, 0, 15);
}

/* Starting a process can take a second or more on a busy computer (security scans, a slow disk or network folder).
 * It runs on a worker, so the window answers the whole time; only a failure comes back, as a message. */
typedef struct terminal_job { char path[FS_PATH_MAX]; HRESULT hr; HWND window; struct terminal_job *next; } terminal_job;
static terminal_job *terminal_failed;   /* failures the window has received, shown by the next frame (window thread only) */

static DWORD WINAPI terminal_worker(void *p) {
    crash_thread_init();
    terminal_job *j = p;
    j->hr = shell_terminal(j->path);
    if (!FAILED(j->hr) || !PostMessageW(j->window, WM_DFM_TERMINAL, 0, (LPARAM)j)) free(j);   /* no window to tell: nothing to show */
    return 0;
}

/* The message only queues the failure and asks for a frame: a toast made outside a frame is timed from the frame
 * before it, so one that comes after a long idle time could be gone before it is drawn. */
void act_terminal_failed(void *job) {
    terminal_job *j = job;
    j->next = terminal_failed; terminal_failed = j;
    if (A.ui) cui_request_redraw(A.ui);
}

static void terminal_report_failures(void) {
    while (terminal_failed) {
        terminal_job *j = terminal_failed;
        terminal_failed = j->next;
        report(j->hr, "Could not open the terminal", j->path);
        free(j);
    }
}

void act_open_terminal(void) {
    terminal_job *j;
    HANDLE thread;
    if (A.loc != LOC_FOLDER) return;
    j = calloc(1, sizeof *j);
    if (!j) { report(E_OUTOFMEMORY, "Could not open the terminal", A.path); return; }
    snprintf(j->path, sizeof j->path, "%s", A.path);
    j->window = hwnd();
    thread = CreateThread(NULL, 0, terminal_worker, j, 0, NULL);
    if (!thread) { HRESULT hr = HRESULT_FROM_WIN32(GetLastError()); free(j); report(hr, "Could not open the terminal", A.path); return; }
    CloseHandle(thread);
}

/* ---- keys and menus ---- */

bool act_modal_open(void) {
    return ui_crash_is_open() || G.pop != POP_NONE || G.want_pop != POP_NONE || G.delete_open || G.conflict_open || views_modal_open();
}

bool act_delete_prompt_open(void) { return G.delete_open || views_delete_prompt_open(); }

void act_keys(int delete_mods) {
    cui_ctx *ui = A.ui;
    if (act_modal_open()) return;
    if (cui_key_pressed(ui, CUI_KEY_DELETE) || cui_key_pressed(ui, CUI_KEY_F2) || cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_C) || cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_X) || cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_V)) ui_crash_note(CR_KEY_ACT, 0, 0);
    ui_ghost_keys();
    if (cui_key_pressed(ui, CUI_KEY_F2)) act_rename();
    if (cui_shortcut(ui, CUI_MOD_CTRL | CUI_MOD_SHIFT, CUI_KEY_N)) act_new_folder();
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_C)) do_copy(false);
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_X)) do_copy(true);
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_V)) do_paste();
    if (cui_key_pressed(ui, CUI_KEY_DELETE)) {
        if (delete_mods == CUI_MOD_SHIFT) ask_delete_forever();
        else if (delete_mods == 0) do_trash(true);
        if (act_modal_open()) return;
    }
    if (cui_shortcut(ui, CUI_MOD_ALT, CUI_KEY_ENTER)) properties(A.sel_n > 0);
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_D) && !cui_wants_keyboard(ui) && A.loc == LOC_FOLDER && !A.searching) app_sidebar_add(A.path);   /* GNOME's Add to Bookmarks */
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_Z) && G.undo_toast >= 0 && !ui_ghost_took_undo()) { cui_toast_dismiss(ui, G.undo_toast); G.undo_toast = -1; start_undo(); }
}

/* Call at the start of each frame: a new right click has no item until a view claims it. */
void act_pre_frame(void) {
    if (cui_mouse_clicked(A.ui, CUI_MOUSE_RIGHT)) A.ctx_item = false;
}

static enum ctx_act menu_items(bool *keyboard) {
    cui_ctx *ui = A.ui;
    enum ctx_act act = CTX_NONE;
    if (A.loc == LOC_TRASH) return views_trash_menu(G.ctx_item, keyboard);
    if (A.loc == LOC_FRESH) {
        if (G.ctx_item && A.sel_n > 0) {
            if (ctxmenu_item(ui, "Open Folder", .icon = CUI_ICON_FOLDER_OPEN, .shortcut = "Enter", .disabled = A.sel_n != 1)) act = CTX_OPEN;
            if (ctxmenu_item(ui, "Move New Files to Trash", .icon = CUI_ICON_TRASH_2, .shortcut = "Delete")) act = CTX_FRESH_TRASH;
        } else if (ctxmenu_item(ui, "Select All", .icon = CUI_ICON_CHECK_CHECK, .shortcut = "Ctrl A", .disabled = A.vis_n == 0)) act = CTX_SELECT_ALL;
        return act;
    }
    bool folder_ok = in_folder();
    bool virt = A.loc != LOC_FOLDER || A.searching;   /* Recent, Starred or search results: items from many folders */
    if (G.ctx_item && A.sel_n > 0) {
        bool one = A.sel_n == 1;
        if (ctxmenu_item(ui, "Open", .icon = CUI_ICON_FOLDER_OPEN, .shortcut = "Enter")) act = CTX_OPEN;
        if (ctxmenu_item(ui, "Open With\xE2\x80\xA6", .icon = CUI_ICON_EXTERNAL_LINK, .disabled = !one)) act = CTX_OPEN_WITH;
        if (cmp_can_open() && ctxmenu_item(ui, "Compare Pictures", .icon = CUI_ICON_LAYERS)) act = CTX_COMPARE;   /* only with exactly two pictures selected */
        if (lnk_item_shown() && ctxmenu_item(ui, "Open File Location", .icon = CUI_ICON_ARROW_UP_RIGHT)) act = CTX_OPEN_FILE_LOC;
        if (virt && ctxmenu_item(ui, "Open Item Location", .icon = CUI_ICON_MAP_PIN, .disabled = !one)) act = CTX_OPEN_ITEM_LOC;
        cui_menu_separator(ui);
        if (!virt && ctxmenu_item(ui, "Cut", .icon = CUI_ICON_SCISSORS, .shortcut = "Ctrl X")) act = CTX_CUT;
        if (ctxmenu_item(ui, "Copy", .icon = CUI_ICON_COPY, .shortcut = "Ctrl C")) act = CTX_COPY;
        cui_menu_separator(ui);
        if (!virt && ctxmenu_item(ui, "Rename\xE2\x80\xA6", .icon = CUI_ICON_PENCIL, .shortcut = "F2", .disabled = !one)) act = CTX_RENAME;
        if (!virt && ctxmenu_submenu_begin(ui, "AI")) {
            char sl[96];
            ui_ghost_menu_label(sl, sizeof sl);
            if (ctxmenu_item(ui, sl, .icon = CUI_ICON_SPARKLES, .shortcut = "Ctrl Shift R")) act = CTX_AI_SUGGEST;
            if (ctxmenu_item(ui, "What is this", .icon = CUI_ICON_INFO, .disabled = !one)) act = CTX_AI_WHAT;
            if (ctxmenu_item(ui, "Why is this here?", .icon = CUI_ICON_SPARKLES, .shortcut = "?", .disabled = !one)) act = CTX_AI_WHY;
            ctxmenu_end(ui);
        }
        if (A.loc != LOC_RECENT && ctxmenu_item(ui, "Move to Trash", .icon = CUI_ICON_TRASH_2, .shortcut = "Delete")) act = CTX_TRASH;
        if (A.loc == LOC_RECENT && ctxmenu_item(ui, "Remove from Recent", .icon = CUI_ICON_X)) act = CTX_REMOVE_RECENT;
        cui_menu_separator(ui);
        if (ctxmenu_item(ui, app_selection_all_starred() ? "Unstar" : "Star", .icon = CUI_ICON_STAR)) act = CTX_STAR;
        int sel0 = one ? first_selected() : -1;
        if (sel0 >= 0 && (app_item(sel0)->flags & FS_DIR)) {
            char fp[FS_PATH_MAX];
            app_path_of(sel0, fp, sizeof fp);
            if (!app_sidebar_has(fp) && ctxmenu_item(ui, "Add to Sidebar", .icon = CUI_ICON_BOOKMARK)) act = CTX_ADD_SIDEBAR;
        }
        if (ctxmenu_item(ui, "Copy Path", .icon = CUI_ICON_LINK, .disabled = !one)) act = CTX_COPY_PATH;
        if (G.shell_allowed) ctxmenu_shell_more();
        if (ctxmenu_item(ui, "Properties", .icon = CUI_ICON_INFO, .shortcut = "Alt Enter", .disabled = !one)) act = CTX_PROPS;
    } else if (virt) {
        if (ctxmenu_item(ui, "Select All", .icon = CUI_ICON_CHECK_CHECK, .shortcut = "Ctrl A", .disabled = A.vis_n == 0)) act = CTX_SELECT_ALL;
    } else {
        bool can_paste = folder_ok && IsClipboardFormatAvailable(CF_HDROP);
        if (ctxmenu_item(ui, "New Folder", .icon = CUI_ICON_PLUS, .shortcut = "Ctrl Shift N", .disabled = !folder_ok)) act = CTX_NEW_FOLDER;
        if (ctxmenu_item(ui, "Paste", .icon = CUI_ICON_CLIPBOARD, .shortcut = "Ctrl V", .disabled = !can_paste)) act = CTX_PASTE;
        cui_menu_separator(ui);
        if (ctxmenu_item(ui, "Select All", .icon = CUI_ICON_CHECK_CHECK, .shortcut = "Ctrl A", .disabled = A.vis_n == 0)) act = CTX_SELECT_ALL;
        cui_menu_separator(ui);
        if (ctxmenu_item(ui, "Open in Terminal", .icon = CUI_ICON_TERMINAL)) act = CTX_TERMINAL;
        if (G.shell_allowed) ctxmenu_shell_more();
        if (ctxmenu_item(ui, "Properties", .icon = CUI_ICON_INFO)) act = CTX_PROPS;
    }
    return act;
}

static void paint_none(cui_ctx *ui, cui_rect r, void *user) { (void)ui; (void)r; (void)user; }

/* Any right click in the content pane opens the menu at the pointer: on an item the item menu, anywhere else
 * the background menu (also in the empty space below the grid rows). Its width is its own (ui_ctxmenu.c). */
static void context_menu(void) {
    cui_ctx *ui = A.ui;
    cui_vec2 m = cui_mouse_pos(ui), vp = cui_viewport_size(ui);
    float x0 = A.sidebar_px, y0 = 46.0f + fsearch_strip_h();   /* below the header and the pill strip */
    bool in_header = A.view == VIEW_LIST && !ui_tree_shown() && A.vis_n > 0 && m.y < y0 + 40.0f;
    bool open_here = !act_modal_open() && cui_mouse_clicked(ui, CUI_MOUSE_RIGHT) && A.loc != LOC_OTHER && !G.delete_open && !G.conflict_open &&
                     !A.sidebar_open && m.x >= x0 && m.x < vp.x && m.y >= y0 && m.y < vp.y && !in_header;
    if (open_here) {
        ui_crash_note(CR_CTX_OPEN, 0, 0); G.ctx_item = A.ctx_item; G.shell_gen = A.nav_gen;
        if (G.ctx_item) lnk_menu_open();
        bool virt = A.loc != LOC_FOLDER || A.searching;
        size_t n = 0; char **paths = G.ctx_item ? selected_paths(&n) : NULL;
        G.shell_allowed = A.loc != LOC_TRASH && A.loc != LOC_FRESH && A.loc != LOC_OTHER &&
            (G.ctx_item ? (n > 0 && (!virt || A.sel_n == 1)) : !virt);
        G.shell_direct = G.shell_allowed && (cui_key_mods(ui) & CUI_MOD_SHIFT);
        if (G.shell_allowed) {
            POINT point = {(LONG)(m.x * cui_dpi_scale(ui)), (LONG)(m.y * cui_dpi_scale(ui))}; ClientToScreen(hwnd(), &point);
            unsigned mods = cui_key_mods(ui), flags = G.shell_direct ? SM_EXTENDED : 0;
            if (mods & CUI_MOD_SHIFT) flags |= SM_SHIFT;
            if (mods & CUI_MOD_CTRL) flags |= SM_CTRL;
            ctxmenu_shell_start(A.path, (const char *const *)paths, n, flags, point);
        }
        free_paths(paths, n);
    }
    if (ctxmenu_begin(ui, "ctxmenu", open_here)) {
        if (!open_here && G.shell_gen != A.nav_gen) { ctxmenu_end(ui); ui_popups_close_all(ui); return; }
        enum ctx_act act = CTX_NONE;
        bool keyboard = false;
        if (G.shell_direct) ctxmenu_shell_items(true); else act = menu_items(&keyboard);
        ctxmenu_end(ui);
        if (act) ui_crash_note(CR_CTX_PICK, (uint16_t)act, 0);
        switch (act) {
        case CTX_OPEN: open_selected(); break;
        case CTX_FRESH_TRASH: act_trash_groups(); break;
        case CTX_SELECT_ALL: app_select_all(); break;
        case CTX_OPEN_WITH: open_with(); break;
        case CTX_COMPARE: cmp_open_selection(); break;
        case CTX_OPEN_FILE_LOC: open_file_location(); break;
        case CTX_OPEN_ITEM_LOC: views_open_location(); break;
        case CTX_CUT: do_copy(true); break;
        case CTX_COPY: do_copy(false); break;
        case CTX_RENAME: act_rename(); break;
        case CTX_AI_SUGGEST: ui_ghost_suggest(); break;
        case CTX_AI_WHAT: ui_what_start(); break;
        case CTX_AI_WHY: ui_ghost_why(); break;
        case CTX_TRASH: do_trash(false); break;
        case CTX_REMOVE_RECENT: remove_recent(); break;
        case CTX_STAR: app_star_toggle_selection(); break;
        case CTX_ADD_SIDEBAR: { int i = first_selected(); char p[FS_PATH_MAX]; if (i >= 0) { app_path_of(i, p, sizeof p); app_sidebar_add(p); } break; }
        case CTX_COPY_PATH: copy_path(); break;
        case CTX_PROPS: properties(G.ctx_item); break;
        case CTX_NEW_FOLDER: act_new_folder(); break;
        case CTX_PASTE: do_paste(); break;
        case CTX_TERMINAL: act_open_terminal(); break;
        case CTX_TRASH_RESTORE: views_restore_selection(); break;
        case CTX_TRASH_DELETE: views_ask_delete(keyboard); break;
        case CTX_TRASH_EMPTY: views_ask_empty(); break;
        default: break;
        }
    }
}

/* ---- popovers and dialogs ---- */

static const char *name_problem(void) {
    const char *e = ops_name_error(G.name);
    if (e) return e;
    if (G.pop == POP_RENAME && !strcmp(G.name, G.orig)) return NULL;
    char dir[FS_PATH_MAX];
    if (G.pop == POP_RENAME) {
        if (!fs_parent(G.target, dir, sizeof dir)) return NULL;
    } else snprintf(dir, sizeof dir, "%s", G.target);
    if (exists_path(dir, G.name)) return "A file with that name already exists.";
    return NULL;
}

static void submit_popover(void) {
    if (G.pop == POP_RENAME) {
        if (strcmp(G.name, G.orig) != 0) {
            char *p = G.target;
            if (start_job(OPS_RENAME, &p, 1, NULL, G.name, "Rename")) act_reselect(G.name);
        }
    } else {
        if (start_job(OPS_NEW_FOLDER, NULL, 0, G.target, G.name, "New Folder")) act_reselect(G.name);
    }
}

static void name_popover(void) {
    cui_ctx *ui = A.ui;
    if (G.want_pop) {
        G.pop = G.want_pop; G.want_pop = POP_NONE; G.pop_frames = 0; G.pop_serial++;
        cui_popover_open(ui, "actpop");
    }
    if (G.pop == POP_NONE) return;
    bool close = false;   /* closed after the popover ends: inside it the id "actpop" names another popup, so a close there does nothing */
    if (ui_motion_popover_begin(ui, "actpop", &(cui_popover_opts){ .placement = CUI_PLACE_BOTTOM, .width = 320, .pad = 14, .gap = 6 },
                                UI_MOTION_CTX_S, UI_MOTION_POP_DY)) {
        bool rename = G.pop == POP_RENAME;
        cui_column(ui, .width = CUI_FILL, .gap = 10) {
            cui_text(ui, rename ? "Rename" : "New Folder", .font = CUI_FONT_MEDIUM, .size = 15);
            /* CUI gives a field the keyboard only the first time it sees it (autofocus), and keeps its state for about 300 frames
             * after it is last drawn. A box opened again soon after one closed found the old state and never took the keyboard.
             * A new id for each box makes each one a first sight. */
            cui_push_id_int(ui, G.pop_serial);
            if (G.pop_frames == 1) {   /* the field has its first frame behind it: select the part to replace */
                int *s = cui_state(ui, cui_make_id(ui, "popname"), 2 * sizeof(int));
                s[0] = G.sel_b; s[1] = G.sel_a;
            }
            const char *err = name_problem();
            int f = cui_input(ui, "popname", G.name, sizeof G.name, .width = CUI_FILL, .autofocus = true, .error = err);
            if (rename && !strcmp(G.name, G.orig)) {   /* the agent's suggestion, greyed out under the field; Tab takes it, typing ignores it */
                bool busy;
                const char *gs = ui_ghost_f2_text(G.target, &busy);
                if (gs) {
                    char l[340];
                    snprintf(l, sizeof l, "%s   Tab", gs);
                    cui_text(ui, l, .nowrap = true, .width = CUI_FILL, .color = CUI_COLOR_TEXT_MUTED);
                    if (ui_ghost_f2_tab()) {
                        snprintf(G.name, sizeof G.name, "%s", gs);
                        const char *dot = strrchr(G.name, '.');
                        int *s = cui_state(ui, cui_make_id(ui, "popname"), 2 * sizeof(int));
                        s[0] = dot && dot != G.name ? (int)(dot - G.name) : (int)strlen(G.name); s[1] = 0;
                    }
                } else if (busy) cui_text(ui, "Looking for a better name\xE2\x80\xA6", .nowrap = true, .width = CUI_FILL, .color = CUI_COLOR_TEXT_MUTED);
            }
            cui_pop_id(ui);
            bool unchanged = rename && !strcmp(G.name, G.orig);
            bool ok = !err && !unchanged;
            cui_row(ui, .width = CUI_FILL, .gap = 8, .justify = CUI_JUSTIFY_END) {
                if (cui_button(ui, "Cancel", .size = CUI_SIZE_SM)) close = true;
                G.pop_cancel = cui_last_rect(ui);
                if (cui_button(ui, rename ? "Rename" : "Create", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_PRIMARY, .disabled = !ok)) { submit_popover(); close = true; }
                G.pop_create = cui_last_rect(ui);
            }
            if ((f & CUI_SUBMITTED) && ok) { submit_popover(); close = true; }
            else if ((f & CUI_SUBMITTED) && unchanged) close = true;
        }
        cui_popover_end(ui);
        if (close) cui_popover_close(ui, "actpop");
        G.pop_frames++;
        if (!close && G.pop_frames <= 1) cui_request_wakeup(ui, 0.0f);
    }
    if (!cui_popover_is_open(ui, "actpop") && G.pop_frames > 0) G.pop = POP_NONE;
}

static void conflict_dialog(void) {
    cui_ctx *ui = A.ui;
    if (!G.conflict_open || !G.conflict) return;
    char nm[260], dir[FS_PATH_MAX], t[400], d[700];
    if (G.conflict->st.cannot_trash) {
        /* GNOME Files' question for an item the Trash cannot take. The item stays put until the answer is Delete. */
        dlg_short_leaf(G.conflict->st.conflict_source, nm, sizeof nm);
        snprintf(d, sizeof d, "\xE2\x80\x9C%s\xE2\x80\x9D cannot be moved to the Trash. If you delete it, it will be permanently lost.", nm);
        snprintf(G.dialog_text, sizeof G.dialog_text, "%s", d);
        bool shown = true;
        if (ui_dialog_begin(ui, "Cannot move file to trash, do you want to delete immediately?", &shown, d, true, true)) {
            if (G.conflict->n > 1) cui_checkbox(ui, "Apply this action to all files", &G.apply_all);
            cui_dialog_footer_begin(ui);
            int ans = -1;
            if (cui_button(ui, "Cancel")) { ops_cancel(G.conflict->job); G.conflict_open = false; G.conflict = NULL; }
            G.conflict_buttons[0] = cui_last_rect(ui);
            if (G.conflict && cui_button(ui, "Skip")) ans = OPS_SKIP;
            G.conflict_buttons[1] = cui_last_rect(ui);
            if (G.conflict && cui_button(ui, "Delete", .variant = CUI_BUTTON_DANGER)) ans = OPS_DELETE_NOW;
            G.conflict_buttons[2] = cui_last_rect(ui);
            cui_dialog_footer_end(ui);
            ui_motion_dialog_end(ui, shown && G.conflict_open && ans < 0);
            if (ans >= 0 && G.conflict) { ops_resolve(G.conflict->job, (ops_answer)ans, G.apply_all); G.conflict_open = false; G.conflict = NULL; }
        }
        return;
    }
    dlg_short_leaf(G.conflict->st.conflict_target, nm, sizeof nm);
    if (!fs_parent(G.conflict->st.conflict_target, dir, sizeof dir)) dir[0] = 0;
    const char *dn = strrchr(dir, '\\');
    char dnm[260];
    dlg_short_name(dn && dn[1] ? dn + 1 : dir, dnm, sizeof dnm);
    snprintf(t, sizeof t, "Replace \xE2\x80\x9C%s\xE2\x80\x9D?", nm);
    snprintf(d, sizeof d, "Another file with the same name already exists in \xE2\x80\x9C%s\xE2\x80\x9D.", dnm);
    bool open = true;
    if (ui_dialog_begin(ui, t, &open, d, true, true)) {
        cui_checkbox(ui, "Apply this action to all files", &G.apply_all);
        cui_dialog_footer_begin(ui);
        ops_answer ans = (ops_answer)-1;
        if (cui_button(ui, "Skip")) ans = OPS_SKIP;
        G.conflict_buttons[0] = cui_last_rect(ui);
        if (cui_button(ui, "Keep Both")) ans = OPS_KEEP_BOTH;
        G.conflict_buttons[1] = cui_last_rect(ui);
        if (cui_button(ui, "Replace", .variant = CUI_BUTTON_DANGER)) ans = OPS_REPLACE;
        G.conflict_buttons[2] = cui_last_rect(ui);
        cui_dialog_footer_end(ui);
        ui_motion_dialog_end(ui, open && (int)ans < 0);
        if ((int)ans >= 0) { ops_resolve(G.conflict->job, ans, G.apply_all); G.conflict_open = false; G.conflict = NULL; }
    }
}

static void delete_dialog(void) {
    if (!G.delete_open) return;
    bool open = true;
    if (ui_delete_prompt(A.ui, G.delete_title, &open, G.delete_focus, G.delete_buttons))
        start_job(OPS_DELETE, G.delete_paths, G.delete_n, NULL, NULL, "Deleting");
    G.delete_focus = false;
    if (!open) { G.delete_open = false; free_paths(G.delete_paths, G.delete_n); G.delete_paths = NULL; G.delete_n = 0; }
}

/* The header ring keeps main's painted arc and click target. */
static void paint_job_ring(cui_ctx *ui, cui_rect r, void *user) {
    float v = *(float *)user;
    cui_vec2 center = {r.x + r.w * .5f, r.y + r.h * .5f};
    cui_draw_arc(ui, center, 9, 0, 6.2831853f, 2.5f, cui_color_of(ui, CUI_COLOR_BORDER));
    cui_draw_arc(ui, center, 9, -1.5707963f, -1.5707963f + 6.2831853f * v, 2.5f, cui_color_of(ui, CUI_COLOR_ACCENT));
}

static float job_progress(const ops_state *s) {
    return s->bytes_total ? (float)((double)s->bytes_done / s->bytes_total)
        : s->files_total ? (float)((double)s->files_done / s->files_total) : 0;
}

/* The header summarizes all active jobs; each row owns its cancel action. */

bool act_jobs_active(void) { return G.jobs != NULL || G.job_mark != CUI_STATUS_IDLE; }

void act_job_button(void) {
    cui_ctx *ui = A.ui;
    if (!G.jobs) {   /* the last job ended: a check or a cross takes the ring's place, holds, and dissolves */
        if (G.job_mark == CUI_STATUS_IDLE) return;
        bool shown = true;
        cui_row(ui, .width = CUI_PX(36), .height = CUI_PX(36), .align = CUI_ALIGN_CENTER, .justify = CUI_JUSTIFY_CENTER) {
            cui_push_id_int(ui, G.mark_serial);
            shown = cui_status_spinner(ui, "job-end", G.job_mark);
            cui_pop_id(ui);
        }
        if (!shown) { G.job_mark = CUI_STATUS_IDLE; cui_request_redraw(ui); }   /* the header gives the 36 px back */
        return;
    }
    G.job_mark = CUI_STATUS_IDLE;
    if (G.ring_since == 0) G.ring_since = cui_time(ui);
    uint64_t done = 0, total = 0;
    int count = 0;
    for (file_job *j = G.jobs; j; j = j->next) {
        done += j->st.bytes_total ? j->st.bytes_done : j->st.files_done;
        total += j->st.bytes_total ? j->st.bytes_total : j->st.files_total;
        count++;
    }
    float v = total ? (float)((double)done / total) : 0;
    if (v < .04f) v = .04f;
    if (v > 1) v = 1;
    bool clicked = false;
    cui_box(ui, .dir = CUI_STACK, .width = CUI_PX(36), .height = CUI_PX(36)) {
        clicked = cui_icon_button(ui, "", .tooltip = "File Operations", .selected = G.job_pop_open);
        cui_canvas_result ring = cui_canvas(ui, "job-ring", CUI_PX(36), CUI_PX(36), paint_job_ring, &v, sizeof v);
        G.job_rect = ring.rect;
        chrome_nodrag(ring.rect);
        clicked |= ring.clicked;
        cui_tooltip(ui, "File Operations");
    }
    if (clicked) cui_popover_toggle(ui, "jobpop");
    if (ui_motion_popover_begin(ui, "jobpop", &(cui_popover_opts){ .placement = CUI_PLACE_BOTTOM_END, .width = 340, .pad = 16 },
                                UI_MOTION_MENU_S, UI_MOTION_PANEL_DY)) {
        cui_column(ui, .width = CUI_FILL, .height = count > 4 ? CUI_PX(400) : CUI_FIT, .gap = 16, .scroll_y = true) {
            for (file_job *j = G.jobs; j; j = j->next) {
                cui_push_id_int(ui, j->id);
                cui_column(ui, .width = CUI_FILL, .gap = 8) {
                    cui_row(ui, .width = CUI_FILL, .gap = 8) {
                        cui_text(ui, j->title, .font = CUI_FONT_MEDIUM);
                        cui_spacer(ui);
                        if (cui_icon_button(ui, CUI_ICON_X, .tooltip = "Cancel Operation")) ops_cancel(j->job);
                        j->cancel_rect = cui_last_rect(ui);
                    }
                    cui_text(ui, j->st.waiting_conflict ? "Waiting for a decision" : j->st.current_name[0] ? j->st.current_name : j->first,
                             .nowrap = true, .size = 12, .color = CUI_COLOR_TEXT_SECONDARY);
                    cui_progress(ui, job_progress(&j->st), .width = CUI_FILL);
                }
                cui_pop_id(ui);
            }
        }
        cui_popover_end(ui);
    }
    G.job_pop_open = cui_popover_is_open(ui, "jobpop");
}

/* Also clear the ring's selected state on a side-button press. */
void act_dismiss_popups(void) {
    G.job_pop_open = false;
    cui_popover_close(A.ui, "jobpop");
}

/* Observation only: input still goes through the window. */
void act_jobs_snapshot(FILE *f) {
    fprintf(f, ",\"job_button\":[%.2f,%.2f,%.2f,%.2f],\"job_pop\":%d,\"job_mark\":%d,\"jobs\":[", G.job_rect.x, G.job_rect.y, G.job_rect.w, G.job_rect.h, G.job_pop_open, (int)G.job_mark);
    bool comma = false;
    for (file_job *j = G.jobs; j; j = j->next) {
        fprintf(f, "%s{\"id\":%d,\"done\":%llu,\"total\":%llu,\"waiting\":%d,\"cancel\":[%.2f,%.2f,%.2f,%.2f]}",
                comma ? "," : "", j->id, (unsigned long long)j->st.bytes_done, (unsigned long long)j->st.bytes_total,
                j->st.waiting_conflict, j->cancel_rect.x, j->cancel_rect.y, j->cancel_rect.w, j->cancel_rect.h);
        comma = true;
    }
    fprintf(f, "],\"conflict_keep\":[%.2f,%.2f,%.2f,%.2f]", G.conflict_buttons[1].x, G.conflict_buttons[1].y, G.conflict_buttons[1].w, G.conflict_buttons[1].h);
}

/* Runs every frame, inside the content stack: it owns the anchor of the popovers. */
void act_frame(void) {
    cui_ctx *ui = A.ui;
    terminal_report_failures();
    file_job **link = &G.jobs;
    while (*link) {
        file_job *j = *link;
        ops_poll(j->job, &j->st);
        if (j->st.finished) { *link = j->next; job_done(j); free(j); }
        else {
            /* Show the file the copy has just started, under its final name, in the folder that receives it. */
            if ((j->kind == OPS_COPY || j->kind == OPS_MOVE) && shows_receiving(j) && A.loc == LOC_FOLDER && !A.searching) {
                double now = cui_time(ui);
                /* the file starts only after a conflict is answered: list again then */
                if (j->st.waiting_conflict) j->waited = true;
                else if (j->waited) { j->waited = false; j->listed[0] = 0; j->listed_t = now; }
                if (strcmp(j->listed, j->st.current_name) != 0 && now - j->listed_t > 0.4) {
                    snprintf(j->listed, sizeof j->listed, "%s", j->st.current_name);
                    j->listed_t = now; j->again = now + 0.5;
                    app_reload_quiet();
                } else if (j->again > 0 && now >= j->again) { j->again = 0; app_reload_quiet(); }
            }
            if (j->st.waiting_conflict && !G.conflict) { G.conflict = j; G.conflict_open = true; G.apply_all = false; }
            link = &j->next;
            cui_request_wakeup(ui, 0.05f);
        }
    }
    if (!G.jobs) {
        G.job_pop_open = false; cui_popover_close(ui, "jobpop");
        if (G.batch_ok || G.batch_failed) {
            /* a ring that showed for under a second ends without a mark: a rename or a small copy must not flash one */
            if (G.ring_since > 0 && cui_time(ui) - G.ring_since >= 1.0) G.job_mark = G.batch_failed ? CUI_STATUS_ERROR : CUI_STATUS_SUCCESS;
            G.batch_ok = G.batch_failed = false;
            G.mark_serial++;
            cui_request_redraw(ui);
        }
        G.ring_since = 0;
    }
    if (G.recent_thread) {
        cui_request_wakeup(ui, .05f);
        if (InterlockedCompareExchange(&G.recent_done, 0, 0)) {
            WaitForSingleObject(G.recent_thread, INFINITE); CloseHandle(G.recent_thread); G.recent_thread = NULL;
            InterlockedExchange(&G.recent_done, 0);
            free_paths(G.recent_paths, G.recent_n); G.recent_paths = NULL;
            if (FAILED(G.recent_hr)) toast_error("Could not remove from Recent", G.recent_hr, NULL);
            else cui_toast(ui, "Removed from Recent");
            if (A.loc == LOC_RECENT) app_reload();
        }
    }
    if (G.undo_toast >= 0 && cui_toast_action_clicked(ui, G.undo_toast)) {
        G.undo_toast = -1;
        start_undo();
    }
    lnk_poll();
    if (G.lnk_read && !shortcut_done(G.lnk_read) && ctxmenu_is_open(ui)) cui_request_wakeup(ui, 0.05f);   /* a slow read adds its item */
    if (G.undo_state == 1) cui_request_wakeup(ui, 0.05f);
    if (G.undo_state == 2) {
        WaitForSingleObject(G.undo_thread, INFINITE);
        CloseHandle(G.undo_thread);
        G.undo_thread = NULL;
        InterlockedExchange(&G.undo_state, 0);
        if (FAILED(G.undo_hr)) toast_error("Could not undo", (DWORD)G.undo_hr, NULL);
        if (A.loc != LOC_OTHER) app_reload();
        views_refresh_trash_count(A.hwnd);
    }
    /* the anchor of the popovers: a hairline just under the row of the selected item */
    float below = 0, ah = 1;
    cui_rect tr;
    bool in_tree = ui_tree_shown();
    if (in_tree) below = ui_tree_anchor(A.cursor, &tr) ? tr.y + (tr.h < 28.0f ? tr.h : 28.0f) : 40.0f;   /* just under the name of the rectangle */
    else if (A.cursor >= 0) {
        if (A.view == VIEW_LIST) {
            float bottom = ui_list_row_y(A.cursor + 1);
            below = bottom - ui_list_row_y(A.first_row) + A.first_rect.y - (46.0f + fsearch_strip_h());
            ah = bottom - ui_list_row_y(A.cursor);   /* anchor to the whole row so the popup can flip above it */
        } else if (A.zoom == Z_LIST && A.column_rows > 0) below = 16 + (float)(A.cursor % A.column_rows + 1) * A.cell_h;
        else {
            int row = A.cols > 0 ? A.cursor / A.cols : A.cursor + 1;
            below = (float)(row - A.first_row + 1) * A.cell_h;
        }
        if (below < 0) below = 0;
        if (A.view == VIEW_GRID && below > A.content_h - 150) below = A.content_h - 150;
    }
    /* under the item itself: its cell in the grid, the name column in the list */
    float left = 8, aw = 360;
    if (in_tree) { if (ui_tree_anchor(A.cursor, &tr)) { left = tr.x; aw = tr.w < 360.0f ? tr.w : 360.0f; } }
    else if (A.view == VIEW_GRID && A.cols > 0 && A.first_rect.w > 64) {
        aw = (A.first_rect.w - 32) / (float)A.cols;
        left = 16 + (float)(A.cursor >= 0 ? A.cursor % A.cols : 0) * aw;
    }
    float top = ah > 1 && below >= ah ? below - ah : below;
    cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .pad_top = top, .pad_left = left) {
        cui_canvas(ui, "popanchor", CUI_PX(aw), CUI_PX(ah), paint_none, NULL, 0);
        ui_anchor_passthrough(ui);
    }
    ui_what_frame();
    name_popover();
    context_menu();
    conflict_dialog();
    delete_dialog();
}

/* A finished listing may hold the item a rename or new folder just made. */
void act_list_ready(void) {
    if (!G.reselect[0]) return;
    if (G.reselect_reveal && G.reselect_gen != A.nav_gen) { G.reselect[0] = 0; G.reselect_reveal = false; return; }   /* its destination was left before it listed */
    for (int i = 0; i < A.vis_n; i++)
        if (!strcmp(app_item_name(i), G.reselect)) { app_select_only(i); A.cursor = i; if (G.reselect_reveal) A.reveal1 = i + 1; break; }
    G.reselect[0] = 0;
    G.reselect_reveal = false;
}

int act_state(void) {
    return (G.pop != POP_NONE ? 1 : 0) | (G.jobs ? 2 : 0) | (G.delete_open ? 4 : 0) | (G.conflict_open ? 8 : 0) | (G.undo_state ? 16 : 0) | (views_state() << 5);
}

void act_shutdown(void) {
    shellmenu_shutdown();
    for (file_job *j = G.jobs; j; j = j->next) ops_cancel(j->job);
    while (G.jobs) { file_job *j = G.jobs; G.jobs = j->next; ops_free(j->job); free(j); }
    if (G.recent_thread) { WaitForSingleObject(G.recent_thread, INFINITE); CloseHandle(G.recent_thread); free_paths(G.recent_paths, G.recent_n); }
    ui_ghost_shutdown();
    if (G.undo_thread) { WaitForSingleObject(G.undo_thread, INFINITE); CloseHandle(G.undo_thread); }
    shortcut_release(G.lnk_read); shortcut_release(G.lnk_check);   /* a worker still waiting on a network path ends with the process */
    G.lnk_read = G.lnk_check = NULL;
}

void act_test_snapshot(FILE *f) {
    cui_rect cancel = G.jobs ? G.jobs->cancel_rect : (cui_rect){0};
    uint64_t done = 0, total = 0;
    for (file_job *j = G.jobs; j; j = j->next) { done += j->st.bytes_done; total += j->st.bytes_total; }
    cui_rect rects[] = { G.job_rect, cancel, G.conflict_buttons[0], G.conflict_buttons[1], G.conflict_buttons[2], G.delete_buttons[0], G.delete_buttons[1], G.pop_create, G.pop_cancel };
    fprintf(f, ",\"job\":{\"active\":%d,\"popover\":%d,\"done\":%llu,\"total\":%llu},\"action_rects\":[",
            G.jobs != NULL, G.job_pop_open, (unsigned long long)done, (unsigned long long)total);
    for (int i = 0; i < 9; i++) fprintf(f, "%s[%.2f,%.2f,%.2f,%.2f]", i ? "," : "", rects[i].x, rects[i].y, rects[i].w, rects[i].h);
    fprintf(f, "],\"lnk\":{\"item\":%d,\"last\":\"%s\"},\"dialog_text\":\"", lnk_item_shown(), G.lnk_last ? G.lnk_last : "");
    for (const char *c = G.dialog_text; *c; c++) { if (*c == '"' || *c == '\\') fputc('\\', f); fputc(*c, f); }
    fprintf(f, "\"");
}
