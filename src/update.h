#ifndef DFM_UPDATE_H
#define DFM_UPDATE_H
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define WM_DFM_UPDATE (WM_APP + 21)
#define UPDATE_FEED L"https://api.github.com/repos/omid3098/dio-file-manager/releases/latest"
typedef struct update_release {
    char tag[24], notes[1024], url[2048];
    DWORD size;
    unsigned char sha[32];
} update_release;
typedef struct update_saved {
    uint64_t last_attempt, retry_after;
    char skipped[24], notified[24];
} update_saved;
enum { UP_IDLE, UP_CHECKING, UP_AVAILABLE, UP_DOWNLOADING, UP_READY, UP_APPLYING, UP_ERROR };
enum { UP_CHECK = 1, UP_DOWNLOAD = 2, UP_SKIP = 4, UP_INSTALL = 8, UP_NOTIFIED = 16 };
enum { UP_SAVE_ATTEMPT = 1, UP_SAVE_RETRY = 2, UP_SAVE_SKIP = 4, UP_SAVE_NOTICE = 8 };
typedef struct update_status {
    int state;
    DWORD done;
    bool preview, attention, read_only, notice;
    char error[128];
    update_release release;
} update_status;

bool update_version(const char *text, bool local, unsigned out[3]);
bool update_newer(const char *remote, const char *running);
bool update_parse(const char *json, size_t n, update_release *out);
bool update_url(const wchar_t *url, bool loopback);
bool update_feed(bool test, wchar_t out[2048], bool *preview, bool *loopback);
bool update_verify(const void *data, DWORD size, const unsigned char sha[32]);
bool update_state_read(const wchar_t *path, update_saved *out);
bool update_state_write(const wchar_t *path, const update_saved *s);
bool update_state_merge(const wchar_t *path, update_saved *s, unsigned fields);
bool update_quote(const wchar_t *arg, wchar_t *out, size_t cap);
bool update_swap(const wchar_t *app, const wchar_t *staged, const wchar_t *backup);
bool update_restore(const wchar_t *app, const wchar_t *staged, const wchar_t *backup);
/* Also used by the console's explicit, read-only live HTTPS check. */
bool update_fetch(const wchar_t *url, bool loopback, void *data, DWORD cap, DWORD *size, DWORD *http);
bool update_backup_name(const wchar_t *suffix, bool launcher);
void update_recover(const wchar_t *app, bool launcher); /* caller holds the swap or registration lock */
HANDLE update_lock_install(const wchar_t *app, DWORD timeout);
void update_unlock_install(HANDLE gate);
bool update_installing(void);
bool update_enter(const wchar_t *ready); /* GUI installation lease; successor bypasses gate */
void update_start(HWND hwnd, bool disabled, bool test, const wchar_t *ready);
void update_first_frame(void);
void update_get(update_status *out);
void update_request(int request);
void update_cancel(void);
void update_apply(const wchar_t *arguments);
void update_notified(void);
void update_stop(void);
#endif
