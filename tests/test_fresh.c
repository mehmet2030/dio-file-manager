/* Console checks of the Just Made grouping (src/fresh.c, included so its static grouping can be called without a watcher thread):
 * an unzipped folder with a subfolder is one group, a quiet gap splits a group, sibling folders filled together join their
 * parent (and keep climbing) but never a drive root or the profile folder, the noise rules hide the system's own folders and
 * only the system's temp folders (a project's `tmp` shows), and a Persian folder name groups like any other. */
#include "../src/fresh.c"

int fs_w_to_u8(const wchar_t *w, char *s, int cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, s, cap, NULL, NULL);
    if (n <= 0 && cap > 0) s[0] = 0;
    return n;
}
int fs_u8_to_w_long(const char *s, wchar_t *w, int cap) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap);
    if (n <= 0 && cap > 0) w[0] = 0;
    return n;
}

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   %s\n", #c); } while (0)

#define S FT_SEC
static int first_name;
static void feed(const char *folder, int n, uint64_t t_s) {
    for (int i = first_name; i < first_name + n; i++) {
        char p[300]; snprintf(p, sizeof p, "%s\\f%d.dat", folder, i);
        fresh_test_feed(p, t_s * S, 10);
    }
}
static void reset(void) {
    for (uint32_t i = 0; i < Rn; i++) free(R[i].path);
    memset(bucket, 0, HASH_N * sizeof *bucket);
    Rn = Rdead = Rlive = 0; pend_n = 0;
}
static int count_of(grp *g, int n, const char *folder) {
    for (int i = 0; i < n; i++) if (g[i].flen == strlen(folder) && !ci_cmp(g[i].folder, g[i].flen, folder, (uint32_t)strlen(folder))) return (int)g[i].count;
    return -1;
}
#define WITH_GROUPS(g, n) int n = 0; grp *g = build_groups(&n, false, NULL)

int main(void) {
    _wputenv_s(L"TEMP", L"C:\\Users\\Omid\\AppData\\Local\\Temp");
    _wputenv_s(L"TMP", L"E:\\scratch\\tmp");
    load_temp();
    wcscpy_s(g_profile, 260, L"C:\\Users\\Omid");
    fresh_test_feed("E:\\warm\\up.txt", 1, 1); reset();   /* the table exists now */

    /* an unzipped folder with a subfolder: one group of 31, not 30 and 1 */
    feed("E:\\dl\\pack", 30, 1000); feed("E:\\dl\\pack\\sub", 1, 1002);
    { WITH_GROUPS(g, n); CHECK(n == 1 && g[0].count == 31 && count_of(g, n, "E:\\dl\\pack") == 31, "groups %d, first %u", n, n ? g[0].count : 0); free_groups(g, n); }
    reset();

    /* a subfolder written long after its parent is a group of its own */
    feed("E:\\dl\\pack", 30, 1000); feed("E:\\dl\\pack\\sub", 1, 5000);
    { WITH_GROUPS(g, n); CHECK(n == 2, "groups %d", n); free_groups(g, n); }
    reset();

    /* the same folder after a quiet gap of more than ten minutes: two groups */
    feed("E:\\w\\logs", 5, 1000); first_name = 100; feed("E:\\w\\logs", 3, 1000 + 601 + 1); first_name = 0;
    { WITH_GROUPS(g, n); CHECK(n == 2 && g[0].count == 3 && g[1].count == 5, "groups %d", n); free_groups(g, n); }
    reset();

    /* worktrees filled together: logs and shots join their worktree, the worktrees join their folder */
    for (int w = 1; w <= 3; w++) {
        char a[100], b[100];
        snprintf(a, sizeof a, "E:\\wt\\tree%d\\logs", w); snprintf(b, sizeof b, "E:\\wt\\tree%d\\shots", w);
        feed(a, 4, 2000 + (uint64_t)w); feed(b, 2, 2003 + (uint64_t)w);
    }
    { WITH_GROUPS(g, n); CHECK(n == 1 && g[0].count == 18 && count_of(g, n, "E:\\wt") == 18, "groups %d, first %u", n, n ? g[0].count : 0); free_groups(g, n); }
    reset();

    /* the same, apart in time: three groups stay three */
    feed("E:\\wt\\a\\logs", 4, 2000); feed("E:\\wt\\b\\logs", 4, 2100); feed("E:\\wt\\c\\logs", 4, 2200);
    { WITH_GROUPS(g, n); CHECK(n == 3, "groups %d", n); free_groups(g, n); }
    reset();

    /* two folders right under a drive's top never join "E:", nor does a folder join the profile folder */
    feed("E:\\one", 3, 3000); feed("E:\\two", 3, 3001);
    feed("C:\\Users\\Omid", 2, 3000); feed("C:\\Users\\Omid\\Downloads", 4, 3002); feed("C:\\Users\\Omid\\Desktop", 4, 3003);
    { WITH_GROUPS(g, n); CHECK(count_of(g, n, "E:") == -1 && count_of(g, n, "E:\\one") == 3 && count_of(g, n, "E:\\two") == 3, "groups %d", n);
      CHECK(count_of(g, n, "C:\\Users\\Omid") == 2 && count_of(g, n, "C:\\Users\\Omid\\Downloads") == 4, "profile groups %d", n);
      free_groups(g, n); }
    reset();

    /* a Persian folder name groups like any other */
    feed("D:\\پوشهٔ تست", 3, 4000);
    { WITH_GROUPS(g, n); CHECK(n == 1 && g[0].count == 3, "groups %d", n); free_groups(g, n); }
    reset();

    /* noise: the system's folders and only the system's temp folders are hidden */
    CHECK(fresh_path_excluded(L"C:\\Users\\Omid\\AppData\\Local\\x\\a.bin"), "AppData");
    CHECK(fresh_path_excluded(L"C:\\Windows\\Temp\\a.log"), "Windows");
    CHECK(fresh_path_excluded(L"C:\\Users\\Omid\\AppData\\Local\\Temp\\a.log"), "user temp");
    CHECK(fresh_path_excluded(L"E:\\scratch\\tmp\\a.log") && fresh_path_excluded(L"e:\\SCRATCH\\tmp"), "TMP folder and its case");
    CHECK(!fresh_path_excluded(L"E:\\scratch\\tmp2\\a.log") && !fresh_path_excluded(L"E:\\scratch\\a.log"), "a folder that only starts like TMP");
    CHECK(fresh_path_excluded(L"E:\\w\\proj\\.git\\objects\\ab"), ".git");
    CHECK(fresh_path_excluded(L"C:\\Users\\Omid\\.claude\\x.json") && !fresh_path_excluded(L"C:\\Users\\Omid\\Downloads\\.hidden"), "dot folder under the profile");
    CHECK(!fresh_path_excluded(L"E:\\w\\proj\\.agent-work\\task\\tmp\\shot1.png"), "a project's tmp folder shows");
    CHECK(!fresh_path_excluded(L"E:\\Temp\\a.log") && !fresh_path_excluded(L"E:\\w\\proj\\temp\\a.log"), "a folder named Temp elsewhere shows");
    CHECK(fresh_path_excluded(L"\\\\?\\C:\\Program Files\\x\\y.dll") && !fresh_path_excluded(L"E:\\Program Files stuff\\y.dll"), "Program Files only at the top");
    CHECK(fresh_path_excluded(L"E:\\w\\x\\file.txt.dfm-copy-1234567890"), "this program's copy temp file");

    printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures ? 1 : 0;
}
