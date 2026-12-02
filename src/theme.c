/* The Dio (Halo) theme from docs/design.md, light and dark, and the fonts. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "ui.h"
#include <shlobj.h>

/* Pinned CUI assets; the linker drops the four unused embedded text fonts. */
extern const unsigned char cui_font_lucide[];
extern const unsigned int cui_font_lucide_size, cui_font_lucide_packed;
extern size_t cui__inflate(const void *src, size_t src_len, void *dst, size_t dst_cap);

typedef struct palette {
    unsigned bg, surface, raised, fg, muted, subtle, line_base, accent, accent_fg;
    unsigned success, warn, danger, info;
} palette;

static const palette LIGHT = { 0xEDF0F8, 0xF7F8FC, 0xFFFFFF, 0x0E1424, 0x4A5570, 0x7A849C, 0x0F172A, 0x5B63E6, 0xFFFFFF,
                               0x0D9488, 0xD97706, 0xE11D48, 0x0284C7 };
static const palette DARK = { 0x060810, 0x10131C, 0x171B27, 0xEEF1FA, 0xB1B8CF, 0x767E9C, 0xFFFFFF, 0x8AB4FF, 0x0A0D1A,
                              0x5EEAD4, 0xFBBF24, 0xFC909E, 0x7DD3FC };

/* The hairline between panes and around the window (the border token over the surface), as 0xRRGGBB. */
unsigned theme_hairline(bool dark) {
    const palette *p = dark ? &DARK : &LIGHT;
    cui_color c = cui_mix(CUI_RGB(p->surface), CUI_RGB(p->line_base), 0.09f);
    return ((unsigned)c.r << 16) | ((unsigned)c.g << 8) | c.b;
}

/* The accent and the text colour on it (0xRRGGBB), for what Windows draws for the window: the drag image's count. */
unsigned theme_accent(bool dark, unsigned *on_accent) {
    const palette *p = dark ? &DARK : &LIGHT;
    if (on_accent) *on_accent = p->accent_fg;
    return p->accent;
}

/* Written every frame: cui_set_theme and the system theme switch rebuild the stock colours. */
void theme_apply(cui_ctx *ui, bool dark) {
    const palette *p = dark ? &DARK : &LIGHT;
    cui_theme *t = cui_theme_get(ui);
    cui_color fg = CUI_RGB(p->fg), accent = CUI_RGB(p->accent), line = CUI_RGB(p->line_base);
    t->colors[CUI_TOKEN_BACKGROUND] = CUI_RGB(p->bg);
    t->colors[CUI_TOKEN_SURFACE] = CUI_RGB(p->surface);
    t->colors[CUI_TOKEN_SURFACE_RAISED] = CUI_RGB(p->raised);
    t->colors[CUI_TOKEN_SURFACE_MUTED] = cui_mix(CUI_RGB(p->bg), CUI_RGB(p->surface), 0.4f);
    t->colors[CUI_TOKEN_FOREGROUND] = fg;
    t->colors[CUI_TOKEN_TEXT_SECONDARY] = CUI_RGB(p->muted);
    t->colors[CUI_TOKEN_TEXT_MUTED] = CUI_RGB(p->subtle);
    t->colors[CUI_TOKEN_BORDER] = cui_alpha(line, 0.09f);
    t->colors[CUI_TOKEN_BORDER_SUBTLE] = cui_alpha(line, 0.09f);
    t->colors[CUI_TOKEN_BORDER_STRONG] = cui_alpha(line, 0.16f);
    t->colors[CUI_TOKEN_HOVER] = cui_alpha(fg, 0.06f);
    t->colors[CUI_TOKEN_ACTIVE] = cui_mix(CUI_RGB(p->surface), accent, dark ? 0.26f : 0.16f);
    t->colors[CUI_TOKEN_ACCENT] = accent;
    t->colors[CUI_TOKEN_ACCENT_STRONG] = cui_mix(accent, fg, 0.14f);
    t->colors[CUI_TOKEN_ACCENT_SUBTLE] = cui_alpha(accent, 0.16f);
    t->colors[CUI_TOKEN_ACCENT_FOREGROUND] = CUI_RGB(p->accent_fg);
    t->colors[CUI_TOKEN_SUCCESS] = CUI_RGB(p->success);
    t->colors[CUI_TOKEN_WARNING] = CUI_RGB(p->warn);
    t->colors[CUI_TOKEN_DANGER] = CUI_RGB(p->danger);
    t->colors[CUI_TOKEN_INFO] = CUI_RGB(p->info);
    t->colors[CUI_TOKEN_CONTROL_ON] = accent;
    t->colors[CUI_TOKEN_CONTROL_GLYPH] = CUI_RGB(p->accent_fg);
    t->colors[CUI_TOKEN_FOCUS_RING] = cui_alpha(accent, dark ? 0.85f : 0.90f);
    t->radius_control = 10;
    t->radius_panel = 14;
    t->radius_surface = 20;
    t->text_body = 14;
}

static bool file_exists(const char *path) {
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES;
}

static cui_font load_first(cui_ctx *ui, const char *dir, const char *const *candidates, int n) {
    for (int i = 0; i < n; i++) {
        char path[MAX_PATH];
        int len = snprintf(path, sizeof path, "%s\\%s", dir, candidates[i]);
        if (len > 0 && len < sizeof path && file_exists(path)) {
            cui_font f = cui_font_load_file(ui, path);
            if (f >= 0) return f;
        }
    }
    return -1;
}

static void fonts_directory(char out[MAX_PATH]) {
    PWSTR known = NULL;
    out[0] = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Fonts, 0, NULL, &known))) {
        WideCharToMultiByte(CP_UTF8, 0, known, -1, out, MAX_PATH, NULL, NULL);
        CoTaskMemFree(known);
    }
    if (!out[0]) {
        wchar_t windows[MAX_PATH];
        UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
        if (n && n + 7 < MAX_PATH) {
            wcscpy_s(windows + n, MAX_PATH - n, L"\\Fonts");
            WideCharToMultiByte(CP_UTF8, 0, windows, -1, out, MAX_PATH, NULL, NULL);
        }
    }
}

/* Slot zero must be text: CUI uses it when a font role has not been set. Only icons are embedded. */
void theme_load_fonts(cui_ctx *ui) {
    char fonts[MAX_PATH], local[MAX_PATH] = "", local_fonts[MAX_PATH];
    fonts_directory(fonts);
    const char *body[] = { "SegUIVar.ttf", "segoeui.ttf", "tahoma.ttf", "arial.ttf" };
    const char *medium[] = { "seguisb.ttf", "SegUIVar.ttf", "segoeui.ttf", "tahoma.ttf", "arial.ttf" };
    const char *fa_body[] = { "Vazirmatn-Regular.ttf", "tahoma.ttf", "segoeui.ttf", "arial.ttf" };
    const char *fa_med[] = { "Vazirmatn-Medium.ttf", "tahomabd.ttf", "tahoma.ttf", "segoeuib.ttf", "arial.ttf" };
    cui_font b = load_first(ui, fonts, body, 4);
    if (b < 0) return;
    cui_font_set_role(ui, CUI_FONT_BODY, b);
    cui_font m = load_first(ui, fonts, medium, 5);
    if (m >= 0) cui_font_set_role(ui, CUI_FONT_MEDIUM, m);
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", local, sizeof local);
    cui_font fb = -1, fm = -1;
    if (n && n < sizeof local) {
        snprintf(local_fonts, sizeof local_fonts, "%s\\Microsoft\\Windows\\Fonts", local);
        fb = load_first(ui, local_fonts, fa_body, 1); fm = load_first(ui, local_fonts, fa_med, 1);
    }
    if (fb < 0) fb = load_first(ui, fonts, fa_body, 4);
    if (fm < 0) fm = load_first(ui, fonts, fa_med, 5);
    if (fb >= 0) cui_font_add_fallback(ui, CUI_FONT_BODY, fb);
    if (fm >= 0) cui_font_add_fallback(ui, CUI_FONT_MEDIUM, fm);
    void *icons = malloc(cui_font_lucide_size);
    if (icons) {
        if (cui__inflate(cui_font_lucide, cui_font_lucide_packed, icons, cui_font_lucide_size) == cui_font_lucide_size) {
            cui_font f = cui_font_load_memory(ui, icons, cui_font_lucide_size, true);
            if (f >= 0) cui_font_set_role(ui, CUI_FONT_ICONS, f);
        }
        free(icons);
    }
}
