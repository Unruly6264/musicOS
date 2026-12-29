/* trial.c - see trial.h. */
#include "frontends/lvgl/page/trial.h"
#include "frontends/lvgl/page/trial_state.h"
#include "frontends/lvgl/ui/ui_geometry.h"
#include "frontends/lvgl/ui/ui_theme.h"
#include "frontends/lvgl/ui/ui_widgets.h"
#include "shared/i18n.h"
#include "shared/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MARGIN   24
#define INNER_W  (UI_SCREEN_W - 2 * MARGIN)
#define CHECK_H  72
#define CHECK_Y  (UI_CONTENT_H - MARGIN - CHECK_H)
#define HOLD_H   112
#define HOLD_Y   (CHECK_Y - 16 - HOLD_H)
#define TRACK_H  12
#define TRACK_Y  (HOLD_Y - 16 - TRACK_H)

struct TrialUI {
    TrialState st;
    TrialUIHooks hooks;
    lv_obj_t *overlay, *clock, *msg, *sub, *track, *fill, *hold, *check;
    TrialMode drawn;
    int drawn_progress;
    int logged;
    char bar[64];
};

static void hold_cb(lv_event_t *e) {
    TrialUI *t = (TrialUI *)lv_event_get_user_data(e);
    trial_state_touch(&t->st, lv_event_get_code(e) == LV_EVENT_PRESSED, lv_tick_get());
}

static void check_cb(lv_event_t *e) {
    trial_state_check_first(&((TrialUI *)lv_event_get_user_data(e))->st);
}

static void tap_cb(lv_event_t *e) {
    TrialUI *t = (TrialUI *)lv_event_get_user_data(e);
    if (t->st.mode == TRIAL_RESULT) trial_state_tap(&t->st);
}

static lv_obj_t *text_new(lv_obj_t *parent, const lv_font_t *font, int y) {
    lv_obj_t *l = ui_label_new(parent, "", font, C_STRONG, MARGIN, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, INNER_W);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

TrialUI *trial_ui_create(lv_obj_t *parent, const UiFonts *fonts,
                         const TrialUIHooks *hooks) {
    if (!parent || !fonts || !hooks) return NULL;
    TrialUI *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->hooks = *hooks;

    lv_obj_t *ov = ui_obj_new(parent, 0, 0, UI_SCREEN_W, UI_CONTENT_H);
    lv_obj_set_style_bg_color(ov, C_BG, 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_COVER, 0);
    lv_obj_add_flag(ov, LV_OBJ_FLAG_CLICKABLE);
    ui_mark_interactive(ov);    /* no pull gesture starts here */
    lv_obj_add_event_cb(ov, tap_cb, LV_EVENT_CLICKED, t);
    t->overlay = ov;

    lv_label_set_text(text_new(ov, fonts->text_lg, 72), TR(STR_TRIAL_TITLE));
    t->clock = text_new(ov, fonts->text_xl, 128);
    t->msg = text_new(ov, fonts->text_lg, 216);
    t->sub = text_new(ov, fonts->text_sm, 312);
    lv_obj_set_style_text_color(t->sub, C_MUTED, 0);

    t->track = ui_obj_new(ov, MARGIN, TRACK_Y, INNER_W, TRACK_H);
    lv_obj_set_style_bg_color(t->track, C_TRACK, 0);
    lv_obj_set_style_bg_opa(t->track, LV_OPA_COVER, 0);
    t->fill = ui_obj_new(t->track, 0, 0, 0, TRACK_H);
    lv_obj_set_style_bg_color(t->fill, C_ACCENT, 0);
    lv_obj_set_style_bg_opa(t->fill, LV_OPA_COVER, 0);

    t->hold = ui_button(ov, MARGIN, HOLD_Y, INNER_W, HOLD_H, TR(STR_TRIAL_HOLD),
                        fonts->text_lg, UI_BTN_ACCENT, NULL, NULL);
    lv_obj_add_event_cb(t->hold, hold_cb, LV_EVENT_PRESSED, t);
    lv_obj_add_event_cb(t->hold, hold_cb, LV_EVENT_RELEASED, t);
    lv_obj_add_event_cb(t->hold, hold_cb, LV_EVENT_PRESS_LOST, t);
    t->check = ui_button(ov, MARGIN, CHECK_Y, INNER_W, CHECK_H, TR(STR_TRIAL_CHECK),
                         fonts->text_base, UI_BTN_OUTLINE, check_cb, t);
    ui_set_hidden(ov, 1);
    return t;
}

void trial_ui_destroy(TrialUI *t) {
    if (!t) return;
    if (t->overlay) lv_obj_delete(t->overlay);
    free(t);
}

int trial_ui_is_open(const TrialUI *t) {
    return t && (t->st.mode == TRIAL_FULL || t->st.mode == TRIAL_RESULT);
}

/* A toast does not count: it is small and takes no touches. */
static int hidden_by_younger(lv_obj_t *obj) {
    lv_obj_t *parent = lv_obj_get_parent(obj);
    uint32_t n = parent ? lv_obj_get_child_count(parent) : 0;
    for (uint32_t i = (uint32_t)lv_obj_get_index(obj) + 1; i < n; i++) {
        lv_obj_t *o = lv_obj_get_child(parent, (int32_t)i);
        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) &&
            lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return 1;
    }
    return 0;
}

static void show(lv_obj_t *obj, int on) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == !on) return;
    ui_set_hidden(obj, !on);
}

static void draw(TrialUI *t, uint32_t now) {
    static const struct { UiStrId msg, sub; } texts[] = {
        [TRIAL_MSG_LEFT]      = { STR_TRIAL_INFO, STR_TRIAL_HOW },
        [TRIAL_MSG_NO_TIMER]  = { STR_TRIAL_NO_TIMER, STR_TRIAL_HOW },
        [TRIAL_MSG_ENDING]    = { STR_TRIAL_ENDING, STR_EMPTY },
        [TRIAL_MSG_SAVING]    = { STR_TRIAL_SAVING, STR_EMPTY },
        [TRIAL_MSG_FAILED]    = { STR_TRIAL_FAILED_FMT, STR_TRIAL_HOW },
        [TRIAL_MSG_OFFLINE]   = { STR_TRIAL_OFFLINE, STR_TRIAL_INFO },
        [TRIAL_MSG_CONFIRMED] = { STR_TRIAL_CONFIRMED, STR_TRIAL_CONFIRMED_SUB },
    };
    TrialMsg m = trial_state_msg(&t->st);
    char time[16], text[160];
    trial_state_time(&t->st, time, sizeof(time));
    if (m == TRIAL_MSG_FAILED) snprintf(text, sizeof(text), TR(STR_TRIAL_FAILED_FMT), time);
    else snprintf(text, sizeof(text), "%s", TR(texts[m].msg));
    ui_label_set_if_changed(t->clock, time);
    ui_label_set_if_changed(t->msg, text);
    ui_label_set_if_changed(t->sub, TR(texts[m].sub));
    lv_color_t c = m == TRIAL_MSG_NO_TIMER || m == TRIAL_MSG_FAILED ? C_WARN
                 : m == TRIAL_MSG_CONFIRMED ? C_ACCENT : C_STRONG;
    if (!lv_color_eq(lv_obj_get_style_text_color(t->msg, 0), c))
        lv_obj_set_style_text_color(t->msg, c, 0);

    int can = trial_state_can_confirm(&t->st);
    int full = t->st.mode == TRIAL_FULL;
    show(t->clock, full);
    show(t->track, full);
    show(t->hold, full);
    show(t->check, trial_state_can_check(&t->st));
    lv_opa_t opa = can ? LV_OPA_COVER : LV_OPA_40;
    if (lv_obj_get_style_opa(t->hold, 0) != opa) lv_obj_set_style_opa(t->hold, opa, 0);
    int p = trial_state_progress(&t->st, now);
    if (p != t->drawn_progress) {
        t->drawn_progress = p;
        lv_obj_set_width(t->fill, INNER_W * p / 100);
    }
}

static void draw_bar(TrialUI *t) {
    char text[64] = "";
    if (t->st.mode == TRIAL_BAR) {
        char time[16];
        trial_state_time(&t->st, time, sizeof(time));
        if (trial_state_msg(&t->st) == TRIAL_MSG_NO_TIMER)
            snprintf(text, sizeof(text), "%s", TR(STR_TRIAL_BAR_NO_TIMER));
        else snprintf(text, sizeof(text), TR(STR_TRIAL_BAR_FMT), time);
    }
    if (!strcmp(text, t->bar)) return;
    snprintf(t->bar, sizeof(t->bar), "%s", text);
    t->hooks.bar(t->hooks.ctx, text[0] ? text : NULL);
}

void trial_ui_tick(TrialUI *t, const MfTrialView *v, int online, int panel_on,
                   unsigned commits, uint32_t now) {
    if (!t) return;
    int visible = panel_on && !hidden_by_younger(t->overlay) &&
                  !hidden_by_younger(lv_obj_get_parent(t->overlay));
    unsigned todo = trial_state_update(&t->st, v, online, visible, commits, now);
    int open = trial_ui_is_open(t);
    if (t->st.mode != t->drawn) {
        int was_open = t->drawn == TRIAL_FULL || t->drawn == TRIAL_RESULT;
        LOG_I("trial", "screen %d -> %d\n", t->drawn, t->st.mode);
        t->drawn = t->st.mode;
        if (open && !was_open) {
            lv_obj_move_foreground(t->overlay);
            t->hooks.opened(t->hooks.ctx);
        }
        show(t->overlay, open);
    }
    if (open) draw(t, now);
    draw_bar(t);
    if (todo & TRIAL_DO_REDRAW) lv_obj_invalidate(t->clock);
    if ((todo & TRIAL_DO_SHOWN) && !t->logged) {
        t->logged = 1;
        LOG_I("trial", "screen shown\n");  /* a55/S00b-a55log looks for it */
    }
    if (todo & (TRIAL_DO_SHOWN | TRIAL_DO_HIDDEN))
        t->hooks.shown(t->hooks.ctx, (todo & TRIAL_DO_SHOWN) != 0);
    if (todo & TRIAL_DO_CONFIRM) t->hooks.confirm(t->hooks.ctx);
}

int trial_ui_key(TrialUI *t, int keycode, int down, uint32_t now) {
    return t ? trial_state_key(&t->st, keycode, down, now) : 0;
}

void trial_ui_keys_lost(TrialUI *t) {
    if (t) trial_state_keys_lost(&t->st);
}

void trial_ui_bar_tapped(TrialUI *t) {
    if (t && t->st.mode == TRIAL_BAR) trial_state_tap(&t->st);
}
