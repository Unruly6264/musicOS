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
 * The main rule, checked in every case, is in dac_rule.h.  out_alsa.c with the
 * same codec: out_guard_test.c. */
#define _GNU_SOURCE
#include "tests/dac_rule.h"
#include "daemon/audio/sha256.h"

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
    if (dac_guard_unmute() == 0) {
        static const int32_t none[2 * 64];
        CHECK(snd_pcm_writei(g_pcm, none, 64) == 64);
        return 0;
    }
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

/* The codec is awake, set up and has its tables, but nobody prepared it. */
static void c_not_prepared(void) {
    CHECK(play() == 0);
    stop();
    int before = g_headphone;
    CHECK(snd_pcm_open(&g_pcm, DAC_GUARD_PCM, SND_PCM_STREAM_PLAYBACK, 0) == 0);
    CHECK(fake_value("standby") == 0 && settings_good() && tables_good());
    CHECK(dac_guard_unmute() == -1 && silent() && g_headphone == before);
    stop();
    PLAYS();
}

/* A control that is gone when the output is to be switched on is not right. */
static void c_control_goes(void) {
    static const char *const k[] = { "standby", "l balance volume", "playback latency", "master volume" };
    for (int i = 0; i < 4; i++) {
        int before = g_headphone;
        CHECK(dac_guard_prepare() == 0);
        CHECK(snd_pcm_open(&g_pcm, DAC_GUARD_PCM, SND_PCM_STREAM_PLAYBACK, 0) == 0);
        fake_control(k[i])->missing = 1;
        CHECK(dac_guard_unmute() == -1 && silent() && g_headphone == before);
        fake_control(k[i])->missing = 0;
        stop();
        PLAYS();
    }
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
    int rc;
    QUICK({ rc = dac_guard_prepare(); size_limit(RLIM_INFINITY); });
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

/* Two may wait at a time, and one cancel(0) too many must not count later. */
static void c_cancel_counts(void) {
    dac_guard_cancel(0);
    dac_guard_cancel(0);
    put(MARK, "", 0);
    dac_guard_cancel(1);
    QUICK(CHECK(dac_guard_prepare() == -1));
    CHECK(because("cancelled"));
    dac_guard_cancel(1);
    dac_guard_cancel(0);
    QUICK(CHECK(dac_guard_prepare() == -1));
    CHECK(because("cancelled"));
    dac_guard_cancel(0);
    unlink(MARK);
    CHECK(dac_guard_prepare() == 0 && dac_guard_armed());
    dac_guard_close();
}

static void c_message(void) {
    CHECK(!strcmp(dac_guard_message(), "@i18n:PLAY_OUT_INTERRUPTED"));
    unlink(TCT);
    CHECK(dac_guard_prepare() == -1 && !strcmp(dac_guard_message(), "@i18n:DAC_NO_TABLE"));
    put(TCT, tct, TCT_SIZE);
    fake_control("sound effect")->deaf = 1;
    CHECK(dac_guard_prepare() == -1 && !strcmp(dac_guard_message(), "@i18n:DAC_REFUSED"));
    put(MARK, "", 0);
    WAITS(CHECK(dac_guard_prepare() == -1));
    CHECK(!strcmp(dac_guard_message(), "@i18n:DAC_STUCK"));
    unlink(MARK);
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
            if ((k == 6 && !c->list) || (awake && k == 3)) continue;     /* it is awake anyway */
            int off = !strcmp(k_all[i], "output device"), step = play();
            char what[96];
            snprintf(what, sizeof(what), "%s, kind %d: refused", k_all[i], k);
            /* "off" that has no effect cannot be told from one that had. */
            check(step == ((off && k == 3) || (awake && k == 1) ? 3 : 1), __LINE__, what);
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
    g_cannot_off = 1;       /* the only case where it is closed while on */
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
            CHECK(silent() && fake_value("playback mute") == 1);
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
    PLAYS();
    CHECK(g_woken_on == 1);     /* muted: dac_rule.h */
    fake_reset();
    g_headphone = 0;
    fake_control("standby")->value = 1;
    fake_control("analog input device")->value = 0;     /* nothing to wake up for */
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
    dac_guard_set_volume(39);
    CHECK(HEARD(39));
    dac_guard_set_volume(41);
    CHECK(HEARD(40));
    dac_guard_set_volume(500);
    CHECK(HEARD(40));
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

/* ---- cases: sleep -------------------------------------------------------- */
#define MESSAGE(token) (!strcmp(dac_guard_message(), "@i18n:" token))

/* What the codec was asked, and the first control that was written. */
static atomic_int g_asked;
static char g_first[64];
static int g_nap;               /* it falls asleep at this write, from 1 */
static int g_error, g_drop;     /* this write fails; the driver drops the mute then */
static int g_handles;           /* opened */
static struct fake_control *g_broken;
static void watch_first(const char *what, const char *name, long value) {
    atomic_fetch_add(&g_asked, 1);
    if (!strcmp(what, "ctl")) g_handles++;
    if (!strcmp(what, "write")) {
        if (g_broken) g_broken->write_error = 0;
        g_broken = NULL;
        if (g_error > 0 && --g_error == 0) (g_broken = fake_control(name))->write_error = 1;
        if (g_drop > 0 && --g_drop == 0) fake_control("playback mute")->value = 0;
    }
    if (!strcmp(what, "write") && !g_first[0]) snprintf(g_first, sizeof(g_first), "%s %ld", name, value);
    watch(what, name, value);
    if (!strcmp(what, "write") && g_nap > 0 && --g_nap == 0) fake_control("standby")->value = 1;
}

/* The last daemon, or the device, left the codec like that. */
static void left(long output, long asleep, long input) {
    fake_reset();
    g_headphone = g_woken_on = 0;
    g_first[0] = 0;
    fake_control("output device")->value = output;
    fake_control("standby")->value = asleep;
    fake_control("analog input device")->value = input;
}

/* Sleep that nobody announced, while it plays: no question to the codec before
 * every write, and the next opening writes the tables again. */
static void c_sleep_unnoticed(void) {
    for (int by_poll = 0; by_poll < 2; by_poll++) {
        CHECK(play() == 0 && dac_guard_ok());
        fake_watch = watch_first;
        g_asked = 0;
        for (int i = 0; i < 1000; i++) CHECK(dac_guard_ok());
        dac_guard_poll();
        CHECK(g_asked == 0 && fake_value("output device") == HEADPHONE);
        sleeps(3000, 0);
        CHECK(!dac_guard_ok() && g_asked == 0);
        g_headphone = 0;
        if (by_poll) dac_guard_poll();
        else dac_guard_close();
        CHECK(silent() && because("slept") && MESSAGE("PLAY_OUT_INTERRUPTED"));
        g_asked = 0;
        dac_guard_poll();
        CHECK(g_asked == 0);            /* once is enough */
        fake_wake();
        dac_guard_set_volume(5);
        CHECK(silent() && g_headphone == 0);
        stop();
        PLAYS();
        CHECK(!because("slept"));
    }
}

/* Between the tables and the first sample, also at volume 0. */
static void c_sleep_while_opening(void) {
    for (int volume = 5; volume >= 0; volume -= 5) {
        dac_guard_set_volume(volume);
        CHECK(dac_guard_prepare() == 0);
        CHECK(snd_pcm_open(&g_pcm, DAC_GUARD_PCM, SND_PCM_STREAM_PLAYBACK, 0) == 0);
        sleeps(3000, 0);
        fake_wake();
        g_headphone = 0;
        CHECK(dac_guard_unmute() == -1 && silent() && g_headphone == 0);
        CHECK(because("slept") && MESSAGE("PLAY_OUT_INTERRUPTED"));
        stop();
    }
    CHECK(play() == 0 && dac_guard_ok());       /* volume 0: open, but off */
    sleeps(3000, 0);
    fake_wake();
    CHECK(!dac_guard_ok());
    dac_guard_set_volume(9);
    CHECK(silent() && g_headphone == 0 && because("slept"));
    stop();
    PLAYS();
}

/* A louder volume must not switch on what sleep has changed. */
static void c_sleep_volume(void) {
    CHECK(play() == 0);
    sleeps(3000, 0);
    fake_wake();
    g_headphone = 0;
    dac_guard_set_volume(9);
    CHECK(silent() && g_headphone == 0 && because("slept"));
    stop();
    CHECK(play() == 0 && fake_value("master volume") == 9);
    stop();
}

static void c_clock(void) {
    static const long jumps[] = { 1000, -1000, 86400000, -86400000, 20, -20 };
    for (size_t i = 0; i < sizeof(jumps) / sizeof(jumps[0]); i++) {
        CHECK(play() == 0);
        fake_clock_set(jumps[i]);
        CHECK(!dac_guard_ok());
        stop();
    }
    /* So little is no sleep. */
    CHECK(play() == 0);
    for (int i = 0; i < 4; i++) {
        fake_clock_set(i & 1 ? -3 : 3);
        CHECK(dac_guard_ok());
    }
    stop();
    /* A kernel whose CLOCK_BOOTTIME counts sleep, and a wall clock that does not. */
    CHECK(play() == 0);
    fake_boottime_works = 1;
    sleeps(3000, 0);
    fake_clock_set(-3000);
    CHECK(!dac_guard_ok());
    stop();
    /* No false alarm if the thread is stopped between two clocks, neither when it
     * opens nor when it writes; and sleep still shows. */
    for (int k = 0; k < 4; k++) {
        fake_clock_slow_ms = k & 1 ? 20 : 0;
        CHECK(play() == 0);
        fake_clock_slow_ms = k & 2 ? 20 : 0;
        for (int i = 0; i < 10; i++) CHECK(dac_guard_ok());
        sleeps(1000, 0);
        CHECK(!dac_guard_ok());
        fake_clock_slow_ms = 0;
        stop();
    }
}

/* A new daemon after a crash, sleep, or both.  "off" comes first of all, and the
 * order never switches the output on.  The driver itself does when it wakes up
 * with "headphone" remembered; then muted and at step 0, once, and off at once. */
static void c_start(void) {
    g_handles = 0;
    for (int k = 0; k < 8; k++) {
        int on = k & 1, asleep = (k & 2) != 0, input = (k & 4) != 0;
        for (int fn = 0; fn < 4; fn++) {
            left(on ? HEADPHONE : 0, asleep, input);
            fake_watch = watch_first;
            if (fn == 0) dac_guard_start();
            if (fn == 1) dac_guard_close();
            if (fn == 2) CHECK(dac_guard_suspend() == 0);
            if (fn == 3) CHECK(dac_guard_prepare() == 0);
            CHECK(!strcmp(g_first, "output device 0"));
            CHECK(g_headphone == 0 && g_woken_on == (on && asleep));
            CHECK(fake_value("output device") == 0 && fake_value("playback mute") == 1);
            fake_wake();        /* nothing comes back later either */
            CHECK(fake_value("output device") == 0 && dac_guard_reason()[0] == 0);
            if (fn == 3) dac_guard_close();
        }
    }
    /* The second attempt, with a new handle, is for a codec that was gone. */
    CHECK(g_handles == 1);
    left(HEADPHONE, 0, 1);
    dac_guard_start();
    PLAYS();
}

/* If it cannot be muted or set to step 0 it is not woken at all. */
static void c_start_not_muted(void) {
    static const char *const k[] = { "playback mute", "master volume" };
    for (int i = 0; i < 2; i++) {
        left(HEADPHONE, 1, 0);
        fake_control(k[i])->deaf = 1;
        CHECK(dac_guard_suspend() == -1 && because("cannot turn"));
        CHECK(g_woken_on == 0 && fake_value("standby") == 1);
    }
}

/* It falls asleep in the middle of turning it off. */
static void c_nap(void) {
    for (int n = 1; n <= 12; n++) {
        for (int on = 0; on < 2; on++) {
            left(on ? HEADPHONE : 0, 0, 0);
            fake_watch = watch_first;
            g_nap = n;
            CHECK(dac_guard_suspend() == 0);
            g_nap = 0;
            fake_wake();
            CHECK(fake_value("output device") == 0 && g_headphone == 0);
        }
    }
    /* It slept before and wakes up with "headphone"; and one write fails as well.
     * Then it may say no, but never a wrong yes. */
    int yes = 0;
    for (int n = 1; n <= 12; n++) {
        for (int e = 0; e <= 12; e++) {
            left(HEADPHONE, 1, 0);
            fake_watch = watch_first;
            g_nap = n;
            g_error = e;
            int rc = dac_guard_suspend();
            g_nap = g_error = 0;
            if (e == 0) CHECK(rc == 0);
            fake_wake();
            if (rc == 0) CHECK(fake_value("output device") == 0 && g_headphone == 0);
            yes += rc == 0;
        }
    }
    CHECK(yes > 12);
    /* The driver drops the mute by itself: once more, and then it holds. */
    for (int n = 1; n <= 12; n++) {
        left(HEADPHONE, 0, 0);
        fake_watch = watch_first;
        g_drop = n;
        CHECK(dac_guard_suspend() == 0 && fake_value("playback mute") == 1);
        g_drop = 0;
    }
}

static void c_suspend(void) {
    CHECK(play() == 0);
    CHECK(dac_guard_suspend() == 0 && silent());
    CHECK(dac_guard_reason()[0] == 0);
    snd_pcm_close(g_pcm);
    g_pcm = NULL;
    sleeps(60000, 0);
    fake_wake();
    CHECK(silent() && fake_value("standby") == 1 && g_woken_on == 0);
    PLAYS();
    /* Not off: no sleep, and never a word of success. */
    static const char *const k[] = { "output device", "playback mute", "standby" };
    fake_watch = watch_first;
    for (int i = 0; i < 3; i++) {
        left(HEADPHONE, 0, 0);
        fake_control(k[i])->write_error = 1;
        g_handles = 0;
        CHECK(dac_guard_suspend() == -1 && because("cannot turn"));
        CHECK(g_handles == (i ? 2 : 1));    /* two attempts; the first with the handle from above */
        left(HEADPHONE, 0, 0);
        fake_control(k[i])->missing = 1;
        CHECK(dac_guard_suspend() == -1);
    }
    left(HEADPHONE, 0, 0);
    fake_control("output device")->deaf = 1;
    CHECK(dac_guard_suspend() == -1);
    left(0, 0, 0);
    fake_card_gone = 1;
    CHECK(dac_guard_suspend() == -1);
    fake_card_gone = 0;
    CHECK(dac_guard_suspend() == 0);
}

/* The table that is being written comes through in time. */
static void *drain_soon(void *arg) {
    (void)arg;
    usleep(150000);
    drain();
    return NULL;
}
static void c_suspend_in_time(void) {
    pthread_t t;
    prepare_begin();
    until_marked();
    if (pthread_create(&t, NULL, drain_soon, NULL) != 0) exit(2);
    QUICK(CHECK(dac_guard_suspend() == 0));
    CHECK(prepare_end() == -1);
    pthread_join(t, NULL);
    CHECK(silent() && !dac_guard_stuck());
    PLAYS();            /* and nobody is told to give up any more */
}

/* It does not: no sleep, soon said, now and for ever. */
static void c_suspend_hangs(void) {
    prepare_begin();
    until_marked();
    QUICK(CHECK(dac_guard_suspend() == -1));
    CHECK(prepare_end() == -1);
    CHECK(because("cannot turn") && !dac_guard_stuck());
    usleep((DAC_GUARD_TIMEOUT_MS + 200) * 1000);
    int writes = fake_writes;
    QUICK(CHECK(dac_guard_stuck()));
    long own = fake_slept_ms();
    QUICK(CHECK(dac_guard_suspend() == -1));
    CHECK(fake_slept_ms() == own);      /* does not wait again */
    CHECK(because("stuck") && MESSAGE("DAC_STUCK"));
    CHECK(fake_writes == writes);
}

/* A new daemon, and the table of the last one is still on its way. */
static void c_start_old_table(void) {
    CHECK(marked());
    QUICK({
        dac_guard_start();
        CHECK(!dac_guard_stuck());
        CHECK(dac_guard_suspend() == -1);
    });
    CHECK(because("cannot turn") && MESSAGE("DAC_REFUSED"));
    usleep((DAC_GUARD_TIMEOUT_MS + 200) * 1000);
    QUICK({
        CHECK(dac_guard_stuck());
        CHECK(dac_guard_suspend() == -1 && MESSAGE("DAC_STUCK"));
        CHECK(dac_guard_prepare() == -1);
    });
    CHECK(fake_writes == 0 && fake_ctl_handles == 0);
}

/* The same, but it ends: the codec counts again, also later. */
static void c_start_old_table_ends(void) {
    put(MARK, "", 0);
    dac_guard_start();
    CHECK(because("cannot turn") && fake_writes == 0);
    unlink(MARK);
    usleep((DAC_GUARD_TIMEOUT_MS + 200) * 1000);
    CHECK(!dac_guard_stuck() && dac_guard_suspend() == 0);
    PLAYS();
    CHECK(!dac_guard_stuck());
}

/* Later it writes a table itself, which is not the old one, however late it is.
 * And the device sleeps before that table is there: it does not count any more. */
static void c_own_table_later(void) {
    put(MARK, "", 0);
    dac_guard_start();
    unlink(MARK);
    usleep((DAC_GUARD_TIMEOUT_MS + 200) * 1000);
    prepare_begin();
    until_marked();
    CHECK(!dac_guard_stuck());
    sleeps(3000, 0);
    drain();
    CHECK(prepare_end() == 0 && dac_guard_armed() && !dac_guard_stuck());
    CHECK(dac_guard_unmute() == -1 && because("slept") && silent());
    PLAYS();
}

/* The main loop does not wait while somebody else turns the output off. */
static void *suspend_thread(void *arg) {
    CHECK(dac_guard_suspend() == -1);
    return arg;
}
static void c_poll_waits_for_nobody(void) {
    int in_time = 0;
    for (int i = 0; i < 3 && !in_time; i++) {   /* the computer may be slow */
        pthread_t t;
        CHECK(play() == 0);
        put(MARK, "", 0);           /* suspend waits for that, up to a fifth of the limit */
        if (pthread_create(&t, NULL, suspend_thread, NULL) != 0) exit(2);
        usleep(100000);
        sleeps(3000, 0);
        dac_guard_poll();
        in_time = dac_guard_reason()[0] == 0;   /* suspend has not come to its end */
        pthread_join(t, NULL);
        CHECK(because("cannot turn"));
        unlink(MARK);
        stop();
        CHECK(silent());
    }
    CHECK(in_time);
}

/* It slept, and before the main loop has the lock, somebody else has closed the
 * output and opened it again: that one did not sleep and goes on. */
static void closed_and_opened(void) {
    stop();
    CHECK(play() == 0);
}
static void c_poll_too_late(void) {
    CHECK(play() == 0);
    sleeps(3000, 0);
    fake_wake();
    fake_before_trylock = closed_and_opened;
    dac_guard_poll();
    CHECK(!fake_before_trylock);
    CHECK(dac_guard_ok() && fake_value("output device") == HEADPHONE);
    stop();
    CHECK(silent());
}

/* Turned off with the handle from before it was gone. */
static void c_card_back(void) {
    CHECK(play() == 0);
    fake_card_gone = 1;
    snd_ctl_t *none;
    CHECK(snd_ctl_open(&none, "hw:0", 0) < 0);
    fake_card_gone = 0;
    dac_guard_close();
    CHECK(silent() && !because("cannot turn") && fake_ctl_handles == 1);
    stop();
    PLAYS();
}

/* One thread plays, one sleeps, the main loop and the volume keys go on.  What
 * dac_rule.h says holds, and in the end the output is off. */
static atomic_int g_go;
static void *sleeper_thread(void *arg) {
    (void)arg;
    while (atomic_load(&g_go)) {
        fake_sleep(1000, 1, NULL);
        usleep(3000);
        fake_wake();
        usleep(150000);
    }
    return NULL;
}
static void *poll_thread(void *arg) {
    (void)arg;
    for (int i = 0; atomic_load(&g_go); i++) {
        dac_guard_poll();
        dac_guard_set_volume(i % 20);
        if (i % 500 == 499) (void)dac_guard_suspend();
        (void)dac_guard_stuck();
        usleep(500);
    }
    return NULL;
}
static void c_sleep_threads(void) {
    pthread_t a, b;
    atomic_store(&g_go, 1);
    if (pthread_create(&a, NULL, sleeper_thread, NULL) || pthread_create(&b, NULL, poll_thread, NULL)) exit(2);
    static const int32_t none[2 * 64];
    int opened = 0;
    for (int i = 0; i < 60; i++) {
        snd_pcm_hw_params_t *hw;
        snd_pcm_hw_params_alloca(&hw);
        if (dac_guard_prepare() == 0 && dac_guard_armed() &&
            snd_pcm_open(&g_pcm, DAC_GUARD_PCM, SND_PCM_STREAM_PLAYBACK, 0) == 0) {
            (void)snd_pcm_hw_params(g_pcm, hw);
            (void)snd_pcm_prepare(g_pcm);
            if (dac_guard_unmute() == 0) {
                opened++;
                for (int k = 0; k < 20 && dac_guard_ok(); k++) {
                    (void)snd_pcm_writei(g_pcm, none, 64);
                    (void)snd_pcm_wait(g_pcm, 20);
                    usleep(500);
                }
            }
        }
        stop();
    }
    atomic_store(&g_go, 0);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    CHECK(opened > 0);
    dac_guard_close();
    fake_wake();
    CHECK(silent());
}

int main(int argc, char **argv) {
    rule_begin(argc, argv);
    run("sha256", c_sha256, FRESH);
    run("good tables", c_good, FRESH);
    run("not prepared", c_not_prepared, FRESH);
    run("a control goes away", c_control_goes, FRESH);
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
    run("cancel counts", c_cancel_counts, FRESH);
    run("message", c_message, FRESH);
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
    run("sleep", c_sleep_unnoticed, FRESH);
    run("sleep while it is opened", c_sleep_while_opening, FRESH);
    run("sleep, then the volume", c_sleep_volume, FRESH);
    run("clock", c_clock, FRESH);
    run("start", c_start, FRESH);
    run("start, cannot be muted", c_start_not_muted, FRESH);
    run("falls asleep in between", c_nap, FRESH);
    run("suspend", c_suspend, FRESH);
    files_fresh();
    pipe_instead(PROC_OVT);
    run("suspend, the table in time", c_suspend_in_time, KEEP);
    close(g_reader);
    files_fresh();
    pipe_instead(PROC_OVT);
    run("suspend, the codec hangs", c_suspend_hangs, KEEP);
    run("start while it hangs", c_start_old_table, KEEP);
    close(g_reader);
    run("start, the old table ends", c_start_old_table_ends, FRESH);
    files_fresh();
    pipe_instead(PROC_OVT);
    run("start, then a table of its own", c_own_table_later, KEEP);
    close(g_reader);
    run("poll waits for nobody", c_poll_waits_for_nobody, FRESH);
    run("poll too late", c_poll_too_late, FRESH);
    run("card back", c_card_back, FRESH);
    run("sleep and threads", c_sleep_threads, FRESH);
    return rule_end("dac_guard_test");
}
