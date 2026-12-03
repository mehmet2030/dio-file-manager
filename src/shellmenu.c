#define COBJMACROS
#define _CRT_SECURE_NO_WARNINGS
#include "shellmenu.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

void shellmenu_clean(const wchar_t *src, char *label, size_t cap, char *shortcut, size_t sc_cap) {
    wchar_t text[768], sc[128];
    unsigned n = 0, k = 0;
    while (*src && *src != L'\t' && n + 1 < 768) {
        if (src[0] == L'(' && src[1] == L'&' && src[2] && src[3] == L')') { src += 4; continue; }
        if (*src == L'&') { src++; if (*src != L'&') continue; }
        text[n++] = *src++;
    }
    while (n && text[n - 1] == L' ') n--;
    text[n] = 0;
    if (*src == L'\t') { src++; while (*src && k + 1 < 128) sc[k++] = *src++; }
    sc[k] = 0;
    if (cap) { label[0] = 0; WideCharToMultiByte(CP_UTF8, 0, text, -1, label, (int)cap, NULL, NULL); label[cap - 1] = 0; }
    if (sc_cap) { shortcut[0] = 0; WideCharToMultiByte(CP_UTF8, 0, sc, -1, shortcut, (int)sc_cap, NULL, NULL); shortcut[sc_cap - 1] = 0; }
}

static bool guid_verb(const wchar_t *s) {
    GUID g;
    return s[0] == L'{' && wcslen(s) == 38 && SUCCEEDED(CLSIDFromString(s, &g));
}

unsigned shellmenu_filter(sm_row *rows, unsigned count, bool root, bool background) {
    static const wchar_t *const verbs[] = {L"open",L"opennewprocess",L"opennewwindow",L"explore",L"openas",L"cut",L"copy",L"paste",L"delete",L"rename",L"properties",L"copyaspath",L"pintohome",L"pintohomefile"};
    unsigned n = 0;
    for (unsigned i = 0; i < count; i++) {
        sm_row *r = rows + i;
        bool drop = false;
        if (!(r->flags & SM_SEPARATOR) && !r->label[0]) continue;
        if (root && !r->submenu) {
            for (unsigned j = 0; j < sizeof verbs / sizeof *verbs; j++) if (!_wcsicmp(r->verb, verbs[j])) drop = true;
            if (background && (!_wcsicmp(r->verb, L"openinterminal") || !_wcsicmp(r->verb, L"{9F156763-7844-4DC4-B2B1-901F640F5155}"))) drop = true;
        }
        if (!r->submenu && !(r->flags & SM_SEPARATOR)) for (unsigned j = 0; j < count; j++) {
            sm_row *other = rows + j;
            if (j != i && !other->submenu && !(other->flags & SM_SEPARATOR) && !strcmp(r->label, other->label) &&
                !r->verb[0] && guid_verb(other->verb)) drop = true;
        }
        if (drop) continue;
        if ((r->flags & SM_SEPARATOR) && (!n || (rows[n - 1].flags & SM_SEPARATOR))) continue;
        if (n != i) rows[n] = *r;
        n++;
    }
    if (n && (rows[n - 1].flags & SM_SEPARATOR)) n--;
    return n;
}

bool shellmenu_frame_valid(const sm_frame *f, bool reply) {
    if (f->magic != SM_MAGIC || f->bytes < sizeof *f || f->bytes > SM_FRAME_MAX || !f->helper || !f->session) return false;
    if (reply) return f->op == SM_REPLY && f->count <= SM_ROWS && f->bytes == sizeof *f + f->count * sizeof(sm_row);
    if (f->op < SM_QUERY || f->op > SM_INVOKE) return false;
    if (f->op == SM_QUERY) return f->count <= 128 && f->bytes > sizeof *f && (f->bytes - sizeof *f) % sizeof(wchar_t) == 0;
    return f->bytes == sizeof *f && !f->count;
}
bool shellmenu_query_valid(const sm_frame *f) {
    if (!shellmenu_frame_valid(f, false) || f->op != SM_QUERY) return false;
    const wchar_t *p = (const wchar_t *)(f + 1), *end = (const wchar_t *)((const char *)f + f->bytes);
    for (unsigned i = 0; i <= f->count; i++) {
        const wchar_t *start = p;
        while (p < end && *p) p++;
        if (p == end || (p == start && (!f->count || i > 0)) || p - start >= 32768) return false;
        p++;
    }
    return p + 1 == end && !*p;
}

/* GDI menu bitmaps are PARGB; CUI's image shader multiplies straight RGB by alpha. */
void shellmenu_pixels(unsigned char *p, unsigned count) {
    bool alpha = false;
    for (unsigned i = 0; i < count; i++) if (p[4 * i + 3]) alpha = true;
    for (unsigned i = 0; i < count; i++, p += 4) {
        unsigned b = p[0], a = alpha ? p[3] : 255;
        p[0] = (unsigned char)(a ? min(255, p[2] * 255 / a) : 0);
        p[1] = (unsigned char)(a ? min(255, p[1] * 255 / a) : 0);
        p[2] = (unsigned char)(a ? min(255, b * 255 / a) : 0); p[3] = (unsigned char)a;
    }
}

static bool read_exact(HANDLE h, void *p, DWORD bytes) {
    DWORD got;
    while (bytes) { if (!ReadFile(h, p, bytes, &got, NULL) || !got) return false; bytes -= got; p = (char *)p + got; }
    return true;
}
static bool write_exact(HANDLE h, const void *p, DWORD bytes) {
    DWORD done;
    while (bytes) { if (!WriteFile(h, p, bytes, &done, NULL) || !done) return false; bytes -= done; p = (const char *)p + done; }
    return true;
}

/* The window thread only queues snapshots. Process startup, pipe writes and reads belong to this worker. */
typedef struct request { struct request *next; sm_frame f; wchar_t paths[1]; } request;
enum { REQUEST_MAX = 16 };
static struct {
    SRWLOCK lock;
    HANDLE wake, stop, thread;
    request *head, *tail;
    sm_result *results;
    HWND notify;
    uint32_t session;
    unsigned queued;
    bool test;
} client = { .lock = SRWLOCK_INIT };
typedef struct connection { HANDLE process, in, out; DWORD pid; uint32_t id; } connection;

static void disconnect(connection *c, bool kill) {
    if (c->in) CloseHandle(c->in);
    if (c->out) CloseHandle(c->out);
    if (c->process) { if (kill) TerminateProcess(c->process, ERROR_TIMEOUT); CloseHandle(c->process); }
    memset(c, 0, sizeof *c);
}

static bool connect_helper(connection *c) {
    static uint32_t serial;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE input = NULL, output = NULL;
    STARTUPINFOEXW si = {0}; PROCESS_INFORMATION pi = {0};
    wchar_t exe[32768], cmd[33000], system[MAX_PATH];
    SIZE_T size = 0;
    bool ok = false;
    if (!CreatePipe(&input, &c->in, &sa, 0) || !CreatePipe(&c->out, &output, &sa, 0)) goto done;
    SetHandleInformation(c->in, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(c->out, HANDLE_FLAG_INHERIT, 0);
    if (!GetModuleFileNameW(NULL, exe, 32768) || !GetSystemDirectoryW(system, MAX_PATH)) goto done;
    c->id = ++serial;
    _snwprintf_s(cmd, 33000, _TRUNCATE, L"\"%s\" --shell-menu %llu %llu %u %u", exe,
        (unsigned long long)(ULONG_PTR)input, (unsigned long long)(ULONG_PTR)output, c->id, client.test ? 1u : 0u);
    si.StartupInfo.cb = sizeof si;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    si.lpAttributeList = malloc(size);
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size)) goto done;
    HANDLE handles[] = {input, output};
    if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof handles, NULL, NULL))
        ok = CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL, system, &si.StartupInfo, &pi) != 0;
    DeleteProcThreadAttributeList(si.lpAttributeList);
done:
    free(si.lpAttributeList);
    if (input) CloseHandle(input); if (output) CloseHandle(output);
    if (ok) { c->process = pi.hProcess; c->pid = pi.dwProcessId; CloseHandle(pi.hThread); }
    else disconnect(c, false);
    return ok;
}

static bool timed_read(connection *c, void *p, DWORD bytes, ULONGLONG until) {
    while (bytes) {
        DWORD available = 0, got;
        if (WaitForSingleObject(client.stop, 0) == WAIT_OBJECT_0 || GetTickCount64() >= until ||
            !PeekNamedPipe(c->out, NULL, 0, NULL, &available, NULL)) return false;
        if (!available) { WaitForSingleObject(client.stop, 5); continue; }
        if (!ReadFile(c->out, p, min(bytes, available), &got, NULL) || !got) return false;
        bytes -= got; p = (char *)p + got;
    }
    return true;
}

static DWORD WINAPI client_worker(void *unused) {
    connection c = {0};
    (void)unused;
    for (;;) {
        HANDLE events[] = {client.stop, client.wake};
        bool stopping = WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0;
        for (;;) {
            AcquireSRWLockExclusive(&client.lock);
            request *q = client.head;
            if (q) { client.head = q->next; client.queued--; if (!client.head) client.tail = NULL; }
            uint32_t current = client.session;
            ReleaseSRWLockExclusive(&client.lock);
            if (!q) break;
            if (stopping && q->f.op != SM_INVOKE && q->f.op != SM_CLOSE) { free(q); continue; }
            if (q->f.op != SM_CLOSE && q->f.op != SM_INVOKE && q->f.session != current) { free(q); continue; }
            if (c.process && WaitForSingleObject(c.process, 0) != WAIT_TIMEOUT) disconnect(&c, false);
            if (!c.process && q->f.op != SM_QUERY) { free(q); continue; }
            bool ok = c.process || connect_helper(&c);
            q->f.helper = c.id;
            if (q->f.op == SM_INVOKE) {
                /* No read, retry, timeout or kill after delivery may have started an external action. */
                if (ok) { AllowSetForegroundWindow(c.pid); write_exact(c.in, &q->f, q->f.bytes); }
                disconnect(&c, false); free(q); continue;
            }
            if (ok) ok = write_exact(c.in, &q->f, q->f.bytes);
            if (q->f.op != SM_CLOSE) {
                sm_frame f = {0}; ULONGLONG until = GetTickCount64() + 3000;
                sm_result *r = calloc(1, sizeof *r);
                if (ok) ok = timed_read(&c, &f, sizeof f, until) && shellmenu_frame_valid(&f, true) && f.helper == c.id && f.session == q->f.session && f.token == q->f.token;
                if (ok && r) ok = timed_read(&c, r->rows, (DWORD)(f.count * sizeof(sm_row)), until);
                if (r) {
                    r->session = q->f.session; r->token = q->f.token; r->count = ok ? f.count : 0; r->failed = !ok || f.flags != 0;
                    if (!ok && c.process) GetExitCodeProcess(c.process, &r->exit_code);
                    for (unsigned i = 0; i < r->count; i++) {
                        sm_row *row = r->rows + i;
                        if (!memchr(row->label, 0, sizeof row->label) || !memchr(row->shortcut, 0, sizeof row->shortcut) ||
                            row->cmd > 0x7fff || row->submenu > 512 || row->icon_w > SM_ICON || row->icon_h > SM_ICON) { r->count = 0; r->failed = true; ok = false; break; }
                    }
                    AcquireSRWLockExclusive(&client.lock);
                    if (client.session == r->session) { r->next = client.results; client.results = r; r = NULL; PostMessageW(client.notify, WM_DFM_SHELLMENU, 0, 0); }
                    ReleaseSRWLockExclusive(&client.lock); free(r);
                } else ok = false;
            }
            if (!ok) {
                bool action = false;
                AcquireSRWLockShared(&client.lock);
                for (request *pending = client.head; pending; pending = pending->next)
                    if (pending->f.op == SM_INVOKE && pending->f.session == q->f.session) action = true;
                ReleaseSRWLockShared(&client.lock);
                if (!action) disconnect(&c, true);
            }
            free(q);
        }
        if (stopping) break;
    }
    disconnect(&c, false);
    return 0;
}

static bool enqueue(request *q) {
    if (!q) return false;
    AcquireSRWLockExclusive(&client.lock);
    /* Retain action ordering; stale enumeration snapshots need no pipe round trip. */
    request **p = &client.head;
    client.tail = NULL;
    while (*p) {
        request *old = *p;
        if (((old->f.op == SM_QUERY || old->f.op == SM_EXPAND) && old->f.session != client.session) ||
            (old->f.op == SM_EXPAND && (q->f.op == SM_EXPAND || q->f.op == SM_INVOKE || q->f.op == SM_CLOSE))) {
            *p = old->next; client.queued--; free(old);
        } else { client.tail = old; p = &old->next; }
    }
    if (client.queued == REQUEST_MAX) { ReleaseSRWLockExclusive(&client.lock); free(q); return false; }
    if (client.tail) client.tail->next = q; else client.head = q;
    client.tail = q; client.queued++;
    ReleaseSRWLockExclusive(&client.lock);
    SetEvent(client.wake);
    return true;
}
static void command(uint32_t session, unsigned op, uint32_t token) {
    if (!client.thread) return;
    request *q = calloc(1, sizeof *q); if (!q) return;
    q->f = (sm_frame){SM_MAGIC, sizeof(sm_frame), op, 1, session, token, 0, 0, 0, 0}; enqueue(q);
}
void shellmenu_test_mode(bool enabled) { client.test = enabled; }
uint32_t shellmenu_open(HWND notify, const char *folder, const char *const *paths, size_t count, unsigned flags, POINT point) {
    if (count > 128) return 0;
    if (!client.thread) {
        client.wake = CreateEventW(NULL, FALSE, FALSE, NULL); client.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (client.wake && client.stop) client.thread = CreateThread(NULL, 0, client_worker, NULL, 0, NULL);
        if (!client.thread) return 0;
    }
    size_t units = 1;
    for (size_t i = 0; i <= count; i++) { int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, i ? paths[i - 1] : folder, -1, NULL, 0); if (n <= 0) return 0; units += (size_t)n; }
    if (units > (SM_FRAME_MAX - sizeof(sm_frame)) / sizeof(wchar_t)) return 0;
    request *q = calloc(1, sizeof *q + units * sizeof(wchar_t)); if (!q) return 0;
    AcquireSRWLockExclusive(&client.lock); uint32_t id = ++client.session; client.notify = notify; ReleaseSRWLockExclusive(&client.lock);
    q->f = (sm_frame){SM_MAGIC, (uint32_t)(sizeof(sm_frame) + units * sizeof(wchar_t)), SM_QUERY, 1, id, 0, (uint32_t)count, flags, point.x, point.y};
    wchar_t *p = q->paths;
    for (size_t i = 0; i <= count; i++) p += MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, i ? paths[i - 1] : folder, -1, p, (int)units);
    return enqueue(q) ? id : 0;
}
void shellmenu_expand(uint32_t session, uint32_t token) { command(session, SM_EXPAND, token); }
void shellmenu_invoke(uint32_t session, uint32_t cmd) { command(session, SM_INVOKE, cmd); }
void shellmenu_close(void) {
    AcquireSRWLockExclusive(&client.lock); uint32_t id = client.session++; ReleaseSRWLockExclusive(&client.lock);
    if (id) command(id, SM_CLOSE, 0);
}
sm_result *shellmenu_take(void) {
    AcquireSRWLockExclusive(&client.lock); sm_result *r = client.results;
    if (r) client.results = r->next;
    ReleaseSRWLockExclusive(&client.lock); return r;
}
void shellmenu_shutdown(void) {
    if (client.thread) { SetEvent(client.stop); CancelSynchronousIo(client.thread); WaitForSingleObject(client.thread, INFINITE); CloseHandle(client.thread); CloseHandle(client.wake); CloseHandle(client.stop); client.thread = NULL; }
    request *q; while ((q = client.head) != NULL) { client.head = q->next; free(q); } client.tail = NULL; client.queued = 0;
    sm_result *r; while ((r = shellmenu_take()) != NULL) free(r);
}

/* Everything below runs before GUI startup, install-gate leases and crash reporting. */
typedef struct process_ref { IUnknown iface; LONG refs; HWND hwnd; } process_ref;
static HRESULT STDMETHODCALLTYPE ref_query(IUnknown *self, REFIID iid, void **out) {
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown)) return E_NOINTERFACE;
    *out = self; IUnknown_AddRef(self); return S_OK;
}
static ULONG STDMETHODCALLTYPE ref_add(IUnknown *self) { return (ULONG)InterlockedIncrement(&((process_ref *)self)->refs); }
static ULONG STDMETHODCALLTYPE ref_release(IUnknown *self) {
    process_ref *r = (process_ref *)self; LONG n = InterlockedDecrement(&r->refs); PostMessageW(r->hwnd, WM_APP + 2, 0, 0); return (ULONG)n;
}
static IUnknownVtbl ref_vtbl = {ref_query, ref_add, ref_release};
typedef struct menu_token { HMENU menu; UINT position; } menu_token;
static struct {
    HWND hwnd;
    HANDLE in, out, reader, slots;
    uint32_t id, session, flags;
    POINT point;
    wchar_t folder[32768];
    HMENU root;
    IContextMenu *cm; IContextMenu2 *cm2; IContextMenu3 *cm3;
    menu_token tokens[513]; unsigned tokens_n;
    LONG thread_refs, thread_base, process_base;
    IUnknown *thread_ref;
    process_ref process;
    bool eof, test, fixture, invoked;
    ULONGLONG idle;
} helper;

static void session_end(void) {
    if (helper.root) DestroyMenu(helper.root); helper.root = NULL;
    if (helper.cm3) IContextMenu3_Release(helper.cm3); helper.cm3 = NULL;
    if (helper.cm2) IContextMenu2_Release(helper.cm2); helper.cm2 = NULL;
    if (helper.cm) IContextMenu_Release(helper.cm); helper.cm = NULL;
    helper.tokens_n = 0; helper.session = 0; helper.idle = GetTickCount64();
    SetTimer(helper.hwnd, 1, 30000, NULL);
}
static BOOL CALLBACK owned_dialog(HWND h, LPARAM p) {
    /* Windows keeps a hidden default IME owned by the STA; it is not an extension dialog. */
    wchar_t cls[16];
    if (!IsWindowVisible(h) && GetClassNameW(h, cls, 16) && !wcscmp(cls, L"IME")) return TRUE;
    for (HWND owner = GetWindow(h, GW_OWNER); owner; owner = GetWindow(owner, GW_OWNER))
        if (owner == helper.hwnd) { *(bool *)p = true; break; }
    return TRUE;
}
static bool can_exit(void) {
    bool owned = false; EnumWindows(owned_dialog, (LPARAM)&owned);
    return !helper.session && InterlockedCompareExchange(&helper.thread_refs, 0, 0) <= helper.thread_base &&
        InterlockedCompareExchange(&helper.process.refs, 0, 0) <= helper.process_base && !owned;
}
static void check_exit(void) {
    if (!helper.session && (helper.eof || GetTickCount64() - helper.idle >= 30000)) {
        if (can_exit()) PostQuitMessage(0); else SetTimer(helper.hwnd, 1, 200, NULL);
    }
}
static void pump(unsigned milliseconds) {
    ULONGLONG end = GetTickCount64() + milliseconds;
    MSG m;
    do {
        while (PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE)) {
            /* Keep INVOKE ahead of pipe EOF while a dynamic submenu pumps messages. */
            if (m.message == WM_APP + 1 || m.message == WM_APP + 3 || m.message == WM_QUIT) return;
            if (!PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) break;
            TranslateMessage(&m); DispatchMessageW(&m);
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
    } while (GetTickCount64() < end);
}
static void bitmap(sm_row *r, HBITMAP image) {
    if ((ULONG_PTR)image <= 11 || image == HBMMENU_CALLBACK) return;
    BITMAP bm;
    if (!GetObjectW(image, sizeof bm, &bm) || bm.bmWidth <= 0 || bm.bmWidth > SM_ICON || bm.bmHeight <= 0 || bm.bmHeight > SM_ICON) return;
    BITMAPINFO info = {0}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); info.bmiHeader.biWidth = bm.bmWidth;
    info.bmiHeader.biHeight = -bm.bmHeight; info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    HDC dc = GetDC(NULL); int n = GetDIBits(dc, image, 0, (UINT)bm.bmHeight, r->rgba, &info, DIB_RGB_COLORS); ReleaseDC(NULL, dc);
    if (n != bm.bmHeight) return;
    r->icon_w = (uint32_t)bm.bmWidth; r->icon_h = (uint32_t)bm.bmHeight;
    shellmenu_pixels(r->rgba, r->icon_w * r->icon_h);
}

static unsigned token_for(HMENU menu, UINT position) {
    for (unsigned i = 1; i <= helper.tokens_n; i++) if (helper.tokens[i].menu == menu) return i;
    if (helper.tokens_n == 512) return 0;
    unsigned i = ++helper.tokens_n; helper.tokens[i] = (menu_token){menu, position}; return i;
}
static unsigned enumerate(HMENU menu, sm_row *rows) {
    unsigned n = 0; int total = GetMenuItemCount(menu);
    for (int i = 0; i < total && n < SM_ROWS; i++) {
        wchar_t label[768] = L""; MENUITEMINFOW mi = {0}; mi.cbSize = sizeof mi;
        mi.fMask = MIIM_STRING | MIIM_ID | MIIM_SUBMENU | MIIM_STATE | MIIM_FTYPE | MIIM_BITMAP;
        mi.dwTypeData = label; mi.cch = 767;
        if (!GetMenuItemInfoW(menu, (UINT)i, TRUE, &mi)) continue;
        sm_row *r = rows + n; memset(r, 0, sizeof *r);
        if (mi.fType & MFT_SEPARATOR) r->flags |= SM_SEPARATOR;
        else if (!label[0]) continue;
        if (mi.fState & MFS_DISABLED) r->flags |= SM_DISABLED;
        if (mi.fState & MFS_CHECKED) r->flags |= SM_CHECKED;
        if (mi.fState & MFS_DEFAULT) r->flags |= SM_DEFAULT;
        if (mi.fType & MFT_RADIOCHECK) r->flags |= SM_RADIO;
        r->cmd = mi.wID <= 0x7fff ? mi.wID : 0;
        if (mi.hSubMenu) r->submenu = token_for(mi.hSubMenu, (UINT)i);
        if (mi.hSubMenu ? !r->submenu : !r->cmd) r->flags |= SM_DISABLED;
        shellmenu_clean(label, r->label, sizeof r->label, r->shortcut, sizeof r->shortcut);
        if (r->cmd && helper.cm) IContextMenu_GetCommandString(helper.cm, r->cmd - 1, GCS_VERBW, NULL, (LPSTR)r->verb, 127);
        r->verb[127] = 0; bitmap(r, mi.hbmpItem); n++;
    }
    return shellmenu_filter(rows, n, menu == helper.root, helper.folder[0] && (helper.flags & 0x100));
}

static HRESULT query_shell(const sm_frame *f) {
    const wchar_t *p = (const wchar_t *)(f + 1), *end = (const wchar_t *)((const char *)f + f->bytes);
    const wchar_t *paths[129];
    for (unsigned i = 0; i <= f->count; i++) {
        paths[i] = p; while (p < end && *p) p++;
        if (p == end) return E_INVALIDARG; p++;
    }
    if (p + 1 != end || *p || wcslen(paths[0]) >= 32768) return E_INVALIDARG;
    wcscpy(helper.folder, paths[0]);
    if (f->count) {
        wcscpy(helper.folder, paths[1]);
        wchar_t *slash = wcsrchr(helper.folder, L'\\');
        if (!slash) return E_INVALIDARG;
        slash[slash == helper.folder + 2 ? 1 : 0] = 0;
    }
    IShellFolder *parent = NULL;
    PIDLIST_ABSOLUTE pidls[128] = {0}; PCUITEMID_CHILD children[128] = {0};
    HRESULT hr;
    if (!f->count) {
        PIDLIST_ABSOLUTE pidl = NULL;
        hr = SHParseDisplayName(paths[0], NULL, &pidl, 0, NULL);
        if (SUCCEEDED(hr)) hr = SHBindToObject(NULL, pidl, NULL, &IID_IShellFolder, (void **)&parent);
        if (SUCCEEDED(hr)) hr = IShellFolder_CreateViewObject(parent, helper.hwnd, &IID_IContextMenu, (void **)&helper.cm);
        CoTaskMemFree(pidl);
    } else {
        hr = S_OK;
        for (unsigned i = 0; i < f->count && SUCCEEDED(hr); i++) {
            hr = SHParseDisplayName(paths[i + 1], NULL, &pidls[i], 0, NULL);
            if (SUCCEEDED(hr)) {
                IShellFolder *folder = NULL;
                hr = SHBindToParent(pidls[i], &IID_IShellFolder, (void **)&folder, &children[i]);
                if (!i && SUCCEEDED(hr)) parent = folder; else if (folder) IShellFolder_Release(folder);
                if (i && SUCCEEDED(hr)) {
                    PIDLIST_ABSOLUTE a = ILCloneFull(pidls[0]), b = ILCloneFull(pidls[i]);
                    if (!a || !b) hr = E_OUTOFMEMORY;
                    else { ILRemoveLastID(a); ILRemoveLastID(b); if (!ILIsEqual(a, b)) hr = E_INVALIDARG; }
                    CoTaskMemFree(a); CoTaskMemFree(b);
                }
            }
        }
        if (SUCCEEDED(hr)) hr = IShellFolder_GetUIObjectOf(parent, helper.hwnd, f->count, children, &IID_IContextMenu, NULL, (void **)&helper.cm);
        for (unsigned i = 0; i < f->count; i++) CoTaskMemFree(pidls[i]);
    }
    if (parent) IShellFolder_Release(parent);
    if (FAILED(hr)) return hr;
    IContextMenu_QueryInterface(helper.cm, &IID_IContextMenu3, (void **)&helper.cm3);
    if (!helper.cm3) IContextMenu_QueryInterface(helper.cm, &IID_IContextMenu2, (void **)&helper.cm2);
    helper.root = CreatePopupMenu();
    return helper.root ? IContextMenu_QueryContextMenu(helper.cm, helper.root, 0, 1, 0x7fff, CMF_NORMAL | CMF_EXPLORE | ((f->flags & SM_EXTENDED) ? CMF_EXTENDEDVERBS : 0)) : E_OUTOFMEMORY;
}

static void fixture_rows(sm_result *r) {
    unsigned n = r->token == 3 ? 30 : 5;
    r->count = n;
    for (unsigned i = 0; i < n; i++) {
        sm_row *row = r->rows + i; row->cmd = 100 + i;
        snprintf(row->label, sizeof row->label, "Option %u", i + 1);
        if (i == 0) { strcpy(row->label, r->token == 0 ? "7-Zip" : r->token == 1 ? "CRC SHA" : "More checks"); if (r->token < 3) row->submenu = r->token + 1; }
        const char *mode = getenv("DFM_TEST_SHELL_MENU");
        if (mode && !strcmp(mode, "changing") && !i) snprintf(row->label, sizeof row->label, "Changing %u", helper.session);
        if (mode && !strcmp(mode, "depth") && !i) row->submenu = r->token + 1;
        if (i == 1) { strcpy(row->label, "Disabled"); row->flags = SM_DISABLED; }
        if (i == 2) { row->flags = SM_SEPARATOR; row->label[0] = 0; }
        if (i == 3) { strcpy(row->label, "پوشه تست و یک نام فارسی خیلی طولانی برای بررسی نمایش منو"); row->flags = SM_CHECKED | SM_RADIO; }
        if (i == 4) row->flags = SM_DEFAULT;
        if (mode && !strcmp(mode, "disabled") && r->token && !(row->flags & SM_SEPARATOR)) { row->flags = SM_DISABLED; row->submenu = 0; }
        row->icon_w = row->icon_h = 16;
        for (unsigned k = 0; k < 256; k++) { row->rgba[4*k] = i == 0 ? 50 : 8; row->rgba[4*k+1] = i == 0 ? 25 : 8; row->rgba[4*k+2] = 8; row->rgba[4*k+3] = i == 0 ? 128 : 255; }
        shellmenu_pixels(row->rgba, 256);
    }
    const char *mode = getenv("DFM_TEST_SHELL_MENU");
    if (mode && !strcmp(mode, "sibling-return")) {
        r->count = r->token < 2 ? 2 : 1;
        for (unsigned i = 0; i < r->count; i++) {
            sm_row *row = r->rows + i; row->flags = 0;
            row->submenu = r->token == 0 ? i + 1 : r->token == 1 ? i + 3 : 0;
            strcpy(row->label, r->token == 0 ? (i ? "B" : "A") : r->token == 1 ? (i ? "Y" : "X") : r->token == 2 ? "B loaded" : r->token == 3 ? "X loaded" : "Y loaded");
        }
    }
}

typedef struct fixture_async { IUnknown *thread, *process; } fixture_async;
static void fixture_log(const char *text) {
    const char *path = getenv("DFM_TEST_SHELL_LOG");
    if (path) { FILE *f = fopen(path, "ab"); if (f) { fprintf(f, "%s\n", text); fclose(f); } }
}
static DWORD WINAPI fixture_work(void *data) {
    fixture_async *work = data;
    const char *delay = getenv("DFM_TEST_SHELL_ASYNC_MS");
    Sleep(delay ? min(40000u, strtoul(delay, NULL, 10)) : 650); fixture_log("finished");
    if (work->thread) IUnknown_Release(work->thread);
    if (work->process) IUnknown_Release(work->process);
    free(work); return 0;
}

static void request_run(sm_frame *f) {
    if (f->helper != helper.id) return;
    if (f->op == SM_CLOSE) { if (f->session == helper.session) { if (helper.fixture) fixture_log("close"); session_end(); } check_exit(); return; }
    HRESULT hr = S_OK;
    if (f->op == SM_QUERY) {
        session_end(); helper.session = f->session; helper.flags = f->flags | (!f->count ? 0x100u : 0);
        helper.point = (POINT){f->x, f->y}; SetWindowPos(helper.hwnd, NULL, f->x, f->y, 0, 0, SWP_NOACTIVATE | SWP_NOZORDER);
        KillTimer(helper.hwnd, 1);
        const char *mode = helper.test ? getenv("DFM_TEST_SHELL_MENU") : NULL;
        helper.fixture = mode != NULL;
        if (mode && !strcmp(mode, "crash")) { RaiseException(0xC0000005, EXCEPTION_NONCONTINUABLE, 0, NULL); return; }
        if (mode && !strcmp(mode, "hang")) Sleep(10000);
        if (mode && !strcmp(mode, "slow")) Sleep(750);
        if (!helper.fixture) hr = query_shell(f);
    } else if (f->session != helper.session) return;
    if (helper.fixture && f->op == SM_EXPAND && !strcmp(getenv("DFM_TEST_SHELL_MENU"), "slow-expand")) { fixture_log("expand"); Sleep(750); }
    if (helper.fixture && f->op == SM_EXPAND && !strcmp(getenv("DFM_TEST_SHELL_MENU"), "sibling-return")) {
        char entry[32]; snprintf(entry, sizeof entry, "expand %u", f->token); fixture_log(entry);
        if (f->token == 3) Sleep(2500);
    }
    if (f->op == SM_INVOKE) {
        helper.invoked = true;
        if (helper.fixture) {
            fixture_log("invoke");
            const char *mode = getenv("DFM_TEST_SHELL_MENU");
            if (mode && !strcmp(mode, "lifetime")) {
                fixture_async *work = calloc(1, sizeof *work);
                if (work && SUCCEEDED(SHGetThreadRef(&work->thread)) && SUCCEEDED(SHGetInstanceExplorer(&work->process))) {
                    const char *kind = getenv("DFM_TEST_SHELL_REF");
                    if (kind && !strcmp(kind, "thread")) { IUnknown_Release(work->process); work->process = NULL; }
                    if (kind && !strcmp(kind, "process")) { IUnknown_Release(work->thread); work->thread = NULL; }
                    HANDLE thread = CreateThread(NULL, 0, fixture_work, work, 0, NULL);
                    if (thread) CloseHandle(thread); else { if (work->thread) IUnknown_Release(work->thread); if (work->process) IUnknown_Release(work->process); free(work); }
                } else { if (work && work->thread) IUnknown_Release(work->thread); free(work); }
            }
            if (mode && !strcmp(mode, "lost-ack")) { session_end(); helper.eof = true; check_exit(); return; }
        }
        if (helper.cm && f->token && f->token <= 0x7fff) {
            CMINVOKECOMMANDINFOEX ci = {0}; char dir[32768]; BOOL lossy = FALSE;
            ci.cbSize = sizeof ci; ci.fMask = CMIC_MASK_UNICODE | CMIC_MASK_ASYNCOK | CMIC_MASK_PTINVOKE |
                ((helper.flags & SM_SHIFT) ? CMIC_MASK_SHIFT_DOWN : 0) | ((helper.flags & SM_CTRL) ? CMIC_MASK_CONTROL_DOWN : 0);
            ci.hwnd = helper.hwnd; ci.lpVerb = MAKEINTRESOURCEA(f->token - 1); ci.lpVerbW = MAKEINTRESOURCEW(f->token - 1);
            ci.lpDirectoryW = helper.folder;
            if (WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, helper.folder, -1, dir, sizeof dir, NULL, &lossy) && !lossy) ci.lpDirectory = dir;
            ci.nShow = SW_SHOWNORMAL; ci.ptInvoke = helper.point; SetForegroundWindow(helper.hwnd);
            IContextMenu_InvokeCommand(helper.cm, (CMINVOKECOMMANDINFO *)&ci);
        }
        session_end(); check_exit(); return;
    }
    sm_result *r = calloc(1, sizeof *r); if (!r) return;
    r->token = f->token;
    if (helper.fixture) {
        fixture_rows(r);
        const char *mode = getenv("DFM_TEST_SHELL_MENU");
        static unsigned empty_tries;
        if (mode && !strcmp(mode, "empty") && r->token && !empty_tries++) r->count = 0;
    }
    else if (SUCCEEDED(hr)) {
        HMENU menu = helper.root;
        if (f->op == SM_EXPAND) {
            if (!f->token || f->token > helper.tokens_n) hr = E_INVALIDARG;
            else {
                menu_token t = helper.tokens[f->token]; menu = t.menu;
                if (helper.cm3) IContextMenu3_HandleMenuMsg2(helper.cm3, WM_INITMENUPOPUP, (WPARAM)menu, MAKELPARAM(t.position, FALSE), NULL);
                else if (helper.cm2) IContextMenu2_HandleMenuMsg(helper.cm2, WM_INITMENUPOPUP, (WPARAM)menu, MAKELPARAM(t.position, FALSE));
                pump(120);
                if (!GetMenuItemCount(menu)) {
                    if (helper.cm3) IContextMenu3_HandleMenuMsg2(helper.cm3, WM_INITMENUPOPUP, (WPARAM)menu, MAKELPARAM(t.position, FALSE), NULL);
                    else if (helper.cm2) IContextMenu2_HandleMenuMsg(helper.cm2, WM_INITMENUPOPUP, (WPARAM)menu, MAKELPARAM(t.position, FALSE));
                    pump(120);
                }
            }
        }
        if (SUCCEEDED(hr) && menu) r->count = enumerate(menu, r->rows);
    }
    sm_frame reply = {SM_MAGIC, (uint32_t)(sizeof(sm_frame) + r->count * sizeof(sm_row)), SM_REPLY, helper.id, helper.session, f->token, r->count, FAILED(hr) ? 1u : 0u, 0, 0};
    write_exact(helper.out, &reply, sizeof reply); if (r->count) write_exact(helper.out, r->rows, (DWORD)(r->count * sizeof(sm_row)));
    free(r);
}

static DWORD WINAPI helper_reader(void *unused) {
    (void)unused;
    sm_frame f;
    while (read_exact(helper.in, &f, sizeof f) && shellmenu_frame_valid(&f, false)) {
        sm_frame *q = malloc(f.bytes); if (!q) break; *q = f;
        if (!read_exact(helper.in, q + 1, f.bytes - sizeof f)) { free(q); break; }
        if (f.op == SM_QUERY && !shellmenu_query_valid(q)) { free(q); break; }
        if (WaitForSingleObject(helper.slots, INFINITE) != WAIT_OBJECT_0) { free(q); break; }
        if (!PostMessageW(helper.hwnd, WM_APP + 1, 0, (LPARAM)q)) { free(q); break; }
    }
    PostMessageW(helper.hwnd, WM_APP + 3, 0, 0); return 0;
}
static LRESULT CALLBACK helper_window(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_APP + 1) { sm_frame *q = (sm_frame *)l; request_run(q); free(q); ReleaseSemaphore(helper.slots, 1, NULL); return 0; }
    if (m == WM_APP + 3) { helper.eof = true; if (!helper.invoked) session_end(); check_exit(); return 0; }
    if (m == WM_TIMER || m == WM_APP + 2) { check_exit(); return 0; }
    if (m == WM_INITMENUPOPUP || m == WM_DRAWITEM || m == WM_MEASUREITEM || m == WM_MENUCHAR) {
        LRESULT result = 0;
        if (helper.cm3 && SUCCEEDED(IContextMenu3_HandleMenuMsg2(helper.cm3, m, w, l, &result))) return result;
        if (helper.cm2 && SUCCEEDED(IContextMenu2_HandleMenuMsg(helper.cm2, m, w, l))) return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
bool shellmenu_helper_main(int *exit_code) {
    int argc; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool match = argv && argc > 1 && !wcscmp(argv[1], L"--shell-menu");
    if (!match) { if (argv) LocalFree(argv); return false; }
    *exit_code = 2; SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    if (argc != 6) { LocalFree(argv); return true; }
    helper.in = (HANDLE)(ULONG_PTR)_wcstoui64(argv[2], NULL, 10); helper.out = (HANDLE)(ULONG_PTR)_wcstoui64(argv[3], NULL, 10);
    helper.id = (uint32_t)wcstoul(argv[4], NULL, 10); helper.test = wcstoul(argv[5], NULL, 10) != 0;
    LocalFree(argv);
    if (FAILED(OleInitialize(NULL))) return true;
    WNDCLASSW wc = {0}; wc.lpfnWndProc = helper_window; wc.hInstance = GetModuleHandleW(NULL); wc.lpszClassName = L"DioShellMenuSTA";
    RegisterClassW(&wc);
    helper.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    if (!helper.hwnd) { OleUninitialize(); return true; }
    SHCreateThreadRef(&helper.thread_refs, &helper.thread_ref); SHSetThreadRef(helper.thread_ref);
    helper.process.iface.lpVtbl = &ref_vtbl; helper.process.refs = 1; helper.process.hwnd = helper.hwnd;
    SHSetInstanceExplorer(&helper.process.iface);
    helper.thread_base = helper.thread_refs; helper.process_base = helper.process.refs;
    helper.idle = GetTickCount64(); SetTimer(helper.hwnd, 1, 30000, NULL);
    helper.slots = CreateSemaphoreW(NULL, REQUEST_MAX, REQUEST_MAX, NULL);
    helper.reader = helper.slots ? CreateThread(NULL, 0, helper_reader, NULL, 0, NULL) : NULL;
    MSG msg;
    if (helper.reader) while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    session_end(); CancelSynchronousIo(helper.reader);
    if (helper.reader) { WaitForSingleObject(helper.reader, 1000); CloseHandle(helper.reader); }
    if (helper.slots) CloseHandle(helper.slots);
    SHSetInstanceExplorer(NULL); SHSetThreadRef(NULL);
    if (helper.thread_ref) IUnknown_Release(helper.thread_ref);
    IUnknown_Release(&helper.process.iface);
    DestroyWindow(helper.hwnd); CloseHandle(helper.in); CloseHandle(helper.out); OleUninitialize(); *exit_code = 0;
    return true;
}
