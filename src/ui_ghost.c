/* Ghost names: an agent suggests better names for files with meaningless ones; the suggestion shows greyed out under each
   name, Tab accepts all (one Undo step), Esc drops them. Also the agent picker (agent and model together, chosen once) and
   the grey suggestion in the F2 rename box. The agent only reads (agent.c); every rename is the app's own rename job (ops). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cui_internal.h>
#include "ui.h"
#include "ui_motion.h"
#include "agent.h"
#include "ops.h"

enum { GH_MAX = 50, W_NONE = 0, W_OFFER, W_RUN, W_ANSWER, W_PAUSE_MS = 4000 };

typedef struct stamp { ULONGLONG written, size, id; DWORD volume; } stamp;   /* which file it was: the same file keeps its file index, time and size */

typedef struct batch {
    char dir[FS_PATH_MAX];
    int n;
    stamp st[GH_MAX];
    char from[GH_MAX][300], to[GH_MAX][300];
    bool ok[GH_MAX];
    bool undo;
} batch;

static struct {
    bool detected, picking, want_pick, after_pick;
    void (*after_fn)(void);          /* what the picker starts after a choice when it is not Suggest names */
    int pick_frames;
    agent_job *job, *f2job;
    int asked;                       /* files the running batch asked about */
    char asked_names[GH_MAX][300];
    stamp asked_st[GH_MAX], g_st[GH_MAX];   /* of the asked files, and of the suggestions' files */
    bool undo_taken;                 /* Ctrl+Z was taken this frame: the Trash undo stays out */
    char dir[FS_PATH_MAX];           /* the folder the run and the suggestions belong to */
    int n;
    agent_pair g[GH_MAX];            /* old_name -> new_name */
    char f2_path[FS_PATH_MAX], f2_name[300], f2_dir[FS_PATH_MAX], f2_sug[300];
    bool f2_ready;
    char click[300];                 /* a click on a grey suggestion, taken by the next frame */
    /* accepting and undoing: one worker, one batch */
    HANDLE worker;
    volatile LONG wstate;            /* 0 idle, 1 running, 2 done */
    batch *wb, *last;                /* last: what the Undo toast would put back */
    int undo_toast;
    double t_run;
    int runs;                        /* test state */
    const char *last_result;         /* test state: "ok", "broken", "timeout", "cancelled", "failed", "none" */
    cui_rect r_chip, r_accept, r_drop, r_cancel, r_pick[16];
    cui_id bar;
    int pick_n;
    int pop_open;
    bool tab_ok, f2_vis, f2_vis_next;   /* what a Tab press may take, as of the last frame */
    int tab_hit, tab_age;               /* a Tab the window procedure took: 1 accept all, 2 the F2 suggestion */
    /* Why is this here: one item, offered after a pause, asked about, answered */
    int why;                            /* W_NONE, W_OFFER, W_RUN, W_ANSWER */
    agent_job *wjob;
    bool w_gone;           /* the picker was opened by Why; the offer was refused or used for this selection */
    char w_key[FS_PATH_MAX + 800], w_dir[FS_PATH_MAX], w_name[800], w_made[240], w_used[240];
    stamp w_st;                         /* the item as it was when the agent was asked: Move to Trash only acts on that same item */
    int w_verdict, wruns;
    ULONGLONG w_t0;                     /* when the selection came to rest */
    cui_rect r_why, r_off, r_done, r_trash;
    ui_motion card_motion;
    uint64_t card_gen;
    int card_mode;                      /* 0 hidden, 1 floating bar, 2 Why answer card */
} G;   /* all zero, so it stays out of the exe file; undo_toast is the toast id + 1 (0: none), last_result NULL reads as "" */

static void toast_info(const char *title, const char *desc) { cui_toast(A.ui, title, .description = desc, .duration = 6); }
static void toast_bad(const char *title, const char *desc) { cui_toast(A.ui, title, .description = desc, .tone = CUI_TONE_DANGER, .duration = 8); }

bool ui_ghost_renaming(void) { return G.worker != NULL; }

bool ui_ghost_active(void) { return G.n > 0; }   /* grey names are on screen: the cells are a line taller */

const char *ui_ghost_for(const char *name) {
    if (!G.n || strcmp(G.dir, A.path)) return NULL;
    for (int i = 0; i < G.n; i++) if (!_stricmp(G.g[i].old_name, name)) return G.g[i].new_name;
    return NULL;
}

static cui_rect bar_rect(void) {
    return G.bar ? cui_get_rect(A.ui, G.bar) : (cui_rect){0};
}

bool ui_ghost_bar_at(float x, float y) {   /* the bar floats over the file view: a press on it is the bar's, never a selection box */
    return cui__rect_contains(bar_rect(), x, y);
}

bool ui_ghost_hit(const char *name, cui_rect r) {   /* a paint routine tells where it drew a grey name */
    cui_vec2 m = cui_mouse_pos(A.ui);
    if (cui_mouse_clicked(A.ui, CUI_MOUSE_LEFT) && m.x >= r.x && m.x < r.x + r.w && m.y >= r.y && m.y < r.y + r.h) {
        snprintf(G.click, sizeof G.click, "%s", name);
        return true;
    }
    return false;
}

static void clear_ghosts(void) { G.n = 0; G.dir[0] = 0; }

static void drop_job(agent_job **j) { if (*j) { agent_free(*j); *j = NULL; } }
static void stop_run(void) { drop_job(&G.job); }
static void why_close(void) { drop_job(&G.wjob); G.why = W_NONE; }

/* ---- names ---- */

static bool stamp_of(const char *dir, const char *name, stamp *out) {
    wchar_t w[FS_WPATH_MAX + 320];
    char p[FS_PATH_MAX + 320];
    BY_HANDLE_FILE_INFORMATION d;
    snprintf(p, sizeof p, "%s\\%s", dir, name);
    if (!fs_u8_to_w_long(p, w, (int)(sizeof w / sizeof *w))) return false;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    BOOL ok = GetFileInformationByHandle(h, &d);
    CloseHandle(h);
    if (!ok) return false;
    out->written = ((ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime;
    out->size = ((ULONGLONG)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    out->id = ((ULONGLONG)d.nFileIndexHigh << 32) | d.nFileIndexLow;
    out->volume = d.dwVolumeSerialNumber;
    return true;
}

static bool wide_exists(const char *dir, const char *name) {
    wchar_t w[FS_WPATH_MAX + 320];
    char p[FS_PATH_MAX + 320];
    snprintf(p, sizeof p, "%s\\%s", dir, name);
    if (!fs_u8_to_w_long(p, w, (int)(sizeof w / sizeof *w))) return true;   /* cannot tell: treat as taken */
    return GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES;
}

/* The name never overwrites: a number goes before the extension while the name is taken (on disk or by another suggestion). */
static void make_unique(const char *dir, const char *old_name, char *name, size_t cap, int upto) {
    char stem[300], ext[64];
    const char *d = strrchr(name, '.');
    size_t sl = d && d != name ? (size_t)(d - name) : strlen(name);
    snprintf(stem, sizeof stem, "%.*s", (int)sl, name);
    snprintf(ext, sizeof ext, "%s", name + sl);
    for (int k = 1; k < 1000; k++) {
        bool taken = _stricmp(name, old_name) && wide_exists(dir, name);
        for (int i = 0; i < upto && !taken; i++) if (!_stricmp(G.g[i].new_name, name)) taken = true;
        if (!taken) return;
        snprintf(name, cap, "%s %d%s", stem, k + 1, ext);
    }
}

/* ---- starting a run ---- */

static bool start_run(const char *dir, const char *const *names, int n, bool single) {
    ui_crash_note(CR_AGENT, 1, (uint16_t)(n > 65535 ? 65535 : n));
    char *prompt = malloc(200000);
    if (!prompt) return false;
    agent_build_prompt(dir, names, n, prompt, 200000);
    agent_job *j = agent_start(prompt, dir, agent_timeout_ms());
    free(prompt);
    if (!j) { toast_bad("Could not start the agent", "Choose another agent."); return false; }
    G.runs++;
    if (single) { drop_job(&G.f2job); G.f2job = j; }
    else { stop_run(); G.job = j; G.t_run = 0; }
    cui_request_redraw(A.ui);
    return true;
}

void ui_ghost_suggest(void) {
    if (A.loc != LOC_FOLDER || A.searching || !A.list || fs_list_state(A.list) != FS_DONE || A.sel_n < 1) return;
    int a, m, files = 0;
    if (!G.detected) { agent_detect(); G.detected = true; }
    if (!agent_choice(&a, &m) || !agent_found(a)) {   /* the first use: the picker opens, and the run starts after the choice */
        agent_detect();
        G.picking = G.want_pick = G.after_pick = true; G.after_fn = NULL;
        return;
    }
    for (int i = 0; i < A.vis_n; i++) if (A.sel[i] && !(app_item(i)->flags & (FS_DIR | FS_INCOMING))) files++;
    if (!files) { toast_info("Select files, not folders", ""); return; }
    const char *names[GH_MAX];
    int n = 0;
    for (int i = 0; i < A.vis_n && n < GH_MAX; i++) if (A.sel[i] && !(app_item(i)->flags & (FS_DIR | FS_INCOMING))) {
        snprintf(G.asked_names[n], sizeof G.asked_names[n], "%s", app_item_name(i));
        if (!stamp_of(A.path, G.asked_names[n], &G.asked_st[n])) continue;   /* gone already: nothing to ask about */
        names[n] = G.asked_names[n];
        n++;
    }
    if (!n) return;
    if (files > GH_MAX) { char d[96]; snprintf(d, sizeof d, "Sent the first %d of %d files.", GH_MAX, files); toast_info("One run takes 50 files", d); }
    clear_ghosts();
    why_close();
    G.asked = n;
    snprintf(G.dir, sizeof G.dir, "%s", A.path);
    if (!start_run(A.path, names, n, false)) G.dir[0] = 0;
}

void ui_ghost_drop(void) { if (G.n || G.job) { stop_run(); clear_ghosts(); } }
void ui_ghost_pick(void (*after)(void)) { agent_detect(); G.detected = true; G.picking = G.want_pick = G.after_pick = true; G.after_fn = after; cui_request_redraw(A.ui); }

void ui_ghost_menu_label(char *out, size_t cap) {
    int a;
    if (agent_choice(&a, NULL)) snprintf(out, cap, "Suggest names \xC2\xB7 %s", agent_title(a));
    else snprintf(out, cap, "Suggest names\xE2\x80\xA6");
}

/* ---- Why is this here ---- */

static bool one_selected(char *name, size_t cap, bool *dir) {   /* name: 800 bytes hold any file name (255 UTF-16 units) */
    if (A.loc != LOC_FOLDER || A.searching || !A.list || fs_list_state(A.list) != FS_DONE || A.sel_n != 1) return false;
    int i = A.cursor;
    if (i < 0 || i >= A.vis_n || !A.sel[i]) for (i = 0; i < A.vis_n && !A.sel[i]; i++) {}
    if (i >= A.vis_n || (app_item(i)->flags & FS_INCOMING)) return false;
    snprintf(name, cap, "%s", app_item_name(i));
    *dir = (app_item(i)->flags & FS_DIR) != 0;
    return true;
}

void ui_ghost_why(void) {
    ui_crash_note(CR_AGENT, 2, 0);
    char nm[800];
    bool dir;
    int a, m;
    if (!one_selected(nm, sizeof nm, &dir)) { if (A.sel_n > 1) toast_info("Select one item", "Why is this here? explains one file or folder."); return; }
    if (!G.detected) { agent_detect(); G.detected = true; }
    if (!agent_choice(&a, &m) || !agent_found(a)) {   /* the first use: the picker opens, and the question goes after the choice */
        agent_detect();
        G.picking = G.want_pick = G.after_pick = G.after_fn = ui_ghost_why;
        return;
    }
    stamp st;   /* taken before anything is read: the answer is about the item as it was now */
    if (!stamp_of(A.path, nm, &st)) memset(&st, 0, sizeof st);
    char *prompt = malloc(60000);
    if (!prompt) return;
    agent_build_why_prompt(A.path, nm, dir, prompt, 60000);
    agent_job *j = agent_start(prompt, A.path, agent_timeout_ms());
    free(prompt);
    if (!j) { toast_bad("Could not start the agent", "Choose another one from the menu."); return; }
    stop_run(); clear_ghosts(); why_close();
    G.wjob = j; G.why = W_RUN; G.wruns++;
    snprintf(G.w_dir, sizeof G.w_dir, "%s", A.path);
    snprintf(G.w_name, sizeof G.w_name, "%s", nm);
    /* On first use the selection watcher has not recorded the selection yet. */
    snprintf(G.w_key, sizeof G.w_key, "%s\\%s", A.path, nm);
    G.w_st = st;
}

static void why_watch(void) {   /* the offer comes once the selection has rested on one item; a new selection starts the pause again */
    cui_ctx *ui = A.ui;
    char nm[800], key[sizeof G.w_key];
    bool dir, one = one_selected(nm, sizeof nm, &dir);
    snprintf(key, sizeof key, "%s\\%s", one ? A.path : "", one ? nm : "");
    if (strcmp(key, G.w_key)) { why_close(); snprintf(G.w_key, sizeof G.w_key, "%s", key); G.w_t0 = GetTickCount64(); G.w_gone = false; }
    if (!one || G.why != W_NONE || G.w_gone || !agent_why_offer() || G.job || G.n || G.picking || ui_popup_open_any(ui) || cui_wants_keyboard(ui)) return;
    ULONGLONG el = GetTickCount64() - G.w_t0;
    if (el >= W_PAUSE_MS) G.why = W_OFFER;
    else cui_request_wakeup(ui, (float)(W_PAUSE_MS - el) / 1000.0f + 0.05f);
}

static void why_take(int st, const char *text) {
    G.w_gone = true;
    G.why = W_NONE;
    if (st == AGENT_CANCELLED) return;
    if (st == AGENT_TIMEOUT) { toast_bad("The agent took too long", "It was stopped after 3 minutes."); return; }
    if (st == AGENT_FAILED) { toast_bad("The agent did not answer", "Check that it is signed in, or choose another one."); return; }
    if (!agent_parse_why(text, G.w_made, sizeof G.w_made, G.w_used, sizeof G.w_used, &G.w_verdict)) { toast_bad("The answer could not be read", "Nothing was changed."); return; }
    G.why = W_ANSWER;
}

/* ---- F2 ---- */

void ui_ghost_f2(const char *path, const char *name) {
    ui_crash_note(CR_AGENT, 3, 0);
    int a;
    G.f2_ready = false; G.f2_sug[0] = 0;
    snprintf(G.f2_path, sizeof G.f2_path, "%s", path);
    snprintf(G.f2_name, sizeof G.f2_name, "%s", name);
    drop_job(&G.f2job);
    const char *g = ui_ghost_for(name);
    if (g) { snprintf(G.f2_sug, sizeof G.f2_sug, "%s", g); G.f2_ready = true; return; }   /* a suggestion is already there */
    if (!agent_choice(&a, NULL) || !agent_looks_machine_made(name)) return;     /* F2 never opens the picker */
    if (!G.detected) { agent_detect(); G.detected = true; }
    if (!agent_found(a)) return;
    snprintf(G.f2_dir, sizeof G.f2_dir, "%s", A.path);
    const char *one[1] = { G.f2_name };
    start_run(A.path, one, 1, true);
}

const char *ui_ghost_f2_text(const char *path, bool *busy) {
    *busy = G.f2job && !strcmp(path, G.f2_path);
    if (!G.f2_ready || strcmp(path, G.f2_path)) return NULL;
    G.f2_vis_next = true;
    return G.f2_sug;
}

/* CUI turns every Tab into a focus move before the app reads keys, so the window procedure asks here first. */
bool ui_ghost_grab_tab(void) {
    if ((GetKeyState(VK_CONTROL) | GetKeyState(VK_MENU) | GetKeyState(VK_SHIFT)) & 0x8000) return false;
    int hit = G.f2_vis ? 2 : G.tab_ok ? 1 : 0;
    if (!hit) return false;
    G.tab_hit = hit; G.tab_age = 0;
    cui_request_redraw(A.ui);
    return true;
}

bool ui_ghost_f2_tab(void) {   /* the F2 box takes the suggestion once per Tab */
    if (G.tab_hit != 2) return false;
    G.tab_hit = 0;
    return true;
}

/* ---- accept and undo: the app's own rename job, one name after the other on one worker ---- */

static DWORD WINAPI worker_main(LPVOID p) {
    crash_thread_init();
    batch *b = p;
    ops_state *st = malloc(sizeof *st);   /* large: heap */
    for (int i = 0; i < b->n && st; i++) {
        char src[FS_PATH_MAX + 320];
        snprintf(src, sizeof src, "%s\\%s", b->dir, b->from[i]);
        const char *sp = src;
        stamp now;
        if (!stamp_of(b->dir, b->from[i], &now) || now.written != b->st[i].written || now.size != b->st[i].size || now.id != b->st[i].id || now.volume != b->st[i].volume) continue;   /* another file stands there now */
        ops_job *j = ops_start(OPS_RENAME, &sp, 1, NULL, b->to[i]);
        if (!j) continue;
        for (;;) { ops_poll(j, st); if (st->finished) break; Sleep(4); }
        b->ok[i] = st->errors == 0;
        ops_free(j);
    }
    free(st);
    InterlockedExchange(&G.wstate, 2);
    return 0;
}

static void start_batch(batch *b) {
    if (G.wstate != 0) { free(b); return; }
    G.wb = b;
    InterlockedExchange(&G.wstate, 1);
    G.worker = CreateThread(NULL, 0, worker_main, b, 0, NULL);
    if (!G.worker) { InterlockedExchange(&G.wstate, 0); free(b); G.wb = NULL; }
}

static batch *batch_new(const char *dir) {
    batch *b = calloc(1, sizeof *b);
    if (b) snprintf(b->dir, sizeof b->dir, "%s", dir);
    return b;
}

static void batch_add(batch *b, const char *from, const char *to, const stamp *st) {   /* a rename keeps the time and the size, so the stamp stays */
    int k = b->n++;
    snprintf(b->from[k], sizeof b->from[0], "%s", from);
    snprintf(b->to[k], sizeof b->to[0], "%s", to);
    b->st[k] = *st;
}

static void accept_all(void) {
    if (!G.n || G.wstate != 0 || G.job) return;
    batch *b = batch_new(G.dir);
    if (!b) return;
    for (int i = 0; i < G.n; i++) batch_add(b, G.g[i].old_name, G.g[i].new_name, &G.g_st[i]);
    clear_ghosts();
    start_batch(b);
}

static void start_undo(void) {
    if (!G.last || G.wstate != 0) return;
    batch *u = batch_new(G.last->dir);
    if (!u) return;
    for (int i = 0; i < G.last->n; i++) if (G.last->ok[i]) batch_add(u, G.last->to[i], G.last->from[i], &G.last->st[i]);   /* only what was renamed goes back */
    u->undo = true;
    free(G.last); G.last = NULL;
    if (u->n) start_batch(u); else free(u);
}

static void set_undo_toast(const char *title, const char *action) {   /* one Undo toast at a time */
    if (G.undo_toast) cui_toast_dismiss(A.ui, G.undo_toast - 1);
    G.undo_toast = cui_toast(A.ui, title, .action = action, .show_timer = true, .duration = 12) + 1;
}

static void worker_poll(void) {
    if (G.wstate == 1) { cui_request_wakeup(A.ui, 0.05f); return; }
    if (G.wstate != 2) return;
    WaitForSingleObject(G.worker, INFINITE);
    CloseHandle(G.worker); G.worker = NULL;
    batch *b = G.wb; G.wb = NULL;
    int ok = 0;
    for (int i = 0; i < b->n; i++) ok += b->ok[i];
    InterlockedExchange(&G.wstate, 0);
    if (ok < b->n) {
        char d[120]; snprintf(d, sizeof d, "%d of %d could not be renamed (name taken, file in use or changed).", b->n - ok, b->n);
        toast_bad(b->undo ? "Undo was incomplete" : "Some renames failed", d);
    }
    if (b->undo) {
        if (ok) toast_info(ok == 1 ? "1 rename undone" : "Renames undone", "");
        if (ok < b->n) {   /* what is still under its new name can be undone again */
            batch *l = batch_new(b->dir);
            if (l) {
                for (int i = 0; i < b->n; i++) if (!b->ok[i]) { batch_add(l, b->to[i], b->from[i], &b->st[i]); l->ok[l->n - 1] = true; }
                set_undo_toast("Some renames not undone", "Try again");
                free(G.last); G.last = l;
            }
        }
        free(b);
    }
    else if (ok) {
        char t[96];
        snprintf(t, sizeof t, "%d file%s renamed", ok, ok == 1 ? "" : "s");
        set_undo_toast(t, "Undo");
        free(G.last); G.last = b;
    } else free(b);
    if (A.loc == LOC_FOLDER && !A.searching) app_reload_quiet();
}

/* ---- keys ---- */

bool ui_ghost_took_undo(void) { return G.undo_taken; }

void ui_ghost_keys(void) {
    cui_ctx *ui = A.ui;
    G.undo_taken = false;
    if (cui_shortcut(ui, CUI_MOD_CTRL | CUI_MOD_SHIFT, CUI_KEY_R) && !cui_wants_keyboard(ui)) ui_ghost_suggest();
    if (cui_shortcut(ui, CUI_MOD_SHIFT, CUI_KEY_SLASH) && !cui_wants_keyboard(ui)) ui_ghost_why();
    if (ui_popup_open_any(ui) || cui_wants_keyboard(ui)) return;
    if (G.why && cui_key_pressed(ui, CUI_KEY_ESCAPE)) { why_close(); G.w_gone = true; }
    if ((G.n || G.job) && cui_key_pressed(ui, CUI_KEY_ESCAPE)) { stop_run(); clear_ghosts(); G.last_result = "dropped"; }
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_Z) && G.undo_toast) { cui_toast_dismiss(ui, G.undo_toast - 1); G.undo_toast = 0; G.undo_taken = true; start_undo(); }
}

/* ---- results ---- */

static void take_batch_result(int st, const char *text) {
    agent_pair *p = st == AGENT_DONE ? malloc(sizeof *p * GH_MAX) : NULL;
    int np = p ? agent_parse_names(text, p, GH_MAX) : 0;
    if (!np) {   /* nothing to show: what happened is told and kept for the checks */
        free(p);
        clear_ghosts();
        G.last_result = st == AGENT_CANCELLED ? "cancelled" : st == AGENT_TIMEOUT ? "timeout" : st == AGENT_FAILED ? "failed" : "broken";
        if (st == AGENT_TIMEOUT) toast_bad("The agent took too long", "Stopped after 3 minutes. Try fewer files.");
        else if (st == AGENT_FAILED) toast_bad("The agent did not answer", "Is it signed in? Or choose another one.");
        else if (st == AGENT_DONE) toast_bad("The answer could not be read", "The answer had no names. Nothing was changed.");
        return;
    }
    G.n = 0;
    for (int k = 0; k < np && G.n < GH_MAX; k++) {
        int ai = 0, dup = 0;
        while (ai < G.asked && _stricmp(G.asked_names[ai], p[k].old_name)) ai++;
        const char *asked = G.asked_names[ai];   /* ai == G.asked: the agent named a file that was not asked about */
        char nn[300];
        if (ai == G.asked || !agent_clean_name(asked, p[k].new_name, nn, sizeof nn) || !strcmp(nn, asked)) continue;   /* a name the agent left as it was is no suggestion */
        for (int i = 0; i < G.n; i++) dup |= !_stricmp(G.g[i].old_name, asked);
        if (dup) continue;
        make_unique(G.dir, asked, nn, sizeof nn, G.n);
        snprintf(G.g[G.n].old_name, sizeof G.g[G.n].old_name, "%s", asked);
        snprintf(G.g[G.n].new_name, sizeof G.g[G.n].new_name, "%s", nn);
        G.g_st[G.n++] = G.asked_st[ai];
    }
    free(p);
    G.last_result = G.n ? "ok" : "none";
    if (!G.n) { clear_ghosts(); toast_info("No better names", ""); }
    cui_request_redraw(A.ui);
}

void ui_agent_deadline(const struct agent_job *job) {
    float delay = agent_wake_seconds(job);
    if (delay >= 0.0f) cui_request_wakeup(A.ui, delay);
}

static void poll_jobs(void) {
    if (G.job) {
        const char *text; double sec;
        int st = agent_poll(G.job, &text, &sec);
        G.t_run = sec;
        if (st == AGENT_RUNNING) ui_agent_deadline(G.job);
        else {
            if (strcmp(G.dir, A.path)) { clear_ghosts(); G.last_result = "left"; }   /* the folder was left: the answer is of no use */
            else take_batch_result(st, text);
            agent_free(G.job); G.job = NULL;
        }
    }
    if (G.wjob) {
        const char *text; double sec;
        int st = agent_poll(G.wjob, &text, &sec);
        if (st == AGENT_RUNNING) cui_request_wakeup(A.ui, 30.0f);   /* the job wakes the window itself when it ends; this is only a safety net */
        else { why_take(st, text); agent_free(G.wjob); G.wjob = NULL; cui_request_redraw(A.ui); }
    }
    if (G.f2job) {
        const char *text; double sec;
        int st = agent_poll(G.f2job, &text, &sec);
        if (st == AGENT_RUNNING) ui_agent_deadline(G.f2job);
        else {
            agent_pair p[2];
            char nn[300];
            if (st == AGENT_DONE && agent_parse_names(text, p, 2) > 0 && !_stricmp(p[0].old_name, G.f2_name) &&
                agent_clean_name(G.f2_name, p[0].new_name, nn, sizeof nn) && !strcmp(G.f2_dir, A.path)) {
                make_unique(G.f2_dir, G.f2_name, nn, sizeof nn, 0);
                snprintf(G.f2_sug, sizeof G.f2_sug, "%s", nn);
                G.f2_ready = true;
            }
            agent_free(G.f2job); G.f2job = NULL;
            cui_request_redraw(A.ui);
        }
    }
}

/* ---- the bar, the picker ---- */

static void reset_picker(void) {
    G.after_fn = NULL;
    G.after_pick = G.picking = false;
    G.pick_frames = 0;
}

static void picker(void) {
    cui_ctx *ui = A.ui;
    int ca = -1, cm = -1;
    agent_choice(&ca, &cm);
    if (ui_motion_popover_begin(ui, "agentpick", &(cui_popover_opts){ .placement = CUI_PLACE_TOP, .width = 260, .pad = 10, .gap = 8 },
                                UI_MOTION_CTX_S, UI_MOTION_POP_DY)) {
        bool picked = false;
        G.pop_open = 1; G.pick_n = 0;
        cui_column(ui, .width = CUI_FILL, .gap = 2) {
            cui_text(ui, "Agent and model", .font = CUI_FONT_MEDIUM, .size = 15);
            if (!agent_found_count()) {
                cui_text(ui, "No agent found on this computer. Install one and open this menu again:", .color = CUI_COLOR_TEXT_MUTED);
                for (int a = 0; a < agent_real_count(); a++) { char l[160]; snprintf(l, sizeof l, "%s: %s", agent_title(a), agent_get_url(a)); cui_text(ui, l, .color = CUI_COLOR_TEXT_MUTED); }
            }
            for (int a = 0; a < agent_count(); a++) {
                if (!agent_found(a)) continue;
                for (int m = 0; m < agent_model_count(a); m++) {
                    char l[96];
                    snprintf(l, sizeof l, "%s \xC2\xB7 %s", agent_title(a), agent_model_title(a, m));
                    bool hit = cui_button(ui, l, .size = CUI_SIZE_SM, .variant = (a == ca && m == cm) ? CUI_BUTTON_SECONDARY : CUI_BUTTON_GHOST);
                    if (G.pick_n < 16) G.r_pick[G.pick_n++] = cui_last_rect(ui);
                    if (hit) {
                        agent_choice_set(a, m);
                        picked = true;
                    }
                }
            }
            for (int a = 0; a < agent_count(); a++) if (!agent_found(a) && a < agent_real_count() && agent_found_count()) {
                char l[160]; snprintf(l, sizeof l, "%s is not installed: %s", agent_title(a), agent_get_url(a));
                cui_text(ui, l, .color = CUI_COLOR_TEXT_MUTED, .size = 12);
            }
        }
        cui_popover_end(ui);
        if (picked) {
            cui_popover_close(ui, "agentpick");
            void (*fn)(void) = G.after_fn;
            bool after = G.after_pick;
            reset_picker();
            G.pop_open = 0;
            if (after) { if (fn) fn(); else ui_ghost_suggest(); }
        } else if (++G.pick_frames == 1) cui_request_wakeup(ui, 0.0f);
    } else G.pop_open = 0;
    if (G.pick_frames > 1 && !cui_popover_is_open(ui, "agentpick")) reset_picker();
}

static void trash_asked(void) {   /* the answer was about one item: if another file stands at that path now, the card closes and nothing moves */
    stamp now;
    bool same = stamp_of(G.w_dir, G.w_name, &now) && now.written == G.w_st.written && now.size == G.w_st.size && now.id == G.w_st.id && now.volume == G.w_st.volume;
    why_close(); G.w_gone = true;
    if (same) act_trash_path(G.w_dir, G.w_name);   /* the verified file itself, not whatever the selection holds now */
    else toast_info("The item changed", "Nothing was moved. Ask again.");
}

static void finish_bar(cui_ctx *ui, int focus_start, bool keep) {
    if (keep) {
        G.bar = ui->nodes[cui__current(ui)].id;
        ui_motion_inline_begin(ui, &G.card_motion, G.card_gen, UI_MOTION_CARD_S, UI_MOTION_PANEL_A0, UI_MOTION_DIALOG_DY);
    } else ui_motion_discard_only_child(ui, focus_start);
}

static const cui_box bar_wrap = {
    .width = { CUI_SIZE_GROW, 1 }, .height = { CUI_SIZE_GROW, 1 },
    .align = CUI_ALIGN_START, .justify = CUI_JUSTIFY_END, .pad = 16
};
static const cui_button_opts bar_button = { .size = CUI_SIZE_SM };
static const cui_button_opts bar_primary = { .size = CUI_SIZE_SM, .variant = CUI_BUTTON_PRIMARY };

static __declspec(noinline) void bar_caption(cui_ctx *ui, const char *text) {
    cui_text(ui, text, .color = CUI_COLOR_TEXT_MUTED, .size = 12);
}

static __declspec(noinline) void picker_chip(cui_ctx *ui, const char *chip) {
    static const cui_button_opts button = {
        .size = CUI_SIZE_SM, .variant = CUI_BUTTON_GHOST, .icon_right = CUI_ICON_CHEVRON_DOWN
    };
    if (cui_button_ex(ui, chip, &button)) {
        G.picking = G.want_pick = true;
        agent_detect();
    }
    G.r_chip = cui_last_rect(ui);
    if (G.want_pick) {
        G.want_pick = false;
        G.pick_frames = 0;
        cui_popover_open(ui, "agentpick");
    }
}

static __declspec(noinline) void why_fact(cui_ctx *ui, const char *label, const char *text) {
    cui_column(ui, .gap = 2) {
        bar_caption(ui, label);
        cui_text(ui, text, .width = CUI_FILL);
    }
}

static void why_card(void) {   /* the answer: the verdict first, then who made it and whether it is used; the app does any Trash move, on a click */
    cui_ctx *ui = A.ui;
    static const char *word[] = { "Safe to trash", "Check first", "Keep it" };
    int v = G.w_verdict;
    char chip[96], nm[UI_NAME_BYTES];
    agent_choice_text(chip, sizeof chip);
    ui_fit_name(G.w_name, 300, 12, nm);
    CUI__SCOPE(cui_column_begin(ui, &bar_wrap), cui_box_end(ui)) {
        cui_column(ui, .id = "ghostbar", .width = CUI_PX(420), .bg = CUI_COLOR_SURFACE_RAISED, .radius = 14, .border = 1, .border_color = CUI_COLOR_BORDER,
                   .elevation = CUI_ELEVATION_FLOATING, .pad = 16, .gap = 12) {
            int focus_start = ui->focus_count;
            cui_column(ui, .gap = 4) {
                cui_text(ui, word[v], .font = CUI_FONT_MEDIUM, .size = 24, .color = v == 0 ? CUI_COLOR_SUCCESS : v == 1 ? CUI_COLOR_WARNING : CUI_COLOR_DANGER);
                cui_text(ui, nm, .color = CUI_COLOR_TEXT_MUTED, .size = 12, .nowrap = true);
            }
            why_fact(ui, "Made by", G.w_made);
            why_fact(ui, "Still used", G.w_used);
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                if (v != 2) {
                    if (cui_button(ui, "Move to Trash", .size = CUI_SIZE_SM, .variant = v == 0 ? CUI_BUTTON_PRIMARY : CUI_BUTTON_SECONDARY, .icon = CUI_ICON_TRASH_2)) trash_asked();
                    G.r_trash = cui_last_rect(ui);
                }
                if (cui_button_ex(ui, "Done", &bar_button)) { why_close(); G.w_gone = true; }
                G.r_done = cui_last_rect(ui);
                picker_chip(ui, chip);
            }
            finish_bar(ui, focus_start, G.why == W_ANSWER);
        }
    }
}

void ui_ghost_frame(void) {
    if (!agent_settings_loaded()) return;   /* passive selection does no AI work until its first explicit use */
    cui_ctx *ui = A.ui;
    if (strcmp(G.dir, A.path) && (G.n || G.job)) { stop_run(); clear_ghosts(); }   /* another folder: the suggestions are of the old one */
    if ((A.loc != LOC_FOLDER || A.searching) && (G.n || G.job)) { stop_run(); clear_ghosts(); }   /* search results come from many folders: names would be matched by name only */
    agent_set_notify(A.hwnd);
    poll_jobs();
    worker_poll();
    why_watch();
    G.tab_ok = !act_modal_open() && G.n && !G.job && !ui_popup_open_any(ui) && !cui_wants_keyboard(ui);   /* what a Tab press may take (see ui_ghost_grab_tab) */
    if (G.tab_hit == 1 && G.tab_ok) { G.tab_hit = 0; accept_all(); }
    if (G.tab_hit && ++G.tab_age > 2) G.tab_hit = 0;
    G.f2_vis = G.f2_vis_next; G.f2_vis_next = false;
    if (G.undo_toast && cui_toast_action_clicked(ui, G.undo_toast - 1)) { G.undo_toast = 0; start_undo(); }
    if (G.click[0]) {
        char nm[300] = "", sg[300];
        for (int i = 0; i < G.n; i++) if (!strcmp(G.g[i].new_name, G.click)) { snprintf(nm, sizeof nm, "%s", G.g[i].old_name); snprintf(sg, sizeof sg, "%s", G.g[i].new_name); }
        G.click[0] = 0;
        if (nm[0]) act_rename_edit(nm, sg);
    }
    G.bar = 0;
    memset(&G.r_chip, 0, sizeof G.r_chip);
    memset(&G.r_accept, 0, sizeof G.r_accept); memset(&G.r_drop, 0, sizeof G.r_drop); memset(&G.r_cancel, 0, sizeof G.r_cancel);
    G.r_why = G.r_off = G.r_done = G.r_trash = (cui_rect){ 0 };
    if (!G.picking) G.pop_open = 0;
    bool running = G.job != NULL, show = G.picking || running || G.n > 0 || G.why;
    int mode = !show ? 0 : (G.why == W_ANSWER && !G.picking) ? 2 : 1;
    if (mode != G.card_mode) {
        G.card_mode = mode;
        if (mode != 0) G.card_gen++;
    }
    if (!show) return;
    if (mode == 2) { why_card(); return; }
    char chip[96], message[96];
    const char *status = message;
    agent_choice_text(chip, sizeof chip);
    if (G.picking && !running && !G.n)
        status = G.why || G.after_fn == ui_ghost_why ? "Which agent should look into it?" :
                 G.after_fn ? "Which agent should read the files?" : "Pick an agent";
    else if (G.why == W_RUN) status = "Looking into itâ¦";
    else if (running) {   /* the text never changes width, so Cancel stays under the pointer */
        snprintf(message, sizeof message, "Reading %d file%s\xE2\x80\xA6", G.asked, G.asked == 1 ? "" : "s");
    } else snprintf(message, sizeof message, "%d name%s suggested", G.n, G.n == 1 ? "" : "s");
    CUI__SCOPE(cui_column_begin(ui, &bar_wrap), cui_box_end(ui)) {
        cui_row(ui, .id = "ghostbar", .bg = CUI_COLOR_SURFACE_RAISED, .radius = 14, .border = 1, .border_color = CUI_COLOR_BORDER,
                .elevation = CUI_ELEVATION_FLOATING, .pad_x = 12, .pad_y = 7, .gap = 8, .align = CUI_ALIGN_CENTER) {
            int focus_start = ui->focus_count;
            bool dropped = false;
            cui_icon(ui, CUI_ICON_SPARKLES, 16, cui_color_of(ui, CUI_COLOR_ACCENT));
            if (G.why == W_OFFER && !G.picking && !running && !G.n) {
                if (cui_button_ex(ui, "Why is this here?", &bar_primary)) ui_ghost_why();
                G.r_why = cui_last_rect(ui);
            } else cui_text(ui, status, .nowrap = true);
            picker_chip(ui, chip[0] ? chip : "Choose an agent");
            if (G.picking) picker();
            bool why_running = G.why == W_RUN && !G.picking;
            if (G.why == W_OFFER && !G.picking && !running && !G.n) {
                if (cui_button(ui, "Don't offer", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_GHOST)) { agent_why_offer_set(false); G.why = W_NONE; }
                G.r_off = cui_last_rect(ui);
            } else if (why_running || running) {
                if (cui_button_ex(ui, "Cancel", &bar_button)) agent_cancel(why_running ? G.wjob : G.job);
                G.r_cancel = cui_last_rect(ui);
            } else if (G.n) {
                if (cui_button_ex(ui, "Accept all", &bar_primary)) accept_all();
                G.r_accept = cui_last_rect(ui);
                bar_caption(ui, "Tab");
                if (cui_button_ex(ui, "Drop", &bar_button)) { clear_ghosts(); G.last_result = "dropped"; dropped = true; }
                G.r_drop = cui_last_rect(ui);
                bar_caption(ui, "Esc");
            }
            finish_bar(ui, focus_start, !dropped);
        }
    }
}

/* ---- test state ---- */

static void jt(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); if ((unsigned char)*s >= 32) fputc(*s, f); }
    fputc('"', f);
}

static void snapshot_rects(FILE *f, const cui_rect *rects, int count) {
    fputs(",\"rects\":[", f);
    for (int i = 0; i < count; i++) {
        const cui_rect *r = &rects[i];
        fprintf(f, "%s[%.1f,%.1f,%.1f,%.1f]", i ? "," : "", r->x, r->y, r->w, r->h);
    }
    fputc(']', f);
}

void ui_ghost_snapshot(FILE *f) {
    char c[96] = "";
    if (agent_settings_loaded()) agent_choice_text(c, sizeof c);
    fprintf(f, ",\"ghost\":{\"loaded\":%d,\"choice\":", agent_settings_loaded()); jt(f, c);
    fprintf(f, ",\"found\":[");
    int k = 0;
    for (int a = 0; a < agent_count(); a++) if (agent_found(a)) { fprintf(f, "%s", k++ ? "," : ""); jt(f, agent_id(a)); }
    fprintf(f, "],\"running\":%d,\"picking\":%d,\"pop\":%d,\"runs\":%d,\"result\":", G.job != NULL, G.picking, G.pop_open, G.runs);
    jt(f, G.last_result ? G.last_result : "");
    fprintf(f, ",\"f2\":{\"busy\":%d,\"text\":", G.f2job != NULL);
    jt(f, G.f2_ready ? G.f2_sug : "");
    fprintf(f, "},\"batch\":%d,\"undo\":%d,\"pairs\":[", G.wstate != 0, G.undo_toast != 0);
    for (int i = 0; i < G.n; i++) { fprintf(f, "%s[", i ? "," : ""); jt(f, G.g[i].old_name); fputc(',', f); jt(f, G.g[i].new_name); fputc(']', f); }
    cui_rect r[] = { G.r_chip, G.r_accept, G.r_drop, G.r_cancel, G.r_pick[0], G.r_pick[1], G.r_pick[2], G.r_pick[3], bar_rect() };
    fputc(']', f);
    snapshot_rects(f, r, 9);
    fprintf(f, ",\"why\":{\"state\":%d,\"runs\":%d,\"verdict\":%d,\"offer\":%d,\"made\":", G.why, G.wruns, G.w_verdict, !agent_settings_loaded() || agent_why_offer());
    jt(f, G.why == W_ANSWER ? G.w_made : ""); fprintf(f, ",\"used\":"); jt(f, G.why == W_ANSWER ? G.w_used : "");
    cui_rect w[] = { G.r_why, G.r_off, G.r_done, G.r_trash, G.r_cancel, G.r_chip };
    snapshot_rects(f, w, 6);
    fputs("}}", f);
}

void ui_ghost_shutdown(void) {
    ui_what_shutdown();
    stop_run();
    why_close();
    drop_job(&G.f2job);
    if (G.worker) { WaitForSingleObject(G.worker, INFINITE); CloseHandle(G.worker); G.worker = NULL; }
    free(G.last); G.last = NULL;
}
