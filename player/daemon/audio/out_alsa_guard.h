/* out_alsa_guard.h - what out_alsa.c does differently behind dac_guard.c.
 *
 * Private to out_alsa.c.  On NW-A55 (MUSICOS_FEATURE_DAC_GUARD) no sound gets
 * out but through the guard, which alone writes the mixer and the tables.
 * Elsewhere the macros below are nothing. */
#ifndef PLAYER_AUDIO_OUT_ALSA_GUARD_H
#define PLAYER_AUDIO_OUT_ALSA_GUARD_H

#include "shared/platform.h"

#if MUSICOS_FEATURE_DAC_GUARD
#include "daemon/audio/dac_guard.h"

#define OUTPUT_OK() dac_guard_ok()
#define OUTPUT_OFF() dac_guard_close()
/* Before every write.  A full queue of a PCM that is SUSPENDED stays full, and
 * waiting for it returns at once. */
#define WRITE_OK() (dac_guard_ok() && snd_pcm_state(g_pcm) != SND_PCM_STATE_SUSPENDED)
/* After waking up nobody knows what the codec still has: an error. */
#define RECOVERABLE(err) ((err) != -ESTRPIPE)
#define PCM_NAME DAC_GUARD_PCM

/* The delay is the one thing that other threads ask while somebody closes.  They
 * take the PCM from here, not g_pcm: it is here from the end of out_open() until
 * right before snd_pcm_close().  The lock is held while asking, so the PCM cannot
 * go away meanwhile, but never while closing: a close that hangs holds nobody up.
 * g_pcm itself stays until the PCM is closed, so that out_open() refuses. */
static pthread_mutex_t g_ask_mu = PTHREAD_MUTEX_INITIALIZER;
static snd_pcm_t *g_ask_pcm;

static void ask_from(snd_pcm_t *pcm) {
    pthread_mutex_lock(&g_ask_mu);
    g_ask_pcm = pcm;
    pthread_mutex_unlock(&g_ask_mu);
}
#define ASK_FROM(pcm) ask_from(pcm)

static long out_delay_frames_local(void) {
    snd_pcm_sframes_t delay = 0;
    if (!OUTPUT_OK()) return 0;     /* also after sleep */
    pthread_mutex_lock(&g_ask_mu);
    if (!g_ask_pcm || snd_pcm_delay(g_ask_pcm, &delay) < 0 || delay < 0) delay = 0;
    pthread_mutex_unlock(&g_ask_mu);
    return (long)delay;
}

/* Always the hardware volume: without its table there is no sound at all, and
 * out_open() is what writes it. */
static int out_volume_table_ready(void) { return 0; }

/* Volume 0 stays 0 whatever the trim, and a trim can only make it quieter. */
static void out_hw_volume_set(int volume, int trim_steps) {
    volume = audio_clamp_volume(volume);
    if (trim_steps > 0) trim_steps = 0;
    dac_guard_set_volume(volume > 0 ? volume + trim_steps : 0);
}

/* No calibration, and the guard sets the rest of the mixer. */
static void out_hw_volume_raw_set(int raw) { (void)raw; }
static void out_mixer_prepare(int is_bt) { (void)is_bt; }
static void apply_route(void) {}

#else
#define OUTPUT_OK() 1
#define OUTPUT_OFF() ((void)0)
#define WRITE_OK() 1
#define RECOVERABLE(err) 1
#define PCM_NAME g_eng.pcm_device
#define ASK_FROM(pcm) ((void)0)
#endif

#endif /* PLAYER_AUDIO_OUT_ALSA_GUARD_H */
