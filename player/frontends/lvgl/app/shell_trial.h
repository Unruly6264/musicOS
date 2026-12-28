/* shell_trial.h - the trial start screen (page/trial.h) wired to the SDK, the
 * keys, the status bar and the panel.  Empty without MUSICOS_FEATURE_TRIAL. */
#ifndef MUSICOS_SHELL_TRIAL_H
#define MUSICOS_SHELL_TRIAL_H

#include "shared/platform.h"

#if MUSICOS_FEATURE_TRIAL
void shell_trial_init(void);        /* after indev_lvgl_init() */
void shell_trial_tick(void);        /* once per main loop, after mf_tick() */
int  shell_trial_key(int keycode, int down);    /* 1: do nothing else with it */
void shell_trial_keys_lost(void);
int  shell_trial_active(void);      /* 1 until the start has been confirmed */
#else
static inline void shell_trial_init(void) {}
static inline void shell_trial_tick(void) {}
static inline int shell_trial_key(int keycode, int down) { (void)keycode; (void)down; return 0; }
static inline void shell_trial_keys_lost(void) {}
static inline int shell_trial_active(void) { return 0; }
#endif

#endif /* MUSICOS_SHELL_TRIAL_H */
