/* dac_guard.c - see dac_guard.h. */
#define _GNU_SOURCE
#include "daemon/audio/dac_guard.h"
#include "daemon/audio/sha256.h"
#include "shared/log.h"
#include "shared/platform.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

/* Only the test build has other values for these: no option, variable or file
 * changes them on a player. */
#ifdef DAC_GUARD_TEST
#include "tests/dac_guard_test_config.h"
#else
#define DAC_GUARD_DATA       "/opt3/musicOS/data/dac/"
#define DAC_GUARD_PROC       "/proc/icx_audio_cxd3778gf_data/"
#define DAC_GUARD_RUN        "/run/musicos"
#define DAC_GUARD_TIMEOUT_MS 5000 /* finding out about a plug takes over 1 s */
/* SHA-256 of the tables that may be written, the same as in a55/S17dac
 * (scripts/dac-table-test.py): ov_1291_cew, not the louder ov_1291, and tc_1291. */
#define DAC_GUARD_OVT_SUMS   { { \
    0xb2, 0x98, 0xb7, 0x67, 0x52, 0xa2, 0xbc, 0x19, 0x4b, 0xb1, 0x3f, 0xa3, 0x79, 0x53, 0xe4, 0x93, \
    0xc1, 0x64, 0x7b, 0xfc, 0x00, 0x45, 0x1b, 0x38, 0x7a, 0x74, 0x90, 0x71, 0x1d, 0xf5, 0x30, 0xc5 } }
#define DAC_GUARD_TCT_SUMS   { { \
    0x3d, 0xfd, 0x8d, 0x0c, 0x30, 0x62, 0x4b, 0x2c, 0xb9, 0xbe, 0x81, 0x69, 0x9c, 0x4f, 0xbe, 0x71, \
    0x7f, 0xb2, 0x45, 0x4e, 0xa8, 0xf7, 0xb8, 0x38, 0x39, 0xa4, 0x11, 0xce, 0x90, 0x97, 0x1f, 0xf7 } }
#endif
#include "daemon/audio/dac_clock.h"
#define DAC_GUARD_MARK DAC_GUARD_RUN "/dac-table"

struct table {
    const char *file, *proc;
    size_t size;                /* what the driver wants, in one write() */
    const uint8_t (*sums)[SHA256_SIZE];
    size_t nsums;
};
static const uint8_t k_ovt_sums[][SHA256_SIZE] = DAC_GUARD_OVT_SUMS;
static const uint8_t k_tct_sums[][SHA256_SIZE] = DAC_GUARD_TCT_SUMS;
#define SUMS(a) a, sizeof(a) / sizeof(a[0])
#define TABLES 2
static const struct table k_tables[TABLES] = {
    { DAC_GUARD_DATA "ovt.bin", DAC_GUARD_PROC "ovt", 84950, SUMS(k_ovt_sums) },
    { DAC_GUARD_DATA "tct.bin", DAC_GUARD_PROC "tct", 2888, SUMS(k_tct_sums) },
};

/* The whole order, and the mixer.  Held while a table is written. */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
enum { SILENT, ARMED, OPEN };
static atomic_int g_state = SILENT;
static snd_ctl_t *g_ctl;
static int g_out_on;            /* output "headphone" and verified */
static int g_step;              /* "master volume" of the driver */
static atomic_int g_want;       /* the volume asked for */
static atomic_int g_cancel;     /* how many wait for the thread that opens */
static _Atomic(const char *) g_reason = "";

/* Who may ask the codec: nobody while a table is on its way. */
static pthread_mutex_t g_codec_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_busy, g_users, g_stuck;
static int g_pipe = -1;         /* result of the process that writes */
static int64_t g_deadline;
static int64_t g_old_deadline;  /* of a table that the last daemon left on its way */

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int stuck(void) {
    pthread_mutex_lock(&g_codec_mu);
    int yes = g_stuck;
    pthread_mutex_unlock(&g_codec_mu);
    return yes;
}

/* Whatever fails while the codec is stuck is only a consequence of that. */
static int refuse(const char *why) {
    if (stuck()) why = "the codec is stuck, restart the player";
    if (atomic_exchange(&g_reason, why) != why)
        LOG_W("audio", "dac guard: silent, %s\n", why);
    return -1;
}

/* ---- tables -------------------------------------------------------------- */

/* The bytes that were checked are the bytes that get written. */
static uint8_t *table_load(const struct table *t) {
    uint8_t *buf = NULL, sum[SHA256_SIZE];
    static const uint8_t none[SHA256_SIZE];
    struct stat st;
    int ok = 0;
    int fd = open(t->file, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
        st.st_size == (off_t)t->size && (buf = malloc(t->size)) != NULL) {
        size_t got = 0;
        ssize_t n;
        while (got < t->size && (n = read(fd, buf + got, t->size - got)) > 0)
            got += (size_t)n;
        if (got == t->size) {
            sha256(buf, t->size, sum);
            for (size_t i = 0; i < t->nsums; i++)
                ok |= memcmp(t->sums[i], none, sizeof(none)) != 0 &&
                      memcmp(t->sums[i], sum, sizeof(sum)) == 0;
        }
    }
    close(fd);
    if (ok) return buf;
    free(buf);
    return NULL;
}

struct result {
    int wrong;      /* a table was not taken; the codec still answers */
    int locked;     /* half a table: the codec is locked until a restart */
};

/* In a process of its own, forked from a daemon with threads: system calls
 * only.  It may never return from write(), and nothing can kill it then, so
 * it keeps no file of the daemon open and does not carry its name. */
static void table_process(int out, int max_fd, uint8_t *const buf[TABLES]) {
    struct result r = { 0, 0 };
    for (int fd = 0; fd < max_fd; fd++)
        if (fd != out) close(fd);
#ifdef __linux__
    prctl(PR_SET_NAME, "dac-table", 0, 0, 0);
#endif
    setsid();
    if (chdir("/") != 0) r.wrong = 1;
    for (int i = 0; i < TABLES && !r.wrong && !r.locked; i++) {
        int fd = open(k_tables[i].proc, O_WRONLY);
        if (fd < 0) { r.wrong = 1; break; }
        ssize_t n = write(fd, buf[i], k_tables[i].size);
        if (n < 0) r.wrong = 1;
        else if ((size_t)n != k_tables[i].size) r.locked = 1;
        close(fd);
    }
    if (!r.locked) unlink(DAC_GUARD_MARK);
    if (write(out, &r, sizeof(r)) != (ssize_t)sizeof(r)) _exit(1);
    _exit(0);
}

/* 1 still writing, 0 done, -1 done and not taken.  Holds g_codec_mu. */
static int table_poll(void) {
    struct result r;
    if (g_pipe < 0) return 0;
    ssize_t n = read(g_pipe, &r, sizeof(r));
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
        if (now_ms() < g_deadline) return 1;
        g_stuck = 1;
    } else if (n != (ssize_t)sizeof(r) || r.locked) {
        g_stuck = 1;    /* it died without a word: nobody knows */
    }
    close(g_pipe);
    g_pipe = -1;
    g_busy = 0;
    return g_stuck || r.wrong ? -1 : 0;
}

/* 0, -1 not taken, -2 cancelled. */
static int table_wait(void) {
    for (;;) {
        pthread_mutex_lock(&g_codec_mu);
        int rc = table_poll();
        pthread_mutex_unlock(&g_codec_mu);
        if (rc <= 0) return rc;
        if (atomic_load(&g_cancel)) return -2;
        usleep(5000);
    }
}

/* No other process may inherit an end: the pipe would outlive the writer. */
static int pipe_cloexec(int p[2]) {
#ifdef __linux__
    return pipe2(p, O_CLOEXEC);
#else
    if (pipe(p) != 0) return -1;
    (void)fcntl(p[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(p[1], F_SETFD, FD_CLOEXEC);
    return 0;
#endif
}

static int table_start(uint8_t *const buf[TABLES]) {
    int p[2], mark;
    (void)mkdir(DAC_GUARD_RUN, 0755);
    mark = open(DAC_GUARD_MARK, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
    if (mark < 0) return -1;
    close(mark);
    if (pipe_cloexec(p) != 0) { unlink(DAC_GUARD_MARK); return -1; }
    int max_fd = (int)sysconf(_SC_OPEN_MAX);
    if (max_fd < 0 || max_fd > 4096) max_fd = 4096;
    /* Twice, so that init and not the daemon gets the process that writes. */
    pid_t pid = fork();
    if (pid == 0) {
        pid_t writer = fork();
        if (writer == 0) table_process(p[1], max_fd, buf);
        _exit(writer < 0);
    }
    int st = -1;
    close(p[1]);
    if (pid > 0)
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (pid < 0 || (st != 0 && st != -1)) {
        close(p[0]);
        unlink(DAC_GUARD_MARK);
        return -1;
    }
    (void)fcntl(p[0], F_SETFL, O_NONBLOCK);
    pthread_mutex_lock(&g_codec_mu);
    g_pipe = p[0];
    g_deadline = now_ms() + DAC_GUARD_TIMEOUT_MS;
    pthread_mutex_unlock(&g_codec_mu);
    return 0;
}

static int marked(void) { return access(DAC_GUARD_MARK, F_OK) == 0; }

/* Nothing on its way, neither ours nor of a daemon that is gone.  A codec that
 * is known to be stuck is not waited for again. */
static int tables_idle(void) {
    if (table_wait() == -2) return refuse("cancelled");
    for (int64_t end = now_ms() + DAC_GUARD_TIMEOUT_MS; !stuck() && marked(); usleep(5000)) {
        if (atomic_load(&g_cancel)) return refuse("cancelled");
        if (now_ms() < end) continue;
        pthread_mutex_lock(&g_codec_mu);
        g_stuck = 1;
        pthread_mutex_unlock(&g_codec_mu);
        break;
    }
    return stuck() ? refuse("the codec is stuck") : 0;
}

static int tables_write(uint8_t *const buf[TABLES]) {
    int64_t end = now_ms() + DAC_GUARD_TIMEOUT_MS;
    pthread_mutex_lock(&g_codec_mu);
    g_busy = 1;
    while (g_users > 0 && now_ms() < end && !atomic_load(&g_cancel)) {
        pthread_mutex_unlock(&g_codec_mu);
        usleep(5000);
        pthread_mutex_lock(&g_codec_mu);
    }
    int alone = g_users == 0;
    if (!alone) g_busy = 0;
    pthread_mutex_unlock(&g_codec_mu);
    if (!alone) return refuse("codec busy");
    if (table_start(buf) != 0) {
        pthread_mutex_lock(&g_codec_mu);
        g_busy = 0;
        pthread_mutex_unlock(&g_codec_mu);
        return refuse("cannot start writing the tables");
    }
    int rc = table_wait();
    if (rc == -2) return refuse("cancelled");
    return rc == 0 ? 0 : refuse("the codec did not take the tables");
}

int dac_guard_codec_enter(void) {
    pthread_mutex_lock(&g_codec_mu);
    if (g_pipe >= 0) (void)table_poll();
    if (g_old_deadline && !g_busy && marked() && now_ms() >= g_old_deadline) g_stuck = 1;
    int ok = !g_stuck && !g_busy && !marked();
    if (ok) g_users++;
    pthread_mutex_unlock(&g_codec_mu);
    return ok;
}

void dac_guard_codec_leave(void) {
    pthread_mutex_lock(&g_codec_mu);
    g_users--;
    pthread_mutex_unlock(&g_codec_mu);
}

int dac_guard_stuck(void) {
    if (!dac_guard_codec_enter()) return stuck();
    dac_guard_codec_leave();
    return 0;
}

/* ---- controls ------------------------------------------------------------ */

struct control { const char *name, *item; long num; };

/* The only two outputs this program knows.  "line", "speaker" and "fixedline"
 * use other rows of the table, "fixedline" at full level. */
static const struct control k_off = { "output device", "off", 0 };
static const struct control k_headphone = { "output device", "headphone", 0 };
/* The driver drops this one by itself: an addition to "off", never instead. */
static const struct control k_mute = { "playback mute", NULL, 1 };
static const struct control k_unmute = { "playback mute", NULL, 0 };
/* 0: the codec is awake, so that its controls mean something.  While it sleeps
 * "output device" reads "off" and ignores "off", whatever it wakes up with.
 * Writing 0 wakes it, but only if it has something to wake up for. */
static const struct control k_awake = { "standby", NULL, 0 };
/* Together with the output these choose the row of the table. */
static const struct control k_fixed[] = {
    { "l balance volume", NULL, 0 },
    { "r balance volume", NULL, 0 },
    { "headphone amp", "smaster-se", 0 },
    { "headphone smaster se gain mode", "normal", 0 },
    { "headphone smaster btl gain mode", "normal", 0 },
    { "sound effect", NULL, 0 },
    { "noise cancel mode", "off", 0 },
    { "analog input device", "off", 0 },
    { "playback latency", "normal", 0 },
};
#define FIXED (sizeof(k_fixed) / sizeof(k_fixed[0]))

/* Finds the control and, for a list, the number of the item. */
static int control_find(const struct control *c, snd_ctl_elem_value_t *v,
                        int *list, long *num) {
    snd_ctl_elem_id_t *id;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_id_alloca(&id);
    snd_ctl_elem_info_alloca(&info);
    if (!g_ctl) return -1;
    snd_ctl_elem_id_set_interface(id, SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_id_set_name(id, c->name);
    snd_ctl_elem_info_set_id(info, id);
    if (snd_ctl_elem_info(g_ctl, info) < 0) return -1;
    snd_ctl_elem_value_set_id(v, id);
    /* Only the first value is written and read back. */
    if (snd_ctl_elem_info_get_count(info) != 1) return -1;
    *list = snd_ctl_elem_info_get_type(info) == SND_CTL_ELEM_TYPE_ENUMERATED;
    *num = c->num;
    if (*list != (c->item != NULL)) return -1;
    if (!*list) return 0;
    unsigned items = snd_ctl_elem_info_get_items(info);
    for (unsigned i = 0; i < items; i++) {
        snd_ctl_elem_info_set_item(info, i);
        if (snd_ctl_elem_info(g_ctl, info) < 0) return -1;
        *num = (long)i;
        if (!strcmp(snd_ctl_elem_info_get_item_name(info), c->item)) return 0;
    }
    return -1;
}

static int control_is(const struct control *c) {
    snd_ctl_elem_value_t *v;
    int list;
    long num;
    snd_ctl_elem_value_alloca(&v);
    if (control_find(c, v, &list, &num) != 0) return 0;
    if (snd_ctl_elem_read(g_ctl, v) < 0) return 0;
    return num == (list ? (long)snd_ctl_elem_value_get_enumerated(v, 0)
                        : snd_ctl_elem_value_get_integer(v, 0));
}

static int control_write(const struct control *c) {
    snd_ctl_elem_value_t *v;
    int list;
    long num;
    snd_ctl_elem_value_alloca(&v);
    if (control_find(c, v, &list, &num) != 0) return -1;
    if (list) snd_ctl_elem_value_set_enumerated(v, 0, (unsigned)num);
    else snd_ctl_elem_value_set_integer(v, 0, num);
    return snd_ctl_elem_write(g_ctl, v) < 0 ? -1 : 0;
}

static int control_set(const struct control *c) {
    return control_write(c) == 0 && control_is(c) ? 0 : -1;
}

static int volume_set(int step) {
    struct control c = { "master volume", NULL, step };
    if (control_set(&c) != 0) return -1;
    g_step = step;
    return 0;
}

/* A codec that fell asleep with the output on ignores "off", reads "off" and
 * switches the output on again when it wakes up.  Nothing can change what it
 * remembers of the output, but "playback mute" and the volume can be changed:
 * so it is woken here, muted and at step 0, and turned off.  Still asleep after
 * the last "standby" means that there is nothing it would switch on. */
static int off_once(void) {
    (void)control_set(&k_off);          /* awake: silent from here on */
    if (control_set(&k_mute) != 0 || volume_set(0) != 0) return -1;
    if (control_write(&k_awake) != 0 || control_set(&k_off) != 0) return -1;
    if (control_write(&k_awake) != 0 || !control_is(&k_off)) return -1;
    return control_is(&k_mute) ? 0 : -1;
}

/* Output off.  0 only if it is certain.  Holds g_mu.  The codec may have been
 * gone or have fallen asleep meanwhile: once more, with a new handle. */
static int output_off(void) {
    int rc = -1;
    atomic_store(&g_state, SILENT);
    g_out_on = 0;
    if (!dac_guard_codec_enter()) return -1;
    for (int i = 0; i < 2 && rc != 0; i++) {
        if (!g_ctl && snd_ctl_open(&g_ctl, "hw:0", 0) < 0) g_ctl = NULL;
        if (!g_ctl) continue;
        rc = off_once();
        if (rc == 0) break;
        snd_ctl_close(g_ctl);
        g_ctl = NULL;
    }
    dac_guard_codec_leave();
    return rc;
}

/* The same for whoever closes, with the reason. */
static int silence(void) {
    int late = atomic_load(&g_state) == OPEN && slept();
    if (output_off() != 0) return refuse("cannot turn the output off");
    if (late) (void)refuse("the device slept");
    return 0;
}

/* Everything but the output itself, as prepare() left it. */
static int controls_good(void) {
    struct control volume = { "master volume", NULL, g_step };
    for (size_t i = 0; i < FIXED; i++)
        if (!control_is(&k_fixed[i])) return 0;
    return control_is(&volume);
}

/* Silent now, awake, and set up: the output may go on.  Holds g_mu. */
static int output_on(void) {
    if (!control_is(&k_awake) || !control_is(&k_off) || !controls_good())
        return -1;
    if (control_set(&k_unmute) != 0 || control_set(&k_headphone) != 0) return -1;
    if (!control_is(&k_awake) || !controls_good()) return -1;
    g_out_on = 1;
    return 0;
}

/* The volume asked for last.  Step 0 of the table is not silence: output off.
 * Holds g_mu. */
static int volume_apply(void) {
    int step = atomic_load(&g_want);
    if (step == g_step && g_out_on == (step > 0)) return 0;
    if (step == 0 && g_out_on) {
        if (control_set(&k_off) != 0) return -1;
        g_out_on = 0;
    }
    if (volume_set(step) != 0) return -1;
    return step > 0 && !g_out_on ? output_on() : 0;
}

/* ---- calls --------------------------------------------------------------- */

static int prepare_locked(void) {
    uint8_t *buf[TABLES] = { NULL, NULL };
    int rc = -1;
    if (atomic_load(&g_state) != SILENT) return refuse("output already open");
    if (tables_idle() != 0) return -1;
    sleep_mark();       /* before the tables: they may not outlive sleep */
    if (output_off() != 0) return refuse("cannot turn the output off");
    for (int i = 0; i < TABLES; i++) buf[i] = table_load(&k_tables[i]);
    if (!buf[0]) (void)refuse("no verified volume table");
    else if (!buf[1]) (void)refuse("no verified tone table");
    else rc = tables_write(buf);
    for (int i = 0; i < TABLES; i++) free(buf[i]);
    if (rc != 0) return -1;

    if (!dac_guard_codec_enter()) return refuse("codec busy");
    for (size_t i = 0; i < FIXED && rc == 0; i++) rc = control_set(&k_fixed[i]);
    if (rc == 0) rc = volume_set(atomic_load(&g_want));
    if (rc == 0 && (!control_is(&k_off) || !controls_good())) rc = -1;
    dac_guard_codec_leave();
    if (rc != 0) {
        (void)output_off();
        return refuse("a control of the codec did not take its value");
    }
    atomic_store(&g_reason, "");
    atomic_store(&g_state, ARMED);
    return 0;
}

int dac_guard_prepare(void) {
    pthread_mutex_lock(&g_mu);
    int rc = prepare_locked();
    pthread_mutex_unlock(&g_mu);
    return rc;
}

/* A volume that came while somebody else held g_mu.  Whoever lets go of it
 * looks again, so none is lost and nobody waits. */
static void volume_catch_up(void) {
    while (atomic_load(&g_state) == OPEN && pthread_mutex_trylock(&g_mu) == 0) {
        int want = atomic_load(&g_want);
        if (atomic_load(&g_state) == OPEN) {
            int rc = -1;
            if (slept()) {
                (void)silence();
            } else if (dac_guard_codec_enter()) {
                rc = volume_apply();
                dac_guard_codec_leave();
            }
            if (rc != 0 && atomic_load(&g_state) == OPEN) {
                (void)output_off();
                (void)refuse("the volume did not take its value");
            }
        }
        pthread_mutex_unlock(&g_mu);
        if (want == atomic_load(&g_want)) break;
    }
}

int dac_guard_unmute(void) {
    int rc = -1;
    pthread_mutex_lock(&g_mu);
    int late = slept();
    if (atomic_load(&g_state) == ARMED && !late && dac_guard_codec_enter()) {
        /* Also at volume 0, which leaves the output off. */
        if (control_is(&k_awake) && control_is(&k_off) && controls_good())
            rc = volume_apply();
        dac_guard_codec_leave();
    }
    if (rc == 0) {
        atomic_store(&g_state, OPEN);
    } else {
        (void)output_off();
        (void)refuse(late ? "the device slept" : "the codec changed while the output was opened");
    }
    pthread_mutex_unlock(&g_mu);
    volume_catch_up();
    return rc;
}

void dac_guard_close(void) {
    pthread_mutex_lock(&g_mu);
    (void)silence();
    pthread_mutex_unlock(&g_mu);
}

int dac_guard_suspend(void) {
    dac_guard_cancel(1);
    pthread_mutex_lock(&g_mu);
    dac_guard_cancel(0);
    /* A table on its way is most likely there in a moment. */
    for (int64_t end = now_ms() + DAC_GUARD_TIMEOUT_MS / 5; now_ms() < end; usleep(5000)) {
        if (!dac_guard_codec_enter()) {
            if (stuck()) break;
            continue;
        }
        dac_guard_codec_leave();
        break;
    }
    int rc = silence();
    pthread_mutex_unlock(&g_mu);
    return rc;
}

void dac_guard_start(void) {
    pthread_mutex_lock(&g_codec_mu);
    if (marked()) g_old_deadline = now_ms() + DAC_GUARD_TIMEOUT_MS;
    pthread_mutex_unlock(&g_codec_mu);
    dac_guard_close();
}

void dac_guard_poll(void) {
    if (dac_guard_ok() || atomic_load(&g_state) != OPEN) return;
    if (pthread_mutex_trylock(&g_mu) != 0) return;
    if (atomic_load(&g_state) == OPEN && slept()) (void)silence();
    pthread_mutex_unlock(&g_mu);
}

void dac_guard_set_volume(int step) {
    if (step < 0) step = 0;
    if (step > MUSICOS_VOLUME_MAX) step = MUSICOS_VOLUME_MAX;
    atomic_store(&g_want, step);
    volume_catch_up();
}

int dac_guard_armed(void) { return atomic_load(&g_state) == ARMED; }
int dac_guard_ok(void) { return atomic_load(&g_state) == OPEN && !slept(); }
const char *dac_guard_reason(void) { return atomic_load(&g_reason); }

/* Never below 0: one cancel(0) too many would make the next cancel(1) useless. */
void dac_guard_cancel(int on) {
    int n = atomic_load(&g_cancel);
    while ((on || n > 0) && !atomic_compare_exchange_weak(&g_cancel, &n, on ? n + 1 : n - 1)) {}
}

const char *dac_guard_message(void) {
    const char *why = dac_guard_reason();
    if (!why[0] || strstr(why, "slept")) return "@i18n:PLAY_OUT_INTERRUPTED";
    if (strstr(why, "stuck")) return "@i18n:DAC_STUCK";
    return strstr(why, "no verified") ? "@i18n:DAC_NO_TABLE" : "@i18n:DAC_REFUSED";
}
