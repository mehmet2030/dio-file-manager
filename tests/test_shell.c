#define COBJMACROS
#define DFM_INTERNAL
#include "ops.h"
#include "shell.h"
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s (Win32 %lu)\n", __LINE__, #x, GetLastError()); exit(1); } } while (0)
#define NO_ASSOC HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)

static BOOL execute_ok = TRUE;
static DWORD execute_error;
static HRESULT chooser_result;
static unsigned executes, choosers;
static wchar_t chosen[MAX_PATH];

/* Deliberately never call either launching API, including when NO_UI is set. */
BOOL WINAPI shell_test_execute(SHELLEXECUTEINFOW *info) {
    CHECK(info->fMask & SEE_MASK_FLAG_NO_UI);
    CHECK(!wcscmp(info->lpVerb, L"open"));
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

static void shortcut(const wchar_t *path, const wchar_t *target) {
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    CHECK(SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link)));
    CHECK(SUCCEEDED(IShellLinkW_SetPath(link, target)));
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

int main(void) {
    wchar_t *root = dfm_wide(DFM_TEST_WORK), folder[MAX_PATH], name[64];
    CHECK(root);
    CHECK(swprintf_s(folder, _countof(folder), L"%s\\shell-%lu-%llu", root,
                     GetCurrentProcessId(), GetTickCount64()) > 0);
    CHECK(CreateDirectoryW(folder, NULL));
    free(root);
    CHECK(SUCCEEDED(OleInitialize(NULL)));
    CHECK(swprintf_s(name, _countof(name), L"unknown.dfm-noassoc-%lu", GetCurrentProcessId()) > 0);
    wchar_t *unknown = dfm_join(folder, name), *extensionless = dfm_join(folder, L"extensionless"),
            *missing = dfm_join(folder, L"missing.dfm-noassoc"), *link = dfm_join(folder, L"target.lnk"),
            *broken = dfm_join(folder, L"broken.lnk"), *txt = dfm_join(folder, L"associated.txt");
    CHECK(unknown && extensionless && missing && link && broken && txt);
    touch(unknown); touch(extensionless); touch(txt);
    shortcut(link, unknown); shortcut(broken, missing);
    probe("unregistered extension", unknown, NO_ASSOC, unknown);
    probe("extensionless", extensionless, NO_ASSOC, extensionless);
    probe("missing file", missing, HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), NULL);
    probe("shortcut to unassociated file", link, NO_ASSOC, unknown);
    probe("broken shortcut", broken, HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), NULL);

    char *path = dfm_utf8(txt), *absent = dfm_utf8(missing), *directory = dfm_utf8(folder);
    CHECK(path && absent && directory);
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
