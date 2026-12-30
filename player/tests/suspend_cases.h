/* suspend_cases.h - NW-A55 goes to sleep, wakes up and starts again.
 *
 * Part of audio_guard_test.c: the real daemon_power.c, power.c and the start of
 * musicosd_main.c around the real player and the made-up codec.  The time that
 * power.c gets is made up as well.  Made up too: the screen, the battery, Wi-Fi,
 * Bluetooth and the connection to the screen process. */
#ifndef SUSPEND_CASES_H
#define SUSPEND_CASES_H

#define nanosleep(t, rest) ((void)(t))        /* the Bluetooth chip settles at once */
#include "daemon/core/daemon_power.c"
#undef nanosleep
#define main musicosd_main
#define usage musicosd_usage
#include "daemon/musicosd_main.c"
#undef usage
#undef main

/* ---- the rest of the daemon ---------------------------------------------- */
static MusicosDaemon g_d;
static uint64_t g_ms;               /* the time of power.c */
static int g_wifi_down, g_hci_down, g_keep_awake;
static char g_events[1024];         /* to the screen process */

static void event(const char *name) {
    size_t n = strlen(g_events);
    snprintf(g_events + n, sizeof(g_events) - n, "%s ", name);
}
void rpc_server_emit(RpcServer *srv, const char *name, const char *data) { event(name); }
unsigned rpc_server_request_ack(RpcServer *srv, const char *name, const char *data, int ms) {
    event(name);
    return 1;
}
void daemon_toast(MusicosDaemon *d, const char *text) { event(text); }
uint64_t daemon_boot_ms(void) { return g_ms; }
int trial_active(void) { return 0; }
int library_scanning(void) { return 0; }
void bt_backend_snapshot(BtSnapshot *out) { memset(out, 0, sizeof(*out)); out->powered = 1; }
int bt_backend_set_powered(int on) { return 0; }
void btsink_backend_get_status(BtSinkStatus *out) { memset(out, 0, sizeof(*out)); }
void wifi_backend_snapshot(WifiSnapshot *out) { memset(out, 0, sizeof(*out)); out->powered = 1; }
int wifi_backend_keep_awake_active(void) { return g_keep_awake; }
int airplay_backend_is_connected(void) { return 0; }
void airplay_backend_suspend(void) {}
int web_backend_lease_active(void) { return 0; }
void web_backend_suspend(void) {}
/* Nothing else is taken down before the output is off for certain. */
void wifi_backend_suspend(void) { CHECK(closed()); g_wifi_down++; }
void wifi_backend_resume(void) {}
int proc_system(const char *cmd) {
    if (strstr(cmd, "hci0 down")) { CHECK(closed()); g_hci_down++; }
    return 0;
}
pid_t proc_spawn(const char *path, char *const argv[], unsigned flags) { return 1; }

/* ---- the device ----------------------------------------------------------- */
static int g_light = 255, g_autosleep, g_locked;
static int p_light_get(int *value, int *max) { *value = g_light; *max = 255; return 0; }
static int p_light_set(int value) { g_light = value; return 0; }
static int p_cpu(const PowerCpuPolicy *policy) { return 0; }
static void p_cpu_restore(void) {}
static int p_lock(const char *name) { g_locked |= !strcmp(name, "musicos_power"); return 0; }
static int p_unlock(const char *name) { if (!strcmp(name, "musicos_power")) g_locked = 0; return 0; }
static int p_autosleep(int on) {
    if (on) CHECK(closed() && fake_value("playback mute") == 1);
    g_autosleep = on;
    return 0;
}
static int p_on(void) { return 0; }
static int p_alarm(int64_t at) { return 0; }
static int p_alarm_cancel(void) { return 0; }
static int p_battery(PowerBattery *out) { return -1; }
static int p_shutdown(int reboot) { return -1; }
static const PowerPlatform k_platform = {
    .backlight_get = p_light_get, .backlight_set = p_light_set, .cpu_apply = p_cpu, .cpu_restore = p_cpu_restore,
    .wake_lock = p_lock, .wake_unlock = p_unlock, .autosleep_set = p_autosleep, .request_on = p_on,
    .alarm_arm = p_alarm, .alarm_cancel = p_alarm_cancel, .battery_read = p_battery, .shutdown = p_shutdown,
    .name = "made up",
};

static void device_new(void) {
    core_new();
    memset(&g_d, 0, sizeof(g_d));
    g_ms = 1000;
    g_d.rpc = (RpcServer *)&g_d;        /* never looked into */
    power_config_defaults(&g_d.pcfg);
    g_d.pcfg.auto_suspend = 1;
    PowerHooks hooks = *daemon_power_hooks();
    hooks.ctx = &g_d;
    g_d.power = power_create(&g_d.pcfg, &hooks, &k_platform);
    if (!g_d.power) exit(2);
    memcpy(&g_d.core, &g_core, sizeof(g_core));
}
/* The main loop for so long, as power.c sees it. */
static void loop(int ms) {
    for (int t = 0; t < ms; t += 100) {
        g_ms += 100;
        dac_guard_poll();
        power_tick(g_d.power, g_ms);
        core_tick_audio(&g_d.core);
    }
}
static void screen_off(void) {
    power_power_key(g_d.power, 1, g_ms);
    loop(100);
    power_power_key(g_d.power, 0, g_ms);
    loop(1000);
    CHECK(power_state(g_d.power) == POWER_SCREEN_OFF && g_light == 0);
}
static void screen_on(void) {
    g_events[0] = 0;
    power_note_input(g_d.power, POWER_INPUT_KEY, g_ms);
    loop(300);
    CHECK(power_state(g_d.power) == POWER_ACTIVE && g_light > 0);
}
static int told(const char *what) { return strstr(g_events, what) != NULL; }
#define DEVICE_UNTIL(x, ms) ({ \
    int64_t end_ = now_ms() + (ms); \
    int ok_ = 0; \
    while (!(ok_ = !!(x)) && now_ms() < end_) { core_tick_audio(&g_d.core); usleep(2000); } \
    ok_; })

/* ---- cases ---------------------------------------------------------------- */
/* Paused, asleep, awake: silent until Play, and then as loud as before. */
static void c_suspend_paused(void) {
    device_new();
    core_set_volume(&g_d.core, 23);
    core_play_index(&g_d.core, LONG44);
    CHECK(samples_come());
    screen_off();
    loop(30000);
    CHECK(!g_autosleep && dac_guard_ok());      /* not while it plays */
    core_toggle_play(&g_d.core);
    CHECK(audio_pause_wait(2000) == 0);
    int before = g_samples, prepares = g_prepares;
    loop(30000);
    CHECK(g_autosleep && !g_locked && closed() && g_wifi_down == 1 && g_hci_down == 1);
    sleeps(60000, 1);
    fake_wake();
    loop(300);
    g_events[0] = 0;
    power_notify_resume(g_d.power, g_ms, 60000);
    pm_resume_ack_cb(&g_d);
    loop(300);
    CHECK(power_state(g_d.power) == POWER_ACTIVE && g_light > 0 && !g_autosleep);
    CHECK(told("power.wake") && !told("DAC_STUCK"));
    usleep(50000);
    loop(1000);
    CHECK(closed() && g_samples == before && g_prepares == prepares && g_headphone == 1 && g_woken_on == 0);
    seen_reset();
    core_toggle_play(&g_d.core);
    CHECK(samples_come() && g_toasts == 0 && seen("0ohp1w"));
    CHECK(g_prepares == prepares + 1 && fake_value("master volume") == 23);
    core_stop(&g_d.core);
}

/* Refused for another reason: nothing is touched.  Then the output cannot be
 * turned off: closed, no sleep, and Wi-Fi and Bluetooth stay up. */
static void c_suspend_refused(void) {
    device_new();
    sfx_begin();                                /* like the daemon, before anything plays */
    core_play_index(&g_d.core, LONG44);
    CHECK(samples_come());
    core_toggle_play(&g_d.core);
    CHECK(audio_pause_wait(2000) == 0);
    g_keep_awake = 1;
    CHECK(ph_prepare_suspend(&g_d) == 1 && dac_guard_ok() && fake_pcm_open);
    g_keep_awake = 0;
    fake_control("output device")->deaf = 1;
    g_cannot_off = 1;
    /* A sound of the interface that nobody has heard yet is not played later. */
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    sfx_click();
    CHECK(audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED));
    CHECK(ph_prepare_suspend(&g_d) == 1 && !audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED));
    CHECK(audio_settings_ui_sfx_write(0) == 0);
    screen_off();
    loop(30000);
    CHECK(!g_autosleep && g_locked && !fake_pcm_open && !dac_guard_ok());
    CHECK(g_wifi_down == 0 && g_hci_down == 0);
    fake_control("output device")->deaf = 0;
    g_cannot_off = 0;
    loop(75000);                                /* it tries again by itself */
    CHECK(g_autosleep && closed() && g_wifi_down == 1);
    sfx_end();
}

/* A sound of the interface is on its way, by a thread that is slow: that one is
 * gone too before the device gets ready to sleep. */
static void slow_until_wifi(void) {
    for (int i = 0; i < 300 && g_wifi_down == 0; i++) usleep(1000);
}
static void c_suspend_sound(void) {
    device_new();
    sfx_begin();
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    atomic_store(&fake_before_write, slow_until_wifi);
    sfx_click();
    sfx_ticks(1);
    CHECK(UNTIL(!atomic_load(&fake_before_write), 5000) && fake_pcm_open);
    CHECK(ph_prepare_suspend(&g_d) == 0 && g_wifi_down == 1 && g_hci_down == 1 && closed());
    CHECK(audio_settings_ui_sfx_write(0) == 0);
    sfx_end();
}

/* The thread that writes has closed the output and ends. */
static int writer_gone(void) {
    pthread_mutex_lock(&g_eng.mu);
    int gone = g_eng.finished;
    pthread_mutex_unlock(&g_eng.mu);
    return gone;
}

/* Sleep that nobody announced.  While it plays: it stops, on this track, with
 * one message.  While paused: off by itself, and nothing until Play.  No sample
 * gets out after sleep if the PCM tells, otherwise at most the one write that
 * the thread was about to make (dac_rule.h). */
static void unnoticed(int pcm_tells) {
    device_new();
    core_play_index(&g_d.core, LONG44);
    CHECK(samples_come());
    sleeps(5000, pcm_tells);
    fake_wake();
    CHECK(DEVICE_UNTIL(!g_d.core.playback.playing && writer_gone(), 5000));
    if (pcm_tells) CHECK(g_samples == g_samples_then);
    CHECK(closed() && g_toasts == 1 && !strcmp(g_toast, "@i18n:PLAY_OUT_INTERRUPTED"));
    int prepares = g_prepares;
    loop(2000);
    CHECK(g_prepares == prepares && g_d.core.playback.song == LONG44 && closed());
    core_toggle_play(&g_d.core);
    CHECK(samples_come() && g_toasts == 1);

    core_toggle_play(&g_d.core);
    CHECK(audio_pause_wait(2000) == 0);
    usleep(20000);
    int before = g_samples;
    sleeps(5000, pcm_tells);
    fake_wake();
    loop(100);
    CHECK(off() && fake_pcm_open);
    loop(2000);
    CHECK(g_samples == before && off() && g_toasts == 1);
    core_toggle_play(&g_d.core);
    CHECK(DEVICE_UNTIL(!g_d.core.playback.playing && writer_gone(), 5000));
    CHECK(g_samples == before && closed() && g_toasts == 2);
    core_toggle_play(&g_d.core);
    CHECK(samples_come());
    core_stop(&g_d.core);
}
static void c_suspend_unnoticed(void) { unnoticed(1); }
static void c_suspend_untold(void) { unnoticed(0); }

/* The codec hangs: the screen goes dark as always, the device stays awake, no
 * key waits, and whoever turns the screen on is told every time. */
static void c_suspend_stuck(void) {
    device_new();
    core_play_index(&g_d.core, LONG44);
    until_marked();
    CHECK(DEVICE_UNTIL(!g_d.core.playback.playing, 8000));
    CHECK(!strcmp(g_toast, "@i18n:DAC_STUCK"));
    for (int i = 0; i < 3; i++) {
        screen_off();
        QUICK(loop(i == 1 ? 200000 : 30000));
        CHECK(power_state(g_d.power) == POWER_SCREEN_OFF && g_light == 0);
        CHECK(!g_autosleep && g_locked && g_wifi_down == 0 && g_hci_down == 0);
        screen_on();
        char *wake = strstr(g_events, "power.wake"), *say = strstr(g_events, "@i18n:DAC_STUCK");
        CHECK(wake && say && wake < say && !strstr(say + 1, "@i18n:DAC_STUCK"));
    }
    /* Only the screen that was dark: a dim one says nothing. */
    g_events[0] = 0;
    ph_on_state(&g_d, POWER_DIM, "");
    ph_on_state(&g_d, POWER_ACTIVE, "");
    CHECK(!told("DAC_STUCK"));
    CHECK(closed());
}

/* The last daemon ended while it played.  The output is off before the new one
 * does anything, also without audio. */
static int g_started;
MusicosDaemon *daemon_start(const DaemonOptions *opt) {
    g_started++;
    CHECK(fake_value("output device") == 0 && fake_writes > 0);
    return NULL;
}
void daemon_stop(MusicosDaemon *d) {}
void daemon_poll(MusicosDaemon *d, int timeout_ms) {}
void daemon_tick_once(MusicosDaemon *d) {}
void daemon_request_stop(int sig) {}
int daemon_stop_requested(void) { return 1; }
int storage_helper_main(const char *path) { return 0; }
static void c_after_crash(void) {
    char *with[] = { "musicosd", NULL }, *without[] = { "musicosd", "--no-audio", NULL };
    for (int i = 0; i < 4; i++) {
        fake_reset();
        fake_control("output device")->value = HEADPHONE;
        fake_control("standby")->value = i & 2 ? 1 : 0;
        CHECK(musicosd_main(i & 1 ? 2 : 1, i & 1 ? without : with) == 1);
        CHECK(g_started == i + 1 && g_headphone == 0 && fake_out.opened == 0);
    }
}

#endif /* SUSPEND_CASES_H */
