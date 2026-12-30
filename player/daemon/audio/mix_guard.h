/* mix_guard.h - how mix.c opens the output behind dac_guard.c.
 *
 * Private to mix.c.  On NW-A55 (MUSICOS_FEATURE_DAC_GUARD) opening can take
 * seconds, and volume keys, the screen and whoever stops the session ask for
 * g_mu: it is not held meanwhile.  Until the output is open mix_is_open() says
 * 0, a second mix_open() is refused, and mix_close() makes the first one give
 * up.  A mix_open() that comes during mix_close() waits for the end of it: it
 * must not get the "give up" that is meant for the other one, nor the output and
 * the buffers that are just being released.  Elsewhere the names below are what
 * mix.c always did. */
#ifndef PLAYER_AUDIO_MIX_GUARD_H
#define PLAYER_AUDIO_MIX_GUARD_H

#include "shared/platform.h"

#if MUSICOS_FEATURE_DAC_GUARD
#include "daemon/audio/dac_guard.h"

static int g_opening;           /* all under g_mu */
static int g_open_stopped;      /* mix_close() came while it was opening */
static int g_closing;           /* somebody is inside mix_close() */

#define SESSION_OPENING() g_opening

/* Holds g_mu before and after, not in between. */
static int session_output_open(OutputSpec *spec) {
    g_opening = 1;
    g_open_stopped = 0;
    pthread_mutex_unlock(&g_mu);
    int rc = audio_out_ops.open(spec);
    pthread_mutex_lock(&g_mu);
    if (g_open_stopped && rc == 0) {
        audio_out_ops.close(0);
        rc = -1;
    }
    g_opening = 0;
    pthread_cond_broadcast(&g_cv);
    return rc;
}

/* Holds g_mu.  Returns when the output is closed again. */
static void session_open_stop(void) {
    g_open_stopped = 1;
    dac_guard_cancel(1);
    while (g_opening) pthread_cond_wait(&g_cv, &g_mu);
    dac_guard_cancel(0);
}

/* These three hold g_mu too. */
static void session_close_wait(void) {
    while (g_closing) pthread_cond_wait(&g_cv, &g_mu);
}
static void session_close_begin(void) {
    session_close_wait();
    g_closing = 1;
}
static void session_close_end(void) {
    g_closing = 0;
    pthread_cond_broadcast(&g_cv);
}
/* The output is closed; does not hold it. */
static void session_closed(void) {
    pthread_mutex_lock(&g_mu);
    session_close_end();
    pthread_mutex_unlock(&g_mu);
}

#else
#define SESSION_OPENING() 0
#define session_output_open(spec) audio_out_ops.open(spec)
#define session_open_stop() ((void)0)
#define session_close_wait() ((void)0)
#define session_close_begin() ((void)0)
#define session_close_end() ((void)0)
#define session_closed() ((void)0)
#endif

#endif /* PLAYER_AUDIO_MIX_GUARD_H */
