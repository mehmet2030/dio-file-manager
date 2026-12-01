/* Offline diagnostics: no user strings can enter the breadcrumb API. */
#include "crash.h"
#include "dfm-version.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static crash_crumb ring[64];
static unsigned head, count;
static volatile LONG crumb_lock, in_crash;
static crash_state state;
static DWORD ui_thread, osver[3], stamp, image_size, pdb_age;
static unsigned char pdb_guid[16];
static int run_mode;
static ULONGLONG start;
static wchar_t directory[32768], crash_path[32768], tmp_path[32768];
static bool testing;
static char buffer[4096];
static CONTEXT unwind_ctx;
static struct { const char *name; uintptr_t base; DWORD size; } modules[] = {
    {"dio-file-manager.exe"}, {"ntdll.dll"}, {"kernel32.dll"}, {"kernelbase.dll"},
    {"user32.dll"}, {"gdi32.dll"}, {"shell32.dll"}, {"ole32.dll"}, {"d3d11.dll"}
};
typedef struct { char *p; size_t n, cap; } writer;
static void put(writer *w, const char *s) { while (*s && w->n + 1 < w->cap) w->p[w->n++] = *s++; if (w->cap) w->p[w->n] = 0; }
static void number(writer *w, uint64_t n, unsigned radix, unsigned width) {
    char b[32]; unsigned k = 0;
    do { b[k++] = "0123456789ABCDEF"[n % radix]; n /= radix; } while (n && k < sizeof b);
    while (k < width && k < sizeof b) b[k++] = '0';
    while (k) { char c[2] = {b[--k], 0}; put(w, c); }
}
static void value(writer *w, const char *key, uint64_t n) { put(w, key); number(w, n, 10, 0); put(w, "\n"); }
static void hex(writer *w, uint64_t n) { put(w, "0x"); number(w, n, 16, 0); }
static bool ip(writer *w, uintptr_t pc) {
    for (unsigned i = 0; i < sizeof modules / sizeof *modules; i++)
        if (modules[i].base && pc >= modules[i].base && pc - modules[i].base < modules[i].size) {
            put(w, modules[i].name); put(w, "+"); hex(w, pc - modules[i].base); return true;
        }
    put(w, "external"); return false;
}
void crash_note(enum crash_ev ev, uint8_t flags, uint16_t a, uint16_t b) {
    if (ev < CR_APP_START || ev > CR_RESIZE || InterlockedCompareExchange(&crumb_lock, 1, 0)) return;
    ring[head] = (crash_crumb){(uint32_t)(GetTickCount64() - start), (uint8_t)ev, flags, a, b};
    head = (head + 1) % 64; if (count < 64) count++;
    InterlockedExchange(&crumb_lock, 0);
}
void crash_snapshot(crash_state s) {
    if (InterlockedCompareExchange(&crumb_lock, 1, 0)) return;
    state = s; InterlockedExchange(&crumb_lock, 0);
}
#ifdef DFM_CRASH_TEST
void crash_test_lock(bool locked) { InterlockedExchange(&crumb_lock, locked); }
#endif
size_t crash_format(EXCEPTION_POINTERS *ep, char *out, size_t cap) {
    writer w = {out, 0, cap}; EXCEPTION_RECORD *e = ep->ExceptionRecord;
    put(&w, "format=dfm-crash-1\nversion=" DFM_VERSION "\narch=x64\nos=");
    for (int i = 0; i < 3; i++) { if (i) put(&w, "."); number(&w, osver[i], 10, 0); }
    value(&w, "\nmode=", (unsigned)run_mode); value(&w, "image_size=", image_size); value(&w, "timestamp=", stamp);
    put(&w, "pdb_guid="); for (int i = 0; i < 16; i++) number(&w, pdb_guid[i], 16, 2);
    value(&w, "\npdb_age=", pdb_age);
    put(&w, "exception=0x"); number(&w, e->ExceptionCode, 16, 8);
    put(&w, "\nexc_flags="); hex(&w, e->ExceptionFlags);
    bool av = (e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || e->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && e->NumberParameters >= 2;
    put(&w, "\naccess="); put(&w, !av ? "none" : e->ExceptionInformation[0] == 0 ? "read" : e->ExceptionInformation[0] == 1 ? "write" : "dep");
    put(&w, "\nfault_addr="); uintptr_t addr = av ? e->ExceptionInformation[1] : 0;
    if (addr < 0x10000) { put(&w, "null+"); hex(&w, addr); }
    else if (addr >= modules[0].base && addr - modules[0].base < image_size) { put(&w, "self+"); hex(&w, addr - modules[0].base); }
    else put(&w, "non_null");
    put(&w, "\nfault_ip="); ip(&w, (uintptr_t)e->ExceptionAddress);
    put(&w, "\nthread="); put(&w, GetCurrentThreadId() == ui_thread ? "ui" : "worker");
    value(&w, "\nuptime_ms=", GetTickCount64() - start);
    if (!InterlockedCompareExchange(&crumb_lock, 1, 0)) {
        put(&w, "state="); number(&w, state.loc, 10, 0); put(&w, " "); number(&w, state.view, 10, 0);
        put(&w, " "); number(&w, state.flags, 10, 0); put(&w, " "); number(&w, state.vis, 10, 0);
        put(&w, " "); number(&w, state.sel, 10, 0); put(&w, " "); number(&w, state.gen, 10, 0); put(&w, "\nbreadcrumbs=\n");
        for (unsigned i = 0; i < count; i++) {
            crash_crumb c = ring[(head + 64 - count + i) % 64];
            put(&w, "crumb="); number(&w, c.dt_ms, 10, 0); put(&w, " "); number(&w, c.ev, 10, 0);
            put(&w, " "); number(&w, c.flags, 10, 0); put(&w, " "); number(&w, c.a, 10, 0); put(&w, " "); number(&w, c.b, 10, 0); put(&w, "\n");
        }
        InterlockedExchange(&crumb_lock, 0);
    } else put(&w, "state=unavailable\nbreadcrumbs=unavailable\n");
    return w.n;
}
static bool write_to(const wchar_t *path, size_t n) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0; bool ok = WriteFile(f, buffer, (DWORD)n, &done, NULL) && done == n;
    CloseHandle(f); return ok;
}
static void save(size_t n) {
    if (!crash_path[0]) return;
    if (!write_to(tmp_path, n) || !MoveFileExW(tmp_path, crash_path, MOVEFILE_REPLACE_EXISTING)) write_to(crash_path, n);
}
static LONG WINAPI crash_seh_filter(EXCEPTION_POINTERS *ep) {
    if (InterlockedCompareExchange(&in_crash, 1, 0)) return EXCEPTION_EXECUTE_HANDLER;
    size_t n = crash_format(ep, buffer, sizeof buffer);
    save(n); /* Core evidence survives even an unwind failure. */
    if (ep->ContextRecord && ep->ExceptionRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW) {
        writer w = {buffer, n, sizeof buffer}; unwind_ctx = *ep->ContextRecord;
        __try {
            NT_TIB *tib = (NT_TIB *)NtCurrentTeb(); DWORD64 prev = 0; unsigned frames_written = 0;
            put(&w, "frames=");
            for (int i = 0; i < 12; i++) {
                DWORD64 sp = unwind_ctx.Rsp;
                if (i == 0 && !unwind_ctx.Rip && !(sp & 7) && sp >= (DWORD64)tib->StackLimit && sp <= (DWORD64)tib->StackBase - 8) {
                    unwind_ctx.Rip = *(DWORD64 *)sp; unwind_ctx.Rsp += 8; sp += 8;
                }
                if (!unwind_ctx.Rip) break;
                if (frames_written) put(&w, " ");
                bool known = ip(&w, unwind_ctx.Rip); frames_written++;
                if (!known) break;
                if ((sp & 7) || sp <= prev || sp < (DWORD64)tib->StackLimit || sp > (DWORD64)tib->StackBase - 8) break;
                prev = sp;
                DWORD64 image = 0; PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(unwind_ctx.Rip, &image, NULL);
                if (!fn) { unwind_ctx.Rip = *(DWORD64 *)sp; unwind_ctx.Rsp += 8; }
                else { PVOID handler; DWORD64 estab; RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, unwind_ctx.Rip, fn, &unwind_ctx, &handler, &estab, NULL); }
            }
            if (frames_written) { put(&w, "\n"); save(w.n); }
        } __except(EXCEPTION_EXECUTE_HANDLER) { }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#ifdef DFM_CRASH_TEST
void crash_test_capture(EXCEPTION_POINTERS *ep) { InterlockedExchange(&in_crash, 0); crash_seh_filter(ep); }
#endif
static void synthetic(DWORD code) {
    EXCEPTION_RECORD e = {0}; e.ExceptionCode = code;
    EXCEPTION_POINTERS ep = {&e, NULL}; crash_seh_filter(&ep); TerminateProcess(GetCurrentProcess(), code);
}
static void invalid(const wchar_t *a, const wchar_t *b, const wchar_t *c, unsigned d, uintptr_t e) {
    (void)a; (void)b; (void)c; (void)d; (void)e; synthetic(0xE0000001);
}
static void aborted(int sig) { (void)sig; synthetic(0xE0000002); }
static void clean_views(void) {
    wchar_t glob[32768], path[32768]; WIN32_FIND_DATAW fd;
    if (swprintf_s(glob, 32768, L"%s\\last-crash-view.*.txt", directory) < 0) return;
    HANDLE find = FindFirstFileW(glob, &fd); if (find == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t *end; unsigned long pid = wcstoul(fd.cFileName + 16, &end, 10);
        if (!pid || wcscmp(end, L".txt")) continue;
        HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
        bool dead = process ? WaitForSingleObject(process, 0) == WAIT_OBJECT_0 : GetLastError() == ERROR_INVALID_PARAMETER;
        if (process) CloseHandle(process);
        if (dead && swprintf_s(path, 32768, L"%s\\%s", directory, fd.cFileName) > 0) DeleteFileW(path);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}
void crash_init(int mode, const wchar_t *test_base) {
    run_mode = mode; testing = test_base && *test_base; start = GetTickCount64(); ui_thread = GetCurrentThreadId();
    wchar_t appdata[32768]; DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, 32768);
    if (n && n < 32768 && swprintf_s(directory, 32768, L"%s\\dio-file-manager", appdata) > 0) {
        CreateDirectoryW(directory, NULL);
        if (swprintf_s(crash_path, 32768, L"%s\\last-crash.txt", directory) < 0 ||
            swprintf_s(tmp_path, 32768, L"%s\\last-crash.%lu.tmp", directory, GetCurrentProcessId()) < 0) crash_path[0] = 0;
        clean_views();
    }
    const wchar_t *names[] = {NULL,L"ntdll.dll",L"kernel32.dll",L"kernelbase.dll",L"user32.dll",L"gdi32.dll",L"shell32.dll",L"ole32.dll",L"d3d11.dll"};
    for (int i = 0; i < 9; i++) {
        BYTE *base = (BYTE *)GetModuleHandleW(names[i]); if (!base) continue;
        IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
        modules[i].base = (uintptr_t)base; modules[i].size = nt->OptionalHeader.SizeOfImage;
        if (i) continue;
        image_size = nt->OptionalHeader.SizeOfImage; stamp = nt->FileHeader.TimeDateStamp;
        IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
        if (dd.VirtualAddress > image_size || dd.Size > image_size - dd.VirtualAddress) continue;
        IMAGE_DEBUG_DIRECTORY *debug = (IMAGE_DEBUG_DIRECTORY *)(base + dd.VirtualAddress);
        for (DWORD k = 0; k < dd.Size / sizeof *debug; k++) if (debug[k].Type == IMAGE_DEBUG_TYPE_CODEVIEW && debug[k].SizeOfData >= 25 &&
            debug[k].AddressOfRawData < image_size && debug[k].SizeOfData <= image_size - debug[k].AddressOfRawData) {
            BYTE *cv = base + debug[k].AddressOfRawData;
            if (!memcmp(cv, "RSDS", 4)) { memcpy(pdb_guid, cv + 4, 16); memcpy(&pdb_age, cv + 20, 4); }
        }
    }
    typedef LONG (WINAPI *getver)(OSVERSIONINFOW *);
    getver version = (getver)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW v = {sizeof v}; if (version && !version(&v)) { osver[0] = v.dwMajorVersion; osver[1] = v.dwMinorVersion; osver[2] = v.dwBuildNumber; }
    crash_thread_init(); SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(crash_seh_filter); _set_invalid_parameter_handler(invalid);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); signal(SIGABRT, aborted);
    crash_note(CR_APP_START, 0, (uint16_t)mode, 0);
}
__declspec(noinline) static DWORD WINAPI test_crash_av(void *unused) {
    (void)unused; crash_thread_init(); volatile int *p = (volatile int *)(uintptr_t)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "DFM_NULL_TEST");
    *p = 1; return 0;
}
void crash_test_trigger(const char *kind) {
    if (!testing) return;
    const char *wanted = getenv("DFM_TEST_CRASH"); if (!wanted || strcmp(wanted, kind)) return;
    if (!strcmp(kind, "worker")) { HANDLE h = CreateThread(NULL, 0, test_crash_av, NULL, 0, NULL); if (h) CloseHandle(h); }
    else test_crash_av(NULL);
}

/* Validate values as well as keys: an edited file cannot smuggle a path through Copy Report. */
static bool digits(const char *s, unsigned base) {
    if (!*s) return false;
    for (; *s; s++) if (!(*s >= '0' && *s <= '9') && !(base == 16 && *s >= 'A' && *s <= 'F')) return false;
    return true;
}
static bool offset(const char *s) {
    if (!strcmp(s, "external")) return true;
    for (int i = 0; i < 9; i++) { size_t n = strlen(modules[i].name); if (!strncmp(s, modules[i].name, n) && !strncmp(s+n, "+0x", 3)) return digits(s+n+3,16); }
    return false;
}
bool crash_validate(crash_report *r, size_t n) {
    if (!n || n > 8192 || r->text[n-1] != '\n' ||
        (strncmp(r->text, "format=dfm-crash-1\n", sizeof "format=dfm-crash-1\n" - 1) &&
         strncmp(r->text, "format=dfm-crash-1\r\n", sizeof "format=dfm-crash-1\r\n" - 1))) return false;
    r->text[n] = 0; unsigned seen = 0, crumbs = 0;
    static const char *keys[] = {"format","version","arch","os","mode","image_size","timestamp","pdb_guid","pdb_age","exception","exc_flags","access","fault_addr","fault_ip","thread","uptime_ms","state","breadcrumbs","frames","crumb"};
    for (size_t pos = 0; pos < n;) {
        char line[512]; size_t k = 0;
        while (pos < n && r->text[pos] != '\n') { unsigned char c = r->text[pos++]; if (c == '\r' && pos < n && r->text[pos] == '\n') break; if (c < 32 || c > 126 || k+1 >= sizeof line) return false; line[k++] = (char)c; }
        pos++; line[k] = 0; char *v = strchr(line, '='); if (!v) return false; *v++ = 0;
        unsigned id; for (id = 0; id < 20 && strcmp(line, keys[id]); id++); if (id == 20 || (id != 19 && (seen & (1u << id)))) return false;
        seen |= 1u << id; bool ok = false;
        if (id == 0) ok = !strcmp(v,"dfm-crash-1");
        else if (id == 1) { ok = *v == 'v' && strlen(v) < sizeof r->version; for (char *p = v; ok && *p; p++) ok = (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || *p == 'v' || *p == '.' || *p == '+' || *p == '*' || *p == ' ' || *p == '-'; if (ok) strcpy_s(r->version, sizeof r->version,v); }
        else if (id == 2) ok = !strcmp(v,"x64");
        else if (id == 3 || id == 16 || id == 19) {
            if (id == 16 && !strcmp(v,"unavailable")) ok = true;
            else { unsigned fields = 1; ok = *v != 0; for (char *p=v; *p; p++) { if (*p == (id == 3 ? '.' : ' ')) fields++; else if (*p < '0' || *p > '9') ok = false; } ok &= fields == (id == 3 ? 3u : id == 16 ? 6u : 5u); }
            if (id == 19 && ++crumbs > 64) return false;
        } else if (id == 7) ok = strlen(v) == 32 && digits(v,16);
        else if (id == 9 || id == 10) { ok = !strncmp(v,"0x",2) && strlen(v) <= 10 && digits(v+2,16); if (ok && id==9) strcpy_s(r->exception,sizeof r->exception,v); }
        else if (id == 11) ok = !strcmp(v,"read") || !strcmp(v,"write") || !strcmp(v,"dep") || !strcmp(v,"none");
        else if (id == 12) ok = !strcmp(v,"non_null") || ((!strncmp(v,"null+0x",7) || !strncmp(v,"self+0x",7)) && strlen(v) <= 23 && digits(v+7,16));
        else if (id == 13) { ok = strlen(v) < sizeof r->ip && offset(v); if (ok) strcpy_s(r->ip,sizeof r->ip,v); }
        else if (id == 14) ok = !strcmp(v,"ui") || !strcmp(v,"worker");
        else if (id == 17) ok = !*v || !strcmp(v,"unavailable");
        else if (id == 18) { unsigned frames=0; ok = true; char *next; for (char *p=strtok_s(v," ",&next);p;p=strtok_s(NULL," ",&next)) if (++frames > 12 || !offset(p)) ok=false; ok &= frames > 0; }
        else ok = strlen(v) <= 20 && digits(v,10);
        if (!ok) return false;
    }
    return (seen & 0x3ffffu) == 0x3ffffu;
}
bool crash_claim(crash_report *r) {
    if (!crash_path[0] || swprintf_s(r->path, 32768, L"%s\\last-crash-view.%lu.txt", directory, GetCurrentProcessId()) < 0 || !MoveFileExW(crash_path, r->path, 0)) return false;
    HANDLE f = CreateFileW(r->path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n = 0; bool ok = f != INVALID_HANDLE_VALUE && ReadFile(f,r->text,8193,&n,NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok && crash_validate(r,n)) return true;
    crash_dismiss(r); return false;
}
void crash_dismiss(crash_report *r) { if (r->path[0]) DeleteFileW(r->path); r->path[0]=0; }
