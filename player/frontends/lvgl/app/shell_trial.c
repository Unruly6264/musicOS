/* shell_trial.c - see shell_trial.h. */
#include "frontends/lvgl/app/shell_trial.h"

#include "frontends/lvgl/app/display_lvgl.h"
#include "frontends/lvgl/app/indev_lvgl.h"
#include "frontends/lvgl/app/shell_ui_events.h"
#include "frontends/lvgl/page/statusbar.h"
#include "frontends/lvgl/page/trial.h"
#include "frontends/lvgl/page/volume.h"
#include "frontends/lvgl/ui/gpu_home.h"
#include "frontends/lvgl/ui/power_ui.h"
#include "frontends/lvgl/ui/ui_internal.h"
#include "frontends/lvgl/visualizer/visualizer.h"
#include "musicos_frontend/mf.h"

static void confirm(void *ctx) {
    (void)ctx;
    MfOpId op = 0;
    if (g_mf) (void)mf_cmd_trial_confirm(g_mf, &op);
}

static void shown(void *ctx, int on) {
    (void)ctx;
    if (g_mf) (void)mf_trial_shown(g_mf, on != 0);
}

/* The volume page and the visualizer cover everything, and the last minute
 * must be seen; the power dialog stays on top. */
static void opened(void *ctx) {
    PlayerUI *ui = (PlayerUI *)ctx;
    if (volume_pop_is_open(ui->volume_pop)) volume_pop_close(ui->volume_pop);
    visualizer_ui_close_full(ui->visualizer);
    if (power_ui_is_open(ui->power_dialog))
        lv_obj_move_foreground(power_ui_obj(ui->power_dialog));
}

static void bar(void *ctx, const char *text) {
    PlayerUI *ui = (PlayerUI *)ctx;
    statusbar_set_trial(ui->statusbar, text);
    if (!text) ui_refresh_status(ui);
    gpu_home_mark_dirty(GPU_HOME_DIRTY_STATUS);
}

void shell_trial_tick(void) {
    if (!g_mf || !g_ui_ready) return;
    const MfTrialView *v = &mf_view(g_mf)->trial;
    int online = mf_sync_state(g_mf) == MF_SYNC_ONLINE;
    if (!g_ui.trial) {
        if (!online || !v->active || !g_ui.content) return;
        TrialUIHooks hooks = { confirm, shown, opened, bar, &g_ui };
        g_ui.trial = trial_ui_create(g_ui.content, &g_ui.fonts, &hooks);
    }
    trial_ui_tick(g_ui.trial, v, online, !g_screen_off, display_commits(), lv_tick_get());
}

int shell_trial_active(void) { return g_mf && mf_view(g_mf)->trial.active; }

int shell_trial_key(int keycode, int down) {
    return trial_ui_key(g_ui.trial, keycode, down, lv_tick_get());
}

void shell_trial_keys_lost(void) { trial_ui_keys_lost(g_ui.trial); }

static void on_key_up(int keycode, void *ctx) {
    (void)ctx;
    (void)shell_trial_key(keycode, 0);
}

void shell_trial_init(void) { indev_lvgl_set_key_up_cb(on_key_up, NULL); }
