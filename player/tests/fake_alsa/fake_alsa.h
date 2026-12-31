/* fake_alsa.h - the made-up codec of NW-A55 behind fake_alsa.c.
 *
 * Names, items and first values as in Sony's driver (cxd3778gf.c), except that
 * every setting starts at something else than dac_guard.c wants, so that one it
 * forgets is noticed.  Every call takes one lock; the fields below are for the
 * test while nothing else runs, or inside fake_watch().
 *
 * While "standby" is 1 the codec sleeps: "output device" reads "off", ignores
 * "off", and has its old value again after waking up; every other control keeps
 * what is written meanwhile.  Writing "standby" 0 wakes it, but like the driver
 * only if an output, an input or the PCM is on; without any of them it falls
 * asleep by itself. */
#ifndef FAKE_ALSA_H
#define FAKE_ALSA_H

struct fake_control {
    const char *name;
    int list;                   /* a list of items, otherwise a number */
    const char *items[9];
    long value;
    /* What is wrong with it. */
    int missing, count, wrong_type;
    int read_error, write_error;    /* the call fails */
    int deaf;                       /* a write succeeds and changes nothing */
    /* 1: the driver changes it to `then` by itself when the PCM is opened, gets
     * its parameters, is prepared, or when "headphone" is switched on. */
    int on_open, on_hw_params, on_prepare, on_headphone;
    long then;
};

void fake_reset(void);
struct fake_control *fake_control(const char *name);    /* NULL if unknown */
long fake_value(const char *name);
int fake_item(const char *name, const char *item);      /* -1 if unknown */

/* The device sleeps.  As the kernel does, it stops every thread first: whatever
 * asks the codec, the PCM or a clock, or returns from usleep(), waits until this
 * is over, so nobody sees half of it.  The clocks go on by ms, and meanwhile()
 * is what else happens (it may be NULL and must not call anything of the fake).
 * pcm_tells: an open PCM is SUSPENDED from then on.  It takes no sample until it
 * is prepared again.  Sony's driver does not do that: a thread that was about to
 * write goes on and writes.  The codec wakes up later than the player: the driver
 * does that in fake_wake(). */
void fake_sleep(long ms, int pcm_tells, void (*meanwhile)(void));
void fake_wake(void);
extern _Atomic int fake_sleeps;         /* so many times */
extern int fake_pcm_told;               /* pcm_tells of the last time */
/* Called once, by the thread that is about to write samples and has nothing left
 * to ask before. */
typedef void (*fake_hook)(void);
extern _Atomic(fake_hook) fake_before_write;
/* Called once, by the thread that is about to try a lock: whatever it has seen
 * until then may be over when it has the lock. */
extern _Atomic(fake_hook) fake_before_trylock;
/* Called once, by the thread that has decided to ask a PCM for its delay and has
 * not done it yet. */
extern _Atomic(fake_hook) fake_before_delay;
/* So many times a PCM was asked that is not open (any more).  Such a handle is
 * only compared, never followed: the real library would read freed memory. */
extern _Atomic int fake_stale;
/* How long the calling thread asked usleep() to wait so far.  Unlike the clock it
 * does not count how slow the computer is. */
long fake_slept_ms(void);
/* What dac_clock.h asks instead of clock_gettime(). */
struct timespec;
int fake_clock(int id, struct timespec *ts);
void fake_clock_set(long ms);           /* the time is set, forward or back */
extern int fake_boottime_works;         /* it does not on the kernel of MediaTek */
extern _Atomic int fake_clock_slow_ms;  /* the thread is stopped before each answer */

extern int fake_card_gone;      /* every call fails; old handles stay dead */
extern int fake_deep_sleep;     /* opening the PCM does not wake the codec */
extern int fake_ctl_handles, fake_pcm_open;    /* open now */
extern int fake_writes;         /* of any control */

/* hw:0,0.  Its queue of 100 ms moves on only in snd_pcm_wait(), by the time
 * given there, so that nothing depends on the speed of the computer. */
extern struct fake_out {
    /* What is wrong with it: from the `after`th call on, `times` calls of the
     * function (its name without snd_pcm_) return `rc`. */
    const char *fail;
    int after, times, rc;
    int only_s16;
    int stands_still;           /* the queue never moves */
    /* What it got. */
    int format, channels, rate, queued;
    long frames;
    int opened, recovered, prepared, drained, dropped, paused;
    int last;                   /* first value of the last write */
} fake_out;

/* Called before anything is done, with the lock held.  what: "ctl", "info",
 * "read", "write", "pcm_open", "pcm_hw_params", "pcm_prepare", "pcm_start",
 * "pcm_writei", "pcm_pause", "pcm_drain", "pcm_drop", "pcm_close", and "wakes"
 * when a write to "standby" wakes the codec (value: the output it comes back with).
 * value: what a write is about to set, or the frames that writei takes. */
extern void (*fake_watch)(const char *what, const char *name, long value);

#endif /* FAKE_ALSA_H */
