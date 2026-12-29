/* timeout_test.c - host test for the time limits and choices in bootui.c.
 *
 * Includes the real bootui.c and replaces what it calls: the clock only moves
 * when the menu waits or draws, input events come from a list, and /tmp,
 * /contents, /opt3 live in a temporary directory.  A run of several minutes
 * takes milliseconds.  ums.c has its own test; here it only answers.
 *
 *   make timeout-test                 ZX300A, as the authors wrote it
 *   make timeout-test DEVICE=wm1a     the same at 854 px
 *   make timeout-test DEVICE=a55      every silence has to end in Sony
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "ums.h"

#define DEV_FD 1000
#define STILL_RUNNING (-1)

/* What one run did; shared with the child that ran it. */
struct report {
    int code;          /* exit code, or STILL_RUNNING at the end of the test */
    long end_ms;       /* when */
    int frames;
    int early_alive;   /* sign of life before the first frame was shown */
    int early_stage;   /* the same for "first frame" in the log */
    long alive_gap_ms; /* longest time without a new sign of life */
    int ums_starts, ums_stops;
    int marker_during_start; /* /tmp/marker.ok still there when UMS started */
    char flag_during_start[16], flag_during_stop[16], flag_at_end[16]; /* /tmp/bootui.ums, "-": none */
    int marker_at_end;
    int busy_during_start;   /* init was still using /contents */
    long ums_start_at;
    int lun[3];              /* how often UMS was started with internal, eMMC, SD */
    int emmc_shown, sd_shown; /* frames that had this text on the screen */
};
static struct report *rep;

static char root[128];
static long clock_ms, cap_ms, noise_ms, noise_from_ms, alive_at;
static int no_devices, ums_on, ums_start_fails, ums_start_sticks, ums_stop_fails, noise_type;
static long ums_stop_ms, busy_until; /* init removes /tmp/init.contents then */
static char alive[64];

static struct { long at; int type, code, value; } ev_list[128];
static int ev_n, ev_next, noise_down;
static long noise_next;

static int look; /* read the screen: slow, only where it matters */
static int shown(const uint32_t *px, const char *text, int scale);

static const char *map(const char *p, char *buf, size_t n) {
    if (strncmp(p, "/tmp/", 5) && strncmp(p, "/contents/", 10) && strncmp(p, "/opt3/", 6)) {
        fprintf(stderr, "unexpected path %s\n", p);
        return "/nonexistent";
    }
    snprintf(buf, n, "%s%s", root, p);
    return buf;
}
static int exists(const char *p) {
    char b[400];
    return access(map(p, b, sizeof b), F_OK) == 0;
}

static void flag(char *out) { /* what /init reads: the first line of /tmp/bootui.ums */
    char b[400];
    FILE *f = fopen(map("/tmp/bootui.ums", b, sizeof b), "r");
    strcpy(out, "-");
    if (!f) return;
    if (!fgets(out, 16, f)) out[0] = 0;
    fclose(f);
    out[strcspn(out, "\n")] = 0;
}

static void finish(int code) {
    rep->code = code;
    rep->end_ms = clock_ms;
    flag(rep->flag_at_end);
    rep->marker_at_end = exists("/tmp/marker.ok");
    if (clock_ms - alive_at > rep->alive_gap_ms) rep->alive_gap_ms = clock_ms - alive_at;
    _exit(0);
}
static void advance(long ms) {
    char b[400];
    clock_ms += ms;
    if (busy_until && clock_ms >= busy_until) {
        unlink(map("/tmp/init.contents", b, sizeof b));
        busy_until = 0;
    }
    if (clock_ms > cap_ms) finish(STILL_RUNNING);
}

/* --- what bootui.c gets instead of the system ---------------------------- */
static int t_open(const char *p, int flags, ...) {
    char b[400];
    va_list ap;
    va_start(ap, flags);
    int m = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    if (!strncmp(p, "/dev/input/event", 16)) {
        if (!no_devices && !strcmp(p + 16, "0")) return DEV_FD;
        errno = ENOENT;
        return -1;
    }
    return open(map(p, b, sizeof b), flags, m);
}
static FILE *t_fopen(const char *p, const char *m) { char b[400]; return fopen(map(p, b, sizeof b), m); }
static int t_access(const char *p, int m) { char b[400]; return access(map(p, b, sizeof b), m); }
__attribute__((unused)) static int t_unlink(const char *p) { char b[400]; return unlink(map(p, b, sizeof b)); }
__attribute__((unused)) static int t_rename(const char *p, const char *q) {
    char b[400], c[400];
    return rename(map(p, b, sizeof b), map(q, c, sizeof c));
}
static int t_ioctl(int fd, unsigned long req, struct input_absinfo *ai) {
    (void)fd;
    memset(ai, 0, sizeof *ai);
    /* One touch unit per pixel. */
    if (req == (unsigned long)EVIOCGABS(ABS_MT_POSITION_X)) ai->maximum = 479;
    else if (req == (unsigned long)EVIOCGABS(ABS_MT_POSITION_Y)) ai->maximum = MUSICOS_PANEL_H - 1;
    else return -1;
    return 0;
}
static int t_clock_gettime(clockid_t id, struct timespec *ts) {
    (void)id;
    ts->tv_sec = 1000 + clock_ms / 1000;
    ts->tv_nsec = clock_ms % 1000 * 1000000;
    return 0;
}
static int t_usleep(unsigned us) { advance(us / 1000); return 0; }
static void t_exit(int code) { finish(code); }

static int due(void) {
    return (ev_next < ev_n && ev_list[ev_next].at <= clock_ms) || (noise_ms && noise_next <= clock_ms);
}
static int t_poll(struct pollfd *p, nfds_t n, int timeout) {
    long end = clock_ms + (timeout < 0 ? 1000000 : timeout);
    while (n && !due() && clock_ms < end) advance(1);
    if (!n) advance(end - clock_ms);
    if (!n || !due()) return 0;
    for (nfds_t i = 0; i < n; i++) p[i].revents = i == 0 ? POLLIN : 0;
    return 1;
}
static ssize_t t_read(int fd, void *buf, size_t len) {
    if (fd != DEV_FD) return read(fd, buf, len);
    struct input_event *e = buf;
    size_t n = 0, max = len / sizeof *e;
    memset(buf, 0, len);
    for (; n < max && ev_next < ev_n && ev_list[ev_next].at <= clock_ms; ev_next++, n++) {
        e[n].type = (uint16_t)ev_list[ev_next].type;
        e[n].code = (uint16_t)ev_list[ev_next].code;
        e[n].value = ev_list[ev_next].value;
    }
    /* Noise: a finger that keeps tapping where there is no entry, or with
     * EV_ABS only a sensor that reports positions but never a touch. */
    if (n + 2 < max && noise_ms && noise_next <= clock_ms) {
        e[n].type = EV_ABS; e[n].code = ABS_MT_POSITION_X; e[n++].value = 2;
        if (noise_type == EV_KEY) {
            e[n].type = EV_KEY; e[n].code = BTN_TOUCH; e[n++].value = noise_down = !noise_down;
        }
        noise_next = clock_ms + noise_ms;
    }
    if (n) return (ssize_t)(n * sizeof *e);
    errno = EAGAIN;
    return -1;
}

/* --- display and UMS ------------------------------------------------------- */
int present_init(int w, int h) { (void)w; (void)h; return 0; }
void present_set_rotate(int r) { (void)r; }
void present_frame(const void *pixels) {
    char b[400], now[64] = "";
    if (look) {
        rep->emmc_shown += shown(pixels, "eMMC", 2) || shown(pixels, "eMMC", 1) || shown(pixels, "mmcblk0", 1);
        rep->sd_shown += shown(pixels, "SD card", 2) && shown(pixels, "SD card", 1);
    }
    if (!rep->frames++ && exists("/tmp/bootui.alive")) rep->early_alive = 1;
    if (rep->frames == 1 && exists("/tmp/stage.now")) rep->early_stage = 1;
    FILE *f = fopen(map("/tmp/bootui.alive", b, sizeof b), "r");
    if (f) {
        if (!fgets(now, sizeof now, f)) now[0] = 0;
        fclose(f);
    }
    if (strcmp(now, alive) != 0) {
        if (clock_ms - alive_at > rep->alive_gap_ms) rep->alive_gap_ms = clock_ms - alive_at;
        strcpy(alive, now);
        alive_at = clock_ms;
    }
    advance(5);
}
int ums_probe(int *i, int *e, int *s) { *i = *e = *s = 1; return 0; }
int ums_start(int i, int e, int s, char *err, size_t n) {
    rep->lun[0] += i; rep->lun[1] += e; rep->lun[2] += s;
    rep->ums_starts++;
    rep->marker_during_start = exists("/tmp/marker.ok");
    rep->busy_during_start = exists("/tmp/init.contents");
    rep->ums_start_at = clock_ms;
    flag(rep->flag_during_start);
    if (ums_start_sticks) ums_on = 1; /* fails, and the gadget does not switch off */
    if (ums_start_fails || ums_start_sticks) { snprintf(err, n, "test"); return -1; }
    ums_on = 1;
    return 0;
}
int ums_stop(char *err, size_t n) {
    rep->ums_stops++;
    flag(rep->flag_during_stop);
    advance(ums_stop_ms);
    ums_on = 0; /* as in ums.c: off, even if /contents does not come back */
    if (ums_stop_fails) { ums_stop_fails--; snprintf(err, n, "test"); return -1; }
    return 0;
}
int ums_active(void) { return ums_on; }
const char *ums_warning(void) { return NULL; }

#define open t_open
#define fopen t_fopen
#define access t_access
#define unlink t_unlink
#define rename t_rename
#define ioctl t_ioctl
#define clock_gettime t_clock_gettime
#define usleep t_usleep
#define poll t_poll
#define read t_read
#define _exit t_exit
#define main bootui_main
#include "bootui.c"
#undef open
#undef fopen
#undef access
#undef unlink
#undef rename
#undef ioctl
#undef clock_gettime
#undef usleep
#undef poll
#undef read
#undef _exit
#undef main

/* --- test cases ------------------------------------------------------------- */
/* Is this text on the screen, in any one colour? */
static int shown(const uint32_t *px, const char *text, int scale) {
    int w = (int)strlen(text) * 8 * scale, h = 16 * scale;
    int fx = -1, fy = 0; /* first dot of the text */
#define DOT(x, y) (font8x16[text[(x) / scale / 8] - 32][(y) / scale] >> (7 - (x) / scale % 8) & 1)
    for (int y = 0; y < h && fx < 0; y++)
        for (int x = 0; x < w && fx < 0; x++) if (DOT(x, y)) fx = x, fy = y;
    for (int y0 = 0; y0 + h <= H; y0++)
        for (int x0 = 0; x0 + w <= W; x0++) {
            uint32_t c = px[(y0 + fy) * W + x0 + fx];
            int ok = c != C_BG;
            for (int y = 0; y < h && ok; y++)
                for (int x = 0; x < w && ok; x++) ok = (px[(y0 + y) * W + x0 + x] == c) == DOT(x, y);
            if (ok) return 1;
        }
#undef DOT
    return 0;
}
static int failures, passes;
static void check(int cond, const char *what) {
    if (cond) passes++;
    else failures++;
    printf("%s %s", cond ? "PASS" : "FAIL", what);
    if (!cond) printf("  (code %d after %.1f s)", rep->code, rep->end_ms / 1000.0);
    putchar('\n');
}
static void put(const char *p, const char *text) {
    char b[400];
    FILE *f = fopen(map(p, b, sizeof b), "w");
    if (f) { fputs(text, f); fclose(f); }
}
static int is(const char *p, const char *text) { /* text NULL: no such file */
    char b[400], got[64] = "";
    FILE *f = fopen(map(p, b, sizeof b), "r");
    if (!f) return text == NULL;
    if (!fgets(got, sizeof got, f)) got[0] = 0;
    fclose(f);
    got[strcspn(got, "\n")] = 0;
    return text && !strcmp(got, text);
}
static void add(long at, int type, int code, int value) {
    ev_list[ev_n].at = at; ev_list[ev_n].type = type;
    ev_list[ev_n].code = code; ev_list[ev_n++].value = value;
}
static void key(long at, int code) { add(at, EV_KEY, code, 1); add(at + 50, EV_KEY, code, 0); }
static void tap(long at, int y) {
    add(at, EV_ABS, ABS_MT_POSITION_X, 200);
    add(at, EV_ABS, ABS_MT_POSITION_Y, y);
    add(at, EV_KEY, BTN_TOUCH, 1);
    add(at + 50, EV_KEY, BTN_TOUCH, 0);
}
enum { SLOT_A, SLOT_B, SONY, LOG, UMS, OFF };
static int item(int i) { return 100 + i * 64 + 20; }
static int row(int r) { return ums_row_y(r) + 20; }

static void start(void) { /* a fresh player with slot A, last used: a */
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'/* && mkdir -p '%s/tmp' '%s/contents/musicOS' '%s/opt3/musicOS'",
             root, root, root, root);
    if (system(cmd) != 0) exit(2);
    put("/contents/musicOS/boot.default", "a\n");
    put("/opt3/musicOS/rootfs-a.ext4", "x");
    put("/tmp/marker.ok", "");
    ev_n = ev_next = 0;
    noise_ms = noise_from_ms = 0;
    no_devices = ums_start_fails = ums_start_sticks = ums_stop_fails = 0;
    noise_type = EV_KEY;
    look = 0;
    busy_until = 0;
    ums_stop_ms = 700;
    cap_ms = 500000;
}
static void run(void) {
    memset(rep, 0, sizeof *rep);
    fflush(stdout);
    pid_t c = fork();
    if (c == 0) {
        noise_next = noise_from_ms;
        finish(bootui_main());
    }
    int st = 0;
    if (c < 0 || waitpid(c, &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) rep->code = 98;
}
static int ended(const char *choice, long from_s, long to_s) {
    return rep->code == 0 && is("/tmp/boot.choice", choice) &&
           rep->end_ms >= from_s * 1000 && rep->end_ms <= to_s * 1000;
}

/* How many lines of a file contain this, -1: no such file. */
static int lines(const char *p, const char *text) {
    char b[400], l[300];
    int n = 0;
    FILE *f = fopen(map(p, b, sizeof b), "r");
    if (!f) return -1;
    while (fgets(l, sizeof l, f)) n += strstr(l, text) != NULL;
    fclose(f);
    return n;
}

#ifdef MUSICOS_DEVICE_A55
static void to_active_ums(void) {
    tap(2000, item(UMS));
    tap(3000, row(UMS_ROW_INTERNAL));
    tap(4000, row(UMS_ROW_ACTION));
}
/* The whole eMMC holds Sony's system and p8: no way may lead a computer to it. */
static void no_whole_emmc(void) {
    int emmc = 0, internal = 0, sd = 0;
    start(); look = 1; to_active_ums(); tap(6000, row(UMS_ROW_ACTION)); run();
    check(rep->ums_stops == 1 && rep->sd_shown > 0, "UMS page: text on the screen can be read");
    check(rep->ums_stops == 1 && rep->emmc_shown == 0, "UMS page: whole eMMC is not on the screen");

    /* One tap at every height, alone and after another choice, then start. */
    for (int first = 0; first < 2; first++)
        for (int y = 0; y < H; y += 8) {
            start(); cap_ms = 8000; tap(2000, item(UMS));
            if (first) tap(3000, row(UMS_ROW_SD));
            tap(4000, y); tap(5000, row(UMS_ROW_ACTION)); run();
            internal += rep->lun[0]; emmc += rep->lun[1]; sd += rep->lun[2];
        }
    check(internal > 0 && sd > 0 && emmc == 0, "UMS page: no touch selects the whole eMMC");

    /* Every entry the keys reach, going down and going up. */
    emmc = internal = sd = 0;
    for (int up = 0; up < 2; up++)
        for (int n = 0; n < 12; n++) {
            start(); cap_ms = 20000; tap(1000, item(UMS));
            for (int i = 0; i < n; i++) key(2000 + i * 200, up ? KEY_VOLUMEUP : KEY_VOLUMEDOWN);
            key(6000, KEY_PLAY); tap(7000, row(UMS_ROW_ACTION)); run();
            internal += rep->lun[0]; emmc += rep->lun[1]; sd += rep->lun[2];
        }
    check(internal > 0 && sd > 0 && emmc == 0, "UMS page: no key selects the whole eMMC");
}
static void cases(void) {
    check(strstr(PANEL_MODEL, "NW-A55") != NULL, "model name is NW-A55");

    start(); run();
    check(ended("sony", 10, 12), "silence: Sony after 10 s");
    check(is("/contents/musicOS/boot.default", "a"), "silence: boot.default unchanged");
    check(rep->marker_at_end && !strcmp(rep->flag_at_end, "-"), "silence: marker and UMS flag left alone");
    check(!rep->early_alive, "no sign of life before the first frame");
    check(rep->frames > 0 && rep->alive_gap_ms > 0 && rep->alive_gap_ms <= 1000, "sign of life with every frame");
    check(!rep->early_stage && is("/tmp/stage.now", "menu: first frame"), "log: first frame, once it was shown");
    check(lines("/tmp/stage.log", " menu: first frame\n") == 1, "log: first frame noted once");
    check(lines("/tmp/bootui.log", "frame 0 ") == 1 && lines("/contents/musicOS/bootui.log", "") < 0,
          "log: messages only in /tmp");

    start(); key(1000, KEY_PLAY); run();
    check(ended("sony", 1, 3), "Sony is selected at first");

    start(); put("/contents/musicOS/boot.once", "a\n"); put("/contents/musicOS/boot.slot", "a\n"); run();
    check(ended("sony", 10, 12), "silence: Sony, whatever boot.once and boot.slot say");

    start(); key(8000, KEY_VOLUMEUP); run();
    check(ended("sony", 18, 20), "a key at 8 s: Sony after 18 s, whatever is selected");
    check(is("/contents/musicOS/boot.default", "a"), "a key at 8 s: boot.default unchanged");

    start(); tap(8000, 5); run();
    check(ended("sony", 18, 20), "a touch at 8 s: Sony after 18 s");

    start(); noise_ms = 200; run();
    check(ended("sony", 58, 62), "touches without end: Sony after 60 s");
    check(is("/contents/musicOS/boot.default", "a"), "touches without end: boot.default unchanged");

    start(); noise_ms = 200; noise_type = EV_ABS; run();
    check(ended("sony", 10, 12), "positions without a touch are silence");

    start(); for (int i = 1; i < 50; i++) key(i * 2000, KEY_VOLUMEDOWN);
    run();
    check(ended("sony", 58, 62), "keys without end: Sony after 60 s");

    start(); no_devices = 1; run();
    check(ended("sony", 10, 12), "no touch screen, no keys: Sony after 10 s");

    start(); tap(2000, item(LOG)); run();
    check(ended("sony", 12, 14), "boot log: Sony after 10 s of silence");

    start(); tap(2000, item(SLOT_B)); run();
    check(ended("sony", 12, 14), "missing image chosen: Sony after 10 s of silence");

    start(); tap(5000, item(SLOT_A)); run();
    check(ended("a", 5, 7), "musicOS can be chosen");

    start(); tap(5000, item(SONY)); run();
    check(ended("sony", 5, 7), "Sony can be chosen");

    start(); tap(5000, item(OFF)); run();
    check(ended("shutdown", 5, 7), "Shutdown can be chosen");

    start(); tap(2000, item(UMS)); run();
    check(ended("sony", 12, 14), "UMS page, not started: Sony after 10 s of silence");

    start(); ums_start_fails = 1; to_active_ums(); run();
    check(rep->ums_starts == 1 && ended("sony", 14, 16), "UMS fails to start: Sony after 10 s of silence");
    check(rep->ums_starts == 1 && !strcmp(rep->flag_at_end, "-"), "UMS fails to start: no longer reported as on");

    /* /init ends this after 120 s of "stopping", never sooner by mounting. */
    start(); ums_start_sticks = 1; to_active_ums(); cap_ms = 200000; run();
    check(rep->ums_starts == 1 && rep->code == STILL_RUNNING && !strcmp(rep->flag_at_end, "stopping"),
          "UMS fails to start and stays on: reported as stopping");
    start(); ums_start_sticks = 1; to_active_ums(); tap(20000, row(UMS_ROW_ACTION)); run();
    check(rep->ums_starts == 1 && rep->ums_stops == 1 && ended("sony", 30, 33) && !strcmp(rep->flag_at_end, "-"),
          "UMS fails to start and stays on: the button stops it");

    start(); to_active_ums(); cap_ms = 400000; run();
    check(rep->ums_starts == 1 && rep->code == STILL_RUNNING, "UMS on: no limit");
    check(rep->ums_starts == 1 && !rep->marker_during_start, "UMS: marker no longer confirmed before it starts");
    check(!strcmp(rep->flag_during_start, "on") && !strcmp(rep->flag_at_end, "on"),
          "UMS: reported as on from before the start");

    start(); to_active_ums(); tap(200000, row(UMS_ROW_ACTION)); run();
    check(rep->ums_stops == 1 && ended("sony", 210, 213), "UMS stopped: Sony after 10 s of silence");
    check(!strcmp(rep->flag_during_stop, "stopping") && !strcmp(rep->flag_at_end, "-"),
          "UMS: reported as stopping until it has stopped");

    start(); to_active_ums(); tap(200000, row(UMS_ROW_ACTION));
    noise_from_ms = 201000; noise_ms = 200; run();
    check(rep->ums_stops == 1 && ended("sony", 258, 264), "UMS stopped: the 60 s start again");

    /* /init confirms the marker on /contents at this moment. */
    start(); put("/tmp/init.contents", "busy\n"); busy_until = 9000; to_active_ums(); cap_ms = 30000; run();
    check(rep->ums_starts == 1 && !rep->busy_during_start && rep->ums_start_at >= 9000 && rep->ums_start_at < 10000,
          "UMS: waits until init has let go of /contents");

    start(); put("/tmp/init.contents", "busy\n"); to_active_ums(); run();
    check(rep->ums_starts == 0 && rep->marker_at_end && !strcmp(rep->flag_at_end, "-"),
          "UMS: refused if init does not let go, marker stays confirmed");
    check(ended("sony", 25, 28), "UMS refused: after 12 s, then Sony after 10 s of silence");

    /* /contents does not come back: /init ends this after 120 s of "stopping". */
    start(); ums_stop_fails = 9; to_active_ums(); tap(20000, row(UMS_ROW_ACTION)); cap_ms = 200000; run();
    check(rep->ums_stops == 1 && rep->code == STILL_RUNNING && !strcmp(rep->flag_at_end, "stopping"),
          "UMS cannot be stopped: still reported as stopping");

    start(); ums_stop_fails = 1; to_active_ums(); tap(20000, row(UMS_ROW_ACTION)); tap(40000, row(UMS_ROW_ACTION)); run();
    check(rep->ums_stops == 2 && ended("sony", 50, 53) && !strcmp(rep->flag_at_end, "-"),
          "UMS stopped at the second attempt: Sony after 10 s of silence");

    no_whole_emmc();
}
#else
static void cases(void) {
#if MUSICOS_PANEL_H == 854
    check(!strcmp(PANEL_MODEL, "NW-WM1A / MT8590"), "model name is NW-WM1A");
#else
    check(!strcmp(PANEL_MODEL, "NW-ZX300A / MT8590"), "model name is NW-ZX300A");
#endif
    start(); run();
    check(ended("a", 10, 12), "silence: remembered musicOS after 10 s");
    check(is("/tmp/bootui.alive", NULL), "no sign of life file");
    check(is("/tmp/stage.now", NULL) && lines("/contents/musicOS/bootui.log", "frame 0 ") == 1, "log where it always was");

    start(); put("/contents/musicOS/boot.default", "sony\n"); run();
    check(ended("sony", 10, 12), "silence: remembered Sony after 10 s");

    start(); key(1000, KEY_PLAY); run();
    check(ended("a", 1, 3), "the remembered entry is selected at first");

    start(); key(8000, KEY_VOLUMEUP); run();
    check(rep->code == STILL_RUNNING, "a key: the menu waits for ever");

    start(); noise_ms = 200; run();
    check(ended("a", 10, 12), "touches beside the entries do not count");

    start(); no_devices = 1; run();
    check(ended("a", 10, 12), "no touch screen, no keys: remembered musicOS");

    start(); tap(2000, item(LOG)); run();
    check(rep->code == STILL_RUNNING, "boot log: waits for ever");

    start(); tap(5000, item(SONY)); run();
    check(ended("sony", 5, 7), "Sony can be chosen");
    check(is("/contents/musicOS/boot.default", "sony"), "Sony chosen: remembered");

    start(); tap(5000, item(OFF)); run();
    check(ended("shutdown", 5, 7), "Shutdown can be chosen");

    start(); tap(2000, item(UMS)); tap(3000, row(UMS_ROW_INTERNAL)); tap(4000, row(UMS_ROW_ACTION)); run();
    check(rep->ums_starts == 1 && rep->code == STILL_RUNNING, "UMS on: no limit");
    check(rep->marker_during_start && !strcmp(rep->flag_during_start, "-") && !strcmp(rep->flag_at_end, "-"),
          "UMS: no new files");

    start(); look = 1; tap(2000, item(UMS)); tap(3000, row(UMS_ROW_EMMC)); tap(4000, row(UMS_ROW_ACTION));
    cap_ms = 6000; run();
    check(rep->emmc_shown > 0 && rep->sd_shown > 0, "UMS page: whole eMMC is on the screen");
    check(rep->ums_starts == 1 && !rep->lun[0] && rep->lun[1] == 1 && !rep->lun[2], "UMS page: whole eMMC can be chosen");
}
#endif

int main(void) {
    snprintf(root, sizeof root, "/tmp/timeout_test.XXXXXX");
    rep = mmap(NULL, sizeof *rep, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (rep == MAP_FAILED || !mkdtemp(root)) { perror("setup"); return 2; }
    unsetenv("BOOTUI_TIMEOUT");
    cases();
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) perror("cleanup");
    printf("timeout_test %s: %d passed, %d failed", PANEL_MODEL, passes, failures);
    putchar('\n');
    return failures != 0;
}
