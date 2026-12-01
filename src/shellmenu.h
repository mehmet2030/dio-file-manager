/* Shell extensions run only in the disposable STA process. All client calls are nonblocking. */
#ifndef DFM_SHELLMENU_H
#define DFM_SHELLMENU_H
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>

enum { SM_ROWS = 128, SM_ICON = 32, SM_FRAME_MAX = 1024 * 1024, SM_MAGIC = 0x314d5344,
       SM_QUERY = 1, SM_EXPAND, SM_CLOSE, SM_INVOKE, SM_REPLY,
       SM_SEPARATOR = 1, SM_DISABLED = 2, SM_CHECKED = 4, SM_RADIO = 8, SM_DEFAULT = 16,
       SM_EXTENDED = 1, SM_SHIFT = 2, SM_CTRL = 4 };
typedef struct sm_frame {
    uint32_t magic, bytes, op, helper, session, token, count, flags;
    int32_t x, y;
} sm_frame;
typedef struct sm_row {
    uint32_t cmd, submenu, flags, icon_w, icon_h;
    char label[768], shortcut[128];
    wchar_t verb[128];
    unsigned char rgba[SM_ICON * SM_ICON * 4];
} sm_row;
typedef struct sm_result {
    struct sm_result *next;
    uint32_t session, token, count;
    bool failed;
    DWORD exit_code;
    sm_row rows[SM_ROWS];
} sm_result;

void shellmenu_clean(const wchar_t *src, char *label, size_t cap, char *shortcut, size_t sc_cap);
unsigned shellmenu_filter(sm_row *rows, unsigned count, bool root, bool background);
bool shellmenu_frame_valid(const sm_frame *f, bool reply);
bool shellmenu_query_valid(const sm_frame *f);
void shellmenu_pixels(unsigned char *bgra, unsigned count);
bool shellmenu_helper_main(int *exit_code);
void shellmenu_test_mode(bool enabled);
uint32_t shellmenu_open(HWND notify, const char *folder, const char *const *paths, size_t count, unsigned flags, POINT point);
void shellmenu_expand(uint32_t session, uint32_t token);
sm_result *shellmenu_take(void); /* caller frees */
void shellmenu_invoke(uint32_t session, uint32_t cmd);
void shellmenu_close(void);
void shellmenu_shutdown(void);
#define WM_DFM_SHELLMENU (WM_APP + 22)
#endif
