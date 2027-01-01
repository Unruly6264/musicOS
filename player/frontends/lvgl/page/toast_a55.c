/* page/toast_a55.c - toast.h for NW-A55, in place of toast.c.
 *
 * Polish messages are longer than one line of the screen and some of them are
 * warnings, so here a toast
 *   - wraps: at most 440 px wide, as many lines as the text needs, growing
 *     upwards from the bottom edge;
 *   - stays for as long as its text takes to read;
 *   - when it is a warning about the sound or the USB mode, is not covered by
 *     the next one: that one waits for its turn;
 *   - is not kept on screen by the same text coming again and again. */
#include "frontends/lvgl/page/toast.h"
#include "frontends/lvgl/ui/ui_theme.h"
#include "frontends/lvgl/ui/ui_widgets.h"
#include "shared/i18n.h"

#include <stdlib.h>
#include <string.h>

#define TOAST_W       440    /* all of it, with padding and border */
#define TOAST_PAD_X   16
#define TOAST_BORDER  1
#define TOAST_TEXT    256    /* ui_show_toast() has no longer ones */
#define TOAST_WAITING 4      /* warnings behind the one on screen */
/* 1.7 s for up to 19 characters, 4 s for 50, 7 s for 90. */
#define TOAST_MIN_MS  1700
#define TOAST_MAX_MS  12000
#define TOAST_BASE_MS 250
#define TOAST_CHAR_MS 75
/* A text that came again while it was on screen is not shown again until it
 * has been away for this long. */
#define TOAST_REST_MS 2000

struct Toast {
    lv_obj_t *label;
    lv_timer_t *timer;
    char now[TOAST_TEXT];        /* on screen, or the last one that was */
    int shown, warning;          /* `now` is on screen, is a warning */
    int repeated;                /* `now` came again while on screen */
    uint32_t hidden_at;
    /* What came during a warning: the other warnings in their order, then
     * only the newest of the rest. */
    char next[TOAST_WAITING][TOAST_TEXT];
    int waiting;
    char last[TOAST_TEXT];
};

/* What is wrong with the sound, or why USB storage did not start or stop. */
static const UiStrId k_warnings[] = {
#if MUSICOS_FEATURE_DAC_GUARD
    STR_DM_DAC_NO_TABLE, STR_DM_DAC_STUCK, STR_DM_DAC_REFUSED,
#endif
    STR_DM_TRIAL_CONFIRM_FIRST,
    STR_DM_STOR_RO_INTERNAL, STR_DM_STOR_NO_KERNEL_UMS, STR_DM_STOR_NEED_USB,
    STR_DM_STOR_UNMOUNT_SD, STR_DM_STOR_NO_SD, STR_DM_STOR_RUN_DIR_ERR,
    STR_DM_STOR_RECOVER_REBOOT, STR_DM_STOR_STATE_ERR, STR_DM_STOR_USB_BUSY,
    STR_DM_STOR_SD_ONLY, STR_DM_STOR_UMS_CFG_ERR, STR_DM_STOR_UMS_EN_ERR,
    STR_DM_STOR_UMS_SWITCH_ERR, STR_DM_STOR_UMS_LOCKED, STR_DM_STOR_UMS_IN_MENU,
    STR_DM_STOR_INTERNAL_BUSY, STR_DM_STOR_ADB_RESTORE_ERR,
    STR_SET_STOR_UMS_STOP_ERR, STR_SET_STOR_UMS_NO_USB, STR_SET_STOR_UMS_UNSUP,
    STR_SET_STOR_UMS_START_ERR, STR_SET_STOR_UMS_UNPLUGGED,
};

static int is_warning(const char *text) {
    for (size_t i = 0; i < sizeof(k_warnings) / sizeof(k_warnings[0]); i++)
        if (!strcmp(text, TR(k_warnings[i]))) return 1;
    return 0;
}

/* Characters, not bytes: a Polish letter has two. */
static uint32_t reading_ms(const char *text) {
    uint32_t chars = 0;
    for (; *text; text++) chars += ((unsigned char)*text & 0xC0) != 0x80;
    uint32_t ms = TOAST_BASE_MS + chars * TOAST_CHAR_MS;
    return LV_CLAMP(TOAST_MIN_MS, ms, TOAST_MAX_MS);
}

/* A text that is too long loses whole characters. */
static void copy_text(char *to, const char *text) {
    size_t n = strlen(text);
    if (n >= TOAST_TEXT)
        for (n = TOAST_TEXT - 1; n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80; n--) {}
    memcpy(to, text, n);
    to[n] = '\0';
}

static void show_now(Toast *t, const char *text) {
    copy_text(t->now, text);
    t->shown = 1;
    t->warning = is_warning(t->now);
    t->repeated = 0;
    lv_label_set_text(t->label, t->now);

    /* Pixels of the panel, so without the scaling inside lv_obj_set_width(). */
    const int edge = 2 * ui_sz(TOAST_PAD_X) + 2 * TOAST_BORDER;
    lv_point_t size;
    lv_text_get_size(&size, t->now, lv_obj_get_style_text_font(t->label, 0), 0,
                     lv_obj_get_style_text_line_space(t->label, 0),
                     ui_sz(TOAST_W) - edge, LV_TEXT_FLAG_NONE);
    (lv_obj_set_width)(t->label, size.x + edge);
    lv_obj_align(t->label, LV_ALIGN_BOTTOM_MID, 0, -22);
    ui_set_hidden(t->label, 0);

    lv_timer_set_period(t->timer, reading_ms(t->now));
    lv_timer_reset(t->timer);
    lv_timer_resume(t->timer);
}

static void over_cb(lv_timer_t *timer) {
    Toast *t = (Toast *)lv_timer_get_user_data(timer);
    if (t->waiting > 0) {
        show_now(t, t->next[0]);
        t->waiting--;
        memmove(t->next[0], t->next[1], (size_t)t->waiting * TOAST_TEXT);
    } else if (t->last[0]) {
        show_now(t, t->last);
        t->last[0] = '\0';
    } else {
        ui_set_hidden(t->label, 1);
        t->shown = 0;
        t->hidden_at = lv_tick_get();
        lv_timer_pause(timer);
    }
}

static void wait_for_turn(Toast *t, const char *text) {
    if (!is_warning(text)) {
        copy_text(t->last, text);
        return;
    }
    for (int i = 0; i < t->waiting; i++)
        if (!strcmp(t->next[i], text)) return;
    if (t->waiting < TOAST_WAITING) copy_text(t->next[t->waiting++], text);
}

void toast_show(Toast *t, const char *text) {
    if (!t || !text || !text[0]) return;
    int same = !strncmp(t->now, text, TOAST_TEXT - 4);
    if (t->shown && same) {
        t->repeated = 1;
        return;
    }
    if (same && t->repeated && lv_tick_elaps(t->hidden_at) < TOAST_REST_MS) return;
    if (t->shown && t->warning) wait_for_turn(t, text);
    else show_now(t, text);
}

Toast *toast_create(lv_obj_t *parent, const UiFonts *fonts) {
    if (!parent || !fonts) return NULL;
    Toast *t = calloc(1, sizeof(*t));
    if (!t) return NULL;

    lv_obj_t *l = ui_label_new_overflow(parent, "", fonts->text_xs, C_TEXT, 0, 0);
    lv_obj_set_style_bg_color(l, C_ELEV, 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(l, TOAST_BORDER, 0);
    lv_obj_set_style_border_color(l, C_LINE, 0);
    lv_obj_set_style_radius(l, 3, 0);
    lv_obj_set_style_pad_left(l, TOAST_PAD_X, 0);
    lv_obj_set_style_pad_right(l, TOAST_PAD_X, 0);
    lv_obj_set_style_pad_top(l, 9, 0);
    lv_obj_set_style_pad_bottom(l, 9, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    ui_set_hidden(l, 1);

    t->label = l;
    t->timer = lv_timer_create(over_cb, TOAST_MIN_MS, t);
    lv_timer_pause(t->timer);
    return t;
}

void toast_raise(Toast *t) {
    if (t) lv_obj_move_foreground(t->label);
}

lv_obj_t *toast_obj(const Toast *t) { return t ? t->label : NULL; }

int toast_visible(const Toast *t) {
    return t && !lv_obj_has_flag(t->label, LV_OBJ_FLAG_HIDDEN);
}

void toast_destroy(Toast *t) {
    if (!t) return;
    lv_timer_delete(t->timer);
    /* The label belongs to the screen root, which ui.c deletes. */
    free(t);
}
