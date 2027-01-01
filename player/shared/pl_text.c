/* pl_text.c - composing and comparing text.  See pl_text.h. */
#include "shared/pl_text.h"
#include "shared/pl_text_table.h"

#include <string.h>
#include <strings.h>

#define N_PAIRS (sizeof(k_pairs) / sizeof(k_pairs[0]))

/* One character at `s`: its length, 1 with *cp = 0 for a byte that is not
 * UTF-8, 0 at the end and in a character the text ends in the middle of. */
static int decode(const char *s, unsigned *cp) {
    const unsigned char *p = (const unsigned char *)s;
    *cp = p[0];
    if (p[0] < 0x80) return p[0] ? 1 : 0;
    int n = p[0] >= 0xC2 && p[0] < 0xE0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3
          : p[0] >= 0xF0 && p[0] < 0xF5 ? 4 : 1;
    unsigned c = n == 1 ? 0 : p[0] & (0x7Fu >> n);
    for (int i = 1; i < n; i++) {
        if (!p[i]) return 0;
        if ((p[i] & 0xC0) != 0x80) { *cp = 0; return 1; }
        c = c << 6 | (p[i] & 0x3F);
    }
    *cp = c;
    return n;
}

static int encode(unsigned cp, char *out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | cp >> 12);
    out[1] = (char)(0x80 | (cp >> 6 & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

static int is_mark(unsigned cp) {
    return (cp >= 0x300 && cp < 0x370) || cp == 0x3099 || cp == 0x309A;
}

static int mark_class(unsigned cp) {
    return cp < 0x370 ? k_class[cp - 0x300] : 8;
}

static unsigned join(unsigned base, unsigned mark) {
    size_t lo = 0, hi = N_PAIRS;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const unsigned short *p = k_pairs[mid];
        if (p[0] < base || (p[0] == base && p[1] < mark)) lo = mid + 1;
        else hi = mid;
    }
    return lo < N_PAIRS && k_pairs[lo][0] == base && k_pairs[lo][1] == mark
               ? k_pairs[lo][2] : 0;
}

#define MARKS 16   /* accents on one letter that are still put together */

static int put(char *out, size_t cap, size_t *n, const char *from, int len) {
    if (*n + (size_t)len >= cap) return 0;
    memcpy(out + *n, from, (size_t)len);
    *n += (size_t)len;
    return 1;
}

void pl_compose(char *out, size_t cap, const char *in) {
    size_t n = 0;
    if (!cap) return;
    while (in && *in) {
        unsigned cp, mark, kept[MARKS];
        int count = 0, last = 0, len = decode(in, &cp), l;
        char letter[4];
        if (!len) break;
        memcpy(letter, in, (size_t)len);
        in += len;
        /* An accent joins the letter unless one of its own class, or of a
         * higher one, already stays between them (the rule of Unicode). */
        while (cp && count < MARKS && (l = decode(in, &mark)) > 0 && is_mark(mark)) {
            int class = mark_class(mark);
            unsigned one = last < class ? join(cp, mark) : 0;
            if (one) len = encode(cp = one, letter);
            else { kept[count++] = mark; last = class ? class : 255; }
            in += l;
        }
        /* All of this was read before the first byte is written, and what is
         * written is never longer, so `in` may be `out`. */
        if (!put(out, cap, &n, letter, len)) break;
        int k = 0;
        while (k < count && put(out, cap, &n, letter, encode(kept[k], letter))) k++;
        if (k < count) break;
    }
    out[n] = 0;
}

void pl_name(char *out, size_t cap, const char *path, const char *ext) {
    if (!cap) return;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *dot = strrchr(base, '.');
    if (!dot || (ext && strcasecmp(dot, ext))) dot = base + strlen(base);
    /* The ending goes before the cut: a cut name has none left to find.  No
     * file name of Linux or exFAT is longer than this. */
    char whole[1024];
    size_t n = (size_t)(dot - base);
    if (n >= sizeof(whole)) n = sizeof(whole) - 1;
    memcpy(whole, base, n);
    whole[n] = 0;
    pl_compose(out, cap, whole);
}

/* The bytes the next character has in a key, up to four; 0 at the end. */
static int place(const char **s, unsigned char out[4]) {
    while (**s) {
        unsigned cp;
        int len = decode(*s, &cp);
        if (!len) { *s += strlen(*s); break; }
        *s += len;
        if (!cp) { out[0] = 0xC1; return 1; }       /* not UTF-8 */
        if (cp < 0x80) {
            unsigned low = cp | 0x20;
            if (low >= 'a' && low <= 'z') out[0] = k_ascii[low - 'a'];
            else out[0] = (unsigned char)(cp > 'z' ? cp + 9 : cp);
            return 1;
        }
        if (is_mark(cp)) continue;
        unsigned char c = cp >= 0xC0 && cp < 0x250 ? k_latin[cp - 0xC0]
                        : cp >= 0x1E00 && cp < 0x1F00 ? k_latin_more[cp - 0x1E00] : 0;
        if (c >= 0xF0) { memcpy(out, k_two[c - 0xF0], 2); return 2; }
        if (c) { out[0] = c; return 1; }
        memcpy(out, *s - len, (size_t)len);         /* another script */
        return len;
    }
    return 0;
}

size_t pl_key(char *out, const char *s) {
    unsigned char part[4];
    size_t n = 0;
    for (int len; (len = place(&s, part)) > 0; n += (size_t)len)
        memcpy(out + n, part, (size_t)len);
    out[n] = 0;
    return n;
}

int pl_compare(const char *a, const char *b) {
    const char *pa = a, *pb = b;
    unsigned char xa[4], xb[4];
    int na = 0, nb = 0, ia = 0, ib = 0;
    for (;;) {
        if (ia == na) { ia = 0; na = place(&pa, xa); }
        if (ib == nb) { ib = 0; nb = place(&pb, xb); }
        if (!na || !nb) break;
        if (xa[ia] != xb[ib]) return xa[ia] < xb[ib] ? -1 : 1;
        ia++;
        ib++;
    }
    return na ? 1 : nb ? -1 : strcmp(a, b);
}
