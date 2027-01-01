/* layout_check.c - does every label on the screen fit?  See layout_check.h.
 *
 * What is compared is the ink of the text, measured with the glyphs of its
 * font, not its line box: the line box of a CJK font is much taller than any
 * Latin letter, and rows are often lower than that on purpose. */
#include "tests/layout_check.h"

#include "frontends/lvgl/ui/ui_geometry.h"
#include "src/core/lv_obj_private.h"
#include "src/misc/lv_area_private.h"
#include "src/misc/lv_text_private.h"
#include "src/widgets/label/lv_label_private.h"

#include <stdlib.h>
#include <string.h>

#define MAX_ITEMS 2048
#define MAX_FOUND 2048
#define NO_DOTS 0xFFFFFFFFu
#define COVERS 200              /* opacity that hides what is behind: the toast has 230 */
#define SLACK 1                 /* px a letter may stick out: antialiasing */

/* Defects of the authors, and cuts somebody has looked at and accepted. */
typedef struct { const char *lang, *screen, *kind, *text, *why; } Exception;
static const Exception k_exceptions[] = {
#include "tests/layout_exceptions.h"
    { NULL, NULL, NULL, NULL, NULL }
};
static int used[sizeof(k_exceptions) / sizeof(k_exceptions[0])];

typedef struct {
    lv_obj_t *obj;
    lv_area_t ink;              /* where its letters are, before any cut */
    lv_area_t seen;             /* what the parents leave of the screen, scrolling allowed */
    lv_area_t view;             /* the same as it is now, without scrolling */
    int label;                  /* or something opaque that covers */
    char text[256];
} Item;

static Item items[MAX_ITEMS];
static int n_items;
static char *found[MAX_FOUND];
static int n_found, n_labels;
static FILE *report;
static const char *lang_now = "";

static int data(const char *s) { return strstr(s, LAYOUT_DATA_MARK) != NULL; }

void layout_check_to(FILE *out) { report = out; }

static void add(const char *screen, const char *kind, const char *text, const char *details) {
    if (!report) return;
    fprintf(report, "%s | %s | ", screen, kind);
    for (const char *p = text; *p; p++) fputc(*p == '\n' ? '/' : *p, report);
    fprintf(report, " | ");
    for (const char *p = details; *p; p++) fputc(*p == '\n' ? '/' : *p, report);
    fputc('\n', report);
}

/* LINE is "SCREEN | KIND | TEXT | DETAILS". */
int layout_check_merge(const char *line, const char *lang) {
    const char *kind = strstr(line, " | "), *text = kind ? strstr(kind + 3, " | ") : NULL;
    const char *end = text ? strstr(text + 3, " | ") : NULL;
    if (!end) return -1;
    lang_now = lang;
    for (int i = 0; i < n_found; i++) {
        const char *k = strstr(found[i], " | ");
        if (!strncmp(k, kind, (size_t)(end - kind) + 3)) return 0;
    }
    for (int i = 0; k_exceptions[i].lang; i++) {
        const Exception *e = &k_exceptions[i];
        size_t nk = strlen(e->kind);
        if ((*e->lang && strcmp(e->lang, lang)) || strncmp(e->screen, line, strlen(e->screen)) ||
            strncmp(e->kind, kind + 3, nk) || kind[3 + nk] != ' ' ||
            strncmp(e->text, text + 3, strlen(e->text))) continue;
        used[i] = 1;
        return 0;
    }
    if (n_found == MAX_FOUND) return -1;
    found[n_found++] = strdup(line);
    return 1;
}

/* LVGL writes the dots into the text itself; this puts the letters back. */
static void full_text(const lv_label_t *l, char *out, size_t cap) {
    const char *t = l->text ? l->text : "";
    if (l->dot_begin == NO_DOTS) { snprintf(out, cap, "%s", t); return; }
    char kept[LV_LABEL_DOT_NUM + 2] = { 0 };
    memcpy(kept, l->dot, LV_LABEL_DOT_NUM + 1);
    int whole = strlen(kept) == LV_LABEL_DOT_NUM + 1;
    snprintf(out, cap, "%.*s%s%s", (int)l->dot_begin, t, kept,
             whole ? t + l->dot_begin + LV_LABEL_DOT_NUM + 1 : "");
}

/* One letter; 0 at the end, -1 for bytes that are not UTF-8. */
static int letter(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int n = *p < 0x80 ? 0 : (*p & 0xe0) == 0xc0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 : (*p & 0xf8) == 0xf0 ? 3 : -1;
    if (!*p) return 0;
    if (n < 0) { (*s)++; return -1; }
    int c = n ? *p & (0x3f >> n) : *p;
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xc0) != 0x80) { *s += i; return -1; }
        c = c << 6 | (p[i] & 0x3f);
    }
    *s += n + 1;
    return c;
}

/* Free space above and below the letters in a line of this text. */
static void spare(const lv_font_t *f, const char *s, int *top, int *bottom) {
    int line = lv_font_get_line_height(f), t = line, b = line, c;
    while ((c = letter(&s)) != 0) {
        lv_font_glyph_dsc_t g;
        if (c <= ' ' || !lv_font_get_glyph_dsc(f, &g, (uint32_t)c, 0) || !g.box_h) continue;
        int under = f->base_line + g.ofs_y, over = line - under - g.box_h;
        if (over < t) t = over;
        if (under < b) b = under;
    }
    *top = t == line ? 0 : t;
    *bottom = b == line ? 0 : b;
}

/* Nothing but symbols of the icon font: they have no meaning to cut. */
static int icon(const char *s) {
    int c, any = 0;
    while ((c = letter(&s)) != 0) {
        if (c > ' ' && (c < 0xe000 || c > 0xf8ff)) return 0;
        any = 1;
    }
    return any;
}

static void letters(const Item *it, const char *screen, const lv_font_t *f) {
    const char *s = it->text;
    /* The copy here may itself be cut in the middle of a letter. */
    int whole = strlen(it->text) < sizeof(it->text) - 1, c;
    while ((c = letter(&s)) != 0) {
        lv_font_glyph_dsc_t g;
        char d[40];
        if (c < 0) {
            if (*s || whole) add(screen, "utf8", it->text, "half a letter");
            return;
        }
        if (c <= ' ' || c == 0x200b) continue;
        if (lv_font_get_glyph_dsc(f, &g, (uint32_t)c, 0) && !g.is_placeholder) continue;
        snprintf(d, sizeof(d), "U+%04X", (unsigned)c);
        add(screen, "glyph", it->text, d);
    }
}

/* The widest piece that cannot be broken. */
static int widest_word(const char *s, const lv_font_t *f, int space) {
    int widest = 0;
    while (*s) {
        size_t n = strcspn(s, " \n-/");
        char word[256];
        lv_point_t p;
        snprintf(word, sizeof(word), "%.*s", (int)n, s);
        lv_text_get_size(&p, word, f, space, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (p.x > widest) widest = p.x;
        s += n + (s[n] != 0);
    }
    return widest;
}

static void one_label(lv_obj_t *o, const lv_area_t *seen, const lv_area_t *view, const char *screen) {
    lv_label_t *l = (lv_label_t *)o;
    Item *it = &items[n_items];
    full_text(l, it->text, sizeof(it->text));
    if (!it->text[strspn(it->text, " \n")]) return;
    const lv_font_t *f = lv_obj_get_style_text_font(o, 0);
    int space = lv_obj_get_style_text_letter_space(o, 0);
    int own = data(it->text) || icon(it->text), wraps = l->long_mode == LV_LABEL_LONG_MODE_WRAP, top, bottom;
    lv_area_t box;
    lv_point_t t;
    char d[120];
    lv_obj_get_content_coords(o, &box);
    int w = lv_area_get_width(&box), h = lv_area_get_height(&box);
    lv_text_get_size(&t, it->text, f, space, lv_obj_get_style_text_line_space(o, 0),
                     wraps ? w : LV_COORD_MAX, l->recolor ? LV_TEXT_FLAG_RECOLOR : LV_TEXT_FLAG_NONE);
    spare(f, it->text, &top, &bottom);
    n_labels++;
    letters(it, screen, f);

    snprintf(d, sizeof(d), "text %dx%d+%d, place %dx%d, at %d,%d", (int)t.x, (int)t.y - top - bottom, top,
             w, h, (int)box.x1, (int)box.y1);
    if (l->dot_begin != NO_DOTS) {
        if (!own) add(screen, "dots", it->text, d);
    } else if (!own && t.x > w + SLACK) {
        add(screen, "wide", it->text, d);
    } else if (wraps && !own && widest_word(it->text, f, space) > w + SLACK) {
        add(screen, "word", it->text, d);
    }
    int lines_h = l->dot_begin != NO_DOTS || (own && !wraps) ? lv_font_get_line_height(f) : t.y;
    if ((top < -SLACK || lines_h - bottom > h + SLACK) && !icon(it->text)) add(screen, "high", it->text, d);

    int tw = t.x > w ? w : t.x, x = box.x1;
    lv_text_align_t al = lv_obj_calculate_style_text_align(o, 0, it->text);
    if (al == LV_TEXT_ALIGN_CENTER) x += (w - tw) / 2;
    else if (al == LV_TEXT_ALIGN_RIGHT) x += w - tw;
    lv_area_set(&it->ink, x, box.y1 + top, x + tw - 1, box.y1 + lines_h - bottom - 1);
    it->obj = o;
    it->seen = *seen;
    it->view = *view;
    it->label = 1;
    n_items++;
}

/* Lower and upper edges may be cut where the user can scroll. */
static void walk(lv_obj_t *o, lv_area_t seen, lv_area_t view, int opa, const char *screen) {
    if (lv_obj_is_hidden(o) || n_items >= MAX_ITEMS) return;
    lv_area_t a, in, c;
    opa = opa * lv_obj_get_style_opa(o, 0) / 255;
    if (opa < 8) return;
    lv_obj_get_coords(o, &a);
    c = a;
    int some = lv_area_intersect(&in, &a, &seen), now = lv_area_intersect(&a, &a, &view);
    if (now && opa * lv_obj_get_style_bg_opa(o, 0) / 255 >= COVERS) {
        Item *it = &items[n_items++];
        memset(it, 0, sizeof(*it));
        it->obj = o;
        it->seen = it->view = a;
    }
    if (lv_obj_check_type(o, &lv_label_class)) { one_label(o, &seen, &view, screen); return; }
    if (!lv_obj_is_overflow_visible(o)) {
        if (lv_obj_is_scrollable(o) && (lv_obj_get_scroll_dir(o) & LV_DIR_VER) &&
            lv_obj_get_scroll_top(o) + lv_obj_get_scroll_bottom(o) > 0) {
            if (c.x1 > seen.x1) seen.x1 = c.x1;
            if (c.x2 < seen.x2) seen.x2 = c.x2;
            seen.y1 = -LV_COORD_MAX / 2;
            seen.y2 = LV_COORD_MAX / 2;
        } else if (some) {
            seen = in;
        } else {
            return;
        }
        if (now) view = a;
        else lv_area_set(&view, 0, 0, -1, -1);
    }
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) walk(lv_obj_get_child(o, (int32_t)i), seen, view, opa, screen);
}

/* Is `part` of item i behind something drawn after it and before item `end`? */
static int behind(const lv_area_t *part, int i, int end) {
    for (int j = i + 1; j < end; j++)
        if (!items[j].label && lv_area_is_in(part, &items[j].view, 0)) return 1;
    return 0;
}

static int hidden_by_later(int i) { return behind(&items[i].ink, i, n_items); }

static void collect(lv_obj_t *root, const char *screen) {
    lv_area_t all = { 0, 0, UI_SCREEN_W - 1, UI_SCREEN_H - 1 };
    n_items = 0;
    lv_obj_update_layout(root);
    walk(root, all, all, 255, screen);
}

int layout_check(lv_obj_t *root, const char *screen) {
    static char hidden[MAX_ITEMS];
    int before = n_labels;
    char d[300];
    collect(root, screen);
    for (int i = 0; i < n_items; i++) hidden[i] = (char)(items[i].label && hidden_by_later(i));
    for (int i = 0; i < n_items; i++) {
        const Item *a = &items[i];
        if (!a->label || hidden[i]) continue;
        const lv_area_t *k = &a->ink, *s = &a->seen;
        if (k->x1 + SLACK < s->x1 || k->x2 > s->x2 + SLACK || k->y1 + SLACK < s->y1 || k->y2 > s->y2 + SLACK) {
            int out = k->x1 > s->x2 || k->x2 < s->x1 || k->y1 > s->y2 || k->y2 < s->y1;
            snprintf(d, sizeof(d), "ink %d,%d-%d,%d, seen %d,%d-%d,%d", (int)k->x1, (int)k->y1, (int)k->x2,
                     (int)k->y2, (int)s->x1, (int)s->y1, (int)s->x2, (int)s->y2);
            if (!out && !data(a->text)) add(screen, "parent", a->text, d);
            if (out) continue;
        }
        lv_area_t at, bt;
        if (!lv_area_intersect(&at, k, &a->view)) continue;
        for (int j = i + 1; j < n_items; j++) {
            const Item *b = &items[j];
            lv_area_t both;
            if (!b->label || hidden[j] || !lv_area_intersect(&bt, &b->ink, &b->view) ||
                !lv_area_intersect(&both, &at, &bt)) continue;
            if (lv_area_get_width(&both) <= 2 || lv_area_get_height(&both) < 1 ||
                behind(&both, i, j)) continue;
            snprintf(d, sizeof(d), "%dx%d on \"%.120s\" at %d,%d", (int)lv_area_get_width(&both),
                     (int)lv_area_get_height(&both), b->text, (int)both.x1, (int)both.y1);
            add(screen, "over", a->text, d);
        }
    }
    return n_labels - before;
}

unsigned layout_check_state(lv_obj_t *root) {
    FILE *keep = report;
    unsigned h = 2166136261u;
    report = NULL;
    collect(root, "");
    report = keep;
    for (int i = 0; i < n_items; i++) {
        if (!items[i].label || hidden_by_later(i)) continue;
        for (const char *s = items[i].text; *s; s++)
            if (*s < '0' || *s > '9') h = (h ^ (unsigned char)*s) * 16777619u;
    }
    return h;
}

int layout_check_end(FILE *out, int show) {
    int bad = n_found;
    for (int i = 0; i < n_found; i++) {
        fprintf(out, "%s\n", found[i]);
        if (i < show) printf("  %.230s\n", found[i]);
    }
    for (int i = 0; k_exceptions[i].lang; i++) {
        const Exception *e = &k_exceptions[i];
        if (used[i] || (*e->lang && strcmp(e->lang, lang_now))) continue;
        printf("  exception not needed: %s | %s | %s\n", e->screen, e->kind, e->text);
        bad++;
    }
    return bad;
}
