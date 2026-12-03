#include "ui.h"
#include "ui_motion.h"
#include "crash.h"
#include "clip.h"
#include "shell.h"
#include <string.h>

static crash_report report;
static bool available, open, pending;
static unsigned frames;
static int toast = -1;
static char summary[160];
static cui_rect copy_rect, file_rect, dismiss_rect;
void ui_crash_arm(void) {
    if (available) return;
    available = crash_claim(&report); pending = available; frames = 0;
    if (available) {
        const char *ip = !strncmp(report.ip, "dio-file-manager.exe+0x", sizeof "dio-file-manager.exe+0x" - 1) ? report.ip + 20 : report.ip;
        snprintf(summary, sizeof summary, "%s \xC2\xB7 %s \xC2\xB7 %s", report.version, report.exception, ip);
    }
}
bool ui_crash_available(void) { return available; }
bool ui_crash_is_open(void) { return open; }
bool ui_crash_notice(void) { return pending || open || toast >= 0; }
void ui_crash_close(void) { open = false; }
void ui_crash_open(void) {
    if (!available) return;
    ui_crash_note(CR_DIALOG, 1, 0);
    ui_update_close(); A.sidebar_open = false; ui_popups_close_all(A.ui); open = true; pending = false;
}
static void dismiss(void) { crash_dismiss(&report); available = pending = open = false; }
static bool copy_report(void) {
    size_t n = strlen(report.text);
    HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, (n + 1) * sizeof(wchar_t));
    if (!data) return false;
    wchar_t *s = GlobalLock(data);
    if (!s) { GlobalFree(data); return false; }
    for (size_t i = 0; i <= n; i++) s[i] = (unsigned char)report.text[i];
    GlobalUnlock(data);
    bool ok = false;
    if (clip_open((HWND)A.hwnd)) {
        ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data) != NULL;
        CloseClipboard();
    }
    if (!ok) GlobalFree(data);
    return ok;
}
void ui_crash_frame(void) {
    cui_ctx *ui = A.ui;
    copy_rect = file_rect = dismiss_rect = (cui_rect){0};
    bool occupied = act_modal_open() || A.sidebar_open || ui_popup_open_any(ui);
    if (pending && ++frames > 3 && (A.list_seen || A.loc == LOC_OTHER) && !occupied) {
        toast = cui_toast(ui, "Closed unexpectedly", .action = "Report\xE2\x80\xA6", .duration = 10); pending = false;
    }
    if (toast >= 0 && cui_toast_action_clicked(ui, toast)) { ui_crash_open(); }
    if (toast >= 0 && (occupied || open || !ui_toast_alive(ui, toast))) { cui_toast_dismiss(ui, toast); toast = -1; }
    if (pending) cui_request_wakeup(ui, 0.05f);
    if (!open) return;
    int action = 0;
    if (ui_motion_dialog_begin(ui, "Crash Report", &open, &(cui_dialog_opts){.width = 304,
        .description = "Saved on this PC. No file names or paths are included."})) {
        cui_column(ui, .width = CUI_FILL, .gap = 8) {
            cui_text(ui, summary, .size = 12, .color = CUI_COLOR_TEXT_MUTED, .nowrap = false);
            cui_row(ui, .gap = 8) {
                if (cui_button(ui, "Copy Report", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_PRIMARY)) action = 1; copy_rect = cui_last_rect(ui);
                if (cui_button(ui, "Open File", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_SECONDARY)) action = 2; file_rect = cui_last_rect(ui);
                if (cui_button(ui, "Dismiss", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_GHOST)) action = 3; dismiss_rect = cui_last_rect(ui);
            }
        }
        bool copied = false;
        if (action == 1) { copied = copy_report(); if (copied) dismiss(); }
        else if (action == 3) dismiss();
        ui_motion_dialog_end(ui, open);
        if (action == 1) {
            if (copied) cui_toast(ui, "Crash report copied", .tone = CUI_TONE_SUCCESS, .duration = 4);
            else cui_toast(ui, "Could not copy. Try again.", .tone = CUI_TONE_WARNING, .duration = 4);
        } else if (action == 2) {
            char path[FS_PATH_MAX];
            if (!fs_w_to_u8(report.path, path, sizeof path) || FAILED(shell_open((HWND)A.hwnd, path))) cui_toast(ui, "Could not open the report", .tone = CUI_TONE_WARNING);
        }
    }
}
void ui_crash_snapshot(FILE *f) {
    fprintf(f, ",\"crash\":{\"available\":%d,\"open\":%d,\"toast\":%d,\"summary\":\"%s\"", available, open, toast >= 0, available ? summary : "");
    cui_rect rects[] = {copy_rect,file_rect,dismiss_rect}; const char *names[] = {"copy","open_file","dismiss"};
    for (int i=0;i<3;i++) fprintf(f, ",\"%s\":[%.1f,%.1f,%.1f,%.1f]",names[i],rects[i].x,rects[i].y,rects[i].w,rects[i].h);
    fprintf(f,"}");
}

void ui_crash_note(enum crash_ev ev, uint16_t a, uint16_t b) {
    uint8_t flags = (uint8_t)((A.loc & 7) | (A.searching ? 8 : 0) | (app_is_narrow() ? 16 : 0) | (app_tree_on() ? 32 : 0) | (act_modal_open() ? 64 : 0));
    crash_snapshot((crash_state){(uint8_t)A.loc,(uint8_t)A.view,flags,(uint16_t)(A.vis_n > 65535 ? 65535 : A.vis_n),(uint16_t)(A.sel_n > 65535 ? 65535 : A.sel_n),A.nav_gen});
    crash_note(ev,flags,a,b);
}
