#include "install_gate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

/* The install gate, moved verbatim from the removed auto-updater (src/update.c).
 * Only the names changed (update_* -> install_*); the mutex name
 * Local\DioFmUpdate_<hash> is byte-identical because install.ps1 and the
 * shipped launchers use the same name. */

static bool gui_executable(const void *data, DWORD size) {
    const unsigned char *p = data;
    if (size < 256 || memcmp(p, "MZ", 2)) return false;
    DWORD offset; memcpy(&offset, p + 60, 4);
    const DWORD fixed = offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory);
    if (offset < 64 || offset > size - 24 - fixed || memcmp(p + offset, "PE\0\0", 4)) return false;
    IMAGE_FILE_HEADER file;
    IMAGE_OPTIONAL_HEADER64 image;
    memcpy(&file, p + offset + 4, sizeof file);
    memcpy(&image, p + offset + 24, fixed);
    size_t table = (size_t)offset + 24 + file.SizeOfOptionalHeader;
    if (file.Machine != IMAGE_FILE_MACHINE_AMD64 || (file.Characteristics & 0x2002) != 2 ||
        image.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || image.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_GUI ||
        !file.NumberOfSections || file.NumberOfSections > 96 ||
        image.NumberOfRvaAndSizes > IMAGE_NUMBEROF_DIRECTORY_ENTRIES ||
        file.SizeOfOptionalHeader < fixed + image.NumberOfRvaAndSizes * sizeof(IMAGE_DATA_DIRECTORY) ||
        table + file.NumberOfSections * sizeof(IMAGE_SECTION_HEADER) > image.SizeOfHeaders ||
        image.SizeOfHeaders > size ||
        image.FileAlignment < 512 || (image.FileAlignment & (image.FileAlignment - 1)) ||
        image.SectionAlignment < image.FileAlignment || (image.SectionAlignment & (image.SectionAlignment - 1)) ||
        (image.SectionAlignment < 4096 && image.SectionAlignment != image.FileAlignment) ||
        image.SizeOfImage < image.SizeOfHeaders || (image.SizeOfImage % image.SectionAlignment) ||
        (image.AddressOfEntryPoint && image.AddressOfEntryPoint >= image.SizeOfImage)) return false;
    bool entry = false;
    for (WORD i = 0; i < file.NumberOfSections; i++) {
        IMAGE_SECTION_HEADER section;
        memcpy(&section, p + table + i * sizeof section, sizeof section);
        DWORD span = section.Misc.VirtualSize > section.SizeOfRawData ? section.Misc.VirtualSize : section.SizeOfRawData;
        if ((uint64_t)section.VirtualAddress + span > image.SizeOfImage) return false;
        if (section.SizeOfRawData && (section.PointerToRawData < image.SizeOfHeaders ||
            (uint64_t)section.PointerToRawData + section.SizeOfRawData > size)) return false;
        if (section.SizeOfRawData && (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) &&
            (!image.AddressOfEntryPoint || (image.AddressOfEntryPoint >= section.VirtualAddress &&
             image.AddressOfEntryPoint - section.VirtualAddress < section.SizeOfRawData))) entry = true;
    }
    return entry;
}
static void gate_name(const wchar_t *path, const wchar_t *kind, wchar_t out[64]) {
    uint64_t hash = 14695981039346656037ull;
    for (; *path; path++) { hash ^= (unsigned)towlower(*path == '/' ? L'\\' : *path); hash *= 1099511628211ull; }
    swprintf_s(out, 64, L"Local\\DioFmUpdate%s_%016llx", kind, hash);
}
static bool dead_owner(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    DWORD code = STILL_ACTIVE;
    bool dead = GetExitCodeProcess(process, &code) && code != STILL_ACTIVE;
    CloseHandle(process); return dead;
}
static const wchar_t *digits(const wchar_t *s) {
    if (*s < L'1' || *s > L'9') return NULL;
    do { s++; } while (*s >= L'0' && *s <= L'9');
    return s;
}

bool install_backup_name(const wchar_t *suffix, bool launcher) {
    if (_wcsnicmp(suffix, L".old", 4)) return false;
    wchar_t separator = suffix[4];
    if (separator != L'-' && (launcher || separator != L'.')) return false;
    const wchar_t *end = digits(suffix + 5);
    if (!end) return false;
    if (launcher || (separator == L'.' && end[0] == L'.' && end[1] >= L'1' && end[1] <= L'9')) {
        if (*end++ != (launcher ? L'-' : L'.')) return false;
        end = digits(end);
    }
    return end && !_wcsicmp(end, L".exe");
}

static bool backup_executable(const wchar_t *path) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(file, NULL), got;
    void *data = n >= 256 && n <= 4194304 ? malloc(n) : NULL;
    bool valid = data && ReadFile(file, data, n, &got, NULL) && got == n && gui_executable(data, n);
    free(data); CloseHandle(file);
    return valid;
}

void install_recover(const wchar_t *app, bool launcher) {
    if (GetFileAttributesW(app) != INVALID_FILE_ATTRIBUTES) return;
    wchar_t pattern[MAX_PATH + 48], path[MAX_PATH + 48], best[MAX_PATH + 48] = L"";
    WIN32_FIND_DATAW f; FILETIME latest = {0};
    swprintf_s(pattern, _countof(pattern), L"%s.old*", app);
    HANDLE find = FindFirstFileW(pattern, &f); if (find == INVALID_HANDLE_VALUE) return;
    const wchar_t *base = wcsrchr(app, L'\\'); base = base ? base + 1 : app;
    size_t len = wcslen(base);
    do {
        const wchar_t *suffix = f.cFileName + len;
        if ((f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            _wcsnicmp(f.cFileName, base, len) || !install_backup_name(suffix, launcher) ||
            (best[0] && CompareFileTime(&f.ftLastWriteTime, &latest) <= 0)) continue;
        if (!launcher && suffix[4] == L'-' && !dead_owner(wcstoul(suffix + 5, NULL, 10))) continue;
        swprintf_s(path, _countof(path), L"%.*s%s", (int)(base - app), app, f.cFileName);
        if (!backup_executable(path)) continue;
        wcscpy_s(best, _countof(best), path); latest = f.ftLastWriteTime;
    } while (FindNextFileW(find, &f));
    FindClose(find);
    if (best[0]) MoveFileExW(best, app, MOVEFILE_WRITE_THROUGH);
}
HANDLE install_lock_install(const wchar_t *app, DWORD timeout) {
    wchar_t name[64]; gate_name(app, L"", name);
    HANDLE h = CreateMutexW(NULL, FALSE, name); if (!h) return NULL;
    DWORD r = WaitForSingleObject(h, timeout);
    if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) { CloseHandle(h); return NULL; }
    install_recover(app, false); return h;
}
void install_unlock_install(HANDLE h) { if (h) { ReleaseMutex(h); CloseHandle(h); } }
