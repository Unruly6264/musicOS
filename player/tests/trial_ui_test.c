/* trial_ui_test.c - the trial start screen of NW-A55 among the real pages.
 *
 * The whole musicos-shell UI on a headless LVGL display.  Only the daemon's
 * answers (MfTrialView), the panel's frame counter and the time are made up;
 * what trial_state_test.c already covers is not repeated.  The files under
 * test are included, so that the calls below can be replaced.
 *
 *   make trial-ui-test DEVICE=a55 */
#include "frontends/lvgl/app/display_lvgl.h"
#include "frontends/lvgl/app/indev_lvgl.h"
#include "frontends/lvgl/app/shell_trial.h"
#include "frontends/lvgl/app/shell_ui_events.h"
#include "frontends/lvgl/page/toast.h"
#include "frontends/lvgl/page/volume.h"
#include "frontends/lvgl/settings/internal.h"
#include "frontends/lvgl/ui/power_ui.h"
#include "frontends/lvgl/ui/ui_internal.h"
#include "frontends/lvgl/visualizer/visualizer.h"
#include "musicos_frontend/mf.h"
#include "sdk/src/mf_internal.h"
#include "shared/i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* The app layer is linked but its main loop is not started. */
#define NO_PLATFORM(name) \
    void name(void) { printf("FAIL called " #name "\n"); exit(1); }
NO_PLATFORM(mp_input_close)
NO_PLATFORM(mp_input_fd)
NO_PLATFORM(mp_input_idle)
NO_PLATFORM(mp_input_init)
NO_PLATFORM(mp_input_key_fd)
NO_PLATFORM(mp_input_poll)
NO_PLATFORM(mp_input_set_key_grab)
NO_PLATFORM(mp_input_should_quit)
NO_PLATFORM(mp_input_touch_trace)
NO_PLATFORM(present_commit)
NO_PLATFORM(present_gpu_available)
NO_PLATFORM(present_gpu_frames)
NO_PLATFORM(present_gpu_readback_bgra)
NO_PLATFORM(present_panel_off)
NO_PLATFORM(present_panel_on)
NO_PLATFORM(present_reinit)
NO_PLATFORM(present_t_draw)
NO_PLATFORM(present_t_swap)
NO_PLATFORM(present_upload_rect_bgra)
NO_PLATFORM(present_upload_rect_bgra_pitch)

/* Never opened: it answers "not connected" to every command. */
static MfClient client = { .sync = MF_SYNC_ONLINE };
static int confirms, shown_on, shown_off;
static unsigned frames;
static uint32_t now = 1000;

static MfError fake_shown(bool on) { if (on) shown_on++; else shown_off++; return MF_OK; }
static MfError fake_confirm(void) { confirms++; return MF_OK; }

#define mf_trial_shown(m, on)       fake_shown(on)
#define mf_cmd_trial_confirm(m, op) ((void)(op), fake_confirm())
#define display_commits()           (frames)
#include "frontends/lvgl/app/shell_trial.c"

/* The desktop build leaves the device's rows out of these two pages. */
#define access(path, mode) 0
#include "frontends/lvgl/settings/page_system.c"
#undef access
#undef MUSICOS_HOST
#include "frontends/lvgl/settings/page_storage.c"

static uint8_t draw_buf[UI_SCREEN_W * 40 * 4];

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;
    lv_display_flush_ready(d);
}
static uint32_t tick(void) { return now; }
static int invalidated;
static void invalidate_cb(lv_event_t *e) { (void)e; invalidated++; }

/* One turn of the shell's loop is 100 ms here; every one draws a frame. */
static void run(int ms) {
    for (; ms > 0; ms -= 100) {
        now += 100;
        frames++;
        shell_trial_tick();
    }
}

static lv_obj_t *find(lv_obj_t *o, const char *text) {
    if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), text)) return o;
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *f = find(lv_obj_get_child(o, (int32_t)i), text);
        if (f) return f;
    }
    return NULL;
}

/* Hidden with any of its parents counts as not there. */
static int seen(const char *text) {
    lv_obj_t *o = find(g_ui.root, text);
    if (!o) return 0;
    for (; o; o = lv_obj_get_parent(o))
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return 0;
    return 1;
}

static lv_obj_t *button(const char *text) {
    lv_obj_t *o = find(g_ui.root, text);
    if (!o) { printf("FAIL no \"%s\"\n", text); exit(1); }
    while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) o = lv_obj_get_parent(o);
    return o;
}

static void send_event(const char *text, lv_event_code_t code) {
    lv_obj_send_event(button(text), code, NULL);
}
static void click(const char *text) { send_event(text, LV_EVENT_CLICKED); }

/* The bar right above the button, in percent of its track. */
static int bar_percent(void) {
    lv_obj_t *b = button(TR(STR_TRIAL_HOLD));
    lv_obj_t *track = lv_obj_get_child(lv_obj_get_parent(b), lv_obj_get_index(b) - 1);
    lv_obj_update_layout(track);
    return (int)(lv_obj_get_width(lv_obj_get_child(track, 0)) * 100 / lv_obj_get_width(track));
}

static int trial_full(void) { return seen(TR(STR_TRIAL_TITLE)) && seen(TR(STR_TRIAL_HOLD)); }

static int in_front(lv_obj_t *a, lv_obj_t *b) {
    return lv_obj_get_parent(a) == lv_obj_get_parent(b) && lv_obj_get_index(a) > lv_obj_get_index(b);
}

static void trial_at(int left) {
    memset(&client.view.trial, 0, sizeof(client.view.trial));
    client.view.trial.present = client.view.trial.active = client.view.trial.timer_ok = true;
    client.view.trial.left = left;
}

/* Every case starts from a new trial start, without the old screen. */
static void fresh(int left) {
    client.view.trial.active = false;
    run(6000);
    trial_ui_destroy(g_ui.trial);
    g_ui.trial = NULL;
    trial_at(left);
    run(1500);
    confirms = shown_on = shown_off = 0;
}

static void none(void) {
    memset(&client.view, 0, sizeof(client.view));
    run(500);
    CHECK(!g_ui.trial && !shell_trial_key(28, 1));
    client.view.trial.present = true;              /* confirmed before the UI started */
    run(500);
    CHECK(!g_ui.trial);
    trial_at(277);
    client.sync = MF_SYNC_OFFLINE; run(500); CHECK(!g_ui.trial);
    client.sync = MF_SYNC_ONLINE;
    g_ui_ready = 0; run(500); CHECK(!g_ui.trial);
    g_ui_ready = 1; run(500); CHECK(g_ui.trial && trial_full());
}

static void screen_and_bar(void) {
    fresh(277);
    CHECK(trial_full() && seen("4:37") && seen(TR(STR_TRIAL_CHECK)));
    CHECK(seen(TR(STR_TRIAL_INFO)) && !seen("Trial start 4:37"));
    lv_obj_update_layout(g_ui.root); invalidated = 0; run(3000);
    CHECK(shown_on >= 5 && shown_off == 0);
    CHECK(invalidated >= 5);        /* a still picture is no proof, so it asks for frames */
    click(TR(STR_TRIAL_CHECK)); run(100);
    CHECK(!trial_full() && seen("Trial start 4:37") && shown_off == 1);
    shown_on = 0; run(2000);
    CHECK(shown_on == 0);
    client.view.trial.left = 200; run(100);
    CHECK(seen("Trial start 3:20"));
    client.view.trial.timer_ok = false; run(100);
    CHECK(seen(TR(STR_TRIAL_BAR_NO_TIMER)));
    click(TR(STR_TRIAL_BAR_NO_TIMER)); run(100);
    CHECK(trial_full() && seen(TR(STR_TRIAL_NO_TIMER)) && !seen(TR(STR_TRIAL_BAR_NO_TIMER)));
    client.view.trial.failed = client.view.trial.timer_ok = true; run(100);
    CHECK(seen("Not saved. Sony's system starts in 3:20"));
    client.sync = MF_SYNC_OFFLINE; run(100);
    CHECK(seen("-:--") && seen(TR(STR_TRIAL_OFFLINE)));
    client.sync = MF_SYNC_ONLINE; run(100);
    client.view.trial.ending = true; client.view.trial.failed = false; run(100);
    CHECK(seen(TR(STR_TRIAL_ENDING)));
    client.view.trial.active = false; run(100);
    CHECK(seen(TR(STR_TRIAL_CONFIRMED)) && !seen(TR(STR_TRIAL_HOLD)) && !seen(TR(STR_TRIAL_CHECK)));
    click(TR(STR_TRIAL_CONFIRMED)); run(100);
    CHECK(!seen(TR(STR_TRIAL_TITLE)));
}

/* How often the log says that the screen was drawn. */
static int logged(FILE *log) {
    char line[256];
    int n = 0;
    rewind(log);
    while (fgets(line, sizeof(line), log)) n += !strcmp(line, "[trial] screen shown\n");
    return n;
}

/* One line for a55/S00b-a55log, and only when the panel really shows it. */
static void shown_in_log(void) {
    FILE *log = tmpfile();
    int old = dup(2);
    if (!log || old < 0) { CHECK(!"no file for the log"); return; }
    dup2(fileno(log), 2);
    g_screen_off = 1;
    fresh(277);
    int dark = logged(log);
    g_screen_off = 0; run(1000);
    int first = logged(log);
    run(5000);
    g_screen_off = 1; run(500);
    g_screen_off = 0; run(2000);
    int later = logged(log);
    dup2(old, 2);
    close(old);
    fclose(log);
    CHECK(shown_on >= 5 && shown_off == 1);
    CHECK(dark == 0);
    CHECK(first == 1);
    CHECK(later == 1);
}

static void hold(void) {
    fresh(277);
    CHECK(bar_percent() == 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESSED); run(1500);
    CHECK(bar_percent() >= 49 && bar_percent() <= 50);
    run(1400);
    CHECK(confirms == 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_RELEASED); run(1000);
    CHECK(confirms == 0 && bar_percent() == 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESSED); run(2000);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESS_LOST); run(2000);
    CHECK(confirms == 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESSED); run(3200);
    CHECK(confirms == 1);
    CHECK(seen(TR(STR_TRIAL_SAVING)) && !seen(TR(STR_TRIAL_CHECK)));
}

/* on_key() is what the shell gets for every key; Play is KEY_ENTER here. */
static void keys(void) {
    fresh(277);
    on_key(28, &g_ui); run(3200);
    CHECK(confirms == 1);
    on_key_up(28, NULL);
    fresh(277);
    on_key(28, &g_ui); run(1500);
    on_key_up(28, NULL); run(3000);
    CHECK(confirms == 0);
    on_key(28, &g_ui); run(1500);
    shell_trial_keys_lost(); run(3000);
    CHECK(confirms == 0);
    CHECK(!shell_trial_key(115, 1));        /* the volume keys keep working */
    click(TR(STR_TRIAL_CHECK)); run(100);
    CHECK(!shell_trial_key(28, 1));         /* behind the bar Play plays */
    (void)shell_trial_key(28, 0);
}

static void panel_off(void) {
    fresh(277);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESSED); run(1000);
    g_screen_off = 1; run(4000);
    CHECK(confirms == 0 && shown_off == 1);
    shown_on = 0; run(2000); CHECK(shown_on == 0);
    g_screen_off = 0; run(1500);
    CHECK(shown_on > 0);
}

/* Something above the screen: it cannot be confirmed by accident. */
static void covered(void) {
    fresh(277);
    volume_pop_open(g_ui.volume_pop); run(200);
    CHECK(shown_off == 1 && !shell_trial_key(28, 1));
    (void)shell_trial_key(28, 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESSED); run(4000);
    CHECK(confirms == 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_RELEASED);
    volume_pop_close(g_ui.volume_pop); run(1000);

    shown_off = 0;
    player_ui_power_dialog(&g_ui, 1); run(200);
    CHECK(shown_off == 1);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_PRESSED); run(4000);
    CHECK(confirms == 0);
    send_event(TR(STR_TRIAL_HOLD), LV_EVENT_RELEASED);
    player_ui_power_dialog(&g_ui, 0); run(1000);

    shown_off = 0;
    ui_show_toast(&g_ui, "a toast"); run(1000);
    CHECK(shown_off == 0);
}

/* The last minute opens the screen by itself, whatever is open by then. */
static void last_minute(void) {
    lv_obj_t *trial;
    fresh(70); click(TR(STR_TRIAL_CHECK)); run(100);
    volume_pop_open(g_ui.volume_pop); run(100);
    CHECK(volume_pop_is_open(g_ui.volume_pop));
    client.view.trial.left = 60; run(100);
    CHECK(trial_full() && !volume_pop_is_open(g_ui.volume_pop));
    shown_on = 0; run(1500); CHECK(shown_on > 0);

    fresh(70); click(TR(STR_TRIAL_CHECK)); run(100);
    visualizer_ui_open_chooser(g_ui.visualizer); run(100);
    CHECK(visualizer_ui_is_open(g_ui.visualizer));
    client.view.trial.left = 60; run(100);
    CHECK(trial_full() && !visualizer_ui_is_open(g_ui.visualizer));
    shown_on = 0; run(1500); CHECK(shown_on > 0);

    fresh(70); click(TR(STR_TRIAL_CHECK)); run(100);
    player_ui_debug_visualizer(&g_ui, "spectrum"); run(100);
    CHECK(visualizer_ui_is_fullscreen(g_ui.visualizer));
    client.view.trial.left = 60; run(100);
    CHECK(trial_full() && !visualizer_ui_is_open(g_ui.visualizer));

    /* A page opened behind the bar goes under it, the power dialog does not. */
    fresh(70); click(TR(STR_TRIAL_CHECK)); run(100);
    player_ui_open_settings(&g_ui, "root");
    player_ui_power_dialog(&g_ui, 1); run(100);
    client.view.trial.left = 60; run(100);
    trial = lv_obj_get_parent(find(g_ui.root, TR(STR_TRIAL_TITLE)));
    CHECK(trial_full() && player_ui_power_dialog_open(&g_ui));
    CHECK(in_front(power_ui_obj(g_ui.power_dialog), trial));
    CHECK((uint32_t)lv_obj_get_index(trial) == lv_obj_get_child_count(g_ui.content) - 2);
    player_ui_power_dialog(&g_ui, 0);
}

/* A warning is not replaced by another message: its time has to pass. */
static void toast_over(void) {
    for (int ms = 0; toast_visible(g_ui.toast) && ms < 20000; ms += 100) {
        now += 100;
        lv_timer_handler();
    }
    CHECK(!toast_visible(g_ui.toast));
}

/* The daemon refuses both, and the pages do not wait for its answer. */
static void refused(void) {
    const char *first = TR(STR_DM_TRIAL_CONFIRM_FIRST);
    fresh(277); click(TR(STR_TRIAL_CHECK)); run(100);
    player_ui_open_settings(&g_ui, "usb");
    click(TR(STR_SET_STOR_UMS));
    CHECK(seen(first) && !settings_ui_ums_modal_active(g_ui.settings));
    CHECK(!lv_obj_has_state(button(TR(STR_SET_STOR_UMS)), LV_STATE_DISABLED));
    toast_over();
    player_ui_open_settings(&g_ui, "display");
    click(TR(STR_SET_DISP_CLASSIC));
    CHECK(seen(first));

    toast_over();
    player_ui_open_settings(&g_ui, "usb");  /* confirmed with the page open */
    client.view.trial.active = false;
    click(TR(STR_SET_STOR_UMS));
    CHECK(seen(TR(STR_SET_STOR_UMS_NO_USB)));

    /* musicOS runs from the internal storage: a reason instead of a dead row. */
    lv_obj_t *row = button(TR(STR_SET_STOR_UMS));
    ui_runtime_bind(&client);
    settings_ui_tick(g_ui.settings);
    CHECK(lv_obj_has_state(row, LV_STATE_DISABLED));
    client.view.storage.present = client.view.storage.ums_in_menu = true;
    settings_ui_tick(g_ui.settings);
    CHECK(!lv_obj_has_state(row, LV_STATE_DISABLED));
    toast_over();
    click(TR(STR_SET_STOR_UMS));
    CHECK(seen(TR(STR_DM_STOR_UMS_IN_MENU)) && !settings_ui_ums_modal_active(g_ui.settings));
    /* Also with a cable and a card in it. */
    client.view.storage.usb_present = client.view.storage.sd_present = client.view.storage.ums_supported = true;
    toast_over();
    settings_ui_tick(g_ui.settings);
    click(TR(STR_SET_STOR_UMS));
    CHECK(seen(TR(STR_DM_STOR_UMS_IN_MENU)) && !settings_ui_ums_modal_active(g_ui.settings));
    CHECK(!seen(TR(STR_SET_STOR_UMS_READY)));
    client.view.storage.ums_in_menu = false;
    settings_ui_tick(g_ui.settings);
    CHECK(seen(TR(STR_SET_STOR_UMS_READY)) && !lv_obj_has_state(row, LV_STATE_DISABLED));
    memset(&client.view.storage, 0, sizeof(client.view.storage));
    ui_runtime_bind(NULL);
    toast_over();
    player_ui_open_settings(&g_ui, "display");
    click(TR(STR_SET_DISP_CLASSIC));
    CHECK(seen(TR(STR_SET_TOAST_CLASSIC_ERR)));
}

int main(void) {
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(UI_SCREEN_W, UI_SCREEN_H);
    lv_display_set_flush_cb(d, flush_cb);
    lv_display_add_event_cb(d, invalidate_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_display_set_buffers(d, draw_buf, NULL, sizeof(draw_buf),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    unsetenv("MUSICOS_LANG");
    i18n_init_from_env(NULL, "en_US");
    CHECK(player_ui_init(&g_ui, "") == 0);
    g_mf = g_ui.mf = &client;
    g_ui_ready = 1;
    none();
    screen_and_bar();
    shown_in_log();
    hold();
    keys();
    panel_off();
    covered();
    last_minute();
    refused();
    printf("trial_ui_test: %d checks, %d failure(s)\n", checks, failures);
    return failures != 0;
}
