/* canvas_text_test.c - NW-A55: a text drawn by vis_text_draw() that just fits its
 * place is not cut.  The rows of the GPU list give the count at their end exactly
 * the width of its text (browser_value_width()).  Every letter is 10 px wide. */
#include "frontends/lvgl/visualizer/canvas.c"

#include <stdio.h>

static bool glyph(const lv_font_t *f, lv_font_glyph_dsc_t *g, uint32_t c, uint32_t next) {
    (void)f; (void)c; (void)next;
    memset(g, 0, sizeof(*g));
    g->adv_w = g->box_w = g->box_h = 10;
    return true;
}

static const lv_font_t font = { .get_glyph_dsc = glyph, .line_height = 20, .base_line = 5 };

int main(void) {
    static const struct { const char *text; int room; const char *want; int width; } k[] = {
        { "9999 utw.", 90, "9999 utw.", 90 }, { "9999 utw.", 200, "9999 utw.", 90 },
        { "9999 utw.", 89, "9999 ut…", 80 }, { "1", 10, "1", 10 }, { "Łódź", 40, "Łódź", 40 },
        { "Łódź", 39, "Łó…", 30 }, { "abc", 25, "a…", 20 },
    };
    int failed = 0, n = (int)(sizeof(k) / sizeof(k[0]));
    lv_init();
    for (int i = 0; i < n; i++) {
        char out[64];
        int w = fit_text(k[i].text, &font, k[i].room, out, sizeof(out));
        if (!strcmp(out, k[i].want) && w == k[i].width) continue;
        failed++;
        printf("FAIL \"%s\" in %d px: \"%s\", %d px\n", k[i].text, k[i].room, out, w);
    }
    char little[8];     /* all of it fits the screen, but not the buffer */
    fit_text("abcdefghij", &font, 100, little, sizeof(little));
    if (strcmp(little, "abcdef")) { failed++; printf("FAIL short buffer: \"%s\"\n", little); }
    printf("canvas_text_test: %d checks, %d failed\n", n + 1, failed);
    return failed ? 1 : 0;
}
