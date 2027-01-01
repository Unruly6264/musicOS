/* pl_text_test.c - NW-A55: composing, comparing, the order of tracks and paths
 * written the other way (shared/pl_text.h); and texts cut by the SDK. */
#include "shared/pl_text.h"
#include "sdk/src/mf_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <uninorm.h>
#include <unistr.h>

static int failed, checks;
#define CHECK(ok, ...) do { checks++; if (!(ok)) { failed++; printf("FAIL %d: ", __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *norm(uninorm_t form, const char *s) {
    static char out[4][512];
    static int k;
    char *o = out[k = (k + 1) % 4];
    size_t n = 511;
    u8_normalize(form, (const uint8_t *)s, strlen(s), (uint8_t *)o, &n);
    o[n] = 0;
    return o;
}
#define NFD(s) norm(UNINORM_NFD, s)
#define NFC(s) norm(UNINORM_NFC, s)

static int put(char *o, unsigned c) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63));
    return 3;
}

static void composing(void) {
    static const char *const words[] = {
        "Łona", "Świetliki", "Żywiołak", "Čechomor", "Björk", "Motörhead", "T.Love", "2 plus 1", "",
        "zażółć gęślą jaźń ZAŻÓŁĆ GĘŚLĄ JAŹŃ", "Йогурт", "Ёлка", "ガンダム", "王菲", "Ấn Độ", "a\u0330\u0301",
        "q\u0301x", "🎵 ż", "\u0301ż",
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        char a[256], b[256];
        pl_compose(a, sizeof(a), NFD(words[i]));
        CHECK(!strcmp(a, NFC(words[i])), "\"%s\" composed is \"%s\"", words[i], a);
        pl_compose(b, sizeof(b), NFC(words[i]));
        CHECK(!strcmp(a, b), "\"%s\" composed again is \"%s\"", a, b);
        snprintf(b, sizeof(b), "%s", NFD(words[i]));
        pl_compose(b, sizeof(b), b);
        CHECK(!strcmp(a, b), "in place: \"%s\"", b);
        /* Every cut: a beginning of the whole, and never half a character. */
        for (size_t cap = 1; cap <= strlen(a) + 1; cap++) {
            char cut[256];
            memset(cut, '#', sizeof(cut));
            pl_compose(cut, cap, NFD(words[i]));
            CHECK(strlen(cut) < cap && !strncmp(a, cut, strlen(cut)) &&
                  !u8_check((const uint8_t *)cut, strlen(cut)), "\"%s\" cut at %zu: \"%s\"", a, cap, cut);
        }
        /* A text that was cut before it came here. */
        for (size_t n = 0; n < strlen(a); n++) {
            snprintf(b, sizeof(b), "%.*s", (int)n, a);
            pl_compose(b, sizeof(b), b);
            CHECK(!u8_check((const uint8_t *)b, strlen(b)), "\"%s\" after %zu bytes: \"%s\"", a, n, b);
        }
    }
    /* Every Latin, Greek and Cyrillic letter with every one and two accents. */
    static const unsigned marks[] = { 0, 0x300, 0x301, 0x302, 0x303, 0x304, 0x306, 0x307, 0x308, 0x30a,
        0x30b, 0x30c, 0x31b, 0x323, 0x327, 0x328, 0x330, 0x335, 0x342, 0x345 };
    int bad = 0, n_marks = (int)(sizeof(marks) / sizeof(marks[0]));
    for (unsigned c = 0x21; c < 0x2000; c++)
        for (int i = 0; i < n_marks && bad < 5; i++) for (int j = 0; j < (i ? n_marks : 1); j++) {
            char s[16], got[32];
            int n = put(s, c);
            if (marks[i]) n += put(s + n, marks[i]);
            if (marks[j]) n += put(s + n, marks[j]);
            s[n] = 0;
            if ((c >= 0x80 && c < 0xA0) || (c >= 0x530 && c < 0x1E00)) continue;
            const char *want = NFC(s);
            pl_compose(got, sizeof(got), NFD(s));
            if (strcmp(got, want)) { bad++; CHECK(0, "U+%04X U+%04X U+%04X: \"%s\", not \"%s\"", c, marks[i], marks[j], got, want); }
        }
    CHECK(!bad, "%d letters", bad);
    char raw[16];
    pl_compose(raw, sizeof(raw), "\xb3\xf3z");            /* CP1250: kept as it is */
    CHECK(!strcmp(raw, "\xb3\xf3z"), "bytes that are not UTF-8");
    pl_compose(raw, sizeof(raw), "\xc1\xa1\u0301");      /* "a" in two bytes is not one */
    CHECK(!strcmp(raw, "\xc1\xa1\u0301"), "an overlong letter: \"%s\"", raw);
    pl_compose(raw, sizeof(raw), "a\u034F\u0301");       /* kept apart on purpose */
    CHECK(!strcmp(raw, NFC("a\u034F\u0301")), "a joiner: \"%s\"", raw);
    pl_compose(raw, sizeof(raw), NULL);
    CHECK(!raw[0], "no text");
}

static void names(void) {
    static const struct { const char *path, *ext, *want; size_t cap; } k[] = {
        { "/a/b.c/01. Żal.flac", NULL, "01. Żal", 64 }, { "bez", NULL, "bez", 64 },
        { "/p/Świetna.M3U", ".m3u", "Świetna", 64 }, { "/p/vol.2", ".m3u", "vol.2", 64 },
        { "/p/żżżż.flac", NULL, "żż", 6 }, { "/p/.m3u", ".m3u", "", 64 },
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        char out[64];
        pl_name(out, k[i].cap, NFD(k[i].path), k[i].ext);
        CHECK(!strcmp(out, k[i].want), "name of \"%s\": \"%s\"", k[i].path, out);
    }
}

static int sign(int x) { return (x > 0) - (x < 0); }

static void comparing(void) {
    /* Every one before all that follow it. */
    static const char *const order[] = {
        "", "!", "(a)", "2 plus 1", "20", "3", "[x]", "_", "a", "ä", "á b", "A cappella", "Ab", "Æon", "Af", "Az", "ąb",
        "Ąc", "b", "Bjork", "Björk", "Bjz", "C", "Čechomor", "Cechy", "Cz", "ć", "Ćma", "D", "e", "é", "Ez", "ę", "L", "lz",
        "Łona", "łoś", "m", "Motor", "Motörhead", "n", "nz", "ń", "o", "ö", "Øz", "ó", "p", "q", "q\u0301", "qa", "S", "straße", "STRASSEN",
        "sz", "Ś", "Świetliki", "T", "T.Love", "Tadek", "Wa", "Ẃb", "Wc", "z", "zz", "ź", "Źz", "Ż", "Żywiołak", "{", "~", "\xb3", "\xf5\x80\x80\x80", "Йод",
        "йод", "…", "王菲",
    };
    int n = (int)(sizeof(order) / sizeof(order[0]));
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) {
        char ka[64], kb[64];
        int got = pl_compare(order[i], order[j]);
        CHECK(sign(got) == sign(i - j), "\"%s\" and \"%s\": %d", order[i], order[j], got);
        size_t la = pl_key(ka, order[i]);
        pl_key(kb, order[j]);
        int k = strcmp(ka, kb);
        CHECK(la == strlen(ka) && la <= strlen(order[i]), "key of \"%s\" is longer", order[i]);
        CHECK(sign(k ? k : strcmp(order[i], order[j])) == sign(i - j), "keys \"%s\" \"%s\"", order[i], order[j]);
    }
    /* ASCII as strcasecmp() has it. */
    for (int a = 1; a < 128; a++) for (int b = 1; b < 128; b++) {
        char x[2] = { (char)a, 0 }, y[2] = { (char)b, 0 };
        int old = strcasecmp(x, y);
        CHECK(sign(pl_compare(x, y)) == sign(old ? old : a - b), "signs %d %d", a, b);
    }
}

static const PlTrack k_tracks[] = {          /* in order */
    { "2 plus 1", "", "Irlandzki tancerz", "Iść w stronę słońca", "/a", 0, 1 },
    { "Björk", "x", "Debut", "Human Behaviour", "/b", 0, 1 },
    { "", "Łona", "Absurd i nonsens", "Ż", "/c1", 1, 1 }, { "", "Łona", "Absurd i nonsens", "A", "/c2", 0, 2 },
    { "", "Łona", "Absurd i nonsens", "A", "/c0", 2, 1 }, { "", "Łona", "Nic dziwnego", "Ż", "/n", 0, 3 },
    { "", "Łona", "Nic dziwnego", "!", "/d3", 0, 0 }, { "", "Łona", "Nic dziwnego", "", "/d1", 0, 0 },
    { "", "Łona", "Nic dziwnego", "", "/d2", 0, 0 }, { "", "Łona", "", "Bez albumu", "/e", 0, 1 },
    { "", "Łona", "Unknown Album", "Ć", "/e1", 0, 2 },
    { "Świetliki", "", "Ogród koncentracyjny", "a", "/f", 0, 0 },
    { "Świetliki", "", "Ogród koncentracyjny", "ą", "/f", 0, 0 },
    { "Żywiołak", "", "Nowa Ex-Tradycja", "a", "/g", 0, 0 }, { "Żywiołak", "", "Nowa Ex-Tradycja", "a", "/g2", 0, 0 },
    { NULL, "Unknown Artist", "A", "a", "/h", 0, 1 }, { "", "", "Unknown Album", "", "/i", 0, 1 },
    { "@i18n:UNKNOWN_ARTIST", "", "@i18n:UNKNOWN_ALBUM", "x", "/j", 0, 1 },
};
#define N_TRACKS ((int)(sizeof(k_tracks) / sizeof(k_tracks[0])))

static void track(void *ctx, int i, PlTrack *out) { *out = k_tracks[((int *)ctx)[i]]; }
static const char *text_at(void *ctx, int i) { return ((const char **)ctx)[i]; }

static void tracks(void) {
    int shuffled[N_TRACKS];
    for (int i = 0; i < N_TRACKS; i++) shuffled[i] = (i * 5 + 3) % N_TRACKS;
    for (int i = 0; i < N_TRACKS; i++) for (int j = 0; j < N_TRACKS; j++)
        CHECK(sign(pl_track_cmp(&k_tracks[i], &k_tracks[j])) == sign(i - j), "tracks %d %d", i, j);
    for (int again = 0; again < 2; again++) {
        int *r = pl_track_ranks(N_TRACKS, track, shuffled);
        for (int i = 0; r && i < N_TRACKS; i++) CHECK(r[i] == shuffled[i], "rank of %d: %d", shuffled[i], r[i]);
        CHECK(r != NULL && !pl_track_ranks(0, track, shuffled), "no ranks");
        free(r);
        for (int i = 0; i < N_TRACKS; i++) shuffled[i] = N_TRACKS - 1 - i;
    }
    const char *t[] = { "/Żuk/a", "/Album 2/a", "Unknown Artist", "/Album/ż", "/Album/z", "/Zuk/a", "Zuk" };
    static const int want[] = { 4, 3, 1, 5, 0, 2, 6 };
    int *o = pl_sorted_paths(7, text_at, t);
    for (int i = 0; i < 7; i++) CHECK(o && o[i] == want[i], "path %d: %d", i, o ? o[i] : -1);
    free(o);
    /* A name has no folders: "/" stands where pl_compare() has it. */
    const char *a[] = { "AC/DC", "", "AC Acoustics", "Żuk", "ac", "Unknown Artist", "AC-DC", "Zuk", "AC0", "AC" };
    static const int names[] = { 9, 4, 2, 6, 0, 8, 7, 3, 1, 5 };
    o = pl_sorted_names(10, text_at, a);
    for (int i = 0; i < 10; i++) CHECK(o && o[i] == names[i], "name %d: %d", i, o ? o[i] : -1);
    for (int i = 0; o && i < 7; i++) CHECK(pl_compare(a[o[i]], a[o[i + 1]]) < 0, "names %d as pl_compare()", i);
    free(o);
}

static void paths(void) {
    char a[64], b[64];
    snprintf(a, sizeof(a), "/sd/Żuk/%s", NFD("ł/ó.flac"));       /* folder one way, file the other */
    snprintf(b, sizeof(b), "/sd/%s", NFD("Żuk/ł/ó.flac"));
    PlPaths *p = pl_paths_new();
    int exact;
    for (int i = 0; i < 1000; i++) {
        char s[32];
        snprintf(s, sizeof(s), "/sd/%d", i);
        pl_paths_add(p, s, 100 + i);
    }
    CHECK(pl_paths_add(p, a, 1) == 0, "add");
    CHECK(pl_paths_find(p, "/sd/Żuk/ł/ó.flac", &exact) == 1 && !exact, "composed");
    CHECK(pl_paths_add(p, b, 2) == -1, "added after the first question");
    CHECK(pl_paths_find(p, b, &exact) == 1 && !exact, "decomposed");
    CHECK(pl_paths_find(p, a, &exact) == 1 && exact, "the same bytes");
    CHECK(pl_paths_find(p, "/sd/listy/..//./Żuk/x/../ł/ó.flac", NULL) == 1, "dots");
    CHECK(pl_paths_find(p, "/../sd/777", &exact) == 877 && exact, "above the root");
    CHECK(pl_paths_find(p, "/sd/Zuk/ł/ó.flac", NULL) == -1, "another letter");
    CHECK(pl_paths_find(p, "/sd/żuk/ł/ó.flac", NULL) == -1, "another case");
    pl_paths_free(p);
    p = pl_paths_new();
    pl_paths_add(p, NFD("/ż/ó"), 1);
    pl_paths_add(p, "/ż/ó", 2);
    CHECK(pl_paths_find(p, "/ż/ó", &exact) == 2 && exact && pl_paths_find(p, NFD("/ż/ó"), &exact) == 1 && exact, "two files");
    snprintf(a, sizeof(a), "%s/ó", NFD("/ż"));
    CHECK(pl_paths_find(p, a, &exact) == 2 && !exact, "the same file name goes first");
    snprintf(a, sizeof(a), "/ż/%s", NFD("ó"));
    CHECK(pl_paths_find(p, a, NULL) == 1, "the same file name goes first, 2");
    pl_paths_free(p);
    p = pl_paths_new();
    pl_paths_add(p, "/ǖ", 1);
    pl_paths_add(p, NFD("/ǖ"), 2);
    CHECK(pl_paths_find(p, "/ü\u0304", &exact) == 1 && !exact, "a third spelling: the one added first");
    pl_paths_free(p);
    p = pl_paths_new();
    CHECK(pl_paths_find(p, "/a", NULL) == -1 && pl_paths_find(NULL, "/a", NULL) == -1, "empty");
    pl_paths_free(p);
}

/* What the daemon sends and the shell has no room for (mf__str_to()). */
static void cut_by_the_sdk(void) {
    static const char text[] = "xżó若😀ą住!";
    char json[64], out[40];
    JsonVal nodes[8];
    snprintf(json, sizeof(json), "{\"t\":\"%s\"}", text);
    const JsonVal *t = json_get(json_parse(json, strlen(json), nodes, 8), "t");
    CHECK(t != NULL, "JSON");
    for (size_t cap = 1; t && cap <= sizeof(text) + 1; cap++) {
        size_t want = 0;                                  /* whole characters that fit */
        for (size_t n = 1; n < cap && n < sizeof(text); n++)
            if (((unsigned char)text[n] & 0xC0) != 0x80) want = n;
        memset(out, 'x', sizeof(out));
        bool all = mf__json_str(t, out, cap);
        CHECK(all == (want == sizeof(text) - 1) && !strncmp(out, text, want) && !out[want], "%zu bytes: \"%.39s\"", cap, out);
    }
    snprintf(json, sizeof(json), "{\"t\":\"abc\\u82e5\"}");
    t = json_get(json_parse(json, strlen(json), nodes, 8), "t");
    memset(out, 'x', sizeof(out));
    CHECK(t && !mf__json_str(t, out, 6) && !strcmp(out, "abc"), "no room for \\u: \"%.39s\"", out);
    snprintf(json, sizeof(json), "{\"t\":\"ab\xc5\"}");
    t = json_get(json_parse(json, strlen(json), nodes, 8), "t");
    CHECK(t && mf__json_str(t, out, sizeof(out)) && !strcmp(out, "ab\xc5"), "a text that fits stays as it is");
}

int main(void) {
    composing();
    names();
    comparing();
    tracks();
    paths();
    cut_by_the_sdk();
    printf("pl-text-test: %d of %d\n", checks - failed, checks);
    return failed != 0;
}
