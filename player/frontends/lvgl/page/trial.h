/* trial.h - trial start screen of NW-A55 (MUSICOS_FEATURE_TRIAL).
 *
 * After every start the player goes back to Sony's system in 5 minutes unless
 * the user confirms here.  Full screen below the status bar, or put away to one
 * line in the status bar.  What it shows is decided in trial_state.h; this file
 * only has the widgets.  UI thread only.  The object belongs to PlayerUI, the
 * shell feeds it once per loop. */
#ifndef PLAYER_PAGE_TRIAL_H
#define PLAYER_PAGE_TRIAL_H

#include "frontends/lvgl/ui/ui_fonts.h"
#include "musicos_frontend/mf_view.h"
#include "shared/platform.h"

#include "lvgl.h"

typedef struct TrialUI TrialUI;

typedef struct {
    void (*confirm)(void *ctx);         /* held for 3 s */
    void (*shown)(void *ctx, int on);   /* tell the daemon it can be seen */
    void (*opened)(void *ctx);          /* the full screen has come up */
    void (*bar)(void *ctx, const char *text);   /* status bar line, NULL: none */
    void *ctx;
} TrialUIHooks;

#if MUSICOS_FEATURE_TRIAL
/* `parent` is the content layer: the status bar stays visible. */
TrialUI *trial_ui_create(lv_obj_t *parent, const UiFonts *fonts,
                         const TrialUIHooks *hooks);
void trial_ui_destroy(TrialUI *t);
/* `commits` counts the frames that reached the panel. */
void trial_ui_tick(TrialUI *t, const MfTrialView *v, int online, int panel_on,
                   unsigned commits, uint32_t now);
/* 1: the key was meant for this screen. */
int trial_ui_key(TrialUI *t, int keycode, int down, uint32_t now);
void trial_ui_keys_lost(TrialUI *t);
void trial_ui_bar_tapped(TrialUI *t);
/* The full screen or the result is up; GPU scenes have to stay off. */
int trial_ui_is_open(const TrialUI *t);
#else
static inline int trial_ui_is_open(const TrialUI *t) { (void)t; return 0; }
static inline void trial_ui_destroy(TrialUI *t) { (void)t; }
static inline void trial_ui_bar_tapped(TrialUI *t) { (void)t; }
#endif

#endif /* PLAYER_PAGE_TRIAL_H */
