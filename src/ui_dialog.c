#include "ui.h"
#include "dlgtext.h"
#include <math.h>
#include <string.h>
/* Use the pinned CUI internals next to its public include tree, with its configured context layout. */
#define CUI_TEXT_SHAPING
#include <../src/cui_internal.h>

/* CUI sizes a text block no narrower than its widest word, and the dialog's title and description share one column:
   one long file name would stretch both past the dialog's edge. So every dialog is built here: words wider than
   the line are broken between characters first, as Pango's WRAP_WORD_CHAR does. */
typedef struct { cui_ctx *ui; cui_font font; float size; } measure_t;

static float measure_text(void *c, const char *s, int len) {
    measure_t *m = c;
    return cui_measure_text(m->ui, m->font, m->size, s, len).width;
}

static bool dialog_begin(cui_ctx *ui, const char *title, bool *open, const char *description,
                         bool persistent, bool no_close_button, bool permanent_delete) {
    enum { WIDTH = 440, TITLE_CAP = 640 };
    static const char delete_id[] = "###permanent-delete";
    cui_theme *th = cui_theme_get(ui);
    float panel = fminf((float)WIDTH, cui_viewport_size(ui).x - 32.0f);
    float line = panel - 48.0f - 2.0f - (no_close_button ? 0.0f : 44.0f) - 4.0f;   /* panel padding, border, the X and its gap, a margin */
    static char t[TITLE_CAP + sizeof delete_id], d[1600];
    measure_t mt = { ui, CUI_FONT_MEDIUM, th->heading[3] * th->font_scale };
    measure_t md = { ui, CUI_FONT_BODY, th->text_body * th->font_scale };
    dlg_break_words(title ? title : "", t, TITLE_CAP, line, measure_text, &mt);
    /* Reflowing the title must preserve the dialog and its focused button. */
    if (permanent_delete) memcpy(t + cui__display_len(t), delete_id, sizeof delete_id);
    if (description) dlg_break_words(description, d, sizeof d, line, measure_text, &md);
    return cui_dialog_begin(ui, t, open, &(cui_dialog_opts){ .description = description ? d : NULL, .width = WIDTH,
                                                            .persistent = persistent, .no_close_button = no_close_button });
}

bool ui_dialog_begin(cui_ctx *ui, const char *title, bool *open, const char *description, bool persistent, bool no_close_button) {
    return dialog_begin(ui, title, open, description, persistent, no_close_button, false);
}

static void consume_delete_keys(cui_ctx *ui) {
    app_guard_delete_repeats(ui);
    ui->kpressed[CUI_KEY_ENTER] = ui->kpressed[CUI_KEY_SPACE] = 0;
}

void ui_delete_prompt_started(cui_ctx *ui) {
    ui->focus = 0;
    ui->focus_visible = false;
    ui->text_in_len = 0;
    consume_delete_keys(ui);
}

bool ui_delete_prompt(cui_ctx *ui, const char *title, bool *open, bool focus_delete, cui_rect buttons[2]) {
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
    cui_dialog_end(ui);
    consume_delete_keys(ui);
    bool confirmed = *open && !cancel && confirm;
    if (cancel || confirm) *open = false;
    if (!*open) ui->focus = 0;
    return confirmed;
}
