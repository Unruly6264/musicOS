/* dac_clock.h - did the device sleep since the tables were written?
 *
 * Private to dac_guard.c, which cannot rely on being told.  The kernel sets the
 * wall clock again when it wakes up, while CLOCK_MONOTONIC stands still, so the
 * difference jumps.  CLOCK_BOOTTIME would be the clock for this, but on the
 * 3.10 kernel of MediaTek it equals CLOCK_MONOTONIC (daemon_poll.c): it is only
 * an addition.  Whoever sets the time, by hand or from the network, looks like
 * sleep too, which only costs a stop and a new table.
 *
 * Between two readings the thread may be stopped for any time.  So a difference
 * is a range, from a wall clock read between two monotonic ones, and only two
 * ranges that do not meet are a jump.  Adjusting the speed of the clock moves
 * both clocks alike.  No lock and no question to the codec: this runs before
 * every write of samples. */
#ifndef PLAYER_AUDIO_DAC_CLOCK_H
#define PLAYER_AUDIO_DAC_CLOCK_H

#include <stdatomic.h>
#include <stdint.h>
#include <time.h>

#ifndef DAC_GUARD_CLOCK         /* a test has its own */
#define DAC_GUARD_CLOCK clock_gettime
#endif
#define CLOCK_SLACK_NS 5000000

static const clockid_t k_clocks[] = {
    CLOCK_REALTIME,
#ifdef CLOCK_BOOTTIME
    CLOCK_BOOTTIME,
#endif
};
#define CLOCKS (sizeof(k_clocks) / sizeof(k_clocks[0]))
static struct { _Atomic int64_t lo, hi; } g_awake_mark[CLOCKS];

static int64_t clock_ns(clockid_t id) {
    struct timespec ts = { 0, 0 };
    (void)DAC_GUARD_CLOCK(id, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

/* How far the clock is ahead of the monotonic one: at least lo, at most hi. */
static void clock_ahead(clockid_t id, int64_t *lo, int64_t *hi) {
    int64_t before = clock_ns(CLOCK_MONOTONIC), t = clock_ns(id);
    *lo = t - clock_ns(CLOCK_MONOTONIC);
    *hi = t - before;
}

static void sleep_mark(void) {
    for (size_t i = 0; i < CLOCKS; i++) {
        int64_t lo, hi;
        clock_ahead(k_clocks[i], &lo, &hi);
        atomic_store(&g_awake_mark[i].lo, lo);
        atomic_store(&g_awake_mark[i].hi, hi);
    }
}

/* 1: it slept since sleep_mark(), or the time was set. */
static int slept(void) {
    for (size_t i = 0; i < CLOCKS; i++) {
        int64_t lo, hi;
        clock_ahead(k_clocks[i], &lo, &hi);
        if (lo > atomic_load(&g_awake_mark[i].hi) + CLOCK_SLACK_NS ||
            hi < atomic_load(&g_awake_mark[i].lo) - CLOCK_SLACK_NS)
            return 1;
    }
    return 0;
}

#endif /* PLAYER_AUDIO_DAC_CLOCK_H */
