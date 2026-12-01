#undef NDEBUG
#include <assert.h>
#include <string.h>
#include "ui.h"
#include <shlobj.h>

static bool known_available;
static int loaded, body_slot;
static HRESULT WINAPI known_folder(REFKNOWNFOLDERID id, DWORD flags, HANDLE token, PWSTR *path) {
    (void)flags; (void)token;
    assert(IsEqualGUID(id, &FOLDERID_Fonts));
    if (!known_available) return E_FAIL;
    *path = CoTaskMemAlloc(sizeof L"Z:\\Shared Fonts"); assert(*path);
    wcscpy_s(*path, sizeof L"Z:\\Shared Fonts" / sizeof(wchar_t), L"Z:\\Shared Fonts"); return S_OK;
}
static UINT WINAPI windows_directory(LPWSTR path, UINT cap) { wcscpy_s(path, cap, L"D:\\WinNT"); return 8; }
static DWORD WINAPI font_attributes(LPCSTR path) { return strstr(path, "tahoma.ttf") ? FILE_ATTRIBUTE_NORMAL : INVALID_FILE_ATTRIBUTES; }
static cui_font font_file(cui_ctx *ui, const char *path) {
    (void)ui; assert(!strncmp(path, "D:\\WinNT\\Fonts\\", 15)); assert(strstr(path, "tahoma.ttf")); return loaded++;
}
static cui_font font_memory(cui_ctx *ui, const void *data, size_t size, bool copy) {
    (void)ui; (void)data; (void)size; (void)copy; assert(loaded > 0 && body_slot == 0); return loaded++;
}
static void font_role(cui_ctx *ui, cui_font role, cui_font font) { (void)ui; if (role == CUI_FONT_BODY) body_slot = font; }
static void font_fallback(cui_ctx *ui, cui_font role, cui_font font) { (void)ui; (void)role; (void)font; }
const unsigned char cui_font_lucide[] = {0};
const unsigned int cui_font_lucide_size = 1, cui_font_lucide_packed = 1;
size_t cui__inflate(const void *src, size_t size, void *dst, size_t cap) { (void)src; (void)size; (void)dst; return cap; }

#define SHGetKnownFolderPath known_folder
#define GetWindowsDirectoryW windows_directory
#define GetFileAttributesA font_attributes
#define cui_font_load_file font_file
#define cui_font_load_memory font_memory
#define cui_font_set_role font_role
#define cui_font_add_fallback font_fallback
#include "../src/theme.c"

void test_theme_fonts(void) {
    char path[MAX_PATH];
    known_available = true; fonts_directory(path); assert(!strcmp(path, "Z:\\Shared Fonts"));
    known_available = false; fonts_directory(path); assert(!strcmp(path, "D:\\WinNT\\Fonts"));
    body_slot = -1; theme_load_fonts(NULL); assert(body_slot == 0 && loaded == 5);
    puts("PASS known Fonts directory, non-C Windows fallback, Tahoma fallback and text slot zero before icons");
}
