/* What grew: in a fixed drive's sidebar row, a lighter part of the usage bar and a "+18.4 GB" chip; a click opens a popover with the
 * folders that hold the growth, and a click on one of them opens it. Nothing is drawn while a drive has under 100 MB of growth or no
 * snapshot yet (growth.c decides). The numbers come from growth.c once a frame (a lock and a few additions); the rows only while the popover is open. */
#include "ui.h"
#include "growth.h"
#include <windows.h>
#include <string.h>
#include <time.h>

#define CHIP_H 20.0f

typedef struct { bool on, net; char text[24]; float w; int64_t bytes; int slot; } chipinfo;
static struct {
    chipinfo c[26];
    cui_rect chip[26], seg[26];   /* drawn last frame, for the test state */
    bool hover[26];
    int pop;                      /* drive index 0..25 whose popover is open, -1 none */
    growth_view v;                /* the open popover's rows */
    cui_rect row[GROWTH_ROWS];    /* their buttons, last frame */
    int rows_n;
    char pop_since[64];
} S = { .pop = -1 };

static FILE *paint_log;
static uint32_t logged_chips;

void ui_growth_test_log(const char *path) {
    if (path) paint_log = fopen(path, "w");
}

static int slot(const fs_drive *d) { int k = d->root[0] - 'A'; return k >= 0 && k < 26 ? k : 25; }

static void day_text(int64_t t, char *out, size_t cap) {
    static const char *const M[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    time_t tt = (time_t)t; struct tm lt;
    if (localtime_s(&lt, &tt)) { snprintf(out, cap, "?"); return; }
    snprintf(out, cap, "%s %d", M[lt.tm_mon % 12], lt.tm_mday);
}

static void paint_chip(cui_ctx *ui, cui_rect r, void *user) {
    const chipinfo *c = user;
    if (paint_log && !(logged_chips & (1u << c->slot))) {
        fprintf(paint_log, "%c %llu\n", 'A' + c->slot, (unsigned long long)GetTickCount64());
        fflush(paint_log);
        logged_chips |= 1u << c->slot;
    }
    cui_color ink = ui_icon_ink(ui, cui_color_of(ui, CUI_COLOR_ACCENT), 4.5f);
    cui_text_metrics m = cui_measure_text(ui, CUI_FONT_MEDIUM, 12, c->text, (int)strlen(c->text));
    cui_draw_text(ui, CUI_FONT_MEDIUM, 12, (cui_vec2){ r.x + (r.w - m.width) / 2, r.y + (r.h - m.line_height) / 2 }, ink, c->text, (int)strlen(c->text));
}
static void paint_chip_hover(cui_ctx *ui, cui_rect r, void *user) {
    cui_draw_rect(ui, r, CUI_CORNERS(6), cui_alpha(cui_color_of(ui, CUI_COLOR_ACCENT), 0.16f));
    paint_chip(ui, r, user);
}
typedef struct { cui_color fill; } segpaint;
static void paint_seg(cui_ctx *ui, cui_rect r, void *user) {
    const segpaint *s = user;
    cui_draw_rect(ui, (cui_rect){ r.x, r.y + (r.h - 3) / 2, r.w, 3 }, CUI_CORNERS(1.5f), s->fill);
}

/* Before the drive's label: the chip's width (0: nothing is drawn for this drive), so the label can leave it room. */
float ui_growth_prepare(const fs_drive *d) {
    chipinfo *c = &S.c[slot(d)];
    growth_view v; char sz[24];
    memset(c, 0, sizeof *c);
    if (d->type != 3 /* DRIVE_FIXED */ || !d->total || d->root[0] < 'A' || d->root[0] > 'Z' || !growth_total(d->root[0], growth_now(), &v)) return 0;
    fs_format_size(sz, sizeof sz, (uint64_t)v.bytes);
    snprintf(c->text, sizeof c->text, "+%s", sz);
    c->on = true; c->net = v.net; c->bytes = v.bytes;
    c->slot = slot(d);
    c->w = cui_measure_text(A.ui, CUI_FONT_MEDIUM, 12, c->text, (int)strlen(c->text)).width + 12;
    return c->w;
}

static void left_trim(const char *p, char *out, size_t cap) {   /* a long path keeps its end: "…\Local\Temp\pip" */
    size_t n = strlen(p);
    if (n <= 34) { snprintf(out, cap, "%s", p); return; }
    const char *q = p + n - 32;
    while ((*q & 0xC0) == 0x80) q++;
    const char *bs = strchr(q, '\\');
    if (bs && bs - q < 12) q = bs + 1;
    snprintf(out, cap, "\xE2\x80\xA6\\%s", q);
}

static void popover(const fs_drive *d, int L) {
    cui_ctx *ui = A.ui;
    growth_view *v = &S.v;
    if (!growth_rows(d->root[0], growth_now(), v)) { S.pop = -1; cui_popover_close(ui, "growth"); return; }
    char big[32], sz[24], base[24];
    fs_format_size(sz, sizeof sz, (uint64_t)v->bytes);
    snprintf(big, sizeof big, "+%s", sz);
    day_text(v->base, base, sizeof base);
    if (v->net) snprintf(S.pop_since, sizeof S.pop_since, "since %s", base);
    else snprintf(S.pop_since, sizeof S.pop_since, "new files, last 7 days");
    S.rows_n = 0;
    int pick = -1;   /* a click closes the popover after its scopes have ended */
    cui_popover_open(ui, "growth");
    if (cui_popover_begin(ui, "growth", &(cui_popover_opts){ .placement = CUI_PLACE_RIGHT_START, .width = 360, .pad = 16 })) {
        cui_column(ui, .width = CUI_FILL, .gap = 16) {
            cui_column(ui, .width = CUI_FILL, .gap = 4) {
                cui_text(ui, big, .size = 28, .font = CUI_FONT_MEDIUM);
                cui_text(ui, S.pop_since, .color = CUI_COLOR_TEXT_SECONDARY);
            }
            cui_column(ui, .width = CUI_FILL, .gap = 8) {
                int64_t top = v->n ? v->rows[0].bytes : 1;
                for (int i = 0; i < v->n; i++) {
                    char label[420], amt[32], full[420];
                    if (v->rows[i].path[0]) left_trim(v->rows[i].path, label, sizeof label);
                    else snprintf(label, sizeof label, "Other folders on %c:", d->root[0]);
                    snprintf(full, sizeof full, "%s%s", d->root, v->rows[i].path);
                    fs_format_size(sz, sizeof sz, (uint64_t)v->rows[i].bytes);
                    snprintf(amt, sizeof amt, "+%s", sz);
                    cui_push_id_int(ui, i);
                    cui_column(ui, .width = CUI_FILL, .gap = 4) {
                        cui_row(ui, .width = CUI_FILL, .gap = 8) {
                            if (cui_button(ui, label, .variant = CUI_BUTTON_GHOST, .size = CUI_SIZE_SM, .tooltip = full)) pick = i;
                            S.row[S.rows_n++] = cui_last_rect(ui);
                            cui_spacer(ui);
                            cui_text(ui, amt, .nowrap = true, .font = CUI_FONT_MEDIUM);
                        }
                        cui_progress(ui, (float)v->rows[i].bytes / (float)top, .height = 3, .width = CUI_FILL);
                    }
                    cui_pop_id(ui);
                }
            }
            if (v->has_shrunk) {
                char label[420], loss[24];
                left_trim(v->shrunk.path, label, sizeof label);
                fs_format_size(sz, sizeof sz, (uint64_t)-v->shrunk.bytes);
                snprintf(loss, sizeof loss, "%s", sz);
                char line[480];
                snprintf(line, sizeof line, "Also shrank: %s \xE2\x88\x92%s", label, loss);
                cui_text(ui, line, .size = 12, .color = CUI_COLOR_TEXT_MUTED);
            }
        }
        cui_popover_end(ui);
    }
    if (pick >= 0) {
        if (v->rows[pick].path[0]) { char full[420]; snprintf(full, sizeof full, "%s%s", d->root, v->rows[pick].path); app_navigate(full); } else app_navigate(d->root);
        S.pop = -1; cui_popover_close(ui, "growth");
    }
    if (!cui_popover_is_open(ui, "growth")) S.pop = -1;
    (void)L;
}

/* Inside the drive's stack box, after its label and bar. pane_w: the sidebar pane's width. */
void ui_growth_draw(const fs_drive *d, float pane_w) {
    cui_ctx *ui = A.ui;
    int L = slot(d);
    chipinfo *c = &S.c[L];
    if (!c->on) { S.chip[L] = S.seg[L] = (cui_rect){ 0 }; if (S.pop == L) { S.pop = -1; cui_popover_close(ui, "growth"); } return; }
    bool clicked = false;
    float used = (float)(d->total - d->free) / (float)d->total, g = (float)c->bytes / (float)d->total, bar_w = pane_w - 62;
    if (g > used) g = used;
    if (bar_w > 8 && g > 0) {
        float segw = bar_w * g; if (segw < 4) segw = 4;
        float x0 = bar_w * used - segw; if (x0 < 0) x0 = 0;
        cui_color base = cui_color_of(ui, used > 0.9f ? CUI_COLOR_DANGER : CUI_COLOR_ACCENT);
        segpaint sp = { cui_mix(base, A.dark ? cui_color_of(ui, CUI_COLOR_FOREGROUND) : cui_color_of(ui, CUI_COLOR_SURFACE), 0.55f) };
        cui_column(ui, .width = CUI_FILL, .height = CUI_FILL, .pad_left = 36 + x0, .pad_top = 22) {
            cui_canvas_result r = cui_canvas(ui, "gseg", CUI_PX(segw), CUI_PX(11), paint_seg, &sp, sizeof sp);
            S.seg[L] = r.rect; clicked |= r.clicked;
            char tip[96], sz[24], day[24];
            fs_format_size(sz, sizeof sz, (uint64_t)c->bytes);
            if (c->net) { growth_view v; growth_total(d->root[0], growth_now(), &v); day_text(v.base, day, sizeof day); snprintf(tip, sizeof tip, "%s more than on %s", sz, day); }
            else snprintf(tip, sizeof tip, "%s of new files in the last 7 days", sz);
            cui_tooltip(ui, tip);
        }
    }
    cui_row(ui, .width = CUI_FILL, .height = CUI_FILL, .pad_right = 8, .pad_top = 7) {
        cui_spacer(ui);
        cui_canvas_result r = cui_canvas(ui, "gchip", CUI_PX(c->w), CUI_PX(CHIP_H), S.hover[L] ? paint_chip_hover : paint_chip, c, sizeof *c);
        S.chip[L] = r.rect; S.hover[L] = r.hovered; clicked |= r.clicked;
        if (r.hovered) {
            char tip[96], sz[24], day[24];
            fs_format_size(sz, sizeof sz, (uint64_t)c->bytes);
            if (c->net) { growth_view v; growth_total(d->root[0], growth_now(), &v); day_text(v.base, day, sizeof day); snprintf(tip, sizeof tip, "%s more than on %s", sz, day); }
            else snprintf(tip, sizeof tip, "%s of new files in the last 7 days", sz);
            cui_tooltip(ui, tip);
        }
    }
    if (clicked) S.pop = S.pop == L ? -1 : L;
    if (S.pop == L) popover(d, L);
}

bool ui_growth_open(void) { return S.pop >= 0; }
void ui_growth_close(void) { S.pop = -1; if (A.ui) cui_popover_close(A.ui, "growth"); }

static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); if ((unsigned char)*s >= 32) fputc(*s, f); }
    fputc('"', f);
}

void ui_growth_snapshot(FILE *f) {
    fprintf(f, ",\"growth\":{\"pop\":%d,\"since\":", S.pop);
    json_str(f, S.pop >= 0 ? S.pop_since : "");
    fprintf(f, ",\"drives\":[");
    bool comma = false;
    for (int i = 0; i < 26; i++) if (S.c[i].on) {
        fprintf(f, "%s{\"root\":\"%c\",\"text\":", comma ? "," : "", 'A' + i); comma = true;
        json_str(f, S.c[i].text);
        fprintf(f, ",\"net\":%d,\"bytes\":%lld,\"chip\":[%.2f,%.2f,%.2f,%.2f],\"seg\":[%.2f,%.2f,%.2f,%.2f]}", S.c[i].net, (long long)S.c[i].bytes,
                S.chip[i].x, S.chip[i].y, S.chip[i].w, S.chip[i].h, S.seg[i].x, S.seg[i].y, S.seg[i].w, S.seg[i].h);
    }
    fprintf(f, "],\"rows\":[");
    for (int i = 0; S.pop >= 0 && i < S.v.n && i < S.rows_n; i++) {
        fprintf(f, "%s{\"path\":", i ? "," : "");
        json_str(f, S.v.rows[i].path);
        fprintf(f, ",\"bytes\":%lld,\"rect\":[%.2f,%.2f,%.2f,%.2f]}", (long long)S.v.rows[i].bytes, S.row[i].x, S.row[i].y, S.row[i].w, S.row[i].h);
    }
    fprintf(f, "]}");
}
