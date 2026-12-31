/* audio_guard_test.c - the player of NW-A55 around out_alsa.c and dac_guard.c.
 *
 *   make audio-guard-test DEVICE=a55
 *
 * The real mix.c, volume.c, audio.c, writer.c, decoder.c, sfx.c, playback.c and
 * queue.c with the made-up codec and PCM of fake_alsa/.  Made up here: the
 * files that are played, the library and the settings file.  The main rule,
 * checked in every case, is in dac_rule.h.  The codec forgets its tables
 * whenever the PCM is closed.
 *
 * Nobody who presses a key may wait for a codec that does not answer: OWN_WAIT
 * is half a second. */
#define _GNU_SOURCE
#include "tests/dac_rule.h"
#include "daemon/audio/audio.h"
#include "daemon/audio/audio_settings.h"
#include "daemon/audio/engine.h"
#include "daemon/audio/loudness.h"
#include "daemon/audio/mix.h"
#include "daemon/audio/sfx.h"
#include "daemon/audio/volume_state.h"
#include "daemon/core/playback.h"
#include "daemon/core/queue.h"
#include "daemon/core/route.h"
#include "daemon/core/session.h"
#include "daemon/usbdac/backend.h"
#include "shared/fsutil.h"
#include "shared/pathcfg.h"
#include "shared/wire/sfx_shm.h"

/* Shared with the other players, whose code stays as it is: volume.c reads
 * g_eng.started, one int that audio.c writes under another lock.  Too early or
 * too late, it only decides whether a level is set now or by the next start.
 * And audio_seek() looks without the lock whether there is a path at all, while
 * writer.c may put in the one of the next track: its first byte is a / before
 * and after.  Only that function itself, not what it calls. */
#if defined(__SANITIZE_THREAD__) || defined(TSAN)
const char *__tsan_default_suppressions(void);
const char *__tsan_default_suppressions(void) { return "race:^refresh_output_locked$\nrace:^refresh_level_locked$\nrace_top:^audio_seek$\n"; }
#endif

#undef OWN_WAIT
#define OWN_WAIT 500

static atomic_int g_prepares;       /* attempts to open the output */
static __thread int g_not_cancelled;        /* this thread must never be told to give up */
static int test_prepare(void) {
    atomic_fetch_add(&g_prepares, 1);
    int rc = dac_guard_prepare();
    if (rc == 0) atomic_fetch_add(&g->written, 1);
    else if (g_not_cancelled) CHECK(!strstr(dac_guard_reason(), "cancelled"));
    return rc;
}
/* The lock of out_alsa_guard.h, seen by the cases "... while asked". */
static _Thread_local int t_asks;            /* this thread asks for the delay */
static _Thread_local void (*t_at_lock)(void);       /* what it does before the lock, once */
static atomic_int g_closer_waits;           /* the other one found the lock taken */
static int test_lock(pthread_mutex_t *m) {
    void (*hook)(void) = t_at_lock;
    t_at_lock = NULL;
    if (hook) hook();
    if (t_asks) return pthread_mutex_lock(m);
    if (pthread_mutex_trylock(m) == 0) return 0;
    atomic_store(&g_closer_waits, 1);
    return pthread_mutex_lock(m);
}
#define dac_guard_prepare test_prepare
#define pthread_mutex_lock test_lock
#include "daemon/audio/out_alsa.c"
#undef pthread_mutex_lock
#undef dac_guard_prepare

#define JACK DAC_GUARD_TEST_DIR "/jack"
static FILE *test_fopen(const char *path, const char *mode) {
    return fopen(strstr(path, "cxd3778gf_h2w") ? JACK : path, mode);
}
#define fopen test_fopen
#include "daemon/audio/jack.c"
#undef fopen

#ifdef __APPLE__        /* its shm_open() refuses that flag */
#undef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#include "shared/wire/sfx_shm.c"

/* ---- the rest of the player ---------------------------------------------- */
const AudioOutputOps audio_out_airplay_ops = { 0 };
const char *music_config_dir(void) { return DAC_GUARD_TEST_DIR; }
static atomic_int g_texts_read;      /* only calibration files are read this way */
int fsutil_read_text(const char *path, char *out, size_t cap) { g_texts_read++; return -1; }
int fsutil_write_atomic(const char *path, const void *data, size_t len) { return 0; }
int fsutil_write_atomic_fmt(const char *path, const char *fmt, ...) { return 0; }
int fsutil_mkdir_p(const char *path) { return 0; }
int fsutil_split_kv(char *line, char **key, char **value) {
    char *eq = strchr(line, '=');
    if (!eq) return -1;
    *eq = 0, *key = line, *value = eq + 1;
    (*value)[strcspn(*value, "\n")] = 0;
    return 0;
}
int bt_backend_set_volume(int volume) { return 0; }
int bt_backend_sink_set_volume(int volume) { return 0; }
int bt_backend_sink_set_avrcp_level(int level) { return 0; }
int airplay_backend_set_volume(int volume) { return 0; }
int loudness_request(const char *path) { return 0; }
int loudness_lookup(const char *path, double *lufs) { return -1; }
void session_save(PlayerCore *core) {}

/* Tracks: 0 and 1 follow each other without a gap, 2 has another rate; these
 * last 3 s, the others long enough for any case. */
enum { A44, B44, C48, LONG44, LONG48, TRACKS };
static LibraryTrack g_track[TRACKS] = {
    [A44] = { .path = "/m/a", .title = "a", .sample_rate = 44100, .duration = 3 },
    [B44] = { .path = "/m/b", .title = "b", .sample_rate = 44100, .duration = 3 },
    [C48] = { .path = "/m/c", .title = "c", .sample_rate = 48000, .duration = 3 },
    [LONG44] = { .path = "/m/long44", .title = "long44", .sample_rate = 44100, .duration = 3600 },
    [LONG48] = { .path = "/m/long48", .title = "long48", .sample_rate = 48000, .duration = 3600 },
};
int library_count(void) { return TRACKS; }
int library_visible_count(void) { return TRACKS; }
const LibraryTrack *library_get(int i) { return i >= 0 && i < TRACKS ? &g_track[i] : NULL; }
int library_find_path(const char *path) {
    for (int i = 0; i < TRACKS; i++)
        if (!strcmp(path, g_track[i].path)) return i;
    return -1;
}

typedef struct { MediaDecoder d; long at, end; } Decoder;
static int dec_read(MediaDecoder *d, int32_t *dst, int max) {
    Decoder *t = (Decoder *)d;
    int n = t->end - t->at < max ? (int)(t->end - t->at) : max;
    usleep(1000);       /* the queue of the PCM takes no time by itself */
    for (int i = 0; i < n * 2; i++) dst[i] = 1 << 24;
    t->at += n;
    return n;
}
static int dec_seek(MediaDecoder *d, double seconds) {
    ((Decoder *)d)->at = (long)(seconds * d->rate);
    return 0;
}
static void dec_close(MediaDecoder *d) { free(d); }
MediaDecoder *media_decode_open(const char *path, double start) {
    int i = library_find_path(path);
    Decoder *t = i < 0 ? NULL : (Decoder *)calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->d = (MediaDecoder){ g_track[i].sample_rate, 2, 24, NULL, dec_read, dec_seek, dec_close };
    t->end = i < LONG44 ? t->d.rate * 3L : t->d.rate * 3600L;
    dec_seek(&t->d, start);
    return &t->d;
}
MediaDecoder *media_decode_open_tone(int rate, double freq_hz, double dbfs) { return NULL; }

/* ---- what the codec saw --------------------------------------------------- */
static pthread_mutex_t g_seen_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_seen[512];            /* one letter each, not the same one twice */
static int g_rates[16], g_rate_count;       /* samples came at these rates */
static atomic_int g_jack_asked, g_pcm_closed;
static void (*g_at_headphone)(void);        /* while the output is switched on */
static _Atomic(fake_hook) g_at_close;      /* inside snd_pcm_close() */

static _Atomic(const char *) g_break;      /* this call fails once */

static void see(const char *what, const char *name, long value) {
    static const struct { const char *what; char c; } k[] = {
        { "pcm_open", 'o' }, { "pcm_hw_params", 'h' }, { "pcm_prepare", 'p' }, { "pcm_writei", 'w' },
        { "pcm_pause", 'P' }, { "pcm_drain", 'd' }, { "pcm_drop", 'x' }, { "pcm_close", 'c' },
    };
    char c = 0;
    const char *call = atomic_exchange(&g_break, NULL);
    if (call) {
        fake_out.after = 0;
        fake_out.times = 1;
        fake_out.rc = -EIO;
        fake_out.fail = call;
    }
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
        if (!strcmp(what, k[i].what)) c = k[i].c;
    if (!strcmp(what, "write") && !strcmp(name, "output device")) c = value ? '1' : '0';
    if (!strncmp(name, "jack status", 11)) atomic_fetch_add(&g_jack_asked, 1);
    pthread_mutex_lock(&g_seen_mu);
    size_t n = strlen(g_seen);
    if (c && n + 1 < sizeof(g_seen) && (n == 0 || g_seen[n - 1] != c)) g_seen[n] = c;
    if (c == 'w' && g_rate_count < 16 && (g_rate_count == 0 || g_rates[g_rate_count - 1] != fake_out.rate))
        g_rates[g_rate_count++] = fake_out.rate;
    pthread_mutex_unlock(&g_seen_mu);
    watch(what, name, value);
    fake_hook at_close = c == 'c' ? atomic_load(&g_at_close) : NULL;
    if (at_close) at_close();
    if (c == 'c') wipe();
    if (c == 'c') atomic_fetch_add(&g_pcm_closed, 1);
    if (c == '1' && g_at_headphone) g_at_headphone();
}
static void seen_reset(void) {
    pthread_mutex_lock(&g_seen_mu);
    memset(g_seen, 0, sizeof(g_seen));
    g_rate_count = 0;
    pthread_mutex_unlock(&g_seen_mu);
}
static int seen(const char *part) {
    pthread_mutex_lock(&g_seen_mu);
    int ok = strstr(g_seen, part) != NULL;
    if (!ok) printf("seen %s, not %s\n", g_seen, part);
    pthread_mutex_unlock(&g_seen_mu);
    return ok;
}
static int rates_were(int first, int second) {
    pthread_mutex_lock(&g_seen_mu);
    int ok = g_rate_count == 2 && g_rates[0] == first && g_rates[1] == second;
    pthread_mutex_unlock(&g_seen_mu);
    return ok;
}

/* ---- helpers ------------------------------------------------------------- */
static PlayerCore g_core;
static int g_toasts;
static char g_toast[64];
static void on_toast(void *ctx, const char *text) {
    g_toasts++;
    snprintf(g_toast, sizeof(g_toast), "%s", text);
}
static void core_new(void) {
    static const PlayerCoreHooks hooks = { .toast = on_toast };
    player_core_init(&g_core);
    core_set_hooks(&g_core, &hooks);
    core_boot(&g_core, 5);
    core_queue_sync_library(&g_core);
}

/* As the daemon does, until the condition holds; says whether it did. */
#define TICK_UNTIL(x, ms) ({ \
    int64_t end_ = now_ms() + (ms); \
    int ok_ = 0; \
    while (!(ok_ = !!(x)) && now_ms() < end_) { core_tick_audio(&g_core); usleep(2000); } \
    ok_; })
#define UNTIL(x, ms) ({ \
    int64_t end_ = now_ms() + (ms); \
    int ok_ = 0; \
    while (!(ok_ = !!(x)) && now_ms() < end_) usleep(1000); \
    ok_; })
#define TICK_FOR(ms) ((void)TICK_UNTIL(0, ms))

static int off(void) { return fake_value("output device") == 0 && !dac_guard_ok() && !dac_guard_armed(); }
/* Only while no thread has the output. */
static int closed(void) { return off() && !fake_pcm_open && !g_pcm && !g_scratch && !fake_stale; }
static int samples_come(void) {
    int before = g_samples;
    return UNTIL(g_samples > before + 4410, 5000) && dac_guard_ok();
}
static void no_table(void) { unlink(OVT); }
static void table_back(void) { put(OVT, ovt, OVT_SIZE); }
/* The next call after the next event: fake_out is written under its lock. */
static void break_pcm(const char *call) { atomic_store(&g_break, call); }
/* The process that writes the table has the pipe open. */
static void until_marked(void) {
    char c;
    CHECK(UNTIL(read(g_reader, &c, 1) == 1, 5000) && marked());
}
/* The process that writes the table stays with the pipe; the next one finds a
 * file again. */
static void file_again(void) {
    unlink(PROC_OVT);
    put(PROC_OVT, "", 0);
}
static void pipe_goes_on(void) {
    char buf[4096];
    for (int64_t end = now_ms() + 5000; marked() && now_ms() < end;)
        if (read(g_reader, buf, sizeof(buf)) <= 0) usleep(1000);
}
static int closes_at_once(void) {
    QUICK(audio_stop());
    return closed();
}

/* ---- playing ------------------------------------------------------------- */
static void c_playlist(void) {
    core_new();
    core_play_index(&g_core, A44);
    CHECK(TICK_UNTIL(g_core.playback.song == B44, 5000));
    CHECK(g_prepares == 1 && g_pcm_closed == 0);        /* no gap */
    CHECK(TICK_UNTIL(g_core.playback.song == C48, 5000));
    CHECK(TICK_UNTIL(g_prepares == 2 && g_samples > 2 * 132300 + 2000, 5000));
    CHECK(TICK_UNTIL(g_core.playback.song == LONG44, 5000));
    CHECK(samples_come() && g_prepares == 3 && g_toasts == 0);
    core_stop(&g_core);
    CHECK(closed() && seen("wd0c0ohp1w"));
    CHECK(g_samples >= 2 * 132300 + 144000 + 4410);
}

/* Another rate while it plays: off in between, and everything again. */
static void c_rate(void) {
    static const struct { int from, to; } k[] = { { LONG44, LONG48 }, { LONG48, LONG44 } };
    core_new();
    for (int i = 0; i < 2; i++) {
        core_play_index(&g_core, k[i].from);
        CHECK(samples_come());
        seen_reset();
        CHECK(samples_come());
        g_prepares = 0;
        core_play_index(&g_core, k[i].to);
        CHECK(samples_come() && g_prepares == 1);
        CHECK(seen("w0xc0ohp1w"));
        CHECK(rates_were(g_track[k[i].from].sample_rate, g_track[k[i].to].sample_rate));
        CHECK(g_core.playback.song == k[i].to && g_toasts == 0);
        core_stop(&g_core);
        CHECK(closed());
    }
}

/* No table: this track, one message, nothing by itself.  Then Play again. */
static void c_refused(void) {
    core_new();
    no_table();
    core_play_index(&g_core, A44);
    CHECK(TICK_UNTIL(!g_core.playback.playing, 5000));
    TICK_FOR(300);
    CHECK(g_core.playback.song == A44 && g_core.queue.order_pos == 0 && !g_core.playback.playing);
    CHECK(g_prepares == 1 && g_toasts == 1 && !strcmp(g_toast, "@i18n:DAC_NO_TABLE"));
    CHECK(g_samples == 0 && untouched());
    /* Play once more, still without it: one more of each. */
    core_toggle_play(&g_core);
    CHECK(TICK_UNTIL(!g_core.playback.playing, 5000));
    TICK_FOR(300);
    CHECK(g_core.playback.song == A44 && g_prepares == 2 && g_toasts == 2 && g_samples == 0);
    CHECK(closes_at_once());
    /* Now it is good.  Nobody restarts the player. */
    table_back();
    core_toggle_play(&g_core);
    CHECK(g_core.playback.playing);
    CHECK(TICK_UNTIL(g_core.playback.song == B44, 5000));
    CHECK(g_prepares == 3 && g_toasts == 2 && g_samples > 0);
    /* It disappears in the middle of the list, before the output opens again. */
    no_table();
    CHECK(TICK_UNTIL(g_core.playback.song == C48 && !g_core.playback.playing, 5000));
    int before = g_samples;
    TICK_FOR(300);
    CHECK(g_core.playback.song == C48 && g_prepares == 4 && g_toasts == 3 && g_samples == before);
    table_back();
    core_toggle_play(&g_core);
    CHECK(TICK_UNTIL(g_core.playback.song == LONG44, 5000));
    CHECK(samples_come() && g_toasts == 3);
    core_stop(&g_core);
    CHECK(closed());
}

/* An error while it plays is the same: this track, one message. */
static void c_error(void) {
    core_new();
    core_play_index(&g_core, LONG44);
    CHECK(samples_come());
    break_pcm("writei");
    CHECK(TICK_UNTIL(!g_core.playback.playing, 5000));
    TICK_FOR(200);
    CHECK(g_core.playback.song == LONG44 && g_prepares == 1 && g_toasts == 1);
    CHECK(!strcmp(g_toast, "@i18n:PLAY_OUT_INTERRUPTED") && off());
    core_toggle_play(&g_core);
    CHECK(samples_come() && g_prepares == 2 && g_core.playback.song == LONG44);
    core_stop(&g_core);
    CHECK(closed());
}

/* The writer is already in the next track when it comes to an error, and nobody
 * has looked in between: the track of before stays, paused. */
static void c_error_next(void) {
    core_new();
    core_play_index(&g_core, A44);
    CHECK(UNTIL(g_samples > 4 * 44100, 10000) && g_prepares == 1);
    break_pcm("writei");
    CHECK(UNTIL(audio_output_error(), 5000));
    TICK_FOR(200);
    CHECK(g_core.playback.song == A44 && !g_core.playback.playing && g_toasts == 1);
    CHECK(g_prepares == 1 && off());
    core_stop(&g_core);
    CHECK(closed());
}

static void c_pause(void) {
    core_new();
    core_play_index(&g_core, LONG44);
    CHECK(samples_come());
    /* The PCM stays open: nothing to do again. */
    core_toggle_play(&g_core);
    CHECK(audio_pause_wait(2000) == 0);
    usleep(20000);
    int before = g_samples, on = g_headphone;
    TICK_FOR(100);
    CHECK(g_samples == before && dac_guard_ok() && g_pcm_closed == 0);
    core_toggle_play(&g_core);
    CHECK(samples_come() && g_prepares == 1 && g_headphone == on);
    /* The PCM cannot pause: its queue is thrown away, but it stays open. */
    break_pcm("pause");
    core_toggle_play(&g_core);
    CHECK(audio_pause_wait(2000) == 0);
    core_toggle_play(&g_core);
    CHECK(samples_come() && g_prepares == 1 && g_pcm_closed == 0);

    /* The pause of a player that goes to sleep closes it. */
    core_suspend_audio(&g_core);
    CHECK(closed() && !g_core.playback.playing && g_pcm_closed == 1);
    int elapsed = g_core.playback.elapsed;
    seen_reset();
    core_toggle_play(&g_core);
    CHECK(samples_come() && g_prepares == 2 && seen("0ohp1w"));
    TICK_FOR(50);
    CHECK(g_core.playback.elapsed >= elapsed && g_toasts == 0);
    /* The same with a pause before it. */
    core_toggle_play(&g_core);
    CHECK(audio_pause_wait(2000) == 0);
    core_suspend_audio(&g_core);
    CHECK(closed());
    seen_reset();
    core_toggle_play(&g_core);
    CHECK(samples_come() && g_prepares == 3 && seen("0ohp1w"));

    /* Somebody else turned the output off meanwhile. */
    core_toggle_play(&g_core);
    CHECK(audio_pause_wait(2000) == 0);
    dac_guard_close();
    before = g_samples;
    seen_reset();
    core_toggle_play(&g_core);
    CHECK(TICK_UNTIL(!g_core.playback.playing, 5000));
    CHECK(g_samples == before && off() && g_toasts == 1 && g_core.playback.song == LONG44);
    core_toggle_play(&g_core);
    CHECK(samples_come() && g_prepares == 4 && g_toasts == 1 && seen("0ohp1w"));
    core_stop(&g_core);
    CHECK(closed());
}

/* ---- a codec that does not answer ---------------------------------------- */
static void c_hangs(void) {
    core_new();
    core_play_index(&g_core, LONG44);
    until_marked();
    int writes = fake_writes, asked = g_jack_asked;
    QUICK(audio_set_volume(20));
    QUICK(CHECK(audio_volume_snapshot() == 20));
    QUICK(audio_refresh_output());
    QUICK(CHECK(jack_route_read() == JACK_ROUTE_SE && jack_state_read() == JACK_STATE_PLUGGED));
    QUICK(CHECK(audio_position_seconds() == 0.0));
    QUICK(CHECK(mix_is_open() == 0 && audio_output_device_busy()));
    QUICK(core_tick_audio(&g_core));
    QUICK(core_toggle_play(&g_core));
    QUICK(core_toggle_play(&g_core));
    QUICK(core_tick_audio(&g_core));
    CHECK(marked() && g_prepares == 1 && fake_writes == writes && g_jack_asked == asked);
    CHECK(g_toasts == 0 && g_core.playback.playing);
    QUICK(core_stop(&g_core));
    CHECK(closed() && g_toasts == 0);
    /* The table is still on its way when the player ends. */
    core_play_index(&g_core, LONG48);
    usleep(50000);
    QUICK(audio_stop(); audio_sfx_close(); mix_close());
    CHECK(closed() && fake_out.opened == 0);
    /* Nobody stops it: after the time limit, once. */
    g_prepares = 0;
    core_play_index(&g_core, LONG44);
    CHECK(TICK_UNTIL(!g_core.playback.playing, 4 * DAC_GUARD_TIMEOUT_MS));
    TICK_FOR(100);
    CHECK(g_prepares == 1 && g_toasts == 1 && !strcmp(g_toast, "@i18n:DAC_STUCK"));
    CHECK(closes_at_once());
}

/* Stop while the table is written, and Play: waits for the end of it. */
static void c_play_after_cancel(void) {
    core_new();
    core_play_index(&g_core, LONG44);
    until_marked();
    file_again();
    QUICK(core_stop(&g_core));
    QUICK(core_play_index(&g_core, LONG48));
    TICK_FOR(200);
    CHECK(g_core.playback.playing && g_prepares == 2 && fake_out.opened == 0);
    pipe_goes_on();
    CHECK(TICK_UNTIL(g_samples > 4800, 5000));
    CHECK(g_toasts == 0 && g_core.playback.playing && g_core.playback.song == LONG48);
    core_stop(&g_core);
    CHECK(closed());
}

static void c_stop_and_play(void) {
    unsigned seed = 5;
    for (int i = 0; i < 5; i++) QUICK(audio_stop());
    CHECK(fake_writes == 0 && g_prepares == 0);
    for (int i = 0; i < 100; i++) {
        CHECK(audio_start(g_track[i & 1 ? LONG44 : LONG48].path) == 0);
        usleep(rand_r(&seed) % 4000);
        if (i % 3 == 0) audio_pause();
        QUICK(audio_stop());
        CHECK(closed());
        if (i % 10 == 0) audio_stop();
    }
    CHECK(audio_start(g_track[LONG44].path) == 0);
    CHECK(samples_come() && !audio_output_error());
    CHECK(closes_at_once());
}

/* ---- sounds of the interface --------------------------------------------- */
static SfxWriter *g_writer;
static void sfx_begin(void) {
    char name[32], path[64];
    snprintf(name, sizeof(name), "/ag%d", (int)getpid());
    CHECK(audio_sfx_open(name, path, sizeof(path)) == 0);
    g_writer = sfx_writer_open(path, audio_sfx_epoch());
    CHECK(g_writer != NULL);
    if (!g_writer) exit(1);
}
static void sfx_click(void) {
    static const int16_t click[2 * 480] = { 1000, 1000 };
    CHECK(sfx_writer_write(g_writer, click, 480) == 480);
}
static void sfx_ticks(int n) {
    for (int i = 0; i < n; i++, usleep(2000)) audio_sfx_tick(5, 0);
}
static void sfx_end(void) {
    QUICK(audio_sfx_close());
    CHECK(closed());
    sfx_writer_close(g_writer);
}

static void c_sfx(void) {
    sfx_begin();
    /* Off unless somebody switches them on. */
    CHECK(!audio_settings_ui_sfx());
    sfx_click();
    sfx_ticks(50);
    CHECK(g_prepares == 0 && !audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED));
    /* Refused: once for each sound. */
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    no_table();
    for (int i = 1; i <= 3; i++) {
        sfx_click();
        sfx_ticks(100);
        CHECK(g_prepares == i && !audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED));
    }
    CHECK(untouched() && g_samples == 0);
    /* Accepted, until the player needs the output. */
    table_back();
    sfx_click();
    sfx_ticks(1);
    CHECK(UNTIL(g_samples > 480, 5000) && g_prepares == 4);
    CHECK(audio_start(g_track[LONG44].path) == 0);
    CHECK(samples_come() && g_prepares == 5);
    CHECK(closes_at_once());
    sfx_end();
}

static void c_sfx_hangs(void) {
    sfx_begin();
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    sfx_click();
    sfx_ticks(1);
    until_marked();
    QUICK(sfx_ticks(5));
    CHECK(g_prepares == 1);
    QUICK(audio_sfx_idle_preempt());
    /* Whoever wanted the output plays the sound. */
    CHECK(closed() && audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED));
    /* The next one waits for the table, until sounds are switched off. */
    sfx_ticks(1);
    usleep(20000);
    CHECK(audio_settings_ui_sfx_write(0) == 0);
    QUICK(sfx_ticks(1));
    CHECK(closed() && fake_out.opened == 0);
    sfx_end();
}

/* ---- the limits of the volume -------------------------------------------- */
#define AT(v) (fake_value("output device") == HEADPHONE && fake_value("master volume") == (v))
static void c_limits(void) {
    static const char k_volume[] = "volume=110\nstep=3\nscale=120\n", k_audio[] = "high_gain=1\nmono=1\n";
    put(DAC_GUARD_TEST_DIR "/volume.conf", k_volume, sizeof(k_volume) - 1);
    put(DAC_GUARD_TEST_DIR "/audio.conf", k_audio, sizeof(k_audio) - 1);
    CHECK(audio_volume_snapshot() == 5);
    /* What daemon_create() does: the saved volume does not count, the step does. */
    int saved = volume_state_load();
    CHECK(saved == -1 && VOLUME_STATE_DEFAULT == 5 && volume_state_step() == 3);
    core_new();
    g_core.volume = VOLUME_STATE_DEFAULT;
    core_play_index(&g_core, LONG44);
    CHECK(samples_come() && AT(5));
    /* Keys, screen and RPC. */
    core_set_volume(&g_core, 120);
    CHECK(g_core.volume == 40 && audio_volume_snapshot() == 40 && AT(40));
    core_adjust_volume(&g_core, 1);
    CHECK(g_core.volume == 40 && AT(40));
    core_adjust_volume(&g_core, -1);
    CHECK(g_core.volume == 37 && AT(37));
    CHECK(audio_set_volume(500) == 0 && audio_volume_snapshot() == 40 && AT(40));
    /* A trim only makes it quieter. */
    CHECK(audio_set_volume(20) == 0 && audio_set_eq_trim_db(6.0) == 0.0 && audio_eq_trim_db() == 0.0 && AT(20));
    CHECK(audio_set_eq_trim_db(-2.0) == 0.0 && audio_eq_trim_db() == -2.0 && AT(16));
    audio_set_eq_trim_db(0.0);
    /* No high gain, saved or not. */
    CHECK(audio_settings_mono() == 1 && audio_high_gain() == 0);
    CHECK(audio_high_gain_set(1) == -1 && audio_high_gain() == 0 && audio_high_gain_set(0) == 0);
    /* No calibration, saved or not. */
    CHECK(audio_cal_ready() == 0 && audio_cal_set_raw_step(90) == -1);
    CHECK(audio_cal_raw_step() == -1 && audio_cal_set_raw_step(-1) == 0 && AT(20));
    CHECK(g_texts_read == 0);
    core_stop(&g_core);
    CHECK(closed());
}

/* ---- volume and jack ----------------------------------------------------- */
static void c_volume(void) {
    CHECK(audio_start(g_track[LONG44].path) == 0);
    CHECK(samples_come());
    g_jack_asked = 0;
    CHECK(audio_set_volume(11) == 0 && fake_value("master volume") == 11);
    audio_set_eq_trim_db(-1.0);
    CHECK(fake_value("master volume") == 9);
    audio_set_eq_trim_db(0.0);
    audio_refresh_output();
    audio_volume_gain_recompute();
    CHECK(audio_high_gain_changes_level());
    CHECK(fake_value("master volume") == 11 && g_jack_asked == 0);
    CHECK(audio_set_volume(0) == 0 && fake_value("output device") == 0 && dac_guard_ok());
    CHECK(audio_set_volume(3) == 0 && fake_value("output device") == HEADPHONE);
    /* The jack is a question to the codec, but not while it is busy. */
    CHECK(jack_route_read() == JACK_ROUTE_SE && g_jack_asked > 0);
    int asked = g_jack_asked;
    put(JACK, "0\n", 2);
    CHECK(closes_at_once());
    pipe_instead(PROC_OVT);
    CHECK(audio_start(g_track[LONG44].path) == 0);
    until_marked();
    QUICK(CHECK(jack_route_read() == JACK_ROUTE_NONE && jack_state_read() == JACK_STATE_UNPLUGGED));
    put(JACK, "2\n", 2);
    QUICK(CHECK(jack_route_read() == JACK_ROUTE_SE));
    CHECK(g_jack_asked == asked);
    CHECK(closes_at_once());
}

/* The codec does not answer, and the switch tells of a jack that is not there:
 * nobody knows whether something is in the 3.5 mm one.  Nothing stops, nothing
 * changes the volume, and the sounds of the interface are heard. */
static void c_jack_unknown(void) {
    static const char *const k[] = { "3\n", "4\n" };
    struct fake_control *se = fake_control("jack status se");
    sfx_begin();
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    CHECK(audio_set_volume(11) == 0);
    for (int i = 0; i < 2; i++) {
        put(JACK, k[i], 2);
        CHECK(jack_route_read() == JACK_ROUTE_SE);      /* the codec knows better */
        se->read_error = 1;
        CHECK(jack_raw_read() == 3 + i);
        CHECK(jack_route_read() == JACK_ROUTE_UNKNOWN && jack_state_read() == JACK_STATE_UNKNOWN);
        int before = g_samples;
        sfx_click();
        sfx_ticks(1);
        CHECK(UNTIL(g_samples > before + 480, 5000));
        CHECK(audio_start(g_track[LONG44].path) == 0 && samples_come());
        audio_refresh_output();
        CHECK(fake_value("master volume") == 11 && fake_value("output device") == HEADPHONE);
        CHECK(samples_come());
        CHECK(closes_at_once());
        se->read_error = 0;
        se->value = 0;
        CHECK(jack_route_read() == JACK_ROUTE_NONE);
        se->value = 1;
    }
    sfx_end();
}

/* It would open the codec by itself, so it is only a text for the page. */
static void c_usb_dac(void) {
    UsbDacStatus st;
    CHECK(!usbdac_backend_available() && usbdac_backend_activate() == -1);
    usbdac_backend_get_status(&st);
    CHECK(st.state == USB_DAC_OFF && !strcmp(st.error, "@i18n:UAC_NONE"));
    CHECK(fake_writes == 0 && fake_out.opened == 0);
}

/* ---- the mix session ----------------------------------------------------- */
static const OutputSpec k_mix = { 48000, 2, 24 };
static void c_mix_enter(void) {
    int before = fake_writes;
    CHECK(audio_mix_enter(&k_mix) == -1 && audio_mix_enter(NULL) == -1);
    CHECK(fake_writes == before && g_prepares == 0 && !mix_is_open());
    CHECK(audio_start(g_track[LONG44].path) == 0);
    CHECK(samples_come());
    before = fake_writes;
    CHECK(audio_mix_enter(&k_mix) == -1);
    CHECK(fake_writes == before && g_prepares == 1 && g_pcm_closed == 0);
    CHECK(!mix_is_open() && !g_eng.mix_output && !g_eng.handover);
    CHECK(samples_come());
    CHECK(closes_at_once());
}

static int mix_plays(void) {
    static const int32_t pcm[2 * 4800];
    int before = g_samples;
    return mix_source_config(MIX_SRC_LOCAL, 44100, 2) == 0 && mix_feed(MIX_SRC_LOCAL, pcm, 4800) == 4800
        && UNTIL(g_samples > before, 5000);
}
typedef struct { pthread_t t; atomic_int rc, done; } Opener;
static void *opener_main(void *arg) {
    Opener *o = (Opener *)arg;
    g_not_cancelled = 0;
    atomic_store(&o->rc, mix_open(&k_mix));
    atomic_store(&o->done, 1);
    return NULL;
}
/* Must open, and never because it tried twice after being told to give up. */
static void *next_opener_main(void *arg) {
    Opener *o = (Opener *)arg;
    g_not_cancelled = 1;
    int rc = -1;
    for (int64_t end = now_ms() + 10000; rc != 0 && now_ms() < end;) rc = mix_open(&k_mix);
    atomic_store(&o->rc, rc);
    atomic_store(&o->done, 1);
    return NULL;
}
static void begin(Opener *o, void *(*fn)(void *)) {
    o->rc = -2;
    o->done = 0;
    if (pthread_create(&o->t, NULL, fn, o) != 0) exit(2);
}

static void c_mix(void) {
    for (int i = 0; i < 3; i++) {
        CHECK(mix_open(&k_mix) == 0 && mix_is_open() && mix_open(&k_mix) == -1);
        CHECK(mix_plays());
        QUICK(mix_close());
        CHECK(closed() && !mix_is_open() && g_prepares == i + 1);
        mix_close();
    }
    no_table();
    CHECK(mix_open(&k_mix) == -1 && !mix_is_open() && closed());
    table_back();
    CHECK(mix_open(&k_mix) == 0 && mix_plays());
    mix_close();
    CHECK(closed());
}

static void c_mix_hangs(void) {
    Opener o, next;
    begin(&o, opener_main);
    until_marked();
    QUICK(audio_set_volume(20));
    QUICK(audio_refresh_output());
    QUICK(CHECK(mix_is_open() == 0 && mix_xruns() == 0 && mix_source_delay(MIX_SRC_LOCAL) == 0));
    QUICK(CHECK(mix_open(&k_mix) == -1));       /* the first one is still at it */
    QUICK(CHECK(audio_pause() == -1));
    QUICK(audio_stop());
    CHECK(!atomic_load(&o.done) && g_prepares == 1);
    file_again();
    QUICK(mix_close());
    QUICK(pthread_join(o.t, NULL));
    CHECK(o.rc == -1 && closed() && !mix_is_open());
    /* At once another one: it waits for the end of the table and opens. */
    begin(&next, next_opener_main);
    usleep(100000);
    CHECK(!atomic_load(&next.done) && g_prepares == 2);
    pipe_goes_on();
    pthread_join(next.t, NULL);
    CHECK(next.rc == 0 && g_prepares == 2 && mix_plays());
    mix_close();
    CHECK(closed());
}

/* mix_close() at the very moment the output is switched on. */
static atomic_int g_go;
static void headphone_is_on(void) {
    atomic_store(&g_go, 1);
    usleep(100000);
}
static void c_mix_close_opened(void) {
    Opener o;
    g_at_headphone = headphone_is_on;
    begin(&o, opener_main);
    CHECK(UNTIL(atomic_load(&g_go), 5000));
    CHECK(mix_is_open() == 0);
    QUICK(mix_close());
    CHECK(closed() && !mix_is_open());
    pthread_join(o.t, NULL);
    CHECK(o.rc == -1 && g_headphone == 1 && g_samples == 0);
    g_at_headphone = NULL;
    CHECK(mix_open(&k_mix) == 0 && mix_plays());
    mix_close();
    CHECK(closed());
}

/* Two at once: neither comes back before the output is closed. */
static void *closer_main(void *arg) {
    Opener *o = arg;
    mix_close();
    atomic_store(&o->rc, closed() ? 0 : -1);
    atomic_store(&o->done, 1);
    return NULL;
}
static void c_mix_close_twice(void) {
    unsigned seed = 5;
    for (int i = 0; i < 60; i++) {
        Opener other;
        CHECK(mix_open(&k_mix) == 0 && mix_plays());
        begin(&other, closer_main);
        usleep(rand_r(&seed) % 300);
        mix_close();
        CHECK(closed());
        pthread_join(other.t, NULL);
        CHECK(other.rc == 0 && !mix_is_open());
    }
}

/* mix_close() at any time, and at the same time a new mix_open(). */
static void c_mix_reopen(void) {
    unsigned seed = 3;
    int cancelled = 0;
    alarm(100);
    for (int i = 0; i < 150; i++) {
        Opener o, next;
        int before = g_prepares;
        begin(&o, opener_main);
        CHECK(UNTIL(g_prepares > before, 5000));
        usleep(rand_r(&seed) % 40000);
        begin(&next, next_opener_main);
        usleep(rand_r(&seed) % 300);
        mix_close();            /* the first one, whether it is open yet or not */
        pthread_join(o.t, NULL);
        pthread_join(next.t, NULL);
        cancelled += o.rc != 0;
        CHECK(next.rc == 0 && mix_is_open() && dac_guard_ok() && mix_plays());
        mix_close();
        CHECK(closed() && !mix_is_open());
    }
    CHECK(cancelled > 10 && cancelled < 140);
    printf("reopen: the first one gave up %d times of 150\n", cancelled);
}

/* ---- somebody asks for the position while the output is closed ------------ */
/* The order is forced, not hoped for.  Whoever asks has seen an open output and
 * is about to ask it: only now the other thread is told to close.  It either
 * closes, and then the question goes to a PCM that is gone, or it says that it
 * has to wait.  The time limits only end a test that has failed anyway. */
static void (*g_close_it)(void);
static void close_meanwhile(void) {
    g_close_it();
    CHECK(UNTIL(atomic_load(&g_closer_waits) || atomic_load(&g_pcm_closed), 5000));
}
static void asked_and_closed(void (*close_it)(void)) {
    g_close_it = close_it;
    g_pcm_closed = 0;
    g_closer_waits = 0;
    t_asks = 1;
    atomic_store(&fake_before_delay, close_meanwhile);
    (void)audio_position_seconds();
    CHECK(!atomic_load(&fake_before_delay));    /* it was asked */
    CHECK(fake_stale == 0);
    CHECK(UNTIL(atomic_load(&g_pcm_closed) == 1, 5000));
}

/* The other way round: snd_pcm_close() has begun and does not come back.  Until
 * it does nobody waits for it, asks the PCM or opens another one. */
static atomic_int g_close_began, g_close_may_end;
static void close_hangs(void) {
    atomic_store(&g_close_began, 1);
    CHECK(UNTIL(atomic_load(&g_close_may_end), 5000));
}
static void until_close_began(void) {
    g_close_it();
    CHECK(UNTIL(atomic_load(&g_close_began), 5000));
}
static void asked_while_closing(void (*close_it)(void)) {
    int before = g_prepares;
    OutputSpec spec = { 48000, 2, 24 };
    g_pcm_closed = 0;
    g_close_it = close_it;
    g_close_began = g_close_may_end = 0;
    g_at_close = close_hangs;
    t_asks = 1;
    t_at_lock = until_close_began;      /* it has seen an open output */
    QUICK((void)audio_position_seconds());
    CHECK(!t_at_lock && atomic_load(&g_close_began));
    if (t_at_lock) exit(1);             /* no lock at all: nobody closes */
    QUICK((void)audio_position_seconds());
    QUICK(CHECK(audio_out_ops.open(&spec) == -1 && g_prepares == before));
    QUICK(CHECK(!audio_out_ops.device_settable()));
    atomic_store(&g_close_may_end, 1);
    CHECK(UNTIL(atomic_load(&g_pcm_closed) == 1, 5000));
    g_at_close = NULL;
    CHECK(fake_stale == 0);
}

/* The thread of the clicks closes by itself, nobody has to join it.  Here a
 * second of silence is over at once, so it is held at its first write. */
static atomic_int g_clicks_held, g_clicks_go;
static void hold_clicks(void) {
    atomic_store(&g_clicks_held, 1);
    CHECK(UNTIL(atomic_load(&g_clicks_go), 5000));
}
static void sounds_off(void) {
    CHECK(audio_settings_ui_sfx_write(0) == 0);
    atomic_store(&g_clicks_go, 1);
}
static void sfx_plays(void) {
    g_clicks_held = g_clicks_go = 0;
    atomic_store(&fake_before_write, hold_clicks);
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    sfx_click();
    audio_sfx_tick(5, 0);
    CHECK(UNTIL(atomic_load(&g_clicks_held), 5000) && dac_guard_ok());
}
static void c_sfx_asked(void) {
    sfx_begin();
    sfx_plays();
    asked_and_closed(sounds_off);
    audio_sfx_idle_preempt();
    CHECK(closed());
    sfx_plays();
    asked_while_closing(sounds_off);
    audio_sfx_idle_preempt();
    CHECK(closed());
    sfx_end();
}

static Opener g_closer;
static void mix_close_begins(void) { begin(&g_closer, closer_main); }
static void c_mix_asked(void) {
    CHECK(mix_open(&k_mix) == 0 && mix_plays());
    asked_and_closed(mix_close_begins);
    pthread_join(g_closer.t, NULL);
    CHECK(g_closer.rc == 0 && closed());
    CHECK(mix_open(&k_mix) == 0 && mix_plays());
    asked_while_closing(mix_close_begins);
    pthread_join(g_closer.t, NULL);
    CHECK(g_closer.rc == 0 && closed());
}

/* ---- threads ------------------------------------------------------------- */
static atomic_int g_stop;
static void *keys_main(void *arg) {
    unsigned seed = 11;
    int64_t sleep_at = now_ms() + 100;
    while (!atomic_load(&g_stop)) {
        audio_set_volume((int)(rand_r(&seed) % 41));
        (void)jack_route_read();
        (void)mix_is_open();
        (void)audio_position_seconds();
        (void)audio_output_device_busy();
        if (rand_r(&seed) % 8 == 0) audio_refresh_output();
        if (now_ms() >= sleep_at) {
            if (arg) dac_guard_close();
            sleep_at = now_ms() + 50 + rand_r(&seed) % 300;
        }
        usleep(rand_r(&seed) % 2000);
    }
    return NULL;
}

static void c_threads(void) {
    pthread_t t;
    unsigned seed = 7;
    alarm(60);
    core_new();
    sfx_begin();
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    if (pthread_create(&t, NULL, keys_main, &t) != 0) exit(2);
    for (int i = 0; i < 400; i++) {
        switch (rand_r(&seed) % 8) {
        case 0: core_play_index(&g_core, (int)(rand_r(&seed) % TRACKS)); break;
        case 1: core_next_delta(&g_core, 1); break;
        case 2: core_stop(&g_core); break;
        case 3: core_seek_to(&g_core, (int)(rand_r(&seed) % 100)); break;
        case 4: sfx_click(); break;
        case 5: core_suspend_audio(&g_core); break;
        default: core_toggle_play(&g_core); break;
        }
        for (int n = rand_r(&seed) % 8; n > 0; n--, usleep(3000)) {
            core_tick_audio(&g_core);
            audio_sfx_tick(5, 0);
        }
    }
    atomic_store(&g_stop, 1);
    pthread_join(t, NULL);
    core_play_index(&g_core, LONG44);
    audio_set_volume(5);
    CHECK(samples_come());
    core_stop(&g_core);
    sfx_end();
    printf("threads: %d times opened, %d frames\n", fake_out.opened, atomic_load(&g_samples));
    CHECK(fake_out.opened > 50);
}

static void c_mix_threads(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, keys_main, NULL) != 0) exit(2);
    for (int i = 0; i < 40; i++) {
        CHECK(mix_open(&k_mix) == 0 && mix_plays());
        mix_close();
        CHECK(!fake_pcm_open && !mix_is_open());
    }
    atomic_store(&g_stop, 1);
    pthread_join(t, NULL);
    CHECK(closed());
}

#include "tests/suspend_cases.h"

int main(int argc, char **argv) {
    rule_begin(argc, argv);
    g_watch = see;
    put(JACK, "2\n", 2);
    run("playlist", c_playlist, FRESH);
    run("another rate", c_rate, FRESH);
    run("refused", c_refused, FRESH);
    run("an error", c_error, FRESH);
    run("an error in the next track", c_error_next, FRESH);
    run("pause", c_pause, FRESH);
    run("stop and play", c_stop_and_play, FRESH);
    run("sounds", c_sfx, FRESH);
    run("limits", c_limits, FRESH);
    unlink(DAC_GUARD_TEST_DIR "/volume.conf");
    unlink(DAC_GUARD_TEST_DIR "/audio.conf");
    run("volume", c_volume, FRESH);
    run("jack unknown", c_jack_unknown, FRESH);
    put(JACK, "2\n", 2);
    run("usb dac", c_usb_dac, FRESH);
    run("mix enter", c_mix_enter, FRESH);
    run("mix", c_mix, FRESH);
    run("mix closed when opened", c_mix_close_opened, FRESH);
    run("mix closed twice", c_mix_close_twice, FRESH);
    run("mix opened again", c_mix_reopen, FRESH);
    run("sounds, asked while closing", c_sfx_asked, FRESH);
    run("mix, asked while closing", c_mix_asked, FRESH);
    run("threads", c_threads, FRESH);
    run("mix threads", c_mix_threads, FRESH);
    run("suspend, paused", c_suspend_paused, FRESH);
    run("suspend, refused", c_suspend_refused, FRESH);
    run("suspend, a sound on its way", c_suspend_sound, FRESH);
    run("suspend, unnoticed", c_suspend_unnoticed, FRESH);
    run("suspend, unnoticed, the PCM does not tell", c_suspend_untold, FRESH);
    run("after a crash", c_after_crash, FRESH);
    static const struct { const char *name; void (*fn)(void); } hangs[] = {
        { "codec hangs", c_hangs }, { "play after cancel", c_play_after_cancel },
        { "sounds, codec hangs", c_sfx_hangs }, { "mix, codec hangs", c_mix_hangs },
        { "suspend, codec hangs", c_suspend_stuck },
    };
    for (size_t i = 0; i < sizeof(hangs) / sizeof(hangs[0]); i++) {
        if (g_only && strcmp(g_only, hangs[i].name)) continue;
        files_fresh();
        pipe_instead(PROC_OVT);
        run(hangs[i].name, hangs[i].fn, KEEP);
        close(g_reader);
    }
    unlink(JACK);
    return rule_end("audio_guard_test");
}
