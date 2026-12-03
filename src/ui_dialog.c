#include "ui.h"
#include "ui_motion.h"
#include "dlgtext.h"
#include <math.h>
#include <string.h>
#include "cui_internal.h"

/* CUI sizes a text block no narrower than its widest word, and the dialog's title and description share one column:
   one long file name would stretch both past the dialog's edge. So every dialog is built here: words wider than
   the line are broken between characters first, as Pango's WRAP_WORD_CHAR does. */
typedef struct { cui_ctx *ui; cui_font font; float size; } measure_t;

static float measure_text(void *c, const char *s, int len) {
    measure_t *m = c;
    return cui_measure_text(m->ui, m->font, m->size, s, len).width;
}

static int delete_title_node = -1;

static bool dialog_begin(cui_ctx *ui, const char *title, bool *open, const char *description,
                         bool persistent, bool no_close_button, bool permanent_delete) {
    enum { WIDTH = 440, TITLE_CAP = 640 };
    cui_theme *th = cui_theme_get(ui);
    float panel = fminf((float)WIDTH, cui_viewport_size(ui).x - 32.0f);
    float line = panel - 48.0f - 2.0f - (no_close_button ? 0.0f : 44.0f) - 4.0f;   /* panel padding, border, the X and its gap, a margin */
    char t[TITLE_CAP], d[1600];
    measure_t mt = { ui, CUI_FONT_MEDIUM, th->heading[3] * th->font_scale };
    measure_t md = { ui, CUI_FONT_BODY, th->text_body * th->font_scale };
    dlg_break_words(title ? title : "", t, TITLE_CAP, line, measure_text, &mt);
    if (description) dlg_break_words(description, d, sizeof d, line, measure_text, &md);
    bool shown = ui_motion_dialog_begin(ui, permanent_delete ? "###permanent-delete" : t, open,
        &(cui_dialog_opts){ .description = description ? d : NULL, .width = WIDTH,
                            .persistent = persistent, .no_close_button = no_close_button });
    if (shown && permanent_delete) {
        /* The first text in CUI's header column uses the stable ID above. Give it the literal title. */
        int header = ui->nodes[cui__current(ui)].first;
        int column = ui->nodes[header].first;
        delete_title_node = ui->nodes[column].first;
        cui_node *node = &ui->nodes[delete_title_node];
        node->text_len = (int)strlen(t);
        node->text = cui__frame_strdup(ui, t, node->text_len);
    }
    return shown;
}

bool ui_dialog_begin(cui_ctx *ui, const char *title, bool *open, const char *description, bool persistent, bool no_close_button) {
    return dialog_begin(ui, title, open, description, persistent, no_close_button, false);
}

const char *ui_delete_prompt_title(cui_ctx *ui) {
    return act_delete_prompt_open() && delete_title_node >= 0 ? ui->nodes[delete_title_node].text : "";
}

void ui_delete_prompt_discard_input(cui_ctx *ui) {
    app_guard_delete_repeats(ui);
    ui->kpressed[CUI_KEY_ENTER] = ui->kpressed[CUI_KEY_SPACE] = 0;
}

void ui_delete_prompt_started(cui_ctx *ui) {
    ui->focus = 0;
    ui->focus_visible = false;
    ui->text_in_len = 0;
    ui_delete_prompt_discard_input(ui);
}

bool ui_delete_prompt(cui_ctx *ui, const char *title, bool *open, bool focus_delete, cui_rect buttons[2]) {
    delete_title_node = -1;
    if (app_delete_focus_moved()) ui_delete_prompt_discard_input(ui);
    if (!dialog_begin(ui, title, open, "If you delete an item, it will be permanently lost.", false, true, true)) return false;
    cui_dialog_footer_begin(ui);
    if (*open && (focus_delete || cui_key_pressed(ui, CUI_KEY_RIGHT) || cui_key_pressed(ui, CUI_KEY_LEFT))) {
        ui->focus = cui_make_id(ui, cui_key_pressed(ui, CUI_KEY_LEFT) && !focus_delete ? "Cancel" : "Delete");
        ui->focus_visible = true;
    }
    /* A focus move must show a single settled ring in the frame that handles the key. */
    float motion = ui->theme.motion;
    ui->theme.motion = 0;
    bool cancel = cui_button(ui, "Cancel");
    if (buttons) buttons[0] = cui_last_rect(ui);
    bool confirm = cui_button(ui, "Delete", .variant = CUI_BUTTON_DANGER);
    if (buttons) buttons[1] = cui_last_rect(ui);
    ui->theme.motion = motion;
    cui_dialog_footer_end(ui);
    bool confirmed = *open && !cancel && confirm;
    if (cancel || confirm) *open = false;
    ui_motion_dialog_end(ui, *open);
    ui_delete_prompt_discard_input(ui);
    if (!*open) ui->focus = 0;
    return confirmed;
}
