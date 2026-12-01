#define _CRT_SECURE_NO_WARNINGS
#undef NDEBUG
#include "shellmenu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <crtdbg.h>

static sm_row rows[16];
static void row(unsigned i, const char *label, const wchar_t *verb, unsigned flags, unsigned submenu, unsigned cmd) {
    memset(rows + i, 0, sizeof *rows);
    strcpy(rows[i].label, label); wcscpy(rows[i].verb, verb); rows[i].flags = flags; rows[i].submenu = submenu; rows[i].cmd = cmd;
}
static void cleaning(void) {
    char label[768], shortcut[128];
    shellmenu_clean(L"&Open && save (&X)\tCtrl+O", label, sizeof label, shortcut, sizeof shortcut);
    assert(!strcmp(label, "Open & save") && !strcmp(shortcut, "Ctrl+O"));
    shellmenu_clean(L"فشرده‌سازی (&Z)", label, sizeof label, shortcut, sizeof shortcut);
    assert(!strcmp(label, "فشرده‌سازی") && !shortcut[0]);
    shellmenu_clean(L"Ends&", label, sizeof label, shortcut, sizeof shortcut); assert(!strcmp(label, "Ends"));
    shellmenu_clean(L"&&&A", label, sizeof label, shortcut, sizeof shortcut); assert(!strcmp(label, "&A"));
    puts("PASS label cleaning (mnemonics/CJK/Persian/shortcuts)");
}
static void filtering(void) {
    row(0,"",L"",SM_SEPARATOR,0,0);
    row(1,"Open",L"OPEN",0,0,12);
    row(2,"Open with",L"openas",0,71,13);
    row(3,"",L"",SM_SEPARATOR,0,0);
    row(4,"",L"",SM_SEPARATOR,0,0);
    row(5,"PowerRename",L"",0,0,92);
    row(6,"PowerRename",L"{9F156763-7844-4DC4-B2B1-901F640F5155}",0,0,93);
    row(7,"Same",L"one",0,0,94); row(8,"Same",L"two",0,0,95);
    row(9,"Same",L"",0,1,96); row(10,"",L"",SM_SEPARATOR,0,0);
    unsigned n = shellmenu_filter(rows,11,true,false);
    assert(n == 6 && rows[0].submenu == 71 && rows[2].cmd == 93 && rows[3].cmd == 94 && rows[4].cmd == 95 && rows[5].submenu == 1);
    /* A trailing separator is removed; exact command IDs survive compaction. */
    assert(rows[n-1].flags != SM_SEPARATOR);
    row(0,"Open",L"open",0,0,61); assert(shellmenu_filter(rows,1,false,false) == 1 && rows[0].cmd == 61);
    row(0,"Terminal",L"{9F156763-7844-4DC4-B2B1-901F640F5155}",0,0,77);
    assert(shellmenu_filter(rows,1,true,true) == 0);
    puts("PASS root-only verbs, submenu preservation, GUID pairs, distinct verbs, separators, command IDs");
}
static void protocol(void) {
    sm_frame f = {SM_MAGIC,sizeof(sm_frame)+sizeof(sm_row),SM_REPLY,1,9,77,1,0,0,0};
    assert(shellmenu_frame_valid(&f,true));
    f.count = SM_ROWS+1; assert(!shellmenu_frame_valid(&f,true)); f.count = 1;
    f.bytes--; assert(!shellmenu_frame_valid(&f,true)); f.bytes = SM_FRAME_MAX+1; assert(!shellmenu_frame_valid(&f,true));
    f.bytes = sizeof f; f.op = SM_INVOKE; f.count = 0; assert(shellmenu_frame_valid(&f,false));
    f.helper = 0; assert(!shellmenu_frame_valid(&f,false)); f.helper = 1; f.op = 99; assert(!shellmenu_frame_valid(&f,false));
    struct { sm_frame f; wchar_t path[12]; } q={{SM_MAGIC,sizeof(sm_frame)+12*sizeof(wchar_t),SM_QUERY,1,1,0,0,0,0,0},L"C:\\Windows\0"};
    assert(shellmenu_query_valid(&q.f));q.path[11]=L'x';assert(!shellmenu_query_valid(&q.f));
    q.path[11]=0;q.f.count=1;assert(!shellmenu_query_valid(&q.f));q.f.count=0;q.path[0]=0;assert(!shellmenu_query_valid(&q.f));
    struct { sm_frame f; wchar_t paths[13]; } item={{SM_MAGIC,sizeof(sm_frame)+13*sizeof(wchar_t),SM_QUERY,1,1,0,1,0,0,0},L"\0C:\\Windows\0"};
    assert(shellmenu_query_valid(&item.f));
    item.paths[1]=0;assert(!shellmenu_query_valid(&item.f));
    puts("PASS virtual-folder single item accepts empty folder, rejects empty item/background");
    unsigned char rgba[] = {16,32,64,128, 0,0,0,0}; shellmenu_pixels(rgba,2); assert(rgba[0] == 127 && rgba[1] == 63 && rgba[2] == 31 && rgba[3] == 128);
    unsigned char opaque[] = {5,6,7,0}; shellmenu_pixels(opaque,1); assert(opaque[0] == 7 && opaque[3] == 255);
    puts("PASS bounded binary frames and straight-alpha pixels");
}
static sm_result *answer(void) {
    ULONGLONG until = GetTickCount64()+6000; sm_result *r;
    while (!(r=shellmenu_take()) && GetTickCount64() < until) Sleep(5);
    assert(r); return r;
}
static void isolation(const char *mode, bool fail) {
    _putenv_s("DFM_TEST_SHELL_MENU",mode);
    uint32_t id = shellmenu_open(NULL,"C:\\Windows",NULL,0,0,(POINT){0,0}); assert(id);
    sm_result *r=answer(); assert(r->session == id && r->failed == fail);
    if (!strcmp(mode,"crash")) assert(r->exit_code == 0xC0000005);
    free(r); shellmenu_close(); shellmenu_shutdown();
    printf("PASS helper %s isolation\n",mode);
}
static void invoke_async(void) {
    uint32_t id=shellmenu_open(NULL,"C:\\Windows",NULL,0,0,(POINT){0,0}); sm_result *r=answer(); assert(!r->failed); free(r);
    shellmenu_invoke(id,103); shellmenu_shutdown();
}
static bool logged(const char *path, const char *needle) {
    FILE *f=fopen(path,"rb"); char text[1024]={0};
    if(f) { fread(text,1,sizeof text-1,f); fclose(f); }
    return strstr(text,needle)!=NULL;
}
static void await_log(const char *path, const char *needle) {
    ULONGLONG until=GetTickCount64()+4000;
    while(!logged(path,needle) && GetTickCount64()<until)Sleep(5);
    assert(logged(path,needle));
}
static void expand_burst(const char *log) {
    _putenv_s("DFM_TEST_SHELL_LOG",log);_putenv_s("DFM_TEST_SHELL_MENU","slow-expand");
    uint32_t id=shellmenu_open(NULL,"C:\\Windows",NULL,0,0,(POINT){0,0});sm_result *r=answer();assert(!r->failed);free(r);
    shellmenu_expand(id,1);await_log(log,"expand");
    for(unsigned i=0;i<64;i++)shellmenu_expand(id,2);
    shellmenu_expand(id,3);
    r=answer();assert(!r->failed && r->token==1);free(r);
    r=answer();assert(!r->failed && r->token==3);free(r);
    /* CLOSE must also discard unstarted expansions, preserving the session's query. */
    for(unsigned i=0;i<64;i++)shellmenu_expand(id,2);
    shellmenu_close();await_log(log,"close");shellmenu_shutdown();
    puts("PASS 64-hover bursts retain latest EXPAND and deliver CLOSE");
}
static void parent_exit(const char *log) {
    wchar_t exe[32768],cmd[33000]; STARTUPINFOW si={0}; PROCESS_INFORMATION pi={0}; si.cb=sizeof si;
    assert(GetModuleFileNameW(NULL,exe,32768)); swprintf(cmd,33000,L"\"%s\" --lifetime-parent",exe);
    _putenv_s("DFM_TEST_SHELL_LOG",log); _putenv_s("DFM_TEST_SHELL_MENU","lifetime"); _putenv_s("DFM_TEST_SHELL_ASYNC_MS","1500");
    assert(CreateProcessW(exe,cmd,NULL,NULL,FALSE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi));
    assert(WaitForSingleObject(pi.hProcess,5000)==WAIT_OBJECT_0); CloseHandle(pi.hProcess);CloseHandle(pi.hThread);
    assert(!logged(log,"finished"));
    ULONGLONG until=GetTickCount64()+5000;
    while(!logged(log,"finished") && GetTickCount64()<until)Sleep(10);
    assert(logged(log,"finished")); puts("PASS async action survives actual parent process exit");
}
static void idle_lifetime(const char *kind) {
    SECURITY_ATTRIBUTES sa={sizeof sa,NULL,TRUE}; HANDLE in=NULL,writer=NULL,reader=NULL,out=NULL;
    assert(CreatePipe(&in,&writer,&sa,0) && CreatePipe(&reader,&out,&sa,0));
    SetHandleInformation(writer,HANDLE_FLAG_INHERIT,0);SetHandleInformation(reader,HANDLE_FLAG_INHERIT,0);
    wchar_t exe[32768],cmd[33000]; STARTUPINFOW si={0};PROCESS_INFORMATION pi={0};si.cb=sizeof si;
    assert(GetModuleFileNameW(NULL,exe,32768));
    swprintf(cmd,33000,L"\"%s\" --shell-menu %llu %llu 1 1",exe,(unsigned long long)(ULONG_PTR)in,(unsigned long long)(ULONG_PTR)out);
    _putenv_s("DFM_TEST_SHELL_ASYNC_MS","33000");
    _putenv_s("DFM_TEST_SHELL_REF",kind);
    assert(CreateProcessW(exe,cmd,NULL,NULL,TRUE,CREATE_NO_WINDOW,NULL,NULL,&si,&pi));CloseHandle(in);CloseHandle(out);CloseHandle(pi.hThread);
    struct { sm_frame f; wchar_t path[12]; } q={{SM_MAGIC,sizeof(sm_frame)+12*sizeof(wchar_t),SM_QUERY,1,1,0,0,0,0,0},L"C:\\Windows\0"};
    DWORD done;assert(WriteFile(writer,&q,q.f.bytes,&done,NULL));
    sm_frame reply;assert(ReadFile(reader,&reply,sizeof reply,&done,NULL) && done==sizeof reply && shellmenu_frame_valid(&reply,true));
    char *payload=malloc(reply.bytes-sizeof reply);assert(payload);DWORD remain=reply.bytes-(DWORD)sizeof reply;
    while(remain) { assert(ReadFile(reader,payload,remain,&done,NULL) && done);remain-=done; }free(payload);
    sm_frame invoke={SM_MAGIC,sizeof(sm_frame),SM_INVOKE,1,1,103,0,0,0,0};assert(WriteFile(writer,&invoke,sizeof invoke,&done,NULL));
    assert(WaitForSingleObject(pi.hProcess,31000)==WAIT_TIMEOUT);
    assert(WaitForSingleObject(pi.hProcess,6000)==WAIT_OBJECT_0);
    DWORD code;assert(GetExitCodeProcess(pi.hProcess,&code) && code==0);
    CloseHandle(writer);CloseHandle(reader);CloseHandle(pi.hProcess);_putenv_s("DFM_TEST_SHELL_ASYNC_MS","");
    _putenv_s("DFM_TEST_SHELL_REF","");
    printf("PASS %s reference survives real 30-second idle timeout; helper exits after release\n",kind);
}
static void lost_ack(const char *log) {
    _putenv_s("DFM_TEST_SHELL_LOG",log);_putenv_s("DFM_TEST_SHELL_MENU","lost-ack");invoke_async();Sleep(300);
    assert(logged(log,"invoke"));
    FILE *f=fopen(log,"rb");assert(f);char text[128]={0};fread(text,1,sizeof text-1,f);fclose(f);
    assert(!strcmp(text,"invoke\n"));puts("PASS lost ACK action runs exactly once and shutdown drains INVOKE");
}
static void inflight_shutdown(const char *log) {
    _putenv_s("DFM_TEST_SHELL_LOG",log);_putenv_s("DFM_TEST_SHELL_MENU","slow-expand");
    uint32_t id=shellmenu_open(NULL,"C:\\Windows",NULL,0,0,(POINT){0,0});sm_result *r=answer();assert(!r->failed);free(r);
    shellmenu_expand(id,1);await_log(log,"expand");
    for(unsigned i=0;i<64;i++)shellmenu_expand(id,2);
    shellmenu_invoke(id,103);shellmenu_shutdown();
    ULONGLONG until=GetTickCount64()+4000;while(!logged(log,"invoke") && GetTickCount64()<until)Sleep(10);
    assert(logged(log,"invoke"));puts("PASS 64-hover burst during outstanding EXPAND preserves INVOKE at shutdown");
}
static void lifetime(void) {
    char tmp[MAX_PATH], log[MAX_PATH];
    assert(GetTempPathA(MAX_PATH,tmp)); snprintf(log,sizeof log,"%sshellmenu-lifetime-%lu.txt",tmp,GetCurrentProcessId());
    _putenv_s("DFM_TEST_SHELL_LOG",log); _putenv_s("DFM_TEST_SHELL_MENU","lifetime");
    uint32_t id=shellmenu_open(NULL,"C:\\Windows",NULL,0,0,(POINT){0,0}); sm_result *r=answer(); assert(!r->failed); free(r);
    shellmenu_invoke(id,103); shellmenu_shutdown();
    ULONGLONG until=GetTickCount64()+4000; bool finished=false;
    do {
        FILE *f=fopen(log,"rb"); if(f) { char text[64]={0}; fread(text,1,sizeof text-1,f); fclose(f); if(strstr(text,"finished"))finished=true; }
        if(!finished)Sleep(10);
    } while(!finished && GetTickCount64()<until);
    assert(finished); puts("PASS detached async invocation keeps both shell references across parent pipe EOF");
}
int main(int argc, char **argv) {
    int rc; if(shellmenu_helper_main(&rc)) return rc;
    SetErrorMode(SEM_NOGPFAULTERRORBOX); _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    shellmenu_test_mode(true);
    if(argc==2 && !strcmp(argv[1],"--lifetime-parent")) { invoke_async();ExitProcess(0); }
    cleaning(); filtering(); protocol();
    char appdata[MAX_PATH], crash[MAX_PATH];assert(GetTempPathA(MAX_PATH,appdata));
    snprintf(crash,sizeof crash,"%sno-crash-%lu",appdata,GetCurrentProcessId());assert(CreateDirectoryA(crash,NULL));_putenv_s("APPDATA",crash);
    strncat(crash,"\\dio-file-manager\\last-crash.txt",sizeof crash-strlen(crash)-1);
    isolation("fixture",false); isolation("crash",true); isolation("hang",true); lifetime();
    char tmp[MAX_PATH],log[MAX_PATH];assert(GetTempPathA(MAX_PATH,tmp));
    snprintf(log,sizeof log,"%sparent-exit-%lu.txt",tmp,GetCurrentProcessId());parent_exit(log);
    snprintf(log,sizeof log,"%slost-ack-%lu.txt",tmp,GetCurrentProcessId());lost_ack(log);
    snprintf(log,sizeof log,"%sinflight-%lu.txt",tmp,GetCurrentProcessId());inflight_shutdown(log);
    snprintf(log,sizeof log,"%sexpand-burst-%lu.txt",tmp,GetCurrentProcessId());expand_burst(log);
    _putenv_s("DFM_TEST_SHELL_MENU","lifetime");idle_lifetime("thread");idle_lifetime("process");
    assert(GetFileAttributesA(crash)==INVALID_FILE_ATTRIBUTES);puts("PASS helper crash leaves no last-crash.txt");
    puts("PASS shell menu console checks"); return 0;
}
