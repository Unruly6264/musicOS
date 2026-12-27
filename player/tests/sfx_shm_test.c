// SPDX-License-Identifier: GPL-3.0-or-later
/* tests/sfx_shm_test.c - unit & libswresample tests for RFC-0001 SFX SHM.
 *
 * Exercises:
 *   1. SPSC wrap-around across MUSICOS_SFX_FRAMES (8192)
 *   2. Atomic burst drop + dropped_writes counter on overflow
 *   3. session_epoch bump invalidating stale primary writers
 *   4. Bit-exact passthrough when disabled or ring empty
 *   5. Direct 48 kHz mixing & saturation clamp
 *   6. libswresample mixing at 44.1 kHz, 96 kHz, 192 kHz + filter tail drain
 */
#define _GNU_SOURCE
#include "daemon/audio/audio.h"
#include "daemon/audio/audio_settings.h"
#include "daemon/audio/mix.h"
#include "daemon/audio/output.h"
#include "daemon/audio/sfx.h"
#include "shared/wire/sfx_shm.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Minimal audio stubs so daemon/audio/sfx.c links standalone in this test. */
static int stub_open(OutputSpec *s) { (void)s; return -1; }
static void stub_close(int d) { (void)d; }
static int stub_zero(void) { return 0; }
static int stub_pause(int e) { (void)e; return 0; }
static ssize_t stub_write(const int32_t *b, size_t f) { (void)b; return (ssize_t)f; }
static long stub_long(void) { return 0; }
const AudioOutputOps audio_out_ops = {
    .open = stub_open, .close = stub_close, .prepare = stub_zero,
    .start = stub_zero, .drop = stub_zero, .pause = stub_pause,
    .write = stub_write, .delay_frames = stub_long, .device_settable = stub_zero,
    .volume_table_ready = stub_zero, .xruns = stub_long,
};
int audio_output_device_busy(void) { return 1; }
int audio_output_is_remote(void) { return 0; }
void audio_sfx_wake_paused(void) {}
int jack_state_read(void) { return 1; }
void mix_set_sfx_sink(MixSfxSink fn, void *ctx) { (void)fn; (void)ctx; }
void audio_refresh_output(void) {}

static int g_fails;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_fails++; \
    } \
} while (0)

static void test_ring_spsc_and_epoch(void) {
    char name[64];
    snprintf(name, sizeof(name), "/musicos-sfx-test-%d", (int)getpid());
    sfx_shm_unlink(name);

    SfxShm *shm = sfx_shm_create(name);
    CHECK(shm != NULL);
    uint32_t ep1 = sfx_shm_epoch(shm);
    CHECK(ep1 == 1u);

    SfxWriter *w1 = sfx_writer_open(name, ep1);
    CHECK(w1 != NULL);

    /* Wrap around 8192 frames multiple times. */
    int16_t src[500 * 2], dst[500 * 2];
    for (int round = 0; round < 25; round++) {
        for (int i = 0; i < 500; i++) {
            src[i * 2 + 0] = (int16_t)(round * 100 + i);
            src[i * 2 + 1] = (int16_t)(-(round * 100 + i));
        }
        CHECK(sfx_writer_write(w1, src, 500) == 500);
        CHECK(sfx_shm_available(shm) == 500);
        CHECK(sfx_shm_read(shm, dst, 500) == 500);
        CHECK(memcmp(src, dst, sizeof(src)) == 0);
        CHECK(sfx_shm_available(shm) == 0);
    }

    /* Overflow drops the entire burst atomically and increments counter. */
    int16_t big[4096 * 2];
    memset(big, 0x11, sizeof(big));
    CHECK(sfx_writer_write(w1, big, 4096) == 4096);
    CHECK(sfx_writer_write(w1, big, 4096) == 4096);
    CHECK(sfx_shm_available(shm) == MUSICOS_SFX_FRAMES);
    uint32_t before_drop = sfx_shm_dropped(shm);
    CHECK(sfx_writer_write(w1, src, 16) == 0);
    CHECK(sfx_shm_dropped(shm) == before_drop + 1u);

    /* Bumping epoch discards stale frames and rejects old writer. */
    uint32_t ep2 = sfx_shm_bump_epoch(shm);
    CHECK(ep2 == ep1 + 1u);
    CHECK(sfx_shm_available(shm) == 0);
    CHECK(sfx_writer_write(w1, src, 16) == 0);

    SfxWriter *w2 = sfx_writer_open(name, ep2);
    CHECK(w2 != NULL);
    CHECK(sfx_writer_write(w2, src, 64) == 64);
    CHECK(sfx_shm_available(shm) == 64);

    sfx_writer_close(w2);
    sfx_writer_close(w1);
    sfx_shm_destroy(shm);
    sfx_shm_unlink(name);
}

static void make_tone(int16_t *pcm, size_t frames, double hz, double amp) {
    const double two_pi = 6.28318530717958647692;
    for (size_t i = 0; i < frames; i++) {
        int16_t v = (int16_t)lrint(sin(two_pi * hz * (double)i / 48000.0) * amp);
        pcm[i * 2 + 0] = v;
        pcm[i * 2 + 1] = v;
    }
}

static void test_mix_and_swr(void) {
    char tmpdir[] = "/tmp/musicos-sfx-cfg-XXXXXX";
    CHECK(mkdtemp(tmpdir) != NULL);
    setenv("XDG_DATA_HOME", tmpdir, 1);

    char tap[64], sfx_path[128];
    snprintf(tap, sizeof(tap), "/musicos-sfx-mix-%d", (int)getpid());
    CHECK(audio_sfx_open(tap, sfx_path, sizeof(sfx_path)) == 0);
    uint32_t ep = audio_sfx_epoch();
    SfxWriter *w = sfx_writer_open(sfx_path, ep);
    CHECK(w != NULL);

    /* 1. Disabled by default -> bit-exact passthrough & ring discarded. */
    CHECK(audio_settings_ui_sfx() == 0);
    int16_t burst[240 * 2];
    make_tone(burst, 240, 1000.0, 20000.0);
    CHECK(sfx_writer_write(w, burst, 240) == 240);

    int32_t out[480 * 2], ref[480 * 2];
    for (size_t i = 0; i < 480 * 2; i++) ref[i] = (int32_t)(i * 12345 - 500000);
    memcpy(out, ref, sizeof(out));
    audio_sfx_mix_into(out, 480, 48000, 2);
    CHECK(memcmp(out, ref, sizeof(out)) == 0);

    /* Enable SFX at 0 dB for deterministic signal verification. */
    CHECK(audio_settings_ui_sfx_write(1) == 0);
    CHECK(audio_settings_ui_sfx_gain_db_write(0) == 0);

    /* 2. Empty ring -> bit-exact passthrough. */
    memcpy(out, ref, sizeof(out));
    audio_sfx_mix_into(out, 480, 44100, 2);
    CHECK(memcmp(out, ref, sizeof(out)) == 0);

    /* 3. Direct 48 kHz mix + saturation clamp. */
    int16_t max_burst[32 * 2];
    for (size_t i = 0; i < 32 * 2; i++) max_burst[i] = 32767;
    CHECK(sfx_writer_write(w, max_burst, 32) == 32);
    for (size_t i = 0; i < 64 * 2; i++) out[i] = INT32_MAX - 100;
    audio_sfx_mix_into(out, 64, 48000, 2);
    CHECK(out[0] == INT32_MAX);
    CHECK(out[63 * 2] == INT32_MAX - 100);

    /* 4. libswresample across 44.1 / 96 / 192 kHz + tail draining. */
    static const int rates[] = { 44100, 96000, 192000 };
    for (size_t r = 0; r < 3; r++) {
        int rate = rates[r];
        make_tone(burst, 240, 1500.0, 24000.0); /* 5 ms @ 48 kHz */
        CHECK(sfx_writer_write(w, burst, 240) == 240);

        size_t chunk = (size_t)(rate / 100); /* 10 ms */
        int32_t *buf = (int32_t *)calloc(chunk * 2, sizeof(int32_t));
        CHECK(buf != NULL);

        int64_t energy = 0;
        int silent_chunks = 0;
        for (int iter = 0; iter < 8; iter++) {
            memset(buf, 0, chunk * 2 * sizeof(int32_t));
            audio_sfx_mix_into(buf, chunk, rate, 2);
            int64_t chunk_e = 0;
            for (size_t i = 0; i < chunk * 2; i++) {
                int64_t a = buf[i] < 0 ? -(int64_t)buf[i] : (int64_t)buf[i];
                if (a > chunk_e) chunk_e = a;
            }
            if (chunk_e > energy) energy = chunk_e;
            if (chunk_e == 0) silent_chunks++;
        }
        CHECK(energy > (1LL << 26)); /* strong resampled signal arrived */
        CHECK(silent_chunks >= 4);   /* tail drained cleanly to zero */
        free(buf);
    }

    /* 5. Per-route gating: wired default 1, BT & AirPlay default 0. */
    CHECK(audio_settings_ui_sfx_route(AUDIO_SFX_ROUTE_WIRED) == 1);
    CHECK(audio_settings_ui_sfx_route(AUDIO_SFX_ROUTE_BT) == 0);
    CHECK(audio_settings_ui_sfx_route(AUDIO_SFX_ROUTE_AIRPLAY) == 0);

    /* BT disabled -> discards ring and preserves music PCM bit-exactly. */
    make_tone(burst, 120, 1200.0, 20000.0);
    CHECK(sfx_writer_write(w, burst, 120) == 120);
    CHECK(audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED) == 1);
    CHECK(audio_sfx_pending(AUDIO_SFX_ROUTE_BT) == 0);
    CHECK(audio_sfx_pending(AUDIO_SFX_ROUTE_AIRPLAY) == 0);
    memcpy(out, ref, sizeof(out));
    audio_sfx_mix_route(out, 480, 48000, 2, AUDIO_SFX_ROUTE_BT);
    CHECK(memcmp(out, ref, sizeof(out)) == 0);
    CHECK(audio_sfx_pending(AUDIO_SFX_ROUTE_WIRED) == 0);

    /* AirPlay disabled -> discards ring and preserves music PCM bit-exactly. */
    CHECK(sfx_writer_write(w, burst, 120) == 120);
    memcpy(out, ref, sizeof(out));
    audio_sfx_mix_route(out, 480, 44100, 2, AUDIO_SFX_ROUTE_AIRPLAY);
    CHECK(memcmp(out, ref, sizeof(out)) == 0);

    /* Enable BT and AirPlay; disable wired -> BT/AirPlay mix, wired passes through. */
    CHECK(audio_settings_ui_sfx_route_write(AUDIO_SFX_ROUTE_WIRED, 0) == 0);
    CHECK(audio_settings_ui_sfx_route_write(AUDIO_SFX_ROUTE_BT, 1) == 0);
    CHECK(audio_settings_ui_sfx_route_write(AUDIO_SFX_ROUTE_AIRPLAY, 1) == 0);

    CHECK(sfx_writer_write(w, burst, 120) == 120);
    memcpy(out, ref, sizeof(out));
    audio_sfx_mix_route(out, 480, 48000, 2, AUDIO_SFX_ROUTE_WIRED);
    CHECK(memcmp(out, ref, sizeof(out)) == 0);

    CHECK(sfx_writer_write(w, burst, 120) == 120);
    memset(out, 0, sizeof(out));
    audio_sfx_mix_route(out, 480, 48000, 2, AUDIO_SFX_ROUTE_BT);
    int bt_nonzero = 0;
    for (size_t i = 0; i < 480 * 2; i++) if (out[i] != 0) { bt_nonzero = 1; break; }
    CHECK(bt_nonzero == 1);

    CHECK(sfx_writer_write(w, burst, 120) == 120);
    memset(out, 0, sizeof(out));
    audio_sfx_mix_route(out, 441, 44100, 2, AUDIO_SFX_ROUTE_AIRPLAY);
    int ap_nonzero = 0;
    for (size_t i = 0; i < 441 * 2; i++) if (out[i] != 0) { ap_nonzero = 1; break; }
    CHECK(ap_nonzero == 1);

    /* Restore defaults before teardown. */
    CHECK(audio_settings_ui_sfx_route_write(AUDIO_SFX_ROUTE_WIRED, 1) == 0);
    CHECK(audio_settings_ui_sfx_route_write(AUDIO_SFX_ROUTE_BT, 0) == 0);
    CHECK(audio_settings_ui_sfx_route_write(AUDIO_SFX_ROUTE_AIRPLAY, 0) == 0);

    sfx_writer_close(w);
    audio_sfx_close();
    char conf[256], sub[256];
    snprintf(conf, sizeof(conf), "%s/musicos/audio.conf", tmpdir);
    snprintf(sub, sizeof(sub), "%s/musicos", tmpdir);
    unlink(conf);
    rmdir(sub);
    rmdir(tmpdir);
}

int main(void) {
    test_ring_spsc_and_epoch();
    test_mix_and_swr();
    if (g_fails == 0) {
        printf("sfx_shm_test: OK\n");
        return 0;
    }
    fprintf(stderr, "sfx_shm_test: FAILED (%d)\n", g_fails);
    return 1;
}
