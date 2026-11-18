/* Console checks of the Just Made grouping (src/fresh.c, included so its static grouping can be called without a watcher thread):
 * an unzipped folder with a subfolder is one group, a quiet gap splits a group, sibling folders filled together join their
 * parent (and keep climbing) but never a drive root or the profile folder, the noise rules hide the system's own folders and
 * bulk output, caches and system temp folders (a project's ordinary `tmp` shows), and a Persian folder name groups like any other. */
#include <stdlib.h>
static int fail_member_alloc;
static void *member_realloc(void *p, size_t n) {
    if (fail_member_alloc && !--fail_member_alloc) return NULL;
    return realloc(p, n);
}
#define realloc member_realloc
#include "../src/fresh.c"
#undef realloc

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
    Rn = Rdead = Rlive = 0; pend_n = 0; g_epoch++;
    EnterCriticalSection(&lk); snap_free(); LeaveCriticalSection(&lk);
}
static int count_of(grp *g, int n, const char *folder) {
    for (int i = 0; i < n; i++) if (g[i].flen == strlen(folder) && !ci_cmp(g[i].folder, g[i].flen, folder, (uint32_t)strlen(folder))) return (int)g[i].count;
    return -1;
}
/* real files in a folder of the test's own */
static wchar_t tdir[MAX_PATH];
static void wpath(const wchar_t *name, wchar_t *out) { swprintf(out, MAX_PATH + 40, L"%ls\\%ls", tdir, name); }
static void wfile(const wchar_t *name, int bytes) {
    wchar_t w[MAX_PATH + 40]; wpath(name, w);
    HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    char buf[256]; memset(buf, 'x', sizeof buf); DWORD n;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, buf, (DWORD)bytes, &n, NULL); CloseHandle(h); }
}
static void wappend(const wchar_t *name, int bytes) {
    wchar_t w[MAX_PATH + 40]; wpath(name, w);
    HANDLE h = CreateFileW(w, FILE_APPEND_DATA, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    char buf[16]; memset(buf, 'y', sizeof buf); DWORD n;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, buf, (DWORD)bytes, &n, NULL); CloseHandle(h); }
}
static void wdel(const wchar_t *name) { wchar_t w[MAX_PATH + 40]; wpath(name, w); if (!DeleteFileW(w)) RemoveDirectoryW(w); }
static void wmkdir(const wchar_t *name) { wchar_t w[MAX_PATH + 40]; wpath(name, w); CreateDirectoryW(w, NULL); }
static void wrename(const wchar_t *a, const wchar_t *b) { wchar_t x[MAX_PATH + 40], y[MAX_PATH + 40]; wpath(a, x); wpath(b, y); MoveFileW(x, y); }
static void wold(const wchar_t *name) {   /* created ten days ago */
    wchar_t w[MAX_PATH + 40]; wpath(name, w);
    HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    uint64_t t = now_ft() - 10ULL * 24 * 3600 * S;
    FILETIME f = { (DWORD)t, (DWORD)(t >> 32) };
    if (h != INVALID_HANDLE_VALUE) { SetFileTime(h, &f, NULL, NULL); CloseHandle(h); }
}
static void clean(void) {
    static const wchar_t *const all[] = { L"a.txt", L"b.txt", L"c.txt", L"d.txt", L"e.txt", L"e2.txt", L"f.txt", L"r.tmp", L"old.txt", L"old2.txt" };
    for (int i = 0; i < 10; i++) { wchar_t w[MAX_PATH + 40]; wpath(all[i], w); DeleteFileW(w); RemoveDirectoryW(w); }
}
static void ev(DWORD action, const wchar_t *name) {   /* what the watcher reads from the folder */
    watch w; memset(&w, 0, sizeof w);
    wcscpy_s(w.root, 1040, tdir);
    on_event(&w, action, name, wcslen(name), now_ft());
}
static bool ends_with(const char *s, const char *tail) { size_t a = strlen(s), b = strlen(tail); return a >= b && !strcmp(s + a - b, tail); }

#define WITH_GROUPS(g, n) int n = 0; grp *g = build_groups(&n, false, NULL)

static void storage_checks(void) {
    grp into = { 0 }, from = { 0 };
    gadd_mem(&into, 1); gadd_mem(&from, 2);
    gmerge(&into, &from, true);
    CHECK(!from.mem && !from.mn && !from.mcap, "merged source storage must be empty");
    __try {
        gadd_mem(&from, 3);
        CHECK(from.mn == 1 && from.mem[0] == 3, "reuse a merged source");
    } __except(EXCEPTION_EXECUTE_HANDLER) { CHECK(false, "reuse raised %08lx", GetExceptionCode()); }
    free(into.mem); free(from.mem);

    /* A parent absorbs descendants still present later in the same sibling index. */
    feed("E:\\merge\\a", 1, 1000); feed("E:\\merge\\b", 1, 1000);
    feed("E:\\merge\\deep\\a", 1, 1050); feed("E:\\merge\\deep\\b", 1, 1020);
    __try {
        int n = 0; grp *g = build_groups(&n, true, NULL);
        CHECK(n == 1 && g[0].count == 4 && g[0].mn == 4, "each of four members belongs once");
        if (n == 1 && g[0].mn == 4) {
            unsigned seen = 0;
            for (uint32_t i = 0; i < 4; i++) seen |= 1u << g[0].mem[i];
            CHECK(seen == 15, "all four record indices survived");
        }
        free_groups(g, n);
    } __except(EXCEPTION_EXECUTE_HANDLER) { CHECK(false, "sibling index raised %08lx", GetExceptionCode()); }
    reset();

    grp growing = { 0 };
    for (uint32_t i = 0; i < 16; i++) gadd_mem(&growing, i);
    uint32_t *original = growing.mem;
    fail_member_alloc = 1;
    __try {
        gadd_mem(&growing, 16);
        CHECK(growing.mem == original && growing.mn == 16 && growing.mcap == 16,
              "failed growth preserves the old buffer and length");
    } __except(EXCEPTION_EXECUTE_HANDLER) { CHECK(false, "allocation failure raised %08lx", GetExceptionCode()); }
    free(original);

    feed("E:\\allocation", 1, 1000);
    fail_member_alloc = 1;
    __try {
        int n = 99; grp *g = build_groups(&n, true, NULL);
        CHECK(!g && n == 0, "failed member allocation returns no partial groups");
        free_groups(g, n);
    } __except(EXCEPTION_EXECUTE_HANDLER) { CHECK(false, "group allocation raised %08lx", GetExceptionCode()); }
    reset();

    feed("E:\\mergealloc\\a", 16, 1000); feed("E:\\mergealloc\\b", 16, 1000);
    fail_member_alloc = 3;   /* both groups exist; growing the merge destination fails */
    __try {
        int n = 99; grp *g = build_groups(&n, true, NULL);
        CHECK(!g && n == 0, "failed merge allocation returns no partial groups");
        free_groups(g, n);
    } __except(EXCEPTION_EXECUTE_HANDLER) { CHECK(false, "merge allocation raised %08lx", GetExceptionCode()); }
    reset();
}

int main(void) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    CHECK(under_dir(L"C:\\work\\r\u00e9ports\\new.txt", L"c:\\WORK\\R\u00c9PORTS"), "paused paths use Windows ordinal case matching");
    CHECK(!under_dir(L"C:\\work\\reports-old\\new.txt", L"C:\\work\\reports"), "a paused folder does not cover its sibling");
    _wputenv_s(L"TEMP", L"C:\\Users\\Omid\\AppData\\Local\\Temp");
    _wputenv_s(L"TMP", L"E:\\scratch\\tmp");
    load_temp();
    wcscpy_s(g_profile, 260, L"C:\\Users\\Omid");
    fresh_test_feed("E:\\warm\\up.txt", 1, 1); reset();   /* the table exists now */
    storage_checks();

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
    CHECK(!fresh_path_excluded(L"E:\\w\\proj\\.agent-work\\task\\tmp\\shot1.png"), "agent output uses temporary activity pauses");
    CHECK(!fresh_path_excluded(L"E:\\Photos\\build\\holiday.jpg") && !fresh_path_excluded(L"E:\\Photos\\bin\\holiday.jpg"), "personal folders keep their files");
    CHECK(!fresh_path_excluded(L"E:\\w\\node_modules\\pkg\\a.js") && !fresh_path_excluded(L"E:\\w\\node_modules2\\a.js"), "bulk folder names are not permanent exclusions");
    CHECK(!fresh_path_excluded(L"E:\\Temp\\a.log") && !fresh_path_excluded(L"E:\\w\\proj\\temp\\a.log"), "a folder named Temp elsewhere shows");
    CHECK(fresh_path_excluded(L"\\\\?\\C:\\Program Files\\x\\y.dll") && !fresh_path_excluded(L"E:\\Program Files stuff\\y.dll"), "Program Files only at the top");
    CHECK(fresh_path_excluded(L"E:\\w\\x\\file.txt.dfm-copy-1234567890"), "this program's copy temp file");

    CHECK(fresh_path_excluded(L"e:\\w\\APPDATA\\cache.bin") && !fresh_path_excluded(L"e:\\w\\AppData2\\cache.bin"), "ASCII exclusion words ignore case and keep boundaries");

    /* ---- real files: what a group delete may recycle (the tracked file itself, unchanged); a renamed or moved-in old file is not new; a day-old record leaves ---- */
    GetCurrentDirectoryW(MAX_PATH, tdir);
    wchar_t suffix[48]; swprintf(suffix, 48, L"\\fresh_t_%lu", GetCurrentProcessId());
    wcscat_s(tdir, MAX_PATH, suffix);
    CreateDirectoryW(tdir, NULL);
    wcscpy_s(g_test_root, 1040, tdir);
    clean();
    {   /* Activity pauses share main's subscriptions: no handoff may discard a neighbour. */
        reset(); wmkdir(L"reports"); wmkdir(L"ordinary"); wmkdir(L"build");
        iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
        plan_recursive(tdir, NULL);
        CHECK(Wn == 1 && !traffic_head, "startup names neither pause nor multiply subscriptions");
        watch *cover = W[0];
        wfile(L"reports\\first.txt", 1);
        DWORD bytes = 0; ULONG_PTR key = 0; OVERLAPPED *ov = NULL;
        BOOL ok = GetQueuedCompletionStatus(iocp, &bytes, &key, &ov, 1000);
        CHECK(ok && bytes && key == (ULONG_PTR)cover, "original watch completes");
        for (int i = 0; i < 128; i++) {
            wchar_t name[60]; swprintf(name, 60, L"reports\\item-%03d.txt", i);
            on_event(cover, FILE_ACTION_ADDED, name, wcslen(name), now_ft());
        }
        wchar_t reports[1040]; swprintf(reports, 1040, L"%ls\\reports", tdir);
        traffic *t = paused_at(reports);
        CHECK(t && Wn == 1, "observed busy folder pauses without sibling buffers");
        /* This is the old handoff gap: an ordinary file arrives while the completed watch sleeps. */
        wfile(L"ordinary\\during.txt", 1); Sleep(200); arm(cover);
        ov = NULL;
        ok = GetQueuedCompletionStatus(iocp, &bytes, &key, &ov, 1000);
        CHECK(ok && bytes && key == (ULONG_PTR)cover, "ordinary arrival during pause transition is retained");
        if (ok && bytes) for (BYTE *at = cover->buf;;) {
            FILE_NOTIFY_INFORMATION *fi = (FILE_NOTIFY_INFORMATION *)at;
            on_event(cover, fi->Action, fi->FileName, fi->FileNameLength / sizeof(wchar_t), now_ft());
            if (!fi->NextEntryOffset) break;
            at += fi->NextEntryOffset;
        }
        arm(cover); settle(false);
        CHECK(Rlive == 1, "ordinary handoff file is listed");
        if (t) {
            t->due = GetTickCount64(); recheck_traffic(GetTickCount64());
            CHECK(t->probing, "retry begins an activity probe");
            for (int i = 0; i < 128; i++) { wchar_t name[60]; swprintf(name, 60, L"reports\\busy-%03d.txt", i); wfile(name, 1); }
            Sleep(30); t->due = GetTickCount64(); ov = NULL;
            ok = next_completion(&bytes, &key, &ov, 0);
            CHECK(t->paused && t->probing, "queued completion postpones quiet decision past deadline");
            int completions = 0;
            for (;;) {
                if (!ov) break;
                if (ok && bytes) for (BYTE *at = cover->buf;;) {
                    FILE_NOTIFY_INFORMATION *fi = (FILE_NOTIFY_INFORMATION *)at;
                    on_event(cover, fi->Action, fi->FileName, fi->FileNameLength / sizeof(wchar_t), now_ft());
                    if (!fi->NextEntryOffset) break;
                    at += fi->NextEntryOffset;
                }
                completions++; arm(cover);
                ov = NULL; ok = next_completion(&bytes, &key, &ov, 200);
            }
            CHECK(completions > 0, "delayed busy probe completion arrives");
            CHECK(t->paused && !t->probing, "delayed busy probe stays paused: paused=%d probing=%d count=%u completions=%d records=%u", t->paused, t->probing, t->count, completions, Rlive);
            t->due = GetTickCount64(); recheck_traffic(GetTickCount64());
            t->due = GetTickCount64(); recheck_traffic(GetTickCount64());
            CHECK(!paused_at(reports) && Wn == 1, "quiet folder returns using original coverage");
            CHECK(Rlive == 1, "probe files are not backfilled");
            on_event(cover, FILE_ACTION_ADDED, L"reports\\returned.txt", 20, now_ft());
            on_event(cover, FILE_ACTION_ADDED, L"build\\personal.txt", 18, now_ft());
            CHECK(Rlive == 3, "returned folder and a quiet build name accept new files");
        }
        {   /* S4: B always leaves another packet queued while quiet paused A reaches both deadlines. */
            traffic *quiet = new_traffic(reports); pause_traffic(quiet);
            OVERLAPPED unrelated = { 0 };
            PostQueuedCompletionStatus(iocp, 0, 4, &unrelated);
            for (int phase = 0; phase < 2; phase++) {
                quiet->due = GetTickCount64();
                int packets = 0;
                do {
                    ov = NULL; next_completion(&bytes, &key, &ov, 0);
                    if (ov == &unrelated) PostQueuedCompletionStatus(iocp, 0, 4, &unrelated);
                    packets++;
                } while (packets < 4 && (phase == 0 ? !quiet->probing : paused_at(reports) != NULL));
                CHECK(packets < 4, "unrelated traffic cannot starve retry phase %d", phase);
            }
            CHECK(!paused_at(reports), "quiet A returns while B's queue stays nonempty");
        }
        {   /* S6: A's later deadline crosses while B's second marker is already queued. */
            HANDLE original = iocp;
            iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
            traffic *a = new_traffic(reports); pause_traffic(a); a->probing = true;
            traffic *b = new_traffic(L"E:\\another-busy-folder"); pause_traffic(b);
            b->due = GetTickCount64(); a->due = ~0ULL;
            OVERLAPPED first = { 0 }, ahead = { 0 }, late = { 0 };
            PostQueuedCompletionStatus(iocp, 0, 4, &first);
            ov = NULL; next_completion(&bytes, &key, &ov, 0);
            CHECK(ov == &first && traffic_drain == 2, "B starts the first marker pass");
            a->due = GetTickCount64() + 20;
            PostQueuedCompletionStatus(iocp, 0, 4, &ahead);
            ov = NULL; next_completion(&bytes, &key, &ov, 0);
            CHECK(ov == &ahead && traffic_drain == 1, "work precedes the queued second marker");
            while (GetTickCount64() < a->due) Sleep(1);
            CHECK(GetTickCount64() >= a->due, "A's later deadline crossed before B's second marker");
            PostQueuedCompletionStatus(iocp, 0, 4, &late);
            ov = NULL; next_completion(&bytes, &key, &ov, 0);
            traffic *still = paused_at(reports);
            CHECK(!ov && still && still->probing, "B's cutoff cannot finish A before A's queued activity");
            ov = NULL; next_completion(&bytes, &key, &ov, 0);
            CHECK(ov == &late, "A's own drain reads its queued busy packet first");
            uint32_t live = Rlive;
            for (int i = 0; i < 128; i++) on_event(cover, FILE_ACTION_ADDED, L"reports\\late.txt", 16, now_ft());
            still = paused_at(reports);
            CHECK(still && !still->probing && Rlive == live, "A stays paused without importing its delayed busy output");
            CloseHandle(iocp); iocp = original; traffic_drain = 0;
        }
        CloseHandle(cover->h);
        while (GetQueuedCompletionStatus(iocp, &bytes, &key, &ov, 0) || ov) ov = NULL;
        _aligned_free(cover->buf); free(cover); free(W); W = NULL; Wn = Wcap = 0;
        CloseHandle(iocp); iocp = NULL;
        while (traffic_head) { traffic *left = traffic_head; traffic_head = left->next; free(left->root); free(left); }
        /* Fixtures stay in the task's console folder for coordinator cleanup. */
        reset();
    }
    {   /* S1: files replaced, written to or turned into a folder after the list was shown stay; the file renamed away stays too */
        reset();
        static const wchar_t *const nm5[6] = { L"a.txt", L"b.txt", L"c.txt", L"d.txt", L"e.txt", L"f.txt" };
        for (int i = 0; i < 6; i++) { wfile(nm5[i], 100); ev(FILE_ACTION_ADDED, nm5[i]); }
        settle(false);
        fresh_group *g = NULL; int gn = fresh_groups(&g);
        CHECK(gn == 1 && g[0].count == 6, "six files in one group, got %d groups, first %u", gn, gn ? g[0].count : 0);
        Sleep(60);
        wdel(L"b.txt"); wfile(L"b.txt", 37); ev(FILE_ACTION_REMOVED, L"b.txt"); ev(FILE_ACTION_ADDED, L"b.txt"); settle(false);   /* replaced, and the watcher already saw it */
        wappend(L"c.txt", 1);                                                                                                     /* written to, no event */
        wdel(L"d.txt"); wmkdir(L"d.txt");                                                                                         /* a folder where the file was */
        wfile(L"r.tmp", 100);   /* a: replaced by a copy that has the same size and times (a restore tool, ReplaceFile): only its file id differs */
        { wchar_t x[MAX_PATH + 40], y[MAX_PATH + 40]; wpath(L"a.txt", x); wpath(L"r.tmp", y); CopyFileW(x, y, FALSE); ReplaceFileW(x, y, NULL, 0, NULL, NULL); }
        wrename(L"e.txt", L"e2.txt"); ev(FILE_ACTION_RENAMED_OLD_NAME, L"e.txt"); ev(FILE_ACTION_RENAMED_NEW_NAME, L"e2.txt"); settle(false);
        char **p = NULL; int n = gn ? fresh_group_files(g[0].folder, g[0].start, &p) : 0;
        CHECK(n == 1 && p && ends_with(p[0], "\\f.txt"), "only the unchanged file may go, got %d (%s)", n, n && p ? p[0] : "-");
        CHECK(n == 1 && fresh_trash_guard(p[0]) == 1 && fresh_trash_guard("nowhere.txt") == 0, "the guard passes the handed-out file only");
        wappend(L"f.txt", 1);   /* written to while a "cannot recycle" prompt waited */
        CHECK(n == 1 && fresh_trash_guard(p[0]) == 0, "the guard stops a file that changed after it was handed out");
        fresh_armed_clear();
        fresh_free_paths(p, n);
        free(g);
        clean();
    }
    {   /* S2: an old file renamed or moved in is not a new file; a new one renamed in is */
        reset();
        wfile(L"old.txt", 10); wfile(L"a.txt", 10);
        wold(L"old.txt");
        wfile(L"old2.txt", 10); wold(L"old2.txt");   /* moved between two watched folders: arrives as an add */
        ev(FILE_ACTION_ADDED, L"old2.txt");
        ev(FILE_ACTION_RENAMED_NEW_NAME, L"old.txt"); ev(FILE_ACTION_RENAMED_NEW_NAME, L"a.txt"); settle(false);
        fresh_group *g = NULL; int gn = fresh_groups(&g);
        CHECK(gn == 1 && g[0].count == 1, "only the new file counts, got %d groups, first %u", gn, gn ? g[0].count : 0);
        free(g);
        clean();
    }
    {   /* S6: a record a day old is not listed, though nothing happened since */
        reset();
        wchar_t w[MAX_PATH + 40]; char u[600];
        swprintf(w, MAX_PATH + 40, L"%ls\\gone.txt", tdir); fs_w_to_u8(w, u, sizeof u);
        fresh_test_feed(u, now_ft() - KEEP_FT - 5 * S, 1);
        fresh_group *g = NULL; int gn = fresh_groups(&g);
        CHECK(gn == 0, "a day-old file leaves, got %d groups", gn);
        free(g);
    }
    reset();
    RemoveDirectoryW(tdir);

    printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures ? 1 : 0;
}
