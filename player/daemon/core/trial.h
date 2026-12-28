/* core/trial.h - trial start of musicOS on NW-A55.
 *
 * The boot script S00a55-trial restarts the player into Sony's system after
 * 5 minutes unless `S00a55-trial confirm` succeeds.  This module shows that to
 * the frontend and runs the confirmation; it never decides about the restart.
 *
 * The files of the script are the truth, not the memory of this process, so a
 * restarted daemon loses nothing:
 *   /run/trial-boot.ok     exists: confirmed.  Anything else is "not yet".
 *   /run/trial-boot.left   seconds left
 *   /run/trial-boot.end    leads nowhere: the restart has begun
 *
 * Threading: daemon main loop only, except trial_blocks_ums(), which reads
 * just the files and is also called by the --storage-helper process.
 * Without MUSICOS_FEATURE_TRIAL (ZX300A, WM1A) there is no trial start: every
 * function answers "confirmed" and does nothing. */
#ifndef PLAYER_CORE_TRIAL_H
#define PLAYER_CORE_TRIAL_H

#include <stdint.h>

#include "shared/wire/json.h"

/* The user has to see what is being confirmed: the frontend reports frames of
 * the full trial screen, and without a recent one nothing can be confirmed. */
#define TRIAL_SHOWN_MS  2000u
/* `left` changes every second. */
#define TRIAL_STALL_MS  4000u
/* At the end it stays at 1 while the player syncs and restarts. */
#define TRIAL_END_MS   35000u
/* The script gives up by itself after 10 s. */
#define TRIAL_SAVE_MS  15000u

typedef struct {
    int active;     /* not confirmed; everything below matters only then */
    int left;       /* seconds, -1: unknown */
    int timer_ok;   /* 0: nobody seems to count */
    int ending;     /* time is up, the player is about to restart */
    int saving;     /* a confirmation is running */
    int failed;     /* the last one did not succeed */
    int hold;       /* 0-100: Play held, as far as the daemon gets the key */
} TrialSnapshot;

typedef enum {
    TRIAL_STARTED = 0,
    TRIAL_ALREADY,      /* confirmed before */
    TRIAL_NOT_SHOWN,    /* no recent frame of the trial screen */
    TRIAL_TOO_LATE,     /* the restart has begun */
    TRIAL_NO_SCRIPT     /* could not be started */
} TrialResult;

/* How the confirmation runs.  The device starts the boot script; the browser
 * simulator, which has no processes, brings its own. */
typedef struct {
    int (*start)(void);     /* 0: running now */
    int (*running)(void);
} TrialRunner;

/* Tests and the simulator: other folder than /run, other script or runner.
 * NULL folder: no trial start (default of the desktop build). */
void trial_setup(const char *dir, const char *script, const TrialRunner *runner);

/* Every 100 ms or so.  `screen_on` 0 withdraws the reported frames.  Returns 1
 * when the snapshot has changed. */
int trial_tick(uint32_t now, int screen_on);
void trial_snapshot(TrialSnapshot *out);

/* The frontend has drawn the full trial screen (1) or put it away (0). */
void trial_shown(int on, uint32_t now);
TrialResult trial_confirm(uint32_t now);

/* Play as the daemon gets it.  Returns 1 when it belongs to the trial screen
 * and must not reach the player. */
int trial_play_key(int down, uint32_t now);
int trial_busy(void);       /* poll faster: key held or confirmation running */

int trial_active(void);
/* USB mode gives the partition with the marker to a computer. */
int trial_blocks_ums(void);

void trial_write_json(JsonWriter *w, const char *key);

#endif /* PLAYER_CORE_TRIAL_H */
