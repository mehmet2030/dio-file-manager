#define COBJMACROS
#define DFM_INTERNAL
#include "ops.h"
#include "shell.h"
#include "clip.h"
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef DFM_SHELL_TEST
BOOL WINAPI shell_test_execute(SHELLEXECUTEINFOW *info);
HRESULT WINAPI shell_test_chooser(HWND owner, const OPENASINFO *info);
DWORD WINAPI shell_test_attributes(LPCWSTR path);
HANDLE WINAPI shell_test_find(LPCWSTR path, LPWIN32_FIND_DATAW data);
HANDLE WINAPI shell_test_follow(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                                DWORD creation, DWORD flags, HANDLE template_file);
HRESULT WINAPI shell_test_association(ASSOCF flags, ASSOCSTR kind, LPCWSTR ext, LPCWSTR verb, LPWSTR out, DWORD *size);
#define ShellExecuteExW shell_test_execute
#define SHOpenWithDialog shell_test_chooser
#define GetFileAttributesW shell_test_attributes
#define FindFirstFileW shell_test_find
#define CreateFileW shell_test_follow
#define AssocQueryStringW shell_test_association
#endif

/* Private-desktop checks must not activate a broker on the user's desktop. */
static HRESULT test_launch(const wchar_t *setting, const wchar_t *args, const wchar_t *dir) {
    wchar_t command[32768];
    DWORD n = GetEnvironmentVariableW(setting, command, 32768);
    STARTUPINFOW si = {sizeof(si)}; PROCESS_INFORMATION pi = {0};
    if (!n) return S_FALSE;
    if (n >= 32768 || wcslen(args) + n + 2 >= 32768) return E_INVALIDARG;
    wcscat_s(command, 32768, L" "); wcscat_s(command, 32768, args);
    if (!CreateProcessW(NULL, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, dir, &si, &pi))
        return HRESULT_FROM_WIN32(GetLastError());
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return S_OK;
}

/* Test mode without a stand-in: opening a file only writes this log. Checks never start an app on the owner's
 * desktop, where "Pick an app" and Notepad windows from every run piled up. */
static const char *test_log;
void shell_test_log(const char *path) { test_log = path; }
static BOOL logged(const char *verb, const char *path) {
    FILE *f;
    if (!test_log) return FALSE;
    if (!fopen_s(&f, test_log, "a") && f) { fprintf(f, "%s\t%s\n", verb, path); fclose(f); }
    return TRUE;
}

static HRESULT quiet_cancel(HRESULT hr) {
    return hr == E_ABORT || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? S_FALSE : hr;
}

static HRESULT execute(HWND owner, const wchar_t *path, const wchar_t *verb, ULONG mask) {
    SHELLEXECUTEINFOW info = { sizeof(info) };
    info.hwnd = owner; info.lpFile = path; info.lpVerb = verb;
    info.nShow = SW_SHOWNORMAL; info.fMask = mask | SEE_MASK_FLAG_NO_UI;
    if (ShellExecuteExW(&info)) return S_OK;
    DWORD err = GetLastError();
    return err ? quiet_cancel(HRESULT_FROM_WIN32(err)) : E_FAIL;
}

static HRESULT attributes(const char *path, const wchar_t *wide, DWORD *attrs) {
    wchar_t *extended = NULL;
    if (wcslen(wide) >= MAX_PATH - 12) {
        extended = dfm_wide_long(path);
        if (!extended) return HRESULT_FROM_WIN32(GetLastError());
        wide = extended;
    }
    *attrs = GetFileAttributesW(wide);
    HRESULT hr = S_OK;
    if (*attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        hr = err ? HRESULT_FROM_WIN32(err) : E_FAIL;
    } else if ((*attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) == FILE_ATTRIBUTE_REPARSE_POINT) {
        WIN32_FIND_DATAW data;
        HANDLE find = FindFirstFileW(wide, &data);
        if (find == INVALID_HANDLE_VALUE) {
            DWORD err = GetLastError();
            hr = err ? HRESULT_FROM_WIN32(err) : E_FAIL;
        } else {
            FindClose(find);
            /* App execution aliases and cloud placeholders must reach the Shell without opening them here. */
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && data.dwReserved0 == IO_REPARSE_TAG_SYMLINK) {
                HANDLE file = CreateFileW(wide, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          NULL, OPEN_EXISTING, 0, NULL);
                if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
                else {
                    DWORD err = GetLastError();
                    if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED)
                        hr = err ? HRESULT_FROM_WIN32(err) : E_FAIL;
                }
            }
        }
    }
    free(extended);
    return hr;
}

static HRESULT association(const wchar_t *path) {
    const wchar_t *ext = PathFindExtensionW(path);
    static const ASSOCSTR handlers[] = {ASSOCSTR_COMMAND, ASSOCSTR_DELEGATEEXECUTE, ASSOCSTR_DROPTARGET, ASSOCSTR_APPID};
    if (*ext) for (size_t i = 0; i < _countof(handlers); i++) {
        DWORD size = 0;
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, handlers[i], ext, NULL, NULL, &size)) && size > 1)
            return S_OK;
    }
    return HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION);
}

static HRESULT link_association(const wchar_t *path, char **target) {
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link);
    if (FAILED(hr)) return hr;
    hr = IShellLinkW_QueryInterface(link, &IID_IPersistFile, (void **)&file);
    if (SUCCEEDED(hr)) {
        hr = IPersistFile_Load(file, path, STGM_READ);
        if (SUCCEEDED(hr)) for (int attempt = 0; attempt < 2; attempt++) {
            wchar_t resolved[2048] = {0};
            DWORD attrs;
            hr = IShellLinkW_GetPath(link, resolved, (int)_countof(resolved), NULL, 0);
            if (FAILED(hr) || !resolved[0]) break;   /* Shell namespace and advertised shortcuts can lack a path. */
            *target = dfm_utf8(resolved);
            if (!*target) { hr = HRESULT_FROM_WIN32(GetLastError()); break; }
            hr = attributes(*target, resolved, &attrs);
            if (SUCCEEDED(hr)) { if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) hr = association(resolved); break; }
            if (attempt || (hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && hr != HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))) break;
            if (IShellLinkW_Resolve(link, NULL, MAKELONG(SLR_NO_UI | SLR_NOUPDATE, 500)) != S_OK) break;
            free(*target); *target = NULL;
        }
        IPersistFile_Release(file);
    }
    IShellLinkW_Release(link);
    return hr;
}

static HRESULT check_association(const char *path, const wchar_t *wide, char **target) {
    DWORD attrs;
    HRESULT hr = attributes(path, wide, &attrs);
    if (FAILED(hr) || (attrs & FILE_ATTRIBUTE_DIRECTORY)) return hr;
    return _wcsicmp(PathFindExtensionW(wide), L".lnk") ? association(wide) : link_association(wide, target);
}

HRESULT shell_open_no_fallback(HWND owner, const char *path, char **target) {
    wchar_t *w = dfm_wide(path);
    HRESULT hr = S_OK;
    *target = NULL;
    if (!w) return HRESULT_FROM_WIN32(GetLastError());
    /* NO_UI suppresses error boxes. Windows can still broker a chooser for an unknown type. */
    BOOL url = PathIsURLW(w);
    if (!url && (!test_log || GetEnvironmentVariableW(L"DFM_TEST_OPEN_ASSOC", NULL, 0)))
        hr = check_association(path, w, target);
    if (SUCCEEDED(hr)) {
        wchar_t args[32768];
        _snwprintf_s(args, 32768, _TRUNCATE, L"\"%s\"", w);
        hr = test_launch(L"DFM_TEST_OPEN", args, NULL);
        if (hr == S_FALSE) hr = logged("open", path) ? S_OK : execute(owner, w, NULL, 0);
    }
    if (hr == HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION) && !*target && !url && !_wcsicmp(PathFindExtensionW(w), L".lnk"))
        hr = HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
    free(w);
    if (hr != HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)) { free(*target); *target = NULL; }
    return quiet_cancel(hr);
}

HRESULT shell_open(HWND owner, const char *path) {
    char *target;
    HRESULT hr = shell_open_no_fallback(owner, path, &target);
    if (hr == HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)) hr = shell_open_with(owner, target ? target : path);
    free(target);
    return hr;
}

HRESULT shell_properties(HWND owner, const char *path) {
    wchar_t *w = dfm_wide(path);
    if (!w) return HRESULT_FROM_WIN32(GetLastError());
    HRESULT hr = execute(owner, w, L"properties", SEE_MASK_INVOKEIDLIST);
    free(w);
    return hr;
}

HRESULT shell_open_with(HWND owner, const char *path) {
    wchar_t *w = dfm_wide(path);
    OPENASINFO info = {0}; DWORD attrs;
    if (!w) return HRESULT_FROM_WIN32(GetLastError());
    HRESULT hr = attributes(path, w, &attrs);
    if (FAILED(hr) || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        free(w);
        return FAILED(hr) ? hr : HRESULT_FROM_WIN32(ERROR_DIRECTORY);
    }
    wchar_t args[32768];
    _snwprintf_s(args, 32768, _TRUNCATE, L"\"%s\"", w);
    BOOL test_mode = logged("open-with", path);
    hr = test_launch(L"DFM_TEST_OPEN_WITH", args, NULL);
    if (hr != S_FALSE) { free(w); return hr; }
    if (test_mode) { free(w); return S_OK; }
    info.pcszFile = w; info.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_EXEC;
    hr = SHOpenWithDialog(owner, &info); free(w); return quiet_cancel(hr);
}
HRESULT shell_terminal(const char *folder) {
    wchar_t *w = dfm_wide(folder), *cmd, *terminal_dir, wt[MAX_PATH], comspec[32768];
    STARTUPINFOW si = {sizeof(si)}; PROCESS_INFORMATION pi = {0};
    BOOL ok; size_t n;
    if (!w) return HRESULT_FROM_WIN32(GetLastError());
    if (GetFileAttributesW(w) == INVALID_FILE_ATTRIBUTES) { free(w); return HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND); }
    n = wcslen(w) + MAX_PATH + 32; cmd = malloc(n * sizeof(wchar_t));
    terminal_dir = dfm_join(w, L".");
    if (!cmd || !terminal_dir) { free(cmd); free(terminal_dir); free(w); return E_OUTOFMEMORY; }
    _snwprintf_s(cmd, n, _TRUNCATE, L"-d \"%s\"", terminal_dir);
    { wchar_t ms[16];   /* test mode: rehearse a slow process start, as on a busy computer */
      DWORD got = GetEnvironmentVariableW(L"DFM_TEST_TERMINAL_DELAY_MS", ms, 16);
      if (got && got < 16) Sleep((DWORD)_wtoi(ms)); }
    HRESULT test = test_launch(L"DFM_TEST_TERMINAL", cmd, w);
    if (test != S_FALSE) { free(cmd); free(terminal_dir); free(w); return test; }
    if (SearchPathW(NULL, L"wt.exe", NULL, MAX_PATH, wt, NULL)) {
        /* The launcher is hidden. Windows Terminal creates the requested GUI. */
        _snwprintf_s(cmd, n, _TRUNCATE, L"\"%s\" -d \"%s\"", wt, terminal_dir);
        ok = CreateProcessW(wt, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, w, &si, &pi);
    } else ok = FALSE;
    if (!ok) {
        DWORD len = GetEnvironmentVariableW(L"COMSPEC", comspec, 32768);
        if (!len || len >= 32768) wcscpy_s(comspec, 32768, L"C:\\Windows\\System32\\cmd.exe");
        /* A visible console is the requested terminal, never a helper console. */
        ok = CreateProcessW(comspec, NULL, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, w, &si, &pi);
    }
    { DWORD error = GetLastError(); free(cmd); free(terminal_dir); free(w);
      if (!ok) return HRESULT_FROM_WIN32(error); }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return S_OK;
}
HRESULT shell_copy_path(HWND owner, const char *path) {
    wchar_t *w = dfm_wide(path); HGLOBAL data; void *p; DWORD error = 0;
    if (!w) return HRESULT_FROM_WIN32(GetLastError());
    data = GlobalAlloc(GMEM_MOVEABLE, (wcslen(w) + 1) * sizeof(wchar_t));
    if (!data) { free(w); return E_OUTOFMEMORY; }
    p = GlobalLock(data);
    if (!p) { free(w); GlobalFree(data); return E_OUTOFMEMORY; }
    memcpy(p, w, (wcslen(w) + 1) * sizeof(wchar_t)); GlobalUnlock(data); free(w);
    if (!clip_open(owner)) error = GetLastError();
    else {
        if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, data)) error = GetLastError();
        else data = NULL;
        CloseClipboard();
    }
    if (data) GlobalFree(data);
    return error ? HRESULT_FROM_WIN32(error) : S_OK;
}
