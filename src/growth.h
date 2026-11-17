/* What grew: weekly size snapshots of the fixed drives, and what they say about the folders that grew.
 * Up to three below-normal workers use the folder-size engine's directory reader and keep,
 * per drive, the folders of 256 MB and more (400 at most) with their total size and the bytes of files created in the last 7 days.
 * Snapshots live in %APPDATA%\dio-file-manager\growth.txt (never in the user's folders): at most 5 per drive, none older than 40 days,
 * and of three in a row the middle one goes when the outer two are under 2 days apart, so a daily walk still leaves one 6 days old.
 * A drive is walked at start when its newest snapshot is 18 hours old or more (or there is none) and checked again every 6 hours.
 * Growth is the size now minus the size in the newest snapshot that is 6 days old or more. Until one exists (day one) the figure is
 * the bytes of new files in the last 7 days as of the newest snapshot. Rows name the folders with growth of their own (a folder's
 * growth less its measured subfolders'), so nothing is counted twice. The UI and workers share a snapshot lock.
 * A separate writer lock orders disk saves, so disk I/O never holds the UI lock. */
#ifndef DFM_GROWTH_H
#define DFM_GROWTH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "fs.h"

#define GROWTH_KEEP_BYTES (256ull << 20)   /* smallest folder kept in a snapshot */
#define GROWTH_ROW_MIN (64ll << 20)        /* smallest growth worth a row */
#define GROWTH_TOTAL_MIN (100ll << 20)     /* smallest drive growth worth showing */
#define GROWTH_FOLDERS_MAX 400
#define GROWTH_SNAPS_MAX 5
#define GROWTH_DAY 86400ll
#define GROWTH_WEEK_MIN (6 * GROWTH_DAY)   /* a snapshot this old (or older) is the week's start */
#define GROWTH_REFRESH (18 * 3600ll)       /* a drive is walked again when its newest snapshot is this old */
#define GROWTH_FILE_MAX (512u << 10)
#define GROWTH_ROWS 6

typedef void (*growth_notify_fn)(void);
typedef struct growth_row { char path[400]; int64_t bytes; } growth_row;       /* path below the drive root, "" for the root's own files */
typedef struct growth_view {
    bool net;                 /* true: size now less the size at `base`; false: bytes of new files in the 7 days before `time` */
    bool partial;             /* first walk: only completed directory listings, never saved as a snapshot */
    int64_t bytes;            /* the drive's total */
    int64_t base, time;       /* unix seconds: the compared snapshot (net), the newest snapshot */
    int n;                    /* rows, largest first */
    growth_row rows[GROWTH_ROWS];
    bool has_shrunk; growth_row shrunk;   /* net only: the folder that lost the most */
} growth_view;

void growth_start(growth_notify_fn notify, int (*drives)(fs_drive *out, int max));   /* drives: fs_drives. */ /* loads the file, starts the thread (the first walk waits a few seconds) */
void growth_stop(void);
bool growth_total(char letter, int64_t now, growth_view *v);   /* drive letter A-Z: the total and times only (cheap, per frame); false: nothing worth showing */
bool growth_rows(char letter, int64_t now, growth_view *v);    /* the same with the rows */
unsigned growth_version(void);                      /* grows when a snapshot lands */
int64_t growth_now(void);                           /* unix seconds */

/* Checks only (tests/test_growth.c, the window's test mode): */
void growth_test_reset(void);
bool growth_test_add(char letter, int64_t time, uint64_t used, uint64_t total, int n, const char *const *paths, const uint64_t *sizes, const uint64_t *fresh);
bool growth_test_save(const char *file);
bool growth_test_load(const char *file);
int  growth_test_count(char letter);
void growth_test_roots(const char *spec);           /* "C=folder;D=folder": walk these folders for those letters; spec stays valid */
void growth_test_delay(unsigned ms);                /* the wait before the first walk (default 6000) */
bool growth_test_walk(const char *folder, int *n, uint64_t *root_size, uint64_t *root_fresh);   /* walk once, snapshot as letter 'T' (no file) */
#endif
