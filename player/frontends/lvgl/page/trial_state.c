/* trial_state.c - see trial_state.h. */
#include "frontends/lvgl/page/trial_state.h"

#include <stdio.h>

static void drop_holds(TrialState *s) {
    hold_release(&s->key);
    hold_release(&s->touch);
}

int trial_state_can_confirm(const TrialState *s) {
    return s->mode == TRIAL_FULL && s->online && s->visible && s->view.active &&
           !s->view.ending && !s->view.saving && !s->waiting;
}

int trial_state_can_check(const TrialState *s) {
    return s->mode == TRIAL_FULL && !s->view.saving && !s->waiting;
}

static void open_full(TrialState *s, unsigned commits, uint32_t now) {
    s->mode = TRIAL_FULL;
    s->commits = commits;       /* older frames prove nothing */
    s->report_at = now;
}

unsigned trial_state_update(TrialState *s, const MfTrialView *v, int online,
                            int visible, unsigned commits, uint32_t now) {
    unsigned todo = 0;
    /* After a reconnect the view is empty until the daemon has answered. */
    s->online = online && v->present;
    s->visible = visible != 0;
    if (s->online) {
        int was_active = s->view.active;
        s->view = *v;
        if (v->active) {
            if (s->mode == TRIAL_NONE || s->mode == TRIAL_RESULT)
                open_full(s, commits, now);
            if (v->left >= 0 && v->left <= TRIAL_LAST_S && !s->last_minute) {
                s->last_minute = 1;
                if (s->mode == TRIAL_BAR) open_full(s, commits, now);
            }
        } else if (was_active) {
            s->mode = TRIAL_RESULT;
            s->result_at = now;
        }
    }
    if (s->mode == TRIAL_NONE) return 0;
    if (s->mode == TRIAL_RESULT && now - s->result_at >= TRIAL_RESULT_MS)
        s->mode = TRIAL_NONE;

    if (s->waiting) {
        if (s->view.saving || !s->view.active) {
            s->waiting = 0;
        } else if (now - s->asked_at >= TRIAL_ANSWER_MS) {
            s->waiting = 0;
            s->refused = 1;
        }
    }
    if (s->view.saving) s->refused = 0;

    if (!trial_state_can_confirm(s)) {
        /* Not when it has just been counted: until the release it stays so. */
        if (!s->key.fired) hold_release(&s->key);
        if (!s->touch.fired) hold_release(&s->touch);
    } else if (hold_fire(&s->key, now) || hold_fire(&s->touch, now)) {
        s->key.fired = s->key.down;
        s->touch.fired = s->touch.down;
        s->waiting = 1;
        s->refused = 0;
        s->asked_at = now;
        todo |= TRIAL_DO_CONFIRM;
    }

    if (s->mode == TRIAL_FULL && s->visible) {
        if (now - s->report_at >= TRIAL_REPORT_MS) {
            s->report_at = now;
            todo |= TRIAL_DO_REDRAW;
            if (commits != s->commits) {
                s->commits = commits;
                s->reported = 1;
                todo |= TRIAL_DO_SHOWN;
            }
        }
    } else {
        s->commits = commits;
        if (s->reported) {
            s->reported = 0;
            todo |= TRIAL_DO_HIDDEN;
        }
    }
    return todo;
}

/* The two other models send ENTER for Play; which one the A55 sends is not
 * known yet, so all three count (the daemon does the same). */
static int is_play(int keycode) {
    return keycode == 28 /* KEY_ENTER */ || keycode == 164 /* KEY_PLAYPAUSE */ ||
           keycode == 207 /* KEY_PLAY */;
}

int trial_state_key(TrialState *s, int keycode, int down, uint32_t now) {
    if (!is_play(keycode)) return 0;
    int ours = s->play_ours;
    if (!down) {
        s->play_down = s->play_ours = 0;
        hold_release(&s->key);
        return ours;
    }
    if (s->play_down) return ours;      /* key repeat */
    s->play_down = 1;
    if (s->mode != TRIAL_FULL || !s->visible) return 0;
    s->play_ours = 1;
    if (trial_state_can_confirm(s)) hold_press(&s->key, now);
    return 1;
}

void trial_state_keys_lost(TrialState *s) {
    s->play_down = s->play_ours = 0;
    hold_release(&s->key);
}

void trial_state_touch(TrialState *s, int down, uint32_t now) {
    if (!down) hold_release(&s->touch);
    else if (trial_state_can_confirm(s)) hold_press(&s->touch, now);
}

void trial_state_check_first(TrialState *s) {
    if (!trial_state_can_check(s)) return;
    s->mode = TRIAL_BAR;
    drop_holds(s);
}

void trial_state_tap(TrialState *s) {
    /* The next update takes the frame count of the moment as its start. */
    if (s->mode == TRIAL_BAR) s->mode = TRIAL_FULL;
    else if (s->mode == TRIAL_RESULT) s->mode = TRIAL_NONE;
}

int trial_state_progress(const TrialState *s, uint32_t now) {
    if (!trial_state_can_confirm(s)) return 0;
    int p = hold_percent(&s->key, now), t = hold_percent(&s->touch, now);
    if (t > p) p = t;
    return s->view.hold > p ? (int)s->view.hold : p;
}

TrialMsg trial_state_msg(const TrialState *s) {
    if (s->mode == TRIAL_RESULT) return TRIAL_MSG_CONFIRMED;
    if (!s->online) return TRIAL_MSG_OFFLINE;
    if (s->view.saving || s->waiting) return TRIAL_MSG_SAVING;
    if (s->view.ending) return TRIAL_MSG_ENDING;
    if (s->view.failed || s->refused) return TRIAL_MSG_FAILED;
    if (!s->view.timer_ok) return TRIAL_MSG_NO_TIMER;
    return TRIAL_MSG_LEFT;
}

void trial_state_time(const TrialState *s, char *buf, size_t cap) {
    int t = s->online ? (int)s->view.left : -1;
    if (t < 0) snprintf(buf, cap, "-:--");
    else snprintf(buf, cap, "%d:%02d", t / 60, t % 60);
}
