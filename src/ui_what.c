/* One requested item, one answer beside it. Nothing is stored or generated on entry. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "ui_motion.h"
#include "agent.h"
#include "dlgtext.h"

static struct {
    agent_job *job;
    char dir[FS_PATH_MAX], name[800], text[1400];
    bool visible, open;
    int runs, state, nav;
} G;

void ui_what_shutdown(void) {
    if (G.job) { agent_free(G.job); G.job = NULL; }
    G.visible = G.open = false;
}

void ui_what_start(void) {
    ui_crash_note(CR_AGENT, 0, 0);
    if (A.loc != LOC_FOLDER || A.searching || A.sel_n != 1 || A.cursor < 0 || A.cursor >= A.vis_n ||
        !A.sel[A.cursor] || (app_item(A.cursor)->flags & FS_INCOMING)) return;
    int a, m;
    agent_detect();
    if (!agent_choice(&a, &m) || !agent_found(a)) { ui_ghost_pick(ui_what_start); return; }
    ui_what_shutdown();
    snprintf(G.dir, sizeof G.dir, "%s", A.path);
    snprintf(G.name, sizeof G.name, "%s", app_item_name(A.cursor));
    G.nav = A.nav_gen;
    char prompt[60000];
    agent_build_what_prompt(G.dir, G.name, (app_item(A.cursor)->flags & FS_DIR) != 0, prompt, sizeof prompt);
    G.job = agent_start(prompt, G.dir, agent_timeout_ms());
    G.runs++; G.visible = G.open = true; G.state = G.job ? 1 : 3;
    snprintf(G.text, sizeof G.text, G.job ? "Reading this item\xE2\x80\xA6" : "Could not start the agent. Choose another agent and try again.");
    cui_request_redraw(A.ui);
}

static float text_width(void *ctx, const char *s, int len) {
    return cui_measure_text(ctx, CUI_FONT_BODY, 16, s, len).width;
}

/* Called immediately after the item anchor, shared with Rename. */
void ui_what_frame(void) {
    if (!G.visible) return;
    cui_ctx *ui = A.ui;
    if (A.loc != LOC_FOLDER || A.searching || A.sel_n != 1 || A.cursor < 0 || A.cursor >= A.vis_n ||
        !A.sel[A.cursor] || G.nav != A.nav_gen || strcmp(G.dir, A.path) || strcmp(G.name, app_item_name(A.cursor))) {
        cui_popover_close(ui, "what-is-this"); ui_what_shutdown(); return;
    }
    if (G.job) {
        const char *text;
        int st = agent_poll(G.job, &text, NULL);
        if (st == AGENT_RUNNING) ui_agent_deadline(G.job);
        else {
            G.state = 3;
            if (st == AGENT_DONE && agent_parse_what(text, G.text, sizeof G.text)) G.state = 2;
            else snprintf(G.text, sizeof G.text, "%s", st == AGENT_TIMEOUT ? "The agent took too long. Try again." :
                st == AGENT_DONE ? "The answer could not be read. Try again." : "The agent did not answer. Check that it is signed in, then try again.");
            agent_free(G.job); G.job = NULL;
        }
    }
    if (G.open) { cui_popover_open(ui, "what-is-this"); G.open = false; }
    float width = fminf(400, cui_viewport_size(ui).x - 32);
    cui_popover_opts opts = { .placement = CUI_PLACE_BOTTOM_START, .width = width, .pad = 16, .gap = 8 };
    if (ui_motion_popover_begin(ui, "what-is-this", &opts, UI_MOTION_CTX_S, UI_MOTION_POP_DY)) {
        char name[2400], text[2800];
        dlg_break_lines(G.name, name, sizeof name, width - 32, text_width, ui, 1000);
        dlg_break_lines(G.text, text, sizeof text, width - 32, text_width, ui, 1000);
        cui_text(ui, name, .width = CUI_FILL, .size = 12, .line_height = 1.3f, .color = CUI_COLOR_TEXT_MUTED);
        cui_text(ui, text, .width = CUI_FILL, .size = 16, .line_height = 1.3f);
        cui_popover_end(ui);
    }
    if (!cui_popover_is_open(ui, "what-is-this")) ui_what_shutdown();
}

void ui_what_snapshot(FILE *f) {
    fprintf(f, ",\"what\":{\"open\":%d,\"state\":%d,\"runs\":%d,\"text\":\"", G.visible, G.state, G.runs);
    for (const char *p = G.visible ? G.text : ""; *p; p++) {
        if (*p == '"' || *p == '\\') fputc('\\', f);
        if ((unsigned char)*p >= 32) fputc(*p, f);
    }
    fprintf(f, "\"}");
}
