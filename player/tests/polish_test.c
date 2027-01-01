/* polish_test.c - Polish as the third language, NW-A55 only.
 *
 * With the made-up catalog in tests/polish/: three translated strings, all the
 * others without a translation.  The real one: default_lang_test.c.
 *
 *   make polish-test DEVICE=a55
 */
#include "shared/i18n.h"
#include "shared/region_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); \
    printf("\n"); failures++; } } while (0)
#define SAME(got, want, ...) do { const char *g_ = (got); \
    CHECK(strcmp(g_, want) == 0, __VA_ARGS__); \
    if (strcmp(g_, want)) printf("     \"%s\", not \"%s\"\n", g_, want); } while (0)

static void test_names(void) {
    static const struct { const char *name; int lang; } k[] = {
        { "pl_PL", I18N_LANG_PL_PL }, { "pl-PL", I18N_LANG_PL_PL },
        { "pl", I18N_LANG_PL_PL }, { "PL", I18N_LANG_PL_PL },
        { "PL_pl", I18N_LANG_PL_PL }, { "pl_PL.UTF-8", I18N_LANG_PL_PL },
        { "pl-", I18N_LANG_PL_PL }, { "PL-PL", I18N_LANG_PL_PL },
        { "en_US", I18N_LANG_EN_US }, { "en", I18N_LANG_EN_US },
        { "zh_CN", I18N_LANG_ZH_CN }, { "zh", I18N_LANG_ZH_CN },
        { "p", -1 }, { "plx", -1 }, { "polski", -1 }, { "xpl", -1 }, { "", -1 },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        I18nLang lang = I18N_LANG_COUNT;
        int rc = i18n_parse_lang(k[i].name, &lang);
        CHECK(rc == (k[i].lang < 0 ? -1 : 0), "\"%s\": %d", k[i].name, rc);
        CHECK((int)lang == (k[i].lang < 0 ? I18N_LANG_COUNT : k[i].lang),
              "\"%s\" is language %d", k[i].name, (int)lang);
        CHECK(i18n_lang_valid(k[i].name) == (k[i].lang >= 0), "\"%s\" valid", k[i].name);
    }
    CHECK(i18n_parse_lang("pl_PL", NULL) == 0, "without a place for the result");
    CHECK(I18N_LANG_COUNT == 3, "%d languages", I18N_LANG_COUNT);
    SAME(i18n_lang_code(I18N_LANG_PL_PL), "pl_PL", "code");
    SAME(i18n_lang_code(I18N_LANG_EN_US), "en_US", "code");
    SAME(i18n_lang_code(I18N_LANG_ZH_CN), "zh_CN", "code");
    SAME(i18n_lang_native_name(I18N_LANG_PL_PL), "Polski", "name");
    SAME(i18n_lang_native_name(I18N_LANG_EN_US), "English", "name");
    SAME(i18n_lang_native_name(I18N_LANG_ZH_CN), "简体中文", "name");
}

static void test_strings(void) {
    char buf[64];
    i18n_set_lang(I18N_LANG_PL_PL);
    CHECK(i18n_lang() == I18N_LANG_PL_PL, "language %d", (int)i18n_lang());
    SAME(TR(STR_SAVE), "zapisz", "translated");
    SAME(i18n_tr("中文", "English"), "English", "without the catalog");
    SAME(i18n_localize("@i18n:UNKNOWN_ALBUM", buf, sizeof(buf)), "nieznany album", "message");

    /* No translation: English, never Chinese and never nothing. */
    SAME(TR(STR_OK), i18n_str_for(I18N_LANG_EN_US, STR_OK), "not translated");
    SAME(TRN(STR_HOME_TRACK_COUNT_FMT, 2), "%d tracks", "not translated, with a number");
    SAME(i18n_localize("@i18n:UNKNOWN_ARTIST", buf, sizeof(buf)), "Unknown Artist", "message, not translated");
    int polish = 0;
    for (int id = STR_NONE + 1; id < STR_COUNT; id++) {
        const char *s = TR((UiStrId)id), *en = i18n_str_for(I18N_LANG_EN_US, (UiStrId)id);
        if (strcmp(s, en)) polish++;
    }
    CHECK(polish == 3, "%d strings differ from English", polish);
    SAME(TR(STR_NONE), "", "no string");
    SAME(TR(STR_COUNT), "", "behind the last string");
    SAME(TRN(STR_NONE, 1), "", "no string, with a number");
    SAME(TRN(STR_COUNT, 1), "", "behind the last string, with a number");

    i18n_set_lang(I18N_LANG_EN_US);
    SAME(TR(STR_SAVE), "Save", "English");
    i18n_set_lang(I18N_LANG_ZH_CN);
    SAME(TR(STR_SAVE), "保存", "Chinese");
}

static void test_numbers(void) {
    static const struct { long n; const char *form; } k[] = {
        { 0, "many" }, { 1, "one" }, { 2, "few" }, { 3, "few" }, { 4, "few" },
        { 5, "many" }, { 9, "many" }, { 10, "many" }, { 11, "many" },
        { 12, "many" }, { 13, "many" }, { 14, "many" }, { 15, "many" },
        { 20, "many" }, { 21, "many" }, { 22, "few" }, { 24, "few" },
        { 25, "many" }, { 32, "few" }, { 100, "many" }, { 101, "many" },
        { 102, "few" }, { 104, "few" }, { 111, "many" }, { 112, "many" },
        { 114, "many" }, { 115, "many" }, { 122, "few" }, { 1001, "many" },
        { 1012, "many" }, { 9999, "many" }, { 1000002, "few" }, { 1000012, "many" },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        char want[32];
        snprintf(want, sizeof(want), "%%d %s", k[i].form);
        i18n_set_lang(I18N_LANG_PL_PL);
        SAME(TRN(STR_BR_COUNT_TRACKS, k[i].n), want, "%ld", k[i].n);
        SAME(TRN(STR_SAVE, k[i].n), "zapisz", "%ld, one form for all", k[i].n);
        i18n_set_lang(I18N_LANG_EN_US);
        SAME(TRN(STR_BR_COUNT_TRACKS, k[i].n), "%d tracks", "%ld in English", k[i].n);
        i18n_set_lang(I18N_LANG_ZH_CN);
        SAME(TRN(STR_BR_COUNT_TRACKS, k[i].n), "%d 首", "%ld in Chinese", k[i].n);
    }
    i18n_set_lang(I18N_LANG_PL_PL);
    SAME(TR(STR_BR_COUNT_TRACKS), "%d many", "without a number");
}

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    CHECK(f && fputs(text, f) >= 0 && fclose(f) == 0, "writing %s", path);
}

static void test_saved(void) {
    char path[64], line[128] = "";
    snprintf(path, sizeof(path), "/tmp/polish_test.%d.conf", (int)getpid());
    RegionConfig cfg, got;
    region_config_defaults(&cfg);
    SAME(cfg.locale, I18N_LANG_DEFAULT_CODE, "default");
    snprintf(cfg.locale, sizeof(cfg.locale), "pl-PL");
    CHECK(region_config_save(path, &cfg) == 0, "saving");
    FILE *f = fopen(path, "r");
    int found = 0;
    while (f && fgets(line, sizeof(line), f))
        if (!strcmp(line, "locale=pl_PL\n")) found++;
    if (f) fclose(f);
    CHECK(found == 1, "%d lines with locale=pl_PL", found);
    region_config_defaults(&got);
    CHECK(region_config_load(path, &got) == 0, "reading");
    SAME(got.locale, "pl_PL", "read again");

    put(path, "locale=pl\n");
    region_config_defaults(&got);
    CHECK(region_config_load(path, &got) == 0, "reading");
    SAME(got.locale, "pl_PL", "short name in the file");

    snprintf(got.locale, sizeof(got.locale), "xx");
    region_config_clamp(&got);
    SAME(got.locale, I18N_LANG_DEFAULT_CODE, "unknown language");
    snprintf(got.locale, sizeof(got.locale), "pl_PL");

    /* What starts the interface: option, environment, file, in this order. */
    unsetenv("MUSICOS_LANG");
    i18n_set_lang(I18N_LANG_EN_US);
    i18n_init_from_env(NULL, got.locale);
    CHECK(i18n_lang() == I18N_LANG_PL_PL && !i18n_has_override(), "from the file");
    i18n_init_from_env("en", got.locale);
    CHECK(i18n_lang() == I18N_LANG_EN_US && i18n_has_override(), "the option first");
    setenv("MUSICOS_LANG", "pl_PL", 1);
    i18n_init_from_env(NULL, "en_US");
    CHECK(i18n_lang() == I18N_LANG_PL_PL && i18n_has_override(), "the environment first");
    unsetenv("MUSICOS_LANG");
    CHECK(i18n_set_lang_name("en_US") == 0 && i18n_set_lang_name("pl") == 0 &&
          i18n_lang() == I18N_LANG_PL_PL, "by name");
    CHECK(i18n_set_lang_name("polski") == -1 && i18n_lang() == I18N_LANG_PL_PL,
          "an unknown name changes nothing");
    i18n_set_lang(I18N_LANG_COUNT);
    CHECK(i18n_lang() == I18N_LANG_PL_PL, "no such language");
    unlink(path);
}

int main(void) {
    test_names();
    test_strings();
    test_numbers();
    test_saved();
    printf("polish_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
