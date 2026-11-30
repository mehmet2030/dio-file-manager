#include "update.h"
#include <bcrypt.h>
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
static void pe(void) {
    unsigned char p[512] = {0}, sha[32];
    memcpy(p, "MZ", 2); p[60] = 128; memcpy(p + 128, "PE\0\0", 4); p[132] = 0x64; p[133] = 0x86; p[148] = 0xf0; p[152] = 0x0b; p[153] = 2; p[220] = 2;
    assert(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, p, sizeof p, sha, 32) >= 0);
    assert(update_verify(p, sizeof p, sha));
    sha[31] ^= 1; assert(!update_verify(p, sizeof p, sha)); sha[31] ^= 1;
    assert(!update_verify(p, 32, sha));
    const int offsets[] = {0, 60, 128, 132, 148, 152, 220};
    for (size_t i = 0; i < sizeof offsets / sizeof *offsets; i++) { p[offsets[i]] ^= 0xff; assert(!update_verify(p, sizeof p, sha)); p[offsets[i]] ^= 0xff; }
    p[63] = 0xff; assert(!update_verify(p, sizeof p, sha));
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
    assert(!update_swap(app, missing, backup)); assert(get(app) == 'A');
    HANDLE held = CreateFileW(app, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(held != INVALID_HANDLE_VALUE); assert(!update_swap(app, staged, backup)); CloseHandle(held);
    assert(get(app) == 'A' && get(staged) == 'B');
}
static int live(void) {
    char *data = malloc(65536); DWORD n, http; update_release r;
    assert(data && update_fetch(UPDATE_FEED, false, data, 65536, &n, &http)); assert(http == 200 && update_parse(data, n, &r)); free(data);
    wchar_t url[2048]; assert(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, r.url, -1, url, 2048));
    data = malloc(r.size); assert(data && update_fetch(url, false, data, r.size, &n, &http));
    assert(n == r.size && update_verify(data, n, r.sha)); free(data);
    printf("PASS real WinHTTP TLS + structural release JSON + allowlisted CDN download + BCrypt SHA256 + x64 GUI PE: %s, %lu bytes\n", r.tag, n); return 0;
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--live")) return live();
    versions(); parser(); urls(); pe(); persistence(); swap();
    puts("PASS updater versions, structural JSON, URL policy, hash, PE, atomic state, swap and rollback"); return 0;
}
