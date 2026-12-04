/* The context menu at the pointer, with a width of its own. CUI's cui_context_menu_begin takes the width of the
 * element it opens on, so in the list view and in an empty folder it spanned the whole view. This is the same
 * popup, opened at the pointer with no anchor element, so it is as narrow as the menu in the grid view.
 * The custom cascade uses the pinned CUI popup and input internals. */
#include <cui_internal.h>
#include <platform/cui_platform.h>
#include <limits.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "ui.h"
#include "ui_motion.h"
#include "clip.h"
#include "dlgtext.h"

enum { CASCADE_MAX = 5, CASCADE_ROWS = 128 };
typedef struct cascade_row {
    cui_id id;
    cui_rect rect;
    char label[768], shortcut[128];
    const char *icon;
    cui_texture texture;
    unsigned flags;
    bool submenu, icon_gutter;
} cascade_row;
typedef struct cascade_level {
    cui_id id, parent_row;
    int parent_index, count, highlight, hovered, dir;
    bool keyboard, first, pointer_ready, icons;
    double hover_since, grace;
    cui_vec2 apex, opened_mouse;
    cui_rect rect, view;
    cascade_row rows[CASCADE_ROWS];
} cascade_level;
static cascade_level cascade[CASCADE_MAX + 1];
static int cascade_depth = -1, key_depth;
static bool cascade_enter, cascade_right;
static uint32_t shell_session;
static uint32_t menu_session, row_command;
typedef struct shell_level { uint32_t token; sm_result *result; cui_texture textures[SM_ROWS]; unsigned tries, depth; double requested; } shell_level;
static shell_level shell_levels[CASCADE_MAX + 1];
static void shell_free_level(shell_level *l);

static cui_id cascade_id(int d) { return 0xDFC50000u + (cui_id)d; }
static cui_id cascade_scroll(int d) { return 0xDFC51000u + (cui_id)d; }
static void cascade_close(cui_ctx *ui, int d) {
    for (int i = d; i <= CASCADE_MAX; i++) {
        cui_popup *p = cui__popup_get(ui, cascade_id(i), false);
        if (p) { if (p->open || p->s.x > 0) cui_request_redraw(ui); p->open = false; p->s.x = p->s.v = 0; }
    }
    /* More Options adds a popup depth without adding a shell result slot. */
    for (int i = 1; i <= CASCADE_MAX; i++)
        if (shell_levels[i].depth >= (unsigned)d && !shell_levels[i].result) shell_free_level(shell_levels + i);
}
static int cascade_deepest(cui_ctx *ui) {
    int d = 0;
    for (int i = 1; i <= CASCADE_MAX; i++) { cui_popup *p = cui__popup_get(ui, cascade_id(i), false); if (!p || !p->open) break; d = i; }
    return d;
}
static int cascade_next(cascade_level *l, int from, int dir) {
    for (int i = 0; i < l->count; i++) { from = (from + dir + l->count) % l->count; if (!(l->rows[from].flags & (SM_DISABLED | SM_SEPARATOR))) return from; }
    return -1;
}
static void cascade_keys(cui_ctx *ui) {
    key_depth = cascade_deepest(ui);
    cascade_level *l = cascade + key_depth;
    if (ui->kpressed[CUI_KEY_ESCAPE] || (key_depth && ui->kpressed[CUI_KEY_LEFT])) {
        if (key_depth) { cascade_close(ui, key_depth); cascade_level *p = l - 1; p->highlight = l->parent_index; p->keyboard = true; }
        else cui__close_all_popups(ui);
        ui->kpressed[CUI_KEY_ESCAPE] = ui->kpressed[CUI_KEY_LEFT] = 0;
        cascade_enter = cascade_right = false; return;
    }
    if (ui->kpressed[CUI_KEY_DOWN] || ui->kpressed[CUI_KEY_UP]) {
        int dir = ui->kpressed[CUI_KEY_DOWN] ? 1 : -1;
        int from = l->highlight < 0 && dir < 0 ? 0 : l->highlight;
        l->highlight = cascade_next(l, from, dir); l->keyboard = true;
        ui->kpressed[CUI_KEY_DOWN] = ui->kpressed[CUI_KEY_UP] = 0;
    }
    cascade_enter = ui->kpressed[CUI_KEY_ENTER] || ui->kpressed[CUI_KEY_SPACE];
    cascade_right = ui->kpressed[CUI_KEY_RIGHT];
    ui->kpressed[CUI_KEY_ENTER] = ui->kpressed[CUI_KEY_SPACE] = ui->kpressed[CUI_KEY_RIGHT] = 0;
}
static bool cascade_begin(cui_ctx *ui, int d, cui_id id) {
    cui_popup *p = cui__popup_get(ui, id, false);
    if (!p || !p->open) return false;
    bool escape = ui->kpressed[CUI_KEY_ESCAPE]; ui->kpressed[CUI_KEY_ESCAPE] = 0;
    bool shown = ui_motion_popup_begin(ui, id, 0, CUI_PLACE_RIGHT_START, CUI_MIN(280, ui->vw - 24), 6, 0, false,
        d ? UI_MOTION_CASCADE_S : UI_MOTION_CTX_S, d ? -UI_MOTION_CASCADE_DX * cascade[d].dir : 0,
        d ? 0 : UI_MOTION_POP_DY, d ? UI_MOTION_CASCADE_A0 : UI_MOTION_PANEL_A0);
    ui->kpressed[CUI_KEY_ESCAPE] = escape;
    if (!shown) return false;
    cascade_depth = d;
    cascade_level *l = cascade + d;
    l->id = id; l->count = 0; l->icons = true; l->rect = cui_get_rect(ui, id);
    ui->nodes[cui__current(ui)].max_h = CUI_MIN(420, ui->vh - 16);
    cui_box box = {.width = CUI_FILL, .height = CUI_FIT};
    int scroll = cui__scroll_begin_ex(ui, cascade_scroll(d), &box, false);
    ui->nodes[scroll].max_h = CUI_MIN(408, ui->vh - 28); l->view = cui_get_rect(ui, cascade_scroll(d));
    return true;
}
static bool in_triangle(cui_vec2 p, cui_vec2 a, cui_vec2 b, cui_vec2 c) {
    float u = (p.x-b.x)*(a.y-b.y)-(a.x-b.x)*(p.y-b.y);
    float v = (p.x-c.x)*(b.y-c.y)-(b.x-c.x)*(p.y-c.y);
    float w = (p.x-a.x)*(c.y-a.y)-(c.x-a.x)*(p.y-a.y);
    return (u >= 0 && v >= 0 && w >= 0) || (u <= 0 && v <= 0 && w <= 0);
}
static bool cascade_grace(cui_ctx *ui, int d) {
    if (d >= CASCADE_MAX) return false;
    cui_popup *child = cui__popup_get(ui, cascade_id(d + 1), false);
    cascade_level *l = cascade + d;
    if (!child || !child->open || ui->time > l->grace) return false;
    cui_rect r = cui_get_rect(ui, child->id);
    float edge = r.x > l->apex.x ? r.x : r.x + r.w;
    return in_triangle((cui_vec2){ui->mx, ui->my}, l->apex, (cui_vec2){edge, r.y - 8}, (cui_vec2){edge, r.y + r.h + 8});
}
static void paint_cascade_row(cui_ctx *ui, cui_node *n, void *data) {
    cascade_row *r = data;
    cui_rect b = n->rect;
    cui_color fg = cui_color_of(ui, CUI_COLOR_FOREGROUND), secondary = cui_color_of(ui, CUI_COLOR_TEXT_SECONDARY);
    float x = b.x + 10, y = b.y + (b.h - 16) / 2;
    if (r->texture) cui_draw_image(ui, r->texture, (cui_rect){x,y,16,16}, (cui_rect){0,0,1,1}, CUI_CORNERS(0), ((cui_color){255,255,255,255}));
    else if (r->icon) cui_draw_icon(ui, r->icon, (cui_rect){x,y,16,16}, 16, secondary);
    if (r->icon_gutter) x += 26;
    float tail = r->submenu || (r->flags & SM_CHECKED) ? 20.0f : 0.0f;
    float size = cui__fs(ui, (float)ui->theme.text_body);
    if (r->shortcut[0]) {
        float sw = cui_measure_text(ui, CUI_FONT_BODY, 12, r->shortcut, -1).width;
        sw = CUI_MIN(sw, b.w * .35f);
        cui__draw_text_ellipsis(ui, CUI_FONT_BODY, 12, b.x + b.w - 10 - tail - sw, b.y + (b.h - 16) / 2, sw, secondary, r->shortcut, -1, false);
        tail += sw + 10;
    }
    cui_direction prev = ui->text_direction; ui->text_direction = CUI_DIRECTION_LTR;
    cui__draw_text_ellipsis(ui, (r->flags & SM_DEFAULT) ? CUI_FONT_MEDIUM : CUI_FONT_BODY, size, x, b.y + (b.h - size * 1.3f) / 2, CUI_MAX(0, b.w - (x - b.x) - tail - 10), fg, r->label, -1, false);
    ui->text_direction = prev;
    if (r->submenu) cui_draw_icon(ui, CUI_ICON_CHEVRON_RIGHT, (cui_rect){b.x+b.w-26,y,16,16}, 16, secondary);
    else if (r->flags & SM_CHECKED) cui_draw_icon(ui, (r->flags & SM_RADIO) ? CUI_ICON_CIRCLE_DOT : CUI_ICON_CHECK, (cui_rect){b.x+b.w-26,y,16,16}, 16, fg);
}
static enum ctxmenu_pick cascade_item(cui_ctx *ui, const char *label, const char *shortcut, const char *icon, cui_texture tex, unsigned flags, bool submenu) {
    cascade_level *l = cascade + cascade_depth;
    if (l->count >= CASCADE_ROWS) return CTXMENU_NONE;
    int index = l->count++;
    cascade_row *r = l->rows + index;
    uint32_t identity[] = {menu_session, shell_session, (uint32_t)cascade_depth, (uint32_t)index, row_command, l->parent_row};
    r->id = cui__hash(identity, sizeof identity, l->id); r->flags = flags; r->submenu = submenu; r->icon_gutter = l->icons;
    snprintf(r->label, sizeof r->label, "%s", label); snprintf(r->shortcut, sizeof r->shortcut, "%s", shortcut ? shortcut : ""); r->icon = icon; r->texture = tex;
    r->rect = cui_get_rect(ui, r->id);
    cui_push_disabled(ui, (flags & SM_DISABLED) != 0);
    cui_interact hit = cui__interact(ui, r->id, CUI_IF_KEEP_FOCUS); cui_pop_disabled(ui);
    if (ui->mx != l->opened_mouse.x || ui->my != l->opened_mouse.y) l->pointer_ready = true;
    if (hit.hovered && l->pointer_ready && (ui->mx != ui->pmx || ui->my != ui->pmy || !l->keyboard)) {
        if (l->hovered != index) { l->hovered = index; l->hover_since = ui->time; }
        l->keyboard = false;
        if (!cascade_grace(ui, cascade_depth)) l->highlight = index;
        if (cascade_depth < CASCADE_MAX && cascade[cascade_depth + 1].parent_index == index) { l->apex = (cui_vec2){ui->mx,ui->my}; l->grace = ui->time + .25; }
        if (!submenu && cascade_deepest(ui) > cascade_depth) {
            bool grace = cascade_grace(ui, cascade_depth);
            double delay = .12 - (ui->time - l->hover_since);
            if (grace) delay = CUI_MAX(delay, l->grace - ui->time);
            if (delay <= 0 && !grace) cascade_close(ui, cascade_depth + 1);
            else cui_request_wakeup(ui, (float)CUI_MAX(.001, delay));
        }
    }
    int node = cui__node_new(ui, r->id); cui_node *n = ui->nodes + node;
    n->w = CUI_FILL; n->h = CUI_PX(32); n->self_align = CUI_ALIGN_STRETCH;
    n->radius = CUI_CORNERS(CUI_MAX(6, ui->theme.radius_panel - 6));
    if (l->highlight == index && !(flags & SM_DISABLED)) n->bg = cui_color_of(ui, CUI_C(ui, ACTIVE));
    n->opacity = flags & SM_DISABLED ? .4f : 1;
    n->paint = paint_cascade_row; n->paint_data = r; cui__mark_interactive(ui, node, 0);
    if (l->keyboard && l->highlight == index && r->rect.h > 0 && l->view.h > 0) {
        cui_scroll_state *st = cui_state(ui, cascade_scroll(cascade_depth), sizeof *st);
        if (r->rect.y < l->view.y) st->ty = st->y - (l->view.y - r->rect.y);
        else if (r->rect.y + r->rect.h > l->view.y + l->view.h) st->ty = st->y + r->rect.y + r->rect.h - l->view.y - l->view.h;
    }
    if (flags & SM_DISABLED) return CTXMENU_NONE;
    bool keyboard = cascade_depth == key_depth && cascade_enter && l->highlight == index;
    if (!hit.clicked && !keyboard) return CTXMENU_NONE;
    cascade_enter = false;
    if (!submenu) cui__close_all_popups(ui);
    return hit.clicked ? CTXMENU_MOUSE : CTXMENU_KEYBOARD;
}
enum ctxmenu_pick ctxmenu_item_ex(cui_ctx *ui, const char *label, const cui_menu_item_opts *o) {
    if (cascade_depth < 0) return cui_menu_item_ex(ui, label, o) ? CTXMENU_MOUSE : CTXMENU_NONE;
    return cascade_item(ui, label, o->shortcut, o->icon, 0, (o->disabled ? SM_DISABLED : 0) | (o->checked ? SM_CHECKED : 0), false);
}
cui_rect ctxmenu_last_rect(void) {
    cascade_level *l = cascade + CUI_MAX(0, cascade_depth);
    return l->count ? l->rows[l->count - 1].rect : (cui_rect){0};
}

static bool cascade_submenu(cui_ctx *ui, const char *label, const char *icon, cui_texture tex, unsigned flags) {
    int d = cascade_depth;
    if (d < 0) return false;
    if (d >= CASCADE_MAX) { cascade_item(ui, label, NULL, icon, tex, flags | SM_DISABLED, true); return false; }
    bool chosen = cascade_item(ui, label, NULL, icon, tex, flags, true);
    cascade_level *l = cascade + d, *child = l + 1;
    int index = l->count - 1; cascade_row *row = l->rows + index;
    bool keyboard = d == key_depth && l->highlight == index && cascade_right;
    bool hover = l->pointer_ready && !l->keyboard && l->hovered == index && ui->hot == row->id;
    bool due = hover && ui->time - l->hover_since >= .12 && !cascade_grace(ui, d);
    if (hover && !due) cui_request_wakeup(ui, .12f);
    if (!(flags & SM_DISABLED) && (chosen || keyboard || due)) {
        cui_popup *p = cui__popup_get(ui, cascade_id(d + 1), false);
        if (!p || !p->open || child->parent_row != row->id) {
            cascade_close(ui, d + 1); child->parent_row = row->id; child->parent_index = index;
            child->highlight = child->hovered = -1; child->keyboard = chosen || keyboard; child->first = child->keyboard;
            child->pointer_ready = false; child->opened_mouse = (cui_vec2){ui->mx,ui->my};
            cui_scroll_state *st = cui_state(ui, cascade_scroll(d + 1), sizeof *st); memset(st, 0, sizeof *st);
            cui__popup_set(ui, cascade_id(d + 1), true);
            l->apex = (cui_vec2){ui->mx,ui->my}; l->grace = ui->time + .25;
        }
        cascade_enter = cascade_right = false;
    }
    cui_popup *p = cui__popup_get(ui, cascade_id(d + 1), false);
    if (!p || !p->open || child->parent_row != row->id) return false;
    child->dir = l->dir;
    float width = CUI_MIN(280, ui->vw - 24), x = l->dir > 0 ? l->rect.x + l->rect.w + 6 : l->rect.x - width - 6;
    if (x < 12 || x + width > ui->vw - 12) {
        child->dir = -l->dir;
        x = child->dir > 0 ? l->rect.x + l->rect.w + 6 : l->rect.x - width - 6;
    }
    if (x < 12 || x + width > ui->vw - 12) x = l->rect.x > 12.5f ? 12 : ui->vw - width - 12;
    p->at_mouse = true; p->mouse = (cui_vec2){x, CUI_MAX(12, row->rect.y - 6)};
    return cascade_begin(ui, d + 1, cascade_id(d + 1));
}

static void shell_free_level(shell_level *l) {
    for (unsigned i = 0; i < SM_ROWS; i++) if (l->textures[i]) cui_image_destroy(A.ui, l->textures[i]);
    free(l->result); memset(l, 0, sizeof *l);
}
static void shell_clear(void) {
    if (shell_session) shellmenu_close(); shell_session = 0;
    for (int i = 0; i <= CASCADE_MAX; i++) shell_free_level(shell_levels + i);
}
void ctxmenu_shell_start(const char *folder, const char *const *paths, size_t count, unsigned flags, POINT point) {
    shell_clear(); shell_session = shellmenu_open((HWND)A.hwnd, folder, paths, count, flags, point);
    shell_levels[0].requested = cui_time(A.ui); shell_levels[0].tries = 1;
}
static cui_texture shell_texture(shell_level *l, unsigned index) {
    sm_row *r = l->result->rows + index;
    if (!l->textures[index] && r->icon_w && r->icon_h) {
        unsigned char pixels[SM_ICON * SM_ICON * 4]; unsigned count = r->icon_w * r->icon_h;
        memcpy(pixels, r->rgba, count * 4);
        bool mono = true;
        for (unsigned k = 0; k < count; k++) if (pixels[4*k+3] && (pixels[4*k] >= 48 || pixels[4*k+1] >= 48 || pixels[4*k+2] >= 48)) mono = false;
        if (mono && A.ui->mode == CUI_THEME_DARK) {
            cui_color c = cui_color_of(A.ui, CUI_COLOR_TEXT_SECONDARY);
            for (unsigned k = 0; k < count; k++) { pixels[4*k] = c.r; pixels[4*k+1] = c.g; pixels[4*k+2] = c.b; }
        }
        l->textures[index] = cui_image_create(A.ui, (int)r->icon_w, (int)r->icon_h, pixels);
    }
    return l->textures[index];
}
static void shell_render(unsigned slot, uint32_t token) {
    cui_ctx *ui = A.ui; shell_level *l = shell_levels + slot;
    cascade[cascade_depth].icons = false;
    if (!shell_session) { ctxmenu_item(ui, "Could not load options", .disabled = true); return; }
    if (slot && l->token != token) {
        for (unsigned i = slot; i <= CASCADE_MAX; i++) shell_free_level(shell_levels + i);
        l->token = token;
    }
    l->depth = (unsigned)cascade_depth;
    if (!l->tries && shell_session) { shellmenu_expand(shell_session, token); l->tries++; l->requested = ui->time; }
    if (!l->result) { ctxmenu_item(ui, "Loading\xE2\x80\xA6", .disabled = true); return; }
    bool usable = false;
    for (unsigned i = 0; i < l->result->count; i++) {
        sm_row *r = l->result->rows + i;
        if (!(r->flags & SM_SEPARATOR) && r->label[0]) usable = true;
        if (!(r->flags & SM_SEPARATOR) && r->icon_w && r->icon_h) cascade[cascade_depth].icons = true;
    }
    if (!usable) {
        cascade[cascade_depth].icons = false;
        if (slot && !l->result->failed && l->tries < 2) {
            if (ui->time - l->requested > .15) { free(l->result); l->result = NULL; shellmenu_expand(shell_session, token); l->tries++; l->requested = ui->time; ctxmenu_item(ui, "Loading\xE2\x80\xA6", .disabled = true); return; }
            cui_request_wakeup(ui, .15f);
        }
        ctxmenu_item(ui, l->result->failed ? "Could not load options" : "No options available", .disabled = true); return;
    }
    for (unsigned i = 0; i < l->result->count; i++) {
        sm_row *r = l->result->rows + i;
        if (r->flags & SM_SEPARATOR) { cui_menu_separator(ui); continue; }
        row_command = r->cmd;
        if (r->submenu) {
            if (cascade_submenu(ui, r->label, NULL, shell_texture(l, i), r->flags)) { shell_render(slot + 1, r->submenu); ctxmenu_end(ui); }
        } else if (cascade_item(ui, r->label, r->shortcut, NULL, shell_texture(l, i), r->flags, false)) shellmenu_invoke(shell_session, r->cmd);
        row_command = 0;
    }
}
void ctxmenu_shell_items(bool direct) { (void)direct; shell_render(0, 0); }
void ctxmenu_shell_more(void) {
    if (cascade_submenu(A.ui, "More Options", CUI_ICON_ELLIPSIS, 0, 0)) { shell_render(0, 0); ctxmenu_end(A.ui); }
}

/* What CUI's own helpers do, kept here so a CUI update that renames one cannot break the build. */
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline bool rect_has(cui_rect r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

/* The clipboard hooks of CUI's text fields (rename, path, search: Ctrl+C, Ctrl+X, Ctrl+V). CUI's own hooks call
 * OpenClipboard once and give up when another program holds the clipboard, so a copy or paste was silently
 * dropped. These do the same work through clip_open, which retries for up to 1.5 s. */
static void text_set_clip(void *user, const char *utf8) {
    (void)user;
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (n <= 0) return;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)n * sizeof(WCHAR));
    if (!mem) return;
    WCHAR *dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); return; }
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, dst, n);
    GlobalUnlock(mem);
    if (!clip_open((HWND)A.hwnd)) { GlobalFree(mem); return; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    CloseClipboard();
}

static const char *text_get_clip(void *user) {
    static char *cache;   /* valid until the next call, as CUI's hook promises */
    char *buf = NULL;
    (void)user;
    if (!clip_open((HWND)A.hwnd)) return NULL;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *src = h ? GlobalLock(h) : NULL;
    if (src) {
        int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, NULL, 0, NULL, NULL);
        if (n > 0 && (buf = malloc((size_t)n)) != NULL) {
            WideCharToMultiByte(CP_UTF8, 0, src, -1, buf, n, NULL, NULL);
            char *o = buf;   /* drop carriage returns */
            for (char *p = buf; *p; p++) if (*p != '\r') *o++ = *p;
            *o = 0;
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
    if (!buf) return NULL;
    free(cache);
    return cache = buf;
}

void ui_text_clipboard(cui_ctx *ui) {
    cui_platform_iface pi = ui->platform;   /* keep CUI's cursor hook */
    pi.set_clipboard = text_set_clip;
    pi.get_clipboard = text_get_clip;
    cui_set_platform(ui, &pi);
}

/* CUI 1.4.0 keeps a tooltip's fade state when its header popup opens. */
void ui_popup_tooltips(cui_ctx *ui) {
    if (ui->hot_layer) return; /* Controls inside the popup keep their own tooltips. */
    for (int i = 0; i < ui->popup_count; i++) if (ui->popups[i].open) {
        cui_state_entry *tip = cui__state_entry(ui, 0x7001717u);
        if (tip->data) memset(tip->data, 0, tip->size);
        ui->tooltip_id = 0;
        break;
    }
}

/* The hover tooltip of an item, CUI's own tooltip (its colours, fade and delay) shown as GTK shows one (gtktooltip.c,
 * gtk_tooltip_set_display_area): under the box of the name, centred on it, above it when there is no room below, and
 * never over the controls at the top of the window. CUI puts its tooltip above its anchor; a box that reaches from the
 * top of the window to 6 px above the wanted place makes it flip below the box, at that place. The name is broken into
 * its final lines here (at spaces, between characters inside a word wider than a line, as Pango WRAP_WORD_CHAR does),
 * each narrower than the 262 px CUI gives a line, so CUI never wraps again and the lines counted are the lines drawn. */
typedef struct { cui_ctx *ui; float size; } tip_measure;
static float tip_text_w(void *c, const char *s, int len) {
    tip_measure *m = c;
    return len <= 0 ? 0 : cui_measure_text(m->ui, CUI_FONT_MEDIUM, m->size, s, len).width;
}

void ui_item_tooltip(cui_ctx *ui, cui_id id, const char *name, cui_rect label) {
    if (!name) { if (ui->tooltip_id == id) ui->tooltip_id = 0; return; }   /* the pointer is not on this item */
    enum { CUI_TIP_TEXT = 256, WRAP_W = 240, GAP = 6, TIP_TOP = 46, EDGE = 8, TIP_PAD = 10 };   /* CUI keeps 255 bytes; its box is 280 px less 2 x 9 of padding */
    char shown[CUI_TIP_TEXT], text[CUI_TIP_TEXT];
    tip_measure m = { ui, cui__fs(ui, ui->theme.text_sm) };
    dlg_path_fit(name, shown, 200);   /* room for the line breaks; a longer name keeps its start and its end */
    int lines = dlg_break_lines(shown, text, sizeof text, WRAP_W, tip_text_w, &m, 1000);
    float lh = m.size * 1.35f, h = (float)lines * lh + TIP_PAD, pad = 4.0f, vh = cui_viewport_size(ui).y;
    float bottom = label.y + label.h + pad;
    cui_rect a = { label.x - pad, label.y, label.w + 2 * pad, 0 };   /* above the name */
    if (bottom + h + EDGE <= vh) { a.y = 0; a.h = bottom - GAP; }   /* below the name when it fits */
    else if (label.y - GAP - h < TIP_TOP) {   /* neither side fits: in the content area under the header, as many lines as fit */
        float top = TIP_TOP + EDGE;
        int room = (int)((vh - EDGE - top - TIP_PAD) / lh);
        if (room < 1) room = 1;
        if (lines > room) dlg_break_lines(shown, text, sizeof text, WRAP_W, tip_text_w, &m, room);
        a.y = 0; a.h = top - GAP;
    }
    cui__state_entry(ui, id)->rect = a;
    cui__tooltip_passive(ui, id, text);
}

/* Long locations exceed CUI's tooltip buffer. Use the same palette and a wider, wrapped surface. */
void ui_location_tooltip(cui_ctx *ui, cui_id id, const char *path, cui_rect label) {
    if (!path || strlen(path) < 200) { ui_item_tooltip(ui, id, path, label); return; }
    if (ui->active || ui->hot_layer != ui->current_layer) return;
    if (ui->tooltip_id != id) { ui->tooltip_id = id; ui->hover_start = ui->time; }
    float wait = 0.7f - (float)(ui->time - ui->hover_start);
    if (wait > 0) { cui__wakeup_after(ui, wait + .01f); return; }

    cui_vec2 view = cui_viewport_size(ui);
    float width = fminf(480, view.x - 34), height;
    tip_measure m = { ui, cui__fs(ui, ui->theme.text_sm) };
    char text[2 * FS_PATH_MAX];
    do {
        int lines = 0;
        char *out = text;
        for (const char *p = path; *p;) {
            const char *end = p, *next = p;
            do {
                do { next++; } while (((unsigned char)*next & 0xC0) == 0x80);
                if (end != p && tip_text_w(&m, p, (int)(next - p)) > width) break;
                end = next;
            } while (*next);
            memcpy(out, p, (size_t)(end - p));
            out += end - p;
            if (*(p = end)) *out++ = '\n';
            lines++;
        }
        *out = 0;
        height = (float)lines * m.size * 1.35f + 10;
        if (height <= view.y - 62) break;
        m.size *= .9f;
    } while (true);
    int place = CUI_PLACE_BOTTOM;
    if (label.y + label.h + 6 + height > view.y - 8) {
        if (label.y - 6 - height >= 46) place = CUI_PLACE_TOP;
        else { label.y = 48; label.h = 0; }
    }
    cui__state_entry(ui, id)->rect = label;
    int root = cui__float_begin(ui, 0x7001718u, 0x7FFFFFF0, id, place, 6);
    cui_node *n = &ui->nodes[root];
    bool dark = ui->mode == CUI_THEME_DARK;
    n->bg = cui_oklch(dark ? .93f : .20f, 0, 0, 1);
    n->radius = CUI_CORNERS(CUI__R_ITEM(ui));
    n->pad[0] = n->pad[2] = 5; n->pad[1] = n->pad[3] = 9;
    n->elevation = CUI_ELEVATION_RAISED;
    int tx = cui__text_node(ui, text, -1, CUI_FONT_MEDIUM, m.size, cui_oklch(dark ? .18f : .98f, 0, 0, 1), false);
    ui->nodes[tx].line_height = 1.35f;
    ui->nodes[tx].direction = CUI_DIRECTION_LTR;
    cui__float_end(ui);
}

/* Close every open CUI popup (the one call main.c needs, so cui__ calls stay in this file). */
void ui_popups_close_all(cui_ctx *ui) { cui__close_all_popups(ui); }

/* Any menu, popover, path-bar menu or view-options popup is open: one check over every CUI popup. */
bool ui_popup_open_any(cui_ctx *ui) {
    for (int i = 0; i < ui->popup_count; i++) if (ui->popups[i].open) return true;
    return false;
}

bool ui_toast_alive(cui_ctx *ui, int id) {
    for (int i = 0; i < ui->toast_count; i++)
        if (ui->toasts[i].handle == id) return !ui->toasts[i].dismissed;
    return false;
}

/* Inspect the rendered tooltip surface, including any fading tooltip. */
void ui_popup_snapshot(FILE *f) {
    cui_ctx *ui = A.ui;
    int open = 0, tooltip = 0, tipl = 0; float tipw = 0; cui_rect tipbox = { 0 }, tiprect = { 0 }; const char *tiptext = "";
    for (int i = 0; i < ui->popup_count; i++) open += ui->popups[i].open;
    for (int i = 0; i < ui->float_count; i++) {
        cui_node *n = &ui->nodes[ui->float_roots[i]];
        if (n->id == 0x7001718u && n->opacity > 0) {
            tooltip = 1;
            /* test probe: the box, and the widest line of the text as it is shaped (not as the box was measured) */
            float tw = 0; int tl = 0; const char *txt = ""; cui_rect trect = { 0 };
            for (int c = n->first; c >= 0; c = ui->nodes[c].next) {
                cui_node *t = &ui->nodes[c];
                if (!(t->flags & CUI_NF_TEXT)) continue;
                txt = t->text;
                trect = t->rect;
                /* a line CUI wraps is cut at a space: only a word wider than the box can be clipped */
                for (const char *p = t->text; *p;) {
                    while (*p == ' ' || *p == '\n') p++;
                    const char *e = p;
                    while (*e && *e != ' ' && *e != '\n') e++;
                    float w = e > p ? cui_measure_text(ui, t->font, t->font_size, p, (int)(e - p)).width : 0;
                    if (w > tw) tw = w;
                    p = e;
                }
                tl = (int)(t->rect.h / (t->font_size * 1.35f) + .5f);
            }
            tipbox = n->rect; tipw = tw; tipl = tl; tiptext = txt; tiprect = trect;
        }
    }
    fprintf(f, ",\"popups\":%d,\"tooltip\":%d", open, tooltip);
    if (tooltip) {
        fprintf(f, ",\"tip\":{\"box\":[%.2f,%.2f,%.2f,%.2f],\"text_w\":%.2f,\"lines\":%d,\"text_rect\":[%.2f,%.2f,%.2f,%.2f],\"pad\":%.2f,\"text\":\"", tipbox.x, tipbox.y, tipbox.w, tipbox.h, tipw, tipl, tiprect.x, tiprect.y, tiprect.w, tiprect.h, 9.0f);
        for (const char *p = tiptext; *p; p++) {
            if (*p == '"' || *p == '\\') fputc('\\', f);
            if (*p == '\n') fputs("\\n", f); else fputc(*p, f);
        }
        fputs("\"}", f);
    }
}

/* A geometry-only popover anchor must not cover the selected row's hit target. */
void ui_anchor_passthrough(cui_ctx *ui) {
    ui->nodes[ui->node_count - 1].flags &= ~(CUI_NF_INTERACTIVE | CUI_NF_HIT_OPAQUE);
}

/* CUI 1.4.0 exposes callbacks only through create-and-run. Keep our screenshot
 * loop, but give its native modal resize loop the same frame callback. */
static cui_app *win_app;

void ui_window_callback(cui_app *app, void (*frame)(cui_ctx *, void *), void *user) {
    win_app = app;
    app->frame_cb = frame;
    app->frame_user = user;
}

void ui_live_frame(void) { if (win_app) cui__app_live_frame(win_app); }

void ui_press_release(void) {
    cui_ctx *ui = A.ui;
    ui->active = 0;
    if (ui->mdown[0]) { ui->mdown[0] = false; ui->mreleased[0] = false; }
    ui->mpressed[0] = false;
}

/* The scroll state of the named view: Details is CUI's data grid, which keeps its scrolling beside its own state. */
const char *ui_list_id(void) { return A.loc == LOC_FRESH ? "fresh-list" : "list"; }

static cui_scroll_state *view_scroll(const char *id) {
    bool details = !strcmp(id, "list");
    cui_id sid = cui_make_id(A.ui, details ? ui_list_id() : id);
    if (details) sid ^= 0x5C011u;
    return cui_state(A.ui, sid, sizeof(cui_scroll_state));
}

float ui_scroll_pos(const char *id) { return view_scroll(id)->ty; }

void ui_scroll_by(const char *id, float dx, float dy) {
    cui_scroll_state *st = view_scroll(id);
    st->ty = clampf(st->ty + dy, 0, CUI_MAX(0, st->content_h - st->view_h));
    st->tx = clampf(st->tx + dx, 0, CUI_MAX(0, st->content_w - st->view_w));
}

bool ui_window_screenshot(cui_app *app, const char *path, bool raw) {
    /* Finish layout before sizing the buffer: a resize changes the draw size. */
    cui__app_render(app);
    const cui_draw_data *dd = cui_get_draw_data(app->ui);
    int w = dd->width_px, h = dd->height_px;
    unsigned char *px = malloc((size_t)w * (size_t)h * 4);
    bool ok = px && cui_app_screenshot(app, px, w, h);
    if (ok && raw) {
        /* Strip capture encodes PNGs after the animation so compression cannot delay frames. */
        FILE *f = fopen(path, "wb");
        int size[] = {w, h};
        size_t bytes = (size_t)w * h * 4;
        ok = f && fwrite(size, sizeof size, 1, f) == 1 && fwrite(px, 1, bytes, f) == bytes;
        if (f && fclose(f)) ok = false;
    } else if (ok) {
        ok = cui_write_png(path, px, w, h, w * 4);
    }
    free(px);
    return ok;
}

cui_rect ctxmenu_row_rect(cui_ctx *ui) {
    return cui_get_rect(ui, ui->nodes[cui__current(ui)].id);
}

static cui_id menu_active;   /* the id of the row menu opened last, made inside the frame's id scope (a menu's id depends on the layout: the sidebar sheet makes its own); ctxmenu_is_open runs outside it */

bool ctxmenu_row_hovered(cui_ctx *ui) {
    /* CUI 1.4.0's data-grid row does not set last_id; use its clipped hit rectangle. */
    cui_id row = ui->nodes[cui__current(ui)].id;
    for (int i = ui->prev_hit_count - 1; i >= 0; i--) {
        const cui_hit *h = &ui->prev_hits[i];
        if (h->id == row && h->layer == ui->hot_layer)
            return rect_has(h->rect, ui->mx, ui->my) && ui->my >= 46.0f + 40.0f;
    }
    return false;
}

bool ctxmenu_begin(cui_ctx *ui, const char *id, bool open_here) {
    cui_id pid = cui_make_id(ui, id) ^ 0xC7Cu;
    if (open_here) {
        menu_session++;
        menu_active = pid;
        cui__close_all_popups(ui);
        cascade_close(ui, 1);
        memset(cascade, 0, sizeof cascade);
        for (int d = 0; d <= CASCADE_MAX; d++) cascade[d].highlight = cascade[d].hovered = -1;
        cascade[0].pointer_ready = true;
        cascade[0].dir = 1;
        cui_scroll_state *st = cui_state(ui, cascade_scroll(0), sizeof *st); memset(st, 0, sizeof *st);
        cui__popup_set(ui, pid, true);
        cui_popup *p = cui__popup_get(ui, pid, false);
        if (p) { p->at_mouse = true; p->mouse = cui_mouse_pos(ui); }
    }
    cui_popup *p = cui__popup_get(ui, pid, false);
    if (!p || !p->open) return false;
    cascade_keys(ui);
    return cascade_begin(ui, 0, pid);
}

/* The popover of CUI's cui_popover_begin, built as a menu popup so Up and Down move a highlight through its menu items. */
bool popover_menu_begin(cui_ctx *ui, const char *id, int placement, float width, float pad, float gap) {
    cui_id pid = cui_make_id(ui, id);
    cui_popup *p = cui__popup_get(ui, pid, false);
    if (!p) return false;
    if (!p->anchor || p->opened_frame + 1 >= ui->frame) p->anchor = ui->last_id;
    return ui_motion_popup_begin(ui, pid, p->anchor, placement, width, pad, gap, true,
        UI_MOTION_MENU_S, 0, UI_MOTION_PANEL_DY, UI_MOTION_PANEL_A0);
}

void ctxmenu_end(cui_ctx *ui) {
    if (cascade_depth >= 0) {
        cascade_level *l = cascade + cascade_depth;
        if (l->first) { int first = cascade_next(l, -1, 1); if (first >= 0) { l->highlight = first; l->first = false; cui_request_redraw(ui); } }
        cui__scroll_end_ex(ui); cascade_depth--;
    }
    cui__popup_end(ui);
}

/* CUI menu items close all popups on choice; a submenu keeps its parent open. */
bool ctxmenu_submenu_begin(cui_ctx *ui, const char *label) {
    return cascade_submenu(ui, label, CUI_ICON_SPARKLES, 0, 0);
}

bool ctxmenu_is_open(cui_ctx *ui) {
    cui_popup *p = menu_active ? cui__popup_get(ui, menu_active, false) : NULL;
    return p && p->open;
}

void ui_search_focus(void) { A.ui->focus = cui_make_id(A.ui, "searchfield"); }

void ui_menu_eat_activation(void) { A.ui->kpressed[CUI_KEY_ENTER] = A.ui->kpressed[CUI_KEY_SPACE] = 0; }

void ui_view_options_surface(void) {
    cui_node *n = &A.ui->nodes[cui__current(A.ui)];
    float room = A.ui->vh - 64.0f;
    n->max_h = room > 520.0f ? 520.0f : (room > 160.0f ? room : 160.0f);
}

static void paint_columns_bar(cui_ctx *ui, cui_node *n, void *data) {
    (void)data;
    cui_scroll_state *st = cui_state(ui, n->id, sizeof *st);
    cui_rect r = n->rect;
    float max = st->content_w - r.w;
    if (max <= 0) return;
    float w = CUI_MAX(28.0f, r.w * r.w / st->content_w);
    float x = r.x + 3 + clampf(st->x / max, 0, 1) * (r.w - w - 6);
    cui_draw_rect(ui, (cui_rect){x, r.y + r.h - 9, w, 6}, CUI_CORNERS(3), cui_alpha(cui_color_of(ui, CUI_COLOR_FOREGROUND), .26f));
    cui__paint_add_hit(ui, n->id ^ 0x48534352u, (cui_rect){r.x, r.y + r.h - 12, r.w, 12}, CUI_NF_INTERACTIVE);
    st->bar_t = 0; /* This bar stays visible; suppress CUI's fading duplicate. */
}

void ui_columns_begin(int *rows, int *first, int *last) {
    cui_ctx *ui = A.ui;
    cui_id id = cui_make_id(ui, "columns");
    cui_scroll_state *st = cui_state(ui, id, sizeof *st);
    *rows = (int)((st->view_h > 32 ? st->view_h : A.content_h) - 32) / 32;
    if (*rows < 1) *rows = 1;
    int count = (A.vis_n + *rows - 1) / *rows;
    if (A.reset_scroll) { st->x = st->tx = 0; A.reset_scroll = false; }
    if (ui->scroll_target == id) { ui->scroll_dx += ui->scroll_dy * 3; ui->scroll_dy = 0; }
    cui_box box = { .width = CUI_FILL, .height = CUI_FILL };
    int node = cui__scroll_begin_ex(ui, id, &box, true);
    cui_interact bar = cui__interact(ui, id ^ 0x48534352u, CUI_IF_DRAG | CUI_IF_KEEP_FOCUS);
    if (bar.active && ui->mdown[0] && st->content_w > st->view_w) {
        float thumb = CUI_MAX(28.0f, st->view_w * st->view_w / st->content_w);
        float track = st->view_w - thumb - 6;
        cui_rect pr = cui_get_rect(ui, id);
        st->x = st->tx = clampf((ui->mx - pr.x - 3 - thumb / 2) / CUI_MAX(1, track), 0, 1) * (st->content_w - st->view_w);
        ui->nodes[node].scroll_x = st->x;
    }
    ui->nodes[node].paint = paint_columns_bar;
    ui->nodes[node].flags |= CUI_NF_PAINT_AFTER;
    float x = ui->nodes[node].scroll_x;
    *first = (int)floorf(x / 240);
    *last = (int)ceilf((x + A.content_w) / 240) + 1;
    if (*first > count) *first = count;
    if (*last > count) *last = count;
    cui_box_begin(ui, &(cui_box){ .dir = CUI_ROW, .width = CUI_PX(count * 240.0f), .height = CUI_FILL, .pad_y = 16 });
    if (*first) cui__leaf(ui, 0, CUI_PX(*first * 240.0f), CUI_PX(1));
}

void ui_columns_end(void) {
    int count = (A.vis_n + A.column_rows - 1) / A.column_rows;
    if (A.last_row < count) cui__leaf(A.ui, 0, CUI_PX((count - A.last_row) * 240.0f), CUI_PX(1));
    cui_box_end(A.ui);
    cui__scroll_end_ex(A.ui);
}

void ui_columns_reveal(int column) {
    cui_scroll_state *st = cui_state(A.ui, cui_make_id(A.ui, "columns"), sizeof *st);
    float x = column * 240.0f;
    if (x < st->tx) st->tx = x;
    else if (x + 240 > st->tx + st->view_w) st->tx = x + 240 - st->view_w;
}

/* CUI's data grid scrolls a child state at its id xor 0x5C011: cui_scroll_to on the grid's own id writes into its column widths. */
void ui_list_scroll_to(const char *id, float y) {
    cui_scroll_state *st = view_scroll(id);
    st->ty = y < 0 ? 0 : y;
}

float ui_list_column_width(int column) {
    float *widths = cui_state(A.ui, cui_make_id(A.ui, ui_list_id()), 32 * sizeof(float));   /* the first member of CUI's grid state */
    return widths[column];
}

/* The anchor and item rectangles are in document coordinates, including virtual rows. */
static struct {
    bool pending, dragging, taken;   /* taken: the box owns the press (from the start on the background, from the first 4 px on an item's blank part) */
    bool *saved;
    cui_vec2 anchor, press;
    cui_rect box;
    cui_id owner;
} band;

bool ui_band_dragging(void) { return band.dragging; }

/* Draw and measure filename/path text with an explicit LTR paragraph base (matching cui_text's LTR default)
 * so RTL names keep their extension on the right and leading dot on the left in every view. */
void ui_draw_text_ltr(cui_ctx *ui, cui_font font, float size, cui_vec2 pos, cui_color color, const char *text, int len) {
    cui_direction prev = ui->text_direction;
    ui->text_direction = CUI_DIRECTION_LTR;
    cui_draw_text(ui, font, size, pos, color, text, len);
    ui->text_direction = prev;
}

cui_text_metrics ui_measure_text_ltr(cui_ctx *ui, cui_font font, float size, const char *text, int len) {
    cui_direction prev = ui->text_direction;
    ui->text_direction = CUI_DIRECTION_LTR;
    cui_text_metrics m = cui_measure_text(ui, font, size, text, len);
    ui->text_direction = prev;
    return m;
}

float ui_body_text_w(const char *s) {   /* the width cui_text gives s at the theme's body size */
    return ui_measure_text_ltr(A.ui, CUI_FONT_BODY, cui__fs(A.ui, A.ui->theme.text_body), s, (int)strlen(s)).width;
}

void ui_band_cancel(void) {
    if (A.ui && A.ui->active == band.owner) A.ui->active = 0;
    free(band.saved);
    memset(&band, 0, sizeof band);
}

static cui_rect band_item(int i, float width) {
    if (A.zoom == Z_DETAILS) {
        float top = ui_list_row_y(i);
        return (cui_rect){0, 40 + top, width, ui_list_row_y(i + 1) - top};
    }
    if (A.zoom == Z_LIST) return (cui_rect){(i / A.column_rows) * 240.0f, 16 + (i % A.column_rows) * 32.0f, 240, 32};
    return ui_grid_item_rect(i, width);   /* where the item is drawn now, also while it glides */
}

static void paint_band(cui_ctx *ui, cui_node *n, void *data) {
    if (A.zoom == Z_LIST) paint_columns_bar(ui, n, data);
    if (!band.dragging) return;
    cui_rect clip = n->rect, box = band.box;
    if (A.zoom == Z_DETAILS) { clip.y += 40; clip.h -= 40; }
    box.x += n->rect.x - n->scroll_x;
    box.y += n->rect.y - n->scroll_y;
    cui_color accent = cui_color_of(ui, CUI_COLOR_ACCENT);
    cui_push_clip(ui, clip);
    cui_draw_rect_border(ui, box, CUI_CORNERS(0), cui_alpha(accent, .18f), accent, 1.0f / ui->scale);
    cui_pop_clip(ui);
}

void ui_scroll_get(const char *id, float *y, float *ty, float *view_h) {
    cui_scroll_state *st = view_scroll(id);
    *y = st->y; *ty = st->ty; *view_h = st->view_h;
}

void ui_scroll_jump(const char *id, float y) {
    cui_scroll_state *st = view_scroll(id);
    st->y = st->ty = y < 0 ? 0 : y;
}

bool ui_wheel_scrolling(void) { return A.ui->scroll_dy != 0 || A.ui->scroll_dx != 0; }
void ui_node_opacity(float o) { A.ui->nodes[cui__current(A.ui)].opacity = o; }
void ui_push_alpha(float a) { cui__push_xform(A.ui, 1, 0, 0, a, 0, 0); }
void ui_pop_alpha(void) { cui__pop_xform(A.ui); }

#ifdef _MSC_VER
#define DFM_NOINLINE __declspec(noinline)
#else
#define DFM_NOINLINE
#endif

static cui_xform current_xf(const cui_ctx *ui) {
    const cui_draw_list *dl = &ui->dl;
    return dl->xform_depth > 0 ? dl->xform_stack[dl->xform_depth - 1]
                               : (cui_xform){ 1, 0, 0, 1, 0, 0 };
}

DFM_NOINLINE float ui_current_alpha(void) { return current_xf(A.ui).alpha; }

DFM_NOINLINE void ui_push_abs_alpha(float a) {
    cui_draw_list *dl = &A.ui->dl;
    if (dl->xform_depth <= 0 || dl->xform_depth >= 32) return;
    cui_xform n = dl->xform_stack[dl->xform_depth - 1];
    n.alpha = a;
    dl->xform_stack[dl->xform_depth++] = n;
}

DFM_NOINLINE int ui_snap_y_px(float y, float *out_y) {
    cui_ctx *ui = A.ui;
    cui_xform x = current_xf(ui);
    float s = ui->scale * x.scale;
    int py = (int)floorf(y * s + x.oy + 0.5f);
    if (out_y) *out_y = s > 0 ? ((float)py - x.oy) / s : y;
    return py;
}

DFM_NOINLINE void ui_push_clip_px_y(int y0, int y1) {
    cui_draw_list *dl = &A.ui->dl;
    if (dl->clip_depth <= 0 || dl->clip_depth >= 64) return;
    cui_rect cur = dl->clip_stack[dl->clip_depth - 1];
    float top = cur.y, bot = cur.y + cur.h;
    if (y0 > INT_MIN && (float)y0 > top) top = (float)y0;
    if (y1 < INT_MAX && (float)y1 < bot) bot = (float)y1;
    if (bot < top) bot = top;
    dl->clip_stack[dl->clip_depth++] = (cui_rect){ cur.x, top, cur.w, bot - top };
}

static cui_color trans_of(cui_color c) {
    c.a = 0;
    if (cui__is_token(c)) c.b ^= 1;
    return c;
}

DFM_NOINLINE static cui_color spandrel_cov(cui_color col, float d_px, float eff_a) {
    float f = 0.5f - d_px;
    if (f <= 0.0f) return col;
    if (f >= 1.0f) return trans_of(col);
    float s = (1.0f - f) / (1.0f - eff_a * f);
    cui_color c = cui_alpha(col, s);
    return c.a ? c : trans_of(col);
}

/* Outer quarter-circle spandrel for a rounded corner centered at (cx, cy) toward (cx + rx, cy + ry).
 * Uses complementary AA coverage s = (1 - f) / (1 - eff_a * f) along the curve so blending a rounded
 * rect on top matches group-composited alpha with no bright/dark ring. */
DFM_NOINLINE void ui_draw_corner_spandrel(cui_ctx *ui, float cx, float cy, float rx, float ry, cui_color col, float eff_a) {
    enum { SEG = 8, RING = SEG + 1 };
    col = cui_color_of(ui, col);
    float r = fabsf(rx);
    if (r <= 0.0f || col.a == 0) return;
    cui_xform x = current_xf(ui);
    float ps = ui->scale * x.scale;
    float hp = ps > 0 ? 0.5f / ps : 0.5f;
    float k_out = (r + hp) / r;
    float k_in = r > hp ? (r - hp) / r : 0.0f;
    cui_color mid_c = spandrel_cov(col, 0.0f, eff_a);
    cui_color tr = trans_of(col);
    cui_cvert v[1 + RING * 3];
    uint32_t idx[SEG * 15];
    v[0] = (cui_cvert){ cx + rx, cy + ry, spandrel_cov(col, (sqrtf(rx * rx + ry * ry) - r) * ps, eff_a) };
    for (int i = 0; i < RING; i++) {
        float t = (1.57079632f * (float)i) / (float)SEG;
        float cs = cosf(t), sn = sinf(t);
        float ox = cx + rx * k_out * cs, oy = cy + ry * k_out * sn;
        if (rx < 0 ? ox < cx + rx : ox > cx + rx) ox = cx + rx;
        if (ry < 0 ? oy < cy + ry : oy > cy + ry) oy = cy + ry;
        float dx = ox - cx, dy = oy - cy;
        float d_px = (sqrtf(dx * dx + dy * dy) - r) * ps;
        v[1 + i]            = (cui_cvert){ ox, oy, spandrel_cov(col, d_px, eff_a) };
        v[1 + RING + i]     = (cui_cvert){ cx + rx * cs, cy + ry * sn, mid_c };
        v[1 + RING * 2 + i] = (cui_cvert){ cx + rx * k_in * cs, cy + ry * k_in * sn, tr };
    }
    int k = 0;
    for (int i = 0; i < SEG; i++) {
        uint32_t o0 = (uint32_t)(1 + i), o1 = o0 + 1;
        uint32_t m0 = o0 + RING, m1 = o1 + RING;
        uint32_t n0 = m0 + RING, n1 = m1 + RING;
        idx[k++] = 0;  idx[k++] = o0; idx[k++] = o1;
        idx[k++] = o0; idx[k++] = m0; idx[k++] = m1;
        idx[k++] = o0; idx[k++] = m1; idx[k++] = o1;
        idx[k++] = m0; idx[k++] = n0; idx[k++] = n1;
        idx[k++] = m0; idx[k++] = n1; idx[k++] = m1;
    }
    cui__draw_triangles(ui, v, 1 + RING * 3, idx, k);
}

/* Star-shaped polygon as a single non-overlapping center fan with an outer 1-px AA skirt. */
DFM_NOINLINE void ui_draw_fan_aa(cui_ctx *ui, cui_vec2 center, const cui_vec2 *pts, int n, cui_color col) {
    col = cui_color_of(ui, col);
    if (n < 3 || n > 16 || col.a == 0) return;
    cui_xform x = current_xf(ui);
    float ps = ui->scale * x.scale;
    float hw = ps > 0 ? 0.5f / ps : 0.5f;
    float area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += pts[i].x * pts[j].y - pts[j].x * pts[i].y;
    }
    float sign = area < 0 ? -1.0f : 1.0f;
    cui_vec2 nrm[16];
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float dx = pts[j].x - pts[i].x, dy = pts[j].y - pts[i].y;
        float l = sqrtf(dx * dx + dy * dy);
        if (l > 0) { dx /= l; dy /= l; }
        nrm[i] = (cui_vec2){ dy * sign, -dx * sign };
    }
    cui_color tr = trans_of(col);
    cui_cvert v[1 + 32];
    uint32_t idx[16 * 9];
    v[0] = (cui_cvert){ center.x, center.y, col };
    for (int i = 0; i < n; i++) {
        cui_vec2 na = nrm[(i - 1 + n) % n], nb = nrm[i];
        float mx = (na.x + nb.x) * 0.5f, my = (na.y + nb.y) * 0.5f;
        float d2 = mx * mx + my * my;
        if (d2 > 0.000001f) { float inv = 1.0f / d2; if (inv > 9.0f) inv = 9.0f; mx *= inv; my *= inv; }
        v[1 + i * 2 + 0] = (cui_cvert){ pts[i].x - mx * hw, pts[i].y - my * hw, col };
        v[1 + i * 2 + 1] = (cui_cvert){ pts[i].x + mx * hw, pts[i].y + my * hw, tr };
    }
    int k = 0;
    for (int i = 0; i < n; i++) {
        uint32_t a = (uint32_t)(1 + i * 2), b = (uint32_t)(1 + ((i + 1) % n) * 2);
        idx[k++] = 0; idx[k++] = a;     idx[k++] = b;
        idx[k++] = a; idx[k++] = a + 1; idx[k++] = b + 1;
        idx[k++] = a; idx[k++] = b + 1; idx[k++] = b;
    }
    cui__draw_triangles(ui, v, 1 + n * 2, idx, k);
}

static void (*overlay_fn)(cui_ctx *, cui_rect, cui_vec2);

static void paint_overlay(cui_ctx *ui, cui_node *n, void *data) {
    if (overlay_fn) {
        cui_push_clip(ui, n->rect);
        overlay_fn(ui, n->rect, (cui_vec2){ n->scroll_x, n->scroll_y });
        cui_pop_clip(ui);
    }
    paint_band(ui, n, data);
}

void ui_overlay_set(void (*fn)(cui_ctx *, cui_rect, cui_vec2)) {
    cui_ctx *ui = A.ui;
    int scroll = cui__current(ui);
    while (scroll >= 0 && !(ui->nodes[scroll].flags & CUI_NF_SCROLL_Y)) scroll = ui->nodes[scroll].parent;
    if (scroll < 0) return;
    overlay_fn = fn;
    ui->nodes[scroll].paint = paint_overlay;
    ui->nodes[scroll].flags |= CUI_NF_PAINT_AFTER;
}

void ui_band_begin(void) {
    cui_ctx *ui = A.ui;
    int scroll = cui__current(ui);
    while (scroll >= 0 && !(ui->nodes[scroll].flags & CUI_NF_SCROLL_Y)) scroll = ui->nodes[scroll].parent;
    if (scroll < 0) return;
    cui_node *n = &ui->nodes[scroll];
    cui_rect view = cui_get_rect(ui, n->id), clip = view;
    if (view.w <= 0 || view.h <= 0) return;
    if (A.zoom == Z_DETAILS) { clip.y += 40; clip.h -= 40; }
    bool blocked = act_modal_open() || views_modal_open() || ui_popup_open_any(ui) || ui_growth_open() || A.sidebar_open;
    if (blocked || cui_key_pressed(ui, CUI_KEY_ESCAPE) || (band.pending && !ui->mdown[0] && !ui->mreleased[0])) {
        ui_band_cancel(); return;
    }
    cui_vec2 p = { ui->mx - view.x + n->scroll_x, ui->my - view.y + n->scroll_y };
    if (ui->mpressed[0] && rect_has(clip, ui->mx, ui->my)) {
        /* A press on an item's icon or name text is the item's own; a press on the rest of an item (a row's blank part, a cell's
         * padding) is an item press until the pointer moves, then it becomes the box (see below), so a click and a double click
         * there act as they always did. */
        int hit = -1;
        bool content = false;
        for (int i = 0; i < A.vis_n; i++) {
            cui_rect ir = band_item(i, view.w);
            if (!rect_has(ir, p.x, p.y)) continue;
            hit = i;
            content = A.zoom == Z_DETAILS ? ui_list_content_at(i, ui->mx) : ui_grid_content_at(i, ir, p);
            break;
        }
        /* Scrollbar and floating controls keep their own press, even over empty space. */
        bool bar = (A.zoom == Z_LIST && ui->my >= view.y + view.h - 12) ||
                   (A.zoom != Z_LIST && ui->mx >= view.x + view.w - 12);
        if (!content && !bar && !ui_sidebar_edge_held() && !ui_ghost_bar_at(ui->mx, ui->my) && (!ui->hot_layer) && (hit >= 0 || !ui->active || ui->hot == n->id || A.zoom == Z_DETAILS)) {
            ui_band_cancel();
            band.saved = calloc((size_t)A.vis_n, sizeof *band.saved);
            if (!band.saved) return;
            bool add = (ui->mods & (CUI_MOD_CTRL | CUI_MOD_SHIFT)) != 0;
            if (add) memcpy(band.saved, A.sel, (size_t)A.vis_n * sizeof *A.sel);
            band.pending = true; band.anchor = p; band.press = (cui_vec2){ui->mx, ui->my};
            band.owner = n->id ^ 0xBA4Du;
            if (hit < 0) { if (!add) app_clear_selection(); band.taken = true; ui->active = band.owner; ui->focus = 0; A.last_click_idx = -1; }
        }
    }
    if (!band.pending) return;
    if (fabsf(ui->mx - band.press.x) >= 4 || fabsf(ui->my - band.press.y) >= 4) band.dragging = true;
    if (band.dragging && !band.taken) {   /* the press began on an item's blank part: the box takes the press from the item now */
        band.taken = true;
        if (!(ui->mods & (CUI_MOD_CTRL | CUI_MOD_SHIFT))) app_clear_selection();
        ui->active = band.owner; ui->focus = 0; A.last_click_idx = -1;
    }
    if (band.dragging) {
        p.x = clampf(ui->mx, clip.x, clip.x + clip.w) - view.x + n->scroll_x;
        p.y = clampf(ui->my, clip.y, clip.y + clip.h) - view.y + n->scroll_y;
        band.box = (cui_rect){ CUI_MIN(p.x, band.anchor.x), CUI_MIN(p.y, band.anchor.y), fabsf(p.x-band.anchor.x), fabsf(p.y-band.anchor.y) };
        for (int i = 0; i < A.vis_n; i++) {
            cui_rect r = band_item(i, view.w), b = band.box;
            A.sel[i] = band.saved[i] || (b.x <= r.x+r.w && b.x+b.w >= r.x && b.y <= r.y+r.h && b.y+b.h >= r.y);
        }
        if (ui->mdown[0]) {
            cui_scroll_state *st = cui_state(ui, n->id, sizeof *st);
            float edge = A.zoom == Z_LIST ? ui->mx : ui->my;
            float low = A.zoom == Z_LIST ? clip.x : clip.y;
            float high = low + (A.zoom == Z_LIST ? clip.w : clip.h);
            float speed = edge < low+32 ? -clampf((low+32-edge)/32, 0, 1) :
                          edge > high-32 ? clampf((edge-high+32)/32, 0, 1) : 0;
            float dt = CUI_MIN(ui->dt, .05f);
            if (A.zoom == Z_LIST) st->tx = clampf(st->tx + speed*720*dt, 0, CUI_MAX(0, st->content_w-st->view_w));
            else st->ty = clampf(st->ty + speed*720*dt, 0, CUI_MAX(0, st->content_h-st->view_h));
            cui_request_wakeup(ui, 1.0f/60);
        }
        n->paint = paint_band;
        n->flags |= CUI_NF_PAINT_AFTER;
    }
    if (ui->mreleased[0]) ui_band_cancel();
}

/* ---- a scrolling menu follows the keyboard ----
 * CUI highlights the row the arrow keys reach but never scrolls to it, so in a menu that scrolls (a short window) Enter could
 * pick a row nobody sees. menu_rows_begin() names the scrolling column; menu_row() wraps each cui_menu_item with its label, counting rows the
 * way CUI does, and moves the column's scroll target just far enough to show the keyboard's row. */
static cui_id rows_scroll;
static int rows_seen;
static cui_rect hl_row, hl_view;   /* the highlighted row and the scrolling column, last frame they were built */
enum { ROWS_MAX = 16 };
static cui_rect all_rows[ROWS_MAX], all_view;   /* every row of the open menu and its scrolling column (test state) */
static int all_rows_n, hl_index;

void menu_frame_begin(void) {
    memset(&hl_row, 0, sizeof hl_row); memset(&hl_view, 0, sizeof hl_view); memset(all_rows, 0, sizeof all_rows); memset(&all_view, 0, sizeof all_view); all_rows_n = 0; hl_index = -1;
    cascade_depth = -1;
    if (!ctxmenu_is_open(A.ui)) { cascade_close(A.ui, 1); if (shell_session) shell_clear(); }
    sm_result *r;
    while ((r = shellmenu_take()) != NULL) {
        bool used = false;
        if (r->session == shell_session) for (int i = 0; i <= CASCADE_MAX; i++) if (shell_levels[i].token == r->token && shell_levels[i].tries) {
            sm_result *old = shell_levels[i].result; shell_levels[i].result = r; free(old); used = true; break;
        }
        if (!used) free(r);
    }
}

void menu_rows_begin(const char *scroll_id) { rows_scroll = cui_make_id(A.ui, scroll_id); rows_seen = 0; }

bool menu_row(const char *label, bool chosen) {
    cui_ctx *ui = A.ui;
    int index = rows_seen++;
    if (ui->pb_depth <= 0 || !rows_scroll) return chosen;
    cui__menu_nav *nav = cui_state(ui, ui->pb_stack[ui->pb_depth - 1].id ^ 0x4E4156u, sizeof *nav);
    cui_rect row = cui_get_rect(ui, cui_make_id(ui, label)), view = cui_get_rect(ui, rows_scroll);
    if (index < ROWS_MAX) { all_rows[index] = row; all_rows_n = index + 1; }
    all_view = view;
    if (nav->highlight != index) return chosen;
    hl_index = index;
    hl_row = row; hl_view = view;
    if (!nav->keyboard) return chosen;
    if (row.h <= 0 || view.h <= 0) return chosen;
    cui_scroll_state *st = cui_state(ui, rows_scroll, sizeof *st);
    if (row.y < view.y) st->ty = st->y - (view.y - row.y) - 4;
    else if (row.y + row.h > view.y + view.h) st->ty = st->y + (row.y + row.h - view.y - view.h) + 4;
    st->last_activity = ui->time;
    return chosen;
}

/* Test state: where the menu's highlighted row is and the part of the menu that shows rows. */
void menu_snapshot(FILE *f) {
    fprintf(f, ",\"cascades\":[");
    int deepest = ctxmenu_is_open(A.ui) ? cascade_deepest(A.ui) : -1;
    for (int d = 0; d <= deepest; d++) {
        cascade_level *l = cascade + d;
        fprintf(f, "%s{\"highlight\":%d,\"rect\":[%.1f,%.1f,%.1f,%.1f],\"view\":[%.1f,%.1f,%.1f,%.1f],\"rows\":[", d ? "," : "", l->highlight,
            l->rect.x,l->rect.y,l->rect.w,l->rect.h,l->view.x,l->view.y,l->view.w,l->view.h);
        for (int i = 0; i < l->count; i++) {
            cascade_row *r = l->rows + i;
            fprintf(f, "%s{\"label\":\"", i ? "," : "");
            for (const char *c = r->label; *c; c++) { if (*c == '"' || *c == '\\') fputc('\\', f); if ((unsigned char)*c >= 32) fputc(*c, f); }
            fprintf(f, "\",\"id\":%u,\"flags\":%u,\"submenu\":%d,\"icon\":%d,\"icon_gutter\":%d,\"r\":[%.1f,%.1f,%.1f,%.1f]}",r->id,r->flags,r->submenu,r->texture != 0,r->icon_gutter,r->rect.x,r->rect.y,r->rect.w,r->rect.h);
        }
        fputs("]}", f);
    }
    fprintf(f, "],\"shell_session\":%u,\"popup_slots\":%d", shell_session, A.ui->popup_count);
    fprintf(f, ",\"menu_row\":[%.2f,%.2f,%.2f,%.2f],\"menu_view\":[%.2f,%.2f,%.2f,%.2f],\"menu_index\":%d,\"menu_scroll\":[%.2f,%.2f,%.2f,%.2f],\"menu_rows\":[",
            hl_row.x, hl_row.y, hl_row.w, hl_row.h, hl_view.x, hl_view.y, hl_view.w, hl_view.h, hl_index, all_view.x, all_view.y, all_view.w, all_view.h);
    for (int i = 0; i < all_rows_n; i++) fprintf(f, "%s[%.2f,%.2f,%.2f,%.2f]", i ? "," : "", all_rows[i].x, all_rows[i].y, all_rows[i].w, all_rows[i].h);
    fputc(']', f);
}
