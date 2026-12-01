#ifndef DFM_CRASH_H
#define DFM_CRASH_H
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
enum { CRASH_MODE_GUI, CRASH_MODE_SHOT, CRASH_MODE_UPDATE_SUCCESSOR };
enum crash_ev { CR_APP_START = 1, CR_NAV, CR_LIST_DONE, CR_VIEW_CFG, CR_SEARCH, CR_CTX_OPEN,
    CR_CTX_PICK, CR_KEY_ACT, CR_POPUP, CR_DIALOG, CR_JOB_START, CR_JOB_DONE, CR_DND, CR_AGENT, CR_UPDATE, CR_RESIZE };
typedef struct { uint32_t dt_ms; uint8_t ev, flags; uint16_t a, b; } crash_crumb;
typedef struct { uint8_t loc, view, flags; uint16_t vis, sel; uint32_t gen; } crash_state;
typedef struct { char text[8193], version[64], exception[16], ip[80]; wchar_t path[32768]; } crash_report;
void crash_init(int mode, const wchar_t *test_base);
static inline void crash_thread_init(void) { ULONG bytes = 32768; SetThreadStackGuarantee(&bytes); }
void crash_note(enum crash_ev ev, uint8_t flags, uint16_t a, uint16_t b);
void crash_snapshot(crash_state state);
void crash_test_trigger(const char *kind);
bool crash_claim(crash_report *report);
void crash_dismiss(crash_report *report);
bool crash_validate(crash_report *report, size_t n);
/* Formatter and contention seams also exercise the real exception path in the console checks. */
size_t crash_format(EXCEPTION_POINTERS *ep, char *out, size_t cap);
#ifdef DFM_CRASH_TEST
void crash_test_lock(bool locked);
void crash_test_capture(EXCEPTION_POINTERS *ep);
#endif
#endif
