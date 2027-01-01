/* layout_test.c - every screen of NW-A55 in one language: do the texts fit?
 *
 * The whole UI on a headless display, with made-up data (layout_data.c) and the
 * font of the device.  Each state of a screen is opened in a process of its
 * own, touched like a finger would, and checked by layout_check.c; then every
 * thing that can be touched there is tried the same way.  Findings and one PNG
 * a state go to OUT.
 *
 *   make layout-test DEVICE=a55 FONT=file [LANGUAGE=en_US] [OUT=dir] [ONLY=screen]
 *
 * It needs the font file, so it does not run on GitHub. */
#include "frontends/lvgl/app/shell_trial.h"
#include "frontends/lvgl/app/shell_ui_events.h"
#include "frontends/lvgl/browser/browser.h"
#include "frontends/lvgl/page/toast.h"
#include "frontends/lvgl/page/trackinfo.h"
#include "frontends/lvgl/page/volume.h"
#include "frontends/lvgl/settings/settings.h"
#include "frontends/lvgl/ui/ui_internal.h"
#include "shared/i18n.h"
#include "tests/layout_check.h"
#include "tests/layout_data.h"
#include "tests/layout_png.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* The app layer is linked but its main loop is not started. */
#define NO_PLATFORM(name) \
    void name(void); void name(void) { fprintf(stderr, "called " #name "\n"); abort(); }
NO_PLATFORM(mp_input_close)
NO_PLATFORM(mp_input_fd)
NO_PLATFORM(mp_input_idle)
NO_PLATFORM(mp_input_init)
NO_PLATFORM(mp_input_key_fd)
NO_PLATFORM(mp_input_poll)
NO_PLATFORM(mp_input_set_key_grab)
NO_PLATFORM(mp_input_should_quit)
NO_PLATFORM(present_commit)
NO_PLATFORM(present_gpu_readback_bgra)
NO_PLATFORM(present_panel_off)
NO_PLATFORM(present_panel_on)
NO_PLATFORM(present_reinit)
NO_PLATFORM(present_t_draw)
NO_PLATFORM(present_t_swap)
NO_PLATFORM(present_upload_rect_bgra)
NO_PLATFORM(present_upload_rect_bgra_pitch)
int present_gpu_available(void);
int present_gpu_available(void) { return 0; }
int present_gpu_frames(void);
int present_gpu_frames(void) { return 0; }

#define MAX_DEPTH 4
#define MAX_TARGETS 48
#define MAX_STATES 900
#define HOLD 1000               /* added to a target: a long press */
#define CHILD_SECONDS 20

typedef struct { const char *name, *kind, *arg; int depth; } Screen;
static const Screen k_screens[] = {
    { "home", "home", "", 2 }, { "home-mini", "pull", "-1", 1 }, { "home-menu", "pull", "1", 1 },
    { "queue", "queue", "", 2 }, { "trackinfo", "trackinfo", "", 1 },
    { "volume", "volume", "", 1 }, { "volume-mix", "volume", "mix", 1 }, { "power-off", "power", "", 1 },
    { "library", "library", "root", 1 }, { "tracks", "library", "tracks", 3 },
    { "albums", "library", "albums", 2 }, { "artists", "library", "artists", 2 },
    { "hires", "library", "hires", 1 },
    { "playlists", "m3u", "root", 4 }, { "files", "files", "root", 2 },
    { "files-dir", "files", "internal", 4 }, { "files-sd", "files", "sd", 2 },
    { "settings", "settings", "root", 1 }, { "settings-about", "settings", "about", 2 },
    { "settings-storage", "settings", "storage", 3 }, { "settings-stats", "settings", "stats", 2 },
    { "settings-ignored", "settings", "ignored", 2 }, { "settings-region", "settings", "region", 3 },
    { "settings-time", "settings", "region-time", 2 }, { "settings-display", "settings", "display", 2 },
    { "settings-power", "settings", "power", 2 }, { "settings-playback", "settings", "playback", 2 },
    { "settings-sound", "settings", "sound", 2 }, { "settings-usb", "settings", "usb", 3 },
    { "settings-usb-dac", "settings", "usb-dac", 2 }, { "settings-rebuild", "settings", "rebuild", 2 },
    { "settings-advanced", "settings", "advanced", 2 }, { "settings-logs", "settings", "logs", 3 },
    { "usbdac", "usbdac", "", 2 }, { "visualizer", "visualizer", "", 2 },
    { "trial", "trial", "277", 1 }, { "trial-last-minute", "trial", "42", 1 },
    { "toast-home", "toast", "", 0 }, { "toast-files", "toast", "files", 0 },
    { "toast-settings", "toast", "settings", 0 }, { "toast-visualizer", "toast", "visualizer", 0 },
};
static const char *const k_sets[] = { "1", "22", "9999" };

static uint8_t pixels[UI_SCREEN_W * UI_SCREEN_H * 4];
static uint32_t now = 1000;
static lv_point_t finger;
static int finger_down;
static char out_dir[512];
static unsigned states[MAX_STATES];
static int n_states, n_runs, n_broken;
static lv_display_t *display;

static uint32_t tick(void) { return now; }
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;
    lv_display_flush_ready(d);
}
static void read_cb(lv_indev_t *i, lv_indev_data_t *data) {
    (void)i;
    data->point = finger;
    data->state = finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void run(int ms) {
    for (; ms > 0; ms -= 20) {
        now += 20;
        if (layout_client.view.trial.present) shell_trial_tick();
        lv_timer_handler();
    }
}

static void trial(int left) {
    MfTrialView *t = &layout_client.view.trial;
    memset(t, 0, sizeof(*t));
    t->present = t->active = t->timer_ok = true;
    t->left = left;
}

static void open_screen(const Screen *s) {
    PlayerUI *ui = &g_ui;
    const char *k = s->kind;
    if (!strcmp(k, "pull")) player_ui_set_pull(ui, atoi(s->arg));
    else if (!strcmp(k, "queue")) player_ui_open_playlist(ui);
    else if (!strcmp(k, "trackinfo")) player_ui_open_trackinfo(ui);
    else if (!strcmp(k, "volume")) {
        layout_client.view.route.mix_active = *s->arg != 0;
        volume_pop_open(ui->volume_pop);
    }
    else if (!strcmp(k, "power")) player_ui_power_dialog(ui, 1);
    else if (!strcmp(k, "settings")) player_ui_open_settings(ui, s->arg);
    else if (!strcmp(k, "usbdac")) player_ui_open_usbdac(ui);
    else if (!strcmp(k, "visualizer")) player_ui_open_visualizer(ui);
    else if (!strcmp(k, "trial")) trial(atoi(s->arg));
    else if (!strcmp(k, "toast")) {
        if (!strcmp(s->arg, "files")) player_ui_open_browser(ui, "files", "internal");
        if (!strcmp(s->arg, "settings")) player_ui_open_settings(ui, "storage");
        if (!strcmp(s->arg, "visualizer")) player_ui_open_visualizer(ui);
        run(1500);
        ui_show_toast(ui, TR(STR_DM_STOR_RECOVER_REBOOT));  /* the longest warning */
    } else if (strcmp(k, "home")) player_ui_open_browser(ui, k, s->arg);
    run(1500);
}

/* ---- what can be touched ---- */

typedef struct { lv_obj_t *obj; char text[64]; int data; } Target;
static Target targets[MAX_TARGETS];
static int n_targets;

static void first_text(lv_obj_t *o, char *out, size_t cap) {
    if (lv_obj_is_hidden(o) || *out) return;
    if (lv_obj_check_type(o, &lv_label_class)) {
        snprintf(out, cap, "%s", lv_label_get_text(o));
        for (char *p = out; *p; p++) if (*p == '\n' || *p == '|') *p = ' ';
        if ((unsigned char)out[0] == 0xee || (unsigned char)out[0] == 0xef) out[0] = 0;  /* an icon */
    }
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) first_text(lv_obj_get_child(o, (int32_t)i), out, cap);
}

static void find_targets(lv_obj_t *o) {
    if (lv_obj_is_hidden(o) || n_targets == MAX_TARGETS) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    if (lv_obj_is_clickable(o) && w >= 20 && h >= 20 && w * h < UI_SCREEN_W * UI_SCREEN_H / 2) {
        Target *t = &targets[n_targets];
        int alike = 0;
        t->obj = o;
        t->text[0] = 0;
        first_text(o, t->text, sizeof(t->text));
        t->data = strstr(t->text, LAYOUT_DATA_MARK) != NULL;
        /* Two rows of a list tell as much as all of them. */
        for (int i = 0; i < n_targets; i++) alike += t->data && targets[i].data;
        if (alike < 2) n_targets++;
    }
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) find_targets(lv_obj_get_child(o, (int32_t)i));
}

static void look_for_targets(void) {
    n_targets = 0;
    lv_obj_update_layout(lv_screen_active());
    find_targets(lv_screen_active());
}

static void touch(int which) {
    int held = which >= HOLD;
    look_for_targets();
    if (which % HOLD >= n_targets) return;
    lv_obj_t *o = targets[which % HOLD].obj;
    lv_area_t a;
    lv_obj_scroll_to_view_recursive(o, LV_ANIM_OFF);
    run(100);
    lv_obj_get_coords(o, &a);
    finger.x = (a.x1 + a.x2) / 2;
    finger.y = (a.y1 + a.y2) / 2;
    finger_down = 1; run(held ? 1200 : 100);
    finger_down = 0; run(1500);
}

/* ---- one state ---- */

static void child(const Screen *s, int set, const int *path, int depth, const char *name, FILE *to) {
    alarm(CHILD_SECONDS);
    layout_data_set((LayoutSize)set);
    lv_display_enable_invalidation(display, false);
    open_screen(s);
    for (int i = 0; i < depth; i++) touch(path[i]);
    lv_obj_t *root = lv_screen_active();
    int toast = !strcmp(s->kind, "toast");
    fprintf(to, "S %u\n", layout_check_state(root) * 4 + (unsigned)set);
    look_for_targets();
    for (int i = 0; i < n_targets; i++) fprintf(to, "T %d%s\n", i, targets[i].text);
    layout_check_to(to);
    int labels = layout_check(toast ? toast_obj(g_ui.toast) : root, name);
    fprintf(to, "N %d\n", labels);
    if (toast && !toast_visible(g_ui.toast)) fprintf(to, "%s | toast | not shown | \n", name);

    char png[600];
    snprintf(png, sizeof(png), "%s/new.png", out_dir);
    lv_display_enable_invalidation(display, true);
    lv_obj_invalidate(root);
    lv_refr_now(display);
    if (*out_dir && layout_png_write(png, pixels, UI_SCREEN_W, UI_SCREEN_H, UI_SCREEN_W * 4))
        fprintf(to, "%s | png | not written | \n", name);
    fprintf(to, "E\n");
}

static void explore(const Screen *s, int set, int *path, int depth, const char *name, const char *lang) {
    static char texts[MAX_DEPTH + 1][MAX_TARGETS][64];
    char line[1200], lines[64][1200];
    int fd[2], n = 0, n_lines = 0, ended = 0, status, labels = 0;
    unsigned state = 0;
    if (n_states == MAX_STATES || pipe(fd)) { n_broken++; return; }
    fflush(NULL);
    pid_t pid = fork();
    if (!pid) {
        close(fd[0]);
        FILE *to = fdopen(fd[1], "w");
        child(s, set, path, depth, name, to);
        fclose(to);
        _exit(0);
    }
    close(fd[1]);
    n_runs++;
    FILE *from = fdopen(fd[0], "r");
    while (fgets(line, sizeof(line), from)) {
        line[strcspn(line, "\n")] = 0;
        if (!strncmp(line, "S ", 2)) state = (unsigned)strtoul(line + 2, NULL, 10);
        else if (!strncmp(line, "N ", 2)) labels = atoi(line + 2);
        else if (!strcmp(line, "E")) ended = 1;
        else if (!strncmp(line, "T ", 2) && n < MAX_TARGETS) {
            char *text;
            (void)strtol(line + 2, &text, 10);
            snprintf(texts[depth][n++], sizeof(texts[0][0]), "%s", text);
        } else if (n_lines < 64) snprintf(lines[n_lines++], sizeof(lines[0]), "%s", line);
    }
    fclose(from);
    if (waitpid(pid, &status, 0) != pid || status || !ended || !labels) {
        printf("BROKEN %s: status %d, %d labels\n", name, status, labels);
        n_broken++;
        return;
    }
    for (int i = 0; i < n_lines; i++) layout_check_merge(lines[i], lang);
    for (int i = 0; i < n_states; i++) if (states[i] == state) return;
    states[n_states++] = state;
    if (*out_dir) {
        char old[600], png[600], list[600];
        snprintf(old, sizeof(old), "%s/new.png", out_dir);
        snprintf(png, sizeof(png), "%s/%03d.png", out_dir, n_states);
        rename(old, png);
        snprintf(list, sizeof(list), "%s/list.txt", out_dir);
        FILE *f = fopen(list, "a");
        if (f) { fprintf(f, "%03d.png | %s\n", n_states, name); fclose(f); }
    }
    if (depth >= s->depth || depth >= MAX_DEPTH) return;
    for (int i = 0; i < n; i++) {
        for (int hold = 0; hold < 2; hold++) {
            char next[300];
            if (hold && !strstr(texts[depth][i], LAYOUT_DATA_MARK)) continue;
            path[depth] = i + (hold ? HOLD : 0);
            snprintf(next, sizeof(next), "%.200s > %s%.40s", name, hold ? "hold " : "",
                     *texts[depth][i] ? texts[depth][i] : "(icon)");
            explore(s, set, path, depth + 1, next, lang);
        }
    }
}

int main(int argc, char **argv) {
    const char *font = argc > 1 ? argv[1] : "", *locale = argc > 2 ? argv[2] : "pl_PL";
    const char *only = argc > 4 ? argv[4] : "";
    if (argc > 3) snprintf(out_dir, sizeof(out_dir), "%s", argv[3]);
    if (access(font, R_OK)) {
        printf("layout_test: FONT=file with Polish letters, please\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (!layout_data_make_dirs()) return 2;
    lv_init();
    lv_tick_set_cb(tick);
    display = lv_display_create(UI_SCREEN_W, UI_SCREEN_H);
    lv_display_set_flush_cb(display, flush_cb);
    lv_display_set_buffers(display, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
    unsetenv("MUSICOS_LANG");
    i18n_init_from_env(NULL, locale);
    if (player_ui_init(&g_ui, font)) return 2;
    i18n_init_from_env(NULL, locale);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_cb);
    layout_data_bind(&layout_client);

    for (unsigned i = 0; i < sizeof(k_screens) / sizeof(k_screens[0]); i++) {
        const Screen *s = &k_screens[i];
        if (*only && strcmp(only, s->name)) continue;
        for (int set = 2; set >= 0; set--) {
            char name[64];
            int path[MAX_DEPTH + 1] = { 0 };
            snprintf(name, sizeof(name), "%s/%s", s->name, k_sets[set]);
            /* The first set goes all the way, the others only look at the numbers. */
            Screen here = *s;
            if (set != 2 && here.depth > 1) here.depth = 1;
            explore(&here, set, path, 0, name, locale);
        }
    }
    char report[600];
    snprintf(report, sizeof(report), "%s/findings.txt", *out_dir ? out_dir : ".");
    FILE *f = fopen(report, "w");
    int bad = f ? layout_check_end(f, 15) : 1;
    if (f) fclose(f);
    printf("layout_test %s: %d runs, %d states, %d findings, %d broken\n", locale, n_runs, n_states, bad, n_broken);
    return bad || n_broken;
}
