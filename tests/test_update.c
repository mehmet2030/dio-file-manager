#include "update.h"
#include <bcrypt.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

/* Keep checks active in MinSizeRel too. */
#undef assert
#define assert(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static const char release_json[] = "{\"tag_name\":\"v0.1.14\",\"draft\":false,\"prerelease\":false,\"html_url\":\"https://github.com/omid3098/dio-file-manager/releases/tag/v0.1.14\",\"body\":\"spoof \\\"tag_name\\\": \\\"v9.0.0\\\" \\\\ file\",\"assets\":[{\"name\":\"dio-file-manager.exe\",\"size\":800000,\"browser_download_url\":\"https://github.com/omid3098/dio-file-manager/releases/download/v0.1.14/dio-file-manager.exe\",\"digest\":\"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}";
static void replace(char *out, const char *from, const char *to) {
    const char *p = strstr(release_json, from); assert(p);
    size_t n = (size_t)(p - release_json); memcpy(out, release_json, n); strcpy_s(out + n, 4096 - n, to); strcat_s(out, 4096, p + strlen(from));
}
static void versions(void) {
    unsigned n[3];
    const char *bad[] = {"", "hash", "0.1.1", "v00.1.1", "v0.01.1", "v0.1.01", "v0.1.-1", "v0.1.1-rc1", "v100000.1.1", "v1.1", "v1.1.1 ", "v1.1.1 +", "v1.1.1 +x", "v1.1.1 +abcd**"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) assert(!update_version(bad[i], true, n));
    assert(update_version("v99999.0.99999", false, n));
    assert(!update_version("v0.1.13 +abc", false, n));
    assert(update_newer("v0.1.14", "v0.1.13 +abcd*"));
    assert(!update_newer("v0.1.13", "v0.1.13 +abcd"));
    assert(!update_newer("v0.1.12", "v0.1.13"));
    assert(update_newer("v1.0.0", "v0.99.99"));
    assert(!update_newer("v0.1.14", "abcd"));
}
static void parser(void) {
    update_release r; char s[4096];
    assert(update_parse(release_json, strlen(release_json), &r));
    assert(!strcmp(r.tag, "v0.1.14") && r.size == 800000 && r.sha[31] == 0xef && r.notes[0]);
    const char *from[] = {"\"draft\":false", "\"prerelease\":false", "v0.1.14", "800000", "800000", "sha256:", "dio-file-manager.exe", "\"tag_name\":\"v0.1.14\"", "\"assets\":[", "\"size\":800000", "\"draft\":false"};
    const char *to[] = {"\"draft\":true", "\"prerelease\":true", "v00.1.14", "65535", "4194305", "SHA256:", "other.exe", "\"tag_name\":\"v0.1.14\",\"tag_name\":\"v1.0.0\"", "\"assets\":null,\"ignored\":[", "\"size\":800000,\"size\":800000", "\"draft\":false,\"draft\":false"};
    for (size_t i = 0; i < sizeof from / sizeof *from; i++) { replace(s, from[i], to[i]); assert(!update_parse(s, strlen(s), &r)); }
    assert(!update_parse(release_json, strlen(release_json) - 1, &r));
    replace(s, "\"body\":", "\"unknown\":{\"nested\": [true, false, null, -1.2e+3]},\"body\":"); assert(update_parse(s, strlen(s), &r));
    replace(s, "\"body\":", "\"unknown\": 01,\"body\":"); assert(!update_parse(s, strlen(s), &r));
    replace(s, "https://github.com/omid3098/dio-file-manager/releases/tag/v0.1.14", "https://evil.test/release"); assert(update_parse(s, strlen(s), &r) && !r.notes[0]);
    replace(s, "v0.1.14", "v0.1.14\\u0000"); assert(!update_parse(s, strlen(s), &r));
    const char *a = strstr(release_json, "{\"name\""); assert(a);
    size_t prefix = (size_t)(a - release_json), asset_len = strlen(a) - 2;
    memcpy(s, release_json, prefix); memcpy(s + prefix, a, asset_len); s[prefix + asset_len] = ','; memcpy(s + prefix + asset_len + 1, a, strlen(a) + 1);
    assert(!update_parse(s, strlen(s), &r));
    replace(s, "\"body\":", "\"deep\":[[[[[[[[[[[[[[[[[[[[[0]]]]]]]]]]]]]]]]]]]]],\"body\":"); assert(!update_parse(s, strlen(s), &r));
    replace(s, "\"assets\":[", "\"assets\":[{\"name\":\"large.zip\",\"size\":200000000,\"digest\":\"sha512:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"browser_download_url\":\"https://github.com/large.zip\"},");
    assert(update_parse(s, strlen(s), &r) && r.size == 800000);
    /* Release symbols are unrelated assets, regardless of order, size or digest shape. */
    const char *digests[] = {"null", "\"sha512:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\""};
    for (int d = 0; d < 2; d++) for (int order = 0; order < 2; order++) {
        char pdb[512], needle[2048];
        snprintf(pdb, sizeof pdb, "{\"name\":\"dio-file-manager.pdb\",\"size\":12582912,\"digest\":%s,\"browser_download_url\":\"https://github.com/symbols.pdb\"}", digests[d]);
        if (!order) { snprintf(needle, sizeof needle, "\"assets\":[%s,", pdb); replace(s, "\"assets\":[", needle); }
        else { snprintf(needle, sizeof needle, ",%s]}", pdb); replace(s, "]}", needle); }
        assert(update_parse(s, strlen(s), &r) && r.size == 800000 && !strcmp(r.tag, "v0.1.14"));
    }
    assert(!update_parse("{}", 2, &r)); assert(!update_parse(release_json, 65537, &r));
}
static void urls(void) {
    assert(update_url(UPDATE_FEED, false));
    assert(update_url(L"https://release-assets.githubusercontent.com/abc?sig=foo%2Fbar", false));
    const wchar_t *bad[] = {L"http://api.github.com/a", L"https://api.github.com.evil/a", L"https://github.com@evil.com/a", L"https://user@github.com/a", L"https://github.com:444/a", L"https://127.0.0.1/a", L"http://localhost:3000/a", L"file:///x", L"https://github.com/\\evil", L"https://github.com/a\r\nX:bad"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) assert(!update_url(bad[i], false));
    assert(!update_url(L"http://127.0.0.1:1234/a", false)); assert(update_url(L"http://127.0.0.1:1234/a", true));
    assert(!update_url(L"http://localhost:1234/a", true)); assert(!update_url(L"http://127.0.0.2:1234/a", true));
    wchar_t feed[2048]; bool preview, loopback;
    SetEnvironmentVariableW(L"DFM_TEST_UPDATE_FEED", L"http://127.0.0.1:1234/releases/latest");
    assert(update_feed(false, feed, &preview, &loopback) && !preview && !loopback && !wcscmp(feed, UPDATE_FEED));
    assert(update_feed(true, feed, &preview, &loopback) && !preview && loopback);
    SetEnvironmentVariableW(L"DFM_TEST_UPDATE_FEED", L"http://localhost:1234/releases/latest");
    assert(!update_feed(true, feed, &preview, &loopback));
    SetEnvironmentVariableW(L"DFM_TEST_UPDATE_FEED", NULL);
}
static void stub(unsigned char p[256]) {
    memcpy(p, "MZ", 2); p[60] = 64; memcpy(p + 64, "PE\0\0", 4);
    p[68] = 0x64; p[69] = 0x86; p[84] = 70; p[86] = 2; p[88] = 0x0b; p[89] = 2; p[156] = 2;
}
static void hash(unsigned char *p, DWORD n, unsigned char sha[32]) {
    assert(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, p, n, sha, 32) >= 0);
}
static void pe(const wchar_t *exe) {
    HANDLE f = CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(f != INVALID_HANDLE_VALUE);
    DWORD size = GetFileSize(f, NULL), got, off;
    unsigned char *p = malloc(size), sha[32];
    assert(p && ReadFile(f, p, size, &got, NULL) && got == size);
    CloseHandle(f);
    memcpy(&off, p + 60, sizeof off);
    hash(p, size, sha);
    assert(update_verify(p, size, sha));
    sha[31] ^= 1; assert(!update_verify(p, size, sha)); sha[31] ^= 1;
    assert(!update_verify(p, 32, sha));
    const DWORD offsets[] = {0, 63, off, off + 4, off + 21, off + 24, off + 80, off + 92, off + 24 + sizeof(IMAGE_OPTIONAL_HEADER64) + 23};
    for (size_t i = 0; i < _countof(offsets); i++) {
        p[offsets[i]] ^= 0xff;
        hash(p, size, sha);
        assert(!update_verify(p, size, sha));
        p[offsets[i]] ^= 0xff;
    }
    unsigned char saved_image[4];
    memcpy(saved_image, p + off + 80, 4);
    memset(p + off + 80, 0, 4);
    hash(p, size, sha);
    assert(!update_verify(p, size, sha));
    memcpy(p + off + 80, saved_image, 4);
    DWORD saved_sec, saved_file, bad_sec = 2048, bad_file = 512;
    memcpy(&saved_sec, p + off + 56, 4);
    memcpy(&saved_file, p + off + 60, 4);
    memcpy(p + off + 56, &bad_sec, 4);
    memcpy(p + off + 60, &bad_file, 4);
    hash(p, size, sha);
    assert(!update_verify(p, size, sha));
    memcpy(p + off + 56, &saved_sec, 4);
    memcpy(p + off + 60, &saved_file, 4);
    p[off + 23] |= 0x20; hash(p, size, sha); assert(!update_verify(p, size, sha));
    free(p);
    unsigned char malformed[256] = {0}; stub(malformed);
    hash(malformed, sizeof malformed, sha);
    assert(!update_verify(malformed, sizeof malformed, sha));
}
static void persistence(void) {
    wchar_t path[MAX_PATH]; swprintf_s(path, MAX_PATH, L"%hs\\update-%lu.txt", DFM_TEST_WORK, GetCurrentProcessId());
    update_saved in = {123456, 654321, "v0.1.14", "v0.1.15"}, out;
    assert(update_state_write(path, &in)); assert(update_state_read(path, &out)); assert(!memcmp(&in, &out, sizeof in));
    assert(!update_state_write(L"Z:\\does-not-exist\\update.txt", &in));
}
static void put(const wchar_t *path, char c) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); DWORD n;
    assert(h != INVALID_HANDLE_VALUE && WriteFile(h, &c, 1, &n, NULL) && n == 1); CloseHandle(h);
}
static char get(const wchar_t *path) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL); DWORD n; char c;
    assert(h != INVALID_HANDLE_VALUE && ReadFile(h, &c, 1, &n, NULL) && n == 1); CloseHandle(h); return c;
}
static void swap(void) {
    wchar_t app[MAX_PATH], staged[MAX_PATH], backup[MAX_PATH], missing[MAX_PATH];
    swprintf_s(app, MAX_PATH, L"%hs\\app-%lu", DFM_TEST_WORK, GetCurrentProcessId());
    swprintf_s(staged, MAX_PATH, L"%s.part", app); swprintf_s(backup, MAX_PATH, L"%s.old", app); swprintf_s(missing, MAX_PATH, L"%s.missing", app);
    put(app, 'A'); put(staged, 'B');
    assert(update_swap(app, staged, backup)); assert(get(app) == 'B' && get(backup) == 'A');
    assert(update_restore(app, staged, backup)); assert(get(app) == 'A' && get(staged) == 'B');
    DeleteFileW(backup);
    assert(!update_swap(app, missing, backup)); assert(get(app) == 'A' && GetFileAttributesW(backup) == INVALID_FILE_ATTRIBUTES);
    HANDLE held = CreateFileW(app, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(held != INVALID_HANDLE_VALUE); assert(!update_swap(app, staged, backup)); CloseHandle(held);
    assert(get(app) == 'A' && get(staged) == 'B');
}
static PROCESS_INFORMATION child(const wchar_t *tail) {
    wchar_t exe[MAX_PATH], cmd[2048]; GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf_s(cmd, 2048, L"\"%s\" %s", exe, tail);
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi;
    assert(CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)); CloseHandle(pi.hThread); return pi;
}
static void recovery(const wchar_t *exe) {
    wchar_t app[MAX_PATH], backup[MAX_PATH + 40], newer[MAX_PATH + 40];
    swprintf_s(app, MAX_PATH, L"%hs\\recover-%lu.exe", DFM_TEST_WORK, GetCurrentProcessId());
    PROCESS_INFORMATION pi = child(L"--exit"); assert(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0); CloseHandle(pi.hProcess);
    swprintf_s(backup, MAX_PATH + 40, L"%s.old-%lu.exe", app, pi.dwProcessId);
    assert(CopyFileW(exe, backup, TRUE));
    swprintf_s(newer, _countof(newer), L"%s.old.123.2.exe", app);
    HANDLE src = CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(src != INVALID_HANDLE_VALUE);
    DWORD esz = GetFileSize(src, NULL), got, off;
    unsigned char *corrupt = malloc(esz);
    assert(corrupt && ReadFile(src, corrupt, esz, &got, NULL) && got == esz);
    CloseHandle(src);
    memcpy(&off, corrupt + 60, sizeof off);
    DWORD saved_sec, saved_file, bad_sec = 2048, bad_file = 512, n;
    memcpy(&saved_sec, corrupt + off + 56, 4);
    memcpy(&saved_file, corrupt + off + 60, 4);
    memset(corrupt + off + 80, 0, 4); /* zero SizeOfImage must be rejected in favor of older valid backup */
    HANDLE f = CreateFileW(newer, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(f != INVALID_HANDLE_VALUE && WriteFile(f, corrupt, esz, &n, NULL) && n == esz);
    FILETIME now; GetSystemTimeAsFileTime(&now);
    assert(SetFileTime(f, NULL, NULL, &now)); CloseHandle(f);
    wchar_t subpage[MAX_PATH + 40];
    swprintf_s(subpage, _countof(subpage), L"%s.old.123.3.exe", app);
    HANDLE src2 = CreateFileW(exe, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    assert(src2 != INVALID_HANDLE_VALUE && ReadFile(src2, corrupt, esz, &got, NULL) && got == esz);
    CloseHandle(src2);
    memcpy(corrupt + off + 56, &bad_sec, 4);
    memcpy(corrupt + off + 60, &bad_file, 4); /* SectionAlignment < 4096 != FileAlignment must also be rejected */
    f = CreateFileW(subpage, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(f != INVALID_HANDLE_VALUE && WriteFile(f, corrupt, esz, &n, NULL) && n == esz);
    free(corrupt);
    assert(SetFileTime(f, NULL, NULL, &now)); CloseHandle(f);
    HANDLE gate = update_lock_install(app, 0); assert(gate && GetFileAttributesW(app) != INVALID_FILE_ATTRIBUTES); update_unlock_install(gate);
    assert(GetFileAttributesW(backup) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(newer) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(subpage) != INVALID_FILE_ATTRIBUTES);
    HMODULE image = LoadLibraryExW(app, NULL, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    assert(image); FreeLibrary(image);
    /* Both rename boundaries: an existing replacement must never be overwritten by recovery. */
    assert(CopyFileW(app, backup, FALSE)); gate = update_lock_install(app, 0); assert(gate && GetFileAttributesW(backup) != INVALID_FILE_ATTRIBUTES); update_unlock_install(gate);
    wchar_t live_app[MAX_PATH], live_backup[MAX_PATH + 40], missing[MAX_PATH];
    swprintf_s(live_app, MAX_PATH, L"%s.live", app); swprintf_s(live_backup, MAX_PATH + 40, L"%s.old-%lu.exe", live_app, GetCurrentProcessId());
    assert(CopyFileW(app, live_backup, FALSE)); gate = update_lock_install(live_app, 0); assert(gate && GetFileAttributesW(live_app) == INVALID_FILE_ATTRIBUTES); update_unlock_install(gate);
    swprintf_s(missing, MAX_PATH, L"%s.missing", app);
    swprintf_s(backup, _countof(backup), L"%s.old.%lu.2.exe", missing, GetCurrentProcessId());
    assert(CopyFileW(app, backup, FALSE));
    gate = update_lock_install(missing, 0); assert(gate && GetFileAttributesW(missing) != INVALID_FILE_ATTRIBUTES); update_unlock_install(gate);
    assert(GetFileAttributesW(backup) == INVALID_FILE_ATTRIBUTES);
    assert(!update_backup_name(L".old-stale.exe", false) && !update_backup_name(L".old-+12.exe", false) &&
           !update_backup_name(L".old.12.1.2.exe", false) && !update_backup_name(L".old.12.0.exe", false));
}
static void quoting(void) {
    const wchar_t *args[] = {L"D:\\", L"D:\\with spaces\\", L"say \"hello\"", L"", L"end\\\\"};
    wchar_t quoted[1024], cmd[2048];
    for (int i = 0; i < 5; i++) {
        assert(update_quote(args[i], quoted, 1024)); swprintf_s(cmd, 2048, L"app %s --loc folder", quoted);
        int argc; wchar_t **argv = CommandLineToArgvW(cmd, &argc);
        assert(argv && argc == 4 && !wcscmp(argv[1], args[i]) && !wcscmp(argv[2], L"--loc")); LocalFree(argv);
    }
    const wchar_t expected[] = {'"', 'D', ':', '\\', '\\', '"', 0};
    assert(update_quote(args[0], quoted, 1024) && !wcscmp(quoted, expected));
    assert(!update_quote(L"long", quoted, 3));
}
static void merging(void) {
    wchar_t path[MAX_PATH], tail[1024]; swprintf_s(path, MAX_PATH, L"%hs\\merge-%lu.txt", DFM_TEST_WORK, GetCurrentProcessId());
    update_saved stale = {0}, in = {0}, out; strcpy_s(in.skipped, 24, "v0.1.14");
    assert(update_state_merge(path, &in, UP_SAVE_SKIP));
    swprintf_s(tail, 1024, L"--merge \"%s\"", path); PROCESS_INFORMATION pi = child(tail);
    stale.last_attempt = 42; assert(update_state_merge(path, &stale, UP_SAVE_ATTEMPT));
    assert(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0); DWORD code; assert(GetExitCodeProcess(pi.hProcess, &code) && !code); CloseHandle(pi.hProcess);
    assert(update_state_read(path, &out) && out.last_attempt == 42 && !strcmp(out.skipped, "v0.1.14") && !strcmp(out.notified, "v0.1.15"));
}
static int live(void) {
    char *data = malloc(65536); DWORD n, http; update_release r;
    assert(data && update_fetch(UPDATE_FEED, false, data, 65536, &n, &http)); assert(http == 200 && update_parse(data, n, &r)); free(data);
    wchar_t url[2048]; assert(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, r.url, -1, url, 2048));
    data = malloc(r.size); assert(data && update_fetch(url, false, data, r.size, &n, &http));
    assert(n == r.size && update_verify(data, n, r.sha)); free(data);
    printf("PASS real WinHTTP TLS + structural release JSON + allowlisted CDN download + BCrypt SHA256 + x64 GUI PE: %s, %lu bytes\n", r.tag, n); return 0;
}
int wmain(int argc, wchar_t **argv) {
    if (argc == 2 && !wcscmp(argv[1], L"--exit")) return 0;
    if (argc == 3 && !wcscmp(argv[1], L"--merge")) {
        update_saved s = {0}; strcpy_s(s.notified, 24, "v0.1.15"); return update_state_merge(argv[2], &s, UP_SAVE_NOTICE) ? 0 : 1;
    }
    if (argc == 3 && !wcscmp(argv[1], L"--swap-gate")) {
        HANDLE gate = update_lock_install(argv[2], 0);
        update_unlock_install(gate);
        return gate ? 0 : 1;
    }
    if (argc == 2 && !wcscmp(argv[1], L"--live")) return live();
    assert(argc == 2);
    versions(); parser(); urls(); pe(argv[1]); persistence(); swap(); recovery(argv[1]); quoting(); merging();
    puts("PASS updater versions, structural JSON, URL policy, hash, PE, atomic state, swap and rollback"); return 0;
}
