// SPDX-License-Identifier: GPL-3.0-or-later
/* frontends/classic/classic_sfx.c - see classic_sfx.h. */
#include "classic_sfx.h"

#include <math.h>
#include <stdbool.h>

#define CLASSIC_SFX_RATE       48000.0
#define CLASSIC_SFX_FRAMES     168u   /* 3.5 ms @ 48 kHz */
#define CLASSIC_SFX_MIN_GAP_MS 18u    /* debounce rapid wheel spins */

static int16_t g_click_pcm[CLASSIC_SFX_FRAMES * 2];
static bool g_click_ready;
static uint32_t g_last_click_ms;
static bool g_has_clicked;

static void init_click_waveform(void) {
    /* Short damped two-tone mechanical impulse (~1.9 kHz + 4.3 kHz) with a
     * 0.25 ms attack ramp so it sounds crisp without DC thump. */
    const double two_pi = 6.28318530717958647692;
    for (size_t i = 0; i < CLASSIC_SFX_FRAMES; i++) {
        double t = (double)i / CLASSIC_SFX_RATE;
        double attack = i < 12 ? (double)i / 12.0 : 1.0;
        double env = attack * exp(-t * 1400.0);
        double sig = 0.62 * sin(two_pi * 1900.0 * t) +
                     0.38 * sin(two_pi * 4300.0 * t);
        double scaled = sig * env * 26000.0;
        int v = (int)lrint(scaled);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        g_click_pcm[i * 2 + 0] = (int16_t)v;
        g_click_pcm[i * 2 + 1] = (int16_t)v;
    }
    g_click_ready = true;
}

void classic_sfx_click(MfClient *mf, uint32_t now_ms) {
    if (!mf) return;
    if (g_has_clicked && (uint32_t)(now_ms - g_last_click_ms) < CLASSIC_SFX_MIN_GAP_MS)
        return;
    if (!g_click_ready) init_click_waveform();
    if (mf_sfx_write_pcm(mf, g_click_pcm, CLASSIC_SFX_FRAMES) > 0) {
        g_last_click_ms = now_ms;
        g_has_clicked = true;
    }
}
