/* Frozen Stage 2 interface contract for Piece 2 (ui-animations).
 * Owned by Slice A (src/ui_motion.h, src/ui_motion.c).
 * Consumed verbatim by Slice B (ui_chrome.c, ui_actions.c, ui_dialog.c,
 * ui_views.c, ui_ghost.c, ui_what.c, ui_growth.c, ui_crash.c, ui_update.c).
 */
#ifndef DFM_UI_MOTION_H
#define DFM_UI_MOTION_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <cui/cui.h>

/* Per-surface motion timing constants (seconds, strictly < 0.300 s) */
#define UI_MOTION_MENU_S      0.120  /* Main Menu, View Options, File Operations */
#define UI_MOTION_CTX_S       0.115  /* Right-click root, Rename/New Folder, auxiliary popovers */
#define UI_MOTION_CASCADE_S   0.095  /* Child cascade submenus (depth 1..5) */
#define UI_MOTION_DIALOG_S    0.135  /* Modal dialogs (Delete, Conflict, Update, Crash) */
#define UI_MOTION_SHEET_S     0.150  /* Narrow sidebar overlay sheet (< 683 px) */
#define UI_MOTION_SEARCH_S    0.100  /* Search header in-place fade */
#define UI_MOTION_CARD_S      0.130  /* Why / Ghost floating bar & card */

/* Standard travel magnitudes (points, scale strictly 1.0f) */
#define UI_MOTION_PANEL_DY    5.0f   /* Main Menu, View Options, File Operations */
#define UI_MOTION_POP_DY      4.0f   /* Right-click root, Rename/New Folder, auxiliary popovers */
#define UI_MOTION_CASCADE_DX  4.0f   /* Child cascades (multiplied by -dir) */
#define UI_MOTION_DIALOG_DY   6.0f   /* Dialogs & Why/Ghost card (+6 -> 0 upward settle) */

/* High-floor opacity starts (avoids CUI per-vertex bleed-through over bright icons) */
#define UI_MOTION_PANEL_A0    0.72f
#define UI_MOTION_CASCADE_A0  0.75f
#define UI_MOTION_SEARCH_A0   0.45f

typedef struct {
    uint64_t opening;
    double   started_at;
    double   duration;
} ui_motion;

typedef struct {
    float t;       /* eased progress [0..1], exact 1.0f at/after deadline */
    float alpha;   /* interpolated opacity [a0..1], exact 1.0f at/after deadline */
    float offset;  /* remaining signed travel in points, exact 0.0f at/after deadline */
    bool  active;  /* true strictly while now < started_at + duration */
} ui_motion_sample;

/* Pure math / clock step (unit-testable without a window). */
ui_motion_sample ui_motion_step(ui_motion *m, uint64_t opening, double now,
                                double duration, float a0, float start_offset,
                                bool enabled);

/* Global reduced-motion policy (SPI_GETCLIENTAREAANIMATION + DFM_TEST_ANIMATIONS=off). */
void ui_motion_init(cui_ctx *ui, bool test_mode);
void ui_motion_settings_changed(cui_ctx *ui);
void ui_motion_sync_frame(cui_ctx *ui);
bool app_animations(void);

/* Zero-motion CUI overlay wrappers:
 * - Suppress CUI's built-in 0.28s/0.42s scale/slide springs (no double clocks, scale = 1.0f).
 * - Register the built root with the frame's motion tracker so closed/superseded roots
 *   are discarded before paint and active roots receive exact cubic ease-out + hit un-shift.
 */
bool ui_motion_menu_begin(cui_ctx *ui, const char *label, const cui_menu_opts *opts);
bool ui_motion_popover_begin(cui_ctx *ui, const char *id, const cui_popover_opts *opts,
                             double duration, float dy);
bool ui_motion_popup_begin(cui_ctx *ui, cui_id id, cui_id anchor, int placement,
                           float width, float pad, float gap, bool menu,
                           double duration, float dx, float dy, float a0);
cui_path_bar_result ui_motion_path_bar(cui_ctx *ui, const char *id, const char *const *segments, int n,
                                       const cui_path_bar_opts *opts);
bool ui_motion_dialog_begin(cui_ctx *ui, const char *title, bool *open,
                            const cui_dialog_opts *opts);
void ui_motion_dialog_end(cui_ctx *ui, bool open);
bool ui_motion_sheet_begin(cui_ctx *ui, const char *id, bool *open,
                           const cui_sheet_opts *opts);
void ui_motion_sheet_end(cui_ctx *ui, bool open);

/* Inline / non-overlay entrance helper (Search header fade, Why/Ghost card rise+fade).
 * Applies opacity & optional paint-only (dx, dy) to the current CUI node via ui_motion_step
 * and requests a redraw while active. When dx/dy is nonzero, registers hit un-shift for
 * the node's hit layer if needed. */
ui_motion_sample ui_motion_inline_begin(cui_ctx *ui, ui_motion *m, uint64_t opening,
                                        double duration, float a0, float dx, float dy);
/* Discard a completed inline subtree that is the only child of its wrapper. */
void ui_motion_discard_only_child(cui_ctx *ui, int focus_start);

/* Frame lifecycle hooks called by main.c:
 * - ui_motion_finish_frame: call after app UI build, BEFORE cui_end_frame.
 *   Discards dead/closed/superseded floating/modal roots + focus entries, applies
 *   cubic ease-out transforms (scale = 1.0f) & opacity to surviving entrances,
 *   requests redraw ONLY if any surviving entrance is active, and returns true when
 *   a strip-worthy active or final-settling frame occurred.
 * - ui_motion_post_frame: call immediately AFTER cui_end_frame.
 *   For each translated entering subtree, rebuilds the hits for the next input pass in
 *   normal CUI hit order directly from settled layout rects and settled
 *   ancestor clips (even when translated paint shortened/culled an edge row),
 *   preserving every blocker hit's original settled rect untouched.
 */
bool ui_motion_finish_frame(cui_ctx *ui);
void ui_motion_post_frame(cui_ctx *ui);
void ui_motion_frame_log(cui_ctx *ui, FILE *log, unsigned frame);

#endif /* DFM_UI_MOTION_H */
