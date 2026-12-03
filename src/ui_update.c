#include "ui.h"
#include "ui_motion.h"
#include <cui_internal.h>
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
static cui_rect primary, later, skip, notes, footer;
static bool notice;
static bool busy(void) { return S.state == UP_CHECKING || S.state == UP_DOWNLOADING || S.state == UP_APPLYING; }
void ui_update_close(void) { open = false; }
bool ui_update_is_open(void) { return open; }
void ui_update_open(void) { ui_crash_close(); ui_crash_note(CR_UPDATE, 1, 0); update_get(&S); if (!S.attention && S.state != UP_READY && !busy()) update_request(UP_CHECK); open = true; A.sidebar_open = false; ui_popups_close_all(A.ui); }
const char *ui_update_label(void) {
    static char label[64]; update_get(&S);
    if (S.state == UP_READY) return "Restart to Update";
    if (S.attention) { snprintf(label, sizeof label, "Update to %s", S.release.tag); return label; }
    return "Check for Updates";
}
static void paint_dot(cui_ctx *ui, cui_rect r, void *unused) {
    (void)unused;
    cui_draw_circle(ui, (cui_vec2){r.x + r.w - 6, r.y + 6}, 3, CUI_COLOR_ACCENT);
}
void ui_update_dot(void) {
    update_get(&S);
    if ((S.attention || S.state == UP_READY) && app_is_narrow()) {
        cui_canvas(A.ui, "update-dot", CUI_FILL, CUI_FILL, paint_dot, NULL, 0);
        ui_anchor_passthrough(A.ui);
    }
}
void ui_update_footer(void) {
    cui_ctx *ui = A.ui; update_get(&S);
    footer = cui_get_rect(ui, cui_make_id(ui, "version-footer"));
    cui_vec2 m = cui_mouse_pos(ui);
    bool cue = S.attention || S.state == UP_READY;
    bool hover = ui->mouse_inside && ui->hot_layer == ui->current_layer && !act_modal_open() && !ui_popup_open_any(ui) && m.x >= footer.x && m.y >= footer.y && m.x < footer.x + footer.w && m.y < footer.y + footer.h;
    cui_row(ui, .id = "version-footer", .width = CUI_FILL, .height = CUI_PX(32), .pad_x = 16, .align = CUI_ALIGN_CENTER, .gap = 8, .bg = hover ? CUI_COLOR_HOVER : CUI_TRANSPARENT) {
        /* Local identities are longer; while an offer exists the release tag carries the version. */
        cui_text(ui, cue ? "Update" : DFM_VERSION, .size = 12, .color = CUI_COLOR_TEXT_MUTED, .nowrap = true);
        if (cue) { cui_spacer(ui); cui_badge(ui, S.release.tag, .tone = CUI_TONE_ACCENT); }
    }
    if (hover && cui_mouse_clicked(ui, CUI_MOUSE_LEFT)) ui_update_open();
}
void ui_update_frame(void) {
    cui_ctx *ui = A.ui; update_get(&S);
    static int last_state = -1;
    if ((int)S.state != last_state) { last_state = (int)S.state; ui_crash_note(CR_UPDATE, (uint16_t)S.state, 0); }
    if (!ui_crash_notice() && S.attention && S.state == UP_AVAILABLE && strcmp(offered, S.release.tag)) {
        strcpy_s(offered, sizeof offered, S.release.tag);
        if (S.notice) {
            char text[64]; snprintf(text, sizeof text, "Update %s available", S.release.tag);
            toast = cui_toast(ui, text, .action = "Update", .duration = 8);
            update_notified();
        }
    }
    if (toast >= 0 && cui_toast_action_clicked(ui, toast)) { toast = -1; ui_update_open(); }
    if (toast >= 0 && (open || A.sidebar_open || ui_popup_open_any(ui))) { cui_toast_dismiss(ui, toast); toast = -1; }
    primary = later = skip = notes = (cui_rect){0};
    if (!open) return;
    char title[80], caption[160];
    if (S.state == UP_AVAILABLE) snprintf(title, sizeof title, "Update to %s", S.release.tag);
    else if (S.state == UP_READY) snprintf(title, sizeof title, "%s ready to install", S.release.tag);
    else snprintf(title, sizeof title, "%s", S.state == UP_DOWNLOADING ? "Downloading update" : S.state == UP_APPLYING ? "Installing update" : S.state == UP_ERROR ? "Update needs attention" : S.state == UP_CHECKING ? "Checking for updates" : "Dio File Manager");
    if (S.error[0]) snprintf(caption, sizeof caption, "%s", S.error);
    else if (S.state == UP_IDLE) snprintf(caption, sizeof caption, "%s%s", DFM_VERSION, notice ? " — You're up to date" : "");
    else if (S.release.size) snprintf(caption, sizeof caption, "%s \xC2\xB7 %lu KB", DFM_VERSION, S.release.size / 1024);
    else snprintf(caption, sizeof caption, "%s", DFM_VERSION);
    if (ui_motion_dialog_begin(ui, title, &open, &(cui_dialog_opts){.width = 280, .description = caption, .persistent = S.state == UP_APPLYING, .no_close_button = S.state == UP_APPLYING})) {
        cui_column(ui, .width = CUI_FILL, .gap = 8) {
        if (S.preview) cui_text(ui, "Local update preview", .size = 12, .color = CUI_COLOR_TEXT_MUTED);
        if (S.state == UP_DOWNLOADING) {
            char percent[64]; snprintf(percent, sizeof percent, "%lu%% downloaded", S.release.size ? S.done * 100 / S.release.size : 0);
            cui_text(ui, percent); cui_progress(ui, S.release.size ? (float)S.done / S.release.size : 0, .width = CUI_FILL);
        }
        cui_row(ui, .gap = 8) {
        if (!busy()) {
            const char *label = S.state == UP_AVAILABLE ? "Download Update" : S.state == UP_READY ? "Restart to Update" : S.state == UP_ERROR ? (S.read_only ? "Open Releases" : "Try Again") : "Check for Updates";
            bool hit = cui_button(ui, label, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM); primary = cui_last_rect(ui);
            if (hit) {
                if (S.state == UP_READY) {
                    if (!act_safe_to_restart()) { cui_toast(ui, "Finish file work before updating", .duration = 6); }
                    else {
                        wchar_t arg[8192], path[FS_PATH_MAX], test[FS_PATH_MAX], quoted[FS_PATH_MAX * 2 + 3];
                        fs_u8_to_w(A.path, path, FS_PATH_MAX); fs_u8_to_w(app_test_base(), test, FS_PATH_MAX);
                        const wchar_t *loc = A.loc == LOC_RECENT ? L"recent" : A.loc == LOC_STARRED ? L"starred" : A.loc == LOC_TRASH ? L"trash" : A.loc == LOC_OTHER ? L"other" : A.loc == LOC_FRESH ? L"fresh" : L"folder";
                        swprintf_s(arg, 8192, L"--loc %s", loc);
                        bool ok = true;
                        if (A.loc == LOC_FOLDER && *path) {
                            ok = update_quote(path, quoted, sizeof quoted / sizeof *quoted);
                            if (ok) wcscat_s(arg, 8192, L" --path "); if (ok) wcscat_s(arg, 8192, quoted);
                        }
                        if (*test) {
                            ok = ok && update_quote(test, quoted, sizeof quoted / sizeof *quoted);
                            if (ok) wcscat_s(arg, 8192, L" --test-state "); if (ok) wcscat_s(arg, 8192, quoted);
                        }
                        if (A.theme_pref || *test) { wcscat_s(arg, 8192, L" --theme "); wcscat_s(arg, 8192, A.dark ? L"dark" : L"light"); }
                        if (ok) defaultfm_quiesce();
                        if (ok && act_safe_to_restart()) update_apply(arg);
                    }
                } else if (S.state == UP_AVAILABLE || (S.state == UP_ERROR && S.release.size && !S.read_only)) update_request(UP_DOWNLOAD);
                else if (S.read_only) shell_open((HWND)A.hwnd, "https://github.com/omid3098/dio-file-manager/releases/latest");
                else { notice = true; update_request(UP_CHECK); }
            }
        }
        if (S.state == UP_DOWNLOADING) { if (cui_button(ui, "Cancel", .size = CUI_SIZE_SM)) update_cancel(); primary = cui_last_rect(ui); }
        if (S.state != UP_APPLYING) { if (cui_button(ui, "Later", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) open = false; later = cui_last_rect(ui); }
        }
        if (S.state == UP_AVAILABLE) {
            cui_row(ui, .gap = 8) {
                if (cui_button(ui, "Skip Version", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) { update_request(UP_SKIP); open = false; } skip = cui_last_rect(ui);
                if (S.release.notes[0]) { if (cui_button(ui, "Release Notes", .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM)) shell_open((HWND)A.hwnd, S.release.notes); notes = cui_last_rect(ui); }
            }
        }
        }
        ui_motion_dialog_end(ui, open);
    }
}
void ui_update_snapshot(FILE *f) {
    update_status s; update_get(&s);
    char error[256]; size_t n = 0;
    for (const char *p = s.error; *p && n + 2 < sizeof error; p++) { if (*p == '"' || *p == '\\') error[n++] = '\\'; error[n++] = *p; }
    error[n] = 0;
    fprintf(f, ",\"update_toast\":%d,\"update_offered\":\"%s\",\"update_notice\":%d", toast >= 0, offered, s.notice);
    fprintf(f, ",\"update\":{\"state\":%d,\"open\":%d,\"attention\":%d,\"tag\":\"%s\",\"version\":\"%s\",\"error\":\"%s\",\"done\":%lu,\"footer\":[%.1f,%.1f,%.1f,%.1f]", s.state, open, s.attention, s.release.tag, DFM_VERSION, error, s.done, footer.x, footer.y, footer.w, footer.h);
    const cui_rect rects[] = {primary, later, skip, notes}; const char *names[] = {"primary", "later", "skip", "notes"};
    for (int i = 0; i < 4; i++) fprintf(f, ",\"%s\":[%.1f,%.1f,%.1f,%.1f]", names[i], rects[i].x, rects[i].y, rects[i].w, rects[i].h);
    fprintf(f, "}");
}
