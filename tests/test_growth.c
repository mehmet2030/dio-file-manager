/* Console checks of src/growth.c: what the snapshots say (net growth against the week's start, day one from new files, rows with
 * growth of their own and no double count, a folder that shrank), the file round trip and its bounds, and one real walk of a sandbox
 * tree (sizes of files and subfolders, new files counted, folders under the keep size left out). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "growth.h"
#include "foldersize.h"

#ifndef DFM_TEST_WORK
#define DFM_TEST_WORK ".agent-work\\console"
#endif
static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   %s\n", #c); } while (0)
#define MB (1ull << 20)
#define GB (1ull << 30)

static void add(char l, int64_t t, uint64_t used, int n, const char *const *p, const uint64_t *s, const uint64_t *f) { growth_test_add(l, t, used, 500 * GB, n, p, s, f); }
static void run_hidden(const char *cmd) {
    char c[2048]; snprintf(c, sizeof c, "%s", cmd);
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi;
    if (CreateProcessA(NULL, c, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) { WaitForSingleObject(pi.hProcess, 10000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
}
static void big_file(const char *dir, const char *name, uint64_t bytes) {
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\%s", dir, name);
    HANDLE h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER li; li.QuadPart = (LONGLONG)bytes;
    if (h != INVALID_HANDLE_VALUE) { SetFilePointerEx(h, li, NULL, FILE_BEGIN); SetEndOfFile(h); CloseHandle(h); }
}

int main(void) {
    int64_t now = growth_now(), d = GROWTH_DAY;
    growth_view v;
    growth_test_reset();

    /* A week ago and now: C grew 18 GB; Temp holds 9, Downloads 4, and the rest sits in Users\Omid itself. */
    const char *p0[] = { "", "Users", "Users\\Omid", "Users\\Omid\\Downloads", "Users\\Omid\\AppData\\Local\\Temp", "Windows\\SoftwareDistribution" };
    uint64_t s0[] = { 80 * GB, 40 * GB, 39 * GB, 6 * GB, 2 * GB, 5 * GB };
    uint64_t s1[] = { 98 * GB, 58 * GB, 57 * GB, 10 * GB, 11 * GB, 3 * GB };
    uint64_t f1[] = { 12 * GB, 11 * GB, 11 * GB, 3 * GB, 8 * GB, 0 };
    add('C', now - 7 * d, 80 * GB, 6, p0, s0, NULL);
    CHECK(!growth_total('C', now, &v), "one snapshot only: nothing to compare and no new files in it");
    add('C', now - 60, 98 * GB, 6, p0, s1, f1);
    CHECK(growth_total('C', now, &v) && v.net && v.bytes == (int64_t)(18 * GB) && v.base == now - 7 * d, "net growth 18 GB against the week's start (net %d, bytes %lld)", v.net, (long long)v.bytes);
    CHECK(growth_rows('C', now, &v) && v.n >= 3, "rows %d", v.n);
    CHECK(v.n >= 3 && !strcmp(v.rows[0].path, "Users\\Omid\\AppData\\Local\\Temp") && v.rows[0].bytes == (int64_t)(9 * GB), "largest row is Temp +9 GB: '%s' %lld", v.rows[0].path, (long long)v.rows[0].bytes);
    CHECK(v.n >= 3 && !strcmp(v.rows[1].path, "Users\\Omid") && v.rows[1].bytes == (int64_t)(18 * GB - 9 * GB - 4 * GB), "Users\\Omid keeps only its own growth: '%s' %lld", v.rows[1].path, (long long)v.rows[1].bytes);
    long long sum = 0; for (int i = 0; i < v.n; i++) sum += v.rows[i].bytes;
    CHECK(sum <= (long long)(20 * GB), "rows do not add up to more than the folders grew (%lld)", sum);
    CHECK(v.has_shrunk && !strcmp(v.shrunk.path, "Windows\\SoftwareDistribution") && v.shrunk.bytes == -(int64_t)(2 * GB), "the folder that shrank: '%s' %lld", v.shrunk.path, (long long)v.shrunk.bytes);

    /* Day one: one fresh snapshot, no week behind it: the new files of the last 7 days. */
    growth_test_reset();
    add('C', now - 60, 98 * GB, 6, p0, s1, f1);
    CHECK(growth_total('C', now, &v) && !v.net && v.bytes == (int64_t)(12 * GB), "day one: 12 GB of new files (net %d, %lld)", v.net, (long long)v.bytes);
    CHECK(growth_rows('C', now, &v) && v.n >= 2 && !strcmp(v.rows[0].path, "Users\\Omid\\AppData\\Local\\Temp") && v.rows[0].bytes == (int64_t)(8 * GB) && !v.has_shrunk, "day one rows: '%s' %lld", v.rows[0].path, (long long)v.rows[0].bytes);
    CHECK(!growth_total('D', now, &v), "a drive with no snapshot shows nothing");

    /* Under 100 MB of growth shows nothing. */
    growth_test_reset();
    uint64_t s2[] = { 80 * GB + 50 * MB, 1 * GB, 0, 0, 0, 0 };
    add('C', now - 7 * d, 80 * GB, 6, p0, s0, NULL); add('C', now - 60, 80 * GB + 50 * MB, 6, p0, s2, NULL);
    CHECK(!growth_total('C', now, &v), "50 MB of growth is not shown");

    /* The newest snapshot 6 days old or more is the start; five snapshots at most per drive. */
    growth_test_reset();
    for (int i = 0; i < 8; i++) add('C', now - (int64_t)(i * 3) * d - 60, (uint64_t)(100 - i) * GB, 6, p0, s1, f1);
    CHECK(growth_test_count('C') <= GROWTH_SNAPS_MAX, "at most 5 snapshots a drive, none older than the start (%d)", growth_test_count('C'));
    CHECK(growth_total('C', now, &v) && v.net && v.base == now - 6 * d - 60, "start is the newest snapshot 6+ days old (age %lld days)", (long long)((now - v.base) / d));

    /* A folder the old snapshot did not keep (it was under 256 MB) counts as 256 MB, never as empty: no false growth, no false shrink above it. */
    growth_test_reset();
    const char *pk[] = { "", "A", "A\\c" };
    uint64_t k0[] = { 10 * GB, 500 * MB, 0 }, k1[] = { 11 * GB, 650 * MB, 350 * MB };
    add('C', now - 7 * d, 10 * GB, 2, pk, k0, NULL); add('C', now - 60, 11 * GB, 3, pk, k1, NULL);
    CHECK(growth_rows('C', now, &v) && v.n >= 1 && !strcmp(v.rows[0].path, "") , "the folder that grew past 256 MB: the root keeps the rest first ('%s')", v.n ? v.rows[0].path : "");
    int found = -1; for (int i = 0; i < v.n; i++) if (!strcmp(v.rows[i].path, "A\\c")) found = i;
    CHECK(found >= 0 && v.rows[found].bytes == (int64_t)(350 * MB - 256 * MB), "its row is 94 MB, not 350 MB (%lld)", found >= 0 ? (long long)(v.rows[found].bytes / MB) : -1LL);
    CHECK(!v.has_shrunk, "the parent does not shrink");

    /* A daily walk keeps the snapshot that will be 6 days old. */
    growth_test_reset();
    for (int i = 9; i >= 0; i--) add('C', now - (int64_t)i * d - 60, (uint64_t)(100 + 10 - i) * GB, 6, p0, s1, f1);
    CHECK(growth_test_count('C') <= GROWTH_SNAPS_MAX, "ten daily snapshots leave at most 5 (%d)", growth_test_count('C'));
    CHECK(growth_total('C', now, &v) && v.net && now - v.base >= 6 * d && now - v.base <= 9 * d, "a start 6 to 9 days old is still there (age %lld days)", (long long)((now - v.base) / d));
    growth_test_reset();
    for (int i = 6; i >= 0; i--) add('C', now - (int64_t)i * d - 60, (uint64_t)(100 + 10 - i) * GB, 6, p0, s1, f1);
    CHECK(growth_total('C', now, &v) && v.net && now - v.base >= 6 * d && now - v.base < 7 * d, "after 7 daily walks the start is the first one (age %lld days)", (long long)((now - v.base) / d));

    /* A full list (400 folders): a folder it does not list was at most its smallest listed folder, so an unchanged 900 MB folder is no growth. */
    growth_test_reset();
    static char nm_old[400][16], nm_new[400][16]; static const char *po[400], *pnew[400]; static uint64_t so[400], sn[400];
    for (int i = 0; i < 400; i++) {
        snprintf(nm_old[i], sizeof nm_old[i], i ? "f%03d" : "", i); snprintf(nm_new[i], sizeof nm_new[i], i ? "f%03d" : "", i);
        po[i] = nm_old[i]; pnew[i] = nm_new[i]; so[i] = sn[i] = i ? 1000 * MB : 10 * GB;
    }
    snprintf(nm_new[1], sizeof nm_new[1], "x"); sn[1] = 900 * MB;   /* a week ago f001 (1000 MB) was listed and x (900 MB) was not; now f001 shrank and fell off */
    add('C', now - 7 * d, 10 * GB, 400, po, so, NULL); add('C', now - 60, 12 * GB, 400, pnew, sn, NULL);
    growth_view *vv = malloc(sizeof *vv);
    CHECK(vv != NULL, "memory");
    CHECK(growth_rows('C', now, vv), "the full-list case builds its rows");
    int hasx = 0; for (int i = 0; i < vv->n; i++) if (!strcmp(vv->rows[i].path, "x")) hasx = 1;
    CHECK(!hasx, "an unchanged folder that only entered the full list is not a growth row");
    CHECK(!vv->has_shrunk || vv->shrunk.bytes > -(int64_t)(300 * MB), "and nothing shrinks by more than the floor allows (%lld MB)", (long long)(vv->shrunk.bytes / (int64_t)MB));
    free(vv);

    /* The same list sizes, a drive that really grew: no "Also shrank" on guesses (a new-only folder clamped to 0, an old-only one guessed at its floor). */
    growth_test_reset();
    for (int i = 0; i < 400; i++) { snprintf(nm_old[i], sizeof nm_old[i], i ? "f%03d" : "", i); snprintf(nm_new[i], sizeof nm_new[i], i ? "f%03d" : "", i); so[i] = sn[i] = 1000 * MB; }
    so[0] = 400999 * MB; sn[0] = 402400 * MB;   /* 399 listed folders of 1000 MB, an unlisted x of 999 MB, own files 1000 MB */
    snprintf(nm_new[1], sizeof nm_new[1], "x"); sn[1] = 300 * MB; sn[2] = 4000 * MB;   /* f001 deleted, x shrank to 300 MB, f002 grew 3000 MB, own files +100 MB */
    add('C', now - 7 * d, so[0], 400, po, so, NULL); add('C', now - 60, sn[0], 400, pnew, sn, NULL);
    vv = malloc(sizeof *vv);
    CHECK(vv && growth_rows('C', now, vv), "the second full-list case builds its rows");
    CHECK(!vv->has_shrunk || strcmp(vv->shrunk.path, ""), "the drive grew: the root is not named as what shrank");
    free(vv);

    /* After a gap: snapshots 8 days and 7 days old, then now: the start is the one 7 days old. */
    growth_test_reset();
    add('C', now - 8 * d, 100 * GB, 6, p0, s0, NULL); add('C', now - 7 * d, 200 * GB, 6, p0, s0, NULL); add('C', now - 60, 220 * GB, 6, p0, s1, f1);
    CHECK(growth_total('C', now, &v) && v.net && v.bytes == (int64_t)(20 * GB) && v.base == now - 7 * d, "a gap keeps the newest start: +20 GB against 7 days ago (%lld GB)", (long long)(v.bytes / (int64_t)GB));

    /* The file: round trip, a name with a space and Persian, bounds. */
    growth_test_reset();
    const char *pp[] = { "", "My Games\\\xd9\x82\xd8\xb1\xd8\xa7\xd8\xb1\xd8\xaf\xd8\xa7\xd8\xaf" };
    uint64_t ss[] = { 3 * GB, 1 * GB }, ff[] = { 1 * GB, 1 * GB };
    uint64_t ss2[] = { 6 * GB, 3 * GB };
    add('E', now - 7 * d, 100 * GB, 2, pp, ss, ff); add('E', now - 5, 103 * GB, 2, pp, ss2, ff);
    char file[MAX_PATH]; snprintf(file, sizeof file, "%s\\growth-test.txt", DFM_TEST_WORK);
    CreateDirectoryA(DFM_TEST_WORK, NULL);
    CHECK(growth_test_save(file), "saved");
    growth_test_reset();
    CHECK(growth_test_load(file) && growth_test_count('E') == 2, "loaded back %d", growth_test_count('E'));
    CHECK(growth_rows('E', now, &v) && v.net && v.bytes == (int64_t)(3 * GB), "net after the round trip (%lld)", (long long)v.bytes);
    CHECK(v.n >= 1 && !strcmp(v.rows[0].path, pp[1]), "the folder with a Persian name has its row: '%s'", v.n ? v.rows[0].path : "");
    WIN32_FILE_ATTRIBUTE_DATA fa; GetFileAttributesExA(file, GetFileExInfoStandard, &fa);
    CHECK(fa.nFileSizeLow < 1000, "a small file for two small snapshots (%lu bytes)", fa.nFileSizeLow);
    DeleteFileA(file);
    growth_test_reset();
    CHECK(!growth_test_load("E:\\no\\such\\file.txt"), "a missing file loads nothing, no crash");

    /* One real walk. */
    fsz_start(NULL);
    char root[MAX_PATH], sub[MAX_PATH], cmd[2048];
    snprintf(root, sizeof root, "%s\\growth-walk-%lu", DFM_TEST_WORK, GetCurrentProcessId());
    snprintf(cmd, sizeof cmd, "cmd.exe /c rmdir /s /q \"%s\"", root); run_hidden(cmd);
    CreateDirectoryA(root, NULL);
    snprintf(sub, sizeof sub, "%s\\big", root); CreateDirectoryA(sub, NULL);
    big_file(sub, "a.bin", 300 * MB); big_file(sub, "b.bin", 10 * MB);
    snprintf(sub, sizeof sub, "%s\\big\\nested", root); CreateDirectoryA(sub, NULL); big_file(sub, "c.bin", 270 * MB);
    snprintf(sub, sizeof sub, "%s\\small", root); CreateDirectoryA(sub, NULL); big_file(sub, "d.bin", 100 * MB);
    big_file(root, "e.bin", 5 * MB);
    int n = 0; uint64_t rs = 0, rf = 0;
    CHECK(growth_test_walk(root, &n, &rs, &rf), "walked");
    CHECK(rs == (300 + 10 + 270 + 100 + 5) * MB, "root size %llu MB", (unsigned long long)(rs / MB));
    CHECK(rf == rs, "every file is new (%llu MB)", (unsigned long long)(rf / MB));
    CHECK(growth_total('T', growth_now(), &v) && !v.partial && v.bytes == (int64_t)rf, "finished walk replaces partial data with its exact fresh total");
    CHECK(n == 3, "kept: the root, big (580 MB) and big\\nested (270 MB), not small (100 MB): %d", n);
    snprintf(cmd, sizeof cmd, "cmd.exe /c rmdir /s /q \"%s\"", root); run_hidden(cmd);
    fsz_stop();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
