#include "ui.h"
#include "update.h"
#include "dfm-version.h"
#include "defaultfm.h"
#include "shell.h"
#include <stdio.h>
#include <string.h>

static update_status S;
static bool open;
static int toast = -1;
static char offered[24];
static cui_rect primary, later, skip, footer;
static bool notice;
static bool busy(void) { return S.state == UP_CHECKING || S.state == UP_DOWNLOADING || S.state == UP_APPLYING; }
void ui_update_open(void) { open = true; A.sidebar_open = false; ui_popups_close_all(A.ui); }
const char *ui_update_label(void) {
    static char label[64]; update_get(&S);
    if (S.state == UP_READY) return "Restart to Update";
    if (S.attention) { snprintf(label, sizeof label, "Update to %s", S.release.tag); return label; }
    return "Check for Updates";
}
void ui_update_dot(cui_rect r) {
    update_get(&S);
    if (S.attention && app_is_narrow()) cui_draw_circle(A.ui, (cui_vec2){r.x + r.w - 6, r.y + 6}, 3, CUI_COLOR_ACCENT);
}
void ui_update_footer(void) {
    cui_ctx *ui = A.ui; update_get(&S);
    footer = cui_get_rect(ui, cui_make_id(ui, "version-footer"));
    cui_vec2 m = cui_mouse_pos(ui);
    bool hover = m.x >= footer.x && m.y >= footer.y && m.x < footer.x + footer.w && m.y < footer.y + footer.h;
    cui_row(ui, .id = "version-footer", .width = CUI_FILL, .height = CUI_PX(32), .pad_x = 16, .align = CUI_ALIGN_CENTER, .gap = 8, .bg = hover ? CUI_COLOR_HOVER : CUI_COLOR_BACKGROUND) {
        /* Local identities are longer; while an offer exists the release tag carries the version. */
        cui_text(ui, S.attention ? "Update" : DFM_VERSION, .size = 12, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
        if (S.attention) { cui_spacer(ui); cui_badge(ui, S.release.tag, .tone = CUI_TONE_ACCENT); }
    }
    if (hover && cui_mouse_clicked(ui, CUI_MOUSE_LEFT)) ui_update_open();
}
void ui_update_frame(void) {
    cui_ctx *ui = A.ui; update_get(&S);
    if (S.attention && S.state == UP_AVAILABLE && strcmp(offered, S.release.tag)) {
        strcpy_s(offered, sizeof offered, S.release.tag);
        if (S.notice) {
            char text[64]; snprintf(text, sizeof text, "Update %s available", S.release.tag);
            toast = cui_toast(ui, text, .action = "Update", .duration = 8);
            update_notified();
        }
    }
    if (toast >= 0 && cui_toast_action_clicked(ui, toast)) { toast = -1; ui_update_open(); }
    primary = later = skip = (cui_rect){0};
    if (!open) return;
    char title[80], caption[160];
    if (S.state == UP_AVAILABLE) snprintf(title, sizeof title, "Update to %s", S.release.tag);
    else if (S.state == UP_READY) snprintf(title, sizeof title, "%s ready to install", S.release.tag);
    else snprintf(title, sizeof title, "%s", S.state == UP_DOWNLOADING ? "Downloading update" : S.state == UP_APPLYING ? "Installing update" : S.state == UP_ERROR ? "Update needs attention" : S.state == UP_CHECKING ? "Checking for updates" : "Dio File Manager");
    if (S.error[0]) snprintf(caption, sizeof caption, "%s", S.error);
    else if (S.state == UP_IDLE) snprintf(caption, sizeof caption, "%s%s", DFM_VERSION, notice ? " — You're up to date" : "");
    else if (S.release.size) snprintf(caption, sizeof caption, "Current: %s · %lu KB", DFM_VERSION, S.release.size / 1024);
    else snprintf(caption, sizeof caption, "%s", DFM_VERSION);
    if (cui_dialog_begin(ui, title, &open, &(cui_dialog_opts){.width = 280, .description = caption, .persistent = S.state == UP_APPLYING, .no_close_button = S.state == UP_APPLYING})) {
        if (S.preview) cui_text(ui, "Local update preview", .size = 12, .color = CUI_COLOR_TEXT_MUTED);
        if (S.state == UP_DOWNLOADING) {
            char percent[20]; snprintf(percent, sizeof percent, "%lu%%", S.release.size ? S.done * 100 / S.release.size : 0);
            cui_text(ui, percent); cui_progress(ui, S.release.size ? (float)S.done / S.release.size : 0, .width = CUI_FILL);
        }
        if (!busy()) {
            const char *label = S.state == UP_AVAILABLE ? "Download Update" : S.state == UP_READY ? "Restart to Update" : S.state == UP_ERROR ? (S.read_only ? "Open Releases" : "Try Again") : "Check for Updates";
            bool hit = cui_button(ui, label, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM); primary = cui_last_rect(ui);
            if (hit) {
                if (S.state == UP_READY) {
                    if (!act_safe_to_restart()) { cui_toast(ui, "Finish file work before updating", .duration = 6); }
                    else {
                        wchar_t arg[8192], path[FS_PATH_MAX], test[FS_PATH_MAX];
                        fs_u8_to_w(A.path, path, FS_PATH_MAX); fs_u8_to_w(app_test_base(), test, FS_PATH_MAX);
                        const wchar_t *loc = A.loc == LOC_RECENT ? L"recent" : A.loc == LOC_STARRED ? L"starred" : A.loc == LOC_TRASH ? L"trash" : A.loc == LOC_OTHER ? L"other" : A.loc == LOC_FRESH ? L"fresh" : L"";
                        _snwprintf_s(arg, 8192, _TRUNCATE, L"--path \"%s\" --loc %s%s%s%s --theme %s", path, *loc ? loc : L"folder", *test ? L" --test-state \"" : L"", test, *test ? L"\"" : L"", A.dark ? L"dark" : L"light");
                        defaultfm_quiesce();
                        if (act_safe_to_restart()) update_apply(arg);
                    }
                } else if (S.state == UP_AVAILABLE || (S.state == UP_ERROR && S.release.size && !S.read_only)) update_request(UP_DOWNLOAD);
                else if (S.read_only) shell_open((HWND)A.hwnd, "https://github.com/omid3098/dio-file-manager/releases/latest");
                else { notice = true; update_request(UP_CHECK); }
            }
        } else if (S.state == UP_DOWNLOADING) { if (cui_button(ui, "Cancel", .size = CUI_SIZE_SM)) update_cancel(); }
        if (S.state != UP_APPLYING) {
            cui_row(ui, .gap = 8) {
                if (cui_button(ui, "Later", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) open = false; later = cui_last_rect(ui);
                if (S.state == UP_AVAILABLE) { if (cui_button(ui, "Skip Version", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) { update_request(UP_SKIP); open = false; } skip = cui_last_rect(ui); }
            }
        }
        if (S.release.notes[0] && S.state == UP_AVAILABLE && cui_button(ui, "Release Notes", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) shell_open((HWND)A.hwnd, S.release.notes);
        cui_dialog_end(ui);
    }
}
void ui_update_snapshot(FILE *f) {
    update_status s; update_get(&s);
    fprintf(f, ",\"update\":{\"state\":%d,\"open\":%d,\"attention\":%d,\"tag\":\"%s\",\"version\":\"%s\",\"error\":\"%s\",\"done\":%lu,\"footer\":[%.1f,%.1f,%.1f,%.1f]", s.state, open, s.attention, s.release.tag, DFM_VERSION, s.error, s.done, footer.x, footer.y, footer.w, footer.h);
    const cui_rect rects[] = {primary, later, skip}; const char *names[] = {"primary", "later", "skip"};
    for (int i = 0; i < 3; i++) fprintf(f, ",\"%s\":[%.1f,%.1f,%.1f,%.1f]", names[i], rects[i].x, rects[i].y, rects[i].w, rects[i].h);
    fprintf(f, "}");
}
