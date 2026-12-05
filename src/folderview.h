/* Global default view/sort and per-folder overrides with nearest-ancestor inheritance.
 * Stored in %APPDATA%\dio-file-manager\view.txt (global defaults, sidebar width and file icons)
 * and %APPDATA%\dio-file-manager\folder-views.txt (per-folder overrides; never writes into user folders). */
#ifndef DFM_FOLDERVIEW_H
#define DFM_FOLDERVIEW_H
#include <stdbool.h>
#include "fs.h"

typedef struct fv_state {
    float zv;           /* 0..5 continuous view size */
    float last_icon_v;  /* 2..5 last icon value for Grid toggle */
    int sort_key;       /* FS_SORT_* */
    bool sort_desc;
} fv_state;

typedef struct fv_resolved {
    fv_state state;
    bool own_view;      /* this exact location has its own view override */
    bool own_sort;      /* this exact location has its own sort override */
    bool diff_default;  /* resolved state differs from the default for this place */
} fv_resolved;

void fv_load(int *sidebar_w);
void fv_flush(void);

fv_state fv_defaults(void);
void fv_set_sidebar_w(int w);
bool fv_file_icons_enabled(void);
/* saved runs on the writer after a successful write, in save order. */
void fv_set_file_icons(bool enabled, void (*saved)(bool enabled));
void fv_override_default(float zv, float last_icon_v);   /* CLI --view / --zoom: in-memory default only */

fv_resolved fv_resolve(const char *loc_key);
void fv_set_view(const char *loc_key, float zv, float last_icon_v);
void fv_set_sort(const char *loc_key, int sort_key, bool sort_desc);
void fv_set_as_default(const char *loc_key, fv_state s);
fv_resolved fv_reset(const char *loc_key);

bool fv_take_save_error(void);
int fv_entry_count(void);
void fv_clear_all(void);   /* tests: clear in-memory table without writing */

#endif
