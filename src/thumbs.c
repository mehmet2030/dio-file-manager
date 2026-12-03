#include "crash.h"
#define COBJMACROS
#include "thumbs.h"
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <commoncontrols.h>
#include <commctrl.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "comctl32.lib")

#define ENTRY_CAP 1024
#define ICON_ENTRY_CAP 1024
#define PATH_BYTES_LIMIT 131069
#define ICON_INDEX_MASK 0x00FFFFFFu
enum { EMPTY, QUEUED, RUNNING, NONE, READY };
typedef struct thumb_entry {
    char *path;
    const wchar_t *ext; /* Lowercase, with leading dot for SHGFI_USEFILEATTRIBUTES. */
    uint64_t mtime, used, frame;
    size_t bytes, path_bytes;
    thumbs_icon_image image;
    thumbs_icon_source source;
    thumbs_icon_tier tier;
    unsigned generation;
    int size, state, cancelled;
} thumb_entry;
struct thumbs_cache {
    CRITICAL_SECTION lock;
    HANDLE wake, thread;
    void (*notify)(void *ctx);
    void *notify_ctx;
    int stop;
    bool icons;
    int unassociated;
    unsigned queued, generation;
    uint64_t clock, frame;
    size_t bytes;
    int entry_cap;
    thumb_entry *entries;
};

static void discard(thumbs_cache *c, thumb_entry *e) {
    if (e->state == QUEUED) --c->queued;
    c->bytes -= e->bytes + e->path_bytes;
    free((void *)e->image.rgba);
    free(e->path);
    memset(e, 0, sizeof(*e));
}

static thumb_entry *find(thumbs_cache *c, const char *path, int size, uint64_t mtime,
                         thumbs_icon_source source, thumbs_icon_tier tier, const wchar_t *ext) {
    int i;
    for (i = 0; i < c->entry_cap; ++i) {
        thumb_entry *e = &c->entries[i];
        if (e->state && e->size == size && e->mtime == mtime && e->generation == c->generation &&
            e->source == source && e->tier == tier && !strcmp(e->path, path) &&
            (!ext || source == THUMBS_ICON_FILE || !wcscmp(e->ext, ext)))
            return e;
    }
    return NULL;
}

static thumb_entry *oldest(thumbs_cache *c, int queued_only) {
    thumb_entry *best = NULL;
    int i;
    for (i = 0; i < c->entry_cap; ++i) {
        thumb_entry *e = &c->entries[i];
        if (!e->state || e->state == RUNNING || (queued_only && e->state != QUEUED)) continue;
        if (!best || e->used < best->used) best = e;
    }
    return best;
}

static thumbs_icon_image extract(const wchar_t *path, int size) {
    IShellItemImageFactory *factory = NULL;
    HBITMAP bitmap = NULL;
    BITMAP bm;
    BITMAPINFO info;
    HDC dc;
    SIZE requested = { size, size };
    thumbs_icon_image image = {0};
    unsigned char *pixels = NULL;
    size_t count, i;
    HRESULT hr = SHCreateItemFromParsingName(path, NULL, &IID_IShellItemImageFactory, (void **)&factory);
    if (FAILED(hr)) return image;
    hr = IShellItemImageFactory_GetImage(factory, requested, SIIGBF_THUMBNAILONLY, &bitmap);
    IShellItemImageFactory_Release(factory);
    if (FAILED(hr) || !bitmap) goto done;
    if (!GetObjectW(bitmap, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0 ||
        bm.bmWidth > size || bm.bmHeight > size) goto done;
    count = (size_t)bm.bmWidth * (size_t)bm.bmHeight;
    pixels = malloc(count * 4);
    if (!pixels) goto done;
    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = bm.bmWidth;
    info.bmiHeader.biHeight = -bm.bmHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    dc = CreateCompatibleDC(NULL);
    if (!dc) goto done;
    i = (size_t)GetDIBits(dc, bitmap, 0, (UINT)bm.bmHeight, pixels, &info, DIB_RGB_COLORS);
    DeleteDC(dc);
    if (i != (size_t)bm.bmHeight) goto done;
    /* Shell thumbnails expose straight BGRA. Preserve even wholly transparent
       32-bit images; only 24-bit sources need their unused alpha filled in. */
    for (i = 0; i < count; ++i) {
        unsigned char *p = pixels + 4 * i;
        unsigned char blue = p[0];
        p[0] = p[2];
        p[2] = blue;
        if (bm.bmBitsPixel < 32) p[3] = 255;
    }
    image.rgba = pixels;
    image.width = bm.bmWidth;
    image.height = bm.bmHeight;
    pixels = NULL;
done:
    free(pixels);
    if (bitmap) DeleteObject(bitmap);
    return image;
}

static void icon_pixels(HICON icon, thumbs_icon_image *image) {
    ICONINFO icon_info;
    BITMAP bm;
    if (!GetIconInfo(icon, &icon_info)) return;
    int ok = GetObjectW(icon_info.hbmColor ? icon_info.hbmColor : icon_info.hbmMask, sizeof(bm), &bm);
    if (icon_info.hbmColor) DeleteObject(icon_info.hbmColor);
    else if (ok) bm.bmHeight /= 2;
    DeleteObject(icon_info.hbmMask);
    if (!ok || bm.bmWidth <= 0 || bm.bmHeight <= 0 || bm.bmWidth > 256 || bm.bmHeight > 256) return;

    BITMAPINFO info = { { sizeof(BITMAPINFOHEADER), bm.bmWidth, -bm.bmHeight, 1, 32, BI_RGB } };
    size_t bytes = (size_t)bm.bmWidth * (size_t)bm.bmHeight * 4;
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return;
    unsigned char *bits[2] = {0};
    HBITMAP dib[2] = {0};
    for (int pass = 0; pass < 2; ++pass) {
        dib[pass] = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&bits[pass], NULL, 0);
        if (!dib[pass]) goto done;
        memset(bits[pass], pass ? 255 : 0, bytes);
        HGDIOBJ old = SelectObject(dc, dib[pass]);
        if (!old) goto done;
        BOOL drawn = DrawIconEx(dc, 0, 0, icon, bm.bmWidth, bm.bmHeight, 0, NULL, DI_NORMAL);
        GdiFlush();
        SelectObject(dc, old);
        if (!drawn) goto done;
    }

    unsigned char *rgba = malloc(bytes);
    if (!rgba) goto done;
    for (size_t i = 0; i < bytes; i += 4) {
        const unsigned char *black = bits[0] + i, *white = bits[1] + i;
        int diff = 0;
        bool invert = false;
        for (int ch = 0; ch < 3; ++ch) {
            int d = white[ch] - black[ch];
            if (d < 0) invert = true;
            if (d > diff) diff = d;
        }
        if (invert) {
            /* Straight RGBA cannot invert its destination. Keep the XOR shape visible. */
            rgba[i] = rgba[i + 1] = rgba[i + 2] = 128;
            rgba[i + 3] = 255;
            continue;
        }
        int a = 255 - diff;
        for (int ch = 0; ch < 3; ++ch) {
            int v = a ? (black[2 - ch] * 255 + a / 2) / a : 0;
            rgba[i + (size_t)ch] = (unsigned char)(v > 255 ? 255 : v);
        }
        rgba[i + 3] = (unsigned char)a;
    }
    *image = (thumbs_icon_image){ rgba, bm.bmWidth, bm.bmHeight,
                                 bm.bmWidth > bm.bmHeight ? bm.bmWidth : bm.bmHeight, 0 };
done:
    DeleteDC(dc);
    for (int i = 0; i < 2; ++i) if (dib[i]) DeleteObject(dib[i]);
}

static bool corner_icon(const thumbs_icon_image *im, thumbs_icon_tier tier) {
    static const int min_edge[] = { 0, 28, 40, 128 };
    static const int min_limit[] = { 0, 6, 8, 64 };
    static const int max_limit[] = { 0, 20, 36, 64 };
    if (!im->rgba || tier == THUMBS_ICON_SMALL ||
        im->width < min_edge[tier] || im->height < min_edge[tier]) return false;
    bool near_top = false, near_left = false;
    size_t i = 0;
    for (int y = 0; y < im->height; ++y) {
        for (int x = 0; x < im->width; ++x, ++i) {
            if (im->rgba[i * 4 + 3] <= 8) continue;
            if (x >= max_limit[tier] || y >= max_limit[tier]) return false;
            if (y < min_limit[tier]) near_top = true;
            if (x < min_limit[tier]) near_left = true;
        }
    }
    return near_top && near_left;
}

static void list_icon(int shil, int index, UINT overlay, thumbs_icon_image *image) {
    IImageList *list = NULL;
    if (SUCCEEDED(SHGetImageList(shil, &IID_IImageList, (void **)&list))) {
        HICON icon = ImageList_GetIcon((HIMAGELIST)list, index, ILD_TRANSPARENT | INDEXTOOVERLAYMASK(overlay));
        IImageList_Release(list);
        if (icon) {
            icon_pixels(icon, image);
            DestroyIcon(icon);
        }
    }
}

static int icon_entry_edge(const BYTE *entry) {
    if (!entry[0] || !entry[1]) return 256;
    return entry[0] > entry[1] ? entry[0] : entry[1];
}

static BOOL CALLBACK pe_icon_edge(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR ctx) {
    HRSRC res = FindResourceW(module, name, type);
    DWORD size = res ? SizeofResource(module, res) : 0;
    HGLOBAL data = size >= 6 ? LoadResource(module, res) : NULL;
    const BYTE *dir = data ? LockResource(data) : NULL;
    if (dir && dir[2] == 1 && !dir[3]) {
        unsigned count = dir[4] | (unsigned)dir[5] << 8;
        int *edge = (int *)ctx;
        if (count <= (size - 6) / 14) for (unsigned i = 0; i < count; ++i) {
            int px = icon_entry_edge(dir + 6 + 14 * i);
            if (px > *edge) *edge = px;
        }
    }
    return FALSE; /* The default executable icon is the first group. */
}

static int file_icon_edge(const wchar_t *path, const wchar_t *ext) {
    int edge = 0;
    if (!wcscmp(ext, L".exe") || !wcscmp(ext, L".scr")) {
        HMODULE module = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (module) {
            EnumResourceNamesW(module, MAKEINTRESOURCEW(14), pe_icon_edge, (LONG_PTR)&edge);
            FreeLibrary(module);
        }
    } else if (!wcscmp(ext, L".ico")) {
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER length;
            BYTE dir[16];
            DWORD got;
            if (GetFileSizeEx(f, &length) && ReadFile(f, dir, 6, &got, NULL) && got == 6 &&
                dir[2] == 1 && !dir[3]) {
                unsigned count = dir[4] | (unsigned)dir[5] << 8;
                DWORD dir_end = 6 + 16 * count;
                while (dir_end <= length.QuadPart && count-- && edge < 256) {
                    if (!ReadFile(f, dir, sizeof dir, &got, NULL) || got != sizeof dir) { edge = 0; break; }
                    DWORD bytes, offset;
                    memcpy(&bytes, dir + 8, sizeof bytes);
                    memcpy(&offset, dir + 12, sizeof offset);
                    if (!bytes || offset < dir_end || (uint64_t)offset + bytes > (uint64_t)length.QuadPart) {
                        edge = 0;
                        break;
                    }
                    int px = icon_entry_edge(dir);
                    if (px > edge) edge = px;
                }
            }
            CloseHandle(f);
        }
    }
    return edge;
}

static void icon_resolution(thumbs_icon_image *image, int file_edge, bool tucked) {
    if (file_edge > 0 && file_edge < image->native_px) image->native_px = file_edge;
    image->low_res = image->rgba && (tucked || image->native_px <= 48);
}

static void shell_icon(const wchar_t *item, UINT flags, thumbs_icon_tier tier,
                       bool link, int unassociated, int file_edge, thumbs_icon_image *image) {
    static const int sizes[] = { SHIL_SMALL, SHIL_LARGE, SHIL_EXTRALARGE, SHIL_JUMBO };
    SHFILEINFOW sfi = {0};
    /* OVERLAYINDEX requires ICON. Keep the returned HICON for fallback. */
    UINT query = flags | SHGFI_SYSICONINDEX | SHGFI_OVERLAYINDEX | SHGFI_ICON | SHGFI_SHELLICONSIZE |
                 (tier == THUMBS_ICON_SMALL ? SHGFI_SMALLICON : 0) | (link ? SHGFI_LINKOVERLAY : 0);
    if (SHGetFileInfoW(item, FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi, query)) {
        int index = (int)((UINT)sfi.iIcon & ICON_INDEX_MASK);
        UINT overlay = (UINT)sfi.iIcon >> 24;
        if (flags != SHGFI_USEFILEATTRIBUTES || index != unassociated) {
            /* A shortcut overlay may extend beyond the corner occupied by its base icon. */
            thumbs_icon_tier actual = tier;
            /* Some Shell image lists center and upscale a small source instead of corner-tucking it. */
            if (file_edge > 0 && file_edge <= 32 && actual >= THUMBS_ICON_EXTRALARGE)
                actual = file_edge <= 16 ? THUMBS_ICON_SMALL : THUMBS_ICON_LARGE;
            if (!link || overlay) {
                for (;;) {
                    list_icon(sizes[actual], index, actual == THUMBS_ICON_SMALL ? overlay : 0, image);
                    if (!corner_icon(image, actual)) break;
                    free((void *)image->rgba);
                    *image = (thumbs_icon_image){0};
                    --actual;
                }
                if (overlay && image->rgba && actual != THUMBS_ICON_SMALL) {
                    free((void *)image->rgba);
                    *image = (thumbs_icon_image){0};
                    list_icon(sizes[actual], index, overlay, image);
                }
            }
            if (!image->rgba && sfi.hIcon) icon_pixels(sfi.hIcon, image);
            icon_resolution(image, file_edge, actual != tier);
        }
    }
    if (sfi.hIcon) DestroyIcon(sfi.hIcon);
}

static bool per_file_icon(const wchar_t *ext) {
    if (wcslen(ext) != 4) return false;
    for (const wchar_t *type = L".exe" L".lnk" L".ico" L".scr" L".cur" L".ani" L".url"; *type; type += 4)
        if (!wmemcmp(ext, type, 4)) return true;
    return false;
}

static bool remote_path(const wchar_t *path) {
    if (!_wcsnicmp(path, L"\\\\?\\UNC\\", 8)) return true;
    if (!wcsncmp(path, L"\\\\?\\", 4)) path += 4;
    if (path[0] == L'\\' && path[1] == L'\\') return true;
    wchar_t root[] = { path[0], L':', L'\\', 0 };
    return path[0] && path[1] == L':' && GetDriveTypeW(root) == DRIVE_REMOTE;
}

/* Inspect the saved paths without resolving the shortcut or opening its target. */
static bool remote_shortcut_target(const wchar_t *path, wchar_t target[32768]) {
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    wchar_t icon[MAX_PATH] = L"";
    int index;
    bool offline = false;
    if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link))) {
        if (SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&file))) {
            if (SUCCEEDED(IPersistFile_Load(file, path, STGM_READ))) {
                IShellLinkW_GetIconLocation(link, icon, MAX_PATH, &index);
                wchar_t raw[MAX_PATH] = L"";
                if ((!icon[0] || remote_path(icon)) &&
                    IShellLinkW_GetPath(link, raw, MAX_PATH, NULL, SLGP_RAWPATH) == S_OK) {
                    DWORD chars = ExpandEnvironmentStringsW(raw, target, 32768);
                    if (!chars || chars > 32768) wcscpy_s(target, 32768, raw);
                    offline = remote_path(target);
                }
            }
            IPersistFile_Release(file);
        }
        IShellLinkW_Release(link);
    }
    return offline;
}

static void extract_icon(thumbs_cache *c, const thumb_entry *e, wchar_t *path, int len, thumbs_icon_image *image) {
    bool link = !wcscmp(e->ext, L".lnk");
    if (len > 4 && !wcsncmp(path, L"\\\\?\\", 4)) { path += 4; len -= 4; }
    if (len > 1 && e->source != THUMBS_ICON_ASSOC && per_file_icon(e->ext)) {
        UINT flags = 0;
        int edge = 0;
        const wchar_t *item = NULL;
        PIDLIST_ABSOLUTE pidl = NULL;
        bool parse = e->source == THUMBS_ICON_TRASH;
        if (e->source == THUMBS_ICON_FILE && len >= 4 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
            wchar_t root[] = { path[0], L':', L'\\', 0 };
            if (GetDriveTypeW(root) != DRIVE_REMOTE) {
                bool long_path = len > MAX_PATH;
                wchar_t *attributes = path;
                if (long_path) {
                    for (int i = 0; i < len - 1; ++i) if (path[i] == L'/') path[i] = L'\\';
                    attributes -= 4; /* The worker reserves space for the Win32 path prefix. */
                    memcpy(attributes, L"\\\\?\\", 4 * sizeof(*attributes));
                }
                if (GetFileAttributesW(attributes) != INVALID_FILE_ATTRIBUTES) {
                    wchar_t target[32768];
                    if (link && remote_shortcut_target(attributes, target)) {
                        const wchar_t *name = wcsrchr(target, L'\\');
                        const wchar_t *ext = wcsrchr(name ? name + 1 : target, L'.');
                        shell_icon(ext && ext[1] ? ext : e->ext, SHGFI_USEFILEATTRIBUTES, e->tier, true, -1, 0, image);
                        return;
                    }
                    if (e->tier >= THUMBS_ICON_EXTRALARGE) edge = file_icon_edge(attributes, e->ext);
                    if (long_path) parse = true;
                    else item = path;
                }
            }
        }
        if (parse && SUCCEEDED(SHParseDisplayName(path, NULL, &pidl, 0, NULL)) && pidl) {
            item = (const wchar_t *)pidl;
            flags = SHGFI_PIDL;
        }
        if (item) shell_icon(item, flags, e->tier, link, -1, edge, image);
        CoTaskMemFree(pidl);
        if (image->rgba) return;
    }
    if (c->unassociated == -2) {
        SHFILEINFOW sfi = {0};
        c->unassociated = SHGetFileInfoW(L".__dfm_noassoc_7f3a__", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi,
                                        SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES)
                          ? (int)((UINT)sfi.iIcon & ICON_INDEX_MASK) : -1;
    }
    if (*e->ext) shell_icon(e->ext, SHGFI_USEFILEATTRIBUTES, e->tier, link, c->unassociated, 0, image);
}

static void free_cache(thumbs_cache *c) {
    if (c->thread) CloseHandle(c->thread);
    if (c->wake) CloseHandle(c->wake);
    for (int i = 0; i < c->entry_cap; ++i) if (c->entries[i].state) discard(c, &c->entries[i]);
    DeleteCriticalSection(&c->lock);
    free(c);
}

#ifdef DFM_TEST_WORK
void thumbs_test_before_icon_extract(void);
int thumbs_test_file_icon_edge(const wchar_t *path, const wchar_t *ext) { return file_icon_edge(path, ext); }
void thumbs_test_icon_resolution(thumbs_icon_image *image, const wchar_t *ico) {
    icon_resolution(image, file_icon_edge(ico, L".ico"), false);
}
thumbs_icon_image thumbs_test_render_icon(HICON icon) {
    thumbs_icon_image image = {0};
    icon_pixels(icon, &image);
    return image;
}
HANDLE thumbs_test_thread(thumbs_cache *c) {
    HANDLE thread = NULL, self = GetCurrentProcess();
    DuplicateHandle(self, c->thread, self, &thread, THREAD_QUERY_INFORMATION | SYNCHRONIZE, FALSE, 0);
    return thread;
}
#endif

static unsigned __stdcall run(void *arg) {
    crash_thread_init();
    thumbs_cache *c = arg;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    unsigned icon_generation = 0;
    for (;;) {
        thumb_entry *e = NULL;
        thumbs_icon_image image = {0};
        wchar_t path[32768 + 4];
        wchar_t *name = path + 4;
        int i, valid;
        EnterCriticalSection(&c->lock);
        if (c->stop) { LeaveCriticalSection(&c->lock); break; }
        for (i = 0; i < c->entry_cap; ++i) {
            thumb_entry *candidate = &c->entries[i];
            if (candidate->state == QUEUED && (!e || candidate->used > e->used)) e = candidate;
        }
        if (!e) {
            LeaveCriticalSection(&c->lock);
            WaitForSingleObject(c->wake, INFINITE);
            continue;
        }
        e->state = RUNNING;
        --c->queued;
        i = e->size;
        LeaveCriticalSection(&c->lock);
        valid = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, e->path, -1, name, 32768);
        if (SUCCEEDED(com)) {
            if (c->icons) {
                if (e->generation != icon_generation) {
                    icon_generation = e->generation;
                    c->unassociated = -2;
                }
#ifdef DFM_TEST_WORK
                thumbs_test_before_icon_extract();
#endif
                extract_icon(c, e, name, valid, &image);
            } else if (valid) image = extract(name, i);
        }
        EnterCriticalSection(&c->lock);
        if (c->stop || e->cancelled || e->generation != c->generation) {
            free((void *)image.rgba);
            discard(c, e);
        } else {
            size_t bytes = (size_t)image.width * (size_t)image.height * 4;
            c->bytes -= e->bytes - bytes;
            e->bytes = bytes;
            e->image = image;
            e->state = image.rgba ? READY : NONE;
            /* The callback posts a message. Keep it serialized with reset and close. */
            if (c->notify) c->notify(c->notify_ctx);
        }
        LeaveCriticalSection(&c->lock);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    if (c->icons) free_cache(c);
    return 0;
}

static thumbs_cache *create_cache(bool icons, void (*notify)(void *), void *ctx) {
    int entry_cap = icons ? ICON_ENTRY_CAP : ENTRY_CAP;
    size_t bytes = sizeof(thumbs_cache) + (size_t)entry_cap * sizeof(thumb_entry);
    thumbs_cache *c = calloc(1, bytes);
    if (!c) return NULL;
    InitializeCriticalSection(&c->lock);
    c->icons = icons;
    c->notify = notify;
    c->notify_ctx = ctx;
    c->unassociated = -2;
    c->entry_cap = entry_cap;
    c->entries = (thumb_entry *)(c + 1);
    c->bytes = bytes;
    c->frame = 1;
    c->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (c->wake) c->thread = (HANDLE)_beginthreadex(NULL, 0, run, c, 0, NULL);
    if (!c->thread) { free_cache(c); return NULL; }
    return c;
}

thumbs_cache *thumbs_create(void) { return create_cache(false, NULL, NULL); }

thumbs_cache *thumbs_icons_create(void (*notify)(void *ctx), void *ctx) {
    return create_cache(true, notify, ctx);
}

void thumbs_destroy(thumbs_cache *c) {
    if (!c) return;
    bool icons = c->icons;
    thumbs_icons_close(c);
    if (!icons) {
        WaitForSingleObject(c->thread, INFINITE);
        free_cache(c);
    }
}

void thumbs_icons_reset(thumbs_cache *c) {
    if (!c) return;
    EnterCriticalSection(&c->lock);
    ++c->generation;
    for (int i = 0; i < c->entry_cap; ++i) {
        thumb_entry *e = &c->entries[i];
        if (e->state && e->state != RUNNING) discard(c, e);
    }
    LeaveCriticalSection(&c->lock);
}

void thumbs_icons_close(thumbs_cache *c) {
    if (!c) return;
    EnterCriticalSection(&c->lock);
    c->notify = NULL;
    c->stop = 1;
    SetEvent(c->wake);
    LeaveCriticalSection(&c->lock);
}

/* Own the path and extension in a single allocation. The worker's reservation
   covers the largest possible bitmap even at a small requested icon size. */
static thumb_entry *enqueue(thumbs_cache *c, const char *path, size_t len, int size, uint64_t mtime,
                            const wchar_t *ext, int reserve_px) {
    thumb_entry *e;
    size_t reservation = (size_t)reserve_px * (size_t)reserve_px * 4;
    size_t ext_off = ext ? (len + 2) & ~(size_t)1 : len + 1;
    size_t path_bytes = ext_off + (ext ? (wcslen(ext) + 1) * sizeof(*ext) : 0);
    size_t cap = c->icons ? THUMBS_MEMORY_CAP / 2 : THUMBS_MEMORY_CAP;
    int i;
    for (;;) {
        e = NULL;
        for (i = 0; i < c->entry_cap; ++i) if (!c->entries[i].state) { e = &c->entries[i]; break; }
        if (e && c->bytes + reservation + path_bytes <= cap) break;
        e = oldest(c, 0);
        if (!e) return NULL;
        discard(c, e);
    }
    e->path = malloc(path_bytes);
    if (!e->path) return NULL;
    memcpy(e->path, path, len + 1);
    if (ext) e->ext = memcpy(e->path + ext_off, ext, path_bytes - ext_off);
    e->path_bytes = path_bytes;
    e->bytes = reservation;
    e->mtime = mtime;
    e->size = size;
    e->used = ++c->clock;
    e->frame = c->frame;
    e->generation = c->generation;
    e->state = QUEUED;
    c->bytes += reservation + path_bytes;
    ++c->queued;
    SetEvent(c->wake);
    return e;
}

int thumbs_request(thumbs_cache *c, const char *path, int size, uint64_t mtime) {
    if (!c || !path || !*path || size < 1 || size > 1024) return 0;
    size_t len = strnlen(path, PATH_BYTES_LIMIT);
    if (len == PATH_BYTES_LIMIT || !TryEnterCriticalSection(&c->lock)) return 0;
    thumb_entry *e = find(c, path, size, mtime, 0, 0, NULL);
    if (e) {
        e->used = ++c->clock;
        e->frame = c->frame;
        e->cancelled = 0;
    } else {
        if (c->queued == THUMBS_QUEUE_CAP) discard(c, oldest(c, 1));
        e = enqueue(c, path, len, size, mtime, NULL, size);
    }
    LeaveCriticalSection(&c->lock);
    return e != NULL;
}

thumbs_result thumbs_get(thumbs_cache *c, const char *path, int size, uint64_t mtime, thumbs_image *out) {
    thumb_entry *e;
    thumbs_result result = THUMBS_MISSING;
    if (out) memset(out, 0, sizeof(*out));
    if (!c || !path || !out) return result;
    if (!TryEnterCriticalSection(&c->lock)) return THUMBS_PENDING;
    e = find(c, path, size, mtime, 0, 0, NULL);
    if (e) {
        e->used = ++c->clock;
        result = e->state == READY ? THUMBS_READY : e->state == NONE ? THUMBS_NONE : THUMBS_PENDING;
        if (result == THUMBS_READY) *out = (thumbs_image){ e->image.rgba, e->image.width, e->image.height };
    }
    LeaveCriticalSection(&c->lock);
    return result;
}

thumbs_result thumbs_icon_lookup(thumbs_cache *c, const thumbs_icon_key *key, thumbs_icon_image *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!c || !c->icons || !key || !out || !key->ext || (unsigned)key->source > THUMBS_ICON_TRASH ||
        (unsigned)key->tier > THUMBS_ICON_JUMBO) return THUMBS_NONE;
    const char *suffix = key->ext + (*key->ext == '.');
    bool assoc = key->source == THUMBS_ICON_ASSOC;
    if ((!*suffix && assoc) || strpbrk(suffix, "\\/:")) return THUMBS_NONE;
    wchar_t ext[MAX_PATH];
    int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, suffix, -1, ext + 1, MAX_PATH - 1);
    if (!chars) return THUMBS_NONE;
    ext[0] = *suffix ? L'.' : 0;
    CharLowerBuffW(ext + 1, (DWORD)(chars - 1));
    const char *path = !assoc && key->path ? key->path : "";
    size_t len = strnlen(path, PATH_BYTES_LIMIT);
    if (len == PATH_BYTES_LIMIT) return THUMBS_NONE;
    int size = key->target_px < 16 ? 16 : key->target_px > 256 ? 256 : key->target_px;
    uint64_t stamp = assoc ? 0 : key->stamp;
    if (!TryEnterCriticalSection(&c->lock)) return THUMBS_MISSING;
    thumb_entry *e = find(c, path, size, stamp, key->source, key->tier, ext);
    if (!e && c->queued < THUMBS_QUEUE_CAP) {
        e = enqueue(c, path, len, size, stamp, ext, 256);
        if (e) { e->source = key->source; e->tier = key->tier; }
    }
    thumbs_result result = THUMBS_MISSING;
    if (e) {
        e->used = ++c->clock;
        e->frame = c->frame;
        e->cancelled = 0;
        result = e->state == READY ? THUMBS_READY : e->state == NONE ? THUMBS_NONE : THUMBS_PENDING;
        if (result == THUMBS_READY) *out = e->image;
    }
    LeaveCriticalSection(&c->lock);
    return result;
}

int thumbs_drop_unrequested(thumbs_cache *c) {
    int i;
    if (!c || !TryEnterCriticalSection(&c->lock)) return 0;
    for (i = 0; i < c->entry_cap; ++i) {
        thumb_entry *e = &c->entries[i];
        if (e->frame == c->frame) continue;
        if (e->state == QUEUED) discard(c, e);
        else if (e->state == RUNNING) e->cancelled = 1;
    }
    ++c->frame;
    LeaveCriticalSection(&c->lock);
    return 1;
}

int thumbs_get_stats(thumbs_cache *c, thumbs_stats *out) {
    int i;
    if (!c || !out || !TryEnterCriticalSection(&c->lock)) return 0;
    memset(out, 0, sizeof(*out));
    out->bytes = c->bytes;
    out->queued = c->queued;
    for (i = 0; i < c->entry_cap; ++i) {
        int state = c->entries[i].state;
        if (state == READY || state == NONE) ++out->cached;
        if (state == RUNNING) ++out->running;
    }
    LeaveCriticalSection(&c->lock);
    return 1;
}
