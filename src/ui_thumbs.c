/* File art (thumbnails + Windows Shell app icons): asks thumbs.h for visible items, uploads each
 * finished picture once as a GPU texture, and keeps separate thumbnail and icon tables. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "thumbs.h"

#define UPLOADS_PER_FRAME 6
#define THUMB_TEXTURE_CAP (32u * 1024u * 1024u)
#define SRC_THUMB 3   /* distinct from thumbs_icon_source (0..2) */

typedef struct art_ent {
    char *key;           /* full path (THUMB/FILE/TRASH) or lowercase ext (ASSOC) */
    uint64_t stamp, used;
    int size_key;        /* px (SRC_THUMB) or thumbs_icon_tier (icons) */
    int w, h, native_px;
    uint8_t source, low_res;
    bool pending;
    cui_texture tex;     /* 0: cached THUMBS_NONE */
} art_ent;

typedef struct art_table { art_ent *entries; int count, cap; } art_table;
static art_ent thumb_entries[1024], icon_entries[1024];
static art_table thumb_art = { thumb_entries, 0, (int)_countof(thumb_entries) };
static art_table icon_art = { icon_entries, 0, (int)_countof(icon_entries) };
static size_t thumb_bytes;
static thumbs_cache *cache, *icon_cache;
static void (*icon_notify_fn)(void *ctx);
static void *icon_notify_ctx;
static uint64_t tick;
static int uploads;

bool ui_thumb_wanted(const fs_entry *e, const char *name) {
    if (e->flags & (FS_DIR | FS_INCOMING)) return false;
    const char *ext = fs_ext_of(name);
    if (_stricmp(ext, "ico") == 0) return false;
    if (e->kind == FS_KIND_IMAGE || e->kind == FS_KIND_VIDEO) return true;
    return _stricmp(ext, "pdf") == 0;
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

static void drop_ent(art_table *table, int i) {
    art_ent *e = &table->entries[i];
    if (e->tex) {
        if (table == &thumb_art) {
            size_t bytes = (size_t)e->w * (size_t)e->h * 4;
            assert(thumb_bytes >= bytes);
            thumb_bytes -= bytes;
        }
        if (A.ui) cui_image_destroy(A.ui, e->tex);
    }
    free(e->key);
    *e = table->entries[--table->count];
}

void ui_file_icons_invalidate(void) {
    while (icon_art.count) drop_ent(&icon_art, icon_art.count - 1);
    if (icon_cache) thumbs_icons_reset(icon_cache);
}

void ui_file_icons_shutdown(void) {
    while (thumb_art.count) drop_ent(&thumb_art, thumb_art.count - 1);
    assert(thumb_bytes == 0);
    while (icon_art.count) drop_ent(&icon_art, icon_art.count - 1);
    if (icon_cache) { thumbs_icons_close(icon_cache); icon_cache = NULL; }
}

static int oldest_unpinned(const art_table *table, bool texture_only) {
    int oldest = -1;
    const art_ent *entries = table->entries;
    for (int i = 0; i < table->count; i++)
        if (entries[i].used < tick && (!texture_only || entries[i].tex) &&
            (oldest < 0 || entries[i].used < entries[oldest].used)) oldest = i;
    return oldest;
}

static void fill_art(const art_ent *e, ui_art *out) {
    if (out) *out = (ui_art){ e->tex, e->w, e->h, e->native_px, e->low_res != 0 };
}

static art_ent *find_art(art_table *table, uint8_t source, const char *key, uint64_t stamp,
                         int size_key, bool exact, bool *saw_none) {
    art_ent *best = NULL;
    int best_d = 0x7fffffff;
    for (int i = 0; i < table->count; i++) {
        art_ent *e = &table->entries[i];
        if (e->source != source || e->stamp != stamp || strcmp(e->key, key)) continue;
        if (exact) {
            if (e->size_key != size_key) continue;
            e->used = tick;
            return e;
        }
        if (e->pending) continue;
        if (!e->tex) { e->used = tick; if (saw_none) *saw_none = true; continue; }
        int d = abs(e->size_key - size_key);
        if (!best || d < best_d || (d == best_d && e->size_key > best->size_key)) { best = e; best_d = d; }
    }
    if (best) best->used = tick;
    return best;
}

static art_ent *reserve_art(art_table *table, uint8_t source, const char *key, uint64_t stamp, int size_key) {
    int evict = -1;
    if (table->count == table->cap) {
        evict = oldest_unpinned(table, false);
        if (evict < 0) return NULL;
    }
    char *copy = _strdup(key);
    if (!copy) return NULL;
    if (evict >= 0) drop_ent(table, evict);
    art_ent *e = &table->entries[table->count++];
    *e = (art_ent){ .key = copy, .stamp = stamp, .used = tick, .size_key = size_key, .source = source, .pending = true };
    return e;
}

static bool store_art(art_ent *e, const unsigned char *rgba, int w, int h, int native_px, bool low_res, ui_art *out) {
    if (!rgba || w <= 0 || h <= 0) {
        e->pending = false;
        return false;
    }
    if (uploads >= UPLOADS_PER_FRAME) { cui_request_wakeup(A.ui, 0.03f); return false; }
    size_t bytes = 0;
    if (e->source == SRC_THUMB) {
        bytes = (size_t)w * (size_t)h * 4;
        if (bytes > THUMB_TEXTURE_CAP) return false;
        /* Entries touched this pass can already be referenced by queued draw calls. */
        while (thumb_bytes > THUMB_TEXTURE_CAP - bytes) {
            int evict = oldest_unpinned(&thumb_art, true);
            if (evict < 0) return false;
            if (e == &thumb_entries[thumb_art.count - 1]) e = &thumb_entries[evict];
            drop_ent(&thumb_art, evict);
        }
    }
    cui_texture t = cui_image_create(A.ui, w, h, rgba);
    if (!t) return false;
    e->pending = false;
    uploads++;
    thumb_bytes += bytes;
    assert(thumb_bytes <= THUMB_TEXTURE_CAP);
    e->tex = t;
    e->w = w; e->h = h; e->native_px = native_px; e->low_res = low_res;
    fill_art(e, out);
    return true;
}

static bool thumb_lookup_ex(const char *path, uint64_t mtime, int px, bool settled, ui_art *out, bool *is_none) {
    bool saw_none = false;
    art_ent *hit = find_art(&thumb_art, SRC_THUMB, path, mtime, px, settled, &saw_none);
    if (hit && !hit->pending) {
        if (!hit->tex) { if (is_none) *is_none = true; return false; }
        fill_art(hit, out);
        return true;
    }
    if (!settled) { if (saw_none && is_none) *is_none = true; return false; }
    if (!hit) hit = reserve_art(&thumb_art, SRC_THUMB, path, mtime, px);
    if (!hit) return false;
    if (!cache) cache = thumbs_create();
    if (!cache) return false;
    thumbs_request(cache, path, px, mtime);
    thumbs_image im = { 0 };
    thumbs_result r = thumbs_get(cache, path, px, mtime, &im);
    if (r == THUMBS_PENDING || r == THUMBS_MISSING) { cui_request_wakeup(A.ui, 0.03f); return false; }
    if (r == THUMBS_NONE || !im.rgba || im.width <= 0 || im.height <= 0) {
        hit->pending = false;
        if (is_none) *is_none = true;
        return false;
    }
    return store_art(hit, im.rgba, im.width, im.height, 0, false, out);
}

/* True when the file has a picture; fills out. Otherwise the caller draws the page icon. */
bool ui_thumb_lookup(const char *path, uint64_t mtime, int px, ui_thumb *out) {
    ui_art a = { 0 };
    if (!thumb_lookup_ex(path, mtime, px, A.thumb_settled, &a, NULL)) return false;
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
    bool settled = A.zoom <= Z_LIST || A.thumb_settled;

    if (allow_thumbnail && ui_thumb_wanted(e, name)) {
        const char *tpath = NULL;
        if (A.loc == LOC_TRASH) {
            const char *id = fs_extra(A.list, e->id_off);
            if (id && id[0]) tpath = id;
        } else if (app_path_of(vis_index, path, sizeof path) && path[0]) tpath = path;
        if (tpath) {
            bool is_none = false;
            if (thumb_lookup_ex(tpath, e->mtime, ui_thumb_px(logical_px), settled, out, &is_none)) return UI_ART_THUMB;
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
        } else if (app_path_of(vis_index, path, sizeof path) && path[0]) {
            source = THUMBS_ICON_FILE; kpath = lru_key = path; stamp = e->mtime;
        }
    }
    if (source == THUMBS_ICON_ASSOC) {
        size_t i = 0;
        for (; ext[i] && i + 1 < sizeof lext; i++) {
            unsigned char c = (unsigned char)ext[i];
            lext[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
        }
        if (ext[i]) return UI_ART_DRAWN;
        lext[i] = 0;
        lru_key = lext;
    }

    art_ent *hit = find_art(&icon_art, (uint8_t)source, lru_key, stamp, (int)tier, settled, NULL);
    if (hit && !hit->pending) {
        if (!hit->tex) return UI_ART_DRAWN;
        fill_art(hit, out);
        return UI_ART_ICON;
    }
    if (!settled) return UI_ART_DRAWN;
    /* Pin pending icons too, so cells beyond capacity never enqueue work in this frame. */
    if (!hit) hit = reserve_art(&icon_art, (uint8_t)source, lru_key, stamp, (int)tier);
    if (!hit) return UI_ART_DRAWN;
    if (!icon_cache) icon_cache = thumbs_icons_create(icon_notify_fn, icon_notify_ctx);
    if (!icon_cache) return UI_ART_DRAWN;
    thumbs_icon_key k = { kpath, ext, stamp, source, tier, phys_px };
    thumbs_icon_image im = { 0 };
    thumbs_result r = thumbs_icon_lookup(icon_cache, &k, &im);
    if (r == THUMBS_MISSING) { cui_request_wakeup(A.ui, 0.03f); return UI_ART_DRAWN; }
    if (r == THUMBS_PENDING) return UI_ART_DRAWN;   /* worker posts WM_APP_ICON_READY */
    if (r == THUMBS_NONE) im.rgba = NULL;
    return store_art(hit, im.rgba, im.width, im.height, im.native_px, im.low_res != 0, out)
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
