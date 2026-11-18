#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* Just Made: the files created on the fixed drives while the app runs, grouped by the folder they landed in.
 * One worker thread holds ReadDirectoryChangesW handles (overlapped, on one completion port) and settles bursts; with nothing
 * written it waits until a paused folder's retry or record expiry. Nothing is kept on disk; records older than 24 hours leave. */
void fresh_start(void *hwnd, void (*notify)(void));   /* the notify callback only posts a message; called at most about once a second */
void fresh_set_open(bool open);                       /* the Just Made list is on screen: then every change wakes the window, else only a new badge number */
unsigned fresh_version(void);                         /* changes whenever the groups may have changed */
int fresh_group_total(void);                          /* groups now, for the sidebar badge (computed on the worker) */
bool fresh_missed(void);                              /* a buffer overflowed: some changes were missed */
bool fresh_running(void);

typedef struct fresh_group {
    char folder[1040];
    uint64_t start, end;       /* FILETIME of the first and the last file of the group */
    uint32_t count;
    uint64_t bytes;
} fresh_group;
/* A copy of the groups, newest first; free with free(). Blocking (stats files of the last minutes): call on a worker. */
int fresh_groups(fresh_group **out);
/* The files of one group as the last fresh_groups call listed it (folder and start as listed), as UTF-8 paths, only those still the file that was
 * tracked: one replaced, written to or turned into a folder since is left out. Free with fresh_free_paths. */
int fresh_group_files(const char *folder, uint64_t start, char ***paths);
void fresh_free_paths(char **p, int n);
void fresh_armed_clear(void);                         /* forget the files fresh_group_files handed out */
int fresh_trash_guard(const char *path);              /* for ops_next_trash_guard: 1 only while the file is still the one fresh_group_files handed out */
void fresh_force_refresh(void);                       /* the window trashed a group: reload the view once the job ends */
bool fresh_take_refresh(void);
/* Pure helpers, also used by tests/test_fresh.c */
bool fresh_path_excluded(const wchar_t *path);        /* noise: Windows, Program Files, AppData, .git, temp folders ... */
