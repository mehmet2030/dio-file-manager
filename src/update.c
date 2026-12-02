#include "crash.h"
/* The window owns consent. One sleeping worker owns network, staging and the restart transaction. */
#include "update.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>
#include <time.h>
#include "dfm-version.h"
#define WIDE_(s) L##s
#define WIDE(s) WIDE_(s)
#ifndef DFM_LOCAL_UPDATE_FEED
#define DFM_LOCAL_UPDATE_FEED L""
#endif

bool update_version(const char *s, bool local, unsigned v[3]) {
    if (*s++ != 'v') return false;
    for (int i = 0; i < 3; i++) {
        unsigned n = 0, digits = 0;
        const char *start = s;
        while (*s >= '0' && *s <= '9') { n = n * 10 + (unsigned)(*s++ - '0'); if (++digits > 5) return false; }
        if (!digits || (digits > 1 && *start == '0')) return false;
        v[i] = n;
        if (i < 2 && *s++ != '.') return false;
    }
    if (!*s) return true;
    if (!local || *s++ != ' ' || *s++ != '+') return false;
    unsigned n = 0;
    while ((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f') || (*s >= 'A' && *s <= 'F')) { s++; n++; }
    if (*s == '*') s++;
    return n > 0 && !*s;
}
bool update_newer(const char *remote, const char *running) {
    unsigned r[3], c[3];
    if (!update_version(remote, false, r) || !update_version(running, true, c)) return false;
    for (int i = 0; i < 3; i++) if (r[i] != c[i]) return r[i] > c[i];
    return false;
}

/* Recursive descent, bounded to 16 levels. Unknown values are parsed, never searched for field names. */
typedef struct json { const char *p, *end; int depth; bool overflow; } json;
static void ws(json *j) { while (j->p < j->end && strchr(" \r\n\t", *j->p)) j->p++; }
static bool take(json *j, char c) { ws(j); if (j->p == j->end || *j->p != c) return false; j->p++; return true; }
static int hex(char c) { if (c >= '0' && c <= '9') return c - '0'; if (c >= 'a' && c <= 'f') return c - 'a' + 10; if (c >= 'A' && c <= 'F') return c - 'A' + 10; return -1; }
static bool str(json *j, char *out, size_t cap) {
    size_t n = 0;
    if (!take(j, '"')) return false;
    while (j->p < j->end) {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"') { if (out) out[n] = 0; return true; }
        if (c < 32) return false;
        if (c == '\\') {
            if (j->p == j->end) return false;
            c = (unsigned char)*j->p++;
            if (c == 'u') {
                unsigned u = 0;
                for (int i = 0; i < 4; i++) { if (j->p == j->end || hex(*j->p) < 0) return false; u = u * 16 + (unsigned)hex(*j->p++); }
                /* Required fields are ASCII; do not let an escaped NUL truncate one. */
                if (!u && out) return false;
                c = u < 128 ? (unsigned char)u : 127;
            } else {
                const char *p = strchr("\"\\/bfnrt", c);
                if (!p) return false;
                if (c == 'b') c = '\b'; else if (c == 'f') c = '\f'; else if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
            }
        }
        if (out) { if (n + 1 >= cap) j->overflow = true; else out[n++] = (char)c; }
    }
    return false;
}
static bool literal(json *j, const char *s) {
    ws(j); size_t n = strlen(s);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, s, n)) return false;
    j->p += n; return true;
}
static bool skip(json *j) {
    ws(j); if (j->p == j->end || ++j->depth > 16) return false;
    bool ok = false;
    char c = *j->p;
    if (c == '"') ok = str(j, NULL, 0);
    else if (c == '{' || c == '[') {
        j->p++; char end = c == '{' ? '}' : ']';
        if (take(j, end)) ok = true;
        else do {
            if (c == '{' && (!str(j, NULL, 0) || !take(j, ':'))) break;
            if (!skip(j)) break;
            if (take(j, end)) { ok = true; break; }
        } while (take(j, ','));
    } else if (c == 't') ok = literal(j, "true");
    else if (c == 'f') ok = literal(j, "false");
    else if (c == 'n') ok = literal(j, "null");
    else {
        if (*j->p == '-') j->p++;
        if (j->p < j->end && *j->p == '0') j->p++;
        else { const char *p = j->p; while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++; if (p == j->p) goto done; }
        if (j->p < j->end && *j->p == '.') { const char *p = ++j->p; while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++; if (p == j->p) goto done; }
        if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
            j->p++; if (j->p < j->end && (*j->p == '+' || *j->p == '-')) j->p++;
            const char *p = j->p; while (j->p < j->end && *j->p >= '0' && *j->p <= '9') j->p++; if (p == j->p) goto done;
        }
        ok = true;
    }
done: j->depth--; return ok;
}
static bool asset(json *j, update_release *out, int *matches) {
    char name[256] = "", digest[80] = "", key[256];
    update_release a = {0}; unsigned seen = 0; uint64_t size = 0;
    bool prior_overflow = j->overflow; j->overflow = false;
    if (!take(j, '{')) return false;
    if (!take(j, '}')) do {
        if (!str(j, key, sizeof key) || !take(j, ':')) return false;
        unsigned bit = !strcmp(key, "name") ? 1 : !strcmp(key, "browser_download_url") ? 2 : !strcmp(key, "size") ? 4 : !strcmp(key, "digest") ? 8 : 0;
        if (bit && (seen & bit)) return false;
        seen |= bit;
        if (bit == 1) { if (!str(j, name, sizeof name)) return false; }
        else if (bit == 2) { if (!str(j, a.url, sizeof a.url)) return false; }
        else if (bit == 8) { if (!str(j, digest, sizeof digest)) { if (!literal(j, "null")) return false; } }
        else if (bit == 4) {
            ws(j); const char *start = j->p;
            while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
                unsigned digit = (unsigned)(*j->p++ - '0');
                size = size > (UINT64_MAX - digit) / 10 ? UINT64_MAX : size * 10 + digit;
            }
            if (j->p == start || (j->p - start > 1 && *start == '0')) return false;
        } else if (!skip(j)) return false;
        if (take(j, '}')) break;
        if (!take(j, ',')) return false;
    } while (true);
    if (!strcmp(name, "dio-file-manager.exe")) {
        if (j->overflow || ++*matches > 1 || seen != 15 || size < 65536 || size > 4194304 || strlen(digest) != 71 || memcmp(digest, "sha256:", 7)) return false;
        for (int i = 0; i < 32; i++) { int hi = hex(digest[7 + i * 2]), lo = hex(digest[8 + i * 2]); if (hi < 0 || lo < 0) return false; a.sha[i] = (unsigned char)(hi * 16 + lo); }
        a.size = (DWORD)size; *out = a;
    }
    j->overflow = prior_overflow; return true;
}
bool update_parse(const char *data, size_t n, update_release *out) {
    json j = {data, data + n, 0, false}; update_release a = {0};
    char key[256], tag[24] = "", notes[1024] = "";
    unsigned seen = 0, v[3]; int matches = 0;
    if (n > 65536 || !take(&j, '{') || take(&j, '}')) return false;
    do {
        if (!str(&j, key, sizeof key) || !take(&j, ':')) return false;
        unsigned bit = !strcmp(key, "tag_name") ? 1 : !strcmp(key, "draft") ? 2 : !strcmp(key, "prerelease") ? 4 : !strcmp(key, "assets") ? 8 : !strcmp(key, "html_url") ? 16 : 0;
        if (bit && (seen & bit)) return false; seen |= bit;
        if (bit == 1) { if (!str(&j, tag, sizeof tag)) return false; }
        else if (bit == 2 || bit == 4) { if (!literal(&j, "false")) return false; }
        else if (bit == 16) { if (!str(&j, notes, sizeof notes)) return false; }
        else if (bit == 8) {
            if (!take(&j, '[')) return false;
            if (!take(&j, ']')) do { if (!asset(&j, &a, &matches)) return false; if (take(&j, ']')) break; if (!take(&j, ',')) return false; } while (true);
        } else if (!skip(&j)) return false;
        if (take(&j, '}')) break;
        if (!take(&j, ',')) return false;
    } while (true);
    ws(&j);
    if (j.overflow || j.p != j.end || seen != 31 || matches != 1 || !update_version(tag, false, v)) return false;
    strcpy_s(a.tag, sizeof a.tag, tag);
    if (!strncmp(notes, "https://github.com/omid3098/dio-file-manager/releases/", 51) && !strchr(notes, '\\') && !strchr(notes, '@')) strcpy_s(a.notes, sizeof a.notes, notes);
    *out = a; return true;
}

bool update_url(const wchar_t *url, bool loopback) {
    URL_COMPONENTS c = {sizeof c}; wchar_t host[256];
    c.lpszHostName = host; c.dwHostNameLength = 256; c.dwUserNameLength = c.dwPasswordLength = (DWORD)-1;
    if (wcschr(url, L'@') || wcschr(url, L'\\') || wcschr(url, L'#') || !WinHttpCrackUrl(url, 0, 0, &c) || c.dwUserNameLength || c.dwPasswordLength) return false;
    for (const wchar_t *p = url; *p; p++) if (*p <= 32) return false;
    if (loopback && c.nScheme == INTERNET_SCHEME_HTTP && !wcscmp(host, L"127.0.0.1")) return true;
    if (c.nScheme != INTERNET_SCHEME_HTTPS || c.nPort != 443) return false;
    return !_wcsicmp(host, L"api.github.com") || !_wcsicmp(host, L"github.com") || !_wcsicmp(host, L"objects.githubusercontent.com") || !_wcsicmp(host, L"release-assets.githubusercontent.com");
}
bool update_feed(bool test, wchar_t out[2048], bool *preview, bool *loopback) {
    *preview = *DFM_LOCAL_UPDATE_FEED != 0; *loopback = false;
    wcscpy_s(out, 2048, UPDATE_FEED);
    DWORD n = test ? GetEnvironmentVariableW(L"DFM_TEST_UPDATE_FEED", out, 2048) : 0;
    if (n >= 2048) return false;
    if (n) *loopback = true;
    else if (*DFM_LOCAL_UPDATE_FEED) { wcscpy_s(out, 2048, DFM_LOCAL_UPDATE_FEED); *preview = *loopback = true; }
    return update_url(out, *loopback) && (!*loopback || !wcsncmp(out, L"http://127.0.0.1:", 17));
}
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
bool update_verify(const void *data, DWORD size, const unsigned char sha[32]) {
    unsigned char hash[32];
    return gui_executable(data, size) &&
           BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, (PUCHAR)data, size, hash, 32) >= 0 && !memcmp(hash, sha, 32);
}
bool update_state_read(const wchar_t *path, update_saved *out) {
    memset(out, 0, sizeof *out);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    char text[512]; DWORD n; unsigned v[3];
    bool ok = ReadFile(f, text, sizeof text - 1, &n, NULL) != 0; CloseHandle(f);
    if (!ok) return false;
    text[n] = 0;
    char *next = NULL;
    for (char *line = strtok_s(text, "\r\n", &next); line; line = strtok_s(NULL, "\r\n", &next)) {
        char *value = strchr(line, ' '); if (!value) continue; *value++ = 0;
        if (!strcmp(line, "last_attempt")) out->last_attempt = _strtoui64(value, NULL, 10);
        else if (!strcmp(line, "retry_after")) out->retry_after = _strtoui64(value, NULL, 10);
        else if (strlen(value) < 24 && update_version(value, false, v)) {
            if (!strcmp(line, "skipped")) strcpy_s(out->skipped, 24, value);
            if (!strcmp(line, "notified")) strcpy_s(out->notified, 24, value);
        }
    }
    return true;
}
bool update_state_write(const wchar_t *path, const update_saved *s) {
    wchar_t tmp[MAX_PATH + 32]; char text[256]; DWORD wrote;
    _snwprintf_s(tmp, MAX_PATH + 32, _TRUNCATE, L"%s.%lu.tmp", path, GetCurrentProcessId());
    int n = sprintf_s(text, sizeof text, "last_attempt %llu\nretry_after %llu\nskipped %s\nnotified %s\n", s->last_attempt, s->retry_after, s->skipped, s->notified);
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteFile(h, text, (DWORD)n, &wrote, NULL) && wrote == (DWORD)n && FlushFileBuffers(h);
    CloseHandle(h);
    if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(tmp);
    return ok;
}

bool update_swap(const wchar_t *app, const wchar_t *staged, const wchar_t *backup) {
    if (!MoveFileExW(app, backup, MOVEFILE_WRITE_THROUGH)) return false;
    if (MoveFileExW(staged, app, MOVEFILE_WRITE_THROUGH)) return true;
    MoveFileExW(backup, app, MOVEFILE_WRITE_THROUGH);
    return false;
}
bool update_restore(const wchar_t *app, const wchar_t *staged, const wchar_t *backup) {
    if (GetFileAttributesW(app) != INVALID_FILE_ATTRIBUTES && !MoveFileExW(app, staged, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return false;
    return MoveFileExW(backup, app, MOVEFILE_WRITE_THROUGH) != 0;
}

static SRWLOCK lock = SRWLOCK_INIT;
static update_status status;
static update_saved saved;
static HANDLE stop, wake, cancel, thread, lease, first_frame;
static HWND window;
static LONG command;
static wchar_t feed[2048], self[MAX_PATH], stage[MAX_PATH + 40], state_path[MAX_PATH], args[8192], ready_name[128];
static bool local_feed, checking_enabled, automatic_enabled;
static void *volatile active_req;
static void notify(void) { if (window) PostMessageW(window, WM_DFM_UPDATE, 0, 0); }
static void state(int s, const char *error) { AcquireSRWLockExclusive(&lock); status.state = s; strcpy_s(status.error, sizeof status.error, error ? error : ""); ReleaseSRWLockExclusive(&lock); notify(); }
void update_get(update_status *out) { AcquireSRWLockShared(&lock); *out = status; ReleaseSRWLockShared(&lock); }
static bool cancelled(void) { return (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) || (cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0); }
static void close_request(void) {
    HINTERNET req = InterlockedExchangePointer(&active_req, NULL);
    if (req) WinHttpCloseHandle(req);
}
bool update_fetch(const wchar_t *url, bool loopback, void *data, DWORD cap, DWORD *size, DWORD *http) {
    wchar_t current[4096]; wcscpy_s(current, 4096, url); *size = *http = 0;
    HINTERNET session = WinHttpOpen(L"dio-file-manager/" WIDE(DFM_VERSION), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    if (!session) return false;
    DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls);
    WinHttpSetTimeouts(session, 5000, 5000, 10000, 15000);
    bool ok = false; ULONGLONG progress = 0;
    for (int hop = 0; hop <= 5 && !cancelled(); hop++) {
        URL_COMPONENTS c = {sizeof c}; wchar_t host[256], path[4096];
        c.lpszHostName = host; c.dwHostNameLength = 256; c.lpszUrlPath = path; c.dwUrlPathLength = 4096; c.dwExtraInfoLength = (DWORD)-1;
        if (!update_url(current, loopback) || !WinHttpCrackUrl(current, 0, 0, &c)) break;
        if (c.dwExtraInfoLength && wcslen(path) + c.dwExtraInfoLength < 4096) wcsncat_s(path, 4096, c.lpszExtraInfo, c.dwExtraInfoLength);
        HINTERNET conn = WinHttpConnect(session, host, c.nPort, 0);
        HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", path, NULL, NULL, NULL, c.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
        if (!req) { if (conn) WinHttpCloseHandle(conn); break; }
        InterlockedExchangePointer(&active_req, req);
        if (cancelled()) { close_request(); WinHttpCloseHandle(conn); break; }
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER, bytes = sizeof(DWORD);
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
        bool response = WinHttpSendRequest(req, cap == 65536 ? L"Accept: application/vnd.github+json\r\n" : NULL, cap == 65536 ? (DWORD)-1 : 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(req, NULL) && WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, http, &bytes, NULL);
        if (response && (*http == 301 || *http == 302 || *http == 303 || *http == 307 || *http == 308)) {
            bytes = sizeof current;
            response = WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, NULL, current, &bytes, NULL) != 0;
            close_request(); WinHttpCloseHandle(conn);
            if (!response) break;
            continue;
        }
        if (response && *http == 200) {
            *size = 0; ok = true;
            while (!cancelled()) {
                DWORD read = 0; unsigned char extra;
                DWORD left = cap - *size;
                if (!WinHttpReadData(req, left ? (unsigned char *)data + *size : &extra, left ? (left < 32768 ? left : 32768) : 1, &read)) { ok = false; break; }
                if (!read) break;
                if (!left) { ok = false; break; }
                *size += read;
                if (window && cap > 65536 && GetTickCount64() - progress >= 50) {
                    AcquireSRWLockExclusive(&lock); status.done = *size; ReleaseSRWLockExclusive(&lock); notify(); progress = GetTickCount64();
                }
            }
            if (cancelled()) ok = false;
        }
        close_request(); WinHttpCloseHandle(conn); break;
    }
    WinHttpCloseHandle(session); return ok;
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

bool update_backup_name(const wchar_t *suffix, bool launcher) {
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

void update_recover(const wchar_t *app, bool launcher) {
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
            _wcsnicmp(f.cFileName, base, len) || !update_backup_name(suffix, launcher) ||
            (best[0] && CompareFileTime(&f.ftLastWriteTime, &latest) <= 0)) continue;
        if (!launcher && suffix[4] == L'-' && !dead_owner(wcstoul(suffix + 5, NULL, 10))) continue;
        swprintf_s(path, _countof(path), L"%.*s%s", (int)(base - app), app, f.cFileName);
        if (!backup_executable(path)) continue;
        wcscpy_s(best, _countof(best), path); latest = f.ftLastWriteTime;
    } while (FindNextFileW(find, &f));
    FindClose(find);
    if (best[0]) MoveFileExW(best, app, MOVEFILE_WRITE_THROUGH);
}
HANDLE update_lock_install(const wchar_t *app, DWORD timeout) {
    wchar_t name[64]; gate_name(app, L"", name);
    HANDLE h = CreateMutexW(NULL, FALSE, name); if (!h) return NULL;
    DWORD r = WaitForSingleObject(h, timeout);
    if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) { CloseHandle(h); return NULL; }
    update_recover(app, false); return h;
}
void update_unlock_install(HANDLE h) { if (h) { ReleaseMutex(h); CloseHandle(h); } }
bool update_state_merge(const wchar_t *path, update_saved *s, unsigned fields) {
    wchar_t name[64]; gate_name(path, L"State", name);
    HANDLE h = CreateMutexW(NULL, FALSE, name); if (!h) return false;
    DWORD r = WaitForSingleObject(h, 3000);
    if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) { CloseHandle(h); return false; }
    update_saved disk; update_state_read(path, &disk);
    if (fields & UP_SAVE_ATTEMPT) disk.last_attempt = s->last_attempt;
    if (fields & UP_SAVE_RETRY) disk.retry_after = s->retry_after;
    if (fields & UP_SAVE_SKIP) strcpy_s(disk.skipped, 24, s->skipped);
    if (fields & UP_SAVE_NOTICE) strcpy_s(disk.notified, 24, s->notified);
    bool ok = update_state_write(path, &disk); if (ok) *s = disk;
    update_unlock_install(h); return ok;
}
bool update_quote(const wchar_t *arg, wchar_t *out, size_t cap) {
    size_t n = 0;
    if (cap < 3) return false;
    out[n++] = L'"';
    while (*arg) {
        size_t slashes = 0;
        while (*arg == L'\\') { slashes++; arg++; }
        size_t count = (*arg == L'"' || !*arg) ? slashes * 2 : slashes;
        if (*arg == L'"') count++;
        if (count > cap - n - 2) return false;
        while (count--) out[n++] = L'\\';
        if (*arg) { if (n + 2 >= cap) return false; out[n++] = *arg++; }
    }
    out[n++] = L'"'; out[n] = 0; return true;
}
bool update_enter(const wchar_t *ready) {
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (ready && *ready) return true;
    wchar_t path[MAX_PATH + 32];
    HANDLE gate = update_lock_install(self, 12000); if (!gate) return false;
    swprintf_s(path, MAX_PATH + 32, L"%s.update-lock", self);
    lease = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    ReleaseMutex(gate); CloseHandle(gate);
    /* A read-only installation can still browse; downloading will explain the permissions. */
    return true;
}
static void persist(unsigned fields) { update_state_merge(state_path, &saved, fields); }
static void check(void) {
    ResetEvent(cancel);
    unsigned v[3]; if (!update_version(DFM_VERSION, true, v)) { state(UP_ERROR, "This build's version is unknown"); return; }
    if (saved.retry_after > (uint64_t)time(NULL)) { state(UP_ERROR, "GitHub is busy. Try again later"); return; }
    state(UP_CHECKING, NULL); saved.last_attempt = (uint64_t)time(NULL); persist(UP_SAVE_ATTEMPT);
    char *json_data = malloc(65536); DWORD size, http = 0; update_release r;
    bool ok = json_data && update_fetch(feed, local_feed, json_data, 65536, &size, &http) && update_parse(json_data, size, &r);
    free(json_data);
    if (http == 403 || http == 429) { saved.retry_after = (uint64_t)time(NULL) + 86400; persist(UP_SAVE_RETRY); }
    if (!ok) { state(UP_ERROR, "Could not check for updates"); return; }
    if (!update_newer(r.tag, DFM_VERSION)) {
        AcquireSRWLockExclusive(&lock); status.attention = false; memset(&status.release, 0, sizeof status.release); ReleaseSRWLockExclusive(&lock);
        state(UP_IDLE, NULL); return;
    }
    AcquireSRWLockExclusive(&lock); status.release = r; status.notice = strcmp(saved.notified, r.tag) != 0; status.attention = strcmp(saved.skipped, r.tag) != 0; ReleaseSRWLockExclusive(&lock);
    state(UP_AVAILABLE, NULL);
}
static void download(void) {
    ResetEvent(cancel);
    update_status s; update_get(&s);
    if (!s.release.size) return;
    swprintf_s(stage, MAX_PATH + 40, L"%s.download.%lu", self, GetCurrentProcessId());
    HANDLE file = CreateFileW(stage, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        AcquireSRWLockExclusive(&lock); status.read_only = true; ReleaseSRWLockExclusive(&lock);
        state(UP_ERROR, "Install folder is read-only"); return;
    }
    AcquireSRWLockExclusive(&lock); status.done = 0; status.read_only = false; ReleaseSRWLockExclusive(&lock);
    state(UP_DOWNLOADING, NULL);
    void *data = malloc(s.release.size); DWORD n = 0, http, wrote; wchar_t url[2048] = L"";
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.release.url, -1, url, 2048);
    bool ok = data && update_fetch(url, local_feed, data, s.release.size, &n, &http) && n == s.release.size && update_verify(data, n, s.release.sha);
    if (ok) ok = WriteFile(file, data, n, &wrote, NULL) && wrote == n && FlushFileBuffers(file);
    free(data); CloseHandle(file);
    if (!ok) { DeleteFileW(stage); state(cancelled() ? UP_AVAILABLE : UP_ERROR, cancelled() ? NULL : "Download failed verification. Try again"); }
    else state(UP_READY, NULL);
}

static void install(void) {
    wchar_t name[64], lease_path[MAX_PATH + 32], backup[MAX_PATH + 40], event[128], commit[140], cmd[10000];
    gate_name(self, L"", name); HANDLE gate = CreateMutexW(NULL, FALSE, name);
    if (!gate) { state(UP_READY, "Could not lock the install folder"); return; }
    DWORD r = WaitForSingleObject(gate, 0);
    if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) { CloseHandle(gate); state(UP_READY, "Another window is updating"); return; }
    if (lease && lease != INVALID_HANDLE_VALUE) CloseHandle(lease); lease = NULL;
    swprintf_s(lease_path, MAX_PATH + 32, L"%s.update-lock", self);
    HANDLE exclusive = CreateFileW(lease_path, GENERIC_READ, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    if (exclusive == INVALID_HANDLE_VALUE) {
        state(UP_READY, "Close other Dio File Manager windows to finish updating"); goto done;
    }
    swprintf_s(backup, MAX_PATH + 40, L"%s.old-%lu.exe", self, GetCurrentProcessId());
    swprintf_s(event, 128, L"Local\\DioFmReady_%lu_%llu", GetCurrentProcessId(), GetTickCount64());
    swprintf_s(commit, 140, L"%s_commit", event);
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, event), committed = CreateEventW(NULL, TRUE, FALSE, commit);
    bool replaced = false, success = false;
    PROCESS_INFORMATION pi = {0}; STARTUPINFOW si = {sizeof si};
    state(UP_APPLYING, NULL);
    if (ready && committed) {
        replaced = update_swap(self, stage, backup);
        if (replaced) {
            swprintf_s(cmd, 10000, L"\"%s\" --update-ready %s %s", self, event, args);
            if (CreateProcessW(self, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
                HANDLE events[2] = {pi.hProcess, ready};
                success = WaitForMultipleObjects(2, events, FALSE, 10000) == WAIT_OBJECT_0 + 1;
                if (success) { SetEvent(committed); AllowSetForegroundWindow(pi.dwProcessId); }
                else if (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) { TerminateProcess(pi.hProcess, 1); WaitForSingleObject(pi.hProcess, 3000); }
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            }
        }
    }
    if (ready) CloseHandle(ready); if (committed) CloseHandle(committed);
    if (!success) {
        bool rollback = !replaced && GetFileAttributesW(self) != INVALID_FILE_ATTRIBUTES;
        for (int attempt = 0; replaced && !rollback && attempt < 5; attempt++) {
            rollback = update_restore(self, stage, backup); if (!rollback) Sleep(50);
        }
        if (rollback) DeleteFileW(stage);
        state(UP_ERROR, rollback ? "Update rolled back" : "Restore failed. Keep this window open");
    }
    CloseHandle(exclusive);
    if (success) { ReleaseMutex(gate); CloseHandle(gate); PostMessageW(window, WM_CLOSE, 0, 0); return; }
done:
    lease = CreateFileW(lease_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    ReleaseMutex(gate); CloseHandle(gate);
}
static void cleanup_stale(void) {
    wchar_t pattern[MAX_PATH + 40], path[MAX_PATH + 40]; WIN32_FIND_DATAW f;
    swprintf_s(pattern, MAX_PATH + 40, L"%s.*", self);
    HANDLE h = FindFirstFileW(pattern, &f); if (h == INVALID_HANDLE_VALUE) return;
    const wchar_t *base = wcsrchr(self, L'\\'); base = base ? base + 1 : self;
    do {
        const wchar_t *suffix = f.cFileName + wcslen(base); wchar_t *end = NULL;
        if (wcsncmp(f.cFileName, base, wcslen(base))) continue;
        bool old = update_backup_name(suffix, false) && suffix[4] == L'-', part = !wcsncmp(suffix, L".download.", 10);
        if (!old && !part) continue;
        unsigned long pid = wcstoul(suffix + (old ? 5 : 10), &end, 10);
        if (!pid || !end || (old ? wcscmp(end, L".exe") != 0 : *end != 0)) continue;
        HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
        bool alive = process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
        if (process) CloseHandle(process);
        if (alive || (old && GetFileAttributesW(self) == INVALID_FILE_ATTRIBUTES)) continue;
        size_t dir = (size_t)(base - self); wcsncpy_s(path, MAX_PATH + 40, self, dir); wcscat_s(path, MAX_PATH + 40, f.cFileName); DeleteFileW(path);
    } while (FindNextFileW(h, &f));
    FindClose(h);
}
static DWORD WINAPI worker(void *unused) {
    crash_thread_init();
    (void)unused;
    if (*ready_name) {
        wchar_t commit[140]; swprintf_s(commit, 140, L"%s_commit", ready_name);
        HANDLE parent_commit = OpenEventW(SYNCHRONIZE, FALSE, commit), ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, ready_name);
        if (!parent_commit || !ready || WaitForSingleObject(first_frame, 9000) != WAIT_OBJECT_0) ExitProcess(3);
        SetEvent(ready);
        if (WaitForSingleObject(parent_commit, 10000) != WAIT_OBJECT_0) ExitProcess(3);
        CloseHandle(ready); CloseHandle(parent_commit); ready_name[0] = 0;
        update_enter(NULL);
        /* Commit notification lets the UI start launcher sync only after the parent accepted this window. */
        PostMessageW(window, WM_DFM_UPDATE, 1, 0);
    }
    cleanup_stale();
    bool initial = true;
    HANDLE events[2] = {stop, wake};
    while (true) {
        uint64_t now = (uint64_t)time(NULL), due = saved.last_attempt + 86400;
        if (saved.retry_after > due) due = saved.retry_after;
        update_status snapshot; update_get(&snapshot);
        DWORD delay = !automatic_enabled || snapshot.state == UP_READY ? INFINITE : initial ? (local_feed ? 1000 : 8000) : due > now ? (DWORD)((due - now > 86400 ? 86400 : due - now) * 1000) : 0;
        DWORD wait = WaitForMultipleObjects(2, events, FALSE, delay);
        if (wait == WAIT_OBJECT_0) break;
        int c = wait == WAIT_OBJECT_0 + 1 ? (int)InterlockedExchange(&command, 0) : UP_CHECK;
        if (initial && wait == WAIT_TIMEOUT && due > now) c = 0;
        initial = false;
        if (c & UP_NOTIFIED) { update_status s; update_get(&s); strcpy_s(saved.notified, 24, s.release.tag); persist(UP_SAVE_NOTICE); }
        if (c & UP_SKIP) { update_status s; update_get(&s); strcpy_s(saved.skipped, 24, s.release.tag); persist(UP_SAVE_SKIP); AcquireSRWLockExclusive(&lock); status.attention = false; ReleaseSRWLockExclusive(&lock); notify(); }
        if ((c & UP_CHECK) && checking_enabled) check();
        if (c & UP_DOWNLOAD) { update_status s; update_get(&s); if (s.state == UP_ERROR) check(); update_get(&s); if (s.state == UP_AVAILABLE) download(); }
        if (c & UP_INSTALL) install();
    }
    return 0;
}
void update_start(HWND hwnd, bool disabled, bool test, const wchar_t *ready) {
    window = hwnd;
    checking_enabled = !disabled && (!test || GetEnvironmentVariableW(L"DFM_TEST_UPDATE_FEED", NULL, 0) != 0);
    if (!update_feed(test, feed, &status.preview, &local_feed)) return;
    if (status.preview && !disabled) checking_enabled = true;
    unsigned v[3]; automatic_enabled = checking_enabled && update_version(DFM_VERSION, true, v);
    if ((test || disabled) && !checking_enabled && (!ready || !*ready)) return;
    wchar_t dir[MAX_PATH];
    if (!GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH)) return;
    wcscat_s(dir, MAX_PATH, L"\\dio-file-manager"); CreateDirectoryW(dir, NULL);
    swprintf_s(state_path, MAX_PATH, L"%s\\update%s.txt", dir, status.preview ? L"-local" : L"");
    update_state_read(state_path, &saved);
    wcscpy_s(ready_name, 128, ready ? ready : L"");
    stop = CreateEventW(NULL, TRUE, FALSE, NULL); wake = CreateEventW(NULL, FALSE, FALSE, NULL); cancel = CreateEventW(NULL, TRUE, FALSE, NULL); first_frame = CreateEventW(NULL, TRUE, FALSE, NULL);
    thread = CreateThread(NULL, 0, worker, NULL, CREATE_SUSPENDED, NULL);
    if (thread) { SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL); ResumeThread(thread); }
}
void update_first_frame(void) { if (first_frame) SetEvent(first_frame); }
void update_request(int c) { if (wake) { InterlockedOr(&command, c); SetEvent(wake); } }
void update_cancel(void) { if (cancel) SetEvent(cancel); close_request(); }
bool update_installing(void) { update_status s; update_get(&s); return s.state == UP_APPLYING; }
void update_notified(void) {
    update_request(UP_NOTIFIED);
}
void update_apply(const wchar_t *arguments) { state(UP_APPLYING, NULL); wcscpy_s(args, 8192, arguments); update_request(UP_INSTALL); }
void update_stop(void) {
    if (stop) SetEvent(stop);
    close_request();
    if (thread) { WaitForSingleObject(thread, INFINITE); CloseHandle(thread); }
    if (stop) CloseHandle(stop); if (wake) CloseHandle(wake); if (cancel) CloseHandle(cancel); if (first_frame) CloseHandle(first_frame);
    if (lease && lease != INVALID_HANDLE_VALUE) CloseHandle(lease);
}
