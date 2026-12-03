#ifndef DFM_INSTALL_GATE_H
#define DFM_INSTALL_GATE_H
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* The install gate: the path-hashed Local\DioFmUpdate mutex and the .old-*.exe
 * backup naming and recovery shared by the launcher, the resident and
 * install.ps1. Moved verbatim from the removed auto-updater (src/update.c);
 * the mutex name is part of the on-disk contract with install.ps1 and the
 * shipped launchers, so it must not change. */
bool install_backup_name(const wchar_t *suffix, bool launcher);
void install_recover(const wchar_t *app, bool launcher); /* caller holds the swap or registration lock */
HANDLE install_lock_install(const wchar_t *app, DWORD timeout);
void install_unlock_install(HANDLE gate);
#endif
