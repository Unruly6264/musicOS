// SPDX-License-Identifier: GPL-3.0-or-later
/* daemon/audio/sfx.c - see daemon/audio/sfx.h (RFC-0001). */
#define _GNU_SOURCE
#include "daemon/audio/sfx.h"

#include "daemon/audio/audio.h"
#include "daemon/audio/audio_settings.h"
#include "daemon/audio/internal.h"
#include "daemon/audio/jack.h"
#include "daemon/audio/mix.h"
#include "daemon/audio/output.h"
#include "shared/log.h"
#include "shared/wire/sfx_shm.h"

#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SFX_IDLE_HOLD_MS   2500
#define SFX_IDLE_CHUNK     480u    /* 10 ms @ 48 kHz */
#define SFX_IN_CHUNK       512u
#define SFX_OUT_CAP        4096u   /* >= 512 * 192/48 + filter margin */
#define SFX_REM_CAP        2048u

static SfxShm *g_sfx;
static char g_sfx_name[128];

/* Protects SwrContext and its residual output queue (non-48k path). */
static pthread_mutex_t g_swr_mu = PTHREAD_MUTEX_INITIALIZER;
static struct SwrContext *g_swr;
static int g_swr_rate;
static int g_swr_ch;
static int32_t g_rem[SFX_REM_CAP * 2];
static size_t g_rem_rd;
static size_t g_rem_count;
static atomic_int g_swr_pending;

/* Idle DAC keepalive pump state (non-WASM only). */
static pthread_mutex_t g_idle_mu = PTHREAD_MUTEX_INITIALIZER;
static atomic_int g_idle_active;
static atomic_int g_idle_stop;
static atomic_int g_idle_volume = 42;
static int g_idle_started;
static int g_idle_done;
static pthread_t g_idle_thread;

static inline int32_t sat_add_s32(int32_t base, int64_t delta) {
    int64_t sum = (int64_t)base + delta;
    if (sum > INT32_MAX) return INT32_MAX;
    if (sum < INT32_MIN) return INT32_MIN;
    return (int32_t)sum;
}

static void swr_reset_locked(void) {
    if (g_swr) {
        swr_free(&g_swr);
        g_swr = NULL;
    }
    g_swr_rate = 0;
    g_swr_ch = 0;
    g_rem_rd = 0;
    g_rem_count = 0;
    atomic_store_explicit(&g_swr_pending, 0, memory_order_release);
}

static int swr_ensure_locked(int out_rate, int out_ch) {
    if (g_swr && g_swr_rate == out_rate && g_swr_ch == out_ch) return 0;
    swr_reset_locked();
    struct SwrContext *swr = NULL;
    AVChannelLayout in_ch = {0}, dst_ch = {0};
    av_channel_layout_default(&in_ch, MUSICOS_SFX_CHANNELS);
    av_channel_layout_default(&dst_ch, out_ch);
    int rc = swr_alloc_set_opts2(&swr, &dst_ch, AV_SAMPLE_FMT_S32, out_rate,
                                 &in_ch, AV_SAMPLE_FMT_S16, MUSICOS_SFX_RATE,
                                 0, NULL);
    av_channel_layout_uninit(&in_ch);
    av_channel_layout_uninit(&dst_ch);
    if (rc < 0 || !swr) {
        if (swr) swr_free(&swr);
        return -1;
    }
    if (swr_init(swr) < 0) {
        swr_free(&swr);
        return -1;
    }
    g_swr = swr;
    g_swr_rate = out_rate;
    g_swr_ch = out_ch;
    return 0;
}

static void mix_s32_scaled(int32_t *dst, const int32_t *src, size_t samples,
                           int gain_q15) {
    for (size_t i = 0; i < samples; i++) {
        int64_t v = ((int64_t)src[i] * (int64_t)gain_q15 + (1LL << 14)) >> 15;
        dst[i] = sat_add_s32(dst[i], v);
    }
}

static void mix_48k_direct(SfxShm *shm, int32_t *out, size_t frames,
                           int gain_q15) {
    int16_t in_buf[SFX_IN_CHUNK * MUSICOS_SFX_CHANNELS];
    size_t mixed = 0;
    while (mixed < frames) {
        size_t want = frames - mixed;
        if (want > SFX_IN_CHUNK) want = SFX_IN_CHUNK;
        size_t got = sfx_shm_read(shm, in_buf, want);
        if (got == 0) break;
        size_t samples = got * MUSICOS_SFX_CHANNELS;
        int32_t *dst = &out[mixed * MUSICOS_SFX_CHANNELS];
        for (size_t i = 0; i < samples; i++) {
            int64_t s32 = (int64_t)in_buf[i] * 65536LL;
            int64_t v = (s32 * (int64_t)gain_q15 + (1LL << 14)) >> 15;
            dst[i] = sat_add_s32(dst[i], v);
        }
        mixed += got;
    }
}

static void mix_resampled_locked(SfxShm *shm, int32_t *out, size_t frames,
                                 int out_rate, int out_ch, int gain_q15) {
    if (swr_ensure_locked(out_rate, out_ch) != 0) {
        sfx_shm_discard(shm);
        return;
    }
    int16_t in_buf[SFX_IN_CHUNK * MUSICOS_SFX_CHANNELS];
    int32_t out_buf[SFX_OUT_CAP * 2];
    size_t ch = (size_t)out_ch;
    size_t mixed = 0;

    while (mixed < frames) {
        if (g_rem_count > 0) {
            size_t take = frames - mixed;
            if (take > g_rem_count) take = g_rem_count;
            mix_s32_scaled(&out[mixed * ch], &g_rem[g_rem_rd * ch],
                           take * ch, gain_q15);
            g_rem_rd += take;
            g_rem_count -= take;
            if (g_rem_count == 0) g_rem_rd = 0;
            mixed += take;
            continue;
        }

        size_t need = frames - mixed;
        size_t in_want = (size_t)(((uint64_t)need * MUSICOS_SFX_RATE +
                                   (uint64_t)out_rate - 1u) /
                                  (uint64_t)out_rate) + 16u;
        if (in_want > SFX_IN_CHUNK) in_want = SFX_IN_CHUNK;

        size_t got_in = sfx_shm_read(shm, in_buf, in_want);
        int got_out = 0;
        uint8_t *outp = (uint8_t *)out_buf;
        if (got_in > 0) {
            const uint8_t *inp = (const uint8_t *)in_buf;
            got_out = swr_convert(g_swr, &outp, (int)SFX_OUT_CAP,
                                  &inp, (int)got_in);
        } else if (swr_get_delay(g_swr, MUSICOS_SFX_RATE) > 0) {
            /* Drain buffered resampler filter tail cleanly on burst end. */
            got_out = swr_convert(g_swr, &outp, (int)SFX_OUT_CAP, NULL, 0);
        } else {
            break;
        }
        if (got_out <= 0) break;

        size_t produced = (size_t)got_out;
        size_t take = produced < need ? produced : need;
        mix_s32_scaled(&out[mixed * ch], out_buf, take * ch, gain_q15);
        mixed += take;

        size_t left = produced - take;
        if (left > 0) {
            if (left > SFX_REM_CAP) left = SFX_REM_CAP;
            memcpy(g_rem, &out_buf[take * ch], left * ch * sizeof(int32_t));
            g_rem_rd = 0;
            g_rem_count = left;
        }
    }

    int pend = (g_rem_count > 0 ||
                (g_swr && swr_get_delay(g_swr, MUSICOS_SFX_RATE) > 0)) ? 1 : 0;
    atomic_store_explicit(&g_swr_pending, pend, memory_order_release);
}

void audio_sfx_mix_route(int32_t *out, size_t frames, int out_rate,
                         int out_channels, AudioSfxRoute route) {
    SfxShm *shm = g_sfx;
    if (!shm || !out || frames == 0 || out_rate <= 0 ||
        out_channels < 1 || out_channels > 2)
        return;

    if (!audio_settings_ui_sfx() || !audio_settings_ui_sfx_route(route)) {
        if (sfx_shm_available(shm) > 0) sfx_shm_discard(shm);
        if (atomic_load_explicit(&g_swr_pending, memory_order_acquire)) {
            pthread_mutex_lock(&g_swr_mu);
            swr_reset_locked();
            pthread_mutex_unlock(&g_swr_mu);
        }
        return;
    }

    /* Fast path: zero lock, zero PCM touch when ring & resampler are empty. */
    if (sfx_shm_available(shm) == 0 &&
        !atomic_load_explicit(&g_swr_pending, memory_order_acquire))
        return;

    int gain_q15 = audio_settings_ui_sfx_gain_q15();
    if (out_rate == (int)MUSICOS_SFX_RATE &&
        out_channels == (int)MUSICOS_SFX_CHANNELS &&
        !atomic_load_explicit(&g_swr_pending, memory_order_acquire)) {
        mix_48k_direct(shm, out, frames, gain_q15);
        return;
    }

    pthread_mutex_lock(&g_swr_mu);
    if (out_rate == (int)MUSICOS_SFX_RATE &&
        out_channels == (int)MUSICOS_SFX_CHANNELS) {
        swr_reset_locked();
        pthread_mutex_unlock(&g_swr_mu);
        mix_48k_direct(shm, out, frames, gain_q15);
        return;
    }
    mix_resampled_locked(shm, out, frames, out_rate, out_channels, gain_q15);
    pthread_mutex_unlock(&g_swr_mu);
}

void audio_sfx_mix_into(int32_t *out, size_t frames, int out_rate,
                        int out_channels) {
    audio_sfx_mix_route(out, frames, out_rate, out_channels,
                        AUDIO_SFX_ROUTE_WIRED);
}

static void mix_sfx_cb(void *ctx, int32_t *pcm, size_t frames,
                       int rate, int channels) {
    (void)ctx;
    audio_sfx_mix_into(pcm, frames, rate, channels);
}

void audio_sfx_discard(void) {
    if (g_sfx) sfx_shm_discard(g_sfx);
    if (atomic_load_explicit(&g_swr_pending, memory_order_acquire)) {
        pthread_mutex_lock(&g_swr_mu);
        swr_reset_locked();
        pthread_mutex_unlock(&g_swr_mu);
    }
}

int audio_sfx_pending(AudioSfxRoute route) {
    SfxShm *shm = g_sfx;
    if (!shm || !audio_settings_ui_sfx() || !audio_settings_ui_sfx_route(route))
        return 0;
    return (sfx_shm_available(shm) > 0 ||
            atomic_load_explicit(&g_swr_pending, memory_order_acquire)) ? 1 : 0;
}

/* ---- Idle DAC keepalive pump (RFC-0001 State C) ----------------------- */

#ifndef MUSICOS_WASM
static void *idle_pump_main(void *arg) {
    (void)arg;
    OutputSpec spec = { MUSICOS_SFX_RATE, MUSICOS_SFX_CHANNELS, 32 };
    if (audio_out_ops.open(&spec) != 0) {
        LOG_I("sfx", "idle pump: output open failed\n");
#if MUSICOS_FEATURE_DAC_GUARD
        /* Once for each sound: what stays in the ring would open the output
         * again at every tick.  Who preempts plays it itself. */
        if (g_sfx && !atomic_load_explicit(&g_idle_stop, memory_order_acquire))
            sfx_shm_discard(g_sfx);
#endif
        pthread_mutex_lock(&g_idle_mu);
        g_idle_done = 1;
        pthread_mutex_unlock(&g_idle_mu);
        atomic_store_explicit(&g_idle_active, 0, memory_order_release);
        return NULL;
    }
    if (audio_out_ops.hw_volume_set) {
        audio_out_ops.hw_volume_set(
            atomic_load_explicit(&g_idle_volume, memory_order_relaxed), 0);
    }
    (void)audio_out_ops.start();

    int32_t chunk[SFX_IDLE_CHUNK * MUSICOS_SFX_CHANNELS];
    int16_t raw[SFX_IDLE_CHUNK * MUSICOS_SFX_CHANNELS];
    int silent_ms = 0;

    while (!atomic_load_explicit(&g_idle_stop, memory_order_acquire)) {
        if (!audio_settings_ui_sfx() ||
            !audio_settings_ui_sfx_route(AUDIO_SFX_ROUTE_WIRED))
            break;
        memset(chunk, 0, sizeof(chunk));
        size_t got = g_sfx ? sfx_shm_read(g_sfx, raw, SFX_IDLE_CHUNK) : 0;
        if (got > 0) {
            int gain_q15 = audio_settings_ui_sfx_gain_q15();
            size_t samples = got * MUSICOS_SFX_CHANNELS;
            for (size_t i = 0; i < samples; i++) {
                int64_t s32 = (int64_t)raw[i] * 65536LL;
                chunk[i] = (int32_t)((s32 * (int64_t)gain_q15 + (1LL << 14)) >> 15);
            }
            silent_ms = 0;
        } else {
            silent_ms += 10;
            if (silent_ms >= SFX_IDLE_HOLD_MS) break;
        }

        size_t done = 0;
        int err = 0;
        while (done < SFX_IDLE_CHUNK &&
               !atomic_load_explicit(&g_idle_stop, memory_order_acquire)) {
            ssize_t w = audio_out_ops.write(
                chunk + done * MUSICOS_SFX_CHANNELS, SFX_IDLE_CHUNK - done);
            if (w <= 0) { err = 1; break; }
            done += (size_t)w;
        }
        if (err) break;
    }

    /* Clean 10 ms zero tail before closing DAC unless urgently preempted. */
    if (!atomic_load_explicit(&g_idle_stop, memory_order_acquire)) {
        memset(chunk, 0, sizeof(chunk));
        (void)audio_out_ops.write(chunk, SFX_IDLE_CHUNK);
    }
    audio_out_ops.close(0);

    pthread_mutex_lock(&g_idle_mu);
    g_idle_done = 1;
    pthread_mutex_unlock(&g_idle_mu);
    atomic_store_explicit(&g_idle_active, 0, memory_order_release);
    return NULL;
}
#endif

static void idle_reap_finished(void) {
#ifndef MUSICOS_WASM
    pthread_t th;
    int join_it = 0;
    pthread_mutex_lock(&g_idle_mu);
    if (g_idle_started && g_idle_done) {
        th = g_idle_thread;
        g_idle_started = 0;
        g_idle_done = 0;
        join_it = 1;
    }
    pthread_mutex_unlock(&g_idle_mu);
    if (join_it) pthread_join(th, NULL);
#endif
}

void audio_sfx_idle_preempt(void) {
#ifndef MUSICOS_WASM
    if (!atomic_load_explicit(&g_idle_active, memory_order_acquire)) {
        idle_reap_finished();
        return;
    }
    pthread_t th;
    int join_it = 0;
    pthread_mutex_lock(&g_idle_mu);
    if (g_idle_started) {
        atomic_store_explicit(&g_idle_stop, 1, memory_order_release);
        th = g_idle_thread;
        g_idle_started = 0;
        g_idle_done = 0;
        join_it = 1;
    }
    pthread_mutex_unlock(&g_idle_mu);
    if (join_it) output_thread_join(th);
    atomic_store_explicit(&g_idle_active, 0, memory_order_release);
#endif
}

void audio_sfx_tick(int volume, int suspended) {
    idle_reap_finished();
    atomic_store_explicit(&g_idle_volume, volume, memory_order_relaxed);
    if (!g_sfx) return;

    if (suspended || !audio_settings_ui_sfx()) {
        audio_sfx_idle_preempt();
        if (!audio_settings_ui_sfx()) audio_sfx_discard();
        return;
    }
#ifndef MUSICOS_WASM
    if (atomic_load_explicit(&g_idle_active, memory_order_acquire)) {
        if (!audio_settings_ui_sfx_route(AUDIO_SFX_ROUTE_WIRED))
            audio_sfx_idle_preempt();
#ifdef MUSICOS_DEVICE
        else if (jack_state_read() == JACK_STATE_UNPLUGGED)
            audio_sfx_idle_preempt();
#endif
        return;
    }
    if (sfx_shm_available(g_sfx) == 0) return;
    if (audio_output_device_busy()) {
        audio_sfx_wake_paused();
        return;
    }
    if (!audio_settings_ui_sfx_route(AUDIO_SFX_ROUTE_WIRED)) {
        audio_sfx_discard();
        return;
    }
    if (audio_output_is_remote()) {
        audio_sfx_discard();
        return;
    }
#ifdef MUSICOS_DEVICE
    if (jack_state_read() == JACK_STATE_UNPLUGGED) {
        audio_sfx_discard();
        return;
    }
#endif
    pthread_mutex_lock(&g_idle_mu);
    if (!g_idle_started) {
        atomic_store_explicit(&g_idle_stop, 0, memory_order_release);
        atomic_store_explicit(&g_idle_active, 1, memory_order_release);
        g_idle_done = 0;
        if (pthread_create(&g_idle_thread, NULL, idle_pump_main, NULL) == 0) {
            g_idle_started = 1;
        } else {
            atomic_store_explicit(&g_idle_active, 0, memory_order_release);
        }
    }
    pthread_mutex_unlock(&g_idle_mu);
#endif
}

int audio_sfx_open(const char *tap_name, char *path_out, size_t path_cap) {
    if (path_out && path_cap > 0) path_out[0] = 0;
    if (!tap_name || !tap_name[0]) return -1;
    audio_sfx_close();
    snprintf(g_sfx_name, sizeof(g_sfx_name), "%s-sfx", tap_name);
    g_sfx = sfx_shm_create(g_sfx_name);
    if (!g_sfx) {
        g_sfx_name[0] = 0;
        return -1;
    }
    mix_set_sfx_sink(mix_sfx_cb, NULL);
    if (path_out && path_cap > 0)
        snprintf(path_out, path_cap, "/dev/shm%s", g_sfx_name);
    return 0;
}

void audio_sfx_close(void) {
    audio_sfx_idle_preempt();
    mix_set_sfx_sink(NULL, NULL);
    pthread_mutex_lock(&g_swr_mu);
    swr_reset_locked();
    pthread_mutex_unlock(&g_swr_mu);
    if (g_sfx) {
        sfx_shm_destroy(g_sfx);
        g_sfx = NULL;
    }
    if (g_sfx_name[0]) {
        sfx_shm_unlink(g_sfx_name);
        g_sfx_name[0] = 0;
    }
}

uint32_t audio_sfx_bump_epoch(void) {
    return g_sfx ? sfx_shm_bump_epoch(g_sfx) : 0;
}

uint32_t audio_sfx_epoch(void) {
    return g_sfx ? sfx_shm_epoch(g_sfx) : 0;
}
