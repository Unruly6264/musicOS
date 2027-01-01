/* layout_hooks.c - layout-test: what the settings pages ask for, the device
 * identity (instead of nvp.c), and the device's files for layout_pages.c. */
#include "musicos_platform/input.h"
#include "layout_data.h"
#include "layout_fakes.h"

#include "frontends/lvgl/app/shell_ui_events.h"
#include "frontends/lvgl/settings/internal.h"
#include "frontends/lvgl/ui/ui_library.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PUT(field, ...) snprintf(field, sizeof(field), __VA_ARGS__)

/* ---- settings hooks -------------------------------------------------- */
static void get_status(void *ctx, SettingsStatus *st) {
    const MfStorageView *s = &layout_client.view.storage;
    int n = layout_data_count();
    (void)ctx;
    memset(st, 0, sizeof(*st));
    PUT(st->db_path, "/opt3/musicOS/data/library.db");
    st->internal_tracks = n - n / 2;
    st->sd_tracks = n / 2;
    st->scan_done = st->scan_total = n;
    st->sd_mounted = st->sd_present = st->usb_present = 1;
    st->ums_supported = st->ums_in_menu = 1;
    st->internal_used = (unsigned long long)s->internal_used_bytes;
    st->internal_total = (unsigned long long)s->internal_total_bytes;
    st->sd_used = (unsigned long long)s->used_bytes;
    st->sd_total = (unsigned long long)s->total_bytes;
}

static void get_region(void *ctx, SettingsRegionStatus *out) {
    const MfRegionView *r = &layout_client.view.region;
    (void)ctx;
    memset(out, 0, sizeof(*out));
    PUT(out->timezone, "%s", r->timezone);
    PUT(out->locale, "%s", r->locale);
    out->clock_24h = out->ntp_auto = 1;
    out->ntp_last_ok = r->ntp_last_ok;
}

static int largest(PowerOptionKind kind) {
    const PowerOptionTable *t = &OPTION_TABLES[kind];
    int max = t->values[0];
    for (int i = 1; i < t->count; i++)
        if (t->values[i] > max) max = t->values[i];
    return max;
}

static void get_power(void *ctx, PowerConfig *out) {
    (void)ctx;
    power_config_defaults(out);
    out->dim_after_s = largest(OPT_DIM);
    out->screen_off_after_s = largest(OPT_SCREEN_OFF_TIME);
    out->screen_off_on_power_s = largest(OPT_SCREEN_OFF_ON_POWER);
    out->auto_shutdown_s = largest(OPT_IDLE_SHUTDOWN);
    out->low_battery_warn_pct = largest(OPT_LOW_BATTERY);
    out->backlight_pct = 100;
    out->vis_high_fps = out->vis_keep_awake = 1;
}

static void get_display(void *ctx, DisplayConfig *out) {
    (void)ctx;
    memset(out, 0, sizeof(*out));
    out->hw_accel = out->home = out->browser = 1;
    out->playlist = out->settings = out->visualizer = 1;
}

static int yes(void *ctx) { (void)ctx; return 1; }

void layout_hooks_bind(void) {
    /* The settings are made on the first opening. */
    player_ui_open_settings(&g_ui, "root");
    if (!g_ui.settings) { printf("FAIL no settings\n"); exit(1); }
    SettingsHooks *h = &g_ui.settings->hooks;
    h->get_status = get_status;
    h->get_region = get_region;
    h->get_power = get_power;
    h->get_display = get_display;
    h->get_auto_mount = yes;
    h->get_persist_playback = yes;
    settings_ui_close(g_ui.settings);
}

/* ---- nvp.c: a NW-A55 ------------------------------------------------- */
void nvp_read_info(SettingsNvpInfo *out) {
    memset(out, 0, sizeof(*out));
    out->available = 1;
    PUT(out->serial, "5066281");
    PUT(out->model_id, "0x25000004");
    PUT(out->model_name, "NW-A55");
    PUT(out->product, "NW-A55");
    PUT(out->pcd, "12345678");
    PUT(out->region, "CEW (0x00000101)");
    PUT(out->color, "0x00000001");
    PUT(out->pwb, "B85101T802");
    PUT(out->pdm, "5279405610552");
    PUT(out->mfg_date, "2018-12-31");
    PUT(out->kas_profile, "A50");
    PUT(out->bt_mac, "00:13:A9:**:**:XX");
}
void nvp_read_info_full(SettingsNvpInfo *out) { nvp_read_info(out); }

/* ---- the device's files ---------------------------------------------- */
static struct { int used, logs, next, count; struct dirent entry; } dir;

DIR *layout_opendir(const char *path) {
    dir.logs = !strcmp(path, "/var/log");
    dir.next = 0;
    dir.count = dir.logs ? 4 : layout_data_count();
    dir.used = 1;
    return (DIR *)&dir;
}

struct dirent *layout_readdir(DIR *d) {
    static const char *const logs[] = { "musicos-shell.log", "musicosd.log",
                                        "player.log", "power.log" };
    (void)d;
    if (!dir.used || dir.next >= dir.count) return NULL;
    int i = dir.next++;
    memset(&dir.entry, 0, sizeof(dir.entry));
    if (dir.logs)
        PUT(dir.entry.d_name, "%s", logs[i]);
    else if (i % 2 == 0 && (i < 12 || dir.count < 3))
        PUT(dir.entry.d_name, "Zażółć gęślą jaźń – bardzo długi folder z płytami kompaktowymi %04d", i + 1);
    else
        PUT(dir.entry.d_name, "Zażółć gęślą jaźń 中文文件名 – nagranie archiwalne z radia %04d.flac", i + 1);
    return &dir.entry;
}

int layout_closedir(DIR *d) { (void)d; dir.used = 0; return 0; }

int layout_stat(const char *path, struct stat *st) {
    size_t n = strlen(path);
    int file = (n > 5 && !strcmp(path + n - 5, ".flac")) ||
               (n > 4 && !strcmp(path + n - 4, ".log"));
    memset(st, 0, sizeof(*st));
    st->st_mode = file ? S_IFREG | 0644 : S_IFDIR | 0755;
    /* A log at its largest looks like "1024.0 KB", a track like "1907.3 MB". */
    st->st_size = !file ? 0 : !strcmp(path + n - 4, ".log") ? 1048575 : 1999999999;
    return 0;
}

int layout_access(const char *path, int mode) { (void)path; (void)mode; return 0; }

static FILE *text_file(const char *text) {
    FILE *f = tmpfile();
    if (!f) return NULL;
    fputs(text, f);
    rewind(f);
    return f;
}

FILE *layout_fopen(const char *path, const char *mode) {
    if (!strcmp(path, "/etc/musicos-release"))
        return text_file("name=musicOS\nboard=NW-A55 (MT8590)\ndevice=a55\n"
                         "buildroot=2024.02.11\ngit=ab1023e-dirty\n");
    if (!strcmp(path, "/proc/cmdline"))
        return text_file("console=ttyMT0 androidboot.serialno=5066281\n");
    size_t n = strlen(path);
    if (n > 4 && !strcmp(path + n - 4, ".log"))
        return text_file("[2027-12-31 23:59:59] [I] [audio] open pcm=default rate=192000 bits=24\n"
                         "[2027-12-31 23:59:59] [I] [power] battery=100% 4350 mV charging\n");
    return fopen(path, mode);
}

int layout_uname(struct utsname *u) {
    memset(u, 0, sizeof(*u));
    PUT(u->release, "3.10.26");
    PUT(u->machine, "armv7l");
    return 0;
}

/* The touch test page asks for it: nothing was dropped and nothing was late. */
void mp_input_touch_trace(MpTouchTrace *out) { memset(out, 0, sizeof(*out)); }
