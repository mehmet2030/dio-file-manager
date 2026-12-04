/* Dio File Manager: window, navigation, selection and the command line for screenshots. */
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#undef VIEW_LIST   /* commctrl.h uses this name for a list-view control constant. */
#include <objbase.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <cui/cui_render.h>
#include "ui.h"
#include "ui_motion.h"
#include "growth.h"
#include "keymatch.h"
#include "agent.h"
#include "shell.h"
#include "starred.h"
#include "sidebar.h"
#include "recent.h"
#include "ops.h"
#include "dlgtext.h"
#include "clip.h"
#include "defaultfm.h"
#include "foldersize.h"
#include "resident.h"
#include "watch.h"
#include "fresh.h"
#include "update.h"
#include "folderview.h"
#include "views.h"

#define WM_DFM_SIZES (WM_APP + 7)   /* the folder-size engine has results: draw a frame */
#define WM_DFM_WATCH (WM_APP + 8)   /* the folder watch settled a change: draw a frame, which lists the folder again */
#define WM_DFM_ASSOC_CHANGED (WM_APP + 24)
#define WM_DFM_TEST_ASSOC_CHANGE (WM_APP + 25)
#define WM_DFM_TEST_FIRST_CLICK (WM_APP + 27)
#define TIMER_SIZEMOVE 0xDF01
static void sizes_notify(void) { if (A.hwnd) PostMessageW((HWND)A.hwnd, WM_DFM_SIZES, 0, 0); }
static void watch_notify(void) { if (A.hwnd) PostMessageW((HWND)A.hwnd, WM_DFM_WATCH, 0, 0); }
static void icons_notify(void *ctx) { if (ctx) PostMessageW((HWND)ctx, WM_APP_ICON_READY, 0, 0); }

app_t A;
static cui_app *g_app;
static WNDPROC test_window_proc;
static bool in_size_move;
static UINT size_move_timer;   /* 0 is off, 1 is fast (12 ms), or the wakeup interval in ms */
static const wchar_t file_icons_message_name[] = L"DioFileManager.FileIconsChanged";
static UINT file_icons_message;
static ULONG assoc_notify;

static BOOL CALLBACK notify_file_icons(HWND hwnd, LPARAM enabled) {
    if (GetPropW(hwnd, file_icons_message_name))
        PostMessageW(hwnd, file_icons_message, (WPARAM)enabled, 0);
    return TRUE;
}

static void file_icons_saved(bool enabled) {
    if (file_icons_message) EnumWindows(notify_file_icons, enabled);
}

void app_toggle_file_icons(void) {
    A.show_app_icons = !A.show_app_icons;
    fv_set_file_icons(A.show_app_icons, file_icons_saved);
    ui_file_icons_invalidate();
    cui_request_redraw(A.ui);
}

/* An inactive desktop has no physical pointer. Its automatic leave messages
 * would overwrite the driver's real mouse messages before the frame runs. */
static bool test_mode;
static unsigned test_minimizations;
static unsigned test_icon_wakes;
static LPARAM test_first_click;
static wchar_t typed[16];       /* letters typed while no field has the keyboard; they open the search */
static int typed_n;
static float zoom_wheel;
static int delete_mods;
static bool block_enter_repeat, block_space_repeat, block_delete_repeat;
static bool delete_held, delete_focus_moved;

bool app_delete_focus_moved(void) { return delete_focus_moved; }

void app_guard_delete_repeats(cui_ctx *ui) {
    block_enter_repeat |= cui_key_down(ui, CUI_KEY_ENTER);
    block_space_repeat |= cui_key_down(ui, CUI_KEY_SPACE);
    block_delete_repeat |= delete_held;
}

float app_zoom_wheel(void) { float dy = zoom_wheel; zoom_wheel = 0; return dy; }

/* Back and forward from the mouse's side buttons and the keyboard's browser keys. The message handler only counts
 * the presses; the next frame goes through the history, as Alt+Left does, never inside the message. */
enum { NAV_Q = 8 };
static signed char nav_q[NAV_Q];   /* -1 back, +1 forward, in the order pressed */
static int nav_n;

static void nav_press(int dir) {
    if (nav_n < NAV_Q) nav_q[nav_n++] = (signed char)dir;
    if (A.ui) cui_request_redraw(A.ui);
}

static void stop_size_move_timer(HWND h) {
    if (size_move_timer) {
        KillTimer(h, TIMER_SIZEMOVE);
        size_move_timer = 0;
    }
}

static void update_size_move_timer(HWND h, bool tick) {
    RECT r;
    while (in_size_move && A.ui && g_app && !IsIconic(h) &&
           GetClientRect(h, &r) && r.right > 0 && r.bottom > 0) {
        bool redraw = cui_needs_redraw(A.ui);
        float wake = cui_next_wakeup(A.ui);
        if (!redraw && !(wake >= 0)) break;
        if (tick) {
            ui_live_frame();
            tick = false;
            continue;
        }
        UINT delay = redraw ? 1 : (UINT)(wake * 1000.0f + 1.0f);
        if (!redraw && delay < 12) delay = 12;
        /* SetTimer resets the deadline, so leave a fast timer alone while the user resizes. */
        if (!size_move_timer || delay < size_move_timer || (size_move_timer == 1 && delay != 1)) {
            if (SetTimer(h, TIMER_SIZEMOVE, delay < 12 ? 12 : delay, NULL)) size_move_timer = delay;
            else stop_size_move_timer(h);
        }
        return;
    }
    stop_size_move_timer(h);
}

static void sync_size_move_timer(HWND h) { update_size_move_timer(h, false); }

static void request_window_redraw(HWND h) {
    if (A.ui) cui_request_redraw(A.ui);
    if (in_size_move) sync_size_move_timer(h);
}

static LRESULT CALLBACK test_input_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    LRESULT chrome_result;
    bool sync_after = false;
    switch (m) {
    case WM_ENTERSIZEMOVE:
        in_size_move = true;
        sync_after = true;
        break;
    case WM_PAINT:
        sync_after = true;
        break;
    case WM_EXITSIZEMOVE: case WM_CLOSE: case WM_DESTROY:
        in_size_move = false;
        stop_size_move_timer(h);
        break;
    case WM_SIZE:
        if (A.ui) ui_crash_note(CR_RESIZE, LOWORD(l), HIWORD(l));
        sync_after = w != SIZE_MINIMIZED && LOWORD(l) && HIWORD(l);
        if (!sync_after) {
            if (A.ui && test_mode) test_minimizations++;
            stop_size_move_timer(h);
        }
        break;
    case WM_TIMER:
        if (w == TIMER_SIZEMOVE) {
            if (size_move_timer) update_size_move_timer(h, true);
            return 0;
        }
        break;
    case WM_DFM_TRASH_COUNT:
        A.trash_n = (int)w;
        request_window_redraw(h);
        return 0;
    case WM_DFM_UPDATE:
        if (w == 1) { defaultfm_sync(); ui_crash_arm(); }
        request_window_redraw(h);
        return 0;
    case WM_APP_ICON_READY:
        if (test_mode) test_icon_wakes++;
        /* fall through */
    case WM_DFM_SIZES: case WM_DFM_WATCH: case WM_DFM_SHELLMENU:
        request_window_redraw(h);
        return 0;
    }
    if (m == WM_DFM_TEST_ASSOC_CHANGE && test_mode) {
        /* A private test desktop has no Shell broker to relay events between processes. */
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT, NULL, NULL);
        return 0;
    }
    if (m == WM_DFM_TEST_FIRST_CLICK && test_mode) {
        test_first_click = l;
        return TRUE;
    }
    if (m == WM_DFM_ASSOC_CHANGED || (file_icons_message && m == file_icons_message)) {
        if (m == WM_DFM_ASSOC_CHANGED || A.show_app_icons != (w != 0)) {
            if (m == file_icons_message) A.show_app_icons = w != 0;
            ui_file_icons_invalidate();
            request_window_redraw(h);
        }
        return 0;
    }
    if (m == WM_DESTROY) {
        if (assoc_notify) { SHChangeNotifyDeregister(assoc_notify); assoc_notify = 0; }
        RemovePropW(h, file_icons_message_name);
    }
    if (m == WM_DEVICECHANGE && watch_device_event(w, l)) return TRUE;   /* Windows asks to remove the drive: the watch lets go of the folder first */
    if (m == WM_DFM_DRAG) { dnd_run(); return 0; }
    if (m == WM_DFM_TERMINAL) { act_terminal_failed((void *)l); return 0; }
    if (m == WM_COPYDATA && test_mode && l && ((COPYDATASTRUCT *)l)->dwData == 0x44464B) {
        /* Drive the actual key handlers in one message, so no frame can split the test sequence. */
        const COPYDATASTRUCT *batch = (const COPYDATASTRUCT *)l;
        if (batch->cbData == sizeof(DWORD) && batch->lpData) {
            DWORD move = *(const DWORD *)batch->lpData;
            SendMessageW(h, WM_KEYDOWN, VK_RETURN, 1);
            SendMessageW(h, WM_KEYUP, VK_RETURN, 0xC0000001);
            SendMessageW(h, WM_KEYDOWN, move, 1);
            SendMessageW(h, WM_KEYUP, move, 0xC0000001);
            return TRUE;
        }
        BYTE state[256];
        if (!GetKeyboardState(state)) return FALSE;
        BYTE shift = state[VK_SHIFT];
        state[VK_SHIFT] = 0x80;
        SetKeyboardState(state);
        SendMessageW(h, WM_KEYDOWN, VK_DELETE, 1);
        state[VK_SHIFT] = 0;
        SetKeyboardState(state);
        SendMessageW(h, WM_KEYUP, VK_SHIFT, 0xC0000001);
        SendMessageW(h, WM_KEYDOWN, VK_DELETE, 0x40000001);
        SendMessageW(h, WM_KEYUP, VK_DELETE, 0xC0000001);
        SendMessageW(h, WM_KEYDOWN, VK_RETURN, 1);
        SendMessageW(h, WM_KEYUP, VK_RETURN, 0xC0000001);
        state[VK_SHIFT] = shift;
        SetKeyboardState(state);
        return TRUE;
    }
    if (m == WM_COPYDATA && test_mode && (dnd_test_message((void *)l) || cmp_test_message((void *)l))) return TRUE;
    if (m == WM_NCMOUSELEAVE && test_mode) return 0;   /* same reason: the maximize button's hover comes from the driver */
    if (m == WM_MOUSELEAVE && test_mode) return 0;
    /* A press can arrive two ways: WM_XBUTTONUP, which DefWindowProc would turn into WM_APPCOMMAND, or WM_APPCOMMAND
     * itself (browser keys, drivers). Answering TRUE to each means one press moves once, never twice. */
    if (m == WM_XBUTTONUP || m == WM_NCXBUTTONUP) {
        int b = GET_XBUTTON_WPARAM(w);
        if (b == XBUTTON1 || b == XBUTTON2) { nav_press(b == XBUTTON1 ? -1 : 1); return TRUE; }
    }
    if (m == WM_XBUTTONDOWN || m == WM_XBUTTONDBLCLK || m == WM_NCXBUTTONDOWN || m == WM_NCXBUTTONDBLCLK) {
        int b = GET_XBUTTON_WPARAM(w);
        if (b == XBUTTON1 || b == XBUTTON2) return TRUE;   /* the file view must not take a side button as a click */
    }
    /* The browser keys: CUI takes WM_KEYDOWN and WM_KEYUP, so Windows would never turn them into WM_APPCOMMAND.
     * Handled here, a press moves once; a held key repeats, as in Explorer. */
    if (m == WM_KEYDOWN || m == WM_KEYUP) {
        if (w == VK_BROWSER_BACK || w == VK_BROWSER_FORWARD) {
            if (m == WM_KEYDOWN) nav_press(w == VK_BROWSER_BACK ? -1 : 1);
            return 0;
        }
    }
    if (m == WM_APPCOMMAND) {
        int c = GET_APPCOMMAND_LPARAM(l);
        if (c == APPCOMMAND_BROWSER_BACKWARD || c == APPCOMMAND_BROWSER_FORWARD) {
            nav_press(c == APPCOMMAND_BROWSER_BACKWARD ? -1 : 1);
            return TRUE;
        }
    }
    if (m == WM_SETTINGCHANGE && A.ui) {
        if (A.theme_pref == 0) app_set_theme(0);
        ui_motion_settings_changed(A.ui);
        if (in_size_move) sync_size_move_timer(h);
    }
    /* Preserve Ctrl at event time, even if it is released before the next frame. */
    if (m == WM_MOUSEWHEEL && (LOWORD(w) & MK_CONTROL) && A.ui) {
        zoom_wheel += (float)(short)HIWORD(w) / WHEEL_DELTA;
        cui_request_redraw(A.ui);
        return 0;
    }
    if (m == WM_CHAR && w > 0x20 && w != 0x7F && typed_n < 15 &&
        !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) typed[typed_n++] = (wchar_t)w;
    bool prompt = act_delete_prompt_open();
    bool repeat = (l & (1L << 30)) != 0;
    if (prompt && (m == WM_ACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS))
        ui_delete_prompt_discard_input(A.ui);
    if (m == WM_CHAR && w == VK_SPACE && repeat && (prompt || block_space_repeat)) return 0;
    if (m == WM_KEYDOWN && w == VK_TAB && ui_ghost_grab_tab()) return 0;
    bool key_down = m == WM_KEYDOWN || m == WM_SYSKEYDOWN;
    bool key_up = m == WM_KEYUP || m == WM_SYSKEYUP;
    if (prompt && key_down && (w == VK_TAB || w == VK_LEFT || w == VK_RIGHT)) delete_focus_moved = true;
    if ((key_down || key_up) && w == VK_DELETE) {
        delete_held = key_down;
        if (key_down && repeat && (prompt || block_delete_repeat)) { block_delete_repeat = true; return 0; }
        block_delete_repeat = prompt && key_down;
        if (key_down && !repeat) {
            /* CUI keeps the most recent modifiers, even when Delete was pressed earlier in the batch. */
            delete_mods = (GetKeyState(VK_SHIFT) & 0x8000) ? CUI_MOD_SHIFT : 0;
            if ((GetKeyState(VK_CONTROL) | GetKeyState(VK_MENU) | GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000)
                delete_mods |= CUI_MOD_CTRL;
        }
    }
    if ((key_down || key_up) && (w == VK_RETURN || w == VK_SPACE)) {
        bool *blocked = w == VK_RETURN ? &block_enter_repeat : &block_space_repeat;
        if (key_down && repeat && (prompt || *blocked)) { *blocked = true; return 0; }
        *blocked = false;
        if (prompt && key_down &&
            ((l & (1L << 29)) || ((GetKeyState(VK_CONTROL) | GetKeyState(VK_MENU) | GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000)))
            return 0;
    }
    if (chrome_message(h, m, w, l, (intptr_t *)&chrome_result)) return chrome_result;
    if (m == WM_KEYDOWN || m == WM_KEYUP) {
        if (w == VK_ADD) w = VK_OEM_PLUS;
        else if (w == VK_SUBTRACT) w = VK_OEM_MINUS;
    }
    LRESULT result = CallWindowProcW(test_window_proc, h, m, w, l);
    if (sync_after && in_size_move) sync_size_move_timer(h);
    return result;
}

/* ---- small helpers ---- */

bool app_is_narrow(void) { return A.sidebar_gone; }   /* the narrow chrome: the sidebar has slid out (it still shows, with wide chrome, while it slides) */

const fs_entry *app_item(int i) { return &A.list->items[A.vis[i]]; }
const char *app_item_name(int i) { return fs_name(A.list, A.vis[i]); }

bool app_path_of(int i, char *out, size_t cap) {
    if (A.loc == LOC_FOLDER && !A.searching) return fs_join_path(out, cap, A.path, app_item_name(i));
    int bytes = snprintf(out, cap, "%s", fs_extra(A.list, app_item(i)->path_off));
    return bytes >= 0 && (size_t)bytes < cap;
}

/* The app applies the three theme choices itself: it must know whether the result is dark for the window chrome. */
static bool system_is_dark(void) {
    DWORD v = 1, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &v, &n) != ERROR_SUCCESS) return false;
    return v == 0;
}

void app_set_theme(int pref) {
    A.theme_pref = pref;
    bool dark = pref == 0 ? system_is_dark() : pref == 2;
    if ((cui_get_theme_mode(A.ui) == CUI_THEME_DARK) != dark) cui_set_theme(A.ui, dark ? CUI_THEME_DARK : CUI_THEME_LIGHT);
    chrome_set_theme(dark);
}

void app_set_search_open(bool open) {
    if (open) { A.search_focus = true; cmp_close(); }
    A.search_open = open;
    if (!open) {
        bool was = A.searching || A.search[0];
        fsearch_end();
        A.search[0] = 0;
        if (was) app_rebuild_view();
    }
}

/* ---- selection ---- */

void app_count_selection(void) {
    A.sel_n = 0; A.sel_bytes = 0; A.sel_pending = false;
    for (int i = 0; i < A.vis_n; i++)
        if (A.sel[i]) { A.sel_n++; if (!(app_item(i)->flags & FS_DIR)) A.sel_bytes += app_item(i)->size; }
    if (A.sel_n) { uint64_t db; sizes_selection(&db, &A.sel_pending); A.sel_bytes += db; }
}

void app_clear_selection(void) {
    if (A.sel && A.vis_n) memset(A.sel, 0, (size_t)A.vis_n * sizeof *A.sel);
    A.sel_n = 0; A.sel_bytes = 0; A.cursor = -1; A.anchor = -1;
}

void app_select_only(int idx) {
    if (idx < 0 || idx >= A.vis_n) return;
    memset(A.sel, 0, (size_t)A.vis_n * sizeof *A.sel);
    A.sel[idx] = true;
    A.cursor = idx; A.anchor = idx;
    app_count_selection();
}

void app_select_range(int from, int to) {
    if (from > to) { int t = from; from = to; to = t; }
    memset(A.sel, 0, (size_t)A.vis_n * sizeof *A.sel);
    for (int i = from; i <= to && i < A.vis_n; i++) if (i >= 0) A.sel[i] = true;
    app_count_selection();
}

void app_select_all(void) {
    if (A.vis_n) memset(A.sel, 1, (size_t)A.vis_n * sizeof *A.sel);
    A.cursor = A.vis_n ? 0 : -1;
    app_count_selection();
}

/* ---- the filtered view of a listing ---- */

void app_rebuild_view(void) {
    ui_band_cancel();
    A.vis_n = 0;
    if (A.list && fs_list_state(A.list) == FS_DONE) {
        if (A.list->count > A.vis_cap) {
            int nc = A.list->count + 64;
            A.vis = realloc(A.vis, (size_t)nc * sizeof *A.vis);
            A.sel = realloc(A.sel, (size_t)nc * sizeof *A.sel);
            A.vis_cap = nc;
        }
        keymatch km;
        int alt_n = 0;
        bool filter = A.search[0] && A.loc != LOC_FOLDER;
        if (filter) {
            wchar_t q[KM_CAP];
            if (!fs_u8_to_w(A.search, q, KM_CAP)) q[0] = 0;
            km_init(&km, q, fsearch_reading_on());
        }
        for (int i = 0; i < A.list->count; i++) {
            const fs_entry *e = &A.list->items[i];
            if ((e->flags & FS_HIDDEN) && !A.show_hidden) continue;
            if (filter) {
                wchar_t n[FS_WPATH_MAX];
                int alt = 0;
                if (!fs_u8_to_w(fs_name(A.list, i), n, FS_WPATH_MAX) || !km_match(&km, n, &alt)) continue;
                alt_n += alt;
            }
            A.vis[A.vis_n++] = i;
        }
        fsearch_filter_alt(alt_n);
    } else fsearch_filter_alt(0);
    if (A.sel) memset(A.sel, 0, (size_t)(A.vis_cap) * sizeof *A.sel);
    A.sel_n = 0; A.sel_bytes = 0; A.cursor = -1; A.anchor = -1;
    snprintf(A.search_applied, sizeof A.search_applied, "%s", A.search);
    A.reset_scroll = true;
}

void app_resort(void) {
    if (A.list && fs_list_state(A.list) == FS_DONE) {
        sizes_fill();
        fs_list_sort(A.list, A.sort_key, A.sort_desc);
        app_rebuild_view();
    }
}

static void poll_list(void) {
    if (!A.list || A.list_seen || fs_list_state(A.list) == FS_LOADING) return;
    A.list_seen = true;
    ui_crash_note(CR_LIST_DONE, 0, 0);
    if (fs_list_state(A.list) == FS_DONE &&
        (A.list->sort_key != A.sort_key || A.list->sort_desc != A.sort_desc || A.sort_key == FS_SORT_SIZE)) {
        sizes_fill();
        fs_list_sort(A.list, A.sort_key, A.sort_desc);
    }
    app_rebuild_view();
    if (A.skel_shown && A.vis_n > 0 && app_animations()) A.fade_t = cui_time(A.ui);   /* the real items fade in over the placeholders, which fade out (list_body) */
    else A.skel_shown = false;
    act_list_ready();
}

/* ---- navigation ---- */

static void quiet_cleanup(void);
static unsigned fresh_seen;   /* the trail version the open Just Made list was asked at */
static bool watch_wanted;   /* a change settled on disk: list the folder again, quietly, when the window can */
const char *app_loc_key(void) {
    if (A.loc == LOC_FOLDER) return A.path[0] ? A.path : NULL;
    if (A.loc == LOC_RECENT) return "@1";
    if (A.loc == LOC_STARRED) return "@2";
    if (A.loc == LOC_TRASH) return "@3";
    return NULL;
}

static void load_entry(const char *entry) {
    cmp_close();   /* every way to another listing (a folder, Back, Forward, a place) ends the comparison */
    ui_band_cancel();
    quiet_cleanup();
    fsearch_end();
    A.nav_gen++;
    if (A.list) { fs_list_release(A.list); A.list = NULL; }
    sizes_forget();
    A.last_click_idx = -1;
    A.load_t = cui_time(A.ui); A.skel_shown = false; A.skel_frames = 0;
    A.list_seen = false; A.vis_n = 0; A.sel_n = 0; A.cursor = A.anchor = -1; A.reset_scroll = true;
    A.search[0] = 0; A.search_open = false; A.sidebar_open = false;
    if (entry[0] == '@') {
        A.loc = entry[1] - '0';
        A.path[0] = 0;
    } else {
        A.loc = LOC_FOLDER;
        snprintf(A.path, sizeof A.path, "%s", entry);
    }
    ui_crash_note(CR_NAV, 0, 0);
    if (A.loc == LOC_FRESH) {
        A.sort_key = FS_SORT_MODIFIED;
        A.sort_desc = true;
        app_apply_folder_view(NULL);
    } else if (A.loc == LOC_OTHER) {
        app_apply_folder_view(NULL);
    } else {
        app_apply_folder_view(app_loc_key());
    }
    fresh_set_open(A.loc == LOC_FRESH);
    if (A.loc == LOC_RECENT) A.list = fs_list_start_virtual(FS_V_RECENT, A.sort_key, A.sort_desc);
    else if (A.loc == LOC_STARRED) A.list = fs_list_start_virtual(FS_V_STARRED, A.sort_key, A.sort_desc);
    else if (A.loc == LOC_TRASH) A.list = fs_list_start_virtual(FS_V_TRASH, A.sort_key, A.sort_desc);
    else if (A.loc == LOC_FRESH) { fresh_seen = fresh_version(); A.list = fs_list_start_virtual(FS_V_FRESH, A.sort_key, A.sort_desc); }
    else if (A.loc == LOC_OTHER) A.drive_n = fs_drives(A.drives, 26);
    else A.list = fs_list_start(A.path, A.sort_key, A.sort_desc);
    if (A.loc == LOC_FOLDER) watch_open(A.path); else watch_close(false);   /* the open folder follows the disk (poll_watch) */
    watch_wanted = false;
}

/* Resume watching the open folder after something closed the watch (a refused eject) and read it once. */
void app_watch_resume(void) {
    if (A.loc != LOC_FOLDER) return;
    watch_open(A.path);
    watch_wanted = true;
}

static void push_history(const char *entry) {
    if (A.hist_n > 0 && _stricmp(A.hist[A.hist_pos], entry) == 0) return;   /* the same folder again, however it was typed: no new step, forward stays */
    if (A.hist_n > 0) A.hist_n = A.hist_pos + 1;   /* a new step drops Forward; the first one has nothing before it */
    if (A.hist_n == HIST_MAX) {
        memmove(A.hist[0], A.hist[1], (size_t)(HIST_MAX - 1) * sizeof A.hist[0]);
        A.hist_n--;
    }
    snprintf(A.hist[A.hist_n], sizeof A.hist[0], "%s", entry);
    A.hist_pos = A.hist_n++;
}

void app_navigate(const char *target) {
    char entry[FS_PATH_MAX];
    snprintf(entry, sizeof entry, "%s", target);
    if (entry[0] != '@') {
        size_t l = strlen(entry);
        while (l > 3 && entry[l - 1] == '\\') entry[--l] = 0;
        if (l == 2 && entry[1] == ':') { entry[2] = '\\'; entry[3] = 0; }
        if (!fs_is_dir(entry)) {
            char d[DLG_TOAST_DESC_CAP];   /* CUI keeps 255 bytes of a description */
            dlg_path_fit(entry, d, sizeof d);
            cui_toast(A.ui, "That folder does not exist", .description = d, .tone = CUI_TONE_WARNING);
            return;
        }
    }
    push_history(entry);
    load_entry(entry);
}

static void go_hist(int pos) {
    if (pos < 0 || pos >= A.hist_n) return;
    A.hist_pos = pos;
    load_entry(A.hist[pos]);
}

void app_back(void) { go_hist(A.hist_pos - 1); }
void app_forward(void) { go_hist(A.hist_pos + 1); }
void app_reload(void) {
    ui_file_icons_invalidate();
    if (A.searching) { fsearch_refresh(); fsearch_changed(); return; }
    if (A.loc == LOC_FOLDER) load_entry(A.path);
    else if (A.loc != LOC_OTHER) { char e[3] = { '@', (char)('0' + A.loc), 0 }; load_entry(e); }
}

/* ---- a quiet reload: the folder shows new files while a copy runs, and the selection and scroll stay ---- */

static fs_list *next_list;
static unsigned long long swap_tick;   /* checks: when the last quiet listing replaced the old one */

static void quiet_cleanup(void) { if (next_list) { fs_list_release(next_list); next_list = NULL; } }

static int cmp_name(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

void app_reload_quiet(void) {
    if (A.loc != LOC_FOLDER || A.searching || !A.list || !A.list_seen || next_list || fs_list_state(A.list) != FS_DONE) return;
    next_list = fs_list_start(A.path, A.sort_key, A.sort_desc);
}

/* The selection, cursor and anchor are read when the new listing replaces the old one, not when it was asked for:
 * the user may have clicked meanwhile. Names point into the old listing, which lives until they are used. */
static void poll_next(void) {
    if (!next_list) return;
    if (fs_list_state(next_list) == FS_LOADING) { cui_request_wakeup(A.ui, 0.03f); return; }
    /* a check holds the swap while this file exists, to change the selection during a slow listing */
    const char *gate = test_mode ? getenv("DFM_TEST_HOLD_RELOAD") : NULL;
    if (gate && GetFileAttributesA(gate) != INVALID_FILE_ATTRIBUTES) { cui_request_wakeup(A.ui, 0.03f); return; }
    if (A.loc != LOC_FOLDER || A.searching || strcmp(next_list->path, A.path) != 0 || fs_list_state(next_list) != FS_DONE) {
        /* the folder cannot be read any more (deleted, drive gone): show what F5 would show */
        bool gone = A.loc == LOC_FOLDER && !A.searching && !strcmp(next_list->path, A.path) && fs_list_state(next_list) == FS_FAILED;
        quiet_cleanup();
        if (gone) app_reload();
        return;
    }
    const char **keep = malloc(((size_t)A.sel_n + 1) * sizeof *keep);
    const char *cur = A.cursor >= 0 && A.cursor < A.vis_n ? app_item_name(A.cursor) : NULL;
    const char *anc = A.anchor >= 0 && A.anchor < A.vis_n ? app_item_name(A.anchor) : NULL;
    int n = 0, first = -1;
    for (int i = 0; keep && i < A.vis_n; i++)
        if (A.sel[i] && n < A.sel_n) keep[n++] = app_item_name(i);
    if (n) qsort(keep, (size_t)n, sizeof *keep, cmp_name);
    fs_list *old = A.list;
    ui_band_cancel();
    A.list = next_list; next_list = NULL;
    if (A.list->sort_key != A.sort_key || A.list->sort_desc != A.sort_desc || A.sort_key == FS_SORT_SIZE) { sizes_fill(); fs_list_sort(A.list, A.sort_key, A.sort_desc); }
    app_rebuild_view();
    A.reset_scroll = false;
    for (int i = 0; i < A.vis_n; i++) {
        const char *name = app_item_name(i);
        if (n && bsearch(&name, keep, (size_t)n, sizeof *keep, cmp_name)) { A.sel[i] = true; if (first < 0) first = i; }
        if (cur && A.cursor < 0 && !strcmp(name, cur)) A.cursor = i;
        if (anc && A.anchor < 0 && !strcmp(name, anc)) A.anchor = i;
    }
    if (A.cursor < 0) A.cursor = first;
    if (n) app_count_selection();
    free(keep);
    fs_list_release(old);
    swap_tick = GetTickCount64();
}

/* A copy or move into (or out of) the open folder has ended: list the folder again quietly, so the view neither blanks into
 * a loading state nor loses its selection and scroll. It waits for a running listing, like a settled change on the disk. */
void app_reload_after_job(void) {
    watch_wanted = true;
    cui_request_redraw(A.ui);
}

/* The watch (watch.c) says another program changed the open folder: list it again quietly, once per settled burst. Never
 * while a listing runs (the new listing is read after the old one, so a change made meanwhile is not lost), and not in
 * search (Esc lists the folder again). */
static void poll_fresh(void) {   /* Just Made is open and the trail changed: list it again, once, unless a selection or a running job would be lost */
    if (A.loc != LOC_FRESH || !A.list || !A.list_seen || next_list || fs_list_state(A.list) == FS_LOADING) return;
    bool forced = fresh_take_refresh();
    unsigned v = fresh_version();
    if (!forced && v == fresh_seen) return;
    if (act_jobs_active() || (A.sel_n && !forced)) { if (forced) fresh_force_refresh(); cui_request_wakeup(A.ui, 0.2f); return; }
    fresh_seen = v;
    app_reload();
}

static void poll_watch(void) {
    poll_fresh();
    if (watch_take()) watch_wanted = true;
    if (!watch_wanted) return;
    if (A.loc != LOC_FOLDER || A.searching || !A.list || fs_list_state(A.list) == FS_FAILED) { watch_wanted = false; return; }
    if (fs_list_state(A.list) != FS_DONE || !A.list_seen || next_list) { cui_request_wakeup(A.ui, 0.03f); return; }
    watch_wanted = false;
    app_reload_quiet();
}

/* All folder sizes are in: sort once more by them. The selection and the first visible row stay where they are, so
 * nothing jumps under the pointer. */
void app_resort_keep(void) {
    if (A.loc != LOC_FOLDER || A.searching || !A.list || !A.list_seen || next_list || fs_list_state(A.list) != FS_DONE) return;
    const char **keep = malloc(((size_t)A.sel_n + 1) * sizeof *keep);
    const char *cur = A.cursor >= 0 && A.cursor < A.vis_n ? app_item_name(A.cursor) : NULL;
    const char *anc = A.anchor >= 0 && A.anchor < A.vis_n ? app_item_name(A.anchor) : NULL;
    int old_first = A.first_row;
    float old_top_y = ui_list_row_y(old_first);
    const char *top = old_first >= 0 && old_first < A.vis_n ? app_item_name(old_first) : NULL;   /* names live in the listing's pool: they stay put while it is sorted */
    float y = 0, ty = 0, vh = 0;
    ui_scroll_get("list", &y, &ty, &vh);
    int n = 0, first = -1;
    for (int i = 0; keep && i < A.vis_n; i++)
        if (A.sel[i] && n < A.sel_n) keep[n++] = app_item_name(i);
    if (n) qsort(keep, (size_t)n, sizeof *keep, cmp_name);
    sizes_fill();
    fs_list_sort(A.list, A.sort_key, A.sort_desc);
    app_rebuild_view();
    A.reset_scroll = false;
    int top_idx = -1;
    for (int i = 0; i < A.vis_n; i++) {
        const char *name = app_item_name(i);
        if (n && bsearch(&name, keep, (size_t)n, sizeof *keep, cmp_name)) { A.sel[i] = true; if (first < 0) first = i; }
        if (cur && A.cursor < 0 && !strcmp(name, cur)) A.cursor = i;
        if (anc && A.anchor < 0 && !strcmp(name, anc)) A.anchor = i;
        if (top && top_idx < 0 && !strcmp(name, top)) top_idx = i;
    }
    if (A.cursor < 0) A.cursor = first;
    if (n) app_count_selection();
    free(keep);
    if (A.view == VIEW_LIST && top_idx >= 0) {
        ui_scroll_jump("list", y + ui_list_row_y(top_idx) - old_top_y);
    }
}

void app_up(void) {
    char p[FS_PATH_MAX];
    if (A.loc == LOC_FOLDER && fs_parent(A.path, p, sizeof p)) app_navigate(p);
}


/* ---- keys ---- */

static bool path_key;           /* Ctrl+L was pressed this frame: the path field takes the keyboard in it */
static bool field_keys;         /* a text field held the keyboard at the end of the last frame */

/* A letter typed in the file view starts the search, as in GNOME Files. It is decided at the end of the frame,
 * when every field has shown whether it holds the keyboard: a path field that Ctrl+L just opened, a rename or
 * new-folder popover, the search field and an open menu keep their letters. */
static void typed_letters(void) {
    if (!typed_n) return;
    if (!cmp_open() && !path_key && !cui_wants_keyboard(A.ui) && !A.search_open && !act_modal_open() && !ui_popup_open_any(A.ui) && !ui_growth_open() &&
        A.loc != LOC_OTHER && A.list && A.list_seen) {
        typed[typed_n] = 0;
        fs_w_to_u8(typed, A.search, (int)sizeof A.search);
        A.search_open = true;
        fsearch_changed();
    }
    typed_n = 0;
}

/* A side-button or browser-key press waits for a frame in which nothing else owns the window. A dialog or a
 * rename popover has the window first, as for a click, and the press is dropped. Any open menu or popup is
 * closed by the press and the press goes no further, as in Explorer. */
static void mouse_nav(void) {
    if (nav_n && !act_modal_open() && ui_popup_open_any(A.ui)) { ui_popups_close_all(A.ui); act_dismiss_popups(); }
    else if (nav_n && !act_modal_open())
        for (int i = 0; i < nav_n; i++) { if (nav_q[i] < 0) app_back(); else app_forward(); }
    nav_n = 0;
}

static void global_keys(void) {
    path_key = false;
    cui_ctx *ui = A.ui;
    if (act_modal_open() || update_installing()) { nav_n = 0; ui_zoom_keys(); return; }
    mouse_nav();
    if (ui_popup_open_any(ui) || ui_growth_open()) { ui_zoom_keys(); return; }   /* menus own navigation, activation and typing */
    int mods = cui_key_mods(ui);
    /* CUI forgets the field that holds the keyboard when a frame begins and learns it again as the fields are
     * drawn, so before the fields only the last frame knows. Asking CUI here always said no: Enter in the path
     * field or a popover also opened the selected file, and Delete or Ctrl+V in a field acted on files. */
    bool typing = field_keys;
    if (cmp_open()) { cmp_keys(); return; }   /* the two pictures own the keyboard: Esc, Space and the arrows */
    if (cui_shortcut(ui, CUI_MOD_ALT, CUI_KEY_LEFT)) app_back();
    else if (cui_shortcut(ui, CUI_MOD_ALT, CUI_KEY_RIGHT)) app_forward();
    else if (cui_shortcut(ui, CUI_MOD_ALT, CUI_KEY_UP)) app_up();
    else if (cui_shortcut(ui, CUI_MOD_ALT, CUI_KEY_HOME)) { if (A.places[0][0]) app_navigate(A.places[0]); }
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_F)) app_set_search_open(true);
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_L)) path_key = true;
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_1)) app_set_view(VIEW_GRID);
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_2)) app_set_view(VIEW_LIST);
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_3)) app_set_tree(!app_tree_on());
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_H)) { A.show_hidden = !A.show_hidden; app_rebuild_view(); }
    if (cui_key_pressed(ui, CUI_KEY_F5)) app_reload();
    ui_zoom_keys();
    if (typing) {
        if (cui_key_pressed(ui, CUI_KEY_ESCAPE) && A.search_open) app_set_search_open(false);
        return;
    }
    if (cui_shortcut(ui, CUI_MOD_CTRL, CUI_KEY_A)) app_select_all();
    act_keys(delete_mods);
    if (act_modal_open()) return;
    if (cui_key_pressed(ui, CUI_KEY_ESCAPE)) {
        if (A.search_open) app_set_search_open(false); else app_clear_selection();
    }
    if (cui_shortcut(ui, 0, CUI_KEY_ENTER) && A.cursor >= 0) app_open_vis(A.cursor);
    if (ui_tree_shown()) ui_tree_keys();
    else if (A.view == VIEW_GRID) ui_grid_keys();
}

/* ---- the frame ---- */

/* A folder name for the title: at most about two lines (a long name cut in the middle), and a word wider than the pane
 * (a name with no spaces) is cut too; the rest wraps as text does. */
static void fit_title_name(const char *whole, char out[UI_NAME_BYTES]) {
    char cut[UI_NAME_BYTES];
    ui_fit_name(whole, 1.5f * (A.content_w - 64), 22, cut);
    const char *name = cut;
    size_t n = 0;
    out[0] = 0;
    while (*name) {
        const char *sp = strchr(name, ' ');
        size_t len = sp ? (size_t)(sp - name) : strlen(name);
        char word[UI_NAME_BYTES], fit[UI_NAME_BYTES];
        if (len >= sizeof word) len = sizeof word - 1;
        memcpy(word, name, len); word[len] = 0;
        ui_fit_name(word, A.content_w - 64, 22, fit);
        size_t fl = strlen(fit);
        if (n + fl + 2 > UI_NAME_BYTES) break;
        if (n) out[n++] = ' ';
        memcpy(out + n, fit, fl + 1); n += fl;
        name = sp ? sp + 1 : "";
    }
}

static void list_body(void) {
    cui_ctx *ui = A.ui;
    int st = A.list ? fs_list_state(A.list) : FS_FAILED;
    if (st == FS_FAILED) {
        if (A.loc != LOC_FOLDER) { ui_state_view(CUI_ICON_LOCK, "Unable to load this view", "Try again in a moment.", NULL); return; }
        const char *base = strrchr(A.path, '\\');
        char t[UI_NAME_BYTES + 40], nm[UI_NAME_BYTES];
        fit_title_name((base && base[1]) ? base + 1 : A.path, nm);   /* a long name with no spaces would run out of the pane */
        snprintf(t, sizeof t, "Unable to access \xE2\x80\x9C%s\xE2\x80\x9D", nm);
        if (ui_state_view(CUI_ICON_LOCK, t, A.list ? fs_error_text(A.list->error) : "", "Try Again")) app_reload();   /* what F5 does */
        return;
    }
    if (st == FS_LOADING) { ui_loading_view(); return; }
    if (A.list->count == 0 && A.searching) { fsearch_empty_view(); return; }
    if (A.list->count == 0) {
        if (A.loc == LOC_RECENT) ui_state_view(CUI_ICON_CLOCK, "No Recent Files", "Files you open will show up here.", NULL);
        else if (A.loc == LOC_STARRED) ui_state_view(CUI_ICON_STAR, "No Starred Files", "Star a file or folder to find it quickly.", NULL);
        else if (A.loc == LOC_TRASH) ui_state_view(CUI_ICON_TRASH_2, "Trash is Empty", "Items you move to the Trash will show up here.", NULL);
        else if (A.loc == LOC_FRESH) ui_state_view(CUI_ICON_SPARKLES, "Nothing New Yet", fresh_running() ? "Files created on your drives while this app runs show up here, grouped by folder." : "Could not watch the drives for new files.", NULL);
        else { ui_state_view(CUI_ICON_FOLDER_OPEN, "Folder is Empty", NULL, NULL); }
        return;
    }
    if (A.vis_n == 0 && A.searching) { fsearch_empty_view(); return; }
    if (A.vis_n == 0) {
        ui_state_view(CUI_ICON_SEARCH, A.search[0] ? "No Results" : "Nothing to Show",
                      A.search[0] ? "Try a different search." : "Only hidden items are here. Press Ctrl+H to show them.", NULL);
        return;
    }
    float fade = app_view_fade();   /* a mode switch fades the new view in over 120 ms */
    bool under = A.skel_shown && fade < 1;   /* the placeholders the items replace fade out beneath them */
    if (fade >= 1) A.skel_shown = false;
    cui_box(ui, .dir = CUI_STACK, .width = CUI_FILL, .height = CUI_FILL) {
        if (under) ui_loading_shapes(1 - fade);
        cui_box(ui, .dir = CUI_STACK, .width = CUI_FILL, .height = CUI_FILL) {
            if (fade < 1) ui_node_opacity(fade);
            if (ui_tree_shown()) ui_tree_view();
            else if (A.zoom == Z_LIST) ui_column_view();
            else if (A.view == VIEW_GRID) ui_grid_view(); else ui_list_view();
        }
    }
}

static void content_body(void) {
    cui_ctx *ui = A.ui;
    if (A.loc == LOC_OTHER) { ui_other_locations(); return; }
    if (A.loc == LOC_TRASH) {
        cui_column(ui, .width = CUI_FILL, .height = CUI_FILL) { ui_trash_bar(); list_body(); }
        return;
    }
    if (A.loc == LOC_FRESH) {
        cui_column(ui, .width = CUI_FILL, .height = CUI_FILL) { ui_fresh_bar(); list_body(); }
        return;
    }
    list_body();
}

/* The sidebar's width on screen. Docked it is the saved width, or less so the content keeps CONTENT_W_MIN. Crossing NARROW_BELOW slides it out
 * to the left (or back in) over the glide time, 150 ms, easing out; a crossing back meanwhile turns round from where it is. Animations off:
 * at once. A.sidebar_gone (the narrow chrome) holds only once it has slid out; a slide in shows the wide chrome from its first frame. */
static void sidebar_step(float vw) {
    static struct { bool init, want, moving; float from; double t0, dur; } s;
    bool want = vw >= NARROW_BELOW;
    float room = vw - CONTENT_W_MIN > 0 ? vw - CONTENT_W_MIN : 0;
    float full = (float)A.sidebar_w < room ? (float)A.sidebar_w : room;
    double now = cui_time(A.ui);
    if (!s.init) { s.init = true; s.want = want; A.sidebar_px = want ? full : 0; }
    if (want != s.want) {
        s.want = want;
        float from = A.sidebar_px < room ? A.sidebar_px : room;   /* a jump (Win+Left) never leaves the content under its minimum */
        float to = want ? full : 0;
        if (app_animations() && fabsf(to - from) > 0.5f) {
            float part = fabsf(to - from) / (full > 1 ? full : 1);
            s.moving = true; s.from = from; s.t0 = now;
            s.dur = app_glide_seconds() * (part < 0.25f ? 0.25f : part > 1 ? 1 : part);
        } else { s.moving = false; }
    }
    float to = s.want ? full : 0;
    if (s.moving) {
        double t = (now - s.t0) / s.dur;
        if (t >= 1 || !app_animations()) s.moving = false;
        else {
            float e = 1.0f - (float)((1 - t) * (1 - t) * (1 - t));
            A.sidebar_px = s.from + (to - s.from) * e;
            if (A.sidebar_px > room) A.sidebar_px = room;
            cui_request_redraw(A.ui);
        }
    }
    if (!s.moving) A.sidebar_px = to;
    A.sidebar_gone = !s.want && !s.moving;
    A.sidebar_docked = s.want && !s.moving;
}

/* Test mode: the sidebar's own slide, one line "time width sliding" for each frame while it slides and for the first frame after it
 * (the .sidebar file beside the frame log). The frame log's glide flag also holds while the file grid reflows, so it cannot time the slide. */
static FILE *sb_log;
static void sidebar_frame_log(void) {
    static bool was;
    bool sliding = !A.sidebar_docked && !A.sidebar_gone;
    if (!sb_log || (!sliding && !was)) return;
    fprintf(sb_log, "%.4f %.2f %d\n", cui_time(A.ui), A.sidebar_px, sliding);
    fflush(sb_log);
    was = sliding;
}

static void sidebar_column(float w) {
    cui_ctx *ui = A.ui;
    cui_column(ui, .width = CUI_PX(w), .height = CUI_FILL, .bg = CUI_COLOR_BACKGROUND) {
        ui_sidebar_header();
        ui_sidebar_places();
    }
}

static void frame(void) {
    cui_ctx *ui = A.ui;
    A.dark = cui_get_theme_mode(ui) == CUI_THEME_DARK;
    theme_apply(ui, A.dark);
    chrome_begin_frame();
    dnd_frame_begin();
    ui_loading_frame_begin();
    ui_motion_sync_frame(ui);
    menu_frame_begin();
    act_pre_frame();
    poll_list();
    poll_next();
    poll_watch();
    sizes_frame();
    fsearch_frame();
    if (A.list && fs_list_state(A.list) == FS_LOADING) cui_request_wakeup(ui, 0.02f);
    ui_zoom_tick();
    global_keys();
    cui_vec2 vp = cui_viewport_size(ui);
    sidebar_step(vp.x);
    bool narrow = A.sidebar_gone;
    A.content_w = vp.x - A.sidebar_px;
    float strip = fsearch_strip_h();   /* the pill's strip above the results */
    A.content_h = vp.y - HEADER_H - (narrow ? BAR_H : 0.0f) - strip;
    cui_row(ui, .width = CUI_FILL, .height = CUI_FILL, .bg = CUI_COLOR_BACKGROUND) {
        if (A.sidebar_docked) ui_sidebar_edge(vp.x, vp.y);   /* first: a press on the line is its, not the file view's band's */
        if (A.sidebar_px > 0.0f) {
            float w = A.sidebar_px;
            if (A.sidebar_docked) sidebar_column(w);
            else {   /* sliding: the sidebar keeps its width and is cut by the pane that grows or shrinks, its left part gone first */
                float full = (float)A.sidebar_w < vp.x - CONTENT_W_MIN ? (float)A.sidebar_w : vp.x - CONTENT_W_MIN;
                if (full < w) full = w;
                cui_row(ui, .width = CUI_PX(w), .height = CUI_FILL, .clip = true, .bg = CUI_COLOR_BACKGROUND) {
                    ui_sidebar_slide_begin(w, full, vp.y);
                    sidebar_column(full);
                    ui_sidebar_slide_end();
                }
            }
        }
        cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .bg = CUI_COLOR_SURFACE, .border_color = CUI_COLOR_BORDER_SUBTLE) {
            ui_content_header();
            /* The content takes the height the header and the bottom bar leave, not what it asks for: an empty folder's picture and text
             * would otherwise push the bottom bar below the window. */
            cui_column(ui, .width = CUI_FILL, .height = CUI_PX(A.content_h + strip), .gap = 0) {
                fsearch_chip();
                cui_box(ui, .dir = CUI_STACK, .width = CUI_FILL, .height = CUI_PX(A.content_h), .clip = true) {
                    if (cmp_open()) cmp_view(); else content_body();
                    app_count_selection();
                    if (!cmp_open()) ui_status_pill();
                    act_frame();
                    ui_ghost_frame();
                    views_frame();
                }
            }
            if (narrow) ui_bottom_bar();
        }
        if (A.sidebar_docked) ui_sidebar_edge_nodrag(vp.y);
    }
    if (narrow) {
        if (ui_motion_sheet_begin(ui, "Dio File Manager", &A.sidebar_open, &(cui_sheet_opts){ .side = CUI_SIDE_LEFT, .size = fminf((float)A.sidebar_w, 0.85f * vp.x) })) {
            ui_sidebar_places();
            ui_motion_sheet_end(ui, A.sidebar_open);
        }
    }
    ui_crash_frame();
    ui_update_frame();
    typed_letters();
    ui_tree_after_frame();
    dnd_frame_end();
    field_keys = cui_wants_keyboard(ui) || path_key;
    ui_popup_tooltips(ui);
}

/* ---- start ---- */

typedef struct options {
    char shot[FS_PATH_MAX], path[FS_PATH_MAX], select[260], search[256];
    char test_state[FS_PATH_MAX];
    wchar_t update_ready[128];
    wchar_t *req[8];               /* what Explorer would get: a path, a shell: place, /select,file ... */
    int req_n;
    char default_fm[16];           /* --default-fm on|off|status|reset-wine */
    bool default_fm_cli;
    unsigned long long take_window; /* --take-window <hex>: an Explorer window to replace (from the Win+E process) */
    int loc;                       /* 0 folder, else LOC_* for --loc */
    float zoomv;                   /* --zoom 0..5, the continuous view size; -1 keeps the saved one */
    int view, theme, w, h;
    bool tree;
    bool inactive;                 /* pictures: draw the window as if another window had the focus */
    int act;                       /* 0 none, 1 item menu, 2 background menu, 3 rename popover, 4 new-folder popover, 5 and 6 the same two menus in the list view */
} options;

static void arg_u8(const wchar_t *w, char *out, size_t cap) { fs_w_to_u8(w, out, (int)cap); }

static void parse_args(options *o) {
    o->view = -1; o->zoomv = -1; o->theme = 0; o->w = 1080; o->h = 720;
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; i++) {
        const wchar_t *a = argv[i];
        bool more = i + 1 < argc;
        if (!wcscmp(a, L"--shot") && more) arg_u8(argv[++i], o->shot, sizeof o->shot);
        else if (!wcscmp(a, L"--update-ready") && more) wcsncpy_s(o->update_ready, 128, argv[++i], _TRUNCATE);
        else if (!wcscmp(a, L"--test-state") && more) arg_u8(argv[++i], o->test_state, sizeof o->test_state);
        else if (!wcscmp(a, L"--path") && more) arg_u8(argv[++i], o->path, sizeof o->path);
        else if (!wcscmp(a, L"--loc") && more) { ++i; o->loc = !wcscmp(argv[i], L"recent") ? LOC_RECENT : !wcscmp(argv[i], L"starred") ? LOC_STARRED : !wcscmp(argv[i], L"trash") ? LOC_TRASH : !wcscmp(argv[i], L"other") ? LOC_OTHER : !wcscmp(argv[i], L"fresh") ? LOC_FRESH : 0; }
        else if (!wcscmp(a, L"--select") && more) arg_u8(argv[++i], o->select, sizeof o->select);
        else if (!wcscmp(a, L"--search") && more) arg_u8(argv[++i], o->search, sizeof o->search);
        else if (!wcscmp(a, L"--act") && more) {
            static const wchar_t names[][9] = {L"menu", L"bgmenu", L"rename", L"newdir", L"listmenu", L"listbg"};
            const wchar_t *name = argv[++i];
            o->act = 0;
            for (int j = 0; j < sizeof names / sizeof *names; j++) {
                if (!wcscmp(name, names[j])) { o->act = j + 1; break; }
            }
        }
        else if (!wcscmp(a, L"--view") && more) { ++i; o->view = !wcscmp(argv[i], L"list") ? VIEW_LIST : !wcscmp(argv[i], L"grid") ? VIEW_GRID : -1; if (!wcscmp(argv[i], L"tree")) o->tree = true; }
        else if (!wcscmp(a, L"--inactive")) o->inactive = true;
        else if (!wcscmp(a, L"--zoom") && more) o->zoomv = (float)_wtof(argv[++i]);
        else if (!wcscmp(a, L"--theme") && more) { ++i; o->theme = !wcscmp(argv[i], L"dark") ? 2 : !wcscmp(argv[i], L"light") ? 1 : 0; }
        else if (!wcscmp(a, L"--size") && more) { ++i; int w, h; if (swscanf_s(argv[i], L"%dx%d", &w, &h) == 2) { o->w = w; o->h = h; } }
        else if (!wcscmp(a, L"--default-fm")) {
            o->default_fm_cli = true;
            if (more && wcsncmp(argv[i + 1], L"--", 2)) arg_u8(argv[++i], o->default_fm, sizeof o->default_fm);
        }
        else if (!wcscmp(a, L"--take-window") && more) o->take_window = wcstoull(argv[++i], NULL, 16);
        else if (wcsncmp(a, L"--", 2) && o->req_n < 8) o->req[o->req_n++] = _wcsdup(a);
    }
}

/* ---- default file manager ---- */

static wchar_t test_base[FS_PATH_MAX];       /* --test-state, wide: the registered commands carry it in checks */

static const char *test_base_u8 = "";
const char *app_test_base(void) { return test_base_u8; }

bool app_default_fm(void) { return defaultfm_enabled(); }

/* A window that replaces Explorer's: this process was started by the Win+E process, which never had the focus, so
 * Windows may leave the new window behind the program that asked for "show in folder". Asking costs nothing; joining
 * another thread's input to force it could hang on a program that stopped answering, so it is not done. */
static void bring_front(HWND w) { SetForegroundWindow(w); }

void app_toggle_default_fm(void) {
    bool want = !defaultfm_enabled(), ok;
    wchar_t extra[FS_PATH_MAX + 32] = L"";
    if (want && test_base[0]) _snwprintf_s(extra, FS_PATH_MAX + 32, _TRUNCATE, L"--test-state \"%s\"", test_base);
    ok = want ? defaultfm_enable(extra) : defaultfm_disable();
    if (!ok) cui_toast(A.ui, want ? "Could not turn on the default file manager" : "Could not turn off the default file manager",
                       .description = "Windows refused the change.", .tone = CUI_TONE_DANGER);
    else if (want) cui_toast(A.ui, "Dio File Manager is now the default", .description = "Folders open here. Win+E works after you sign out and back in.", .tone = CUI_TONE_SUCCESS);
    else cui_toast(A.ui, "Windows Explorer is the default again", .tone = CUI_TONE_SUCCESS);
}

static void json_text(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') fputc('\\', f);
        if (c < 32) fprintf(f, "\\u%04x", c); else fputc(c, f);
    }
    fputc('"', f);
}

/* Test actions arrive through the real Win32 window; this only captures state.
   A listing counts as finished only once the window has applied it, so state and count agree. */
static void test_snapshot(const char *base) {
    char request[FS_PATH_MAX + 16], output[FS_PATH_MAX + 16];
    snprintf(request, sizeof request, "%s.request", base);
    if (GetFileAttributesA(request) != INVALID_FILE_ATTRIBUTES) {
        snprintf(output, sizeof output, "%s.png", base);
        ui_window_screenshot(g_app, output, false);
    } else {
        snprintf(request, sizeof request, "%s.state", base);
        if (GetFileAttributesA(request) == INVALID_FILE_ATTRIBUTES) return;
    }
    snprintf(output, sizeof output, "%s.json", base);
    FILE *f = fopen(output, "w");
    if (!f) return;
    fprintf(f, "{\"loc\":%d,\"trash\":%d,\"views\":%d,\"path\":", A.loc, A.trash_n, views_state()); json_text(f, A.path);
    fprintf(f, ",\"fresh_total\":%d,\"fresh_missed\":%d,\"fresh_running\":%d,\"fresh\":[", fresh_group_total(), fresh_missed(), fresh_running());
    for (int i = 0; A.loc == LOC_FRESH && A.list && i < A.vis_n; i++) {   /* Just Made: the shown groups, for the checks */
        fprintf(f, "%s[", i ? "," : "");
        json_text(f, fs_extra(A.list, app_item(i)->path_off));
        fprintf(f, ",%s,%llu,%llu]", fs_extra(A.list, app_item(i)->id_off), (unsigned long long)app_item(i)->size, (unsigned long long)app_item(i)->mtime);
    }
    fprintf(f, "]");
    fprintf(f, ",\"view\":%d,\"state\":%d,\"count\":%d,\"selected\":%d,\"cursor\":%d,"
               "\"first\":%d,\"last\":%d,\"cols\":%d,\"hidden\":%d,\"narrow\":%d,\"overlay\":%d,"
               "\"typing\":%d,\"ctx\":%d,\"search\":%d,\"searching\":%d,\"act\":%d,\"row\":[%.2f,%.2f,%.2f,%.2f],\"selection\":[",
            A.view, A.list ? (A.list_seen ? fs_list_state(A.list) : FS_LOADING) : -1, A.vis_n, A.sel_n, A.cursor,
            A.first_row, A.last_row, A.cols, A.show_hidden, app_is_narrow(), A.sidebar_open,
            cui_wants_keyboard(A.ui), ctxmenu_is_open(A.ui), A.search_open, A.searching, act_state(), A.first_rect.x, A.first_rect.y, A.first_rect.w, A.first_rect.h);
    bool comma = false;
    for (int i = 0; i < A.vis_n; i++) if (A.sel[i]) {
        if (comma) fputc(',', f);
        json_text(f, app_item_name(i)); comma = true;
    }
    fprintf(f, "],\"listed\":%d,\"skel\":%d,\"loads\":%u,\"watch\":%d,\"watch_events\":%u,\"watch_ms\":%lld,\"incoming\":[", A.list ? A.list->count : 0, A.skel_frames, A.nav_gen, watch_is_open(), watch_test_events(), (long long)(swap_tick - watch_test_t0()));
    comma = false;
    for (int i = 0; i < A.vis_n; i++) if (app_item(i)->flags & FS_INCOMING) {
        if (comma) fputc(',', f);
        json_text(f, app_item_name(i)); comma = true;
    }
    fprintf(f, "],\"names\":[");
    for (int i = 0; i < A.vis_n && i < 300; i++) { if (i) fputc(',', f); json_text(f, app_item_name(i)); }
    fprintf(f, "],\"file_icons\":%d,\"icon_wakes\":%u,\"details_rows\":[", A.show_app_icons, test_icon_wakes);
    if (A.view == VIEW_LIST) for (int i = A.first_row; i < A.last_row && i < A.vis_n; i++) {
        if (i != A.first_row) fputc(',', f);
        fprintf(f, "%.2f", ui_list_row_y(i + 1) - ui_list_row_y(i));
    }
    fprintf(f, "],\"labels\":[");
    for (int i = 0; i < A.vis_n && i < 40; i++) {
        char ln[3][UI_NAME_BYTES];
        int n = ui_grid_label_lines(i, ln);
        if (i) fputc(',', f);
        fputc('[', f);
        for (int k = 0; k < n; k++) { if (k) fputc(',', f); json_text(f, ln[k]); }
        fputc(']', f);
    }
    fprintf(f, "],\"sizes\":[");
    for (int i = 0, k = 0; i < A.vis_n && k < 300; i++) {   /* [name, 0 none / 1 value / 2 measuring, text] of each folder */
        char sz[64] = "";
        if (!(app_item(i)->flags & FS_DIR)) continue;
        int sk = sizes_cell(app_item(i), app_item_name(i), sz, sizeof sz);
        if (k++) fputc(',', f);
        fputc('[', f); json_text(f, app_item_name(i)); fprintf(f, ",%d,", sk); json_text(f, sz); fputc(']', f);
    }
    fprintf(f, "],\"fsz_open\":%d,\"sel_pending\":%d,\"pill\":", sizes_open(), A.sel_pending); json_text(f, ui_pill_text());
    fprintf(f, ",\"content_w\":%.2f,\"cell_h\":%.2f,\"probe\":%d,\"band\":%d,\"zv\":%.4f,\"icon_px\":%.2f,\"zoom\":%d,\"icon\":%d,\"column_rows\":%d,\"sort_key\":%d,\"sort_desc\":%d,\"view_own\":%d,\"view_diff_default\":%d,\"slider\":[%.2f,%.2f,%.2f,%.2f],\"query\":",
            A.content_w, A.cell_h, A.probe_idx, ui_band_dragging(), A.zv, app_icon_size(), (int)(A.zv + 0.5f), A.last_icon, A.column_rows,
            A.sort_key, A.sort_desc ? 1 : 0, A.view_own ? 1 : 0, A.view_diff_default ? 1 : 0,
            A.zoom_rect.x, A.zoom_rect.y, A.zoom_rect.w, A.zoom_rect.h); json_text(f, A.search);
    ui_update_snapshot(f);
    ui_crash_snapshot(f);
    ui_toast_snapshot(f);
    fsearch_chip_snapshot(f);
    fprintf(f, ",\"type_w\":%.1f", A.view == VIEW_LIST ? ui_list_column_width(3) : 0.0f);   /* the Type column of the folder list */
    cmp_snapshot(f);
    fprintf(f, ",\"documents\":"); json_text(f, A.places[2]);
    fprintf(f, ",\"place\":%d,\"drive\":", app_at_place(2));
    json_text(f, A.drive_n ? A.drives[0].root : "");
    act_test_snapshot(f);
    fprintf(f, ",\"delete_title\":"); json_text(f, ui_delete_prompt_title(A.ui));
    ui_ghost_snapshot(f);
    ui_what_snapshot(f);
    dnd_snapshot(f);
    act_jobs_snapshot(f);
    ui_sidebar_snapshot(f);
    fprintf(f, ",\"sidebar_px\":%.2f,\"sidebar_w\":%d,\"docked\":%d", A.sidebar_px, A.sidebar_w, A.sidebar_docked);
    ui_sidebar_rows_snapshot(f);
    ui_popup_snapshot(f);
    ui_default_fm_snapshot(f);
    ui_view_mode_snapshot(f);
    ui_tree_snapshot(f);
    ui_growth_snapshot(f);
    menu_snapshot(f);
    chrome_snapshot(f);
    fprintf(f, ",\"minimizations\":%u", test_minimizations);
    fprintf(f, "}"); fclose(f);
    DeleteFileA(request);
}

static void window_frame(cui_ctx *ui, void *user) {
    /* A minimized window has no layout and should keep its pre-minimize geometry. */
    cui_vec2 viewport = cui_viewport_size(ui);
    if (viewport.x <= 0 || viewport.y <= 0) return;
    static int frames;
    A.frame_no++;
    LARGE_INTEGER t0, t1, hz;
    QueryPerformanceCounter(&t0);
    float zv_before = A.zv;
    frame();
    delete_focus_moved = false;
    cmp_frame_end();
    bool overlay_motion = ui_motion_finish_frame(ui);
    QueryPerformanceCounter(&t1);
    cui_end_frame(ui);
    ui_motion_post_frame(ui);
    QueryPerformanceFrequency(&hz);
    if (A.frame_log) {   /* test mode: one line per drawn frame, so checks can see motion and idleness */
        if (overlay_motion && test_first_click) {
            /* The next input pass must use this frame's settled hits, even if the driver is descheduled. */
            PostMessageW(A.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, test_first_click);
            PostMessageW(A.hwnd, WM_LBUTTONUP, 0, test_first_click);
            fprintf((FILE *)A.frame_log, "I %u\n", A.frame_no);
            test_first_click = 0;
        }
        if (overlay_motion) ui_motion_frame_log(ui, A.frame_log, A.frame_no);
        fprintf((FILE *)A.frame_log, "%.4f %u %.4f %.2f %d %d %d %.2f %.2f %.3f\n", cui_time(A.ui), A.frame_no, A.zv, app_icon_size(), A.cols, app_zoom_busy() || ui_grid_gliding() || (!A.sidebar_docked && !A.sidebar_gone),
                A.probe_idx, A.probe_x, A.probe_y, (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)hz.QuadPart);
        fflush((FILE *)A.frame_log);
        sidebar_frame_log();
        static int strip_n;
        char dir[FS_PATH_MAX];   /* test mode: pictures of the frames of a glide or a size drag, for a frame strip */
        static int skipped;   /* DFM_TEST_STRIP_EVERY=n: keep every nth moving frame, so 14 pictures span a slowed motion */
        char every[16];
        int step = GetEnvironmentVariableA("DFM_TEST_STRIP_EVERY", every, sizeof every) ? atoi(every) : 1;
        if (strip_n < 14 && GetEnvironmentVariableA("DFM_TEST_STRIP", dir, sizeof dir) && (overlay_motion || ui_grid_gliding() || A.zv != zv_before || (!A.sidebar_docked && !A.sidebar_gone))) {
            bool raw = GetEnvironmentVariableA("DFM_TEST_STRIP_RAW", NULL, 0) != 0;
            static double next_raw_frame;
            char file[FS_PATH_MAX + 32];
            snprintf(file, sizeof file, "%s\\arm", dir);   /* pictures start once the test creates this file */
            if ((!raw || cui_time(ui) >= next_raw_frame) && GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES && skipped++ % (step < 1 ? 1 : step) == 0) {
                snprintf(file, sizeof file, "%s\\strip-%02d.%s", dir, strip_n, raw ? "rgba" : "png");
                if (ui_window_screenshot(g_app, file, raw)) {
                    if (raw) next_raw_frame = cui_time(ui) + 0.012;  /* Spread the capture budget across fast frames. */
                    fprintf(A.frame_log, "P %u %d\n", A.frame_no, strip_n++);
                    fflush(A.frame_log);
                }
            }
        }
    }
    if (test_mode && ++frames > 3) test_snapshot(user);
}

/* Screenshot of an action: the same real events a person would cause, at set frames. */
static void shot_action(const options *o, int k) {
    if (!o->act) return;
    float x = A.first_rect.x + 16, y = A.first_rect.y + 40;
    if (A.cursor >= 0 && A.cols > 0) {
        int col = A.cursor % A.cols;
        x += (col + 0.5f) * (A.first_rect.w - 32) / A.cols;
        y += (float)((A.cursor / A.cols) - A.first_row) * A.first_rect.h;
    }
    if (o->act == 2) { x = A.first_rect.x + A.first_rect.w - 60; y = A.first_rect.y + A.first_rect.h * 3 + 30; }
    if (o->act == 5) { x = 500; y = 46 + 36 + 36 + 18; }
    if (o->act == 6) { x = 500; y = 600; }
    HWND w = (HWND)A.hwnd;
    float scale = (float)GetDpiForWindow(w) / 96.0f;
    LPARAM at = (LPARAM)((int)(x * scale) | ((int)(y * scale) << 16));
    if (o->act <= 2 || o->act >= 5) {
        if (k == 3) SendMessageW(w, WM_MOUSEMOVE, 0, at);
        if (k == 6) SendMessageW(w, WM_RBUTTONDOWN, MK_RBUTTON, at);
        if (k == 7) SendMessageW(w, WM_RBUTTONUP, 0, at);
    }
    if (o->act == 3 && k == 3) act_rename();
    if (o->act == 4 && k == 3) act_new_folder();
}

static void default_fm_print(DWORD stream, const char *message) {
    HANDLE out = GetStdHandle(stream);
    if (!out || out == INVALID_HANDLE_VALUE) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        out = GetStdHandle(stream);
    }
    DWORD written;
    WriteFile(out, message, (DWORD)strlen(message), &written, NULL);
}

static int default_fm_error(const char *message) {
    default_fm_print(STD_ERROR_HANDLE, message);
    return 1;
}

int main(void) {
    options o;
    dfm_request rq;
    int rrc;
    if (shellmenu_helper_main(&rrc)) return rrc;
    if (resident_main(&rrc)) return rrc;                              /* the Win+E process: no window, no CUI */
    if (defaultfm_cleanup_main(&rrc)) return rrc;                     /* RunOnce after a turn-off: delete the launcher, no window */
    memset(&rq, 0, sizeof rq);
    if (defaultfm_is_launcher()) return defaultfm_launcher_main();   /* the registered command: no window, no CUI */
    memset(&o, 0, sizeof o);
    parse_args(&o);
    test_base_u8 = o.test_state;
    if (o.test_state[0]) fs_u8_to_w(o.test_state, test_base, FS_PATH_MAX);
    defaultfm_test_mode(test_base);
    if (o.test_state[0] && o.update_ready[0] && getenv("DFM_TEST_UPDATE_CRASH")) return 5;
    if (o.default_fm_cli) {
        if (!strcmp(o.default_fm, "on")) {
            wchar_t extra[FS_PATH_MAX + 32] = L"";
            if (test_base[0]) _snwprintf_s(extra, FS_PATH_MAX + 32, _TRUNCATE, L"--test-state \"%s\"", test_base);
            return defaultfm_enable(extra) ? 0 : default_fm_error("Could not enable Dio as the default file manager.\r\n");
        }
        if (!strcmp(o.default_fm, "off")) {
            return defaultfm_disable() ? 0 : default_fm_error("Could not restore all file manager settings. Run --default-fm off again.\r\n");
        }
        if (!strcmp(o.default_fm, "status")) return defaultfm_enabled() ? 0 : 10;
        if (!strcmp(o.default_fm, "reset-wine")) {
            switch (defaultfm_reset_wine()) {
            case DFM_RESET_OK:
                default_fm_print(STD_OUTPUT_HANDLE, "Win+E was reset. Sign out and back in for the change to take effect.\r\n");
                return 0;
            case DFM_RESET_ENABLED:
                return default_fm_error("Turn off Use as Default File Manager (or run --default-fm off) first.\r\n");
            case DFM_RESET_RESIDENT:
                return default_fm_error("Dio still holds Win+E for this session. Sign out and back in, then run --default-fm reset-wine again.\r\n");
            default:
                return default_fm_error("Could not reset the Win+E setting.\r\n");
            }
        }
        default_fm_print(STD_ERROR_HANDLE, "Usage: dio-file-manager.exe --default-fm on|off|status|reset-wine\r\n");
        return 2;
    }
    if (o.take_window) {           /* an Explorer window opened on a folder: open the same place here, or leave it */
        if (!defaultfm_take_window((HWND)(ULONG_PTR)o.take_window, &rq)) return 0;
        snprintf(o.path, sizeof o.path, "%s", rq.path);
        defaultfm_arrival(&rq);
    } else if (!o.path[0] && o.req_n) {   /* started in Explorer's place: open the same place, or hand it to the real Explorer */
        defaultfm_request(o.req, o.req_n, &rq);
        if (rq.kind == REQ_FALLBACK) return defaultfm_fallback(o.req, o.req_n) ? 0 : 4;
        if (rq.kind == REQ_FOLDER) snprintf(o.path, sizeof o.path, "%s", rq.path);
        if (rq.kind == REQ_PLACE) o.loc = rq.loc;
        defaultfm_arrival(&rq);
    } else if (!o.path[0] && test_base[0]) { memset(&rq, 0, sizeof rq); rq.kind = REQ_HOME; defaultfm_arrival(&rq); }
    if (!update_enter(o.update_ready)) return 4;
    crash_init(o.update_ready[0] ? CRASH_MODE_UPDATE_SUCCESSOR : o.shot[0] ? CRASH_MODE_SHOT : CRASH_MODE_GUI, test_base);
    if (o.update_ready[0]) crash_test_trigger("startup");
    OleInitialize(NULL);   /* the window drags files out and takes drops: OLE, which starts the COM apartment too */
    bool shot = o.shot[0] != 0;
    g_app = cui_app_create(&(cui_app_desc){ .title = "Dio File Manager", .width = o.w, .height = o.h, .min_width = 360, .min_height = 280,
                                            .hidden = true, .continuous = shot });   /* pace input redraws at the display's refresh rate */
    if (!g_app) return 1;
    test_mode = o.test_state[0] != 0;
    shellmenu_test_mode(test_mode);
    if (test_mode) {   /* checks never start another app on the owner's desktop; they read what would open */
        static char opened[FS_PATH_MAX + 16];
        snprintf(opened, sizeof opened, "%s.opened", o.test_state);
        shell_test_log(opened);
        clip_test_handshake(getenv("DFM_TEST_CLIP_HANDSHAKE"));
        recent_test_source(getenv("DFM_TEST_RECENT"));
        agent_test_hooks(getenv("DFM_TEST_AGENT"), getenv("DFM_TEST_NO_AGENTS") != NULL);
        if (getenv("DFM_TEST_AGENT_TIMEOUT_MS")) agent_test_timeout((unsigned)atoi(getenv("DFM_TEST_AGENT_TIMEOUT_MS")));
        fs_test_drives(getenv("DFM_TEST_DRIVES"), getenv("DFM_TEST_EJECT_LOG"));
        if (getenv("DFM_TEST_LIST_DELAY_MS")) fs_test_list_delay((unsigned)atoi(getenv("DFM_TEST_LIST_DELAY_MS")));
    }
    HWND hwnd = (HWND)cui_app_native_window(g_app);
    test_window_proc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)test_input_proc);
    memset(&A, 0, sizeof A);
    A.ui = cui_app_ui(g_app);
    ui_motion_init(A.ui);
    A.hwnd = cui_app_native_window(g_app);
    file_icons_message = RegisterWindowMessageW(file_icons_message_name);
    if (file_icons_message) SetPropW(hwnd, file_icons_message_name, (HANDLE)1);
    const SHChangeNotifyEntry changes = { NULL, TRUE };
    assoc_notify = SHChangeNotifyRegister(hwnd, SHCNRF_ShellLevel, SHCNE_ASSOCCHANGED, WM_DFM_ASSOC_CHANGED, 1, &changes);
    ui_file_icons_set_notify(icons_notify, A.hwnd);
    dnd_init(A.hwnd, test_mode);
    fsz_start(sizes_notify);
    if (test_mode) {   /* a check never walks the owner's drives: only the folders it names */
        const char *gr = getenv("DFM_TEST_GROWTH_ROOTS");
        if (gr || !getenv("DFM_TEST_GROWTH_REAL_DRIVES")) growth_test_roots(gr ? gr : "");
        ui_growth_test_log(getenv("DFM_TEST_GROWTH_PAINT_LOG"));
        if (getenv("DFM_TEST_GROWTH_DELAY_MS")) growth_test_delay((unsigned)atoi(getenv("DFM_TEST_GROWTH_DELAY_MS")));
    }
    growth_start(sizes_notify, fs_drives);
    watch_init(A.hwnd, watch_notify);
    fresh_start(A.hwnd, watch_notify);
    if (test_mode && getenv("DFM_TEST_FSZ_DELAY_MS")) fsz_test_delay((unsigned)atoi(getenv("DFM_TEST_FSZ_DELAY_MS")));
    ui_text_clipboard(A.ui);
    chrome_init(hwnd, o.w, o.h, 360, 280);
    if (o.inactive) chrome_set_active(false);
    app_load_view();
    A.show_app_icons = fv_file_icons_enabled();
    if (o.view >= 0) app_cli_view(o.view);
    if (o.zoomv >= 0) app_cli_zoomv(o.zoomv);
    if (o.tree) app_set_tree(true);
    A.cursor = A.anchor = -1; A.hover = -1; A.last_click_idx = -1;
    views_refresh_trash_count(hwnd);
    starred_load();
    sidebar_load();
    for (int i = 0; i < 7; i++) fs_known(i, A.places[i], sizeof A.places[i]);
    A.drive_n = fs_drives(A.drives, 26);
    theme_load_fonts(A.ui);
    app_set_theme(o.theme);
    const char *start = o.path[0] ? o.path : A.places[0];
    if (!start[0] || !fs_is_dir(start)) start = A.drive_n ? A.drives[0].root : "C:\\";
    if (rq.kind == REQ_FOLDER && rq.select[0]) act_reselect(rq.select);   /* "show in folder": open the folder, select the file */
    if (!o.update_ready[0]) defaultfm_sync();
    update_start(hwnd, shot, test_mode, o.update_ready);
    if (!shot && !o.update_ready[0]) ui_crash_arm();
    app_navigate(start);
    if (o.loc) { char e[3] = { '@', (char)('0' + o.loc), 0 }; app_navigate(e); }
    if (o.view >= 0 || o.zoomv >= 0) app_apply_cli_view();
    if (test_mode) {
        static char flog[FS_PATH_MAX + 16];
        snprintf(flog, sizeof flog, "%s.frames", o.test_state);
        A.frame_log = fopen(flog, "w");
        snprintf(flog, sizeof flog, "%s.sidebar", o.test_state);
        sb_log = fopen(flog, "w");
    }
    ui_window_callback(g_app, window_frame, o.test_state);
    if (!shot) { ShowWindow(hwnd, SW_SHOWDEFAULT); UpdateWindow(hwnd); if (o.take_window) bring_front(hwnd); }

    int frames = 0, rc = 0, ready = 0, ready_search = 0;
    bool searched = false;
    while (cui_app_frame(g_app)) {
        window_frame(A.ui, o.test_state);
        frames++;
        if (frames == 4) { crash_test_trigger("ui"); crash_test_trigger("worker"); }
        if (frames >= 3 && (A.list_seen || A.loc == LOC_OTHER)) update_first_frame();
        if (shot && frames > 45 && sizes_settled() && ((A.list && fs_list_state(A.list) != FS_LOADING && A.list_seen) || A.loc == LOC_OTHER)) {
            if (o.select[0] && A.sel_n == 0)
                for (int i = 0; i < A.vis_n; i++)
                    if (!strcmp(app_item_name(i), o.select)) { app_select_only(i); app_count_selection(); break; }
            if (o.search[0] && !searched) {   /* the same entry point as Ctrl+F and typing */
                searched = true;
                snprintf(A.search, sizeof A.search, "%s", o.search);
                A.search_open = true;
                fsearch_changed();
            }
            bool search_ok = !o.search[0] || (searched && A.searching && !fsearch_running() && A.vis_n >= 0 && frames > ready_search + 60);
            if (searched && !ready_search) ready_search = frames;
            if (search_ok && (!o.select[0] || A.sel_n > 0)) {
                if (!ready) ready = frames;
                int k = frames - ready;
                shot_action(&o, k);
                if (k >= (o.act ? 40 : 3)) { rc = ui_window_screenshot(g_app, o.shot, false) ? 0 : 2; break; }
            }
        }
        if (shot && frames > 600) { rc = 3; break; }
    }
    update_stop();
    defaultfm_quiesce();
    growth_stop();
    fsz_stop();
    dnd_shutdown();
    act_shutdown();
    ui_sidebar_shutdown();
    ui_file_icons_shutdown();
    app_flush_view();
    cui_app_destroy(g_app);
    return rc;
}
