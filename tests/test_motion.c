#undef NDEBUG
#include <assert.h>
#include <cui_internal.h>
#include "ui_motion.h"

static void settled(ui_motion_sample s) {
    assert(s.t == 1 && s.alpha == 1 && s.offset == 0 && !s.active);
}

static void clock_steps(void) {
    ui_motion m = {0};
    ui_motion_sample s = ui_motion_step(&m, 1, 2, .125, .72f, -5, true);
    assert(s.t == 0 && s.alpha == .72f && s.offset == -5 && s.active);
    for (int i = 1; i < 8; i++) {
        ui_motion_sample next = ui_motion_step(&m, 1, 2 + i / 64.0, .125, .72f, -5, true);
        assert(next.active && next.t > s.t && next.alpha > s.alpha && next.offset > s.offset);
        if (i == 4) assert(next.t == .875f && next.offset == -.625f);
        s = next;
    }
    settled(ui_motion_step(&m, 1, 2.125, .125, .72f, -5, true));
    settled(ui_motion_step(&m, 1, 3, .125, .72f, -5, true));
    s = ui_motion_step(&m, 2, 3, .125, .75f, 4, true);
    assert(s.t == 0 && s.alpha == .75f && s.offset == 4 && s.active);
    settled(ui_motion_step(&m, 2, 3.25, .125, .75f, 4, true));
    assert(ui_motion_step(&m, 3, 4, .125, .72f, 6, true).active);
    settled(ui_motion_step(&m, 3, 4.01, .125, .72f, 6, false));
    settled(ui_motion_step(&m, 3, 4.02, .125, .72f, 6, true));
    settled(ui_motion_step(&m, 4, 5, .125, .72f, 6, false));
    settled(ui_motion_step(&m, 4, 5.01, .125, .72f, 6, true));
    assert(ui_motion_step(&m, 5, 6, .125, .72f, 6, true).active);
}

static void edge_hit(cui_ctx *ui) {
    ui_motion m = {0};
    cui_begin_frame(ui, .016f);
    ui_motion_sync_frame(ui);
    int clip = cui__absolute(ui, 1, 0, 0, 40, 10);
    ui->nodes[clip].flags |= CUI_NF_CLIP;
    cui__open(ui, clip);
    int panel = cui__absolute(ui, 2, 0, 0, 40, 10);
    cui__open(ui, panel);
    ui_motion_inline_begin(ui, &m, 1, .125, .72f, 0, 6);
    int row = cui__absolute(ui, 3, 0, 7, 40, 2);
    cui__mark_interactive(ui, row, 0);
    cui__close(ui);
    cui__close(ui);
    assert(ui_motion_finish_frame(ui));
    cui_end_frame(ui);
    assert(ui->hit_count == 0);
    ui_motion_post_frame(ui);
    assert(ui->hit_count == 1 && ui->hits[0].id == 3);
    assert(ui->hits[0].rect.y == 7 && ui->hits[0].rect.h == 2);
    cui_begin_frame(ui, .016f);
    assert(ui->prev_hit_count == 1 && ui->prev_hits[0].id == 3);
    cui_end_frame(ui);
}

static void discarded_roots(cui_ctx *ui) {
    cui_begin_frame(ui, .016f);
    ui_motion_sync_frame(ui);
    cui__popup_set(ui, 100, true);
    assert(ui_motion_popup_begin(ui, 100, 0, CUI_PLACE_BOTTOM, 180, 6, 0, true,
        UI_MOTION_MENU_S, 0, 5, .72f));
    cui__interact(ui, 101, CUI_IF_FOCUSABLE);
    cui__popup_set(ui, 200, true);
    assert(ui_motion_popup_begin(ui, 200, 0, CUI_PLACE_BOTTOM, 180, 6, 0, true,
        UI_MOTION_MENU_S, 0, 5, .72f));
    cui__interact(ui, 201, CUI_IF_FOCUSABLE);
    cui__popup_end(ui);
    cui__popup_end(ui);
    cui__popup_set(ui, 100, false);
    bool open = true;
    assert(ui_motion_dialog_begin(ui, "Test dialog", &open, NULL));
    assert(ui->modal_layer && ui->float_count == 3);
    ui_motion_dialog_end(ui, false);
    assert(ui_motion_finish_frame(ui));
    assert(ui->float_count == 0 && ui->focus_count == 0 && !ui->modal_layer);
    assert(!cui__popup_get(ui, 200, false)->open);
    cui_end_frame(ui);
    ui_motion_post_frame(ui);
    assert(ui->hit_count == 0);
}

int main(void) {
    clock_steps();
    cui_ctx *ui = cui_create(NULL);
    assert(ui);
    cui_set_viewport(ui, 360, 280, 1);
    edge_hit(ui);
    discarded_roots(ui);
    cui_destroy(ui);
    return 0;
}
