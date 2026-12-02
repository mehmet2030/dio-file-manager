#define COBJMACROS
#define DFM_INTERNAL
#include "ops.h"
#include "shell.h"
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s (Win32 %lu)\n", __LINE__, #x, GetLastError()); exit(1); } } while (0)
#define NO_ASSOC HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)

static BOOL execute_ok = TRUE;
static DWORD execute_error;
static HRESULT chooser_result;
static unsigned executes, choosers;
static wchar_t chosen[MAX_PATH];
static BOOL real_associations;
static DWORD reparse_tag;
static DWORD follow_error;
static unsigned alias_tags;

/* Windows 11 probe results. Developer and CI machines can have different registered apps. */
static const struct { const wchar_t *leaf; ASSOCSTR handler; } types[] = {
    {L"sample.txt", ASSOCSTR_COMMAND}, {L"sample.jpg", ASSOCSTR_DELEGATEEXECUTE},
    {L"sample.png", ASSOCSTR_DELEGATEEXECUTE}, {L"sample.webp", ASSOCSTR_DELEGATEEXECUTE},
    {L"sample.heic", ASSOCSTR_DELEGATEEXECUTE}, {L"sample.mp4", ASSOCSTR_DELEGATEEXECUTE},
    {L"sample.exe", ASSOCSTR_COMMAND}, {L"sample.bat", ASSOCSTR_COMMAND},
    {L"sample.cmd", ASSOCSTR_COMMAND}, {L"sample.com", ASSOCSTR_COMMAND},
    {L"sample.msi", ASSOCSTR_COMMAND}, {L"sample.url", ASSOCSTR_COMMAND},
    {L"sample.aiff", ASSOCSTR_COMMAND}, {L"sample.iso", ASSOCSTR_COMMAND},
    {L"sample.dll", 0}, {L"sample.sys", 0}, {L"sample.dfm-noassoc-probe", 0}, {L"README", 0}
};

HRESULT WINAPI shell_test_association(ASSOCF flags, ASSOCSTR kind, LPCWSTR ext, LPCWSTR verb, LPWSTR out, DWORD *size) {
    CHECK(flags == ASSOCF_INIT_IGNOREUNKNOWN && verb == NULL);
    if (real_associations) return AssocQueryStringW(flags, kind, ext, verb, out, size);
    CHECK(out == NULL);
    for (size_t i = 0; i < _countof(types); i++) if (!wcscmp(ext, PathFindExtensionW(types[i].leaf))) {
        if (kind == types[i].handler || (kind == ASSOCSTR_PROGID && (!wcscmp(ext, L".dll") || !wcscmp(ext, L".sys")))) {
            *size = 10;
            return S_FALSE;
        }
    }
    return NO_ASSOC;
}

DWORD WINAPI shell_test_attributes(LPCWSTR path) {
    DWORD attrs = GetFileAttributesW(path);
    return reparse_tag ? attrs | FILE_ATTRIBUTE_REPARSE_POINT : attrs;
}

HANDLE WINAPI shell_test_find(LPCWSTR path, LPWIN32_FIND_DATAW data) {
    HANDLE find = FindFirstFileW(path, data);
    if (find != INVALID_HANDLE_VALUE) {
        if (reparse_tag) {
            data->dwFileAttributes |= FILE_ATTRIBUTE_REPARSE_POINT;
            data->dwReserved0 = reparse_tag;
        }
        if ((data->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && data->dwReserved0 == IO_REPARSE_TAG_APPEXECLINK)
            alias_tags++;
    }
    return find;
}

HANDLE WINAPI shell_test_follow(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                                DWORD creation, DWORD flags, HANDLE template_file) {
    CHECK(access == 0 && share == (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE));
    CHECK(creation == OPEN_EXISTING && !(flags & FILE_FLAG_OPEN_REPARSE_POINT));
    if (!follow_error) return CreateFileW(path, access, share, security, creation, flags, template_file);
    SetLastError(follow_error);
    return INVALID_HANDLE_VALUE;
}

/* Deliberately never call either launching API, including when NO_UI is set. */
BOOL WINAPI shell_test_execute(SHELLEXECUTEINFOW *info) {
    CHECK(info->fMask & SEE_MASK_FLAG_NO_UI);
    CHECK(info->lpVerb == NULL);  /* For AIFF and ISO this leaves Play and mount to the Shell. */
    executes++;
    SetLastError(execute_error);
    return execute_ok;
}

HRESULT WINAPI shell_test_chooser(HWND owner, const OPENASINFO *info) {
    (void)owner;
    choosers++;
    CHECK(info->oaifInFlags & OAIF_EXEC);
    CHECK(!wcscpy_s(chosen, _countof(chosen), info->pcszFile));
    return chooser_result;
}

static void touch(const wchar_t *path) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(CloseHandle(h));
}

static void shortcut(const wchar_t *path, const wchar_t *target, BOOL no_tracking) {
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    CHECK(SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link)));
    CHECK(SUCCEEDED(IShellLinkW_SetPath(link, target)));
    if (no_tracking) {
        IShellLinkDataList *data = NULL;
        CHECK(SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IShellLinkDataList, (void **)&data)));
        /* Remove the TrackerDataBlock so real local search can run without the tracking service. */
        CHECK(SUCCEEDED(IShellLinkDataList_RemoveDataBlock(data, 0xA0000003)));
        IShellLinkDataList_Release(data);
    }
    CHECK(SUCCEEDED(IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&file)));
    CHECK(SUCCEEDED(IPersistFile_Save(file, path, TRUE)));
    IPersistFile_Release(file);
    IShellLinkW_Release(link);
}

static void probe(const char *label, const wchar_t *path, HRESULT expected, const wchar_t *choice) {
    char *utf8 = dfm_utf8(path), *target;
    unsigned open_before = executes, choose_before = choosers;
    CHECK(utf8);
    HRESULT hr = shell_open_no_fallback(NULL, utf8, &target);
    printf("%s preflight: HRESULT 0x%08lX, Win32 %u\n", label, (unsigned long)hr, HRESULT_CODE(hr));
    CHECK(hr == expected && executes == open_before && choosers == choose_before);
    if (choice && wcscmp(path, choice)) {
        wchar_t *resolved = dfm_wide(target);
        CHECK(resolved && !wcscmp(resolved, choice));
        free(resolved);
    } else CHECK(!target);
    free(target);
    CHECK(shell_open(NULL, utf8) == (choice ? S_OK : expected));
    CHECK(executes == open_before && choosers == choose_before + (choice != NULL));
    if (choice) CHECK(!wcscmp(chosen, choice));
    free(utf8);
}

static void check_types(const wchar_t *folder) {
    char *file_types[2] = {0};
    for (size_t i = 0; i < _countof(types); i++) {
        wchar_t *wide = dfm_join(folder, types[i].leaf);
        char *path = dfm_utf8(wide);
        CHECK(wide && path);
        touch(wide);
        printf("Association fixture %s\n", path);
        if (types[i].handler) {
            unsigned before = executes, choices = choosers;
            CHECK(shell_open(NULL, path) == S_OK && executes == before + 1 && choosers == choices);
        } else probe("no handler", wide, NO_ASSOC, wide);
        const wchar_t *ext = PathFindExtensionW(wide);
        if (!wcscmp(ext, L".dll")) file_types[0] = path;
        else if (!wcscmp(ext, L".sys")) file_types[1] = path;
        else { CHECK(DeleteFileW(wide)); free(path); }
        free(wide);
    }
    unsigned before = executes, choices = choosers;
    for (size_t i = 0; i < _countof(file_types); i++) {
        char *target;
        CHECK(file_types[i] && shell_open_no_fallback(NULL, file_types[i], &target) == NO_ASSOC && !target);
        wchar_t *wide = dfm_wide(file_types[i]);
        CHECK(wide && DeleteFileW(wide));
        free(wide); free(file_types[i]);
    }
    CHECK(executes == before && choosers == choices);
}

static void check_dangling(const wchar_t *folder, const wchar_t *missing, const wchar_t *file, const char *path) {
    wchar_t *symlink = dfm_join(folder, L"dangling.dfm-noassoc");
    CHECK(symlink);
    if (CreateSymbolicLinkW(symlink, missing, SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        char *utf8 = dfm_utf8(symlink);
        CHECK(utf8);
        probe("dangling NTFS symlink", symlink, HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), NULL);
        unsigned choices = choosers;
        CHECK(shell_open_with(NULL, utf8) == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && choosers == choices);
        CHECK(DeleteFileW(symlink));
        free(utf8);
    } else printf("Unprivileged CreateSymbolicLinkW unavailable (Win32 %lu). Exercising the reparse seam.\n", GetLastError());
    free(symlink);
    const DWORD missing_errors[] = {ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND, ERROR_CANT_ACCESS_FILE};
    reparse_tag = IO_REPARSE_TAG_SYMLINK;
    for (size_t i = 0; i < _countof(missing_errors); i++) {
        follow_error = missing_errors[i];
        HRESULT hr = HRESULT_FROM_WIN32(follow_error);
        probe("reparse target failure", file, hr, NULL);
        unsigned choices = choosers;
        CHECK(shell_open_with(NULL, path) == hr && choosers == choices);
    }
    const DWORD reachable_errors[] = {ERROR_SHARING_VIOLATION, ERROR_ACCESS_DENIED};
    for (size_t i = 0; i < _countof(reachable_errors); i++) {
        follow_error = reachable_errors[i];
        unsigned before = executes, choices = choosers;
        CHECK(shell_open(NULL, path) == S_OK && executes == before + 1 && choosers == choices);
        CHECK(shell_open_with(NULL, path) == S_OK && choosers == choices + 1);
    }
    follow_error = 0;
    reparse_tag = 0;
}

static void check_alias_open(const wchar_t *path) {
    char *utf8 = dfm_utf8(path);
    unsigned open_before = executes, choose_before = choosers, tags_before = alias_tags;
    CHECK(utf8 && shell_open(NULL, utf8) == S_OK);
    CHECK(executes == open_before + 1 && choosers == choose_before && alias_tags == tags_before + 1);
    free(utf8);
}

static void check_aliases(const wchar_t *folder, const wchar_t *fixture) {
    reparse_tag = IO_REPARSE_TAG_APPEXECLINK;
    follow_error = ERROR_CANT_ACCESS_FILE;
    check_alias_open(fixture);
    follow_error = 0;
    reparse_tag = 0;
    puts("PASS app execution alias seam");

    wchar_t local[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, _countof(local));
    if (n && n < _countof(local)) {
        wchar_t *apps = dfm_join(local, L"Microsoft\\WindowsApps");
        CHECK(apps);
        wchar_t *pattern = dfm_join(apps, L"*.exe");
        CHECK(pattern);
        WIN32_FIND_DATAW data;
        HANDLE find = FindFirstFileW(pattern, &data);
        wchar_t *alias = NULL;
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && data.dwReserved0 == IO_REPARSE_TAG_APPEXECLINK)
                    alias = dfm_join(apps, data.cFileName);
            } while (!alias && FindNextFileW(find, &data));
            FindClose(find);
        }
        free(pattern); free(apps);
        if (alias) {
            wchar_t *link = dfm_join(folder, L"alias.lnk");
            char *path = dfm_utf8(alias);
            CHECK(link && path);
            wchar_t *extended = dfm_wide_long(path);
            CHECK(extended);
            shortcut(link, alias, FALSE);
            check_alias_open(alias);
            check_alias_open(extended);
            check_alias_open(link);
            printf("PASS real WindowsApps alias %ls, extended path and shortcut, launch intercepted\n", PathFindFileNameW(alias));
            CHECK(DeleteFileW(link));
            free(extended); free(path); free(link); free(alias);
            return;
        }
    }
    puts("SKIP real alias: no App Execution Alias in WindowsApps");
}

int main(void) {
    wchar_t *root = dfm_wide(DFM_TEST_WORK), folder[MAX_PATH], name[64];
    CHECK(root);
    CHECK(swprintf_s(folder, _countof(folder), L"%s\\shell-%lu-%llu", root,
                     GetCurrentProcessId(), GetTickCount64()) > 0);
    CHECK(CreateDirectoryW(folder, NULL));
    free(root);
    CHECK(SUCCEEDED(OleInitialize(NULL)));
    real_associations = GetEnvironmentVariableW(L"DFM_TEST_REAL_ASSOC", NULL, 0) != 0;
    check_types(folder);
    executes = choosers = 0;
    CHECK(swprintf_s(name, _countof(name), L"unknown.dfm-noassoc-%lu", GetCurrentProcessId()) > 0);
    wchar_t *unknown = dfm_join(folder, name), *extensionless = dfm_join(folder, L"extensionless"),
            *missing = dfm_join(folder, L"missing.dfm-noassoc"), *link = dfm_join(folder, L"target.lnk"),
            *broken = dfm_join(folder, L"broken.lnk"), *txt = dfm_join(folder, L"associated.txt");
    CHECK(unknown && extensionless && missing && link && broken && txt);
    touch(unknown); touch(extensionless); touch(txt);
    /* Files created in one scheduler tick can share an NTFS creation time. Give the search one match. */
    HANDLE target_file = CreateFileW(unknown, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
    SYSTEMTIME date = {2021, 1, 0, 4};
    FILETIME created;
    CHECK(target_file != INVALID_HANDLE_VALUE && SystemTimeToFileTime(&date, &created));
    CHECK(SetFileTime(target_file, &created, NULL, NULL) && CloseHandle(target_file));
    shortcut(link, unknown, TRUE); shortcut(broken, missing, FALSE);
    probe("unregistered extension", unknown, NO_ASSOC, unknown);
    probe("extensionless", extensionless, NO_ASSOC, extensionless);
    probe("missing file", missing, HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), NULL);
    probe("shortcut to unassociated file", link, NO_ASSOC, unknown);
    ULONGLONG start = GetTickCount64();
    probe("broken shortcut", broken, HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), NULL);
    ULONGLONG elapsed = GetTickCount64() - start;
    printf("Broken shortcut preflight and fallback: %llu ms\n", elapsed);
    CHECK(elapsed < 2000);  /* Two searches at 500 ms each plus setup and scheduling. */
    /* Local search matches the file after an in-place rename with the same extension. */
    CHECK(swprintf_s(name, _countof(name), L"renamed%s", PathFindExtensionW(unknown)) > 0);
    wchar_t *renamed = dfm_join(folder, name);
    CHECK(renamed && MoveFileW(unknown, renamed));
    probe("shortcut to renamed NTFS target with link tracking disabled", link, NO_ASSOC, renamed);
    CHECK(MoveFileW(renamed, unknown));
    free(renamed);

    char *path = dfm_utf8(txt), *absent = dfm_utf8(missing), *directory = dfm_utf8(folder);
    CHECK(path && absent && directory);
    check_dangling(folder, missing, txt, path);
    check_aliases(folder, txt);
    executes = choosers = 0;
    unsigned choices = choosers;
    CHECK(shell_open(NULL, path) == S_OK && executes == 1 && choosers == choices);
    execute_ok = FALSE;
    execute_error = ERROR_GEN_FAILURE;
    CHECK(shell_open(NULL, path) == HRESULT_FROM_WIN32(ERROR_GEN_FAILURE) && choosers == choices);
    execute_error = ERROR_CANCELLED;
    CHECK(shell_open(NULL, path) == S_FALSE && choosers == choices);
    execute_error = (DWORD)E_ABORT;
    CHECK(shell_open(NULL, path) == S_FALSE && choosers == choices);
    execute_error = 0;
    CHECK(shell_open(NULL, path) == E_FAIL && choosers == choices);
    execute_error = ERROR_NO_ASSOCIATION;
    chooser_result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
    CHECK(shell_open(NULL, path) == S_FALSE && choosers == ++choices);
    chooser_result = E_ABORT;
    CHECK(shell_open(NULL, path) == S_FALSE && choosers == ++choices);
    CHECK(shell_open_with(NULL, absent) == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
    CHECK(shell_open_with(NULL, directory) == HRESULT_FROM_WIN32(ERROR_DIRECTORY) && choosers == choices);
    puts("PASS native execution and chooser seams, including cancellation and zero last error");

    wchar_t *files[] = {unknown, extensionless, link, broken, txt};
    for (size_t i = 0; i < _countof(files); i++) { CHECK(DeleteFileW(files[i])); free(files[i]); }
    CHECK(RemoveDirectoryW(folder));
    free(missing); free(path); free(absent); free(directory);
    OleUninitialize();
    return 0;
}
