/* out_guard_test.c - the real out_alsa.c of NW-A55 behind dac_guard.c.
 *
 *   make out-guard-test DEVICE=a55
 *
 * Every way through opening, playing and closing, with the made-up codec and
 * PCM of fake_alsa/.  The main rule, checked in every case, is in dac_rule.h;
 * dac_guard.c alone is tested in dac_guard_test.c.
 *
 * The codec forgets its tables whenever the PCM is closed: an opening that does
 * not write them again breaks the rule. */
#define _GNU_SOURCE
#include "tests/dac_rule.h"
#include "daemon/audio/engine.h"

/* What is counted, or happens in between, around the calls of out_alsa.c. */
static atomic_int g_prepares;
static int g_close_after_prepare;   /* somebody else turns the output off */
static int test_prepare(void) {
    atomic_fetch_add(&g_prepares, 1);
    int rc = dac_guard_prepare();
    if (rc == 0) atomic_fetch_add(&g->written, 1);
    if (rc == 0 && g_close_after_prepare > 0) {
        g_close_after_prepare--;
        dac_guard_close();
    }
    return rc;
}
#define dac_guard_prepare test_prepare
#include "daemon/audio/out_alsa.c"
#undef dac_guard_prepare

/* The rest of the player. */
AudioEngine g_eng = { .pcm_device = "hw:0,0" };
int audio_clamp_volume(int v) { return v < 0 ? 0 : v > 40 ? 40 : v; }
int audio_settings_mono(void) { return 0; }
int audio_settings_balance(void) { return 0; }

#define OPS (&audio_out_ops)
#define CHUNK 441
static int32_t g_chunk[2 * CHUNK];

/* What the device was asked, in this order: one letter each. */
static char g_seen[256];
static void see(const char *what, const char *name, long value) {
    static const struct { const char *what; char c; } k[] = {
        { "pcm_open", 'o' }, { "pcm_hw_params", 'h' }, { "pcm_prepare", 'p' }, { "pcm_start", 's' },
        { "pcm_writei", 'w' }, { "pcm_pause", 'P' }, { "pcm_drain", 'd' }, { "pcm_drop", 'x' },
        { "pcm_close", 'c' },
    };
    size_t n = strlen(g_seen);
    char c = 0;
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
        if (!strcmp(what, k[i].what)) c = k[i].c;
    if (!strcmp(what, "write") && !strcmp(name, "output device")) c = value ? '1' : '0';
    /* Once for the same thing again and again. */
    if (c && n + 1 < sizeof(g_seen) && (n == 0 || g_seen[n - 1] != c)) g_seen[n] = c;
    watch(what, name, value);
    if (c == 'c') wipe();
}
static int seen(const char *order) {
    int ok = !strcmp(g_seen, order);
    if (!ok) printf("seen %s, expected %s\n", g_seen, order);
    memset(g_seen, 0, sizeof(g_seen));
    return ok;
}

static int silent(void) { return fake_value("output device") == 0 && !dac_guard_ok() && !dac_guard_armed(); }
static int because(const char *part) { return strstr(dac_guard_reason(), part) != NULL; }
static int closed(void) { return silent() && !fake_pcm_open && !g_pcm && !g_scratch; }

static int open_as(int bits) {
    OutputSpec spec = { 44100, 2, bits };
    g_prepares = 0;
    return OPS->open(&spec);
}
static ssize_t put_chunk(void) { return OPS->write(g_chunk, CHUNK); }

static void break_call(const char *call, int after, int times, int rc) {
    fake_out.fail = call;
    fake_out.after = after;
    fake_out.times = times;
    fake_out.rc = rc;
}

static void plays_at(int line) {
    int before = g_samples;
    fake_out.fail = NULL;
    check(open_as(24) == 0 && g_prepares == 1, line, "opens at once");
    check(dac_guard_ok() && fake_value("output device") == HEADPHONE, line, "headphone");
    check(put_chunk() == CHUNK && g_samples == before + CHUNK, line, "takes samples");
    OPS->close(0);
    check(closed(), line, "closed and silent");
}
#define PLAYS() plays_at(__LINE__)

/* ---- cases --------------------------------------------------------------- */
static void c_order(void) {
    CHECK(OPS->volume_table_ready() == 0 && fake_writes == 0 && seen(""));
    CHECK(OPS->device_settable());
    OPS->mixer_prepare(0);
    OPS->refresh_mixer();
    CHECK(put_chunk() == -1 && OPS->start() == -1 && OPS->prepare() == -1 && OPS->pause(1) == -1);
    OPS->close(0);
    OPS->close(1);
    CHECK(fake_writes == 0 && seen(""));

    CHECK(open_as(24) == 0);
    CHECK(seen("0ohp1"));       /* no sample, no start */
    CHECK(g_samples == 0 && g_sess.spec.bits == 24 && g_sess.spec.rate == 44100);
    CHECK(!OPS->device_settable());
    CHECK(OPS->start() == 0 && put_chunk() == CHUNK && put_chunk() == CHUNK);
    CHECK(OPS->delay_frames() == 2 * CHUNK);
    CHECK(OPS->pause(1) == 0 && fake_out.paused == 1 && OPS->pause(0) == 0 && fake_out.paused == 0);
    CHECK(OPS->drop() == 0 && OPS->prepare() == 0 && put_chunk() == CHUNK);
    CHECK(seen("swPxpw"));
    OPS->close(0);
    CHECK(seen("0xc") && closed());

    /* To the end of the last sample, and only then off. */
    CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
    memset(g_seen, 0, sizeof(g_seen));
    OPS->close(1);
    CHECK(fake_out.drained == 1 && seen("d0c") && closed());
    /* It never ends: not longer than 2 s of its time. */
    CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
    fake_out.stands_still = 1;
    memset(g_seen, 0, sizeof(g_seen));
    OPS->close(1);
    fake_out.stands_still = 0;
    CHECK(fake_out.drained == 1 && seen("dx0c") && closed());
    /* Already off: nothing to wait for. */
    CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
    dac_guard_close();
    memset(g_seen, 0, sizeof(g_seen));
    OPS->close(1);
    CHECK(seen("0xc") && closed());
}

static void c_formats(void) {
    static const struct { int bits, only_s16, format, got, last; } k[] = {
        { 16, 0, SND_PCM_FORMAT_S16_LE, 16, 0x1234 }, { 24, 0, SND_PCM_FORMAT_S24_LE, 24, 0x123456 },
        { 32, 0, SND_PCM_FORMAT_S32_LE, 32, 0x12345678 }, { 24, 1, SND_PCM_FORMAT_S16_LE, 16, 0x1234 },
        { 32, 1, SND_PCM_FORMAT_S16_LE, 16, 0x1234 },
    };
    g_chunk[0] = 0x12345678;
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        OutputSpec spec = { 96000, 2, k[i].bits };
        fake_out.only_s16 = k[i].only_s16;
        CHECK(OPS->open(&spec) == 0 && spec.bits == k[i].got && spec.rate == 96000);
        CHECK(fake_out.format == (int)k[i].format && fake_out.rate == 96000 && fake_out.channels == 2);
        CHECK(put_chunk() == CHUNK);
        CHECK(fake_out.last >> 1 == k[i].last >> 1);
        OPS->close(0);
        CHECK(closed());
    }
}

/* Open already: the same output, or none if it is not good any more. */
static void c_twice(void) {
    CHECK(open_as(24) == 0 && open_as(24) == 0 && g_prepares == 0);
    dac_guard_close();
    CHECK(open_as(24) == -1 && g_prepares == 0 && fake_out.opened == 1);
    CHECK(put_chunk() == -1);
    OPS->close(0);
    CHECK(closed());
    PLAYS();
}

/* Nothing but hw:0,0, and nobody is even asked. */
static void c_other_device(void) {
    static const char *const k[] = { "", "hw:0", "hw:0,1", "hw:0,2", "hw:0,3", "hw:1,0", "plughw:0,0", "default",
                                     "hw:0,0,0", "bluealsa:DEV=00:11:22:33:44:55,PROFILE=a2dp" };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        snprintf(g_eng.pcm_device, sizeof(g_eng.pcm_device), "%s", k[i]);
        for (g_eng.bt_output = 0; g_eng.bt_output < 2; g_eng.bt_output++)
            CHECK(open_as(24) == -1 && g_prepares == 0 && put_chunk() == -1);
    }
    CHECK(fake_writes == 0 && fake_out.opened == 0 && untouched() && seen(""));
    g_eng.bt_output = 0;
    snprintf(g_eng.pcm_device, sizeof(g_eng.pcm_device), "hw:0,0");
    PLAYS();
}

/* No table: once, not again in another format. */
static void c_no_table(void) {
    unlink(OVT);
    CHECK(open_as(32) == -1 && g_prepares == 1 && because("volume table"));
    CHECK(closed() && untouched() && fake_out.opened == 0 && put_chunk() == -1);
    OPS->close(1);
    CHECK(closed());
    put(OVT, ovt, OVT_SIZE);
    PLAYS();
}

/* Every step of opening fails. */
static void c_open_fails(void) {
    static const char *const k[] = {
        "open", "hw_params_any", "hw_params_set_access", "hw_params_set_channels", "hw_params_set_rate",
        "hw_params_set_format", "hw_params", "sw_params_current", "sw_params", "prepare",
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        int before = g_headphone;
        /* Always: both formats were tried, or the only one. */
        for (int bits = 16; bits <= 32; bits += 8) {
            break_call(k[i], 0, 1000, -EIO);
            CHECK(open_as(bits) == -1 && g_prepares == (bits > 16 ? 2 : 1));
            CHECK(closed() && put_chunk() == -1);
        }
        CHECK(g_headphone == before && g_samples == 0);
        /* Once: S16 goes through the whole order again. */
        OutputSpec spec = { 44100, 2, 24 };
        break_call(k[i], 0, 1, -EIO);
        g_prepares = 0;
        CHECK(OPS->open(&spec) == 0 && spec.bits == 16 && g_prepares == 2);
        CHECK(fake_out.format == SND_PCM_FORMAT_S16_LE && g_headphone == before + 1);
        OPS->close(0);
        CHECK(closed());
    }
    /* No format at all. */
    break_call("hw_params_test_format", 0, 1000, -EINVAL);
    CHECK(open_as(24) == -1 && closed());
    PLAYS();
}

/* The driver turns the output on by itself and then opening fails: "off"
 * before the PCM is closed, which watch() checks. */
static void c_fails_while_on(void) {
    struct fake_control *out = fake_control("output device");
    out->then = HEADPHONE;
    out->on_hw_params = 1;
    break_call("sw_params", 0, 1000, -EIO);
    CHECK(open_as(24) == -1);
    CHECK(closed());
}

/* The codec changes while the PCM is opened. */
static void c_changes(void) {
    struct fake_control *amp = fake_control("headphone amp");
    amp->then = 2;
    amp->on_hw_params = 1;
    CHECK(open_as(24) == -1 && g_prepares == 2 && fake_out.opened == 2);    /* once more, not S16 */
    CHECK(closed() && g_headphone == 0 && g_samples == 0 && because("changed"));
    amp->on_hw_params = 0;
    PLAYS();
}

static void watch_and_mend(const char *what, const char *name, long value) {
    see(what, name, value);
    if (!strcmp(what, "pcm_close")) fake_control("headphone amp")->on_hw_params = 0;
}
static void c_changes_once(void) {
    struct fake_control *amp = fake_control("headphone amp");
    OutputSpec spec = { 48000, 2, 32 };
    amp->then = 2;
    amp->on_hw_params = 1;
    fake_watch = watch_and_mend;
    CHECK(OPS->open(&spec) == 0 && g_prepares == 2 && fake_out.opened == 2);
    CHECK(spec.bits == 32 && spec.rate == 48000 && put_chunk() == CHUNK);
    OPS->close(0);
    CHECK(closed());
}

/* Somebody turns the output off between the two (sleep). */
static void c_closed_between(void) {
    g_close_after_prepare = 1;
    CHECK(open_as(24) == 0 && g_prepares == 2 && fake_out.opened == 1);
    CHECK(fake_out.format == SND_PCM_FORMAT_S24_LE);
    OPS->close(0);
    g_close_after_prepare = 1000;
    CHECK(open_as(24) == -1 && g_prepares == 2 && fake_out.opened == 1);
    CHECK(closed());
}

/* ---- errors while it plays ----------------------------------------------- */
static void lost_at(const char *call, int rc, int line) {
    int before, recovered = fake_out.recovered;
    fake_out.fail = NULL;
    check(open_as(24) == 0 && put_chunk() == CHUNK, line, "plays");
    before = g_samples;
    break_call(call, 0, 1, rc);
    check(put_chunk() == -1, line, "an error");
    /* At once, and not when somebody closes it. */
    check(silent() && fake_pcm_open, line, "off, still open");
    check(put_chunk() == -1 && OPS->start() == -1 && OPS->prepare() == -1 && OPS->pause(0) == -1, line, "over");
    check(OPS->delay_frames() == 0, line, "no delay");
    check(g_samples == before && fake_out.recovered == recovered, line, "nothing more");
    OPS->close(1);
    check(closed(), line, "closed");
    PLAYS();
}
#define LOST(call, rc) lost_at(call, rc, __LINE__)

static void c_errors(void) {
    LOST("writei", -EIO);
    LOST("writei", -ENODEV);
    LOST("writei", -EBADFD);
    LOST("writei", -ESTRPIPE);      /* slept: what does the codec still have? */
    LOST("avail_update", -ESTRPIPE);
}

static void c_underrun(void) {
    static const struct { const char *call; int rc; } k[] = {
        { "avail_update", -EPIPE }, { "writei", -EPIPE }, { "writei", -EINTR },
    };
    CHECK(open_as(24) == 0);
    for (int i = 0; i < 3; i++) {
        break_call(k[i].call, 0, 1, k[i].rc);
        CHECK(put_chunk() == CHUNK && fake_out.recovered == i + 1 && OPS->xruns() == i + 1);
        CHECK(dac_guard_ok() && fake_value("output device") == HEADPHONE);
    }
    /* A full queue is no error. */
    for (int i = 0; i < 40; i++) CHECK(put_chunk() > 0);
    CHECK(OPS->xruns() == 3);
    OPS->close(0);
    CHECK(closed());
}

/* Cannot be mended: the first call fails, then the recovery. */
static const char *g_recover_after;
static void watch_and_fail(const char *what, const char *name, long value) {
    see(what, name, value);
    if (g_recover_after && !strcmp(what, "pcm_prepare")) break_call("prepare", 0, 1, -EIO);
}
static void c_no_recovery(void) {
    static const char *const k[] = { "avail_update", "writei" };
    fake_watch = watch_and_fail;
    for (int i = 0; i < 2; i++) {
        g_recover_after = NULL;
        fake_out.fail = NULL;
        CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
        g_recover_after = k[i];
        break_call(k[i], 0, 1, -EPIPE);
        CHECK(put_chunk() == -1 && silent() && fake_pcm_open);
        OPS->close(0);
        CHECK(closed());
    }
}

/* The guard closes it, or a volume that is not taken. */
static void c_guard_lost(void) {
    CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
    int before = g_samples;
    fake_control("master volume")->deaf = 1;
    OPS->hw_volume_set(9, 0);
    fake_control("master volume")->deaf = 0;
    CHECK(silent() && put_chunk() == -1 && g_samples == before);
    OPS->close(0);
    CHECK(closed());
    PLAYS();
}

/* Sleep without a word, before a write: not one sample more, "off" before the
 * PCM is closed, no question to the mixer while it plays. */
static void c_sleep(void) {
    for (int k = 0; k < 6; k++) {
        CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
        int before = g_samples, writes = fake_writes, waiting = k == 1;
        for (int i = 0; i < 20; i++) CHECK(put_chunk() == CHUNK);
        CHECK(fake_writes == writes && (before += 20 * CHUNK) == g_samples);
        if (waiting) CHECK(OPS->pause(1) == 0);
        /* k 2, 3: so short that only the PCM knows. */
        sleeps(k == 2 || k == 3 ? 0 : 2000, k >= 2);
        if (k != 4) fake_wake();
        if (waiting) CHECK(OPS->pause(0) == -1);
        if (k == 3) CHECK(OPS->pause(0) != 0);
        if (k == 5) fake_clock_set(-2000);
        g_headphone = 0;
        memset(g_seen, 0, sizeof(g_seen));
        CHECK(put_chunk() == -1 && g_samples == before);
        CHECK(silent() && fake_out.recovered == 0 && g_headphone == 0);
        CHECK(OPS->start() == -1 && OPS->prepare() == -1 && OPS->delay_frames() == 0);
        CHECK(put_chunk() == -1 && g_samples == before);
        OPS->close(k & 1);
        CHECK(closed());
        fake_reset();
        PLAYS();
    }
}

/* It sleeps when the thread has asked for the last time and is about to write.  If
 * the PCM is SUSPENDED, no sample gets out.  Sony's driver does not do that: then
 * this one write does, and nothing after it. */
static void tells(void) { sleeps(2000, 1); }
static void tells_short(void) { sleeps(0, 1); }
static void tells_nothing(void) { sleeps(2000, 0); }
static void c_sleep_before_write(void) {
    static const fake_hook k[] = { tells, tells_short, tells_nothing };
    for (int i = 0; i < 6; i++) {
        int late = i % 3 == 2 ? CHUNK : 0;
        CHECK(open_as(24) == 0 && put_chunk() == CHUNK);
        int before = g_samples;
        g_headphone = 0;
        atomic_store(&fake_before_write, k[i % 3]);
        CHECK(put_chunk() == (late ? CHUNK : -1));
        CHECK(!fake_before_write && g_samples_then == before && g_samples == before + late);
        if (i > 2) fake_wake();
        CHECK(put_chunk() == -1 && g_samples == before + late);
        CHECK(silent() && fake_out.recovered == 0 && g_headphone == 0);
        OPS->close(0);
        CHECK(closed());
        fake_reset();
        PLAYS();
    }
    /* A full queue that will never move, after sleep that no clock shows. */
    CHECK(open_as(24) == 0);
    fake_out.stands_still = 1;
    while (fake_out.queued + CHUNK <= 4410) CHECK(put_chunk() == CHUNK);
    int before = g_samples;
    sleeps(0, 1);
    CHECK(put_chunk() == -1 && g_samples == before && silent());
    OPS->close(1);
    CHECK(closed());
}

/* ---- volume -------------------------------------------------------------- */
static void c_volume(void) {
    static const struct { int volume, trim; long step; } k[] = {
        { 10, 0, 10 }, { 10, 3, 10 }, { 10, -3, 7 }, { 0, 0, 0 }, { 0, 12, 0 }, { -4, 12, 0 }, { 3, -3, 0 },
        { 3, -9, 0 }, { 1, 0, 1 }, { 39, 9, 39 }, { 40, 0, 40 }, { 41, 0, 40 },
        { 120, 9, 40 }, { 500, 0, 40 }, { 120, -3, 37 },
    };
    CHECK(open_as(24) == 0 && fake_value("master volume") == 5);
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        OPS->hw_volume_set(k[i].volume, k[i].trim);
        CHECK(fake_value("master volume") == k[i].step);
        CHECK(fake_value("output device") == (k[i].step > 0 ? HEADPHONE : 0));
        CHECK(put_chunk() > 0);
    }
    OPS->hw_volume_set(7, 0);
    int writes = fake_writes;
    OPS->hw_volume_raw_set(90);
    OPS->mixer_prepare(0);
    OPS->mixer_prepare(1);
    OPS->refresh_mixer();
    CHECK(OPS->volume_table_ready() == 0);
    CHECK(fake_writes == writes && fake_value("master volume") == 7);
    OPS->close(0);
    /* At 0 it plays into an output that is off. */
    OPS->hw_volume_set(0, 5);
    int before = g_headphone;
    CHECK(open_as(24) == 0 && put_chunk() == CHUNK && g_headphone == before);
    CHECK(fake_value("output device") == 0);
    OPS->close(1);
    CHECK(closed());
}

/* ---- a codec that does not answer ---------------------------------------- */
static atomic_int g_rc, g_done;
static void *open_thread(void *arg) {
    atomic_store(&g_rc, open_as(24));
    atomic_store(&g_done, 1);
    return arg;
}
static void c_hangs(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, open_thread, NULL) != 0) exit(2);
    for (int i = 0; i < 2000 && !marked(); i++) usleep(1000);
    CHECK(marked());
    int writes = fake_writes;
    QUICK(OPS->hw_volume_set(20, 0));
    QUICK(OPS->refresh_mixer());
    QUICK(CHECK(OPS->delay_frames() == 0));
    CHECK(!atomic_load(&g_done) && fake_writes == writes);
    /* Whoever wants to stop it does not wait either. */
    dac_guard_cancel(1);
    QUICK(pthread_join(t, NULL));
    dac_guard_cancel(0);
    CHECK(g_rc == -1 && g_prepares == 1 && fake_out.opened == 0 && because("cancelled"));
    /* Nobody stops it: once 5 s (4 in this test), not once for each format. */
    WAITS(CHECK(open_as(24) == -1));
    CHECK(g_prepares == 1 && fake_out.opened == 0 && because("stuck"));
    QUICK(CHECK(open_as(24) == -1 && g_prepares == 1));
}

/* ---- two threads --------------------------------------------------------- */
static atomic_int g_stop;
static void *other_thread(void *arg) {
    unsigned seed = 11;
    int64_t sleep_at = now_ms() + 30, cancel_at = now_ms() + 100;
    while (!atomic_load(&g_stop)) {
        OPS->hw_volume_set((int)(rand_r(&seed) % 41), 0);
        OPS->refresh_mixer();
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
    int opened = 0, tries = 0;
    alarm(60);
    if (pthread_create(&t, NULL, other_thread, NULL) != 0) exit(2);
    for (int64_t end = now_ms() + 40000; (tries < 60 || opened < 30) && now_ms() < end; tries++) {
        if (open_as(24) == 0) {
            opened++;
            for (int i = 0; i < 50 && put_chunk() >= 0; i++) usleep(100);
        }
        OPS->close(tries & 1);
        CHECK(!fake_pcm_open);
    }
    atomic_store(&g_stop, 1);
    pthread_join(t, NULL);
    CHECK(closed());
    CHECK(opened >= 30 && g_headphone >= 10 && g_samples >= 30 * CHUNK);
    printf("threads: opened %d of %d times, %d frames\n", opened, tries, atomic_load(&g_samples));
}

int main(int argc, char **argv) {
    rule_begin(argc, argv);
    g_watch = see;
    run("order", c_order, FRESH);
    run("formats", c_formats, FRESH);
    run("opened twice", c_twice, FRESH);
    run("another device", c_other_device, FRESH);
    run("no table", c_no_table, FRESH);
    run("opening fails", c_open_fails, FRESH);
    run("fails while the output is on", c_fails_while_on, FRESH);
    run("the codec changes", c_changes, FRESH);
    run("the codec changes once", c_changes_once, FRESH);
    run("closed in between", c_closed_between, FRESH);
    run("errors while it plays", c_errors, FRESH);
    run("underrun", c_underrun, FRESH);
    run("no recovery", c_no_recovery, FRESH);
    run("guard lost", c_guard_lost, FRESH);
    run("sleep", c_sleep, FRESH);
    run("sleep just before a write", c_sleep_before_write, FRESH);
    run("volume", c_volume, FRESH);
    files_fresh();
    pipe_instead(PROC_OVT);
    run("codec hangs", c_hangs, KEEP);
    close(g_reader);
    run("threads", c_threads, FRESH);
    return rule_end("out_guard_test");
}
