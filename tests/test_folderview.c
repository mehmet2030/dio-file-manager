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

int main(void) {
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

    /* 9. LRU cap at 512 entries: adding 520 evicts oldest 8 and keeps newest 512 */
    fv_clear_all();
    for (int i = 0; i < 520; i++) {
        char p[64];
        snprintf(p, sizeof p, "C:\\Cap\\f%04d", i);
        fv_set_view(p, 4.0f, 4.0f);
    }
    CHECK(fv_entry_count() == 512);
    CHECK(!fv_resolve("C:\\Cap\\f0000").own_view);
    CHECK(!fv_resolve("C:\\Cap\\f0007").own_view);
    CHECK(fv_resolve("C:\\Cap\\f0008").own_view);
    CHECK(fv_resolve("C:\\Cap\\f0519").own_view);
    fv_flush();

    rm_tree(appdata);
    if (fails) { fprintf(stderr, "%d checks failed\n", fails); return 1; }
    puts("PASS folderview: defaults, per-folder view/sort, inheritance, prefix bounds, Reset, Set as Default, Persian, CLI override, malformed lines, LRU cap");
    return 0;
}
