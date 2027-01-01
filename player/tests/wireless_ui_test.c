/* wireless_ui_test.c - MUSICOS_FEATURE_WIRELESS and _EQ decide what is shown.
 *
 * Builds the real home menu and the real settings pages on a headless LVGL
 * display and reads the text of every label.  The same source runs for each
 * DEVICE: with the switch off (a55) no Bluetooth, Wi-Fi, AirPlay or Web entry
 * may be left; with it on (zx300a, wm1a) every one of them must still be there.
 * The Equalizer tile follows MUSICOS_FEATURE_EQ the same way, and High Gain on
 * the sound page MUSICOS_FEATURE_HIGH_GAIN.
 *
 * The language is the one an unconfigured player starts with, and no page may
 * then show Chinese, except the list to pick a language from.
 *
 *   make wireless-ui-test DEVICE=a55
 *   make wireless-ui-test DEVICE=zx300a
 */
#include "frontends/lvgl/page/quick.h"
#include "frontends/lvgl/settings/internal.h"
#include "shared/i18n.h"
#include "shared/platform.h"
#include "shared/region_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(EXPECT_WIRELESS) || !defined(EXPECT_EQ) || !defined(EXPECT_HIGH_GAIN)
#error "the Makefile passes EXPECT_WIRELESS, EXPECT_EQ and EXPECT_HIGH_GAIN per DEVICE"
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); \
    printf("\n"); failures++; } } while (0)

/* The app layer is linked but never started, so the panel and input backend
 * behind it is only a set of names.  Reaching one is a bug in this test. */
#define NO_PLATFORM(name) \
    void name(void) { printf("FAIL called " #name "\n"); exit(1); }
NO_PLATFORM(mp_input_close)
NO_PLATFORM(mp_input_fd)
NO_PLATFORM(mp_input_idle)
NO_PLATFORM(mp_input_init)
NO_PLATFORM(mp_input_key_fd)
NO_PLATFORM(mp_input_poll)
NO_PLATFORM(mp_input_set_key_grab)
NO_PLATFORM(mp_input_should_quit)
NO_PLATFORM(mp_input_touch_trace)
NO_PLATFORM(present_commit)
NO_PLATFORM(present_gpu_available)
NO_PLATFORM(present_gpu_frames)
NO_PLATFORM(present_gpu_readback_bgra)
NO_PLATFORM(present_panel_off)
NO_PLATFORM(present_panel_on)
NO_PLATFORM(present_reinit)
NO_PLATFORM(present_t_draw)
NO_PLATFORM(present_t_swap)
NO_PLATFORM(present_upload_rect_bgra)
NO_PLATFORM(present_upload_rect_bgra_pitch)

static uint8_t draw_buf[UI_SCREEN_W * 40 * 4];

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;
    lv_display_flush_ready(d);
}

/* Labels only: icons are private-use glyphs or images. */
static int has_text(lv_obj_t *o, const char *needle) {
    if (lv_obj_check_type(o, &lv_label_class)) {
        const char *t = lv_label_get_text(o);
        if (t && strstr(t, needle)) return 1;
    }
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++)
        if (has_text(lv_obj_get_child(o, (int32_t)i), needle)) return 1;
    return 0;
}

static void expect(lv_obj_t *root, const char *where, const char *text, int want) {
    CHECK(has_text(root, text) == want, "%s: \"%s\" %s", where, text,
          want ? "is missing" : "is still shown");
}

/* U+3000..U+9FFF; the icons are private-use glyphs above that. */
static const char *find_cjk(lv_obj_t *o) {
    if (lv_obj_check_type(o, &lv_label_class)) {
        const char *t = lv_label_get_text(o);
        for (const char *p = t; p && *p; p++)
            if ((unsigned char)*p >= 0xE3 && (unsigned char)*p <= 0xE9) return t;
    }
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) {
        const char *t = find_cjk(lv_obj_get_child(o, (int32_t)i));
        if (t) return t;
    }
    return NULL;
}

/* Nothing on a page may name a radio feature when there is none. */
static void expect_clean(lv_obj_t *root, const char *where) {
    const char *cjk = strcmp(where, "region-lang") ? find_cjk(root) : NULL;
    CHECK(!cjk, "%s: \"%s\" is not English", where, cjk);
    static const char *const words[] = {
        "Bluetooth", "BT ", "Wi-Fi", "AirPlay", "Web", "Wireless SSH", "A2DP", "4.4"
    };
    if (EXPECT_WIRELESS) return;
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        expect(root, where, words[i], 0);
}

static void test_home(lv_obj_t *screen, const UiFonts *fonts) {
    QuickMenu *m = quick_menu_create(screen, fonts, NULL);
    lv_obj_t *tiles = quick_menu_tiles(m);
    static const int radio[] = { 3, 7, 10 };
    int shown = 0;

    expect(tiles, "home", TR(STR_HOME_TILE_BT), EXPECT_WIRELESS);
    expect(tiles, "home", TR(STR_HOME_TILE_BTSINK), EXPECT_WIRELESS);
    expect(tiles, "home", TR(STR_HOME_TILE_AIRPLAY), EXPECT_WIRELESS);
    expect(tiles, "home", TR(STR_HOME_TILE_EQ), EXPECT_EQ);
    expect(tiles, "home", TR(STR_HOME_TILE_USBDAC), 1);
    expect(tiles, "home", TR(STR_HOME_TILE_SETTINGS), 1);
    expect(tiles, "home", TR(STR_POWER_TITLE), 1);
    expect_clean(tiles, "home");
    for (unsigned i = 0; i < 3; i++)
        CHECK((quick_menu_tile(m, radio[i]) != NULL) == EXPECT_WIRELESS,
              "tile %d", radio[i]);
    CHECK((quick_menu_tile(m, 9) != NULL) == EXPECT_EQ, "tile 9");

    /* The 1 s refresh writes to every index, also to tiles that do not exist. */
    for (int i = 0; i < quick_menu_tile_count(m); i++)
        quick_menu_set_tile_sub(m, i, "status");

    /* The visible tiles fill the two columns in order, without a hole. */
    lv_obj_update_layout(screen);
    for (int i = 0; i < quick_menu_tile_count(m); i++) {
        lv_obj_t *t = quick_menu_tile(m, i);
        if (!t) continue;
        CHECK(lv_obj_get_x(t) == ((shown & 1) ? 221 : 0) &&
              lv_obj_get_y(t) == (shown >> 1) * 114,
              "tile %d at %d,%d", i, (int)lv_obj_get_x(t), (int)lv_obj_get_y(t));
        shown++;
    }
    CHECK(shown == 7 + (EXPECT_WIRELESS ? 3 : 0) + (EXPECT_EQ ? 1 : 0), "%d tiles", shown);
}

static void test_settings(lv_obj_t *screen, const UiFonts *fonts) {
    SettingsUI *s = settings_ui_create(screen, fonts, NULL);
    lv_obj_t *host = settings_ui_host(s);

    settings_ui_open(s, "root");
    expect(host, "root", TR(STR_SET_PAGE_USB), 1);
    expect(host, "root", TR(STR_SET_PAGE_SOUND), 1);
    expect(host, "root", TR(STR_SET_PAGE_BLUETOOTH), EXPECT_WIRELESS);
    expect(host, "root", TR(STR_SET_PAGE_WIFI), EXPECT_WIRELESS);
    expect(host, "root", TR(STR_SET_PAGE_AIRPLAY), EXPECT_WIRELESS);
    expect(host, "root", TR(STR_SET_PAGE_WEB), EXPECT_WIRELESS);
    expect_clean(host, "root");

    settings_ui_open(s, "sound");
    expect(host, "sound", TR(STR_SET_PAGE_USB_DAC), 1);
    expect(host, "sound", TR(STR_SET_PAGE_BT_SINK), EXPECT_WIRELESS);
    expect(host, "sound", TR(STR_SET_SND_HIGH_GAIN), EXPECT_HIGH_GAIN);
    expect(host, "sound", TR(STR_SET_SND_SEC_HEADPHONE), EXPECT_HIGH_GAIN);
    expect(host, "sound", TR(STR_SET_SND_LOUDNESS), 1);

    settings_ui_open(s, "region");
    expect(host, "region", TR(STR_SET_REGION_MANUAL_TIME), 1);
    expect(host, "region", TR(STR_SET_REGION_NTP_NOW), EXPECT_WIRELESS);
    expect_clean(host, "region");

    settings_ui_open(s, "advanced");
    expect(host, "advanced", TR(STR_SET_PAGE_TOUCH_TEST), 1);
    expect(host, "advanced", TR(STR_SET_ADV_SSH), EXPECT_WIRELESS);
    expect_clean(host, "advanced");

    /* Every other page, except the ones that are no menu: device info (shows
     * the factory Bluetooth MAC), licenses, logs and the touch test. */
    static const char *const pages[] = {
        "about", "storage", "ignored", "stats", "region-lang", "region-tz",
        "region-time", "display", "gpu", "power", "playback", "sound",
        "sound-balance", "loudness", "loudness-usbdac", "cal", "usb", "usb-dac",
        "rebuild", "dim", "off", "off-power", "shutdown", "low-battery",
        "brightness", "perf"
    };
    for (unsigned i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        settings_ui_open(s, pages[i]);
        CHECK(s->page != PAGE_ROOT, "no page called \"%s\"", pages[i]);
        expect_clean(host, pages[i]);
    }

    /* A hidden page cannot be reached by name either. */
    static const struct { const char *name; SettingsPage page; } direct[] = {
        { "bluetooth", PAGE_BLUETOOTH }, { "bt-pair", PAGE_BT_PAIR },
        { "bt-source", PAGE_BT_SOURCE }, { "bt-sink", PAGE_BT_SINK },
        { "bt-codec", PAGE_BT_CODEC }, { "bt-auto-off", PAGE_BT_AUTO_OFF },
        { "wifi", PAGE_WIFI }, { "airplay", PAGE_AIRPLAY }, { "web", PAGE_WEB },
    };
    for (unsigned i = 0; i < sizeof(direct) / sizeof(direct[0]); i++) {
        settings_ui_open(s, direct[i].name);
        CHECK(s->page == (EXPECT_WIRELESS ? direct[i].page : PAGE_ROOT),
              "open \"%s\" -> page %d", direct[i].name, (int)s->page);
    }
    settings_ui_open(s, "usb");
    CHECK(s->page == PAGE_USB, "open \"usb\" -> page %d", (int)s->page);
    settings_ui_tick(s);
}

static char picked[32];
static int pick_answer;

static int pick_locale(void *ctx, const char *locale) {
    (void)ctx;
    snprintf(picked, sizeof(picked), "%s", locale);
    return pick_answer;
}

/* The clickable row with this text, the innermost one. */
static lv_obj_t *row_with(lv_obj_t *o, const char *text) {
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *row = row_with(lv_obj_get_child(o, (int32_t)i), text);
        if (row) return row;
    }
    return lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) &&
           !lv_obj_check_type(o, &lv_label_class) && has_text(o, text) ? o : NULL;
}

/* NW-A55: Polski and English.  The others: English and Chinese. */
static void test_language(lv_obj_t *screen, const UiFonts *fonts) {
    static const struct { const char *name, *code; I18nLang lang; } k[] = {
#if MUSICOS_FEATURE_POLISH
        { "Polski", "pl_PL", I18N_LANG_PL_PL },
        { "English", "en_US", I18N_LANG_EN_US },
#else
        { "English", "en_US", I18N_LANG_EN_US },
        { "简体中文", "zh_CN", I18N_LANG_ZH_CN },
#endif
    };
    SettingsHooks hooks = { .region_set_locale = pick_locale };
    SettingsUI *s = settings_ui_create(screen, fonts, &hooks);
    lv_obj_t *host = settings_ui_host(s);

    for (int now = 0; now < 2; now++) {
        /* The saved setting counts, not what is on the screen until the restart. */
        i18n_set_lang(k[1 - now].lang);
        snprintf(s->region.locale, sizeof(s->region.locale), "%s", k[now].code);
        settings_ui_open(s, "region-lang");
        lv_obj_update_layout(screen);
        CHECK((find_cjk(host) != NULL) == !MUSICOS_FEATURE_POLISH, "Chinese in the list");
        int y[2] = { 0, 0 };
        for (int i = 0; i < 2; i++) {
            lv_obj_t *row = row_with(host, k[i].name);
            CHECK(row && row != host && has_text(row, k[i].code), "no row for %s", k[i].name);
            if (!row || row == host) return;
            CHECK(has_text(row, "✓") == (i == now), "%s: tick at %s", k[now].code, k[i].name);
            y[i] = lv_obj_get_y(row);
        }
        CHECK(y[0] < y[1], "%s is not the first one", k[0].name);

        /* A failed change leaves the setting alone. */
        int other = 1 - now;
        pick_answer = -1;
        lv_obj_send_event(row_with(host, k[other].name), LV_EVENT_CLICKED, NULL);
        CHECK(!strcmp(picked, k[other].code), "chosen %s, saved %s", k[other].name, picked);
        CHECK(!strcmp(s->region.locale, k[now].code), "failed, but now %s", s->region.locale);
        pick_answer = 0;
        lv_obj_send_event(row_with(host, k[other].name), LV_EVENT_CLICKED, NULL);
        CHECK(!strcmp(s->region.locale, k[other].code), "chosen %s, now %s", k[other].code, s->region.locale);
    }
    i18n_set_lang(I18N_LANG_DEFAULT);
}

int main(void) {
    CHECK(MUSICOS_FEATURE_WIRELESS == EXPECT_WIRELESS,
          "MUSICOS_FEATURE_WIRELESS is %d", MUSICOS_FEATURE_WIRELESS);
    CHECK(MUSICOS_FEATURE_EQ == EXPECT_EQ,
          "MUSICOS_FEATURE_EQ is %d", MUSICOS_FEATURE_EQ);
    CHECK(MUSICOS_FEATURE_HIGH_GAIN == EXPECT_HIGH_GAIN,
          "MUSICOS_FEATURE_HIGH_GAIN is %d", MUSICOS_FEATURE_HIGH_GAIN);
    lv_init();
    lv_display_t *d = lv_display_create(UI_SCREEN_W, UI_SCREEN_H);
    lv_display_set_flush_cb(d, flush_cb);
    lv_display_set_buffers(d, draw_buf, NULL, sizeof(draw_buf),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    RegionConfig region;
    region_config_defaults(&region);
    unsetenv("MUSICOS_LANG");
    i18n_init_from_env(NULL, region.locale);

    static UiFonts fonts;
    ui_fonts_init(&fonts, "");
    test_home(lv_screen_active(), &fonts);
    test_settings(lv_screen_active(), &fonts);
    test_language(lv_screen_active(), &fonts);

    if (failures) {
        printf("wireless_ui_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("wireless_ui_test: OK (wireless %s, EQ %s)\n",
           EXPECT_WIRELESS ? "shown" : "hidden", EXPECT_EQ ? "shown" : "hidden");
    return 0;
}
