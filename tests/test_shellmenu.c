#define _CRT_SECURE_NO_WARNINGS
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
int main(void) {
    int rc; if(shellmenu_helper_main(&rc)) return rc;
    SetErrorMode(SEM_NOGPFAULTERRORBOX); _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    cleaning(); filtering(); protocol(); shellmenu_test_mode(true);
    isolation("fixture",false); isolation("crash",true); isolation("hang",true); lifetime();
    puts("PASS shell menu console checks"); return 0;
}
