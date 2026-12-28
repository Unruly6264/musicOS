/* shared/hold.h - "hold the key for a while", counted by whoever gets the key.
 *
 * While the panel is on the shell has grabbed the keys, otherwise the daemon
 * gets them, so both count the hold that confirms the trial start (NW-A55).
 * Pure state, the caller supplies the milliseconds; wrap-around is fine. */
#ifndef PLAYER_SHARED_HOLD_H
#define PLAYER_SHARED_HOLD_H

#include <stdint.h>

#define TRIAL_HOLD_MS 3000u

/* Milliseconds from then to now.  The daemon reads the clock once per round and
 * the keys after that, so `then` can be slightly newer: that is 0, not 49 days. */
static inline uint32_t ms_since(uint32_t now, uint32_t then) {
    uint32_t t = now - then;
    return t > INT32_MAX ? 0 : t;
}

typedef struct {
    uint32_t since;
    uint8_t down;
    uint8_t fired;      /* reported once, until the key is released */
} HoldTimer;

static inline void hold_press(HoldTimer *h, uint32_t now) {
    if (h->down) return;        /* key repeat must not start over */
    h->down = 1;
    h->fired = 0;
    h->since = now;
}

static inline void hold_release(HoldTimer *h) {
    h->down = 0;
    h->fired = 0;
}

/* 0-100 for the progress bar. */
static inline int hold_percent(const HoldTimer *h, uint32_t now) {
    if (!h->down || h->fired) return 0;
    uint32_t t = ms_since(now, h->since);
    return t >= TRIAL_HOLD_MS ? 100 : (int)(t * 100u / TRIAL_HOLD_MS);
}

/* 1 exactly once, when the key has been down long enough. */
static inline int hold_fire(HoldTimer *h, uint32_t now) {
    if (!h->down || h->fired || ms_since(now, h->since) < TRIAL_HOLD_MS) return 0;
    h->fired = 1;
    return 1;
}

#endif /* PLAYER_SHARED_HOLD_H */
