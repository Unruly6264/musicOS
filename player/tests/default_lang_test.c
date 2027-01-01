/* default_lang_test.c - a player nobody has configured yet speaks English.
 *
 * Covers both frontends, the persisted region config and every catalog string
 * and daemon message token.  Built with the profile of each DEVICE.  The boot
 * menu and the init scripts have no catalog: i18n-check.py --strict-cjk scans
 * them instead.  On NW-A55 also the Polish catalog; how it works: polish_test.c.
 *
 *   make default-lang-test DEVICE=a55
 */
#include "shared/i18n.h"
#include "shared/region_config.h"

#define CLASSIC_I18N_IMPL
#include "frontends/classic/classic_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); \
    printf("\n"); failures++; } } while (0)

/* U+3000..U+9FFF: CJK punctuation, kana and ideographs. */
static int has_cjk(const char *s) {
    for (; *s; s++)
        if ((unsigned char)*s >= 0xE3 && (unsigned char)*s <= 0xE9) return 1;
    return 0;
}

static void expect_english(const char *cfg_locale, const char *what) {
    i18n_set_lang(I18N_LANG_ZH_CN);
    i18n_init_from_env(NULL, cfg_locale);
    CHECK(i18n_lang() == I18N_LANG_EN_US, "lvgl, %s", what);
    classic_i18n_set_lang(CLASSIC_LANG_ZH_CN);
    classic_i18n_init(NULL, cfg_locale);
    CHECK(classic_i18n_lang() == CLASSIC_LANG_EN_US, "classic, %s", what);
}

#if MUSICOS_FEATURE_POLISH
static void test_polish(void) {
    char out[64];
    i18n_set_lang(I18N_LANG_PL_PL);
    for (int id = STR_NONE + 1; id < STR_COUNT; id++) {
        if (id == STR_EMPTY || id == STR_LANG_ZH_CN) continue;
        const char *s = i18n_str((UiStrId)id);
        CHECK(s[0] && !has_cjk(s), "Polish string %d: \"%s\"", id, s);
    }
    static const struct { int n; const char *text; } k[] = {
        { 1, "1 utwór" }, { 2, "2 utwory" }, { 5, "5 utworów" },
        { 12, "12 utworów" }, { 22, "22 utwory" },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        snprintf(out, sizeof(out), TRN(STR_BR_COUNT_TRACKS, k[i].n), k[i].n);
        CHECK(strcmp(out, k[i].text) == 0, "\"%s\", not \"%s\"", out, k[i].text);
    }
}
#else
/* ZX300A and WM1A: two languages, as the authors made them. */
static void test_polish(void) {
    RegionConfig cfg;
    I18nLang lang = I18N_LANG_COUNT;
    CHECK(I18N_LANG_COUNT == 2, "%d languages", I18N_LANG_COUNT);
    CHECK(i18n_parse_lang("pl_PL", &lang) == -1 && lang == I18N_LANG_COUNT, "pl_PL is known");
    CHECK(i18n_parse_lang("pl", NULL) == -1 && !i18n_lang_valid("pl_PL"), "pl is known");
    region_config_defaults(&cfg);
    snprintf(cfg.locale, sizeof(cfg.locale), "pl_PL");
    region_config_clamp(&cfg);
    CHECK(strcmp(cfg.locale, "en_US") == 0, "pl_PL became %s", cfg.locale);
    for (int n = 1; n < 6; n++)
        CHECK(TRN(STR_BR_COUNT_TRACKS, n) == TR(STR_BR_COUNT_TRACKS), "TRN() of %d", n);
}
#endif

int main(void) {
    static const char *const tokens[] = {
#define I18N_TOKEN(id, key, zh, en) key,
#include "shared/i18n/str_daemon.h"
#undef I18N_TOKEN
    };
    RegionConfig cfg;

    unsetenv("MUSICOS_LANG");
    CHECK(i18n_lang() == I18N_LANG_EN_US, "lvgl, before init");
    CHECK(classic_i18n_lang() == CLASSIC_LANG_EN_US, "classic, before init");

    region_config_defaults(&cfg);
    CHECK(strcmp(cfg.locale, "en_US") == 0, "region default is %s", cfg.locale);
    expect_english(NULL, "no config");
    expect_english("", "empty locale");
    expect_english("??", "damaged locale");
    expect_english(cfg.locale, "default region config");

    snprintf(cfg.locale, sizeof(cfg.locale), "??");
    region_config_clamp(&cfg);
    CHECK(strcmp(cfg.locale, "en_US") == 0, "damaged locale became %s", cfg.locale);

    for (int id = STR_NONE + 1; id < STR_COUNT; id++) {
        if (id == STR_LANG_ZH_CN) continue; /* its own name in the language list */
        const char *s = i18n_str((UiStrId)id);
        CHECK(!has_cjk(s), "string %d: %s", id, s);
    }
    unsigned n = sizeof(tokens) / sizeof(tokens[0]);
    for (unsigned i = 0; i < n; i++) {
        char raw[160], out[512];
        snprintf(raw, sizeof(raw), "@i18n:%s", tokens[i]);
        const char *s = i18n_localize(raw, out, sizeof(out));
        CHECK(s[0] && strcmp(s, raw) != 0 && !has_cjk(s), "token %s: %s", raw, s);
        s = classic_localize_unknown(raw);
        CHECK(!has_cjk(s), "classic token %s: %s", raw, s);
    }

    /* The scan above would also pass if it could not see Chinese at all. */
    i18n_set_lang(I18N_LANG_ZH_CN);
    CHECK(has_cjk(TR(STR_OK)), "has_cjk() misses Chinese");

    test_polish();

    if (failures) {
        printf("default_lang_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("default_lang_test: OK (%d strings, %u messages)\n", STR_COUNT - 1, n);
    return 0;
}
