#define COBJMACROS
#include "thumbs.h"
#include "fs.h"
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <wincodec.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef DFM_TEST_WORK
#define DFM_TEST_WORK "E:\\w\\dio-file-manager\\.agent-work\\console"
#endif
#define SANDBOX DFM_TEST_WORK "\\thumbs"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (Win32 %lu)\n", \
    __LINE__, #c, GetLastError()); exit(1); } } while (0)
#define HR(call) CHECK(SUCCEEDED(call))

thumbs_icon_image thumbs_test_render_icon(HICON icon);
int thumbs_test_file_icon_edge(const wchar_t *path, const wchar_t *ext);
void thumbs_test_icon_resolution(thumbs_icon_image *image, const wchar_t *ico);
HANDLE thumbs_test_thread(thumbs_cache *c);
static wchar_t long_dir[512], long_icon[512];
static HANDLE extract_entered, extract_continue;
static LONG hold_extract;

void thumbs_test_before_icon_extract(void) {
    if (InterlockedExchange(&hold_extract, 0)) {
        SetEvent(extract_entered);
        CHECK(WaitForSingleObject(extract_continue, 5000) == WAIT_OBJECT_0);
    }
}

static void cleanup(void) {
    char path[1024];
    int i;
    DeleteFileA(SANDBOX "\\sample.png");
    DeleteFileA(SANDBOX "\\sample.jpg");
    DeleteFileA(SANDBOX "\\plain.txt");
    DeleteFileA(SANDBOX "\\red.ico");
    DeleteFileA(SANDBOX "\\blue.ico");
    DeleteFileA(SANDBOX "\\small.ico");
    DeleteFileA(SANDBOX "\\large.ico");
    DeleteFileA(SANDBOX "\\truncated.ico");
    DeleteFileA(SANDBOX "\\missing-target.lnk");
    DeleteFileA(SANDBOX "\\offline-target.lnk");
    DeleteFileA(SANDBOX "\\offline-env-target.lnk");
    DeleteFileA(SANDBOX "\\legacy.exe");
    DeleteFileA(SANDBOX "\\malformed.exe");
    if (*long_icon) DeleteFileW(long_icon);
    if (*long_dir) RemoveDirectoryW(long_dir);
    for (i = 0; i < 500; ++i) {
        (void)snprintf(path, sizeof(path), SANDBOX "\\image-%03d.png", i);
        DeleteFileA(path);
    }
    RemoveDirectoryA(SANDBOX);
}

static void wide(const char *path, wchar_t out[1024]) {
    CHECK(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, out, 1024));
}

/* Saturated top and bottom halves catch BGRA swaps and vertically flipped output.
   PNG also catches accidentally treating the Shell bitmap as premultiplied. */
static void write_image(IWICImagingFactory *wic, const char *path, int png) {
    IWICStream *stream = NULL;
    IWICBitmapEncoder *encoder = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    IPropertyBag2 *options = NULL;
    WICPixelFormatGUID format = png ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    UINT stride = 1024 * (png ? 4U : 3U), x, y;
    BYTE *pixels = malloc((size_t)stride * 512);
    wchar_t name[1024];
    CHECK(pixels);
    for (y = 0; y < 512; ++y) for (x = 0; x < 1024; ++x) {
        BYTE *p = pixels + (size_t)y * stride + x * (png ? 4U : 3U);
        p[0] = y < 256 ? 20 : 220;
        p[1] = 40;
        p[2] = y < 256 ? 220 : 20;
        if (png) p[3] = 128;
    }
    wide(path, name);
    HR(IWICImagingFactory_CreateStream(wic, &stream));
    HR(IWICStream_InitializeFromFilename(stream, name, GENERIC_WRITE));
    HR(IWICImagingFactory_CreateEncoder(wic, png ? &GUID_ContainerFormatPng : &GUID_ContainerFormatJpeg,
                                       NULL, &encoder));
    HR(IWICBitmapEncoder_Initialize(encoder, (IStream *)stream, WICBitmapEncoderNoCache));
    HR(IWICBitmapEncoder_CreateNewFrame(encoder, &frame, &options));
    HR(IWICBitmapFrameEncode_Initialize(frame, options));
    HR(IWICBitmapFrameEncode_SetSize(frame, 1024, 512));
    HR(IWICBitmapFrameEncode_SetPixelFormat(frame, &format));
    CHECK(IsEqualGUID(&format, png ? &GUID_WICPixelFormat32bppBGRA : &GUID_WICPixelFormat24bppBGR));
    HR(IWICBitmapFrameEncode_WritePixels(frame, 512, stride, stride * 512, pixels));
    HR(IWICBitmapFrameEncode_Commit(frame));
    HR(IWICBitmapEncoder_Commit(encoder));
    IPropertyBag2_Release(options);
    IWICBitmapFrameEncode_Release(frame);
    IWICBitmapEncoder_Release(encoder);
    IWICStream_Release(stream);
    free(pixels);
}

static uint64_t modified(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    wchar_t name[1024];
    wide(path, name);
    CHECK(GetFileAttributesExW(name, GetFileExInfoStandard, &data));
    return ((uint64_t)data.ftLastWriteTime.dwHighDateTime << 32) | data.ftLastWriteTime.dwLowDateTime;
}

static thumbs_result wait_image(thumbs_cache *c, const char *path, int size,
                                 uint64_t mtime, thumbs_image *out) {
    ULONGLONG start = GetTickCount64();
    for (;;) {
        thumbs_result result;
        (void)thumbs_request(c, path, size, mtime);
        result = thumbs_get(c, path, size, mtime, out);
        if (result == THUMBS_READY || result == THUMBS_NONE) return result;
        CHECK(GetTickCount64() - start < 15000);
        Sleep(1);
    }
}

static thumbs_stats stats(thumbs_cache *c) {
    thumbs_stats s;
    ULONGLONG start = GetTickCount64();
    while (!thumbs_get_stats(c, &s)) { CHECK(GetTickCount64() - start < 1000); Sleep(1); }
    CHECK(s.bytes <= THUMBS_MEMORY_CAP);
    CHECK(s.queued <= THUMBS_QUEUE_CAP);
    CHECK(s.running <= 1);
    return s;
}

static void check_pixels(const thumbs_image *image, int size, int png) {
    const BYTE *top, *bottom;
    CHECK(image->rgba && image->width == size && image->height == size / 2);
    top = image->rgba + 4 * ((size_t)(image->height / 4) * (size_t)image->width + (size_t)(image->width / 2));
    bottom = image->rgba + 4 * ((size_t)(image->height * 3 / 4) * (size_t)image->width + (size_t)(image->width / 2));
    if (!(top[0] > 190 && top[1] < 65 && top[2] < 65))
        fprintf(stderr, "top RGBA = %u,%u,%u,%u; bottom = %u,%u,%u,%u\n",
                top[0], top[1], top[2], top[3], bottom[0], bottom[1], bottom[2], bottom[3]);
    CHECK(top[0] > 190 && top[1] < 65 && top[2] < 65);
    CHECK(bottom[2] > 190 && bottom[0] < 65);
    CHECK(png ? (top[3] >= 120 && top[3] <= 136) : top[3] == 255);
}

enum { ICON_EDGE = 32, XOR_BYTES = ICON_EDGE * ICON_EDGE * 4, AND_BYTES = ICON_EDGE * 4 };
typedef struct icon_dib {
    BITMAPINFOHEADER header;
    BYTE pixels[XOR_BYTES];
    BYTE mask[AND_BYTES];
} icon_dib;

static void fill_icon_pixels(BYTE *pixels, int edge, BYTE red, BYTE blue, BYTE alpha) {
    /* A colored square at the upper center with a transparent surround. ICO DIBs are bottom-up. */
    for (int y = edge / 2; y < edge * 7 / 8; ++y) {
        for (int x = edge / 4; x < edge * 3 / 4; ++x) {
            BYTE *p = pixels + 4 * (y * edge + x);
            p[0] = blue; p[1] = 38; p[2] = red; p[3] = alpha;
        }
    }
}

static void icon_fixture(icon_dib *dib, int edge, BYTE red, BYTE blue, BYTE alpha) {
    memset(dib, 0, sizeof(*dib));
    dib->header = (BITMAPINFOHEADER){ sizeof(BITMAPINFOHEADER), edge, 2 * edge, 1, 32, BI_RGB };
    fill_icon_pixels(dib->pixels, edge, red, blue, alpha);
}

static void write_ico(const wchar_t *path, BYTE edge, BYTE red, BYTE blue) {
    BITMAPINFOHEADER header = { sizeof header, edge, 2 * edge, 1, 32, BI_RGB };
    DWORD bytes = edge * (edge * 4 + ((edge + 31) / 32) * 4);
    BYTE *pixels = calloc(1, bytes);
    CHECK(pixels);
    fill_icon_pixels(pixels, edge, red, blue, 255);
    BYTE directory[] = { 0, 0, 1, 0, 1, 0, edge, edge, 0, 0, 1, 0, 32, 0,
                         0, 0, 0, 0, 22, 0, 0, 0 };
    DWORD size = sizeof header + bytes;
    memcpy(directory + 14, &size, sizeof size);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    DWORD written;
    CHECK(WriteFile(f, directory, sizeof directory, &written, NULL) && written == sizeof directory);
    CHECK(WriteFile(f, &header, sizeof header, &written, NULL) && written == sizeof header);
    CHECK(WriteFile(f, pixels, bytes, &written, NULL) && written == bytes);
    CloseHandle(f);
    free(pixels);
}

static void write_legacy_exe(const wchar_t *path, BYTE count) {
    wchar_t self[1024];
    CHECK(GetModuleFileNameW(NULL, self, _countof(self)));
    CHECK(CopyFileW(self, path, TRUE));
    icon_dib dib;
    icon_fixture(&dib, ICON_EDGE, 216, 32, 255);
    /* A centered square leaves room to detect a shifted image-list cell. */
    memset(dib.pixels, 0, sizeof dib.pixels);
    for (int y = 4; y < 28; ++y) for (int x = 4; x < 28; ++x)
        memcpy(dib.pixels + 4 * (y * ICON_EDGE + x), "\x20\x26\xd8\xff", 4);
    BYTE group[] = { 0, 0, 1, 0, count, 0, ICON_EDGE, ICON_EDGE, 0, 0, 1, 0, 32, 0, 0, 0, 0, 0, 1, 0 };
    DWORD size = sizeof dib;
    memcpy(group + 14, &size, sizeof size);
    HANDLE update = BeginUpdateResourceW(path, TRUE);
    CHECK(update);
    CHECK(UpdateResourceW(update, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(1), 0, &dib, size));
    CHECK(UpdateResourceW(update, MAKEINTRESOURCEW(14), MAKEINTRESOURCEW(1), 0, group, sizeof group));
    CHECK(EndUpdateResourceW(update, FALSE));
}

static void check_malformed_icon_sources(void) {
    wchar_t pe[1024], ico[1024];
    wide(SANDBOX "\\malformed.exe", pe);
    wide(SANDBOX "\\truncated.ico", ico);
    write_legacy_exe(pe, 2); /* The resource span contains only one of its two declared entries. */
    const BYTE dir[] = { 0, 0, 1, 0, 2, 0, 48, 48, 0, 0, 1, 0, 32, 0, 1, 0, 0, 0, 38, 0, 0, 0 };
    HANDLE f = CreateFileW(ico, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    DWORD written;
    CHECK(WriteFile(f, dir, sizeof dir, &written, NULL) && written == sizeof dir);
    CloseHandle(f);

    CHECK(thumbs_test_file_icon_edge(pe, L".exe") == 0);
    CHECK(thumbs_test_file_icon_edge(ico, L".ico") == 0);
    const wchar_t *paths[] = { pe, ico };
    for (size_t i = 0; i < _countof(paths); ++i) {
        f = CreateFileW(paths[i], GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(f != INVALID_HANDLE_VALUE); /* No inspection handle or exclusive mapping survives. */
        CloseHandle(f);
    }
    puts("PASS malformed PE group span and truncated ICO directory rejected without leaking file handles");
}

static const BYTE *pixel(const thumbs_icon_image *im, int x, int y) {
    CHECK(im->rgba && x >= 0 && x < im->width && y >= 0 && y < im->height);
    return im->rgba + 4 * (y * im->width + x);
}

static void check_icon_alpha(void) {
    icon_dib dib;
    icon_fixture(&dib, ICON_EDGE, 216, 32, 128);
    HICON icon = CreateIconFromResourceEx((BYTE *)&dib, sizeof dib, TRUE, 0x30000, 0, 0, 0);
    CHECK(icon);
    thumbs_icon_image im = thumbs_test_render_icon(icon);
    CHECK(im.width == 32 && im.height == 32 && im.native_px == 32);
    const BYTE *p = pixel(&im, 16, 8);
    CHECK(abs(p[0] - 216) <= 2 && abs(p[1] - 38) <= 2 && abs(p[2] - 32) <= 2 && p[3] == 128);
    CHECK(!memcmp(pixel(&im, 16, 24), "\0\0\0\0", 4));
    free((void *)im.rgba);
    DestroyIcon(icon);

    BYTE and_mask[32] = {0}, xor_mask[32] = {0};
    memset(and_mask, 255, 16);
    memset(xor_mask + 8, 255, 8);
    memset(xor_mask + 16, 255, 16);
    icon = CreateIcon(GetModuleHandleW(NULL), 16, 16, 1, 1, and_mask, xor_mask);
    CHECK(icon);
    im = thumbs_test_render_icon(icon);
    CHECK(im.width == 16 && im.height == 16);
    CHECK(!memcmp(pixel(&im, 8, 3), "\0\0\0\0", 4));
    p = pixel(&im, 8, 6);
    CHECK(p[0] == 128 && p[1] == 128 && p[2] == 128 && p[3] == 255);
    p = pixel(&im, 8, 12);
    CHECK(p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255);
    free((void *)im.rgba);
    DestroyIcon(icon);
    puts("PASS straight top-down RGBA for partial alpha, legacy 1-bit AND mask and XOR inversion");
}

typedef struct icon_notifications {
    HANDLE event;
    LONG calls;
} icon_notifications;

static void icon_notify(void *ctx) {
    icon_notifications *n = ctx;
    InterlockedIncrement(&n->calls);
    SetEvent(n->event);
}

static LONG notices(icon_notifications *n) { return InterlockedCompareExchange(&n->calls, 0, 0); }

static thumbs_result wait_icon(thumbs_cache *c, icon_notifications *n, const thumbs_icon_key *key,
                               thumbs_icon_image *im) {
    ULONGLONG start = GetTickCount64();
    for (;;) {
        thumbs_result result = thumbs_icon_lookup(c, key, im);
        if (result == THUMBS_READY || result == THUMBS_NONE) return result;
        CHECK(GetTickCount64() - start < 10000);
        WaitForSingleObject(n->event, 20);
    }
}

static void hold_icon(thumbs_cache *c, const thumbs_icon_key *key) {
    thumbs_icon_image im;
    InterlockedExchange(&hold_extract, 1);
    ULONGLONG start = GetTickCount64();
    thumbs_result result;
    while ((result = thumbs_icon_lookup(c, key, &im)) == THUMBS_MISSING) {
        CHECK(GetTickCount64() - start < 1000);
        Sleep(1);
    }
    CHECK(result == THUMBS_PENDING);
    CHECK(WaitForSingleObject(extract_entered, 5000) == WAIT_OBJECT_0);
    CHECK(stats(c).running == 1);
}

static int image_has_color(const thumbs_icon_image *im, bool red) {
    int total = im->width * im->height;
    for (int i = 0; i < total; ++i) {
        const BYTE *p = im->rgba + 4 * i;
        if (p[3] > 128 && p[red ? 0 : 2] > 175 && p[red ? 2 : 0] < 65) return 1;
    }
    return 0;
}

static void create_link(const wchar_t *link_path, const wchar_t *target, const wchar_t *icon_path) {
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    HR(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link));
    HR(IShellLinkW_SetPath(link, target));
    if (target[0] == L'%') {
        /* SetPath alone can save only the expanded UNC path. */
        IShellLinkDataList *data = NULL;
        DWORD flags;
        EXP_SZ_LINK expanded = { sizeof expanded, EXP_SZ_LINK_SIG };
        CHECK(!wcscpy_s(expanded.swzTarget, _countof(expanded.swzTarget), target));
        CHECK(WideCharToMultiByte(CP_ACP, 0, target, -1, expanded.szTarget, _countof(expanded.szTarget), NULL, NULL));
        HR(IShellLinkW_QueryInterface(link, &IID_IShellLinkDataList, (void **)&data));
        HR(IShellLinkDataList_GetFlags(data, &flags));
        if (flags & SLDF_HAS_EXP_SZ) HR(IShellLinkDataList_RemoveDataBlock(data, EXP_SZ_LINK_SIG));
        HR(IShellLinkDataList_AddDataBlock(data, &expanded));
        HR(IShellLinkDataList_SetFlags(data, flags | SLDF_HAS_EXP_SZ | SLDF_PREFER_ENVIRONMENT_PATH));
        IShellLinkDataList_Release(data);
    }
    if (icon_path) HR(IShellLinkW_SetIconLocation(link, icon_path, 0));
    HR(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&file));
    HR(IPersistFile_Save(file, link_path, TRUE));
    if (target[0] == L'%') {
        wchar_t raw[MAX_PATH], icon[MAX_PATH] = L"";
        int index;
        HR(IPersistFile_Load(file, link_path, STGM_READ));
        CHECK(IShellLinkW_GetPath(link, raw, MAX_PATH, NULL, SLGP_RAWPATH) == S_OK && !wcscmp(raw, target));
        IShellLinkW_GetIconLocation(link, icon, MAX_PATH, &index);
        CHECK(!icon[0]);
    }
    IPersistFile_Release(file);
    IShellLinkW_Release(link);
}

static void check_shortcut_overlay(const wchar_t *path, const thumbs_icon_image *im, bool association) {
    SHFILEINFOW sfi = {0};
    UINT flags = SHGFI_SYSICONINDEX | SHGFI_OVERLAYINDEX | SHGFI_SMALLICON;
    if (association) flags |= SHGFI_USEFILEATTRIBUTES;
    CHECK(SHGetFileInfoW(path, FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi, flags));
    unsigned sys_only = (UINT)sfi.iIcon >> 24;
    CHECK(SHGetFileInfoW(path, FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi,
                         flags | SHGFI_ICON | SHGFI_SHELLICONSIZE | SHGFI_LINKOVERLAY));
    unsigned with_icon = (UINT)sfi.iIcon >> 24;
    CHECK(sfi.hIcon);
    thumbs_icon_image with_arrow = thumbs_test_render_icon(sfi.hIcon);
    DestroyIcon(sfi.hIcon);
    IImageList *list = NULL;
    HR(SHGetImageList(SHIL_SMALL, &IID_IImageList, (void **)&list));
    HICON bare = ImageList_GetIcon((HIMAGELIST)list, (int)((UINT)sfi.iIcon & 0xFFFFFFu), ILD_TRANSPARENT);
    IImageList_Release(list);
    CHECK(bare);
    thumbs_icon_image without_arrow = thumbs_test_render_icon(bare);
    DestroyIcon(bare);
    CHECK(im->width == without_arrow.width && im->height == without_arrow.height);
    CHECK(im->width == with_arrow.width && im->height == with_arrow.height);
    int arrow_pixels = 0;
    for (int y = im->height / 2; y < im->height; ++y) {
        for (int x = 0; x < im->width / 2; ++x) {
            const BYTE *ref = pixel(&with_arrow, x, y);
            if (ref[3] > 128 && !pixel(&without_arrow, x, y)[3] && pixel(im, x, y)[3] > 128) ++arrow_pixels;
        }
    }
    CHECK(arrow_pixels > 0);
    free((void *)with_arrow.rgba);
    free((void *)without_arrow.rgba);
    printf("PASS %s target, arrow (%d pixels), ImageList_GetIcon without v6 manifest; overlay indices %u / %u with ICON\n",
           association ? "offline .lnk using target association" : "missing .lnk", arrow_pixels, sys_only, with_icon);
}

static void check_path_fit(void) {
    char dir[FS_PATH_MAX - 6], path[FS_PATH_MAX];
    memset(dir, 'x', sizeof dir - 1);
    dir[sizeof dir - 1] = 0;
    CHECK(fs_join_path(path, sizeof path, dir, "x.exe"));
    CHECK(strlen(path) == sizeof path - 1);
    CHECK(!fs_join_path(path, sizeof path, dir, "x.exe\xc3\xa9.lnk"));
    CHECK(!strcmp(path + strlen(dir), "\\x.exe"));
    puts("PASS an overlong UTF-8 path is rejected even when its truncated bytes name another file");
}

static void check_icon_fallbacks(thumbs_cache *c, icon_notifications *n, thumbs_icon_image *im) {
    const char *paths[] = { SANDBOX "\\absent.exe", "\\\\unreachable.invalid\\share\\absent.exe",
                           "\\\\?\\UNC\\unreachable.invalid\\share\\absent.exe",
                           "::{F22EE027-7273-4AFE-89AE-C9DEF69583EE}" };
    thumbs_icon_key key = { NULL, "exe", 0, THUMBS_ICON_ASSOC, THUMBS_ICON_SMALL, 16 };
    CHECK(wait_icon(c, n, &key, im) == THUMBS_READY);
    BYTE expected[256 * 256 * 4];
    size_t bytes = (size_t)im->width * (size_t)im->height * 4;
    int width = im->width, height = im->height;
    memcpy(expected, im->rgba, bytes);
    for (size_t i = 0; i < _countof(paths); ++i) {
        key.path = paths[i];
        key.source = i == _countof(paths) - 1 ? THUMBS_ICON_TRASH : THUMBS_ICON_FILE;
        CHECK(wait_icon(c, n, &key, im) == THUMBS_READY);
        CHECK(im->width == width && im->height == height && !memcmp(im->rgba, expected, bytes));
    }

    wchar_t dir_suffix[228];
    wmemset(dir_suffix, L'x', _countof(dir_suffix) - 1);
    dir_suffix[_countof(dir_suffix) - 1] = 0;
    CHECK(swprintf_s(long_dir, _countof(long_dir), L"\\\\?\\%hs\\%s", SANDBOX, dir_suffix) > 0);
    CHECK(swprintf_s(long_icon, _countof(long_icon), L"%s\\file.ico", long_dir) > 0);
    CHECK(wcslen(long_icon + 4) >= MAX_PATH);
    CHECK(CreateDirectoryW(long_dir, NULL));
    write_ico(long_icon, ICON_EDGE, 216, 32);
    char path[512];
    CHECK(WideCharToMultiByte(CP_UTF8, 0, long_icon + 4, -1, path, sizeof path, NULL, NULL));
    PIDLIST_ABSOLUTE pidl = NULL;
    HRESULT parsed = SHParseDisplayName(long_icon + 4, NULL, &pidl, 0, NULL);
    SHFILEINFOW file_info = {0};
    bool has_icon = SUCCEEDED(parsed) && pidl && SHGetFileInfoW((const wchar_t *)pidl, 0, &file_info, sizeof file_info,
                       SHGFI_PIDL | SHGFI_SYSICONINDEX | SHGFI_ICON | SHGFI_SHELLICONSIZE | SHGFI_OVERLAYINDEX);
    CoTaskMemFree(pidl);
    key = (thumbs_icon_key){ path, "ico", 0, THUMBS_ICON_FILE, THUMBS_ICON_LARGE, 32 };
    thumbs_result actual = wait_icon(c, n, &key, im);
    bool custom = false;
    if (has_icon) {
        CHECK(actual == THUMBS_READY);
        IImageList *list = NULL;
        HR(SHGetImageList(SHIL_LARGE, &IID_IImageList, (void **)&list));
        HICON raw = ImageList_GetIcon((HIMAGELIST)list, (int)((UINT)file_info.iIcon & 0xFFFFFFu),
                                      ILD_TRANSPARENT | INDEXTOOVERLAYMASK((UINT)file_info.iIcon >> 24));
        IImageList_Release(list);
        CHECK(raw);
        thumbs_icon_image reference = thumbs_test_render_icon(raw);
        DestroyIcon(raw);
        CHECK(reference.width == im->width && reference.height == im->height &&
              !memcmp(im->rgba, reference.rgba, (size_t)im->width * (size_t)im->height * 4));
        free((void *)reference.rgba);
        custom = image_has_color(im, true);
    } else {
        key.source = THUMBS_ICON_ASSOC;
        CHECK(actual == wait_icon(c, n, &key, im));
    }
    if (file_info.hIcon) DestroyIcon(file_info.hIcon);

    char *leaf = strrchr(path, '\\');
    CHECK(leaf && strcpy_s(leaf + 1, sizeof path - (size_t)(leaf + 1 - path), "absent.exe") == 0);
    key = (thumbs_icon_key){ path, "exe", 0, THUMBS_ICON_FILE, THUMBS_ICON_SMALL, 16 };
    CHECK(wait_icon(c, n, &key, im) == THUMBS_READY);
    CHECK(im->width == width && im->height == height && !memcmp(im->rgba, expected, bytes));
    printf("PASS missing, UNC, Trash and long missing fallbacks; long existing file gave %s\n",
           has_icon ? (custom ? "custom PIDL icon" : "generic Shell PIDL icon") : "association fallback");
}

static void check_icon_cache(void) {
    check_icon_alpha();
    check_path_fit();
    check_malformed_icon_sources();
    icon_notifications n = { CreateEventW(NULL, FALSE, FALSE, NULL), 0 };
    extract_entered = CreateEventW(NULL, FALSE, FALSE, NULL);
    extract_continue = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(n.event && extract_entered && extract_continue);
    thumbs_cache *c = thumbs_icons_create(icon_notify, &n);
    CHECK(c);
    HANDLE thread = thumbs_test_thread(c);
    CHECK(thread);
    thumbs_icon_image im;
    thumbs_icon_key key = { NULL, "", 0, THUMBS_ICON_ASSOC, THUMBS_ICON_SMALL, 16 };
    CHECK(thumbs_icon_lookup(c, &key, &im) == THUMBS_NONE);
    CHECK(notices(&n) == 0 && stats(c).queued == 0);
    key.ext = ".txt";
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY);
    const BYTE *shared = im.rgba;
    key.ext = ".TXT"; key.target_px = 2; key.path = "ignored"; key.stamp = 12;
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && im.rgba == shared);
    CHECK(notices(&n) == 1 && stats(c).cached == 1);
    key.ext = "__dfm_noassoc_7f3b__";
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_NONE && !im.rgba);
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_NONE && notices(&n) == 2);
    puts("PASS case-insensitive association key, cached unassociated miss, extensionless immediate miss");

    wchar_t red[1024], blue[1024], link[1024], target[1024], legacy[1024], offline[1024];
    wide(SANDBOX "\\red.ico", red);
    wide(SANDBOX "\\blue.ico", blue);
    wide(SANDBOX "\\missing-target.lnk", link);
    write_ico(red, ICON_EDGE, 216, 32);
    write_ico(blue, ICON_EDGE, 32, 216);
    wide(SANDBOX "\\target-does-not-exist.exe", target);
    create_link(link, target, red);
    wide(SANDBOX "\\legacy.exe", legacy);
    write_legacy_exe(legacy, 1);
    wide(SANDBOX "\\offline-target.lnk", offline);
    create_link(offline, L"\\\\unreachable.invalid\\share\\target.txt", NULL);
    uint64_t stamp = modified(SANDBOX "\\red.ico");
    char copied_path[] = SANDBOX "\\red.ico";
    key = (thumbs_icon_key){ copied_path, "ico", stamp, THUMBS_ICON_FILE, THUMBS_ICON_LARGE, 32 };
    hold_icon(c, &key);
    copied_path[0] = '!';
    key.path = SANDBOX "\\red.ico";
    SetEvent(extract_continue);
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && image_has_color(&im, true));
    key.path = SANDBOX "\\blue.ico"; key.stamp = modified(key.path);
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && image_has_color(&im, false));

    HANDLE f = CreateFileW(red, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    uint64_t new_stamp = stamp + 10000000;
    FILETIME ft = { (DWORD)new_stamp, (DWORD)(new_stamp >> 32) };
    CHECK(SetFileTime(f, NULL, NULL, &ft));
    CloseHandle(f);
    key.path = SANDBOX "\\red.ico"; key.stamp = modified(key.path);
    CHECK(key.stamp != stamp);
    LONG before = notices(&n);
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && image_has_color(&im, true));
    CHECK(notices(&n) == before + 1);
    key.tier = THUMBS_ICON_JUMBO; key.target_px = 144;
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY);
    CHECK(im.low_res && im.native_px <= 48 && im.width == im.native_px);
    CHECK(pixel(&im, im.width / 2, im.height / 4)[3] > 128);
    printf("PASS per-file ICO pixels, copied path, mtime change, Jumbo legacy re-extracted at %d px\n", im.native_px);

    wide(SANDBOX "\\small.ico", target);
    write_ico(target, 24, 216, 32);
    key.path = SANDBOX "\\small.ico"; key.stamp = modified(key.path);
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && image_has_color(&im, true));
    CHECK(im.native_px == 24 && im.low_res == 1);
    printf("PASS 24 px ICO keeps its source edge at Jumbo (Shell bitmap %d px)\n", im.width);

    wide(SANDBOX "\\large.ico", target);
    write_ico(target, 128, 216, 32);
    /* A real Shell list can supply a corner-tucked 48 px cell for this file. Supply a normal Jumbo bitmap. */
    HICON jumbo_icon = LoadImageW(NULL, target, IMAGE_ICON, 256, 256, LR_LOADFROMFILE);
    CHECK(jumbo_icon);
    thumbs_icon_image jumbo = thumbs_test_render_icon(jumbo_icon);
    DestroyIcon(jumbo_icon);
    CHECK(jumbo.rgba && jumbo.native_px == 256);
    thumbs_test_icon_resolution(&jumbo, target);
    CHECK(jumbo.native_px == 128 && jumbo.low_res == 0);
    free((void *)jumbo.rgba);
    puts("PASS 128 px ICO on a normal Jumbo bitmap keeps its source edge and has no legacy frame");

    key = (thumbs_icon_key){ SANDBOX "\\legacy.exe", "exe", 0, THUMBS_ICON_FILE, THUMBS_ICON_EXTRALARGE, 48 };
    for (int tier = THUMBS_ICON_EXTRALARGE; tier <= THUMBS_ICON_JUMBO; ++tier) {
        key.tier = (thumbs_icon_tier)tier;
        key.target_px = tier == THUMBS_ICON_JUMBO ? 144 : 48;
        CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && im.low_res && im.native_px <= 32);
        int sx = 0, sy = 0, count = 0;
        for (int y = 0; y < im.height; ++y) for (int x = 0; x < im.width; ++x) {
            if (pixel(&im, x, y)[3] <= 8) continue;
            sx += x; sy += y; ++count;
        }
        CHECK(count && abs(2 * sx - (im.width - 1) * count) <= 4 * count &&
              abs(2 * sy - (im.height - 1) * count) <= 4 * count);
        printf("PASS centered 32 px PE icon from tier %d at %d px\n", tier, im.native_px);
    }

    key = (thumbs_icon_key){ SANDBOX "\\offline-target.lnk", "lnk", 0, THUMBS_ICON_FILE, THUMBS_ICON_SMALL, 16 };
    ULONGLONG offline_start = GetTickCount64();
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY);
    ULONGLONG offline_ms = GetTickCount64() - offline_start;
    CHECK(offline_ms < 1000);
    check_shortcut_overlay(L".txt", &im, true);
    printf("PASS offline .lnk loaded in %llu ms\n", offline_ms);

    CHECK(SetEnvironmentVariableW(L"DFM_TEST_OFFLINE_SHARE", L"\\\\nonexistent-dfm-host\\share"));
    wide(SANDBOX "\\offline-env-target.lnk", offline);
    create_link(offline, L"%DFM_TEST_OFFLINE_SHARE%\\tool.exe", NULL);
    key.path = SANDBOX "\\offline-env-target.lnk";
    offline_start = GetTickCount64();
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY);
    offline_ms = GetTickCount64() - offline_start;
    CHECK(offline_ms < 1000);
    check_shortcut_overlay(L".exe", &im, true);
    CHECK(SetEnvironmentVariableW(L"DFM_TEST_OFFLINE_SHARE", NULL));
    printf("PASS offline environment-variable .lnk loaded in %llu ms\n", offline_ms);

    key = (thumbs_icon_key){ SANDBOX "\\missing-target.lnk", "lnk", 0, THUMBS_ICON_FILE, THUMBS_ICON_SMALL, 16 };
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY);
    check_shortcut_overlay(link, &im, false);
    key.tier = THUMBS_ICON_JUMBO; key.target_px = 144;
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY && im.low_res && im.native_px <= 56);
    check_icon_fallbacks(c, &n, &im);

    key.stamp++;
    hold_icon(c, &key);
    before = notices(&n);
    thumbs_icons_reset(c);
    CHECK(stats(c).cached == 0);
    CHECK(thumbs_icon_lookup(c, &key, &im) == THUMBS_PENDING);
    CHECK(stats(c).queued == 1);
    SetEvent(extract_continue);
    CHECK(wait_icon(c, &n, &key, &im) == THUMBS_READY);
    CHECK(notices(&n) == before + 1 && stats(c).cached == 1);
    Sleep(30);
    bool measure_idle = GetEnvironmentVariableW(L"DFM_TEST_ICON_IDLE_LONG", NULL, 0) != 0;
    for (int i = 0; i < (measure_idle ? 5 : 1); ++i) {
        ULONG64 cycles_before, cycles_after;
        CHECK(QueryThreadCycleTime(thread, &cycles_before));
        CHECK(WaitForSingleObject(thread, measure_idle ? 30000 : 250) == WAIT_TIMEOUT);
        CHECK(QueryThreadCycleTime(thread, &cycles_after) && cycles_before == cycles_after);
    }
    if (measure_idle) puts("PASS zero icon worker CPU cycles in five 30-second idle windows");
    CHECK(notices(&n) == before + 1);

    key.stamp++;
    hold_icon(c, &key);
    before = notices(&n);
    ULONGLONG start = GetTickCount64();
    thumbs_icons_close(c);
    CHECK(GetTickCount64() - start < 250 && WaitForSingleObject(thread, 0) == WAIT_TIMEOUT);
    SetEvent(extract_continue);
    CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
    CHECK(notices(&n) == before);
    CloseHandle(thread);
    CloseHandle(extract_entered);
    CloseHandle(extract_continue);
    CloseHandle(n.event);
    puts("PASS reset suppresses stale completion, zero settled worker cycles, close detaches while work is in flight");
}

int main(void) {
    IWICImagingFactory *wic = NULL;
    thumbs_cache *c;
    thumbs_image image;
    thumbs_stats s;
    size_t peak = 0;
    char path[1024];
    wchar_t target[1024], source[1024];
    HANDLE text;
    DWORD written;
    uint64_t png_time;
    int i;
    CHECK(CreateDirectoryA(DFM_TEST_WORK, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(CreateDirectoryA(SANDBOX, NULL)); /* Refuse to reuse any pre-existing files. */
    CHECK(atexit(cleanup) == 0);
    HR(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    HR(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                        &IID_IWICImagingFactory, (void **)&wic));
    write_image(wic, SANDBOX "\\sample.png", 1);
    write_image(wic, SANDBOX "\\sample.jpg", 0);
    IWICImagingFactory_Release(wic);
    text = CreateFileA(SANDBOX "\\plain.txt", GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(text != INVALID_HANDLE_VALUE);
    CHECK(WriteFile(text, "plain text", 10, &written, NULL) && written == 10);
    CloseHandle(text);
    c = thumbs_create();
    CHECK(c);
    png_time = modified(SANDBOX "\\sample.png");
    CHECK(wait_image(c, SANDBOX "\\sample.png", 64, png_time, &image) == THUMBS_READY);
    check_pixels(&image, 64, 1);
    CHECK(wait_image(c, SANDBOX "\\sample.jpg", 128, modified(SANDBOX "\\sample.jpg"), &image) == THUMBS_READY);
    check_pixels(&image, 128, 0);
    CHECK(wait_image(c, SANDBOX "\\plain.txt", 64, modified(SANDBOX "\\plain.txt"), &image) == THUMBS_NONE);
    CHECK(!image.rgba && !image.width && !image.height);
    CHECK(thumbs_get(c, SANDBOX "\\sample.png", 64, png_time + 1, &image) == THUMBS_MISSING);
    puts("PASS PNG/JPEG dimensions, top-down straight RGBA, text has no thumbnail, mtime key");

    wide(SANDBOX "\\sample.png", source);
    /* Unique names in one folder defeat path cache hits. Decode enough pixels to
       exceed the cache several times, not merely enqueue and drop 500 requests. */
    for (i = 0; i < 500; ++i) {
        CHECK(snprintf(path, sizeof(path), SANDBOX "\\image-%03d.png", i) > 0);
        wide(path, target);
        CHECK(CreateHardLinkW(target, source, NULL));
        CHECK(wait_image(c, path, 512, png_time, &image) == THUMBS_READY);
        check_pixels(&image, 512, 1);
        s = stats(c);
        if (s.bytes > peak) peak = s.bytes;
    }
    CHECK(peak > THUMBS_MEMORY_CAP / 2);
    CHECK(s.cached < 500);
    CHECK(thumbs_get(c, SANDBOX "\\image-000.png", 512, png_time, &image) == THUMBS_MISSING);
    printf("PASS 500 thumbnails, eviction, peak owned/reserved bytes %zu <= %zu\n", peak, THUMBS_MEMORY_CAP);

    for (i = 0; i < 500; ++i) {
        CHECK(snprintf(path, sizeof(path), SANDBOX "\\image-%03d.png", i) > 0);
        (void)thumbs_request(c, path, 1024, png_time);
        (void)stats(c);
    }
    while (!thumbs_drop_unrequested(c)) Sleep(1);
    /* An empty next frame withdraws all queued work; only an active Shell call
       is allowed to finish. No UI call waits for that extraction. */
    while (!thumbs_drop_unrequested(c)) Sleep(1);
    s = stats(c);
    CHECK(s.queued == 0);
    puts("PASS rapid scrolling stays bounded and off-screen requests are dropped");
    thumbs_destroy(c);
    check_icon_cache();
    CoUninitialize();
    return 0;
}
