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
    long alive_gap_ms; /* longest time without a new sign of life */
    int ums_starts, ums_stops;
    int marker_during_start; /* /tmp/marker.ok still there when UMS started */
    int flag_during_start, flag_during_stop, flag_at_end; /* /tmp/bootui.ums */
};
static struct report *rep;

static char root[128];
static long clock_ms, cap_ms, noise_ms, noise_from_ms, alive_at;
static int no_devices, ums_on, ums_start_fails;
static long ums_stop_ms;
static char alive[64];

static struct { long at; int type, code, value; } ev_list[128];
static int ev_n, ev_next, noise_down;
static long noise_next;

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

static void finish(int code) {
    rep->code = code;
    rep->end_ms = clock_ms;
    rep->flag_at_end = exists("/tmp/bootui.ums");
    if (clock_ms - alive_at > rep->alive_gap_ms) rep->alive_gap_ms = clock_ms - alive_at;
    _exit(0);
}
static void advance(long ms) {
    clock_ms += ms;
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
    /* Noise: a finger that keeps tapping where there is no entry. */
    if (n + 2 < max && noise_ms && noise_next <= clock_ms) {
        e[n].type = EV_ABS; e[n].code = ABS_MT_POSITION_X; e[n++].value = 2;
        e[n].type = EV_KEY; e[n].code = BTN_TOUCH; e[n++].value = noise_down = !noise_down;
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
    (void)pixels;
    if (!rep->frames++ && exists("/tmp/bootui.alive")) rep->early_alive = 1;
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
    (void)i; (void)e; (void)s;
    rep->ums_starts++;
    rep->marker_during_start = exists("/tmp/marker.ok");
    rep->flag_during_start = exists("/tmp/bootui.ums");
    if (ums_start_fails) { snprintf(err, n, "test"); return -1; }
    ums_on = 1;
    return 0;
}
int ums_stop(char *err, size_t n) {
    (void)err; (void)n;
    rep->ums_stops++;
    rep->flag_during_stop = exists("/tmp/bootui.ums");
    advance(ums_stop_ms);
    ums_on = 0;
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
static int failures, passes, waiting;
static void check(int cond, const char *what) {
    if (cond) passes++;
    else failures++;
    printf("%s %s", cond ? "PASS" : "FAIL", what);
    if (!cond) printf("  (code %d after %.1f s)", rep->code, rep->end_ms / 1000.0);
    putchar('\n');
}
/* Needs a later step of PLAN-MENU.md.  Runs like any other check; passing
 * before the mark is taken off is an error. */
__attribute__((unused)) static void waits(int step, int cond, const char *what) {
    if (cond) {
        failures++;
        printf("FAIL %s: passes, but is marked as waiting for step %d\n", what, step);
    } else {
        waiting++;
        printf("WAIT%d %s  (code %d after %.1f s)\n", step, what, rep->code, rep->end_ms / 1000.0);
    }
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
    no_devices = ums_start_fails = 0;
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

#ifdef MUSICOS_DEVICE_A55
static void to_active_ums(void) {
    tap(2000, item(UMS));
    tap(3000, row(UMS_ROW_INTERNAL));
    tap(4000, row(UMS_ROW_ACTION));
}
static void cases(void) {
    waits(3, strstr(PANEL_MODEL, "NW-A55") != NULL, "model name is NW-A55");

    start(); run();
    waits(3, ended("sony", 10, 12), "silence: Sony after 10 s");
    check(is("/contents/musicOS/boot.default", "a"), "silence: boot.default unchanged");
    check(!rep->early_alive, "no sign of life before the first frame");
    waits(3, rep->frames > 0 && rep->alive_gap_ms > 0 && rep->alive_gap_ms <= 1000, "sign of life with every frame");

    start(); key(1000, KEY_PLAY); run();
    waits(3, ended("sony", 1, 3), "Sony is selected at first");

    start(); key(8000, KEY_VOLUMEUP); run();
    waits(3, ended("sony", 18, 20), "a key at 8 s: Sony after 18 s, whatever is selected");
    check(is("/contents/musicOS/boot.default", "a"), "a key at 8 s: boot.default unchanged");

    start(); tap(8000, 5); run();
    waits(3, ended("sony", 18, 20), "a touch at 8 s: Sony after 18 s");

    start(); noise_ms = 200; run();
    waits(3, ended("sony", 58, 62), "touches without end: Sony after 60 s");

    start(); for (int i = 1; i < 50; i++) key(i * 2000, KEY_VOLUMEDOWN);
    run();
    waits(3, ended("sony", 58, 62), "keys without end: Sony after 60 s");

    start(); no_devices = 1; run();
    waits(3, ended("sony", 10, 12), "no touch screen, no keys: Sony after 10 s");

    start(); tap(2000, item(LOG)); run();
    waits(3, ended("sony", 12, 14), "boot log: Sony after 10 s of silence");

    start(); tap(2000, item(SLOT_B)); run();
    waits(3, ended("sony", 12, 14), "missing image chosen: Sony after 10 s of silence");

    start(); tap(5000, item(SLOT_A)); run();
    check(ended("a", 5, 7), "musicOS can be chosen");

    start(); tap(5000, item(OFF)); run();
    check(ended("shutdown", 5, 7), "Shutdown can be chosen");

    start(); tap(2000, item(UMS)); run();
    waits(3, ended("sony", 12, 14), "UMS page, not started: Sony after 10 s of silence");

    start(); ums_start_fails = 1; to_active_ums(); run();
    waits(3, rep->ums_starts == 1 && ended("sony", 14, 16), "UMS fails to start: Sony after 10 s of silence");
    check(rep->ums_starts == 1 && !rep->flag_at_end, "UMS fails to start: no longer reported as on");

    start(); to_active_ums(); cap_ms = 400000; run();
    check(rep->ums_starts == 1 && rep->code == STILL_RUNNING, "UMS on: no limit");
    waits(3, rep->ums_starts == 1 && !rep->marker_during_start, "UMS: marker no longer confirmed before it starts");
    waits(3, rep->flag_during_start && rep->flag_at_end, "UMS: reported from before the start");

    start(); to_active_ums(); tap(200000, row(UMS_ROW_ACTION)); run();
    waits(3, rep->ums_stops == 1 && ended("sony", 210, 213), "UMS stopped: Sony after 10 s of silence");
    waits(3, rep->flag_during_stop && !rep->flag_at_end, "UMS: reported until it has stopped");

    start(); to_active_ums(); tap(200000, row(UMS_ROW_ACTION));
    noise_from_ms = 201000; noise_ms = 200; run();
    waits(3, rep->ums_stops == 1 && ended("sony", 258, 264), "UMS stopped: the 60 s start again");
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
    check(rep->marker_during_start && !rep->flag_during_start && !rep->flag_at_end, "UMS: no new files");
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
    if (waiting) printf(", %d waiting for step 3", waiting);
    putchar('\n');
    return failures != 0;
}
