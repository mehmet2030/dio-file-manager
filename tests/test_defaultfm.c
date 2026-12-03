#include <windows.h>
#include <aclapi.h>
#include <stddef.h>

static BOOL move_for_test(LPCWSTR, LPCWSTR, DWORD);
#define MoveFileExW move_for_test
#include "../src/defaultfm.c"
#undef MoveFileExW

#define check(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s (Windows error %lu)\n", __FILE__, __LINE__, #c, GetLastError()); exit(1); } } while (0)
static bool resident_alive, other_desktop, reject_replace;
static unsigned stops, starts;
static wchar_t launcher[MAX_PATH], work[MAX_PATH], root[200];
static const wchar_t *probe_app;

static DWORD WINAPI probe_swap(LPVOID path) {
    HANDLE gate = install_lock_install(path, 0);
    install_unlock_install(gate);
    return gate != NULL;
}

static void check_swap(bool available) {
    if (!probe_app) return;
    HANDLE worker = CreateThread(NULL, 0, probe_swap, (LPVOID)probe_app, 0, NULL);
    DWORD code;
    check(worker && WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0 && GetExitCodeThread(worker, &code) && code == (DWORD)available);
    CloseHandle(worker);
}

/* These checks use the real file/registry code without starting a resident window. */
bool resident_running(void) { return resident_alive; }
bool resident_on_desktop(void) { return resident_alive && !other_desktop; }
bool resident_release(void) { check_swap(true); return resident_alive; }
void resident_stop(void) { stops++; resident_alive = false; }
void resident_end_bridge(void) {}
void resident_start(const wchar_t *path, const wchar_t *args) {
    (void)args;
    check(GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES);
    starts++;
    resident_alive = true;
}
bool resident_keys_set(const wchar_t *path, const wchar_t *args) { (void)path; (void)args; return true; }
bool resident_keys_restore(void) { check_swap(false); return true; }
bool resident_keys_reset_wine(void) { return true; }
int fs_w_to_u8(const wchar_t *in, char *out, int cap) { return WideCharToMultiByte(CP_UTF8, 0, in, -1, out, cap, NULL, NULL); }
int fs_u8_to_w(const char *in, wchar_t *out, int cap) { return MultiByteToWideChar(CP_UTF8, 0, in, -1, out, cap); }

static BOOL move_for_test(LPCWSTR staged, LPCWSTR path, DWORD flags) {
    if (reject_replace && (flags & MOVEFILE_REPLACE_EXISTING)) {
        check(GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(staged) != INVALID_FILE_ATTRIBUTES);
        SetLastError(ERROR_SHARING_VIOLATION);
        return FALSE;
    }
    return MoveFileExW(staged, path, flags);
}

static void set_string(const wchar_t *path, const wchar_t *name, const wchar_t *value) {
    HKEY k;
    check(!RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL));
    check(dfm_set_string(k, name, value));
    RegCloseKey(k);
}

static bool exists(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }

static void seed(const wchar_t *app) {
    wchar_t p[520];
    HKEY saved;
    for (int i = 0; i < TARGETS; i++) {
        sub(p, classes_base, TARGET[i].path);
        set_string(p, L"", L"saved Explorer command");
    }
    sub(p, state_base, L"Saved");
    check(!RegCreateKeyExW(HKEY_CURRENT_USER, p, 0, NULL, 0, KEY_WRITE, NULL, &saved, NULL));
    for (int i = 0; i < TARGETS; i++) check(save_target(saved, i));
    RegCloseKey(saved);
    set_string(state_base, L"App", app);
    check(write_commands(launcher, L""));
}

static void check_restored(void) {
    wchar_t p[520], command[1200];
    for (int i = 0; i < TARGETS; i++) {
        sub(p, classes_base, TARGET[i].path);
        check(!read_default(p, command, _countof(command)) && !wcscmp(command, L"saved Explorer command"));
    }
}

static DWORD WINAPI stale_launcher(LPVOID ready) {
    wchar_t app[MAX_PATH];
    check(dfm_get_string(HKEY_CURRENT_USER, state_base, L"App", app, _countof(app)) && !exists(app));
    SetEvent(ready);
    return dfm_recover_registration(5000);
}

static void registration_race(const wchar_t *app) {
    wchar_t missing[MAX_PATH];
    swprintf_s(missing, _countof(missing), L"%s\\missing.exe", work);
    seed(missing);
    HANDLE gate = lock_registration(5000), ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE worker = CreateThread(NULL, 0, stale_launcher, ready, 0, NULL);
    check(gate && ready && worker && WaitForSingleObject(ready, 5000) == WAIT_OBJECT_0);
    /* A different app registers while the stale launcher waits. */
    set_string(state_base, L"App", app);
    check(write_commands(launcher, L""));
    install_unlock_install(gate);
    DWORD code;
    check(WaitForSingleObject(worker, 6000) == WAIT_OBJECT_0 && GetExitCodeThread(worker, &code) && !code);
    CloseHandle(ready); CloseHandle(worker);
    check(defaultfm_enabled() && any_ours());
    check(!dfm_recover_registration(0) && defaultfm_enabled() && any_ours());
    check(defaultfm_disable());
    check_restored();
    puts("PASS folder-open and resident recovery recheck the registered app under the lock");
}

static PSECURITY_DESCRIPTOR deny_access(HANDLE handle, SE_OBJECT_TYPE type, DWORD access) {
    PACL original, denied;
    PSECURITY_DESCRIPTOR sd;
    check(!GetSecurityInfo(handle, type, DACL_SECURITY_INFORMATION, NULL, NULL, &original, NULL, &sd));
    BYTE sid[SECURITY_MAX_SID_SIZE]; DWORD size = sizeof sid;
    check(CreateWellKnownSid(WinWorldSid, NULL, sid, &size));
    EXPLICIT_ACCESSW entry = { access, DENY_ACCESS, NO_INHERITANCE };
    BuildTrusteeWithSidW(&entry.Trustee, sid);
    check(!SetEntriesInAclW(1, &entry, original, &denied));
    check(!SetSecurityInfo(handle, type, DACL_SECURITY_INFORMATION, NULL, NULL, denied, NULL));
    LocalFree(denied);
    return sd;
}

static DWORD restore_access(HANDLE handle, SE_OBJECT_TYPE type, PSECURITY_DESCRIPTOR sd) {
    PACL original;
    BOOL present, defaulted;
    check(GetSecurityDescriptorDacl(sd, &present, &original, &defaulted));
    DWORD result = SetSecurityInfo(handle, type, DACL_SECURITY_INFORMATION, NULL, NULL, original, NULL);
    LocalFree(sd);
    return result;
}

static void read_only_record(const wchar_t *app) {
    seed(app);
    HKEY key, mark;
    check(!RegOpenKeyExW(HKEY_CURRENT_USER, state_base, 0, READ_CONTROL | WRITE_DAC, &key));
    PSECURITY_DESCRIPTOR sd = deny_access(key, SE_REGISTRY_KEY, KEY_SET_VALUE);
    LONG access = RegOpenKeyExW(HKEY_CURRENT_USER, state_base, 0, KEY_SET_VALUE, &mark);
    if (!access) RegCloseKey(mark);
    bool restored = defaultfm_disable();
    DWORD reset = restore_access(key, SE_REGISTRY_KEY, sd);
    RegCloseKey(key);
    check(!reset || reset == ERROR_KEY_DELETED);
    check(access == ERROR_ACCESS_DENIED && restored);
    check_restored();
    check(!defaultfm_enabled());
    puts("PASS saved folder verbs restored with KEY_SET_VALUE denied on the recovery record");
}

static void mapped_replacement(const wchar_t *app, const wchar_t *changed) {
    check(CreateDirectoryW(local_dir, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
    check(CopyFileW(app, launcher, TRUE));
    HANDLE dir = CreateFileW(local_dir, READ_CONTROL | WRITE_DAC, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    check(dir != INVALID_HANDLE_VALUE);
    PSECURITY_DESCRIPTOR sd = deny_access(dir, SE_FILE_OBJECT, FILE_ADD_FILE);
    resident_alive = true;
    unsigned before = stops;
    bool staged = copy_launcher(changed, launcher, L"", true);
    check(!restore_access(dir, SE_FILE_OBJECT, sd));
    CloseHandle(dir);
    check(!staged && stops == before && resident_alive && same_content(app, launcher));
    reject_replace = true;
    unsigned was_started = starts;
    check(!copy_launcher(changed, launcher, L"", true) && stops == before + 1 && starts == was_started + 1 &&
          resident_alive && same_content(app, launcher));
    reject_replace = false;
    resident_alive = false;
    puts("PASS staging failure preserves the resident and replacement failure restarts it");

    HANDLE file = CreateFileW(launcher, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    check(file != INVALID_HANDLE_VALUE);
    HANDLE image = CreateFileMappingW(file, NULL, PAGE_READONLY | SEC_IMAGE, 0, 0, NULL);
    check(image);
    void *view = MapViewOfFile(image, FILE_MAP_READ, 0, 0, 0);
    check(view);
    CloseHandle(file);
    check(copy_launcher(app, launcher, L"", true));             /* identical mapped bytes skip replacement */
    check(!copy_launcher(changed, launcher, L"", true) && same_content(app, launcher));
    resident_alive = other_desktop = true;
    check(!copy_launcher(changed, launcher, L"", true) && same_content(app, launcher) && stops == before + 1);
    resident_alive = other_desktop = false;
    check(*(const WORD *)view == IMAGE_DOS_SIGNATURE);
    UnmapViewOfFile(view); CloseHandle(image);
    check(copy_launcher(changed, launcher, L"", true) && same_content(changed, launcher));
    wchar_t backup[MAX_PATH + 48];
    retired_launcher_name(launcher, backup, _countof(backup));
    check(MoveFileExW(launcher, backup, MOVEFILE_WRITE_THROUGH));
    check(copy_launcher(app, launcher, L"", true) && same_content(app, launcher) && !exists(backup));
    puts("PASS identical, mapped, failed and interrupted launcher replacement");
}

static void bridge_cleanup(const wchar_t *app, const wchar_t *installed) {
    seed(installed);
    resident_alive = true;
    probe_app = installed;
    check(DeleteFileW(installed) && dfm_recover_registration(0));
    probe_app = NULL;
    check_restored();
    wchar_t cmd[1200], retired[MAX_PATH + 48], want[1200];
    check(exists(launcher) && dfm_get_string(HKEY_CURRENT_USER, runonce_base, CLEANUP_VALUE, cmd, _countof(cmd)));
    swprintf_s(want, _countof(want), L"\"%s\" --cleanup-launcher --test-state \"%s\"", launcher, test_arg);
    check(!wcscmp(cmd, want));
    resident_alive = false;
    defaultfm_bridge_ended();
    check(!exists(launcher) && !dfm_get_string(HKEY_CURRENT_USER, runonce_base, CLEANUP_VALUE, cmd, _countof(cmd)));
    puts("PASS folder recovery defers deletion until the Win+E bridge ends");

    check(CreateDirectoryW(local_dir, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
    check(CopyFileW(app, installed, TRUE) && CopyFileW(app, launcher, TRUE));
    seed(installed);
    resident_alive = true;
    check(restore_registration() && finish_disable(app) && DeleteFileW(installed) && exists(launcher));
    check(dfm_get_string(HKEY_CURRENT_USER, runonce_base, CLEANUP_VALUE, cmd, _countof(cmd)) && !wcscmp(cmd, want));
    retired_launcher_name(launcher, retired, _countof(retired));
    check(CopyFileW(app, retired, TRUE));
    resident_alive = false; /* Windows terminated the bridge at sign-out without its usual exit handler. */
    clear_cleanup_entry();
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    check(CreateProcessW(launcher, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, work, &si, &pi));
    DWORD code, waited = WaitForSingleObject(pi.hProcess, 10000);
    if (waited != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    check(waited == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) && !code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    check(!exists(launcher) && !exists(retired) && !dfm_get_string(HKEY_CURRENT_USER, runonce_base, CLEANUP_VALUE, cmd, _countof(cmd)));
    puts("PASS the real GUI-subsystem launcher ran RunOnce without the main app and deleted itself");

    check(CreateDirectoryW(local_dir, NULL));
    check(CopyFileW(app, launcher, TRUE) && CopyFileW(app, installed, TRUE));
    seed(installed);
    resident_alive = true;
    HKEY key;
    check(!RegCreateKeyExW(HKEY_CURRENT_USER, runonce_base, 0, NULL, 0, READ_CONTROL | WRITE_DAC, NULL, &key, NULL));
    PSECURITY_DESCRIPTOR sd = deny_access(key, SE_REGISTRY_KEY, KEY_SET_VALUE);
    bool ok = defaultfm_disable();
    check(!restore_access(key, SE_REGISTRY_KEY, sd));
    RegCloseKey(key);
    check(!ok && resident_alive && !defaultfm_enabled() && !dfm_get_string(HKEY_CURRENT_USER, runonce_base, CLEANUP_VALUE, cmd, _countof(cmd)));
    check(defaultfm_disable());
    wchar_t self[MAX_PATH];
    check(GetModuleFileNameW(NULL, self, MAX_PATH));
    swprintf_s(want, _countof(want), L"\"%s\" --cleanup-launcher --test-state \"%s\"", self, test_arg);
    check(dfm_get_string(HKEY_CURRENT_USER, runonce_base, CLEANUP_VALUE, cmd, _countof(cmd)) && !wcscmp(cmd, want));
    resident_alive = false;
    defaultfm_bridge_ended();
    check(!exists(launcher) && DeleteFileW(installed));
    puts("PASS denied RunOnce reports failure and a retry selects the new executable for an older launcher");
}

int wmain(int argc, wchar_t **argv) {
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    /* The installer test's native probe: 0 when the install gate for this app is free, 1 when held.
       (Moved here from the removed dfm-update-tests.) */
    if (argc == 3 && !wcscmp(argv[1], L"--swap-gate")) {
        HANDLE gate = install_lock_install(argv[2], 0);
        install_unlock_install(gate);
        return gate ? 0 : 1;
    }
    check(argc == 2);
    DWORD pid = GetCurrentProcessId();
    ULONGLONG tick = GetTickCount64();
    wchar_t local[MAX_PATH], arg[MAX_PATH], installed[MAX_PATH];
    swprintf_s(work, _countof(work), L"%hs\\dfm-reg-%lu-%llu", DFM_TEST_WORK, pid, tick);
    swprintf_s(root, _countof(root), L"Software\\DioFileManagerRound3Tests_%lu_%llu", pid, tick);
    swprintf_s(arg, _countof(arg), L"%s\\test-state", work);
    swprintf_s(local, _countof(local), L"%s\\launcher", work);
    swprintf_s(installed, _countof(installed), L"%s\\installed.exe", work);
    check(CreateDirectoryW(work, NULL));
    SetEnvironmentVariableW(L"DFM_TEST_REGROOT", root);
    SetEnvironmentVariableW(L"DFM_TEST_LOCAL", local);
    defaultfm_test_mode(arg);
    check(dfm_launcher_path(launcher, _countof(launcher)));
    registration_race(argv[1]);
    read_only_record(argv[1]);
    check(CopyFileW(argv[1], installed, TRUE));
    HANDLE file = CreateFileW(installed, FILE_APPEND_DATA, 0, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size;
    check(file != INVALID_HANDLE_VALUE && WriteFile(file, "X", 1, &size, NULL) && size == 1);
    CloseHandle(file);
    mapped_replacement(argv[1], installed);
    bridge_cleanup(argv[1], installed);
    RegDeleteTreeW(HKEY_CURRENT_USER, root);
    check(!key_exists(root));
    DeleteFileW(test_log);
    check(RemoveDirectoryW(work));
    return 0;
}
