/* trial_state.h - what the trial start screen of NW-A55 shows and accepts.
 *
 * Pure state without LVGL, tested by tests/trial_state_test.c; the widgets are
 * in page/trial.c.  The truth is in the daemon (MfTrialView): this only decides
 * between the full screen, the line in the status bar and the result, and
 * counts how long Play or the button is held.  UI thread only; the caller
 * supplies the milliseconds, wrap-around is fine. */
#ifndef PLAYER_TRIAL_STATE_H
#define PLAYER_TRIAL_STATE_H

#include "musicos_frontend/mf_view.h"
#include "shared/hold.h"

#include <stddef.h>
#include <stdint.h>

#define TRIAL_REPORT_MS  500u   /* the daemon wants to hear within 2 s */
#define TRIAL_ANSWER_MS  3000u  /* a confirmation has to show an effect by then */
#define TRIAL_RESULT_MS  5000u
#define TRIAL_LAST_S     60     /* the screen opens by itself, once */

typedef enum { TRIAL_NONE = 0, TRIAL_FULL, TRIAL_BAR, TRIAL_RESULT } TrialMode;

typedef enum {
    TRIAL_MSG_LEFT = 0,     /* restarts into Sony's system in ... */
    TRIAL_MSG_NO_TIMER,     /* nobody seems to count */
    TRIAL_MSG_ENDING,       /* time is up, too late to confirm */
    TRIAL_MSG_SAVING,
    TRIAL_MSG_FAILED,       /* not saved, may be tried again */
    TRIAL_MSG_OFFLINE,      /* no word from the daemon */
    TRIAL_MSG_CONFIRMED
} TrialMsg;

/* What the caller has to do after trial_state_update(). */
#define TRIAL_DO_CONFIRM (1u << 0)
#define TRIAL_DO_SHOWN   (1u << 1)  /* report: the full screen is being drawn */
#define TRIAL_DO_HIDDEN  (1u << 2)  /* report: it no longer is */
#define TRIAL_DO_REDRAW  (1u << 3)  /* draw something, or there is no proof */

typedef struct {
    MfTrialView view;       /* the last one known */
    TrialMode mode;
    uint8_t online;
    uint8_t visible;        /* nothing above it and the panel is on */
    uint8_t last_minute;    /* has opened by itself */
    uint8_t reported;       /* the daemon believes it is shown */
    uint8_t waiting;        /* confirmed here, no effect seen yet */
    uint8_t refused;        /* and none came */
    uint8_t play_down;
    uint8_t play_ours;      /* pressed on the full screen: so is its release */
    HoldTimer key, touch;
    uint32_t report_at, asked_at, result_at;
    unsigned commits;
} TrialState;

/* `commits` counts frames that reached the panel. */
unsigned trial_state_update(TrialState *s, const MfTrialView *v, int online,
                            int visible, unsigned commits, uint32_t now);

/* 1: the key belongs to the trial screen, nobody else may act on it. */
int trial_state_key(TrialState *s, int keycode, int down, uint32_t now);
/* The keys went back to the daemon; a release will not be seen any more. */
void trial_state_keys_lost(TrialState *s);
void trial_state_touch(TrialState *s, int down, uint32_t now);

void trial_state_check_first(TrialState *s);    /* full screen -> status bar */
void trial_state_tap(TrialState *s);            /* status bar or result tapped */

int trial_state_can_confirm(const TrialState *s);
int trial_state_can_check(const TrialState *s);
int trial_state_progress(const TrialState *s, uint32_t now);    /* 0-100 */
TrialMsg trial_state_msg(const TrialState *s);
/* "4:37", or "-:--" when unknown. */
void trial_state_time(const TrialState *s, char *buf, size_t cap);

#endif /* PLAYER_TRIAL_STATE_H */
