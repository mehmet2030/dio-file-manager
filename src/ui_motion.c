#include <windows.h>
#include <limits.h>
#include <cui_internal.h>
#include "ui_motion.h"

ui_motion_sample ui_motion_step(ui_motion *m, uint64_t opening, double now,
                                double duration, float a0, float start_offset,
                                bool enabled) {
    if (m->opening != opening || m->duration == 0) {
        *m = (ui_motion){opening, now, duration};
    }
    if (!enabled || m->duration <= 0 || now >= m->started_at + m->duration) {
        m->duration = -1;
        return (ui_motion_sample){1, 1, 0, false};
    }
    double left = 1 - (now - m->started_at) / m->duration;
    float rest = (float)(left * left * left);
    return (ui_motion_sample){1 - rest, a0 + (1 - a0) * (1 - rest), start_offset * rest, true};
}

static bool enabled = true, forced_off;

bool app_animations(void) { return enabled; }

void ui_motion_settings_changed(cui_ctx *ui) {
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) on = TRUE;
    enabled = !forced_off && on;
    cui_set_reduced_motion(ui, !enabled);
    cui_request_redraw(ui);
}

void ui_motion_init(cui_ctx *ui, bool test_mode) {
    (void)test_mode;
    char value[4];
    forced_off = GetEnvironmentVariableA("DFM_TEST_ANIMATIONS", value, sizeof value) == 3 && !strcmp(value, "off");
    ui_motion_settings_changed(ui);
}

typedef struct {
    int root, panel, first, last;
    cui_id layer;
    cui_popup *popup;
    ui_motion *clock;
    uint64_t *modal_frame;
    float dx, dy, a0, base_x, base_y;
    double duration;
    cui__paint_fn paint;
    void *paint_data;
    bool paint_after, marked;
} entrance;

/* CUI caps popup and modal scopes at 32 and 8. The app builds two inline entrances. */
static entrance entrances[42];
static int count, open_last;
static bool active, strip;

void ui_motion_sync_frame(cui_ctx *ui) {
    count = 0;
    active = strip = false;
    cui_set_reduced_motion(ui, !enabled);
}

static float pause_stock(cui_ctx *ui) {
    float previous = ui->theme.motion;
    ui->theme.motion = 0;
    return previous;
}

static void popup_built(cui_ctx *ui, int i, double duration, float dx, float dy, float a0) {
    cui_id id = ui->nodes[i].id;
    entrance *e = &entrances[count++];
    e->root = e->panel = i;
    e->layer = id;
    e->popup = cui__popup_get(ui, id, false);
    e->clock = cui_state(ui, id ^ 0x4D4F544Eu, sizeof *e->clock);
    e->modal_frame = NULL;
    e->dx = dx;
    e->dy = dy;
    e->a0 = a0;
    e->duration = duration;
    e->marked = false;
}

bool ui_motion_menu_begin(cui_ctx *ui, const char *label, const cui_menu_opts *opts) {
    float motion = pause_stock(ui);
    bool built = cui_menu_begin(ui, label, opts);
    ui->theme.motion = motion;
    if (built) popup_built(ui, cui__current(ui), UI_MOTION_MENU_S, 0, UI_MOTION_PANEL_DY, UI_MOTION_PANEL_A0);
    return built;
}

bool ui_motion_popover_begin(cui_ctx *ui, const char *id, const cui_popover_opts *opts,
                             double duration, float dy) {
    float motion = pause_stock(ui);
    bool built = cui_popover_begin(ui, id, opts);
    ui->theme.motion = motion;
    if (built) popup_built(ui, cui__current(ui), duration, 0, dy, UI_MOTION_PANEL_A0);
    return built;
}

bool ui_motion_popup_begin(cui_ctx *ui, cui_id id, cui_id anchor, int placement,
                           float width, float pad, float gap, bool menu,
                           double duration, float dx, float dy, float a0) {
    float motion = pause_stock(ui);
    bool built = cui__popup_begin(ui, id, anchor, placement, width, pad, gap, menu);
    ui->theme.motion = motion;
    if (built) popup_built(ui, cui__current(ui), duration, dx, dy, a0);
    return built;
}

cui_path_bar_result ui_motion_path_bar(cui_ctx *ui, const char *id, const char *const *segments, int n,
                                       const cui_path_bar_opts *opts) {
    /* The pinned CUI path bar owns the overflow popup and its keyboard navigation. */
    cui_id popup = cui_make_id(ui, id) ^ 0x3011Eu;
    cui_popup *p = cui__popup_get(ui, popup, false);
    float motion = ui->theme.motion;
    if ((p && p->open) || ui->mreleased[CUI_MOUSE_LEFT] ||
        cui_key_pressed(ui, CUI_KEY_ENTER) || cui_key_pressed(ui, CUI_KEY_SPACE))
        ui->theme.motion = 0;
    int before = ui->float_count;
    cui_path_bar_result result = cui_path_bar_ex(ui, id, segments, n, opts);
    ui->theme.motion = motion;
    if (ui->float_count > before) {
        int i = ui->float_roots[ui->float_count - 1];
        if (ui->nodes[i].id == popup) popup_built(ui, i, UI_MOTION_CTX_S, 0, UI_MOTION_POP_DY, UI_MOTION_PANEL_A0);
    }
    return result;
}

typedef struct { ui_motion clock; uint64_t frame; } modal_clock;

static bool modal_begin(cui_ctx *ui, const char *id, bool *open, const void *opts, bool sheet) {
    bool closed = false;
    if (!open) open = &closed;
    cui_id layer = cui_make_id(ui, id) ^ (sheet ? 0x5EE7u : 0xD1A106u);
    modal_clock *state = cui_state(ui, layer ^ 0x4D4F544Eu, sizeof *state);
    float motion = pause_stock(ui);
    /* A caller may omit the dialog entirely between two openings. Reset CUI's was_open in that case too. */
    if (*open && state->frame + 1 != ui->frame) {
        if (sheet) cui_sheet_begin(ui, id, &closed, opts);
        else cui_dialog_begin(ui, id, &closed, opts);
    }
    bool built = sheet ? cui_sheet_begin(ui, id, open, opts) : cui_dialog_begin(ui, id, open, opts);
    ui->theme.motion = motion;
    state->frame = built && *open ? ui->frame : 0;
    if (built) {
        int root = ui->float_roots[ui->float_count - 1], panel = ui->nodes[root].first;
        entrances[count++] = (entrance){.root = root, .panel = panel, .layer = layer, .clock = &state->clock,
            .modal_frame = &state->frame, .dx = sheet ? -ui->nodes[panel].w.value : 0,
            .dy = sheet ? 0 : UI_MOTION_DIALOG_DY, .a0 = sheet ? 1 : UI_MOTION_PANEL_A0,
            .duration = sheet ? UI_MOTION_SHEET_S : UI_MOTION_DIALOG_S};
    }
    return built;
}

bool ui_motion_dialog_begin(cui_ctx *ui, const char *title, bool *open, const cui_dialog_opts *opts) {
    return modal_begin(ui, title, open, opts, false);
}

bool ui_motion_sheet_begin(cui_ctx *ui, const char *id, bool *open, const cui_sheet_opts *opts) {
    return modal_begin(ui, id, open, opts, true);
}

static void modal_closed(cui_ctx *ui) {
    if (!ui->dialog_depth) return;
    cui_id id = ui->dialog_stack[ui->dialog_depth - 1];
    for (int i = count - 1; i >= 0; i--)
        if (entrances[i].modal_frame && entrances[i].layer == id) { *entrances[i].modal_frame = 0; break; }
}

void ui_motion_dialog_end(cui_ctx *ui, bool open) {
    if (!open) modal_closed(ui);
    cui_dialog_end(ui);
}

void ui_motion_sheet_end(cui_ctx *ui, bool open) {
    if (!open) modal_closed(ui);
    cui_sheet_end(ui);
}

enum {
    SCROLL = CUI_NF_SCROLL_X | CUI_NF_SCROLL_Y,
    HIT = CUI_NF_INTERACTIVE | CUI_NF_HIT_OPAQUE | CUI_NF_BLOCKER | CUI_NF_SCROLL_X | CUI_NF_SCROLL_Y,
    CLIP = CUI_NF_CLIP | CUI_NF_SCROLL_X | CUI_NF_SCROLL_Y,
};

static void start_hits(cui_ctx *ui, cui_node *n, void *data) {
    entrance *e = data;
    e->layer = ui->current_layer;
    e->first = ui->hit_count;
    if ((n->flags & HIT) && e->first > 0) {
        cui_hit *last = &ui->hits[e->first - 1];
        if (last->id == n->id && last->layer == ui->current_layer) e->first--;
    }
    if (e->paint && !e->paint_after) e->paint(ui, n, e->paint_data);
}

static void end_hits(cui_ctx *ui, cui_node *n, void *data) {
    (void)n;
    entrance *e = data;
    if (e->paint && e->paint_after) e->paint(ui, &ui->nodes[e->panel], e->paint_data);
    e->last = ui->hit_count;
}

/* Mark the interval in paint order, even when translation culls every row. */
static void mark_hits(cui_ctx *ui, entrance *e) {
    cui_node *n = &ui->nodes[e->panel];
    e->marked = true;
    e->first = e->last = -1;
    e->paint = n->paint;
    e->paint_data = n->paint_data;
    e->paint_after = (n->flags & CUI_NF_PAINT_AFTER) != 0;
    e->base_x = n->tx;
    e->base_y = n->ty;
    n->paint = start_hits;
    n->paint_data = e;
    n->flags = (n->flags | CUI_NF_FLOATING) & ~CUI_NF_PAINT_AFTER;
    cui__open(ui, e->panel);
    int end = cui__absolute(ui, 0, 0, 0, 0, 0);
    cui__close(ui);
    ui->nodes[end].flags |= CUI_NF_OVERLAY;
    ui->nodes[end].paint = end_hits;
    ui->nodes[end].paint_data = e;
}

static ui_motion_sample sample(cui_ctx *ui, ui_motion *m, uint64_t opening, double duration, float a0) {
    strip |= m->opening != opening || m->duration >= 0;
    ui_motion_sample s = ui_motion_step(m, opening, cui_time(ui), duration, a0, 1, enabled);
    active |= s.active;
    return s;
}

ui_motion_sample ui_motion_inline_begin(cui_ctx *ui, ui_motion *m, uint64_t opening,
                                        double duration, float a0, float dx, float dy) {
    ui_motion_sample s = sample(ui, m, opening, duration, a0);
    int i = cui__current(ui);
    ui->nodes[i].opacity = s.alpha;
    ui->nodes[i].scale = 1;
    if (s.active && (dx || dy)) {
        entrance *e = &entrances[count++];
        *e = (entrance){.root = -1, .panel = i, .dx = dx * s.offset, .dy = dy * s.offset};
    }
    return s;
}

void ui_motion_discard_only_child(cui_ctx *ui, int focus_start) {
    cui_node *child = &ui->nodes[cui__current(ui)];
    cui_node *parent = &ui->nodes[child->parent];
    parent->first = parent->last = -1;
    parent->child_count = 0;
    for (int i = focus_start; i < ui->focus_count; i++) {
        cui_id id = ui->focus_order[i];
        if (ui->focus == id) { ui->focus = 0; ui->edit = NULL; }
        if (ui->active == id) ui->active = 0;
    }
    ui->focus_count = focus_start;
    strip = true;
}

/* The actual flip/clamp is known after layout and before the floats paint. */
static void orient_popups(cui_ctx *ui, cui_node *root, void *data) {
    (void)root; (void)data;
    for (int i = 0; i < count; i++) {
        entrance *e = &entrances[i];
        if (!e->popup || !e->marked || !e->dy) continue;
        cui_node *n = &ui->nodes[e->panel];
        cui_rect anchor = cui_get_rect(ui, n->anchor);
        bool above = e->popup->at_mouse ? n->rect.y + .5f < n->fy : n->rect.y + .5f < anchor.y;
        if (above) n->ty = -n->ty;
    }
}

static void discard_focus(cui_ctx *ui, cui_id layer) {
    int kept = 0;
    for (int i = 0; i < ui->focus_count; i++) {
        cui_id id = ui->focus_order[i];
        if (ui->focus_layers[i] == layer) {
            if (ui->focus == id) { ui->focus = 0; ui->edit = NULL; }
            if (ui->active == id) ui->active = 0;
        } else {
            ui->focus_layers[kept] = ui->focus_layers[i];
            ui->focus_order[kept++] = id;
        }
    }
    ui->focus_count = kept;
}

static bool discard_closed(cui_ctx *ui) {
    bool discard = false;
    for (int i = 0; i < count; i++) {
        entrance *e = &entrances[i];
        if (e->root < 0) continue;
        cui_node *root = &ui->nodes[e->root];
        cui_popup *p = e->popup;
        if (p ? (!p->open || p->id != e->layer || p->z != root->z) : !*e->modal_frame) {
            root->z = INT_MIN;
            discard = true;
        }
    }
    if (discard) {
        int kept = 0;
        ui->modal_layer = 0; ui->modal_z = 0;
        for (int k = 0; k < ui->float_count; k++) {
            int root = ui->float_roots[k], j = root;
            while (j >= 0 && ui->nodes[j].z != INT_MIN) j = ui->nodes[j].parent;
            cui_node *n = &ui->nodes[root];
            if (j < 0) {
                ui->float_roots[kept] = root;
                n->root_index = kept++;
                if ((n->flags & CUI_NF_BLOCKER) && n->z > ui->modal_z) {
                    ui->modal_layer = n->id ^ 0x5C819u;
                    ui->modal_z = n->z;
                }
                continue;
            }
            cui_id layer = n->id ^ ((n->flags & CUI_NF_BLOCKER) ? 0x5C819u : 0);
            cui_popup *p = cui__popup_get(ui, layer, false);
            if (!p || !p->open || p->z == n->z) {
                if (p) { p->open = false; p->s = (cui_spring){0}; }
                discard_focus(ui, layer);
            }
            n->z = INT_MIN;
        }
        ui->float_count = kept;
    }
    return discard;
}

bool ui_motion_finish_frame(cui_ctx *ui) {
    bool discard = discard_closed(ui);
    int open = 0;
    for (int i = 0; i < count; i++) {
        entrance *e = &entrances[i];
        if (e->root < 0) {
            mark_hits(ui, e);
            ui->nodes[e->panel].tx += e->dx;
            ui->nodes[e->panel].ty += e->dy;
            continue;
        }
        cui_node *root = &ui->nodes[e->root];
        if (root->z == INT_MIN) continue;
        open++;
        ui_motion_sample s = sample(ui, e->clock, (uint64_t)root->z, e->duration, e->a0);
        if (!s.active) continue;
        if (e->dx || e->dy) mark_hits(ui, e);
        cui_node *panel = &ui->nodes[e->panel];
        panel->scale = 1;
        panel->opacity = s.alpha;
        panel->tx += e->dx * s.offset;
        panel->ty += (e->popup ? -e->dy : e->dy) * s.offset;
        if (!e->popup) ui->nodes[e->root].bg = cui_alpha(ui->nodes[e->root].bg, s.t);
        else if (e->dy) ui->nodes[0].paint = orient_popups;
    }
    if (active) cui_request_redraw(ui);
    strip |= open != open_last || discard;
    open_last = open;
    return strip;
}

static void settled_hits(cui_ctx *ui, int i, cui_rect clip) {
    cui_node *n = &ui->nodes[i];
    cui_rect r = n->rect;
    cui_rect visible = cui__rect_intersect(cui__xform_rect(ui, r), clip);
    if (!(n->flags & CUI_NF_FLOATING) && (visible.w <= 0 || visible.h <= 0) && r.w && r.h) return;
    bool transformed = n->tx || n->ty || n->scale != 1;
    if (transformed) {
        cui__push_xform(ui, n->scale, r.x + r.w * .5f, r.y + r.h * .5f, 1, n->tx, n->ty);
        visible = cui__rect_intersect(cui__xform_rect(ui, r), clip);
    }
    if (n->flags & HIT)
        cui__paint_add_hit(ui, n->id, n->flags & CUI_NF_BLOCKER ? r : visible, n->flags);
    cui_rect inner = n->flags & CLIP ? visible : clip;
    for (int pass = 0; pass < 4; pass++) {
        bool absolute = pass == 0 || pass == 3;
        unsigned late = absolute ? CUI_NF_OVERLAY : CUI_NF_ON_TOP;
        for (int c = absolute ? n->abs_first : n->first; c >= 0; c = ui->nodes[c].next)
            if (!!(ui->nodes[c].flags & late) == (pass >= 2)) settled_hits(ui, c, inner);
    }
    if ((n->flags & SCROLL) && n->content_h > r.h + .5f) {
        cui_rect bar = {r.x + r.w - 12, r.y, 12, r.h};
        cui__paint_add_hit(ui, n->id ^ 0x5C5C5C5Cu, cui__rect_intersect(cui__xform_rect(ui, bar), clip), CUI_NF_INTERACTIVE);
    }
    if (transformed) cui__pop_xform(ui);
}

void ui_motion_post_frame(cui_ctx *ui) {
    /* CUI handles toast releases in end_frame. Drop the ended press before the next input. */
    if (!ui->mdown[CUI_MOUSE_LEFT]) ui->active = 0;
    /* CUI swaps hits into prev_hits at the NEXT begin_frame. Edit the just-painted buffer. */
    for (;;) {
        entrance *e = NULL;
        for (int i = 0; i < count; i++)
            if (entrances[i].marked && entrances[i].last >= 0 &&
                (!e || entrances[i].first > e->first)) e = &entrances[i];
        if (!e) break;
        int tail = ui->hit_count - e->last;
        size_t bytes = (size_t)tail * sizeof(cui_hit);
        cui_hit *saved = cui__frame_alloc(ui, bytes);
        memcpy(saved, ui->hits + e->last, bytes);
        cui_rect clip = {0, 0, ui->vw, ui->vh};
        for (int p = e->panel; !(ui->nodes[p].z || p == 0);) {
            p = ui->nodes[p].parent;
            if (ui->nodes[p].flags & CLIP) clip = cui__rect_intersect(clip, ui->nodes[p].rect);
        }
        ui->current_layer = e->layer;
        ui->hit_count = e->first;
        cui_node *panel = &ui->nodes[e->panel];
        float tx = panel->tx, ty = panel->ty;
        panel->tx = e->base_x;
        panel->ty = e->base_y;
        settled_hits(ui, e->panel, clip);
        panel->tx = tx;
        panel->ty = ty;
        CUI__GROW(ui, ui->hits, ui->hit_count, ui->hit_cap, tail);
        memcpy(ui->hits + ui->hit_count, saved, bytes);
        for (int i = 0; i < tail; i++) ui->hits[ui->hit_count + i].order = ui->hit_count + i + 1;
        ui->hit_count += tail;
        ui->current_layer = 0;
        e->marked = false;
    }
}

void ui_motion_frame_log(cui_ctx *ui, FILE *log, unsigned frame) {
    fprintf(log, "M %u\n", frame);
    for (int i = 0; i < count; i++) {
        entrance *e = &entrances[i];
        if (e->root < 0 || ui->nodes[e->root].z == INT_MIN) continue;
        cui_node *n = &ui->nodes[e->panel];
        cui_rect r = n->rect;
        fprintf(log, "E %u %.0f %.3f %.3f %.2f %.2f %.2f %.2f %.2f %.2f\n", frame, e->duration * 1000,
                n->scale, n->opacity, n->tx, n->ty, r.x, r.y, r.w, r.h);
    }
}
