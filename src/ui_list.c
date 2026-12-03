/* The list view: CUI's data grid. Columns depend on the place: folders show Name, Size, Modified, Type;
 * Recent and Starred add Location; Trash shows Name, Original Location, Date Deleted, Size. The last column
 * of folders, Recent and Starred is the star toggle. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"
#include "cui_internal.h"

enum { C_NAME, C_LOC, C_SIZE, C_TIME, C_TYPE, C_STAR };
enum { DETAILS_ROW_H = 36 };

typedef struct colset { cui_grid_column cols[6]; int kind[6]; int n; } colset;

static int sort_key_of(int kind) {
    return kind == C_NAME ? FS_SORT_NAME : kind == C_SIZE ? FS_SORT_SIZE : kind == C_TIME ? FS_SORT_MODIFIED : kind == C_TYPE ? FS_SORT_TYPE : -1;
}

static void add_col(colset *s, int kind, const char *title, float w, cui_text_align al, int prio) {
    s->cols[s->n] = (cui_grid_column){ title, w, al, sort_key_of(kind) >= 0, kind == C_STAR, prio };
    s->kind[s->n++] = kind;
}

static void columns_for(colset *s) {
    memset(s, 0, sizeof *s);
    if (A.loc == LOC_TRASH) {
        add_col(s, C_NAME, "Name", 300, CUI_TEXT_LEFT, 0);
        add_col(s, C_LOC, "Original Location", 260, CUI_TEXT_LEFT, 1);
        add_col(s, C_TIME, "Date Deleted", 160, CUI_TEXT_LEFT, 0);
        add_col(s, C_SIZE, "Size", 100, CUI_TEXT_RIGHT, 2);
    } else if (A.loc == LOC_FRESH) {
        enum { FILES = 64, SIZE = 88, STARTED = 96 };
        float width = A.content_w - 4;
        float folder = fminf(200, fmaxf(96, floorf(width * 0.24f)));
        float spare = width - folder - 248;
        float stats = spare >= FILES + SIZE + STARTED ? FILES + SIZE + STARTED :
                      spare >= FILES + STARTED ? FILES + STARTED : spare >= STARTED ? STARTED : 0;
        add_col(s, C_NAME, "Folder", folder, CUI_TEXT_LEFT, 0);
        add_col(s, C_LOC, "Location", width - folder - stats, CUI_TEXT_LEFT, 0);
        add_col(s, C_TYPE, "Files", FILES, CUI_TEXT_RIGHT, 2);
        add_col(s, C_SIZE, "Size", SIZE, CUI_TEXT_RIGHT, 3);
        add_col(s, C_TIME, "Started", STARTED, CUI_TEXT_LEFT, 1);
    } else if (A.loc == LOC_FOLDER && !A.searching) {
        add_col(s, C_NAME, "Name", 380, CUI_TEXT_LEFT, 0);
        add_col(s, C_SIZE, "Size", 100, CUI_TEXT_RIGHT, 1);
        add_col(s, C_TIME, "Modified", 140, CUI_TEXT_LEFT, 2);
        add_col(s, C_TYPE, "Type", 120, CUI_TEXT_LEFT, 3);
        add_col(s, C_STAR, "", 44, CUI_TEXT_CENTER, 0);
    } else {
        add_col(s, C_NAME, "Name", 300, CUI_TEXT_LEFT, 0);
        add_col(s, C_LOC, "Location", A.searching ? 200.0f : 230.0f, CUI_TEXT_LEFT, 2);
        add_col(s, C_SIZE, "Size", 100, CUI_TEXT_RIGHT, 1);
        add_col(s, C_TIME, A.loc == LOC_RECENT ? "Opened" : "Modified", 140, CUI_TEXT_LEFT, 0);
        add_col(s, C_TYPE, "Type", 110, CUI_TEXT_LEFT, 3);
        add_col(s, C_STAR, "", 44, CUI_TEXT_CENTER, 0);
    }
}

typedef struct star_paint { bool starred, show, hot; } star_paint;

static void paint_star(cui_ctx *ui, cui_rect r, void *user) {
    const star_paint *p = user;
    float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
    if (p->starred) ui_draw_star(ui, cx, cy, 8.5f, CUI_COLOR_WARNING);
    else if (p->show) cui_draw_icon(ui, CUI_ICON_STAR, (cui_rect){ cx - 8, cy - 8, 16, 16 }, 16, p->hot ? CUI_COLOR_FOREGROUND : CUI_COLOR_TEXT_MUTED);
}

static bool star_hot_now, star_hot_prev;   /* the pointer was over a star button: a click there is not a double click */

/* Where each row's icon and name text sit (window px), as laid out last frame: a press there is an item press,
 * a press elsewhere on the row starts the selection box (ui_band_begin). */
enum { SPAN_N = 128 };
static struct { int row; float x0, x1; } name_span[SPAN_N];

bool ui_list_content_at(int row, float x) {   /* x: window px */
    if (star_hot_prev) return true;
    if (row < 0) return false;
    int s = row % SPAN_N;
    return name_span[s].row == row + 1 && x >= name_span[s].x0 && x < name_span[s].x1;
}

static void fit_location(const char *path, float width, float size, char *fit, size_t cap) {
    const char *leaf = strrchr(path, '\\');
    if (!leaf) { ui_fit_name(path, width, size, fit); return; }
    const char *head = strchr(path, '\\');
    for (int i = 0; i < 2 && head < leaf; i++) head = strchr(head + 1, '\\');
    const char *gap = head == leaf ? "\\" : "\\\xE2\x80\xA6\\";
    snprintf(fit, cap, "%.*s%s%s", (int)(head - path), path, gap, leaf + 1);
    if (ui_body_text_w(fit) <= width) return;

    gap = "\\\xE2\x80\xA6\\";
    char start[FS_PATH_MAX], end[FS_PATH_MAX + 3];
    float room = width - ui_body_text_w(gap);
    float leaf_w = ui_body_text_w(leaf + 1);
    float start_min = fminf(80, room * .5f);
    float start_room = room - fminf(leaf_w, room - start_min);
    int kept = 0;
    while (path + kept < head) {
        int next = kept + 1;
        while (((unsigned char)path[next] & 0xC0) == 0x80) next++;
        memcpy(start + kept, path + kept, (size_t)(next - kept));
        start[next] = 0;
        if (ui_body_text_w(start) > start_room) break;
        kept = next;
    }
    start[kept] = 0;
    float leaf_room = room - ui_body_text_w(start);
    const char *last = leaf + 1;
    if (leaf_w > leaf_room) { ui_fit_name(last, leaf_room, size, end); last = end; }
    snprintf(fit, cap, "%s%s%s", start, gap, last);
}

static void fresh_location(cui_ctx *ui, int row, bool hovered, const char *path) {
    cui_data_grid_cell(ui);
    cui_id id = cui_box_begin(ui, &(cui_box){ .id = "location", .dir = CUI_ROW, .align = CUI_ALIGN_CENTER,
                                            .width = CUI_FILL, .height = CUI_FILL });
    cui_rect cell = cui_get_rect(ui, id);
    char fit[FS_PATH_MAX + 9];
    if (cell.w <= 0) cui_request_redraw(ui);   /* the first layout gives this row its text width */
    bool cut = cell.w > 0 && ui_body_text_w(path) > cell.w;
    if (cut) fit_location(path, cell.w, cui_theme_get(ui)->text_body, fit, sizeof fit);
    cui_text(ui, cut ? fit : path, .nowrap = true, .line_height = 1.3f, .direction = CUI_DIRECTION_LTR);
    cui_box_end(ui);
    cui_vec2 m = cui_mouse_pos(ui);
    bool hot = hovered && m.x >= cell.x && m.x < cell.x + cell.w && !cui_mouse_down(ui, CUI_MOUSE_LEFT);
    ui_location_tooltip(ui, 0x7C300000u + (cui_id)row, cut && hot ? path : NULL, cell);
}

static void list_cell_text(cui_ctx *ui, const char *text, bool right, float alpha) {
    if (alpha >= 0.999f) { cui_data_grid_cell_text(ui, text); return; }
    cui_data_grid_cell(ui);
    cui_color c = cui_alpha(cui_color_of(ui, CUI_COLOR_FOREGROUND), alpha);
    cui_text(ui, text ? text : "", .nowrap = true, .tabular = right, .line_height = 1.3f,
             .align = right ? CUI_TEXT_RIGHT : CUI_TEXT_LEFT, .width = right ? CUI_FILL : CUI_FIT, .color = c);
}

float ui_list_row_y(int row) { return DETAILS_ROW_H * (float)row; }

typedef struct { ui_art art; float alpha; } list_icon_paint;
static void paint_list_icon(cui_ctx *ui, cui_node *n, void *data) {
    const list_icon_paint *p = data;
    ui_draw_art_fit(ui, &p->art, n->rect.x + n->rect.w * 0.5f, n->rect.y + n->rect.h * 0.5f, 16.0f, 0, p->alpha);
}
/* Non-interactive 16x16 leaf matching cui_icon layout so it never steals hover, clicks or drag from the row. */
static void draw_list_icon(cui_ctx *ui, const ui_art *art, float alpha) {
    int i = cui__leaf(ui, 0, CUI_PX(16), CUI_PX(16));
    cui_node *n = &ui->nodes[i];
    n->self_align = CUI_ALIGN_CENTER;
    list_icon_paint *p = cui__frame_alloc(ui, sizeof *p);
    if (!p) return;
    *p = (list_icon_paint){ *art, alpha };
    n->paint = paint_list_icon;
    n->paint_data = p;
}

void ui_list_view(void) {
    cui_ctx *ui = A.ui;
    unsigned nav = A.nav_gen;
    A.cols = 1; A.cell_h = DETAILS_ROW_H;
    colset cs;
    columns_for(&cs);
    const char *id = ui_list_id();
    static float fresh_width;
    if (A.loc == LOC_FRESH && fresh_width != A.content_w) {
        /* Keep manual divider changes until the pane itself changes size. */
        fresh_width = A.content_w;
        float *widths = cui_state(ui, cui_make_id(ui, id), cs.n * sizeof *widths);
        for (int c = 0; c < cs.n; c++) widths[c] = cs.cols[c].width;
    }
    int cur = 0;
    for (int i = 0; i < cs.n; i++) if (sort_key_of(cs.kind[i]) == A.sort_key) cur = i;
    cui_table_sort sort = { cur, A.sort_desc };
    int first, last, star_click = -1;
    star_hot_prev = star_hot_now; star_hot_now = false;
    bool reset = A.reset_scroll;   /* a new listing starts at the top: the rows built last are not the ones in view */
    if (reset) { ui_list_scroll_to("list", 0); A.reset_scroll = false; }
    if (A.reveal1) {   /* an item chosen by a program: in view, centred when it is off screen */
        int idx = A.reveal1 - 1;
        A.reveal1 = 0;
        float view_h = A.content_h > 50 ? A.content_h : 400;
        if (reset || idx < A.first_row || idx >= A.last_row - 1)
            ui_list_scroll_to("list", (ui_list_row_y(idx) + ui_list_row_y(idx + 1) - view_h + 40.0f) / 2);
    }
    cui_grid_opts options = { .row_height = DETAILS_ROW_H, .selected = A.sel, .hide_checkboxes = true,
                              .sort = &sort, .cursor = &A.cursor, .anchor = &A.anchor };
    if (cui_data_grid_begin_ex(ui, id, cs.cols, cs.n, A.vis_n, &first, &last, &options)) {
        A.first_row = first; A.last_row = last;
        A.hover = -1;   /* this frame's rows set it; a hover left from an earlier frame would send a background drop into that folder */
        ui_band_begin();
        ui_thumb_begin();
        for (int r = first; r < last; r++) {
            const fs_entry *e = app_item(r);
            if (cui_data_grid_row(ui, r)) {
                double now = cui_time(ui);
                if (r == A.last_click_idx && now - A.last_click_t < 0.45 && !star_hot_prev && !(cui_key_mods(ui) & (CUI_MOD_SHIFT | CUI_MOD_CTRL))) {
                    A.last_click_idx = -1;
                    app_open_vis(r);
                    break;
                }
                A.last_click_idx = r;
                A.last_click_t = now;
            }
            bool row_hot = ctxmenu_row_hovered(ui);
            if (row_hot) A.hover = r;
            cui_rect row_r = ctxmenu_row_rect(ui);
            if (r == first) A.first_rect = row_r;
            if (row_hot && cui_mouse_clicked(ui, CUI_MOUSE_RIGHT)) { if (!A.sel[r]) app_select_only(r); A.cursor = r; A.ctx_item = true; }
            const char *name = app_item_name(r);
            const char *gh = ui_ghost_for(name);
            float ia = ui_icon_alpha(e->flags), ta = ui_text_alpha(e->flags, A.sel[r]);
            cui_color name_c = cui_color_of(ui, CUI_COLOR_FOREGROUND);
            if (ta < 0.999f) name_c = cui_alpha(name_c, ta);
            cui_color icon_c = ui_icon_ink(ui, ui_kind_color(e->kind), 4.5f);
            if (ia < 0.999f) icon_c = cui_alpha(icon_c, ia);
            for (int c = 0; c < cs.n; c++) {
                char buf[FS_PATH_MAX];
                switch (cs.kind[c]) {
                case C_NAME: {
                    cui_data_grid_cell(ui);
                    cui_id name_id = cui_box_begin(ui, &(cui_box){ .id = "name", .dir = CUI_ROW, .width = CUI_FILL, .height = CUI_FILL, .gap = 8, .align = CUI_ALIGN_CENTER });
                    ui_art art;
                    if (!(e->flags & FS_DIR) && ui_file_art_lookup(r, 16.0f, false, &art) == UI_ART_ICON && art.tex)
                        draw_list_icon(ui, &art, ia);
                    else
                        cui_icon(ui, ui_kind_icon(e->kind), 16, icon_c);
                    {
                        if (!gh) cui_text(ui, name, .nowrap = true, .width = CUI_FILL, .color = name_c, .direction = CUI_DIRECTION_LTR);
                        else {   /* the grey suggestion follows the name; a click on it edits it */
                            cui_text(ui, name, .nowrap = true, .color = name_c, .direction = CUI_DIRECTION_LTR);
                            cui_text(ui, gh, .nowrap = true, .width = CUI_FILL, .color = cui_alpha(cui_color_of(ui, CUI_COLOR_FOREGROUND), 0.45f), .direction = CUI_DIRECTION_LTR);
                            ui_ghost_hit(gh, cui_last_rect(ui));
                        }
                    }
                    cui_box_end(ui);
                    {   /* last frame's layout: the icon and the name text are the part of the row that is not blank */
                        cui_rect nr = cui_get_rect(ui, name_id);
                        float full = 16 + 8 + ui_body_text_w(name);
                        if (nr.w > 0) {
                            int s = r % SPAN_N;
                            name_span[s].row = r + 1; name_span[s].x0 = nr.x; name_span[s].x1 = nr.x + (full < nr.w ? full : nr.w);
                        }
                        /* a press on the icon or the name drags the selection; the rest of the row is the selection box */
                        if (row_hot && cui_mouse_clicked(ui, CUI_MOUSE_LEFT) && !star_hot_prev && ui_list_content_at(r, cui_mouse_pos(ui).x)) dnd_press(r);
                    }
                    break;
                }
                case C_LOC:
                    if (A.searching) search_location_text(r, buf, sizeof buf); else view_location_text(r, buf, sizeof buf);
                    if (A.loc == LOC_FRESH) fresh_location(ui, r, row_hot, buf);
                    else list_cell_text(ui, buf, false, ta);
                    break;
                case C_SIZE:
                    if (A.loc == LOC_FRESH) { fs_format_size(buf, sizeof buf, e->size); cui_data_grid_cell_text(ui, buf); }   /* the group's own new bytes, not the folder's size */
                    else if (e->flags & FS_DIR) {
                        int sk = sizes_cell(e, app_item_name(r), buf, sizeof buf);
                        if (sk == 1) list_cell_text(ui, buf, true, ta);
                        else if (sk == 2) { cui_data_grid_cell(ui); cui_text(ui, "\xE2\x80\xA6", .color = CUI_COLOR_TEXT_MUTED, .align = CUI_TEXT_RIGHT, .width = CUI_FILL); }
                        else cui_data_grid_cell_text(ui, "");
                    } else if (e->flags & FS_INCOMING) list_cell_text(ui, "Copying...", true, ta);
                    else { fs_format_size(buf, sizeof buf, e->size); list_cell_text(ui, buf, true, ta); }
                    break;
                case C_TIME:
                    fs_format_time(buf, sizeof buf, e->mtime);
                    list_cell_text(ui, buf, false, ta);
                    break;
                case C_TYPE:
                    if (A.loc == LOC_FRESH) { snprintf(buf, sizeof buf, "%s", fs_extra(A.list, e->id_off)); cui_data_grid_cell_text(ui, buf); }
                    else list_cell_text(ui, fs_kind_name(e->kind), false, ta);
                    break;
                case C_STAR: {
                    cui_data_grid_cell(ui);
                    cui_push_id_int(ui, r);
                    star_paint sp = { app_is_starred(r), row_hot || A.sel[r], false };
                    cui_canvas_result sc = cui_canvas(ui, "star", CUI_PX(30), CUI_PX(30), paint_star, &sp, sizeof sp);
                    if (sc.hovered) star_hot_now = true;
                    if (sc.clicked) star_click = r;
                    cui_pop_id(ui);
                    break;
                }
                }
            }
        }
        ui_thumb_end();
        cui_data_grid_end(ui);
    }
    if (star_click >= 0) app_star_toggle_row(star_click);
    int nk = sort_key_of(cs.kind[sort.column < cs.n ? sort.column : 0]);
    if (A.nav_gen == nav && nk >= 0 && (nk != A.sort_key || sort.descending != A.sort_desc)) app_set_sort(nk, sort.descending);
}

/* Loading placeholders for Details: the frame and header of the real grid, then rows of 36 px with a square and a bar in the
 * Name column and a bar in each other column. The columns are those of ui_list_view, and drop by priority as its grid does. */
void ui_list_skeleton(void) {
    cui_ctx *ui = A.ui;
    colset cs;
    columns_for(&cs);
    bool hide[6] = { false };
    float total = 0;
    for (int i = 0; i < cs.n; i++) total += cs.cols[i].width;
    for (int shown = cs.n; total > A.content_w - 2 && shown > 1; shown--) {
        int h = -1;
        for (int i = 0; i < cs.n; i++)
            if (!hide[i] && cs.cols[i].priority > 0 && (h < 0 || cs.cols[i].priority >= cs.cols[h].priority)) h = i;
        if (h < 0) break;
        hide[h] = true;
        total -= cs.cols[h].width;
    }
    int rows = (int)ceilf((A.content_h - 40) / 36.0f);
    if (rows > 40) rows = 40;
    float sm = cui_theme_get(ui)->text_sm;
    cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .bg = CUI_COLOR_SURFACE, .border = 1, .radius = cui_theme_get(ui)->radius_control, .clip = true, .gap = 0) {
        cui_row(ui, .width = CUI_FILL, .height = CUI_PX(40), .bg = CUI_COLOR_SURFACE_MUTED, .align = CUI_ALIGN_CENTER) {
            for (int c = 0; c < cs.n; c++) {
                if (hide[c]) continue;
                bool last = cs.kind[c] == C_STAR;
                cui_row(ui, .width = last ? CUI_FILL : CUI_PX(cs.cols[c].width), .height = CUI_FILL, .align = CUI_ALIGN_CENTER, .pad_x = 12) {
                    if (cs.cols[c].title[0])
                        cui_text(ui, cs.cols[c].title, .font = CUI_FONT_MEDIUM, .size = sm, .color = CUI_COLOR_TEXT_SECONDARY, .nowrap = true,
                                 .align = cs.cols[c].align, .width = CUI_FILL);
                }
            }
        }
        cui_box(ui, .width = CUI_FILL, .height = CUI_PX(1), .bg = CUI_COLOR_BORDER) {}
        cui_skeleton_group(ui) {
            cui_column(ui, .width = CUI_FILL, .gap = 0) {
                for (int r = 0; r < rows; r++) {
                    cui_row(ui, .width = CUI_FILL, .height = CUI_PX(36), .align = CUI_ALIGN_CENTER) {
                        for (int c = 0; c < cs.n; c++) {
                            if (hide[c]) continue;
                            float w = cs.cols[c].width, pct = 0.5f + 0.01f * (float)((r * 7) % 21);
                            if (cs.kind[c] == C_STAR) { cui_gap(ui, 0); continue; }
                            cui_row(ui, .width = CUI_PX(w), .height = CUI_FILL, .align = CUI_ALIGN_CENTER, .gap = 8, .pad_x = 12,
                                    .justify = cs.cols[c].align == CUI_TEXT_RIGHT ? CUI_JUSTIFY_END : CUI_JUSTIFY_START) {
                                if (cs.kind[c] == C_NAME) {
                                    cui_skeleton(ui, CUI_PX(16), 16);
                                    cui_skeleton(ui, CUI_PX((w - 24 - 24) * pct), 10);
                                } else {
                                    float bar = cs.kind[c] == C_SIZE ? 40 : (w - 24) * (0.4f + 0.01f * (float)((r * 5) % 31));
                                    cui_skeleton(ui, CUI_PX(bar), 10);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
