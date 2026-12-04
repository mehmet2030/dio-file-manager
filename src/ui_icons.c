/* Drawn file and folder icons for the grid view (not outline icons) and small helpers for the list. */
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include "ui.h"

/* ---- contrast: file-type icons must stay visible on every row background, in both themes ---- */

static float lin(uint8_t v) { float c = v / 255.0f; return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static float luma(cui_color c) { return 0.2126f * lin(c.r) + 0.7152f * lin(c.g) + 0.0722f * lin(c.b); }
static float ratio(cui_color a, cui_color b) {
    float x = luma(a), y = luma(b);
    return (x > y ? x + 0.05f : y + 0.05f) / (x > y ? y + 0.05f : x + 0.05f);
}

/* The colour itself when it already reaches `min` against the page, a row and a selected row; otherwise it is
 * mixed toward the text colour just far enough, so its hue stays. */
cui_color ui_icon_ink(cui_ctx *ui, cui_color c, float min) {
    static const int bgs[] = { CUI_TOKEN_BACKGROUND, CUI_TOKEN_SURFACE, CUI_TOKEN_SURFACE_RAISED, CUI_TOKEN_ACTIVE };
    cui_color base = cui_color_of(ui, c), fg = cui_color_of(ui, CUI_COLOR_FOREGROUND);
    for (int step = 0; step <= 20; step++) {
        cui_color t = step ? cui_mix(base, fg, step / 20.0f) : base;
        bool ok = true;
        for (int i = 0; i < 4 && ok; i++) ok = ratio(t, cui_color_of(ui, CUI_TOKEN_COLOR(bgs[i]))) >= min;
        if (ok || step == 20) { t.a = 255; return t; }
    }
    return base;
}

/* Incoming (copying) and hidden items draw dimmed so they stand apart at a glance without extra clutter. */
float ui_icon_alpha(uint32_t flags) {
    if (flags & FS_INCOMING) return 0.50f;
    if (flags & FS_HIDDEN) return 0.38f;
    return 1.0f;
}

float ui_text_alpha(uint32_t flags, bool selected) {
    if (flags & FS_INCOMING) return 0.50f;
    if (flags & FS_HIDDEN) return selected ? 1.0f : 0.48f;
    return 1.0f;
}

/* Per-channel RGB source-over composite returning an opaque colour, matching the renderer's alpha blending
 * (unlike cui_mix, which interpolates in OKLab). */
cui_color ui_blend_rgb(cui_color bg, cui_color fg, float a) {
    if (a <= 0.0f) return (cui_color){ bg.r, bg.g, bg.b, 255 };
    if (a >= 1.0f) return (cui_color){ fg.r, fg.g, fg.b, 255 };
    return (cui_color){
        (uint8_t)(bg.r + (fg.r - bg.r) * a + 0.5f),
        (uint8_t)(bg.g + (fg.g - bg.g) * a + 0.5f),
        (uint8_t)(bg.b + (fg.b - bg.b) * a + 0.5f),
        255
    };
}

/* Pre-blend an opaque layer colour into `bg` at `op`, so multi-shape icons dim flat like an offscreen layer
 * without double-blended overlap seams between shapes. */
static cui_color dim_over(cui_color bg, cui_color c, float op) {
    if (c.a < 255) c = ui_blend_rgb(bg, c, c.a / 255.0f);
    return ui_blend_rgb(bg, c, op);
}

const char *ui_kind_icon(int kind) {
    switch (kind) {
    case FS_KIND_FOLDER: return CUI_ICON_FOLDER;
    case FS_KIND_IMAGE: return CUI_ICON_IMAGE;
    case FS_KIND_AUDIO: return CUI_ICON_MUSIC;
    case FS_KIND_VIDEO: return CUI_ICON_VIDEO;
    case FS_KIND_ARCHIVE: return CUI_ICON_ARCHIVE;
    case FS_KIND_DOC: case FS_KIND_TEXT: return CUI_ICON_FILE_TEXT;
    case FS_KIND_CODE: return CUI_ICON_CODE;
    case FS_KIND_SHEET: return CUI_ICON_GRID_3X3;
    case FS_KIND_EXEC: return CUI_ICON_TERMINAL;
    default: return CUI_ICON_FILE;
    }
}

cui_color ui_kind_color(int kind) {
    switch (kind) {
    case FS_KIND_FOLDER: return CUI_COLOR_ACCENT;
    case FS_KIND_IMAGE: return CUI_COLOR_SERIES(2);
    case FS_KIND_AUDIO: return CUI_COLOR_SERIES(3);
    case FS_KIND_VIDEO: return CUI_COLOR_SERIES(5);
    case FS_KIND_ARCHIVE: return CUI_COLOR_WARNING;
    case FS_KIND_DOC: return CUI_COLOR_DANGER;
    case FS_KIND_CODE: return CUI_COLOR_SERIES(0);
    case FS_KIND_SHEET: return CUI_COLOR_SUCCESS;
    case FS_KIND_EXEC: return CUI_COLOR_INFO;
    default: return CUI_COLOR_TEXT_SECONDARY;
    }
}

/* A folder as in GNOME Files: a back flap with a tab, and a lighter front, in the accent colour. */
#ifdef _MSC_VER
__declspec(noinline)
#endif
void ui_draw_folder(cui_ctx *ui, float cx, float cy, float s, cui_color bg, float op) {
    cui_color accent = cui_color_of(ui, CUI_COLOR_ACCENT);
    cui_color fg = cui_color_of(ui, CUI_COLOR_FOREGROUND);
    cui_color back = cui_mix(accent, fg, 0.22f);
    cui_color top = cui_mix(accent, CUI_RGB(0xFFFFFF), 0.12f);
    bool fading = ui_current_alpha() < 0.999f;
    bool push_op = fading && op < 0.999f;
    if (push_op) ui_push_alpha(op);
    else if (!fading && op < 0.999f) {
        back = dim_over(bg, back, op);
        top = dim_over(bg, top, op);
        accent = dim_over(bg, accent, op);
    }
    float x = cx - s * 0.5f, y = cy - s * 0.5f, r = s * 0.08f;
    float lx = x + s * 0.05f, w = s * 0.9f, yb = y + s * 0.24f, yf = y + s * 0.36f;
    int yb_px = 0, yf_px = 0;
    if (fading) {
        yb_px = ui_snap_y_px(yb, &yb);
        yf_px = ui_snap_y_px(yf, &yf);
        ui_push_clip_px_y(INT_MIN, yb_px);
    }
    cui_draw_rect(ui, (cui_rect){ lx, y + s * 0.16f, s * 0.38f, s * 0.2f },
                  (cui_corners){ r, r * 1.6f, 0, 0 }, back);
    if (fading) { cui_pop_clip(ui); ui_push_clip_px_y(yb_px, yf_px); }
    cui_draw_rect(ui, (cui_rect){ lx, yb, w, s * 0.24f },
                  fading ? (cui_corners){ 0, r, 0, 0 } : CUI_CORNERS(r), back);
    if (fading) {
        cui_pop_clip(ui);
        ui_push_clip_px_y(yf_px, INT_MAX);
        if (r > 0.5f) {
            float eff_a = ui_current_alpha();
            ui_draw_corner_spandrel(ui, lx + r, yf + r, -r, -r, back, eff_a);
            ui_draw_corner_spandrel(ui, lx + w - r, yf + r, r, -r, back, eff_a);
        }
    }
    cui_draw_rect_gradient(ui, (cui_rect){ lx, yf, w, (y + s * 0.86f) - yf }, CUI_CORNERS(r), top, accent);
    if (fading) cui_pop_clip(ui);
    if (push_op) ui_pop_alpha();
}

/* Page silhouette (body + folded corner + shadow), shared by ui_draw_file and low-res Shell icon framing. */
#ifdef _MSC_VER
__declspec(noinline)
#endif
static void draw_file_frame_ex(cui_ctx *ui, float cx, float cy, float s, int kind, cui_color bg, float op,
                               cui_color *out_edge, cui_color *out_tone) {
    float w = s * 0.68f, h = s * 0.9f, f = s * 0.24f;
    float x0 = cx - w * 0.5f, y0 = cy - h * 0.5f, x1 = x0 + w, y1 = y0 + h;
    float xf_a = ui_current_alpha();
    bool small = s < 40, dim = op < 0.999f, fading = xf_a < 0.999f;
    cui_color page = cui_color_of(ui, CUI_COLOR_SURFACE_RAISED);
    cui_color edge = small ? ui_icon_ink(ui, CUI_COLOR_TEXT_SECONDARY, 4.5f) : cui_color_of(ui, CUI_COLOR_BORDER_STRONG);
    cui_color tone = small ? ui_icon_ink(ui, ui_kind_color(kind), 4.5f) : cui_color_of(ui, ui_kind_color(kind));
    cui_color fold_c = small ? tone : (fading || dim ? ui_blend_rgb(page, tone, 0.28f) : cui_alpha(tone, 0.28f));
    if (dim && !fading) {
        page = dim_over(bg, page, op);
        /* Keep the page outline readable as a quieter border on the dimmed page itself. */
        if (edge.a < 255) edge = ui_blend_rgb(page, edge, (edge.a / 255.0f) * 0.55f);
        else edge = dim_over(bg, edge, op);
        tone = dim_over(bg, tone, op);
        fold_c = dim_over(bg, fold_c, op);
    }
    cui_vec2 body[5] = { { x0, y0 }, { x1 - f, y0 }, { x1, y0 + f }, { x1, y1 }, { x0, y1 } };
    cui_vec2 lbody[6] = { { x0, y1 }, { x0, y0 }, { x1 - f, y0 }, { x1 - f, y0 + f }, { x1, y0 + f }, { x1, y1 } };
    cui_vec2 fold[3] = { { x1 - f, y0 }, { x1 - f, y0 + f }, { x1, y0 + f } };
    if (!dim)
        cui_draw_shadow(ui, (cui_rect){ x0, y0 + s * 0.02f, w, h }, CUI_CORNERS(s * 0.05f), s * 0.05f, 0, (cui_vec2){ 0, s * 0.02f },
                        cui_alpha(cui_color_of(ui, CUI_COLOR_FOREGROUND), 0.10f * xf_a));
    float sw = small ? 1.25f : 1.0f;
    cui_draw_polygon(ui, fading ? lbody : body, fading ? 6 : 5, page);
    cui_draw_polygon(ui, fold, 3, fold_c);
    cui_draw_polyline(ui, body, 5, sw, edge, true);
    cui_draw_polyline(ui, fold, 3, sw, edge, !fading);
    if (out_edge) *out_edge = edge;
    if (out_tone) *out_tone = tone;
}

void ui_draw_file_frame(cui_ctx *ui, float cx, float cy, float s, int kind, cui_color bg, float op) {
    bool push_op = op < 0.999f && ui_current_alpha() < 0.999f;
    if (push_op) ui_push_alpha(op);
    draw_file_frame_ex(ui, cx, cy, s, kind, bg, op, NULL, NULL);
    if (push_op) ui_pop_alpha();
}

/* A page with a folded corner and a small type label. */
#ifdef _MSC_VER
__declspec(noinline)
#endif
void ui_draw_file(cui_ctx *ui, float cx, float cy, float s, const char *name, int kind, cui_color bg, float op) {
    bool push_op = op < 0.999f && ui_current_alpha() < 0.999f;
    if (push_op) ui_push_alpha(op);
    cui_color edge, tone;
    draw_file_frame_ex(ui, cx, cy, s, kind, bg, op, &edge, &tone);
    float w = s * 0.68f, h = s * 0.9f;
    float x0 = cx - w * 0.5f, y0 = cy - h * 0.5f;
    /* type label */
    char label[8] = "";
    const char *ext = fs_ext_of(name);
    size_t n = strlen(ext);
    if (n > 0 && n <= 4) {
        for (size_t i = 0; i < n; i++) label[i] = (char)toupper((unsigned char)ext[i]);
        label[n] = 0;
    }
    if (s >= 40) {
        if (label[0]) {
            float fs = s * (n > 3 ? 0.14f : 0.17f);
            cui_text_metrics m = cui_measure_text(ui, CUI_FONT_MEDIUM, fs, label, -1);
            cui_draw_text(ui, CUI_FONT_MEDIUM, fs, (cui_vec2){ cx - m.width * 0.5f, y0 + h * 0.58f }, tone, label, -1);
        } else {
            cui_draw_icon(ui, ui_kind_icon(kind), (cui_rect){ cx - s * 0.16f, y0 + h * 0.5f, s * 0.32f, s * 0.32f }, s * 0.3f, tone);
        }
        cui_draw_rect(ui, (cui_rect){ x0 + w * 0.2f, y0 + h * 0.32f, w * 0.6f, s * 0.03f }, CUI_CORNERS(s * 0.015f), cui_alpha(edge, 1.0f));
    }
    if (push_op) ui_pop_alpha();
}
