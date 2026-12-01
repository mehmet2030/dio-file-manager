/* Continuous view scale, shortcuts, glides and per-folder view/sort state (backed by folderview.c). */
#include <windows.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "ui.h"
#include "folderview.h"

static int stop_of(float v) {
    if (v < 0.5f) return Z_DETAILS;
    if (v < 1.5f) return Z_LIST;
    if (v < 2.5f) return Z_SMALL;
    int s = (int)(v + 0.5f);
    return s > Z_EXTRA ? Z_EXTRA : s;
}

/* Icon edge: 32, 64, 96 and 144 px at the four icon stops, linear between them. */
float app_icon_size(void) {
    static const float px[4] = { 32, 64, 96, 144 };
    if (A.zv < 1.5f) return 16;
    float v = A.zv < Z_SMALL ? (float)Z_SMALL : A.zv > Z_EXTRA ? (float)Z_EXTRA : A.zv;
    int i = (int)(v - Z_SMALL);
    if (i >= 3) return px[3];
    return px[i] + (px[i + 1] - px[i]) * (v - (float)(Z_SMALL + i));
}

bool app_animations(void) {
    char t[16];
    if (A.frame_log && GetEnvironmentVariableA("DFM_TEST_ANIMATIONS", t, sizeof t) && !strcmp(t, "off")) return false;
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return true;
    return on != FALSE;
}

/* Just Made shows its columns (the folder, where it is, how many files) whatever the saved zoom is; A.zv is not touched and comes
 * back on leaving. Applied after every change of A.zoom: a zoom key, the glide's steps and the menu all end in set_value or the tick. */
static bool fresh_forced;
static void force_fresh(void) {
    if (A.loc == LOC_FRESH) { A.zoom = Z_DETAILS; A.view = VIEW_LIST; fresh_forced = true; }
    else if (fresh_forced) { fresh_forced = false; A.zoom = stop_of(A.zv); A.view = A.zoom == Z_DETAILS ? VIEW_LIST : VIEW_GRID; }
}

static struct { bool on; float from, to; double t0; } glide;
#define GLIDE_S 0.15
#define FADE_S 0.12

static void refresh_flags(const char *loc_key) {
    if (!loc_key) { A.view_own = false; A.view_diff_default = false; return; }
    fv_resolved r = fv_resolve(loc_key);
    fv_state def = fv_defaults();
    float zv = glide.on ? glide.to : A.zv;
    bool date_virtual = (loc_key[0] == '@' && (loc_key[1] == '1' || loc_key[1] == '3') && loc_key[2] == 0);
    bool vdiff = fabsf(zv - def.zv) >= 0.005f;
    bool sdiff = !date_virtual && (A.sort_key != def.sort_key || A.sort_desc != def.sort_desc);
    A.view_own = r.own_view || r.own_sort;
    A.view_diff_default = vdiff || sdiff;
}

static void set_value(float v, bool persist) {
    if (v < 0) v = 0;
    if (v > Z_COUNT - 1) v = Z_COUNT - 1;
    if (fabsf(v - A.zv) < 0.0005f) return;
    int old_stop = A.zoom, stop = stop_of(v);
    A.zv = v;
    A.zoom = stop;
    if (v >= 1.5f) A.last_icon_v = v < Z_SMALL ? (float)Z_SMALL : v;
    if (stop >= Z_SMALL) A.last_icon = stop;
    A.size_t = cui_time(A.ui);
    A.thumb_settled = false;
    if (stop != old_stop) {
        if (app_animations() && (old_stop == Z_SMALL) != (stop == Z_SMALL) && old_stop >= Z_SMALL && stop >= Z_SMALL) A.fade_t = A.size_t;   /* compact rows to tiles: one fade */
        bool list_kind = old_stop == Z_LIST || stop == Z_LIST;
        bool details_kind = old_stop == Z_DETAILS || stop == Z_DETAILS;
        A.view = stop == Z_DETAILS ? VIEW_LIST : VIEW_GRID;
        if (list_kind || details_kind) {   /* a different kind of view: Details, List or icons */
            ui_band_cancel();
            A.reset_scroll = true;
            A.last_click_idx = -1;
            if (app_animations()) A.fade_t = A.size_t;
        }
    }
    force_fresh();
    if (persist) {
        const char *key = app_loc_key();
        if (key) {
            fv_set_view(key, A.zv, A.last_icon_v);
            refresh_flags(key);
        }
    }
}

bool app_zoom_busy(void) { return glide.on; }

double app_glide_seconds(void) {
    char t[16];
    if (A.frame_log && GetEnvironmentVariableA("DFM_TEST_GLIDE_MS", t, sizeof t)) {
        int ms = atoi(t);
        if (ms >= 50 && ms <= 5000) return ms / 1000.0;
    }
    return GLIDE_S;
}

float app_view_fade(void) {
    if (A.fade_t <= 0) return 1;
    double t = (cui_time(A.ui) - A.fade_t) / FADE_S;
    if (t >= 1) { A.fade_t = 0; return 1; }
    cui_request_redraw(A.ui);
    return 0.15f + 0.85f * (float)t;
}

void app_set_zoomv(float v, bool animate) {
    if (v < 0) v = 0;
    if (v > Z_COUNT - 1) v = Z_COUNT - 1;
    ui_crash_note(CR_VIEW_CFG, (uint16_t)(v * 100), (uint16_t)animate);
    if (animate && app_animations()) {
        if (fabsf(v - A.zv) < 0.0005f && !glide.on) return;
        glide.on = true; glide.from = A.zv; glide.to = v; glide.t0 = cui_time(A.ui);
        /* Persist the target stop now so navigating away mid-glide never saves an intermediate value. */
        const char *key = app_loc_key();
        if (key) {
            float target_icon = v >= 1.5f ? (v < Z_SMALL ? (float)Z_SMALL : v) : A.last_icon_v;
            fv_set_view(key, v, target_icon);
            refresh_flags(key);
        }
        cui_request_redraw(A.ui);
        return;
    }
    glide.on = false;
    set_value(v, true);
}

static void glide_step(void) {
    if (!glide.on) return;
    double t = (cui_time(A.ui) - glide.t0) / app_glide_seconds();
    if (t >= 1) { glide.on = false; set_value(glide.to, false); return; }
    float e = 1.0f - (float)((1 - t) * (1 - t) * (1 - t));
    set_value(glide.from + (glide.to - glide.from) * e, false);
    cui_request_redraw(A.ui);
}

void ui_zoom_tick(void) {
    glide_step();
    force_fresh();
}

static void apply_state_quiet(fv_state s) {
    glide.on = false;
    A.zv = s.zv;
    A.last_icon_v = s.last_icon_v;
    A.zoom = stop_of(A.zv);
    A.last_icon = stop_of(A.last_icon_v);
    A.view = A.zoom == Z_DETAILS ? VIEW_LIST : VIEW_GRID;
    A.sort_key = s.sort_key;
    A.sort_desc = s.sort_desc;
    A.thumb_settled = true;
    A.fade_t = 0;
    force_fresh();
}

void app_load_view(void) {
    A.sidebar_w = SIDEBAR_W_DEFAULT;
    fv_load(&A.sidebar_w);
    apply_state_quiet(fv_defaults());
}

void app_flush_view(void) { fv_flush(); }

void app_set_sidebar_w(int w) {
    if (w < SIDEBAR_W_MIN) w = SIDEBAR_W_MIN;
    if (w > SIDEBAR_W_MAX) w = SIDEBAR_W_MAX;
    if (w == A.sidebar_w) return;
    A.sidebar_w = w;
    fv_set_sidebar_w(w);
}

void app_apply_folder_view(const char *loc_key) {
    if (!loc_key) {
        A.view_own = false;
        A.view_diff_default = false;
        force_fresh();
        return;
    }
    fv_resolved r = fv_resolve(loc_key);
    apply_state_quiet(r.state);
    A.view_own = r.own_view || r.own_sort;
    A.view_diff_default = r.diff_default;
}

void app_apply_cli_view(void) {
    fv_state s = fv_defaults();
    s.sort_key = A.sort_key;
    s.sort_desc = A.sort_desc;
    apply_state_quiet(s);
    refresh_flags(app_loc_key());
}

void app_cli_view(int view) {
    fv_state def = fv_defaults();
    float zv = view == VIEW_LIST ? 0.0f : def.last_icon_v;
    fv_override_default(zv, def.last_icon_v);
    app_apply_cli_view();
}

void app_cli_zoomv(float v) {
    if (v < 0) v = 0;
    if (v > Z_COUNT - 1) v = Z_COUNT - 1;
    fv_state def = fv_defaults();
    float icon = v >= 1.5f ? (v < Z_SMALL ? (float)Z_SMALL : v) : def.last_icon_v;
    fv_override_default(v, icon);
    app_apply_cli_view();
}

void app_set_sort(int key, bool desc) {
    if (key < FS_SORT_NAME || key > FS_SORT_TYPE) return;
    A.sort_key = key;
    A.sort_desc = desc;
    const char *loc = app_loc_key();
    if (loc) {
        fv_set_sort(loc, key, desc);
        refresh_flags(loc);
    }
    app_resort();
}

void app_set_view_as_default(void) {
    const char *loc = app_loc_key();
    if (!loc) return;
    float zv = glide.on ? glide.to : A.zv;
    float iv = zv >= 1.5f ? (zv < Z_SMALL ? (float)Z_SMALL : zv) : A.last_icon_v;
    fv_state cur = { zv, iv, A.sort_key, A.sort_desc };
    fv_set_as_default(loc, cur);
    refresh_flags(loc);
    cui_toast(A.ui, "Default view updated");
}

void app_reset_folder_view(void) {
    const char *loc = app_loc_key();
    if (!loc) return;
    int old_sort = A.sort_key;
    bool old_desc = A.sort_desc;
    fv_resolved r = fv_reset(loc);
    glide.on = false;
    A.last_icon_v = r.state.last_icon_v;
    A.last_icon = stop_of(A.last_icon_v);
    set_value(r.state.zv, false);
    A.view_own = r.own_view || r.own_sort;
    A.view_diff_default = r.diff_default;
    if (r.state.sort_key != old_sort || r.state.sort_desc != old_desc) {
        A.sort_key = r.state.sort_key;
        A.sort_desc = r.state.sort_desc;
        app_resort();
    }
}

void app_set_zoom(int stop) {
    if (stop < 0) stop = 0;
    if (stop >= Z_COUNT) stop = Z_COUNT - 1;
    app_set_zoomv((float)stop, false);
}

void app_set_view(int view) {
    app_set_tree(false);   /* choosing the grid or the list leaves the disk tree */
    app_set_zoomv(view == VIEW_LIST ? 0.0f : A.last_icon_v, false);
}

/* One step: the next stop in that direction (a whole step from a stop, the nearest stop between two). */
static float next_stop(float v, int dir) {
    float r = roundf(v);
    if (fabsf(v - r) < 0.02f) return r + (float)dir;
    return dir > 0 ? ceilf(v) : floorf(v);
}

void ui_zoom_keys(void) {
    cui_ctx *ui = A.ui;
    if (fv_take_save_error()) cui_toast(ui, "Could not save the view", .tone = CUI_TONE_WARNING);
    static float wheel;
    float dy = app_zoom_wheel();
    if (cui_wants_keyboard(ui) || act_modal_open() || ctxmenu_is_open(ui) || ui_view_options_open() ||
        A.loc == LOC_FRESH || A.loc == LOC_OTHER) { wheel = 0; return; }
    if (cui_key_mods(ui) & CUI_MOD_CTRL) {
        if (cui_key_pressed(ui, CUI_KEY_EQUAL)) app_set_zoomv(next_stop(glide.on ? glide.to : A.zv, 1), true);
        if (cui_key_pressed(ui, CUI_KEY_MINUS)) app_set_zoomv(next_stop(glide.on ? glide.to : A.zv, -1), true);
        if (cui_key_pressed(ui, CUI_KEY_0)) app_set_zoomv((float)Z_MEDIUM, true);
    }
    wheel += dy;
    while (wheel >= 1) { app_set_zoomv(next_stop(glide.on ? glide.to : A.zv, 1), true); wheel--; }
    while (wheel <= -1) { app_set_zoomv(next_stop(glide.on ? glide.to : A.zv, -1), true); wheel++; }
}
