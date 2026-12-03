#ifndef DFM_THUMBS_H
#define DFM_THUMBS_H
/* One UI thread owns this cache. Each frame: request every visible UTF-8 path,
   get ready images and upload them immediately, then drop_unrequested(). Pass
   the listing's FILETIME as mtime; size is the longest edge, 1..1024 pixels.
   Frame calls never wait for the worker or touch disk. A false return means
   busy/full/invalid: retry next frame. get returns MISSING until accepted.
   Pixels are borrowed, top-down straight RGBA, valid until the next request,
   drop_unrequested or destroy. Windows' installed handlers supply video/PDF.
   Destroy joins the worker and may wait for an active Shell extraction. */
#include <stddef.h>
#include <stdint.h>

#define THUMBS_MEMORY_CAP ((size_t)64 * 1024 * 1024)
#define THUMBS_QUEUE_CAP 32

typedef struct thumbs_cache thumbs_cache;
typedef struct thumbs_image {
    const unsigned char *rgba;
    int width, height;
} thumbs_image;
typedef enum thumbs_result {
    THUMBS_MISSING, THUMBS_PENDING, THUMBS_NONE, THUMBS_READY
} thumbs_result;
typedef struct thumbs_stats {
    size_t bytes; /* Owned metadata, paths and pixels, including worker reservations.
                    Excludes Windows/COM's temporary bitmap and handler memory. */
    unsigned cached, queued, running;
} thumbs_stats;

thumbs_cache *thumbs_create(void);
void thumbs_destroy(thumbs_cache *cache);
int thumbs_request(thumbs_cache *cache, const char *path, int size, uint64_t mtime);
thumbs_result thumbs_get(thumbs_cache *cache, const char *path, int size,
                         uint64_t mtime, thumbs_image *out);
int thumbs_drop_unrequested(thumbs_cache *cache);
int thumbs_get_stats(thumbs_cache *cache, thumbs_stats *out);

typedef enum thumbs_icon_source {
    THUMBS_ICON_ASSOC = 0,  /* Extension association only (SHGFI_USEFILEATTRIBUTES); path NULL, stamp 0 */
    THUMBS_ICON_FILE  = 1,  /* Per-file local icon (.exe/.lnk/.ico/.scr/.cur/.ani/.url); UTF-8 path + mtime */
    THUMBS_ICON_TRASH = 2,  /* Recycle Bin item: path is Shell id_off, ext is display-name ext, stamp is deletion time */
} thumbs_icon_source;

typedef enum thumbs_icon_tier {
    THUMBS_ICON_SMALL      = 0,  /* ~16 px (SHIL_SMALL) */
    THUMBS_ICON_LARGE      = 1,  /* ~32 px (SHIL_LARGE) */
    THUMBS_ICON_EXTRALARGE = 2,  /* ~48 px (SHIL_EXTRALARGE) */
    THUMBS_ICON_JUMBO      = 3,  /* up to 256 px (SHIL_JUMBO; corner-tucked legacy <=48px auto-downgrades to EXTRALARGE with low_res=1) */
} thumbs_icon_tier;

typedef struct thumbs_icon_key {
    const char *path;          /* UTF-8 path (FILE) or Shell id_off (TRASH), or NULL (ASSOC) */
    const char *ext;           /* extension without leading dot (case-insensitive), never NULL ("" if none) */
    uint64_t stamp;            /* mtime (FILE), deleted_time (TRASH), or 0 (ASSOC) */
    thumbs_icon_source source;
    thumbs_icon_tier tier;
    int target_px;             /* requested physical pixel edge, clamped internally to [16, 256] */
} thumbs_icon_key;

typedef struct thumbs_icon_image {
    const unsigned char *rgba; /* top-down straight RGBA8, borrowed until next mutating call on same cache */
    int width;
    int height;
    int native_px;             /* true native icon edge before fitting (e.g. 48 when downgraded from Jumbo corner bug; 256 for real Jumbo) */
    int low_res;               /* non-zero when Jumbo requested a >56px icon but Shell only had a <=48px legacy icon */
} thumbs_icon_image;

/* Separate icon-mode instance of thumbs_cache:
 * - notify(ctx) is invoked from the worker thread ONLY when a queued item transitions to READY/NONE
 *   for the current generation (so UI posts WM_APP + 23; zero polling needed once settled).
 * - thumbs_icon_lookup:
 *     READY   -> fills *out with borrowed straight-RGBA pixels; marks entry used in current frame.
 *     NONE    -> cached miss / unassociated (SIID_DOCNOASSOC) / extensionless; caller draws Dio fallback, zero wakeup.
 *     PENDING -> queued/running on worker; notify(ctx) will fire when done.
 *     MISSING -> transient lock contention or queue full; caller may retry next frame.
 * - thumbs_drop_unrequested(c) works on both thumbnail and icon caches.
 * - thumbs_icons_reset(c) increments generation and clears queued/cached entries without joining worker.
 * - thumbs_icons_close(c) detaches notify under lock, signals stop, and lets worker self-free if Shell is busy (never hangs UI). */
thumbs_cache *thumbs_icons_create(void (*notify)(void *ctx), void *ctx);
thumbs_result thumbs_icon_lookup(thumbs_cache *c, const thumbs_icon_key *key, thumbs_icon_image *out);
void thumbs_icons_reset(thumbs_cache *c);
void thumbs_icons_close(thumbs_cache *c);
#endif
