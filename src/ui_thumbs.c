/* File art (thumbnails + Windows Shell app icons): asks thumbs.h for visible items, uploads each
 * finished picture once as a GPU texture, and keeps one least-recently-used texture table. */
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "thumbs.h"

#define MAX_ART_TEX 320
#define UPLOADS_PER_FRAME 6
#define SRC_THUMB 3   /* distinct from thumbs_icon_source (0..2) */

typedef struct art_ent {
    char *key;           /* full path (THUMB/FILE/TRASH) or lowercase ext (ASSOC) */
    uint64_t stamp, used;
    int size_key;        /* px (SRC_THUMB) or thumbs_icon_tier (icons) */
    int w, h, native_px;
    uint8_t source, low_res;
    cui_texture tex;     /* 0: cached THUMBS_NONE */
} art_ent;

static art_ent T[MAX_ART_TEX];
static int nt;
static thumbs_cache *cache, *icon_cache;
static void (*icon_notify_fn)(void *ctx);
static void *icon_notify_ctx;
static uint64_t tick;
static int uploads;

bool ui_thumb_wanted(const fs_entry *e, const char *name) {
    if (e->flags & (FS_DIR | FS_INCOMING)) return false;
    if (e->kind == FS_KIND_IMAGE || e->kind == FS_KIND_VIDEO) return true;
    return _stricmp(fs_ext_of(name), "pdf") == 0;
}

/* Request the displayed edge, rather than always loading a large picture. */
int ui_thumb_px(float icon) { return (int)(icon * cui_dpi_scale(A.ui) + 0.5f); }

void ui_thumb_begin(void) {
    tick++;
    uploads = 0;
}

void ui_file_icons_set_notify(void (*notify)(void *ctx), void *ctx) {
    icon_notify_fn = notify;
    icon_notify_ctx = ctx;
}

static void drop_ent(int i) {
    if (T[i].tex && A.ui) cui_image_destroy(A.ui, T[i].tex);
    free(T[i].key);
    T[i] = T[--nt];
}

void ui_file_icons_on_toggle(bool enabled) {
    (void)enabled;
    for (int i = nt - 1; i >= 0; i--) if (T[i].source != SRC_THUMB) drop_ent(i);
    if (icon_cache) thumbs_icons_reset(icon_cache);
}

void ui_file_icons_shutdown(void) {
    while (nt > 0) drop_ent(nt - 1);
    if (icon_cache) { thumbs_icons_close(icon_cache); icon_cache = NULL; }
}

static bool can_insert(int *evict_idx) {
    if (nt < MAX_ART_TEX) { *evict_idx = -1; return true; }
    int oldest = -1;
    for (int i = 0; i < nt; i++)
        if (T[i].used < tick && (oldest < 0 || T[i].used < T[oldest].used)) oldest = i;
    if (oldest < 0) return false;
    *evict_idx = oldest;
    return true;
}

static void fill_art(const art_ent *e, ui_art *out) {
    if (out) *out = (ui_art){ e->tex, e->w, e->h, e->native_px, e->low_res != 0 };
}

static int find_art(uint8_t source, const char *key, uint64_t stamp, int size_key, bool exact, bool *saw_none) {
    int best = -1, best_d = 0x7fffffff;
    for (int i = 0; i < nt; i++) {
        if (T[i].source != source || T[i].stamp != stamp || strcmp(T[i].key, key)) continue;
        if (exact) {
            if (T[i].size_key != size_key) continue;
            T[i].used = tick;
            return i;
        }
        if (!T[i].tex) { T[i].used = tick; if (saw_none) *saw_none = true; continue; }
        int d = abs(T[i].size_key - size_key);
        if (best < 0 || d < best_d || (d == best_d && T[i].size_key > T[best].size_key)) { best = i; best_d = d; }
    }
    if (best >= 0) T[best].used = tick;
    return best;
}

static bool store_art(uint8_t source, const char *key, uint64_t stamp, int size_key,
                      const unsigned char *rgba, int w, int h, int native_px, bool low_res, ui_art *out) {
    int evict = -1;
    if (!rgba || w <= 0 || h <= 0) {
        if (can_insert(&evict)) {
            char *copy = _strdup(key);
            if (copy) {
                if (evict >= 0) drop_ent(evict);
                T[nt++] = (art_ent){ copy, stamp, tick, size_key, 0, 0, 0, source, 0, 0 };
            }
        }
        return false;
    }
    if (!can_insert(&evict)) return false;   /* all slots pinned this frame: no create/destroy, no wakeup */
    if (uploads >= UPLOADS_PER_FRAME) { cui_request_wakeup(A.ui, 0.03f); return false; }
    char *copy = _strdup(key);
    if (!copy) return false;
    cui_texture t = cui_image_create(A.ui, w, h, rgba);
    if (!t) { free(copy); return false; }
    uploads++;
    if (evict >= 0) drop_ent(evict);
    T[nt++] = (art_ent){ copy, stamp, tick, size_key, w, h, native_px, source, (uint8_t)low_res, t };
    fill_art(&T[nt - 1], out);
    return true;
}

static bool thumb_lookup_ex(const char *path, uint64_t mtime, int px, ui_art *out, bool *is_none) {
    bool saw_none = false;
    int hit = find_art(SRC_THUMB, path, mtime, px, A.thumb_settled, &saw_none);
    if (hit >= 0) {
        if (!T[hit].tex) { if (is_none) *is_none = true; return false; }
        fill_art(&T[hit], out);
        return true;
    }
    if (!A.thumb_settled) { if (saw_none && is_none) *is_none = true; return false; }
    if (!cache) cache = thumbs_create();
    if (!cache) return false;
    thumbs_request(cache, path, px, mtime);
    thumbs_image im = { 0 };
    thumbs_result r = thumbs_get(cache, path, px, mtime, &im);
    if (r == THUMBS_PENDING || r == THUMBS_MISSING) { cui_request_wakeup(A.ui, 0.03f); return false; }
    if (r == THUMBS_NONE || !im.rgba || im.width <= 0 || im.height <= 0) {
        store_art(SRC_THUMB, path, mtime, px, NULL, 0, 0, 0, false, NULL);
        if (is_none) *is_none = true;
        return false;
    }
    return store_art(SRC_THUMB, path, mtime, px, im.rgba, im.width, im.height, 0, false, out);
}

/* True when the file has a picture; fills out. Otherwise the caller draws the page icon. */
bool ui_thumb_lookup(const char *path, uint64_t mtime, int px, ui_thumb *out) {
    ui_art a = { 0 };
    if (!thumb_lookup_ex(path, mtime, px, &a, NULL)) return false;
    out->tex = a.tex; out->w = a.w; out->h = a.h;
    return true;
}

static bool is_per_file_ext(const char *ext) {
    static const char *const pf[] = { "exe", "lnk", "ico", "scr", "cur", "ani", "url" };
    for (int i = 0; i < 7; i++) if (_stricmp(ext, pf[i]) == 0) return true;
    return false;
}

ui_art_kind ui_file_art_lookup(int vis_index, float logical_px, bool allow_thumbnail, ui_art *out) {
    if (out) memset(out, 0, sizeof *out);
    if (vis_index < 0 || vis_index >= A.vis_n || !A.list) return UI_ART_DRAWN;
    const fs_entry *e = app_item(vis_index);
    if (e->flags & FS_DIR) return UI_ART_DRAWN;
    const char *name = app_item_name(vis_index);
    char path[FS_PATH_MAX];
    bool have_path = false;

    if (allow_thumbnail && ui_thumb_wanted(e, name)) {
        const char *tpath = NULL;
        if (A.loc == LOC_TRASH) {
            const char *id = fs_extra(A.list, e->id_off);
            if (id && id[0]) tpath = id;
        } else {
            app_path_of(vis_index, path, sizeof path);
            have_path = true;
            if (path[0]) tpath = path;
        }
        if (tpath) {
            bool is_none = false;
            if (thumb_lookup_ex(tpath, e->mtime, ui_thumb_px(logical_px), out, &is_none)) return UI_ART_THUMB;
            if (!is_none) return UI_ART_DRAWN;   /* wait for thumbnail without flashing Shell icon */
        }
    }

    if (!A.show_app_icons) return UI_ART_DRAWN;
    const char *ext = fs_ext_of(name);
    if (!ext[0]) return UI_ART_DRAWN;

    int phys_px = (int)(logical_px * cui_dpi_scale(A.ui) + 0.5f);
    if (phys_px < 16) phys_px = 16;
    if (phys_px > 256) phys_px = 256;
    thumbs_icon_tier tier = phys_px <= 20 ? THUMBS_ICON_SMALL :
                            phys_px <= 40 ? THUMBS_ICON_LARGE :
                            phys_px <= 56 ? THUMBS_ICON_EXTRALARGE : THUMBS_ICON_JUMBO;

    thumbs_icon_source source = THUMBS_ICON_ASSOC;
    const char *kpath = NULL, *lru_key = NULL;
    uint64_t stamp = 0;
    char lext[260];
    bool pf = is_per_file_ext(ext);
    if (!(e->flags & FS_INCOMING) && pf) {
        if (A.loc == LOC_TRASH) {
            const char *id = fs_extra(A.list, e->id_off);
            if (id && id[0]) { source = THUMBS_ICON_TRASH; kpath = lru_key = id; stamp = e->mtime; }
        } else {
            if (!have_path) app_path_of(vis_index, path, sizeof path);
            if (path[0]) { source = THUMBS_ICON_FILE; kpath = lru_key = path; stamp = e->mtime; }
        }
    }
    if (source == THUMBS_ICON_ASSOC) {
        size_t i = 0;
        for (; ext[i] && i + 1 < sizeof lext; i++) {
            unsigned char c = (unsigned char)ext[i];
            lext[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
        }
        lext[i] = 0;
        lru_key = lext;
    }

    bool settled = !allow_thumbnail || A.thumb_settled;
    int hit = find_art((uint8_t)source, lru_key, stamp, (int)tier, settled, NULL);
    if (hit >= 0) {
        if (!T[hit].tex) return UI_ART_DRAWN;
        fill_art(&T[hit], out);
        return UI_ART_ICON;
    }
    if (!settled) return UI_ART_DRAWN;
    if (!icon_cache) icon_cache = thumbs_icons_create(icon_notify_fn, icon_notify_ctx);
    if (!icon_cache) return UI_ART_DRAWN;
    thumbs_icon_key k = { kpath, ext, stamp, source, tier, phys_px };
    thumbs_icon_image im = { 0 };
    thumbs_result r = thumbs_icon_lookup(icon_cache, &k, &im);
    if (r == THUMBS_MISSING) { cui_request_wakeup(A.ui, 0.03f); return UI_ART_DRAWN; }
    if (r == THUMBS_PENDING) return UI_ART_DRAWN;   /* worker posts WM_APP_ICON_READY */
    if (r == THUMBS_NONE) im.rgba = NULL;
    return store_art((uint8_t)source, lru_key, stamp, (int)tier,
                     im.rgba, im.width, im.height, im.native_px, im.low_res != 0, out)
         ? UI_ART_ICON : UI_ART_DRAWN;
}

void ui_draw_art_fit(cui_ctx *ui, const ui_art *art, float cx, float cy, float fit, float rad, float alpha) {
    if (!art->tex || art->w <= 0 || art->h <= 0) return;
    float k = fit / (float)(art->w > art->h ? art->w : art->h);
    float w = (float)art->w * k, h = (float)art->h * k;
    if (alpha < 0.999f) ui_push_alpha(alpha);
    cui_draw_image(ui, art->tex, (cui_rect){ cx - w * 0.5f, cy - h * 0.5f, w, h },
                   (cui_rect){ 0, 0, 1, 1 }, CUI_CORNERS(rad), (cui_color){ 0 });
    if (alpha < 0.999f) ui_pop_alpha();
}

/* Cells that scrolled away are no longer requested: the caches drop them. */
void ui_thumb_end(void) {
    if (cache) thumbs_drop_unrequested(cache);
    if (icon_cache) thumbs_drop_unrequested(icon_cache);
}
