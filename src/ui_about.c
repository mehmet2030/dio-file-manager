/* About lines: the agent reads the files of a folder and writes one line about each; the lines show grey under (grid) or beneath the Details columns for
   each file, never inside the user's folders (they live in aboutlines.c's file under AppData, keyed to name, size and
   modified time). The agent only reads (agent.c). The offer and the run share the bar of Ghost names (ui_ghost.c): same
   agent choice, same chip to change it. */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "cui_internal.h"
#include "agent.h"
#include "aboutlines.h"

enum { AB_BATCH = 30, AB_MAX = 120, AB_OPENS = 3 };

static struct {
    agent_job *job;
    char dir[FS_PATH_MAX];                 /* the folder the run is for */
    char name[AB_MAX][300];
    unsigned long long size[AB_MAX], mtime[AB_MAX];
    int total, next, batch_n, got;
    bool offer, detected, stale, whole;    /* whole: the offer's button was pressed, the run covers the whole folder, not the selection */
    int offer_n, opens, runs;
    char seen[FS_PATH_MAX], dismissed[FS_PATH_MAX], clear_dir[FS_PATH_MAX];
    int clear_toast;                       /* toast id + 1 */
    const char *result;                    /* test state: "ok", "failed", "timeout", "cancelled", "none" */
    cui_rect r_go, r_no, r_cancel;
    /* Annotated rows in view order; the text belongs to aboutlines.c. */
    const void *c_list; char c_path[FS_PATH_MAX]; int c_vis, cn, ccap; unsigned c_gen;   /* c_gen: the navigation number (a quick F5 can reuse the list's address) */
    struct { const char *text; int row; float height, extra_end; } *c;
    float list_width, list_size;
} G;   /* all zero: it stays out of the exe file */

static void toast_info(const char *t, const char *d) { cui_toast(A.ui, t, .description = d, .duration = 6); }
static void toast_bad(const char *t, const char *d) { cui_toast(A.ui, t, .description = d, .tone = CUI_TONE_DANGER, .duration = 8); }

static bool folder_ready(void) { return A.loc == LOC_FOLDER && !A.searching && A.list && fs_list_state(A.list) == FS_DONE; }

void ui_about_invalidate(void) { G.stale = true; }

static void refresh(void) {
    if (!folder_ready()) { G.cn = 0; G.c_list = NULL; return; }
    if (!G.stale && G.c_list == A.list && G.c_vis == A.vis_n && G.c_gen == (unsigned)A.nav_gen && !strcmp(G.c_path, A.path)) return;
    G.stale = false; G.c_list = A.list; G.c_gen = (unsigned)A.nav_gen; G.c_vis = A.vis_n; G.cn = 0; G.list_width = 0;
    snprintf(G.c_path, sizeof G.c_path, "%s", A.path);
    if (al_off()) return;
    for (int i = 0; i < A.vis_n; i++) {
        const fs_entry *e = app_item(i);
        if (e->flags & (FS_DIR | FS_INCOMING)) continue;
        const char *t = al_find(A.path, app_item_name(i), e->size, e->mtime);
        if (!t) continue;
        if (G.cn == G.ccap) {
            int nc = G.ccap ? G.ccap * 2 : 64;
            void *nb = realloc(G.c, (size_t)nc * sizeof *G.c);
            if (!nb) return;
            G.c = nb; G.ccap = nc;
        }
        G.c[G.cn].row = i; G.c[G.cn].text = t; G.c[G.cn].extra_end = 0; G.cn++;
    }
}

static int about_row_at_or_after(int row) {
    int lo = 0, hi = G.cn;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (G.c[mid].row < row) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

const char *ui_about_for(int row) {
    refresh();
    int i = about_row_at_or_after(row);
    return i < G.cn && G.c[i].row == row ? G.c[i].text : NULL;
}

bool ui_about_active(void) { refresh(); return G.cn > 0; }

bool ui_about_list_prepare(float width) {
    if (!ui_about_active()) return false;
    cui_ctx *ui = A.ui;
    float size = cui__fs(ui, cui_theme_get(ui)->text_body);
    bool resize = G.list_width != width || G.list_size != size;
    float extra = 0;
    for (int i = 0; i < G.cn; i++) {
        if (resize) {
            const char *text = G.c[i].text;
            int lines = cui__text_wrap(ui, CUI_FONT_BODY, size, text, (int)strlen(text), width + 0.5f, NULL, 0);
            G.c[i].height = ceilf(lines * size * 1.3f) + 4;
        }
        if (!ui_ghost_for(app_item_name(G.c[i].row))) extra += G.c[i].height;
        G.c[i].extra_end = extra;
    }
    G.list_width = width; G.list_size = size;
    return extra > 0;
}

float ui_about_list_extra_before(int row) {
    int i = about_row_at_or_after(row);
    return i ? G.c[i - 1].extra_end : 0;
}

/* ---- the run: files in batches of 30, one agent process after the other ---- */

static bool start_batch(void) {
    const char *names[AB_BATCH];
    int n = G.total - G.next < AB_BATCH ? G.total - G.next : AB_BATCH;
    char head[1600];
    for (int k = 0; k < n; k++) names[k] = G.name[G.next + k];
    char *prompt = malloc(200000);
    if (!prompt) return false;
    snprintf(head, sizeof head,
        "About lines for the files in this folder: %s\n"
        "You may only read. Do not change, create or delete anything. Open the listed files that you need to see (pictures, PDFs, documents) to learn what each one is.\n"
        "For each file write ONE line of at most 100 characters that says what the file is and what it is for. Do not repeat the file name. "
        "Write the line in the language of the file's own content (a Persian text gets a Persian line); when the language is unclear, use English.\n"
        "Reply with JSON only, no other text, in this shape (\"old\" is the exact file name, \"new\" is your line): {\"names\":[{\"old\":\"<file name>\",\"new\":\"<the line>\"}]}\n"
        "Files:\n", G.dir);
    agent_build_list(head, G.dir, names, n, prompt, 200000);
    G.job = agent_start(prompt, G.dir, agent_timeout_ms());
    free(prompt);
    if (!G.job) return false;
    G.batch_n = n; G.runs++;
    cui_request_redraw(A.ui);
    return true;
}

static void finish(void) {
    al_save();
    G.stale = true;
    G.total = G.next = 0;
    if (G.got) { char t[64]; snprintf(t, sizeof t, G.got == 1 ? "%d line added" : "%d lines added", G.got); toast_info(t, "Kept in the app's settings, not in the folder."); G.result = "ok"; }
    else if (!G.result) { G.result = "none"; toast_info("No lines this time", "The agent sent nothing that could be used."); }
    cui_request_redraw(A.ui);
}

void ui_about_start(void) {
    int a, m;
    if (G.job || !folder_ready()) { G.whole = false; return; }
    if (!G.detected) { agent_detect(); G.detected = true; }
    if (!agent_choice(&a, &m) || !agent_found(a)) { agent_detect(); ui_ghost_pick(ui_about_start); return; }   /* the first use: the picker opens, the run starts after the choice */
    bool any_sel = false, sel_file = false;   /* a selection of folders only is still a selection: it never turns into the whole folder */
    for (int i = 0; i < A.vis_n && !G.whole; i++) if (A.sel[i]) { any_sel = true; if (!(app_item(i)->flags & (FS_DIR | FS_INCOMING))) sel_file = true; }
    G.whole = false;
    G.total = 0;
    for (int i = 0; i < A.vis_n && G.total < AB_MAX; i++) {
        const fs_entry *e = app_item(i);
        if ((e->flags & (FS_DIR | FS_INCOMING)) || (any_sel && !A.sel[i])) continue;
        if (al_find(A.path, app_item_name(i), e->size, e->mtime)) continue;   /* a file that has its line is not read again */
        snprintf(G.name[G.total], sizeof G.name[0], "%s", app_item_name(i));
        G.size[G.total] = e->size; G.mtime[G.total] = e->mtime; G.total++;
    }
    if (!G.total) { toast_info(any_sel && !sel_file ? "Select files to read" : "Every file here has its line", ""); return; }
    ui_ghost_drop();   /* suggested names waiting for Accept would share the bar: the run needs it for its Cancel */
    G.offer = false; G.next = G.got = 0; G.result = NULL;
    snprintf(G.dir, sizeof G.dir, "%s", A.path);
    if (!start_batch()) { G.total = 0; toast_bad("Could not start the agent", "Choose another one from the menu."); }
}

void ui_about_poll(void) {
    if (strcmp(G.seen, A.path) || A.loc != LOC_FOLDER) { snprintf(G.seen, sizeof G.seen, "%s", A.path); G.opens = 0; G.offer = false; }
    if (G.clear_toast && cui_toast_action_clicked(A.ui, G.clear_toast - 1)) { G.clear_toast = 0; al_restore_dir(G.clear_dir); G.stale = true; }
    if (!G.job) return;
    const char *text;
    int st = agent_poll(G.job, &text, NULL);
    if (st == AGENT_RUNNING) { ui_agent_deadline(G.job); return; }
    if (st == AGENT_DONE) {
        agent_pair *p = malloc(sizeof *p * AB_BATCH);
        int np = p ? agent_parse_names(text, p, AB_BATCH) : 0;
        for (int k = 0; k < np; k++)
            for (int i = G.next; i < G.next + G.batch_n; i++)
                if (!_stricmp(G.name[i], p[k].old_name) && al_put(G.dir, G.name[i], G.size[i], G.mtime[i], p[k].new_name)) { G.got++; break; }
        free(p);
    }
    agent_free(G.job); G.job = NULL;
    G.next += G.batch_n;
    if (st == AGENT_FAILED) { G.result = "failed"; toast_bad("The agent did not answer", "Check that it is signed in, or choose another one."); }
    else if (st == AGENT_TIMEOUT) { G.result = "timeout"; toast_bad("The agent took too long", "It was stopped after 3 minutes."); }
    else if (st == AGENT_CANCELLED) G.result = "cancelled";
    if (st == AGENT_DONE && G.next < G.total) { if (start_batch()) return; }
    finish();
}

/* ---- the offer: after three files opened in one folder ---- */

void ui_about_opened(void) {
    if (!folder_ready() || G.job || G.offer || al_off() || !strcmp(G.dismissed, A.path)) return;
    snprintf(G.seen, sizeof G.seen, "%s", A.path);
    if (++G.opens < AB_OPENS) return;
    if (!G.detected) { agent_detect(); G.detected = true; }
    if (!agent_found_count()) return;
    int n = 0;
    for (int i = 0; i < A.vis_n; i++) {
        const fs_entry *e = app_item(i);
        if (!(e->flags & (FS_DIR | FS_INCOMING)) && !al_find(A.path, app_item_name(i), e->size, e->mtime)) n++;
    }
    if (!n) return;
    G.offer = true; G.offer_n = n;
    cui_request_redraw(A.ui);
}

void ui_about_menu_start(void) { G.whole = false; ui_about_start(); }
void ui_about_dismiss(void) { G.whole = false; if (G.offer) { snprintf(G.dismissed, sizeof G.dismissed, "%s", A.path); G.offer = false; } }
int ui_about_state(void) { return G.job ? 2 : G.offer ? 1 : 0; }

void ui_about_status(char *out, size_t cap) {
    if (G.job) snprintf(out, cap, "Reading %d files\xE2\x80\xA6", G.total);
    else snprintf(out, cap, G.offer_n == 1 ? "%d file" : "%d files", G.offer_n);
}

void ui_about_buttons(void) {   /* inside the row of the bar, after the chip */
    cui_ctx *ui = A.ui;
    memset(&G.r_go, 0, sizeof G.r_go); memset(&G.r_no, 0, sizeof G.r_no); memset(&G.r_cancel, 0, sizeof G.r_cancel);
    if (G.job) {
        if (cui_button(ui, "Cancel", .size = CUI_SIZE_SM)) agent_cancel(G.job);
        G.r_cancel = cui_last_rect(ui);
    } else {
        if (cui_button(ui, "Tell me what these are", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_PRIMARY)) { G.whole = true; ui_about_start(); }
        G.r_go = cui_last_rect(ui);
        if (cui_icon_button(ui, CUI_ICON_X, .tooltip = "Not now")) ui_about_dismiss();   /* the mock's close mark; Esc does the same */
        G.r_no = cui_last_rect(ui);
    }
}

/* ---- View menu: switch the lines off, clear this folder's ---- */

bool ui_about_off(void) { return al_off(); }
void ui_about_toggle(void) { al_set_off(!al_off()); G.stale = true; }
bool ui_about_have_here(void) { refresh(); return G.cn > 0; }

void ui_about_clear(void) {
    if (!folder_ready()) return;
    int n = al_clear_dir(A.path);
    G.stale = true;
    if (!n) return;
    snprintf(G.clear_dir, sizeof G.clear_dir, "%s", A.path);
    if (G.clear_toast) cui_toast_dismiss(A.ui, G.clear_toast - 1);
    G.clear_toast = cui_toast(A.ui, "About lines of this folder cleared", .action = "Undo", .show_timer = true, .duration = 12) + 1;
}

/* ---- test state, shutdown ---- */

void ui_about_snapshot(FILE *f) {
    refresh();
    fprintf(f, ",\"about\":{\"lines\":%d,\"offer\":%d,\"running\":%d,\"runs\":%d,\"opens\":%d,\"off\":%d,\"result\":\"%s\",\"pairs\":[",
            G.cn, G.offer, G.job != NULL, G.runs, G.opens, al_off(), G.result ? G.result : "");
    for (int i = 0; i < G.cn; i++) {
        fprintf(f, "%s[\"", i ? "," : "");
        for (const char *s = app_item_name(G.c[i].row); *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); if ((unsigned char)*s >= 32) fputc(*s, f); }
        fprintf(f, "\",\"");
        for (const char *s = G.c[i].text; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); if ((unsigned char)*s >= 32) fputc(*s, f); }
        fprintf(f, "\"]");
    }
    cui_rect r[] = { G.r_go, G.r_no, G.r_cancel };
    fprintf(f, "],\"rects\":[");
    for (int i = 0; i < 3; i++) fprintf(f, "%s[%.1f,%.1f,%.1f,%.1f]", i ? "," : "", r[i].x, r[i].y, r[i].w, r[i].h);
    fprintf(f, "]}");
}

void ui_about_shutdown(void) {
    if (G.job) { agent_free(G.job); G.job = NULL; }
}
