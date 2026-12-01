#undef NDEBUG
#include "crash.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static crash_report report, other;
void test_theme_fonts(void);
static wchar_t root[1024], path[1200];
static void write_report(const char *text, DWORD n) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); DWORD done;
    assert(f != INVALID_HANDLE_VALUE && WriteFile(f,text,n,&done,NULL) && done == n); CloseHandle(f);
}
static PROCESS_INFORMATION child(void) {
    wchar_t exe[32768], cmd[32768]; GetModuleFileNameW(NULL,exe,32768); swprintf_s(cmd,32768,L"\"%s\" --claim",exe);
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi;
    assert(CreateProcessW(exe,cmd,NULL,NULL,FALSE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi)); CloseHandle(pi.hThread); return pi;
}
static void pe(const wchar_t *exe) {
    HMODULE h = LoadLibraryExW(exe,NULL,DONT_RESOLVE_DLL_REFERENCES); assert(h);
    BYTE *base = (BYTE *)h; IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    IMAGE_DEBUG_DIRECTORY *debug = (IMAGE_DEBUG_DIRECTORY *)(base+dd.VirtualAddress); bool found = false;
    for (DWORD i=0;i<dd.Size/sizeof *debug;i++) if (debug[i].Type==IMAGE_DEBUG_TYPE_CODEVIEW) {
        char *cv=(char *)base+debug[i].AddressOfRawData;
        assert(!memcmp(cv,"RSDS",4) && !strcmp(cv+24,"dio-file-manager.pdb")); found=true;
    }
    assert(found); FreeLibrary(h);
}
int wmain(int argc, wchar_t **argv) {
    if (argc == 2 && !wcscmp(argv[1],L"--claim")) {
        crash_init(CRASH_MODE_GUI,L"test");
        if (!crash_claim(&report)) return 2;
        Sleep(500); crash_dismiss(&report); return 0;
    }
    test_theme_fonts();
    swprintf_s(root,1024,L"%hs\\crash-%lu",DFM_TEST_WORK,GetCurrentProcessId()); assert(CreateDirectoryW(root,NULL));
    SetEnvironmentVariableW(L"APPDATA",root); crash_init(CRASH_MODE_GUI,L"test");
    swprintf_s(path,1200,L"%s\\dio-file-manager\\last-crash.txt",root);
    EXCEPTION_RECORD e={0}; e.ExceptionCode=EXCEPTION_ACCESS_VIOLATION; e.ExceptionAddress=(void *)crash_format; e.NumberParameters=2; e.ExceptionInformation[0]=1;
    EXCEPTION_POINTERS ep={&e,NULL};
    for (int i=0;i<80;i++) crash_note(CR_NAV,0,(uint16_t)i,0);
    size_t n=crash_format(&ep,report.text,sizeof report.text); assert(n < 4096 && crash_validate(&report,n));
    char *crumb=strstr(report.text,"crumb="); assert(crumb && strstr(crumb," 2 0 16 0\n"));
    assert(strstr(report.text," 2 0 79 0\n") && !strstr(report.text," 2 0 15 0\n"));
    assert(!strstr(report.text,"canary") && !strstr(report.text,"C:\\") && !strstr(report.text,"Users") && !strstr(report.text,"\\"));
    char tiny[18]; memset(tiny,'X',sizeof tiny); assert(crash_format(&ep,tiny,17)==16 && tiny[16]==0 && tiny[17]=='X');
    crash_test_lock(true); crash_format(&ep,other.text,sizeof other.text); crash_test_lock(false);
    assert(strstr(other.text,"breadcrumbs=unavailable\n") && crash_validate(&other,strlen(other.text)));
    char saved[4096]; strcpy_s(saved,sizeof saved,report.text);
    assert(!strstr(saved,"frames="));
    snprintf(other.text,sizeof other.text,"%sframes=\n",saved); assert(!crash_validate(&other,strlen(other.text)));
    CONTEXT context = {0}; ep.ContextRecord = &context; e.ExceptionAddress = NULL;
    DWORD64 caller[] = {0x1234, 0}; context.Rsp = (DWORD64)caller;
    crash_test_capture(&ep); assert(crash_claim(&other));
    assert(strstr(other.text,"fault_ip=external\n") && strstr(other.text,"frames=external\n")); crash_dismiss(&other);
    const DWORD64 invalid_sp[] = {0, (DWORD64)caller + 1, (DWORD64)((NT_TIB *)NtCurrentTeb())->StackBase};
    for (unsigned i=0;i<sizeof invalid_sp/sizeof *invalid_sp;i++) {
        context.Rsp = invalid_sp[i]; crash_test_capture(&ep); assert(crash_claim(&other));
        assert(!strstr(other.text,"frames=")); crash_dismiss(&other);
    }
    caller[0] = 0; context.Rsp = (DWORD64)caller;
    crash_test_capture(&ep); assert(crash_claim(&other)); assert(!strstr(other.text,"frames=")); crash_dismiss(&other);
    ep.ContextRecord = NULL;
    size_t crlf = 0;
    for (size_t i = 0; saved[i]; i++) { if (saved[i] == '\n') other.text[crlf++] = '\r'; other.text[crlf++] = saved[i]; }
    assert(crash_validate(&other, crlf));
    other.text[20] = '\r'; assert(!crash_validate(&other, crlf));
    const char *bad[]={"format=dfm-crash-1\nprivate=C:\\secret\n","format=dfm-crash-1\nversion=Omid\n","format=dfm-crash-1\n\x01\n"};
    for (int i=0;i<3;i++) { strcpy_s(report.text,sizeof report.text,bad[i]); assert(!crash_validate(&report,strlen(report.text))); }
    assert(!crash_validate(&report,0) && !crash_validate(&report,8193));
    strcpy_s(report.text,sizeof report.text,saved); char *v=strstr(report.text,"fault_ip="); assert(v); v[9]='Z'; assert(!crash_validate(&report,strlen(report.text)));
    write_report(saved,(DWORD)strlen(saved)); assert(crash_claim(&report)); assert(!crash_claim(&other));
    write_report(saved,(DWORD)strlen(saved)); crash_dismiss(&report); assert(GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES);
    PROCESS_INFORMATION a=child(),b=child();
    assert(WaitForSingleObject(a.hProcess,5000)==WAIT_OBJECT_0 && WaitForSingleObject(b.hProcess,5000)==WAIT_OBJECT_0);
    DWORD ac,bc; GetExitCodeProcess(a.hProcess,&ac); GetExitCodeProcess(b.hProcess,&bc); CloseHandle(a.hProcess);CloseHandle(b.hProcess);
    assert((ac==0 && bc==2)||(ac==2 && bc==0));
    write_report("garbage\n",8); assert(!crash_claim(&report));
    memset(report.text,'x',8193);write_report(report.text,8193);assert(!crash_claim(&report));
    if (argc==2) pe(argv[1]);
    puts("PASS crash ring, contention, bounds, privacy, schema, atomic claim/dismiss/race, RSDS hygiene"); return 0;
}
