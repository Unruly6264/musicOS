/* layout_check_test.c - does layout_check.c see what is wrong, and only that?
 * On the real screens it has nothing to say, so a check that says nothing at all
 * would pass there.  Made-up labels in a made-up font: every letter is 10 px
 * wide, a line is 20 px, the letters are 5..14 px below its top. */
#include "tests/layout_check.h"
#include "frontends/lvgl/ui/ui_geometry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failed;
static lv_obj_t *root;
static lv_style_t style;

/* 'H' sticks out at the top, 'q' at the bottom, '~' is not in the font. */
static bool glyph(const lv_font_t *f, lv_font_glyph_dsc_t *g, uint32_t c, uint32_t next) {
    (void)f; (void)next;
    if (c == '~' || c == 0x200b) return false;
    memset(g, 0, sizeof(*g));
    g->adv_w = 10;
    g->box_w = 10;
    g->box_h = c == 'H' ? 18 : c == 'h' ? 16 : c == ' ' ? 0 : 10;
    g->ofs_y = c == 'q' ? -8 : c == 'y' ? -6 : 0;
    g->format = LV_FONT_GLYPH_FORMAT_A8;
    return true;
}

static const lv_font_t font = { .get_glyph_dsc = glyph, .line_height = 20, .base_line = 5 };

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int opa) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_opa(o, (lv_opa_t)opa, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int w, int h, lv_label_long_mode_t mode) {
    lv_obj_t *o = lv_label_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_add_style(o, &style, 0);
    lv_label_set_long_mode(o, mode);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_label_set_text(o, text);
    return o;
}
#define CLIP LV_LABEL_LONG_MODE_CLIP
#define WRAP LV_LABEL_LONG_MODE_WRAP
#define DOTS LV_LABEL_LONG_MODE_DOTS

static void same(const char *what, const char *got, const char *want) {
    checks++;
    if (!strcmp(got, want)) return;
    failed++;
    printf("FAIL %s: \"%s\", not \"%s\"\n", what, got, want);
}

static void is(const char *what, long got, long want) {
    checks++;
    if (got == want) return;
    failed++;
    printf("FAIL %s: %ld, not %ld\n", what, got, want);
}

/* The findings as "KIND TEXT;", then an empty screen for the next case. */
static void finds(const char *what, const char *want) {
    char line[1024], got[1024] = "";
    FILE *f = tmpfile();
    if (!f) exit(2);
    layout_check_to(f);
    layout_check(root, "s");
    layout_check_to(NULL);
    rewind(f);
    while (fgets(line, sizeof(line), f)) {
        char *kind = strstr(line, " | "), *text = kind ? strstr(kind + 3, " | ") : NULL;
        char *end = text ? strstr(text + 3, " | ") : NULL;
        size_t n = strlen(got);
        if (!end) { snprintf(got + n, sizeof(got) - n, "?"); continue; }
        *text = *end = 0;
        snprintf(got + n, sizeof(got) - n, "%s %s;", kind + 3, text + 3);
    }
    fclose(f);
    same(what, got, want);
    lv_obj_clean(root);
}

static void one(const char *what, const char *text, int w, int h, lv_label_long_mode_t mode, const char *want) {
    label(root, text, 100, 100, w, h, mode);
    finds(what, want);
}

#define DATA LAYOUT_DATA_MARK           /* six letters, 60 px */
#define ICONS "\xee\x80\x80\xee\x80\x81\xee\x80\x82"

static void single(void) {
    one("fits", "abcdef", 60, 20, CLIP, "");
    one("1 px is antialiasing", "abcdef", 59, 20, CLIP, "");
    one("too wide", "abcdef", 58, 20, CLIP, "wide abcdef;");
    one("too wide, data", DATA, 30, 20, CLIP, "");
    one("too wide, symbols", ICONS, 20, 20, CLIP, "");
    one("dots", "abcdefgi", 50, 20, DOTS, "dots abcdefgi;");
    one("dots, data", DATA "abc", 50, 20, DOTS, "");
    one("no dots needed", "abcde", 50, 20, DOTS, "");
    one("two lines", "abc def", 40, 40, WRAP, "");
    one("no room for the second line", "abc def", 40, 20, WRAP, "high abc def;");
    one("a word wider than the place", "ab cdefgi", 50, 60, WRAP, "word ab cdefgi;");
    one("a word wider than the place, data", DATA, 50, 60, WRAP, "");
    one("widest word is not the last", "abcdefg hi", 50, 80, WRAP, "word abcdefg hi;");
    one("breaks at a hyphen", "abc-def", 40, 60, WRAP, "");
    one("sticks out at the top", "aH", 60, 20, CLIP, "high aH;");
    one("1 px at the top", "ah", 60, 20, CLIP, "");
    one("sticks out at the bottom", "aq", 60, 20, CLIP, "high aq;");
    one("1 px at the bottom", "ay", 60, 20, CLIP, "");
    one("sticks out at the bottom, with room", "aq", 60, 24, CLIP, "");
    one("place too low", "abc", 60, 12, CLIP, "high abc;");
    one("place too low for a symbol", ICONS, 60, 12, CLIP, "");
    one("not in the font", "ab~", 60, 20, CLIP, "glyph ab~;");
    one("half a letter", "ab\xc5", 60, 20, CLIP, "utf8 ab\xc5;");
    one("half a letter inside", "a\xc5" "b", 60, 20, CLIP, "utf8 a\xc5" "b;");
    one("half a letter at the start", "\xff" "ab", 60, 20, CLIP, "utf8 \xff" "ab;");
    one("a break nobody sees", "a\xe2\x80\x8b" "b", 60, 20, CLIP, "");
    one("sticks out at the top, first letter", "Ha", 60, 20, CLIP, "high Ha;");
    one("sticks out at the bottom, first letter", "qa", 60, 20, CLIP, "high qa;");
    one("symbols and a space", ICONS " " ICONS, 20, 20, CLIP, "");
    one("letters behind the symbols in Unicode", "\xef\xa4\x80\xef\xa4\x81", 10, 20, CLIP, "wide \xef\xa4\x80\xef\xa4\x81;");
    one("a word 1 px too wide", "ab cdefgh", 59, 60, WRAP, "");
    one("data, two lines in one", DATA "\nab", 60, 20, CLIP, "");
    one("data, no room for the second line", DATA " ab", 60, 20, WRAP, "high " DATA " ab;");
    one("dots, two lines in one", "ab\ncdefghij", 50, 20, DOTS, "dots ab/cdefghij;");
    char many[500] = "";
    for (int i = 0; i < 70; i++) strcat(many, "\xc3\xb3\xc3\xb3\xc3\xb3 ");
    one("only the copy ends in half a letter", many, 300, 300, WRAP, "");
    lv_label_set_recolor(label(root, "#ff0000 ab#", 100, 100, 20, 20, CLIP), true);
    finds("colours are no letters", "");
    one("only spaces", "  ", 5, 5, CLIP, "");
}

static lv_obj_t *scrolled(void) {
    lv_obj_t *p = box(root, 100, 100, 50, 50, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(p, LV_DIR_VER);
    return p;
}

static void parents(void) {
    lv_obj_t *p = box(root, 100, 100, 50, 50, 0);
    label(p, "abcdef", 0, 0, 60, 20, CLIP);
    finds("cut by the parent, right", "parent abcdef;");
    label(box(root, 100, 100, 50, 50, 0), "abc", -10, 0, 60, 20, CLIP);
    finds("cut by the parent, left", "parent abc;");
    label(box(root, 100, 100, 50, 50, 0), "abc", 0, 38, 60, 20, CLIP);
    finds("cut by the parent, below", "parent abc;");
    label(box(root, 100, 100, 50, 50, 0), "abc", 0, -10, 60, 20, CLIP);
    finds("cut by the parent, above", "parent abc;");
    label(box(root, 100, 100, 50, 50, 0), DATA, 0, 0, 60, 20, CLIP);
    finds("cut by the parent, data", "");
    label(box(root, 100, 100, 50, 50, 0), "abc", 60, 0, 60, 20, CLIP);
    finds("all of it outside", "");
    p = box(root, 100, 100, 50, 50, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    label(p, "abcdef", 0, 0, 60, 20, CLIP);
    finds("parent that does not cut", "");
    p = scrolled();
    label(p, "abc", 0, 38, 40, 20, CLIP);
    label(p, "abcd", 0, 80, 40, 20, CLIP);
    finds("the user can scroll to it", "");
    p = box(root, 100, 100, 50, 50, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(p, LV_DIR_HOR);
    label(p, "abcd", 0, 38, 40, 20, CLIP);
    finds("only to the side", "parent abcd;");
    p = scrolled();
    label(p, "abcdef", 0, 80, 60, 20, CLIP);
    finds("scrolling down does not help", "parent abcdef;");
    p = scrolled();
    label(p, "abc", -10, 80, 40, 20, CLIP);
    finds("nor on the left", "parent abc;");
    label(scrolled(), "abc", 0, -10, 40, 20, CLIP);
    finds("nothing to scroll", "parent abc;");
    label(box(box(root, 100, 100, 50, 50, 0), 60, 0, 50, 50, 0), "abc", 0, 0, 40, 20, CLIP);
    is("outside with its parent: not counted", layout_check(root, "s"), 0);
    lv_obj_clean(root);
    label(box(root, 100, 100, 50, 50, 0), "abcdef", 0, 0, 60, 20, CLIP);
    box(root, 90, 90, 200, 50, 255);
    finds("cut, but behind something", "");
}

static void pairs(void) {
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    label(root, "efgi", 137, 100, 40, 20, CLIP);
    finds("3 px are not", "over abcd;");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    lv_obj_t *q = box(root, 90, 90, 200, 50, 0);
    lv_obj_set_style_opa(q, 0, 0);
    label(q, "efgi", 10, 10, 40, 20, CLIP);
    finds("one in something transparent", "");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    q = box(root, 90, 90, 200, 50, 0);
    lv_obj_set_style_opa(q, 100, 0);
    box(q, 0, 0, 200, 50, 255);
    label(root, "efgi", 100, 100, 40, 20, CLIP);
    finds("a cover in something half transparent", "over abcd;");
    label(root, "abcdef", 100, 100, 60, 20, CLIP);
    label(root, "gi", 140, 100, 20, 20, CLIP);
    box(root, 135, 90, 60, 50, 255);
    finds("the upper one is covered", "");
    label(root, "abcdef", 100, 100, 60, 20, CLIP);
    box(root, 135, 90, 60, 50, 255);
    label(root, "gi", 140, 100, 20, 20, CLIP);
    finds("covered just where the other one is", "");
    label(root, DATA, 100, 100, 30, 20, CLIP);
    label(root, "gi", 140, 100, 20, 20, CLIP);
    finds("beside data that is cut", "");
    label(root, "efgi", 100, 180, 40, 20, CLIP);
    label(scrolled(), "abcd", 0, 80, 40, 20, CLIP);
    finds("the upper one scrolled out of sight", "");
    q = box(scrolled(), 0, 80, 50, 20, 0);
    label(q, "abcd", 0, 0, 40, 20, CLIP);
    label(root, "efgi", 100, 180, 40, 20, CLIP);
    finds("scrolled out of sight with its parent", "");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    label(root, "efgi", 130, 100, 40, 20, CLIP);
    finds("one on another", "over abcd;");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    label(root, "efgi", 138, 100, 40, 20, CLIP);
    finds("2 px are allowed", "");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    label(root, "efgi", 100, 110, 40, 20, CLIP);
    finds("places overlap, letters do not", "");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    label(root, "efgi", 100, 109, 40, 20, CLIP);
    finds("letters overlap by a line", "over abcd;");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    lv_obj_add_flag(label(root, "efgi", 100, 100, 40, 20, CLIP), LV_OBJ_FLAG_HIDDEN);
    finds("one is hidden", "");
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    lv_obj_set_style_opa(label(root, "efgi", 100, 100, 40, 20, CLIP), 0, 0);
    finds("one is transparent", "");
    for (int opa = 100; opa <= 230; opa += 130) {
        label(root, "abcd", 100, 100, 40, 20, CLIP);
        label(box(root, 90, 90, 200, 50, opa), "efgi", 10, 10, 40, 20, CLIP);
        finds(opa < 200 ? "behind something transparent" : "behind something opaque", opa < 200 ? "over abcd;" : "");
    }
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    box(root, 90, 90, 30, 50, 255);
    label(root, "efgi", 100, 100, 40, 20, CLIP);
    finds("only half of it covered", "over abcd;");
    box(root, 90, 90, 200, 50, 255);
    label(root, "abcd", 100, 100, 40, 20, CLIP);
    label(root, "efgi", 100, 100, 40, 20, CLIP);
    finds("the cover is below both", "over abcd;");
    lv_obj_set_style_text_align(label(root, "ab", 100, 100, 100, 20, CLIP), LV_TEXT_ALIGN_RIGHT, 0);
    label(root, "cdef", 100, 100, 40, 20, CLIP);
    finds("aligned to the right", "");
    lv_obj_set_style_text_align(label(root, "ab", 100, 100, 100, 20, CLIP), LV_TEXT_ALIGN_RIGHT, 0);
    label(root, "cd", 180, 100, 20, 20, CLIP);
    finds("aligned to the right, on another", "over ab;");
    lv_obj_set_style_text_align(label(root, "ab", 100, 100, 100, 20, CLIP), LV_TEXT_ALIGN_CENTER, 0);
    label(root, "cd", 140, 100, 20, 20, CLIP);
    finds("in the middle, on another", "over ab;");
    lv_obj_set_style_text_align(label(root, "ab", 100, 100, 100, 20, CLIP), LV_TEXT_ALIGN_CENTER, 0);
    label(root, "cdef", 100, 100, 40, 20, CLIP);
    label(root, "cdef", 160, 100, 40, 20, CLIP);
    finds("in the middle, others beside it", "");
    lv_obj_t *p = scrolled();
    label(p, "abcd", 0, 80, 40, 20, CLIP);
    label(root, "efgi", 100, 180, 40, 20, CLIP);
    finds("scrolled out of sight", "");
}

static unsigned state(const char *text, int hidden) {
    lv_obj_t *o = label(root, text, 100, 100, 100, 20, CLIP);
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    unsigned s = layout_check_state(root);
    lv_obj_clean(root);
    return s;
}

static void states(void) {
    is("the same", state("abc", 0) == state("abc", 0), 1);
    is("another text", state("abc", 0) == state("abd", 0), 0);
    is("another time", state("10:31", 0) == state("09:58", 0), 1);
    is("hidden", state("abc", 1) == state("abc", 0), 0);
    label(root, "a", 0, 0, 20, 20, CLIP);
    label(root, "b", 0, 40, 20, 20, CLIP);
    lv_obj_add_flag(label(root, "c", 0, 80, 20, 20, CLIP), LV_OBJ_FLAG_HIDDEN);
    label(root, "  ", 0, 120, 20, 20, CLIP);
    is("labels counted", layout_check(root, "s"), 2);
    unsigned before = layout_check_state(root);
    label(root, "x", 0, 160, 20, 20, CLIP);
    box(root, 0, 150, 50, 50, 255);
    is("covered", layout_check_state(root) == before, 1);
    lv_obj_clean(root);
}

static void merging(void) {
    const char *pl = "pl_PL";
    FILE *all = tmpfile();
    if (!all) exit(2);
    is("no finding", layout_check_merge("s | wide | abc", pl), -1);
    is("new", layout_check_merge("s | wide | abc | d", pl), 1);
    is("known from another screen", layout_check_merge("t | wide | abc | e", pl), 0);
    is("another kind", layout_check_merge("s | dots | abc | d", pl), 1);
    is("another text", layout_check_merge("s | wide | abcd | d", pl), 1);
    is("exception", layout_check_merge("s | high | /contents/Music/x | d", pl), 0);
    is("exception of another kind", layout_check_merge("s | wide | /contents/Music/x | d", pl), 1);
    is("exception of another language", layout_check_merge("s | dots | Hardware Acceleration | d", pl), 1);
    /* Five findings; "/opt3/musicOS/data/" was not needed, the English ones are not asked for. */
    is("all in all", layout_check_end(all, 0), 6);
    is("the other exception", layout_check_merge("s | dots | /opt3/musicOS/data/x | d", pl), 0);
    is("nothing unneeded", layout_check_end(all, 0), 5);
    fclose(all);
}

static uint8_t pixels[UI_SCREEN_W * 40 * 4];

int main(void) {
    lv_init();
    lv_display_t *d = lv_display_create(UI_SCREEN_W, UI_SCREEN_H);
    lv_display_set_buffers(d, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_style_init(&style);
    lv_style_set_text_font(&style, &font);
    root = lv_screen_active();
    lv_obj_remove_style_all(root);
    single();
    parents();
    pairs();
    states();
    merging();
    printf("layout_check_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
