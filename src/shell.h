#ifndef DFM_SHELL_H
#define DFM_SHELL_H
/* UTF-8 absolute paths. Return HRESULT. Call on the UI's COM-initialized STA.
   These actions may show Windows UI; Terminal hides its console launcher.
   shell_terminal starts a process and may take seconds on a busy computer: call it from a worker, never the window's thread.
   owner is the application window, or NULL. copy_path writes CF_UNICODETEXT. */
#include <windows.h>
void shell_test_log(const char *path);
HRESULT shell_open(HWND owner, const char *path);
/* When an unassociated shortcut target is returned, the caller frees it. */
HRESULT shell_open_no_fallback(HWND owner, const char *path, char **target);
HRESULT shell_open_with(HWND owner, const char *path);
HRESULT shell_terminal(const char *folder);
HRESULT shell_properties(HWND owner, const char *path);
HRESULT shell_copy_path(HWND owner, const char *path);
#endif
