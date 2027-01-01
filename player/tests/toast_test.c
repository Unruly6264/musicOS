/* toast_test.c - the toast of NW-A55 (page/toast_a55.c) on a headless display:
 * lines, place, time, warnings and repeated texts.  Built as for the device:
 * the desktop build has no warnings about the sound chip.
 *
 *   make toast-test DEVICE=a55 [FONT=file with Polish letters] */
#include "frontends/lvgl/page/toast.h"
#include "frontends/lvgl/ui/ui_fonts.h"
#include "frontends/lvgl/ui/ui_geometry.h"
#include "shared/i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static uint8_t draw_buf[UI_SCREEN_W * 40 * 4];
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;
    lv_display_flush_ready(d);
}
static uint32_t now = 1000;
static uint32_t tick(void) { return now; }

static Toast *t;
static lv_obj_t *label;

static void run(int ms) {
    for (; ms > 0; ms -= 10) { now += 10; lv_timer_handler(); }
}
static void say(const char *text) { toast_show(t, text); }
static int seen(const char *text) {
    return toast_visible(t) && !strcmp(lv_label_get_text(label), text);
}
/* How long the toast stays from now on, in ms. */
static int stays(void) {
    int ms = 0;
    for (; toast_visible(t) && ms < 60000; ms += 10) run(10);
    return ms;
}
static void quiet(void) { stays(); run(5000); }
static int about(int ms, int want) { return abs(ms - want) <= 30; }

/* n characters in words of 9, every letter two bytes long. */
static const char *letters(int n) {
    static char buf[1024];
    buf[0] = '\0';
    for (int i = 0; i < n; i++) strcat(buf, i % 10 == 9 ? " " : "ż");
    return buf;
}

static void reading_time(void) {
    quiet(); say("Zapisano");   CHECK(about(stays(), 1700));
    quiet(); say(letters(19));  CHECK(about(stays(), 1700));
    quiet(); say(letters(50));  CHECK(about(stays(), 4000));
    quiet(); say(letters(90));  CHECK(about(stays(), 7000));
    quiet(); say(letters(127)); CHECK(about(stays(), 9775));
}

/* All of it on the screen, no line cut, the text inside. */
static int fits(void) {
    lv_area_t a;
    lv_point_t text;
    lv_obj_update_layout(label);
    lv_obj_get_coords(label, &a);
    lv_text_get_size(&text, lv_label_get_text(label), lv_obj_get_style_text_font(label, 0), 0,
                     lv_obj_get_style_text_line_space(label, 0),
                     lv_obj_get_content_width(label), LV_TEXT_FLAG_NONE);
    return a.x1 >= 20 && a.x2 <= UI_SCREEN_W - 21 && a.y1 >= 0 &&
           a.y2 == UI_SCREEN_H - 23 && lv_area_get_width(&a) <= 440 &&
           abs(a.x1 - (UI_SCREEN_W - 1 - a.x2)) <= 1 &&
           lv_obj_get_content_width(label) >= text.x && lv_obj_get_content_height(label) >= text.y;
}
static int lines(void) {
    lv_obj_update_layout(label);
    return (int)(lv_obj_get_content_height(label) /
                 lv_font_get_line_height(lv_obj_get_style_text_font(label, 0)));
}

static void place(void) {
    quiet(); say("OK"); CHECK(fits() && lines() == 1 && lv_obj_get_width(label) < 100);
    for (int id = STR_NONE + 1; id < STR_COUNT; id++) {
        quiet(); say(TR(id));
        if (TR(id)[0] && !fits()) { printf("FAIL does not fit: %s\n", TR(id)); failures++; }
    }
    quiet(); say(TR(STR_DM_STOR_RECOVER_REBOOT)); CHECK(fits() && lines() >= 2);
    quiet(); say(letters(127)); CHECK(fits() && lines() >= 3);
    /* No spaces to break at, and far too long: whole letters all the same. */
    char longest[1024] = "a";
    for (int i = 0; i < 300; i++) strcat(longest, "ż");
    quiet(); say(longest);
    const char *got = lv_label_get_text(label);
    CHECK(fits() && strlen(got) == 255 && !strncmp(got, longest, 255));
    strcpy(longest, "ab");
    for (int i = 0; i < 300; i++) strcat(longest, "ż");
    quiet(); say(longest);
    CHECK(fits() && strlen(lv_label_get_text(label)) == 254);
}

static void warnings(void) {
    const char *dac = TR(STR_DM_DAC_STUCK), *none = TR(STR_DM_DAC_NO_TABLE);
    const char *usb = TR(STR_SET_STOR_UMS_START_ERR), *refused = TR(STR_DM_DAC_REFUSED);

    /* Anything else gives way at once, also to a warning. */
    quiet(); say("one"); run(100); say("two"); CHECK(seen("two"));
    run(100); say(dac); CHECK(seen(dac));

    quiet(); say(dac); int alone = stays(); CHECK(alone > 3000);
    quiet(); say(dac); run(500); say("one"); say("two");
    CHECK(seen(dac));
    run(alone - 500 - 50); CHECK(seen(dac));
    run(100); CHECK(seen("two"));
    CHECK(about(stays(), 1650));
    run(5000); CHECK(!toast_visible(t));

    /* Warnings one after another, each for its own time, the rest last. */
    quiet(); say(usb); int usb_ms = stays();
    quiet(); say(none); say("one"); say(usb); say(refused); say(usb);
    CHECK(seen(none));
    int ms = 0; while (seen(none) && ms < 30000) { run(10); ms += 10; }
    CHECK(seen(usb));
    ms = 0; while (seen(usb) && ms < 30000) { run(10); ms += 10; }
    CHECK(about(ms, usb_ms) && seen(refused));
    for (ms = 0; seen(refused) && ms < 30000; ms += 10) run(10);
    CHECK(seen("one"));
    stays(); run(5000); CHECK(!toast_visible(t));

    /* More than there is room for: the first ones stay, nothing breaks. */
    quiet(); say(dac);
    for (int id = STR_DM_STOR_RO_INTERNAL; id <= STR_DM_STOR_NO_SD; id++) say(TR(id));
    say("one"); CHECK(seen(dac));
    int shown = 0;
    ms = 0;
    for (const char *last = ""; toast_visible(t) && ms < 99000; run(10), ms += 10)
        if (strcmp(last, lv_label_get_text(label))) { last = strdup(lv_label_get_text(label)); shown++; }
    CHECK(shown == 6 && !strcmp(lv_label_get_text(label), "one"));

    /* All of them: the sound chip, and whatever keeps USB storage from
     * starting or stopping. */
    static const int others[] = {
        STR_DM_DAC_NO_TABLE, STR_DM_DAC_STUCK, STR_DM_DAC_REFUSED, STR_DM_TRIAL_CONFIRM_FIRST,
        STR_SET_STOR_UMS_STOP_ERR, STR_SET_STOR_UMS_NO_USB, STR_SET_STOR_UMS_UNSUP,
        STR_SET_STOR_UMS_START_ERR, STR_SET_STOR_UMS_UNPLUGGED };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        quiet(); say(TR(others[i])); say("one"); CHECK(seen(TR(others[i])));
    }
    for (int id = STR_DM_STOR_RO_INTERNAL; id <= STR_DM_STOR_ADB_RESTORE_ERR; id++) {
        quiet(); say(TR(id)); say("one"); CHECK(seen(TR(id)));
    }
    quiet(); say(TR(STR_SET_STOR_UMS_PREPARING)); say("one"); CHECK(seen("one"));

    /* Both languages: what counts is the string, not its text. */
    i18n_set_lang(I18N_LANG_EN_US);
    quiet(); say(TR(STR_DM_DAC_REFUSED)); say("one"); CHECK(seen(TR(STR_DM_DAC_REFUSED)));
    i18n_set_lang(I18N_LANG_PL_PL);
    /* As the daemon sends it. */
    char buf[256];
    quiet(); say(i18n_localize("@i18n:DAC_STUCK", buf, sizeof(buf))); say("one"); CHECK(seen(dac));
}

static void repeated(void) {
    /* A text that keeps coming does not stay longer, and not for good. */
    quiet(); say("one");
    int ms = 0;
    for (; toast_visible(t) && ms < 20000; ms += 100) { run(100); say("one"); }
    CHECK(ms <= 1800);
    int on = 0;
    for (ms = 0; ms < 20000; ms += 100) { run(100); say("one"); on += toast_visible(t); }
    CHECK(on > 20 && on < 120);
    /* Also a warning. */
    const char *dac = TR(STR_DM_DAC_STUCK);
    quiet(); say(dac); int alone = stays();
    quiet(); say(dac);
    for (ms = 0; toast_visible(t) && ms < 20000; ms += 100) { run(100); say(dac); }
    CHECK(ms <= alone + 200);
    /* Another text is shown at once; the same one again when it came once. */
    say("two"); CHECK(seen("two"));
    quiet(); say("one"); stays(); say("one"); CHECK(seen("one"));
    quiet(); say("one"); run(100); say("one"); stays(); run(2100); say("one"); CHECK(seen("one"));
    /* Nothing to say. */
    quiet(); say(""); say(NULL); CHECK(!toast_visible(t));
}

static int timers(void) {
    int n = 0;
    for (lv_timer_t *i = lv_timer_get_next(NULL); i; i = lv_timer_get_next(i)) n++;
    return n;
}

int main(int argc, char **argv) {
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(UI_SCREEN_W, UI_SCREEN_H);
    lv_display_set_flush_cb(d, flush_cb);
    lv_display_set_buffers(d, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    i18n_set_lang(I18N_LANG_PL_PL);
    UiFonts fonts = { .text_xs = (lv_font_t *)&lv_font_montserrat_14 };
    if (argc > 1) {
        lv_freetype_init(256);
        fonts.text_xs = lv_freetype_font_create(argv[1], LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                                17, LV_FREETYPE_FONT_STYLE_NORMAL);
        CHECK(fonts.text_xs != NULL);
    }
    int before = timers();
    t = toast_create(lv_screen_active(), &fonts);
    label = toast_obj(t);
    reading_time();
    place();
    warnings();
    repeated();
    toast_destroy(t);
    CHECK(timers() == before);
    printf("toast_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
