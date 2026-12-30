/* dac_rule.h - the main rule of NW-A55 for every test with the made-up codec.
 *
 * Included by one .c file of a test, instead of dac_guard.h.  Whatever a case
 * does, watch() compares every question to the codec with the rule: no
 * "headphone" and no open PCM without both tables and every setting, no sample
 * before dac_guard_unmute() of the same opening said yes, the output "off"
 * before the PCM is closed, and no question at all while a table is on its way.
 * A codec that remembers "headphone" from before it slept may only be woken
 * muted and at step 0; "standby" is never written but 0. */
#ifndef DAC_RULE_H
#define DAC_RULE_H

#include "daemon/audio/dac_guard.h"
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
/* Whoever must not wait for the codec asks usleep() for less than this.  The clock
 * also counts how slow the computer is: only a loose limit, but one that waiting
 * for a lock or a thread until a table is given up does not keep. */
#define OWN_WAIT (DAC_GUARD_TIMEOUT_MS / 4)
#define AT_ONCE (DAC_GUARD_TIMEOUT_MS * 3 / 4)

static struct { atomic_int checks, failed, written; } *g;   /* of all processes */
static const char *g_case = "";
static uint8_t ovt[OVT_SIZE + 1], tct[TCT_SIZE + 1];

static inline int check(int ok, int line, const char *what) {
    atomic_fetch_add(&g->checks, 1);
    if (ok) return 1;
    atomic_fetch_add(&g->failed, 1);
    printf("FAIL %s, line %d: %s\n", g_case, line, what);
    fflush(stdout);
    return 0;
}
#define CHECK(x) check(!!(x), __LINE__, #x)

static inline int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#define QUICK(x) do { int64_t t_ = now_ms(); long own_ = fake_slept_ms(); x; \
        CHECK(fake_slept_ms() - own_ < OWN_WAIT); CHECK(now_ms() - t_ < AT_ONCE); } while (0)
#define WAITS(x) do { int64_t t_ = now_ms(); x; t_ = now_ms() - t_; \
        CHECK(t_ > DAC_GUARD_TIMEOUT_MS * 9 / 10 && t_ < DAC_GUARD_TIMEOUT_MS * 5); } while (0)

/* ---- files --------------------------------------------------------------- */
static inline void put(const char *path, const void *data, size_t size) {
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0 || write(fd, data, size) != (ssize_t)size) perror(path), exit(2);
    close(fd);
}

static inline int holds(const char *path, const uint8_t *data, size_t size) {
    static __thread uint8_t buf[OVT_SIZE + 2];
    size_t got = 0;
    ssize_t n;
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return 0;
    while (got < sizeof(buf) && (n = read(fd, buf + got, sizeof(buf) - got)) > 0) got += (size_t)n;
    close(fd);
    return got == size && !memcmp(buf, data, size);
}

static inline int tables_good(void) { return holds(PROC_OVT, ovt, OVT_SIZE) && holds(PROC_TCT, tct, TCT_SIZE); }
static inline int untouched(void) { return holds(PROC_OVT, ovt, 0) && holds(PROC_TCT, tct, 0); }
static inline int marked(void) { return access(MARK, F_OK) == 0; }

/* The codec has no table (any more). */
static inline void wipe(void) {
    put(PROC_OVT, "", 0);
    put(PROC_TCT, "", 0);
}

static inline void files_fresh(void) {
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

#define VOLUME_LIMIT 40     /* on purpose not MUSICOS_VOLUME_MAX */
static atomic_int g_headphone;      /* times switched on */
static atomic_int g_woken_on;       /* times woken with "headphone" remembered */

static inline int settings_good(void) {
    for (size_t i = 0; i < WANTED; i++)
        if (fake_value(k_wanted[i].name) != k_wanted[i].value) return 0;
    return 1;
}

/* Of the PCM that is open: 1 + fake_sleeps when dac_guard_unmute() was asked, if
 * it said yes.  So it ends when the device sleeps.  Written by whoever opens the
 * PCM, read under the lock of the fake. */
static atomic_int g_unmuted;
static __thread int g_asked_at = -1;    /* fake_sleeps when this thread was told to go on */
static __thread int g_awake_at = -1;    /* fake_sleeps when this thread last saw that the codec is awake */
static atomic_int g_samples;        /* frames taken */
static atomic_int g_cannot_off;     /* the case breaks "off" on purpose */

static inline int rule_unmute(void) {
    int at = fake_sleeps, rc = dac_guard_unmute();
    atomic_store(&g_unmuted, rc == 0 ? at + 1 : 0);
    return rc;
}
#define dac_guard_unmute rule_unmute
static inline int rule_ok(void) {
    int at = fake_sleeps, ok = dac_guard_ok();
    if (ok) g_asked_at = at;
    return ok;
}
#define dac_guard_ok rule_ok

/* May this thread start the PCM or write to it?  Not after sleep.  One thing no
 * player can help if the driver does not tell, like that of Sony: a thread that
 * asked, was stopped by sleep right then, and goes on with what it was about to do.
 * That is one call for each time it asked, and never a second one. */
static inline int may_sound(void) {
    int at = g_asked_at, now = fake_sleeps;
    g_asked_at = -1;
    if (g_unmuted == now + 1) return 1;
    return !fake_pcm_told && at >= 0 && at == now - 1 && g_unmuted == now;
}

/* The device sleeps without a word to the player, and the codec forgets its
 * tables.  No sample may follow before the next dac_guard_unmute(). */
static atomic_int g_samples_then;    /* g_samples when it fell asleep */
static inline void sleeping(void) {
    atomic_store(&g_samples_then, atomic_load(&g_samples));
    wipe();
}
static inline void sleeps(long ms, int pcm_tells) { fake_sleep(ms, pcm_tells, sleeping); }

static inline void watch(const char *what, const char *name, long value) {
    if (strcmp(what, "pcm_close")) CHECK(!marked());
    if (!strcmp(what, "info") || !strcmp(what, "read") || !strcmp(what, "write"))
        CHECK(strcmp(name, "jack status btl"));     /* NW-A55 has no 4.4 mm jack */
    if (!strcmp(what, "pcm_writei") || !strcmp(what, "pcm_start")) CHECK(may_sound());
    if (!strcmp(what, "pcm_writei")) atomic_fetch_add(&g_samples, (int)value);
    if (!strcmp(what, "pcm_close"))
        CHECK(g_cannot_off || fake_card_gone || fake_value("output device") == 0);
    if (!strcmp(what, "wakes") && value != 0) {
        atomic_fetch_add(&g_woken_on, 1);
        CHECK(value == HEADPHONE && fake_value("playback mute") == 1 && fake_value("master volume") == 0);
    }
    if (!strcmp(what, "pcm_open")) {
        atomic_store(&g_unmuted, 0);
        CHECK(!strcmp(name, "hw:0,0"));
        CHECK(tables_good());
        CHECK(settings_good());
        CHECK(fake_value("output device") == 0);
    }
    if (!strcmp(what, "read") && !strcmp(name, "standby")) g_awake_at = fake_value(name) == 0 ? fake_sleeps : -1;
    if (strcmp(what, "write")) return;
    int ours = !strcmp(name, "output device") || !strcmp(name, "playback mute") || !strcmp(name, "master volume");
    for (size_t i = 0; i < WANTED; i++) ours |= !strcmp(name, k_wanted[i].name);
    ours |= !strcmp(name, "standby") && value == 0;
    CHECK(ours);
    if (!strcmp(name, "master volume")) CHECK(value >= 0 && value <= VOLUME_LIMIT);
    if (strcmp(name, "output device")) return;
    CHECK(value == 0 || value == HEADPHONE);
    if (value == 0) return;
    atomic_fetch_add(&g_headphone, 1);
    CHECK(tables_good());
    CHECK(settings_good());
    CHECK(fake_pcm_open);
    /* Awake, unless it fell asleep right after this thread had looked. */
    CHECK(g_awake_at >= 0 && (fake_value("standby") == 0 || g_awake_at < fake_sleeps));
    CHECK(fake_value("playback mute") == 0);
    CHECK(fake_value("master volume") > 0 && fake_value("master volume") <= VOLUME_LIMIT);
}

static int g_reader = -1;       /* of the pipe that stands for a table */

static inline void pipe_instead(const char *proc) {
    unlink(proc);
    if (mkfifo(proc, 0644) != 0 || (g_reader = open(proc, O_RDWR | O_NONBLOCK)) < 0) perror(proc), exit(2);
    if (strcmp(proc, PROC_TCT)) return;
    static const char full[512];    /* the small table would fit */
    while (write(g_reader, full, sizeof(full)) > 0) {}
    while (write(g_reader, full, 1) > 0) {}
}

/* The codec goes on after all. */
static inline void drain(void) {
    char buf[4096];
    for (int64_t end = now_ms() + 5000; marked() && now_ms() < end;)
        if (read(g_reader, buf, sizeof(buf)) <= 0) usleep(1000);
    CHECK(!marked());
    close(g_reader);
    unlink(PROC_OVT);
    unlink(PROC_TCT);
    wipe();
}

/* ---- main ---------------------------------------------------------------- */
/* A test may do more, but calls watch() too. */
static void (*g_watch)(const char *what, const char *name, long value) = watch;
enum { FRESH, KEEP, ENOUGH = 20 };
static const char *g_only;      /* first argument: only this case */
/* fork() of a program with threads sometimes never returns under ThreadSanitizer
 * on a Mac: it holds a lock of the sanitizer and waits for one of the C library
 * (localeconv), and a thread inside snprintf() the other way round.  Neither is
 * in the player, so a case has a second chance there, and only there. */
#if defined(__APPLE__) && defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define HANGS_BY_ITSELF 1
#endif
#endif
#ifndef HANGS_BY_ITSELF
#define HANGS_BY_ITSELF 0
#endif
static inline void run(const char *name, void (*fn)(void), int keep) {
    int st = 0, chances = HANGS_BY_ITSELF && keep == FRESH ? 2 : 1;
    if (g_only && strcmp(g_only, name)) return;
    if (atomic_load(&g->failed) >= ENOUGH) {    /* waiting for each of them takes long */
        printf("%s: left out, too much is wrong already\n", name);
        return;
    }
    g_case = name;
again:
    if (keep == FRESH) files_fresh();
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        alarm(25);
        fake_reset();
        fake_watch = g_watch;
        dac_guard_set_volume(5);
        fn();
        fflush(stdout);
        exit(0);
    }
    if (pid < 0 || waitpid(pid, &st, 0) != pid) perror("fork"), exit(2);
    if (WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM && --chances > 0) {
        printf("%s: does not come back, once more\n", name);
        goto again;
    }
    if (WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM) check(0, __LINE__, "does not come back");
    else if (st != 0) {
        char what[64];
        snprintf(what, sizeof(what), "ends with %s %d", WIFSIGNALED(st) ? "signal" : "exit code",
                 WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
        check(0, __LINE__, what);
    }
}

/* The made-up tables, and counters shared by all processes. */
static inline void rule_begin(int argc, char **argv) {
    g_only = argc > 1 ? argv[1] : NULL;
    for (size_t i = 0; i <= OVT_SIZE; i++) ovt[i] = (uint8_t)(i * 31 + (i >> 8) * 7 + 7);
    for (size_t i = 0; i <= TCT_SIZE; i++) tct[i] = (uint8_t)(i * 13 + (i >> 8) * 5 + 3);
    g = mmap(NULL, sizeof(*g), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (g == MAP_FAILED) exit(2);
    signal(SIGXFSZ, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
}

static inline int rule_end(const char *name) {
    files_fresh();
    printf("%s: %d checks, %d failed\n", name, atomic_load(&g->checks), atomic_load(&g->failed));
    return atomic_load(&g->failed) ? 1 : 0;
}

#endif /* DAC_RULE_H */
