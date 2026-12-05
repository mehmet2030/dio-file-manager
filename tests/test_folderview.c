/* Console unit tests for src/folderview.c: per-folder views, inheritance, sort, Reset, Set as Default, persistence. */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "folderview.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)
#define CLOSE_F(a, b) (fabsf((a) - (b)) < 0.005f)

static void rm_tree(const wchar_t *dir) {
    wchar_t pat[FS_PATH_MAX];
    swprintf_s(pat, FS_PATH_MAX, L"%s\\*", dir);
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(pat, &d);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
            wchar_t child[FS_PATH_MAX];
            swprintf_s(child, FS_PATH_MAX, L"%s\\%s", dir, d.cFileName);
            if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rm_tree(child);
            else DeleteFileW(child);
        } while (FindNextFileW(h, &d));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static void write_file(const wchar_t *path, const char *text) {
    FILE *f = _wfopen(path, L"wb");
    CHECK(f != NULL);
    if (f) { fwrite(text, 1, strlen(text), f); fclose(f); }
}

static HANDLE icons_saved_event;
static bool saved_icons;

static void on_icons_saved(bool enabled) {
    saved_icons = enabled;
    SetEvent(icons_saved_event);
}

static void check_icon_settings(const wchar_t *view, const wchar_t *appdata) {
    static const char *const old_views[] = {
        "view-v1 2 4\n",
        "view-v2 4.500 4.500 312\nsort 2 1\n",
        "view-v2 4.500 4.500 312\nsort 2 1\nfile-icons 2\n",
        "view-v2 4.500 4.500 312\nsort 2 1\nfile-icons 0 junk\n",
    };
    for (size_t i = 0; i < _countof(old_views); ++i) {
        write_file(view, old_views[i]);
        fv_load(NULL);
        CHECK(fv_file_icons_enabled());
    }
    static const char malformed[] = "view-v2 4.500 4.500 312\nsort 2 1\nfile-icons 0\0junk";
    FILE *invalid = _wfopen(view, L"wb");
    CHECK(invalid);
    if (invalid) {
        CHECK(fwrite(malformed, 1, sizeof malformed - 1, invalid) == sizeof malformed - 1);
        fclose(invalid);
        fv_load(NULL);
        CHECK(fv_file_icons_enabled());
    }

    icons_saved_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(icons_saved_event);
    if (!icons_saved_event) return;
    fv_set_file_icons(false, on_icons_saved);
    CHECK(!fv_file_icons_enabled());
    /* No flush: the save and its notification must beat the 300 ms debounce. */
    DWORD notified = WaitForSingleObject(icons_saved_event, 250);
    CHECK(notified == WAIT_OBJECT_0);
    if (notified == WAIT_OBJECT_0) CHECK(!saved_icons);
    FILE *f = _wfopen(view, L"rb");
    CHECK(f);
    if (f) {
        char line[128];
        CHECK(fgets(line, sizeof line, f) && !strcmp(line, "view-v2 4.500 4.500 312\n"));
        CHECK(fgets(line, sizeof line, f) && !strcmp(line, "sort 2 1\n"));
        CHECK(fgets(line, sizeof line, f) && !strcmp(line, "file-icons 0\n"));
        fclose(f);
    }
    int sb = 0;
    fv_load(&sb);
    CHECK(!fv_file_icons_enabled() && sb == 312);
    fv_set_file_icons(true, NULL);
    fv_flush();
    fv_load(NULL);
    CHECK(fv_file_icons_enabled());

    /* Hold the destination open without delete sharing so every atomic replace fails. */
    HANDLE locked_view = CreateFileW(view, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(locked_view != INVALID_HANDLE_VALUE);
    if (locked_view != INVALID_HANDLE_VALUE) {
        ResetEvent(icons_saved_event);
        fv_set_file_icons(false, on_icons_saved);
        CHECK(!fv_take_save_error()); /* the caller did not wait for the retries */
        fv_flush();
        CHECK(fv_take_save_error());
        CHECK(WaitForSingleObject(icons_saved_event, 0) == WAIT_TIMEOUT);
        CloseHandle(locked_view);
        fv_load(NULL);
        CHECK(fv_file_icons_enabled());
    }

    /* A differently typed object with the mutex's name makes CreateMutex fail. */
    uint64_t hash = 14695981039346656037ULL;
    for (const wchar_t *p = appdata; *p; ++p) {
        wchar_t ch = *p;
        if (ch >= L'A' && ch <= L'Z') ch = (wchar_t)(ch - L'A' + L'a');
        hash = (hash ^ ch) * 1099511628211ULL;
    }
    wchar_t mutex_name[64];
    swprintf_s(mutex_name, _countof(mutex_name), L"Local\\DFM-FV-%016llx", (unsigned long long)hash);
    HANDLE collision = CreateEventW(NULL, FALSE, FALSE, mutex_name);
    CHECK(collision);
    if (collision) {
        fv_set_file_icons(false, on_icons_saved);
        fv_flush();
        CHECK(fv_take_save_error());
        CHECK(WaitForSingleObject(icons_saved_event, 0) == WAIT_TIMEOUT);
        CloseHandle(collision);
        fv_load(NULL);
        CHECK(fv_file_icons_enabled());
    }
    CloseHandle(icons_saved_event);
}

static int run_child_save(const char *ready_name, const char *go_name, const char *path, float zv, int sb_w) {
    int sb = 0;
    fv_load(&sb);
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, ready_name);
    HANDLE go = OpenEventA(SYNCHRONIZE, FALSE, go_name);
    if (!ready || !go) {
        if (ready) CloseHandle(ready);
        if (go) CloseHandle(go);
        return 2;
    }
    SetEvent(ready);
    DWORD w = WaitForSingleObject(go, 15000);
    CloseHandle(ready);
    CloseHandle(go);
    if (w != WAIT_OBJECT_0) return 3;
    fv_set_view(path, zv, zv >= 2.0f ? zv : 3.0f);
    if (sb_w > 0) {
        fv_set_sidebar_w(sb_w);
        fv_state defaults = fv_defaults();
        defaults.sort_key = FS_SORT_MODIFIED;
        defaults.sort_desc = true;
        fv_set_as_default(path, defaults);
    } else {
        fv_set_file_icons(false, NULL);
    }
    fv_flush();
    return fv_take_save_error() ? 4 : 0;
}

static HANDLE spawn_child(const wchar_t *exe, const char *ready_name, const char *go_name, const char *path, const char *zv, int sb_w) {
    wchar_t wready[128], wgo[128], wpath[256], wzv[32], cmd[1024];
    MultiByteToWideChar(CP_UTF8, 0, ready_name, -1, wready, 128);
    MultiByteToWideChar(CP_UTF8, 0, go_name, -1, wgo, 128);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 256);
    MultiByteToWideChar(CP_UTF8, 0, zv, -1, wzv, 32);
    swprintf_s(cmd, 1024, L"\"%s\" --child-save %s %s \"%s\" %s %d", exe, wready, wgo, wpath, wzv, sb_w);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);
    si.cb = sizeof si;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return NULL;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static void check_writer_merge(const wchar_t *vpath, const wchar_t *fpath, bool icons_first) {
    fv_clear_all();
    DeleteFileW(vpath);
    DeleteFileW(fpath);
    wchar_t exe[FS_WPATH_MAX];
    CHECK(GetModuleFileNameW(NULL, exe, FS_WPATH_MAX) > 0);
    unsigned long pid = (unsigned long)GetCurrentProcessId();
    char ra_name[64], ga_name[64], rb_name[64], gb_name[64];
    snprintf(ra_name, sizeof ra_name, "Local\\dfm-fv-ra-%lu", pid);
    snprintf(ga_name, sizeof ga_name, "Local\\dfm-fv-ga-%lu", pid);
    snprintf(rb_name, sizeof rb_name, "Local\\dfm-fv-rb-%lu", pid);
    snprintf(gb_name, sizeof gb_name, "Local\\dfm-fv-gb-%lu", pid);
    HANDLE ra = CreateEventA(NULL, TRUE, FALSE, ra_name);
    HANDLE ga = CreateEventA(NULL, TRUE, FALSE, ga_name);
    HANDLE rb = CreateEventA(NULL, TRUE, FALSE, rb_name);
    HANDLE gb = CreateEventA(NULL, TRUE, FALSE, gb_name);
    CHECK(ra && ga && rb && gb);
    HANDLE pa = spawn_child(exe, ra_name, ga_name, "C:\\ProcA\\Pictures", "4.0", 0);
    HANDLE pb = spawn_child(exe, rb_name, gb_name, "C:\\ProcB\\Projects", "5.0", 296);
    CHECK(pa != NULL && pb != NULL);
    if (pa && pb) {
        CHECK(WaitForSingleObject(ra, 15000) == WAIT_OBJECT_0);
        CHECK(WaitForSingleObject(rb, 15000) == WAIT_OBJECT_0);
        HANDLE go[] = { icons_first ? ga : gb, icons_first ? gb : ga };
        HANDLE proc[] = { icons_first ? pa : pb, icons_first ? pb : pa };
        for (int i = 0; i < 2; ++i) {
            SetEvent(go[i]);
            CHECK(WaitForSingleObject(proc[i], 15000) == WAIT_OBJECT_0);
            DWORD status = 1;
            CHECK(GetExitCodeProcess(proc[i], &status) && status == 0);
        }
    }
    if (pa) CloseHandle(pa);
    if (pb) CloseHandle(pb);
    if (ra) CloseHandle(ra);
    if (ga) CloseHandle(ga);
    if (rb) CloseHandle(rb);
    if (gb) CloseHandle(gb);
    int sb = 0;
    fv_load(&sb);
    CHECK(sb == 296);
    CHECK(!fv_file_icons_enabled());
    CHECK(fv_defaults().sort_key == FS_SORT_MODIFIED && fv_defaults().sort_desc);
    fv_resolved r = fv_resolve("C:\\ProcA\\Pictures");
    CHECK(r.own_view && CLOSE_F(r.state.zv, 4.0f));
    r = fv_resolve("C:\\ProcB\\Projects");
    CHECK(r.own_view && CLOSE_F(r.state.zv, 5.0f));
    fv_flush();
}

int main(int argc, char **argv) {
    if (argc == 7 && strcmp(argv[1], "--child-save") == 0)
        return run_child_save(argv[2], argv[3], argv[4], (float)atof(argv[5]), atoi(argv[6]));
    wchar_t base[FS_PATH_MAX], appdata[FS_PATH_MAX], cfgdir[FS_PATH_MAX];
    MultiByteToWideChar(CP_UTF8, 0, DFM_TEST_WORK, -1, base, FS_PATH_MAX);
    CreateDirectoryW(base, NULL);
    swprintf_s(appdata, FS_PATH_MAX, L"%s\\folderview-%lu", base, (unsigned long)GetCurrentProcessId());
    rm_tree(appdata);
    CHECK(CreateDirectoryW(appdata, NULL));
    CHECK(SetEnvironmentVariableW(L"APPDATA", appdata));
    swprintf_s(cfgdir, FS_PATH_MAX, L"%s\\dio-file-manager", appdata);

    /* 1. Fresh load defaults */
    int sb = 0;
    fv_load(&sb);
    CHECK(sb == 240);
    CHECK(fv_file_icons_enabled());
    fv_resolved r = fv_resolve("C:\\Work\\Proj");
    CHECK(CLOSE_F(r.state.zv, 3.0f) && CLOSE_F(r.state.last_icon_v, 3.0f));
    CHECK(r.state.sort_key == FS_SORT_NAME && !r.state.sort_desc);
    CHECK(!r.own_view && !r.own_sort && !r.diff_default);

    /* 2. Independent per-folder view + nearest-ancestor inheritance + child override */
    fv_set_view("C:\\Users\\Test\\Pictures", 4.5f, 4.5f);
    fv_set_view("E:\\Projects", 0.0f, 3.0f);
    fv_set_view("E:\\Projects\\Game\\Textures", 5.0f, 5.0f);

    r = fv_resolve("C:\\Users\\Test\\Pictures");
    CHECK(CLOSE_F(r.state.zv, 4.5f) && r.own_view && r.diff_default);
    r = fv_resolve("C:\\Users\\Test\\Pictures\\2026\\Trip");
    CHECK(CLOSE_F(r.state.zv, 4.5f) && !r.own_view && r.diff_default);
    /* Prefix boundary: Pictures must NOT leak into PicturesBackup or Pic */
    r = fv_resolve("C:\\Users\\Test\\PicturesBackup");
    CHECK(CLOSE_F(r.state.zv, 3.0f) && !r.own_view && !r.diff_default);
    r = fv_resolve("C:\\Users\\Test\\Pic");
    CHECK(CLOSE_F(r.state.zv, 3.0f) && !r.own_view);

    /* Project tree inherits Details; Textures subfolder overrides back to Extra Large */
    r = fv_resolve("E:\\Projects\\Game\\src\\core");
    CHECK(CLOSE_F(r.state.zv, 0.0f) && !r.own_view && r.diff_default);
    r = fv_resolve("E:\\Projects\\Game\\Textures\\UI");
    CHECK(CLOSE_F(r.state.zv, 5.0f) && !r.own_view && r.diff_default);
    r = fv_resolve("E:\\Projects\\Game");
    CHECK(CLOSE_F(r.state.zv, 0.0f) && !r.own_view && r.diff_default);

    /* Canonicalization: case, slashes, trailing backslash, dot segments map to one entry */
    int before = fv_entry_count();
    fv_set_view("e:/projects/", 1.0f, 3.0f);
    CHECK(fv_entry_count() == before);
    r = fv_resolve("E:\\Projects\\Sub\\..\\Child");
    CHECK(CLOSE_F(r.state.zv, 1.0f));

    /* Drive root ancestor */
    fv_set_view("D:\\", 2.0f, 2.0f);
    r = fv_resolve("D:\\Alpha\\Beta");
    CHECK(CLOSE_F(r.state.zv, 2.0f) && !r.own_view);
    r = fv_resolve("C:\\Alpha\\Beta");
    CHECK(CLOSE_F(r.state.zv, 3.0f));

    /* 3. Independent sort & view inheritance */
    fv_set_sort("C:\\Users\\Test\\Downloads", FS_SORT_MODIFIED, true);
    r = fv_resolve("C:\\Users\\Test\\Downloads");
    CHECK(CLOSE_F(r.state.zv, 3.0f) && !r.own_view && r.own_sort && r.state.sort_key == FS_SORT_MODIFIED && r.state.sort_desc && r.diff_default);

    fv_set_sort("E:\\Projects\\Builds", FS_SORT_SIZE, true);
    r = fv_resolve("E:\\Projects\\Builds");
    CHECK(CLOSE_F(r.state.zv, 1.0f) && !r.own_view && r.own_sort && r.state.sort_key == FS_SORT_SIZE && r.state.sort_desc);

    /* 4. Special places (@1 Recent, @2 Starred, @3 Trash) */
    r = fv_resolve("@1");
    CHECK(CLOSE_F(r.state.zv, 3.0f) && r.state.sort_key == FS_SORT_MODIFIED && r.state.sort_desc && !r.own_view && !r.own_sort && !r.diff_default);
    r = fv_resolve("@3");
    CHECK(r.state.sort_key == FS_SORT_MODIFIED && r.state.sort_desc && !r.diff_default);
    fv_set_view("@1", 0.0f, 3.0f);
    r = fv_resolve("@1");
    CHECK(CLOSE_F(r.state.zv, 0.0f) && r.own_view && r.diff_default);
    /* Set as Default from @1 updates global view default without replacing normal folders' Name-asc sort */
    fv_set_as_default("@1", r.state);
    fv_state def = fv_defaults();
    CHECK(CLOSE_F(def.zv, 0.0f) && def.sort_key == FS_SORT_NAME && !def.sort_desc);
    /* Downloads only overrode sort, so it picks up the new global default view (0.0) while keeping Modified-desc sort */
    r = fv_resolve("C:\\Users\\Test\\Downloads");
    CHECK(CLOSE_F(r.state.zv, 0.0f) && r.state.sort_key == FS_SORT_MODIFIED && r.state.sort_desc);
    /* Pictures kept its explicit 4.5 view */
    r = fv_resolve("C:\\Users\\Test\\Pictures");
    CHECK(CLOSE_F(r.state.zv, 4.5f) && r.own_view);

    /* 5. Child overriding back to global default must keep its override so parent does not shadow it */
    fv_set_view("C:\\Users\\Test\\Pictures\\ListSub", 0.0f, 3.0f);
    r = fv_resolve("C:\\Users\\Test\\Pictures\\ListSub");
    CHECK(CLOSE_F(r.state.zv, 0.0f) && r.own_view && !r.diff_default);
    /* Resetting ListSub falls back to parent Pictures (4.5) */
    r = fv_reset("C:\\Users\\Test\\Pictures\\ListSub");
    CHECK(CLOSE_F(r.state.zv, 4.5f) && !r.own_view && r.diff_default);

    /* 6. Persian UTF-8 folder names + persistence across restart */
    const char *fa_parent = "E:\\\xD9\xBE\xD8\xB1\xD9\x88\xDA\x98\xD9\x87\xE2\x80\x8C\xD9\x87\xD8\xA7\\\xD8\xAA\xD8\xB5\xD8\xA7\xD9\x88\xDB\x8C\xD8\xB1";
    const char *fa_child = "E:\\\xD9\xBE\xD8\xB1\xD9\x88\xDA\x98\xD9\x87\xE2\x80\x8C\xD9\x87\xD8\xA7\\\xD8\xAA\xD8\xB5\xD8\xA7\xD9\x88\xDB\x8C\xD8\xB1\\\xD8\xB9\xDA\xA9\xD8\xB3";
    fv_set_view(fa_parent, 4.25f, 4.25f);
    fv_set_sort(fa_parent, FS_SORT_TYPE, false);
    fv_set_sidebar_w(312);
    fv_flush();

    /* Verify view.txt keeps backwards-compatible line 1 ("view-v2 <zv> <icon> <sidebar_w>") */
    wchar_t vpath[FS_PATH_MAX], fpath[FS_PATH_MAX];
    swprintf_s(vpath, FS_PATH_MAX, L"%s\\view.txt", cfgdir);
    swprintf_s(fpath, FS_PATH_MAX, L"%s\\folder-views.txt", cfgdir);
    FILE *vf = _wfopen(vpath, L"rb");
    CHECK(vf != NULL);
    if (vf) {
        char line[128] = "";
        CHECK(fgets(line, sizeof line, vf) != NULL);
        float z = 0, ic = 0; int sw = 0;
        CHECK(sscanf(line, "view-v2 %f %f %d", &z, &ic, &sw) == 3 && CLOSE_F(z, 0.0f) && sw == 312);
        fclose(vf);
    }

    /* Full reload from disk */
    fv_load(&sb);
    CHECK(sb == 312);
    r = fv_resolve(fa_child);
    CHECK(CLOSE_F(r.state.zv, 4.25f) && r.state.sort_key == FS_SORT_TYPE && !r.state.sort_desc && !r.own_view);
    r = fv_resolve("C:\\Users\\Test\\Pictures\\Album");
    CHECK(CLOSE_F(r.state.zv, 4.5f));
    r = fv_resolve("E:\\Projects\\Builds");
    CHECK(CLOSE_F(r.state.zv, 1.0f) && r.state.sort_key == FS_SORT_SIZE && r.state.sort_desc);

    /* 7. CLI override does not clobber persisted view.txt and allows explicit save back to persisted value */
    fv_override_default(3.0f, 3.0f);
    fv_set_view("C:\\CliTest", 0.0f, 3.0f);   /* matches persisted default 0.0, differs from active CLI 3.0 -> must persist! */
    r = fv_resolve("C:\\CliTest");
    CHECK(CLOSE_F(r.state.zv, 0.0f) && r.own_view);
    fv_flush();
    fv_load(&sb);
    CHECK(CLOSE_F(fv_defaults().zv, 0.0f));

    /* 8. Malformed + NaN + overlong lines in folder-views.txt are skipped whole without losing later valid lines */
    char big[6000];
    strcpy(big, "fv-v1\n1 4.000 4.000 0 0\t");
    memset(big + strlen(big), 'x', 5000);
    big[5022] = '\n';
    strcpy(big + 5023, "bad line here\n1 nan 3.000 0 0\tC:\\NanBad\n1 2.500 2.500 0 0\tC:\\Survived\n");
    write_file(fpath, big);
    fv_load(&sb);
    CHECK(!fv_resolve("C:\\NanBad").own_view);
    r = fv_resolve("C:\\Survived");
    CHECK(CLOSE_F(r.state.zv, 2.5f) && r.own_view);

    /* Returning from Large back to Details matching global Details drops own_view despite different last_icon_v */
    fv_set_view("C:\\Bounce", 4.0f, 4.0f);
    CHECK(fv_resolve("C:\\Bounce").own_view);
    fv_set_view("C:\\Bounce", 0.0f, 4.0f);
    CHECK(!fv_resolve("C:\\Bounce").own_view);
    /* Control characters in path are rejected */
    int cnt_before = fv_entry_count();
    fv_set_view("C:\\Bad\nPath", 4.0f, 4.0f);
    fv_set_view("C:\\Bad\tPath", 4.0f, 4.0f);
    CHECK(fv_entry_count() == cnt_before);

    /* 9. LRU cap at 512 entries + read-side revisit preserves recently opened folder */
    fv_clear_all();
    for (int i = 0; i < 512; i++) {
        char p[64];
        snprintf(p, sizeof p, "C:\\Cap\\f%04d", i);
        fv_set_view(p, 4.0f, 4.0f);
    }
    fv_flush();
    fv_load(&sb);
    CHECK(fv_entry_count() == 512);
    /* Revisit f0000, save new f0512, then revisit f0000 again in the same unsaved batch:
     * coalescing moves f0000 after f0512, and f0000 must STILL survive while f0001 evicts. */
    CHECK(fv_resolve("C:\\Cap\\f0000").own_view);
    fv_set_view("C:\\Cap\\f0512", 4.5f, 4.5f);
    CHECK(fv_resolve("C:\\Cap\\f0000").own_view);
    fv_flush();
    fv_load(&sb);
    CHECK(fv_entry_count() == 512);
    CHECK(fv_resolve("C:\\Cap\\f0000").own_view);
    CHECK(!fv_resolve("C:\\Cap\\f0001").own_view);
    CHECK(fv_resolve("C:\\Cap\\f0002").own_view);
    CHECK(fv_resolve("C:\\Cap\\f0512").own_view);

    /* Saturated batch: persist 512 entries, resolve all 512 in order, save f0512, then revisit f0001:
     * f0001 must survive while f0000 (oldest by final recency) is evicted. */
    fv_clear_all();
    DeleteFileW(fpath);
    for (int i = 0; i < 512; i++) {
        char p[64];
        snprintf(p, sizeof p, "C:\\Sat\\f%04d", i);
        fv_set_view(p, 4.0f, 4.0f);
    }
    fv_flush();
    fv_load(&sb);
    for (int i = 0; i < 512; i++) {
        char p[64];
        snprintf(p, sizeof p, "C:\\Sat\\f%04d", i);
        CHECK(fv_resolve(p).own_view);
    }
    fv_set_view("C:\\Sat\\f0512", 4.5f, 4.5f);
    CHECK(fv_resolve("C:\\Sat\\f0001").own_view);
    fv_flush();
    fv_load(&sb);
    CHECK(fv_entry_count() == 512);
    CHECK(!fv_resolve("C:\\Sat\\f0000").own_view);
    CHECK(fv_resolve("C:\\Sat\\f0001").own_view);
    CHECK(fv_resolve("C:\\Sat\\f0512").own_view);

    check_icon_settings(vpath, appdata);

    /* 10. Both processes load empty APPDATA before either writes. Each order
       proves the second writer preserves the other process's fields. */
    check_writer_merge(vpath, fpath, false);
    check_writer_merge(vpath, fpath, true);

    rm_tree(appdata);
    if (fails) { fprintf(stderr, "%d checks failed\n", fails); return 1; }
    puts("PASS folderview: defaults, per-folder view/sort, inheritance, Reset, Persian, CLI override, LRU, file icon persistence and mutex failure, two-process merge in both orders");
    return 0;
}
