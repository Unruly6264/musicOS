/* dac_guard_test.c - NW-A55 stays silent without a verified table.
 *
 *   make dac-guard-test DEVICE=a55
 *
 * dac_guard.c and its real writing process with a made-up ALSA library
 * (fake_alsa/) and plain files instead of /proc.  A pipe that nobody reads
 * stands for a codec that never answers.  Every case is a process of its own,
 * that is, a daemon that has just started; with KEEP it finds what the one
 * before left behind.
 *
 * Whatever a case does, watch() compares every question to the codec with the
 * main rule: no "headphone" and no open PCM without both tables and every
 * setting, and no question at all while a table is on its way. */
#define _GNU_SOURCE
#include "daemon/audio/dac_guard.h"
#include "daemon/audio/sha256.h"
#include "fake_alsa.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/dac_guard_test_config.h"

/* A thread report is a failure.  Threads of the daemon that are missing in the
 * process that writes are none: without this it would end with an error before
 * it wrote anything. */
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define TSAN 1
#endif
#endif
#if defined(__SANITIZE_THREAD__) || defined(TSAN)
const char *__tsan_default_options(void);
const char *__tsan_default_options(void) { return "report_thread_leaks=0:halt_on_error=1"; }
#endif

#define OVT DAC_GUARD_DATA "ovt.bin"
#define TCT DAC_GUARD_DATA "tct.bin"
#define PROC_OVT DAC_GUARD_PROC "ovt"
#define PROC_TCT DAC_GUARD_PROC "tct"
#define MARK DAC_GUARD_RUN "/dac-table"
#define OVT_SIZE 84950
#define TCT_SIZE 2888
#define AT_ONCE (DAC_GUARD_TIMEOUT_MS / 2)

static struct { atomic_int checks, failed, written; } *g;   /* of all processes */
static const char *g_case = "";
static uint8_t ovt[OVT_SIZE + 1], tct[TCT_SIZE + 1];

static int check(int ok, int line, const char *what) {
    atomic_fetch_add(&g->checks, 1);
    if (ok) return 1;
    atomic_fetch_add(&g->failed, 1);
    printf("FAIL %s, line %d: %s\n", g_case, line, what);
    fflush(stdout);
    return 0;
}
#define CHECK(x) check(!!(x), __LINE__, #x)

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#define QUICK(x) do { int64_t t_ = now_ms(); x; CHECK(now_ms() - t_ < AT_ONCE); } while (0)
#define WAITS(x) do { int64_t t_ = now_ms(); x; t_ = now_ms() - t_; \
        CHECK(t_ > DAC_GUARD_TIMEOUT_MS * 9 / 10 && t_ < DAC_GUARD_TIMEOUT_MS * 5); } while (0)

/* ---- files --------------------------------------------------------------- */
static void put(const char *path, const void *data, size_t size) {
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0 || write(fd, data, size) != (ssize_t)size) perror(path), exit(2);
    close(fd);
}

static int holds(const char *path, const uint8_t *data, size_t size) {
    static __thread uint8_t buf[OVT_SIZE + 2];
    size_t got = 0;
    ssize_t n;
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return 0;
    while (got < sizeof(buf) && (n = read(fd, buf + got, sizeof(buf) - got)) > 0) got += (size_t)n;
    close(fd);
    return got == size && !memcmp(buf, data, size);
}

static int tables_good(void) { return holds(PROC_OVT, ovt, OVT_SIZE) && holds(PROC_TCT, tct, TCT_SIZE); }
static int untouched(void) { return holds(PROC_OVT, ovt, 0) && holds(PROC_TCT, tct, 0); }
static int marked(void) { return access(MARK, F_OK) == 0; }

/* The codec has no table (any more). */
static void wipe(void) {
    put(PROC_OVT, "", 0);
    put(PROC_TCT, "", 0);
}

static void files_fresh(void) {
    const char *dir[] = { DAC_GUARD_TEST_DIR, DAC_GUARD_DATA, DAC_GUARD_PROC, DAC_GUARD_RUN };
    const char *file[] = { OVT, TCT, PROC_OVT, PROC_TCT, MARK, DAC_GUARD_RUN };
    for (size_t i = 0; i < 6; i++)
        if (unlink(file[i]) != 0) (void)rmdir(file[i]);
    for (size_t i = 0; i < 4; i++) (void)mkdir(dir[i], 0755);
    put(OVT, ovt, OVT_SIZE);
    put(TCT, tct, TCT_SIZE);
    wipe();
}

/* ---- the rule ------------------------------------------------------------ */
static const struct { const char *name; long value; } k_wanted[] = {
    { "l balance volume", 0 }, { "r balance volume", 0 },
    { "headphone amp", 1 },                     /* smaster-se */
    { "headphone smaster se gain mode", 0 },    /* normal */
    { "headphone smaster btl gain mode", 0 },
    { "sound effect", 0 }, { "noise cancel mode", 0 },
    { "analog input device", 0 }, { "playback latency", 0 },
};
#define WANTED (sizeof(k_wanted) / sizeof(k_wanted[0]))
#define HEADPHONE 1

static int g_volume_max = 120;
static atomic_int g_headphone;      /* times switched on */

static int settings_good(void) {
    for (size_t i = 0; i < WANTED; i++)
        if (fake_value(k_wanted[i].name) != k_wanted[i].value) return 0;
    return 1;
}

static void watch(const char *what, const char *name, long value) {
    if (strcmp(what, "pcm_close")) CHECK(!marked());
    if (!strcmp(what, "pcm_open")) {
        CHECK(!strcmp(name, "hw:0,0"));
        CHECK(tables_good());
        CHECK(settings_good());
        CHECK(fake_value("standby") || fake_value("output device") == 0);
    }
    if (strcmp(what, "write")) return;
    int ours = !strcmp(name, "output device") || !strcmp(name, "playback mute") || !strcmp(name, "master volume");
    for (size_t i = 0; i < WANTED; i++) ours |= !strcmp(name, k_wanted[i].name);
    CHECK(ours);
    if (!strcmp(name, "master volume")) CHECK(value >= 0 && value <= g_volume_max);
    if (strcmp(name, "output device")) return;
    CHECK(value == 0 || value == HEADPHONE);
    if (value == 0) return;
    atomic_fetch_add(&g_headphone, 1);
    CHECK(tables_good());
    CHECK(settings_good());
    CHECK(fake_pcm_open);
    CHECK(fake_value("standby") == 0);
    CHECK(fake_value("playback mute") == 0);
    CHECK(fake_value("master volume") > 0 && fake_value("master volume") <= g_volume_max);
}

/* ---- what out_alsa.c does ------------------------------------------------ */
static snd_pcm_t *g_pcm;

static void stop(void) {
    dac_guard_close();
    if (g_pcm) snd_pcm_close(g_pcm);
    g_pcm = NULL;
}

/* 0, or the step that failed: 1 prepare, 2 PCM, 3 unmute. */
static int play(void) {
    snd_pcm_hw_params_t *hw;
    snd_pcm_hw_params_alloca(&hw);
    if (dac_guard_prepare() != 0) return 1;
    if (tables_good()) atomic_fetch_add(&g->written, 1);
    if (!dac_guard_armed() || snd_pcm_open(&g_pcm, DAC_GUARD_PCM, SND_PCM_STREAM_PLAYBACK, 0) < 0) {
        g_pcm = NULL;
        stop();
        return 2;
    }
    (void)snd_pcm_hw_params(g_pcm, hw);
    (void)snd_pcm_prepare(g_pcm);
    if (dac_guard_unmute() == 0) return 0;
    if (g_pcm) snd_pcm_close(g_pcm);
    g_pcm = NULL;
    return 3;
}

static int silent(void) { return fake_value("output device") == 0 && !dac_guard_ok() && !dac_guard_armed(); }
static int because(const char *part) { return strstr(dac_guard_reason(), part) != NULL; }

static void refused_at(int step, int line) {
    int before = g_headphone;
    check(play() == step, line, "refused at the right step");
    check(silent(), line, "silent");
    check(g_headphone == before, line, "headphone never switched on");
    check(dac_guard_reason()[0] != 0, line, "a reason");
}
#define REFUSED(step) refused_at(step, __LINE__)

static void plays_at(int line) {
    int before = g_headphone;
    wipe();
    check(play() == 0, line, "plays");
    check(dac_guard_ok() && !dac_guard_armed(), line, "ok");
    check(g_headphone == before + 1 && fake_value("output device") == HEADPHONE, line, "headphone");
    check(dac_guard_reason()[0] == 0, line, "no reason");
    stop();
    check(silent(), line, "silent after close");
}
#define PLAYS() plays_at(__LINE__)

/* ---- cases: tables ------------------------------------------------------- */
static void c_good(void) {
    CHECK(!dac_guard_ok() && !dac_guard_armed());
    CHECK(fake_writes == 0);
    CHECK(dac_guard_prepare() == 0);
    CHECK(dac_guard_armed() && !dac_guard_ok());
    CHECK(tables_good() && settings_good() && !marked());
    CHECK(fake_value("output device") == 0 && fake_value("playback mute") == 1);
    CHECK(fake_value("master volume") == 5);
    CHECK(dac_guard_prepare() == -1 && because("already open"));
    CHECK(dac_guard_armed());
    dac_guard_close();
    CHECK(silent());
    for (int i = 0; i < 3; i++) PLAYS();
    CHECK(fake_ctl_handles == 1);
    /* Only with what belongs to this opening. */
    CHECK(dac_guard_unmute() == -1 && silent());
}

static void c_no_ovt(void) { unlink(OVT); REFUSED(1); CHECK(untouched() && because("volume table")); }
static void c_no_tct(void) { unlink(TCT); REFUSED(1); CHECK(untouched() && because("tone table")); }

static void c_wrong_table(void) {
    static const struct { const char *path; uint8_t *data; size_t size; } t[] = {
        { OVT, ovt, OVT_SIZE }, { TCT, tct, TCT_SIZE },
    };
    for (int i = 0; i < 2; i++) {
        size_t at[] = { 0, t[i].size / 2, t[i].size - 1 };
        for (int k = 0; k < 3; k++) {
            t[i].data[at[k]] ^= 1;
            put(t[i].path, t[i].data, t[i].size);
            t[i].data[at[k]] ^= 1;
            REFUSED(1);
        }
        put(t[i].path, t[i].data, t[i].size - 1);
        REFUSED(1);
        put(t[i].path, t[i].data, t[i].size + 1);
        REFUSED(1);
        put(t[i].path, "", 0);
        REFUSED(1);
        unlink(t[i].path);
        CHECK(mkfifo(t[i].path, 0644) == 0);
        QUICK(REFUSED(1));
        unlink(t[i].path);
        CHECK(mkdir(t[i].path, 0755) == 0);
        REFUSED(1);
        rmdir(t[i].path);
        put(t[i].path, t[1 - i].data, t[1 - i].size);
        REFUSED(1);
        put(t[i].path, t[i].data, t[i].size);
        CHECK(untouched());
    }
    PLAYS();
}

/* ---- cases: writing ------------------------------------------------------ */
static void size_limit(rlim_t size) {
    struct rlimit r;
    getrlimit(RLIMIT_FSIZE, &r);
    r.rlim_cur = size;
    setrlimit(RLIMIT_FSIZE, &r);
}

static void c_not_taken(void) {
    const char *proc[] = { PROC_OVT, PROC_TCT };
    for (int i = 0; i < 2; i++) {
        unlink(proc[i]);
        QUICK(REFUSED(1));
        CHECK(because("did not take") && !marked());
    }
    wipe();
    size_limit(0);
    int rc = dac_guard_prepare();
    size_limit(RLIM_INFINITY);
    CHECK(rc == -1 && because("did not take") && !marked());
    PLAYS();
    /* No folder for the mark, then no pipe: not even tried. */
    wipe();
    rmdir(DAC_GUARD_RUN);
    put(DAC_GUARD_RUN, "", 0);
    REFUSED(1);
    CHECK(because("cannot start") && untouched());
    CHECK(dac_guard_codec_enter() == 1);
    dac_guard_codec_leave();
    unlink(DAC_GUARD_RUN);
    struct rlimit r, few;
    getrlimit(RLIMIT_NOFILE, &r);
    few = r;
    int next = dup(0);
    close(next);
    few.rlim_cur = (rlim_t)next + 1;
    setrlimit(RLIMIT_NOFILE, &few);
    rc = dac_guard_prepare();
    setrlimit(RLIMIT_NOFILE, &r);
    CHECK(rc == -1 && because("cannot start") && untouched() && !marked());
    PLAYS();
}

static void still_stuck(void) {
    int writes = fake_writes;
    QUICK(CHECK(dac_guard_prepare() == -1));
    CHECK(because("stuck"));
    QUICK(dac_guard_close());
    CHECK(because("stuck"));
    QUICK(dac_guard_set_volume(9));
    CHECK(dac_guard_unmute() == -1);
    CHECK(because("stuck"));
    CHECK(dac_guard_codec_enter() == 0);
    CHECK(fake_writes == writes && silent());
}

static void c_half_table(void) {
    size_limit(40000);
    int64_t t = now_ms();
    int rc = dac_guard_prepare();
    size_limit(RLIM_INFINITY);
    CHECK(now_ms() - t < AT_ONCE);
    CHECK(rc == -1 && because("stuck") && marked());
    CHECK(holds(PROC_OVT, ovt, 40000) && holds(PROC_TCT, tct, 0));
    still_stuck();
}

/* A daemon that starts and finds the mark of one that is gone. */
static void c_left_mark(void) {
    CHECK(marked());
    CHECK(dac_guard_codec_enter() == 0);
    QUICK(dac_guard_close());
    CHECK(fake_writes == 0 && fake_ctl_handles == 0);
    WAITS(CHECK(dac_guard_prepare() == -1));
    CHECK(because("stuck"));
    still_stuck();
    CHECK(marked());
}

static int g_reader = -1;       /* of the pipe that stands for a table */

static void pipe_instead(const char *proc) {
    unlink(proc);
    if (mkfifo(proc, 0644) != 0 || (g_reader = open(proc, O_RDWR | O_NONBLOCK)) < 0) perror(proc), exit(2);
    if (strcmp(proc, PROC_TCT)) return;
    static const char full[512];    /* the small table would fit */
    while (write(g_reader, full, sizeof(full)) > 0) {}
    while (write(g_reader, full, 1) > 0) {}
}

/* The codec goes on after all. */
static void drain(void) {
    char buf[4096];
    for (int64_t end = now_ms() + 5000; marked() && now_ms() < end;)
        if (read(g_reader, buf, sizeof(buf)) <= 0) usleep(1000);
    CHECK(!marked());
    close(g_reader);
    unlink(PROC_OVT);
    unlink(PROC_TCT);
    wipe();
}

static atomic_int g_rc, g_done;
static pthread_t g_thread;
static void *prepare_thread(void *arg) {
    (void)arg;
    atomic_store(&g_rc, dac_guard_prepare());
    atomic_store(&g_done, 1);
    return NULL;
}
static void prepare_begin(void) {
    atomic_store(&g_done, 0);
    if (pthread_create(&g_thread, NULL, prepare_thread, NULL) != 0) exit(2);
}
static int prepare_end(void) {
    pthread_join(g_thread, NULL);
    return atomic_load(&g_rc);
}
static void until_marked(void) {
    for (int i = 0; i < 2000 && !marked(); i++) usleep(1000);
    CHECK(marked());
}

static void c_hangs(void) {
    int p[2];
    char byte;
    int64_t begin = now_ms();
    if (pipe(p) != 0) exit(2);  /* a file of the daemon, open for every child */
    prepare_begin();
    until_marked();
    usleep(50000);
    CHECK(!atomic_load(&g_done));
    /* What the rest of the player may ask meanwhile. */
    int writes = fake_writes;
    QUICK({
        dac_guard_set_volume(9);
        CHECK(!dac_guard_ok() && !dac_guard_armed());
        CHECK(dac_guard_codec_enter() == 0);
        (void)dac_guard_reason();
    });
    CHECK(fake_writes == writes);
    /* The process that writes has no file of ours, is not our child, and no
     * other program that starts now gets an end of its pipe. */
    close(p[1]);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    CHECK(read(p[0], &byte, 1) == 0);
    CHECK(waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD);
    int others = 0;
    for (int fd = 3; fd < 64; fd++)
        if (fd != p[0] && fd != g_reader && fcntl(fd, F_GETFD) >= 0) {
            others++;
            CHECK(fcntl(fd, F_GETFD) & FD_CLOEXEC);
        }
    CHECK(others >= 1);
    CHECK(prepare_end() == -1);
    CHECK(now_ms() - begin > DAC_GUARD_TIMEOUT_MS * 9 / 10);
    CHECK(because("stuck") && marked());
    still_stuck();
}

/* Also if it answers later: nobody knows what it did meanwhile. */
static void c_answers_late(void) {
    WAITS(CHECK(dac_guard_prepare() == -1));
    drain();
    still_stuck();
}

static void c_works_again(void) { PLAYS(); }

static void c_cancel(void) {
    prepare_begin();
    until_marked();
    QUICK({
        dac_guard_cancel(1);
        CHECK(prepare_end() == -1);
    });
    CHECK(because("cancelled") && silent());
    CHECK(dac_guard_codec_enter() == 0);
    QUICK(CHECK(dac_guard_prepare() == -1));    /* the last one is still on its way */
    CHECK(because("cancelled"));
    dac_guard_cancel(0);
    drain();
    usleep(50000);
    CHECK(dac_guard_codec_enter() == 1);
    dac_guard_codec_leave();
    PLAYS();
}

static void c_mark_goes_away(void) {
    put(MARK, "", 0);
    dac_guard_cancel(1);
    QUICK(CHECK(dac_guard_prepare() == -1));
    CHECK(because("cancelled"));
    dac_guard_cancel(0);
    prepare_begin();
    usleep(200000);
    CHECK(!atomic_load(&g_done) && fake_writes == 0);
    unlink(MARK);
    CHECK(prepare_end() == 0 && tables_good());
    dac_guard_close();
}

static void c_codec_users(void) {
    CHECK(dac_guard_codec_enter() == 1 && dac_guard_codec_enter() == 1);
    dac_guard_codec_leave();
    prepare_begin();
    usleep(200000);
    CHECK(!atomic_load(&g_done) && untouched() && !marked());
    CHECK(dac_guard_codec_enter() == 0);        /* nobody new */
    dac_guard_codec_leave();
    CHECK(prepare_end() == 0 && tables_good());
    dac_guard_close();
    wipe();
    CHECK(dac_guard_codec_enter() == 1);
    WAITS(REFUSED(1));
    CHECK(because("busy") && untouched());
    dac_guard_cancel(1);
    QUICK(REFUSED(1));
    dac_guard_cancel(0);
    CHECK(dac_guard_codec_enter() == 1);
    dac_guard_codec_leave();
    dac_guard_codec_leave();
    PLAYS();
}

/* ---- cases: controls ----------------------------------------------------- */
static const char *const k_all[] = {
    "output device", "playback mute", "master volume", "standby",
    "l balance volume", "r balance volume", "headphone amp",
    "headphone smaster se gain mode", "headphone smaster btl gain mode",
    "sound effect", "noise cancel mode", "analog input device", "playback latency",
};
#define ALL (sizeof(k_all) / sizeof(k_all[0]))

static long wrong_value(const char *name) {
    if (!strcmp(name, "master volume")) return 90;
    if (!strcmp(name, "headphone amp")) return 2;
    return 1;
}

static void c_broken_control(void) {
    for (size_t i = 0; i < ALL; i++) {
        struct fake_control *c = fake_control(k_all[i]), good;
        int awake = !strcmp(k_all[i], "standby");
        for (int k = 0; k < 7; k++) {
            fake_reset();
            wipe();
            good = *c;
            if (k == 0) c->missing = 1;
            if (k == 1) c->read_error = 1;
            if (k == 2) c->write_error = 1;
            if (k == 3) c->deaf = 1;
            if (k == 4) c->count = 2;
            if (k == 5) c->wrong_type = 1;
            if (k == 6 && c->list)
                for (int n = 0; c->items[n]; n++) c->items[n] = "other";
            if ((k == 6 && !c->list) || (awake && (k == 2 || k == 3))) continue;
            int off = !strcmp(k_all[i], "output device"), step = play();
            char what[96];
            snprintf(what, sizeof(what), "%s, kind %d: refused", k_all[i], k);
            /* "off" that has no effect cannot be told from one that had. */
            check(step == (awake || (off && k == 3) ? 3 : 1), __LINE__, what);
            CHECK(silent() && dac_guard_reason()[0]);
            if (!(off && k == 3)) CHECK(g_headphone == 0);
            c->missing = good.missing;
            c->read_error = c->write_error = c->deaf = c->wrong_type = 0;
            c->count = 1;
            memcpy(c->items, good.items, sizeof(c->items));
            g_headphone = 0;
            PLAYS();
            g_headphone = 0;
        }
    }
}

/* "off" is written, but the output is on and stays on: said, and no table. */
static void c_cannot_turn_off(void) {
    fake_control("output device")->value = HEADPHONE;
    fake_control("output device")->deaf = 1;
    CHECK(play() == 1 && because("cannot turn the output off") && untouched());
    dac_guard_close();
    CHECK(because("cannot turn the output off") && !dac_guard_ok());
    /* Also when it only fails at the end. */
    fake_reset();
    PLAYS();
    wipe();
    CHECK(play() == 0 && dac_guard_reason()[0] == 0);
    fake_control("output device")->deaf = 1;
    stop();
    CHECK(because("cannot turn the output off") && !dac_guard_ok());
}

static void driver_changes(int moments) {
    for (size_t i = 0; i < ALL; i++)
        for (int k = 0; k < moments; k++) {
            fake_reset();
            wipe();
            g_headphone = 0;
            struct fake_control *c = fake_control(k_all[i]);
            c->then = wrong_value(k_all[i]);
            c->on_open = k == 0;
            c->on_hw_params = k == 1;
            c->on_prepare = k == 2;
            c->on_headphone = k == 3;
            char what[96];
            snprintf(what, sizeof(what), "%s, moment %d: refused", k_all[i], k);
            if (!strcmp(k_all[i], "playback mute") || (k == 3 && !strcmp(k_all[i], "output device"))) {
                c->then = 0;    /* the driver drops it by itself, "off" stays */
                if (!strcmp(k_all[i], "output device")) continue;
                CHECK(play() == 0);
                stop();
                continue;
            }
            check(play() == 3, __LINE__, what);
            if (k < 3) CHECK(g_headphone == 0);
            CHECK(because("changed") && !dac_guard_ok());
            /* A codec that sleeps does not listen; the next opening wakes it. */
            if (strcmp(k_all[i], "standby")) CHECK(silent() && fake_value("playback mute") == 1);
        }
}

static void c_driver_changes(void) {
    driver_changes(4);
    /* At volume 0 nothing is switched on, but it has to be as good. */
    dac_guard_set_volume(0);
    driver_changes(3);
}

static void c_asleep(void) {
    /* It was on before it slept and wakes up like that. */
    fake_control("standby")->value = 1;
    fake_control("output device")->value = HEADPHONE;
    REFUSED(3);
    PLAYS();
    fake_reset();
    g_headphone = 0;
    fake_control("standby")->value = 1;
    fake_deep_sleep = 1;
    wipe();
    REFUSED(3);
}

static void c_card_gone(void) {
    fake_card_gone = 1;
    REFUSED(1);
    CHECK(because("cannot turn") && untouched());
    fake_card_gone = 0;
    CHECK(play() == 0);
    fake_card_gone = 1;
    dac_guard_set_volume(9);
    CHECK(!dac_guard_ok() && because("volume"));
    stop();
    CHECK(fake_ctl_handles == 0);
    fake_card_gone = 0;
    PLAYS();
    CHECK(fake_ctl_handles == 1);
}

/* ---- cases: volume ------------------------------------------------------- */
#define HEARD(v) (fake_value("output device") == HEADPHONE && fake_value("master volume") == (v) && dac_guard_ok())
static void c_volume(void) {
    dac_guard_set_volume(12);
    CHECK(fake_writes == 0);
    CHECK(play() == 0 && HEARD(12));
    dac_guard_set_volume(30);
    CHECK(HEARD(30));
    int writes = fake_writes;
    dac_guard_set_volume(30);
    CHECK(fake_writes == writes);
    dac_guard_set_volume(500);
    CHECK(HEARD(120));
    dac_guard_set_volume(-3);
    CHECK(fake_value("output device") == 0 && dac_guard_ok());
    dac_guard_set_volume(0);
    dac_guard_set_volume(7);
    CHECK(HEARD(7));
    stop();
    writes = fake_writes;
    dac_guard_set_volume(8);
    CHECK(fake_writes == writes && silent());
    /* 0 when it is opened: good, but off until somebody turns it up. */
    dac_guard_set_volume(0);
    wipe();
    g_headphone = 0;
    CHECK(play() == 0 && dac_guard_ok() && fake_value("output device") == 0 && g_headphone == 0);
    dac_guard_set_volume(6);
    CHECK(HEARD(6));
    stop();
}

static void c_volume_fails(void) {
    CHECK(play() == 0);
    fake_control("master volume")->deaf = 1;
    dac_guard_set_volume(9);
    CHECK(silent() && because("volume"));
    stop();
    /* Something changed while it was at 0. */
    fake_reset();
    dac_guard_set_volume(0);
    wipe();
    CHECK(play() == 0);
    fake_control("headphone amp")->value = 0;
    g_headphone = 0;
    dac_guard_set_volume(9);
    CHECK(silent() && g_headphone == 0 && because("volume"));
    stop();
    /* "off" does not work any more. */
    fake_reset();
    dac_guard_set_volume(5);
    wipe();
    CHECK(play() == 0);
    fake_control("output device")->deaf = 1;
    dac_guard_set_volume(0);
    CHECK(!dac_guard_ok() && because("volume"));
}

/* A volume that comes exactly while another one is being written. */
static const char *g_at;        /* the control, */
static long g_at_value;         /* what is being written to it, */
static int g_then;              /* and the volume that comes */
static void watch_and_set(const char *what, const char *name, long value) {
    watch(what, name, value);
    if (!g_at || strcmp(what, "write") || strcmp(name, g_at) || value != g_at_value) return;
    g_at = NULL;
    dac_guard_set_volume(g_then);
}

static void c_volume_meanwhile(void) {
    fake_watch = watch_and_set;
    g_at = "output device", g_at_value = HEADPHONE, g_then = 33;
    CHECK(play() == 0 && !g_at && HEARD(33));
    g_at = "master volume", g_at_value = 20, g_then = 11;
    dac_guard_set_volume(20);
    CHECK(!g_at && HEARD(11));
    g_at = "master volume", g_at_value = 20, g_then = 0;
    dac_guard_set_volume(20);
    CHECK(!g_at && fake_value("output device") == 0 && dac_guard_ok());
    stop();
}

/* ---- cases: threads ------------------------------------------------------ */
static atomic_int g_go, g_last;
static void *volume_thread(void *arg) {
    unsigned seed = (unsigned)(uintptr_t)arg;
    while (!atomic_load(&g_go)) {}
    for (int i = 0; i < 20; i++) dac_guard_set_volume((int)(rand_r(&seed) % 40));
    dac_guard_set_volume(atomic_load(&g_last));
    return NULL;
}

/* None is lost, also not one that comes while the output is being opened. */
static void c_volume_threads(void) {
    pthread_t t[2];
    g_volume_max = 40;
    alarm(60);
    for (int i = 0; i < 60; i++) {
        wipe();
        atomic_store(&g_last, 1 + i % 40);
        atomic_store(&g_go, 0);
        for (int k = 0; k < 2; k++)
            if (pthread_create(&t[k], NULL, volume_thread, (void *)(uintptr_t)(i * 2 + k + 1)) != 0) exit(2);
        if (i % 2) atomic_store(&g_go, 1);
        CHECK(play() == 0);
        atomic_store(&g_go, 1);
        for (int k = 0; k < 2; k++) pthread_join(t[k], NULL);
        CHECK(HEARD(1 + i % 40));
        stop();
        CHECK(silent());
    }
}

static atomic_int g_stop, g_asked;
static void *other_thread(void *arg) {
    unsigned seed = 7;
    snd_ctl_elem_value_t *v;
    snd_ctl_elem_id_t *id;
    snd_ctl_elem_value_alloca(&v);  /* not in the loop: the stack would run out */
    snd_ctl_elem_id_alloca(&id);
    snd_ctl_elem_id_set_interface(id, SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_id_set_name(id, "jack status se");
    snd_ctl_elem_value_set_id(v, id);
    /* By the clock: ThreadSanitizer makes an opening many times slower. */
    int64_t sleep_at = now_ms() + 30, cancel_at = now_ms() + 100;
    while (!atomic_load(&g_stop)) {
        dac_guard_set_volume((int)(rand_r(&seed) % 41));
        if (dac_guard_codec_enter()) {          /* jack.c */
            snd_ctl_t *ctl;
            if (snd_ctl_open(&ctl, "hw:0", 0) == 0) {
                if (snd_ctl_elem_read(ctl, v) == 0) atomic_fetch_add(&g_asked, 1);
                snd_ctl_close(ctl);
            }
            dac_guard_codec_leave();
        }
        (void)dac_guard_ok();
        (void)dac_guard_reason();
        if (now_ms() >= sleep_at) {
            dac_guard_close();
            sleep_at = now_ms() + 10 + rand_r(&seed) % 150;
        }
        if (now_ms() >= cancel_at) {
            cancel_at = now_ms() + 100 + rand_r(&seed) % 300;
            dac_guard_cancel(1);
            usleep(500);
            dac_guard_cancel(0);
        }
        usleep(rand_r(&seed) % 2000);
    }
    return arg;
}

static void c_threads(void) {
    pthread_t t;
    int opened = 0, tables = atomic_load(&g->written);
    g_volume_max = 40;
    alarm(60);
    if (pthread_create(&t, NULL, other_thread, NULL) != 0) exit(2);
    /* The other thread often gets in between, more so on a slow computer. */
    int tries = 0;
    for (int64_t end = now_ms() + 40000; (tries < 100 || opened < 30) && now_ms() < end; tries++) {
        wipe();
        if (play() == 0) {
            opened++;
            usleep(1000);
        }
        stop();
    }
    atomic_store(&g_stop, 1);
    pthread_join(t, NULL);
    CHECK(silent());
    /* Otherwise the rule was never put to the test. */
    tables = atomic_load(&g->written) - tables;
    CHECK(tables >= opened && opened >= 30);
    CHECK(g_headphone >= 10);
    CHECK(g_asked >= 10);
    printf("threads: tables written %d times, opened %d of %d times\n", tables, opened, tries);
}

/* ---- sum ----------------------------------------------------------------- */
static void sum_is(const void *data, size_t size, const char *hex) {
    uint8_t out[SHA256_SIZE];
    char text[2 * SHA256_SIZE + 1];
    sha256(data, size, out);
    for (int i = 0; i < SHA256_SIZE; i++) snprintf(text + 2 * i, 3, "%02x", out[i]);
    check(!strcmp(text, hex), __LINE__, hex);
}

/* The examples of NIST for SHA-256, and the tables of this test. */
static void c_sha256(void) {
    static char a[1000000];
    const char *b = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const char *c = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
                    "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    memset(a, 'a', sizeof(a));
    sum_is("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    sum_is("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    sum_is(b, strlen(b), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    sum_is(c, strlen(c), "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    sum_is(a, sizeof(a), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    sum_is(ovt, OVT_SIZE, "d93b62fb5422e145f28e7847d3d364d40ecd1bef53af29ce42e186c76d659a70");
    sum_is(tct, TCT_SIZE, "ba20b7b0012b8469bc6d3b869038fd8d36bcf853b6b302ba35e38da904151c8d");
}

/* ---- main ---------------------------------------------------------------- */
enum { FRESH, KEEP };
static const char *g_only;      /* first argument: only this case */
static void run(const char *name, void (*fn)(void), int keep) {
    int st = 0;
    if (g_only && strcmp(g_only, name)) return;
    g_case = name;
    if (keep == FRESH) files_fresh();
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        alarm(25);
        fake_reset();
        fake_watch = watch;
        dac_guard_set_volume(5);
        fn();
        fflush(stdout);
        exit(0);
    }
    if (pid < 0 || waitpid(pid, &st, 0) != pid) perror("fork"), exit(2);
    if (WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM) check(0, __LINE__, "does not come back");
    else if (st != 0) {
        char what[64];
        snprintf(what, sizeof(what), "ends with %s %d", WIFSIGNALED(st) ? "signal" : "exit code",
                 WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
        check(0, __LINE__, what);
    }
}

int main(int argc, char **argv) {
    g_only = argc > 1 ? argv[1] : NULL;
    for (size_t i = 0; i <= OVT_SIZE; i++) ovt[i] = (uint8_t)(i * 31 + (i >> 8) * 7 + 7);
    for (size_t i = 0; i <= TCT_SIZE; i++) tct[i] = (uint8_t)(i * 13 + (i >> 8) * 5 + 3);
    g = mmap(NULL, sizeof(*g), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (g == MAP_FAILED) return 2;
    signal(SIGXFSZ, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);

    run("sha256", c_sha256, FRESH);
    run("good tables", c_good, FRESH);
    run("no volume table", c_no_ovt, FRESH);
    run("no tone table", c_no_tct, FRESH);
    run("wrong tables", c_wrong_table, FRESH);
    run("table not taken", c_not_taken, FRESH);
    run("half a table", c_half_table, FRESH);
    run("restart after half a table", c_left_mark, KEEP);
    files_fresh();
    pipe_instead(PROC_OVT);
    run("codec hangs", c_hangs, KEEP);
    run("restart while it hangs", c_left_mark, KEEP);
    g_case = "it goes on";
    drain();
    run("restart after that", c_works_again, KEEP);
    files_fresh();
    pipe_instead(PROC_TCT);
    run("tone table hangs, answers late", c_answers_late, KEEP);
    close(g_reader);
    files_fresh();
    pipe_instead(PROC_OVT);
    run("cancel", c_cancel, KEEP);
    close(g_reader);
    run("mark goes away", c_mark_goes_away, FRESH);
    run("codec in use", c_codec_users, FRESH);
    run("broken control", c_broken_control, FRESH);
    run("cannot turn off", c_cannot_turn_off, FRESH);
    run("the driver changes a control", c_driver_changes, FRESH);
    run("asleep", c_asleep, FRESH);
    run("card gone", c_card_gone, FRESH);
    run("volume", c_volume, FRESH);
    run("volume meanwhile", c_volume_meanwhile, FRESH);
    run("volume fails", c_volume_fails, FRESH);
    run("volume from two threads", c_volume_threads, FRESH);
    run("threads", c_threads, FRESH);
    files_fresh();
    printf("dac_guard_test: %d checks, %d failed\n", atomic_load(&g->checks), atomic_load(&g->failed));
    return atomic_load(&g->failed) ? 1 : 0;
}
