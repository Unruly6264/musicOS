/* pl_order.c - order of tracks, and paths written the other way (pl_text.h). */
#include "shared/pl_text.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ---- order of tracks ------------------------------------------------ */

/* The tokens of library.h and the words the scanner writes for an empty tag. */
static const char *known(const char *s) {
    static const char *const unknown[] = {
        "@i18n:UNKNOWN_ARTIST", "@i18n:UNKNOWN_ALBUM", "Unknown Artist", "Unknown Album",
    };
    if (!s || !s[0]) return NULL;
    if (s[0] != '@' && s[0] != 'U') return s;
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++)
        if (!strcmp(s, unknown[i])) return NULL;
    return s;
}

static const char *who(const PlTrack *t) {
    return known(t->album_artist && t->album_artist[0] ? t->album_artist : t->artist);
}

static const char *what(const PlTrack *t) {
    return t->title && t->title[0] ? t->title : t->path;
}

static int numbers_cmp(int disc_a, int track_a, int disc_b, int track_b) {
    int da = disc_a > 0 ? disc_a : 1, db = disc_b > 0 ? disc_b : 1;
    if (da != db) return da < db ? -1 : 1;
    int ta = track_a > 0 ? track_a : INT_MAX, tb = track_b > 0 ? track_b : INT_MAX;
    return ta < tb ? -1 : ta > tb;
}

static int known_cmp(const char *a, const char *b) {
    if (!a || !b) return a ? -1 : b ? 1 : 0;
    return pl_compare(a, b);
}

int pl_track_cmp(const PlTrack *a, const PlTrack *b) {
    int r = known_cmp(who(a), who(b));
    if (!r) r = known_cmp(known(a->album), known(b->album));
    if (!r) r = numbers_cmp(a->disc, a->track, b->disc, b->track);
    if (!r) r = pl_compare(what(a), what(b));
    return r ? r : strcmp(a->path, b->path);
}

/* A text and its key.  Keys live in one block, freed when the sort is done. */
typedef struct { const char *text, *key; } Keyed;

typedef struct {
    Keyed who, album, what;
    const char *path;
    int disc, track, index;
} TrackRow;

static int keyed_cmp(const Keyed *a, const Keyed *b) {
    if (!a->text || !b->text) return a->text ? -1 : b->text ? 1 : 0;
    int r = strcmp(a->key, b->key);
    return r ? r : strcmp(a->text, b->text);
}

static int row_cmp(const void *pa, const void *pb) {
    const TrackRow *a = pa, *b = pb;
    int r = keyed_cmp(&a->who, &b->who);
    if (!r) r = keyed_cmp(&a->album, &b->album);
    if (!r) r = numbers_cmp(a->disc, a->track, b->disc, b->track);
    if (!r) r = keyed_cmp(&a->what, &b->what);
    if (!r) r = strcmp(a->path, b->path);
    return r ? r : a->index - b->index;
}

static size_t room(const char *s) { return s ? strlen(s) + 1 : 0; }

static Keyed keyed(const char *s, char **at) {
    Keyed k = { s, NULL };
    if (s) { k.key = *at; *at += pl_key(*at, s) + 1; }
    return k;
}

int *pl_track_ranks(int n, void (*get)(void *ctx, int i, PlTrack *out), void *ctx) {
    if (n <= 0) return NULL;
    TrackRow *rows = malloc((size_t)n * sizeof(*rows));
    int *ranks = malloc((size_t)n * sizeof(*ranks));
    char *keys = NULL;
    size_t need = 1;
    for (int i = 0; rows && i < n; i++) {
        PlTrack t;
        memset(&t, 0, sizeof(t));
        get(ctx, i, &t);
        rows[i] = (TrackRow){ { who(&t), NULL }, { known(t.album), NULL }, { what(&t), NULL },
                              t.path, t.disc, t.track, i };
        need += room(rows[i].who.text) + room(rows[i].album.text) + room(rows[i].what.text);
    }
    if (rows && ranks) keys = malloc(need);
    if (!keys) { free(rows); free(ranks); return NULL; }
    char *at = keys;
    for (int i = 0; i < n; i++) {
        rows[i].who = keyed(rows[i].who.text, &at);
        rows[i].album = keyed(rows[i].album.text, &at);
        rows[i].what = keyed(rows[i].what.text, &at);
    }
    qsort(rows, (size_t)n, sizeof(*rows), row_cmp);
    for (int i = 0; i < n; i++) ranks[rows[i].index] = i;
    free(keys);
    free(rows);
    return ranks;
}

typedef struct { Keyed name; int index; } NameRow;

static int name_cmp(const void *pa, const void *pb) {
    const NameRow *a = pa, *b = pb;
    int r = keyed_cmp(&a->name, &b->name);
    return r ? r : a->index - b->index;
}

static int *sorted(int n, const char *(*get)(void *ctx, int i), void *ctx, int paths) {
    if (n <= 0) return NULL;
    NameRow *rows = malloc((size_t)n * sizeof(*rows));
    int *order = malloc((size_t)n * sizeof(*order));
    char *keys = NULL;
    size_t need = 1;
    for (int i = 0; rows && i < n; i++) {
        const char *text = get(ctx, i);
        rows[i] = (NameRow){ { paths ? text : known(text), NULL }, i };
        need += room(rows[i].name.text);
    }
    if (rows && order) keys = malloc(need);
    if (!keys) { free(rows); free(order); return NULL; }
    char *at = keys;
    for (int i = 0; i < n; i++) {
        char *key = at;
        rows[i].name = keyed(rows[i].name.text, &at);
        /* "Album/x" before "Album 2/x"; in a name ("AC/DC") it is a sign. */
        for (char *p = key; paths && p < at; p++) if (*p == '/') *p = 1;
    }
    qsort(rows, (size_t)n, sizeof(*rows), name_cmp);
    for (int i = 0; i < n; i++) order[i] = rows[i].index;
    free(keys);
    free(rows);
    return order;
}

int *pl_sorted_names(int n, const char *(*get)(void *ctx, int i), void *ctx) {
    return sorted(n, get, ctx, 0);
}

int *pl_sorted_paths(int n, const char *(*get)(void *ctx, int i), void *ctx) {
    return sorted(n, get, ctx, 1);
}

/* ---- paths written the other way ------------------------------------ */

typedef struct {
    uint64_t composed, bytes, name;   /* of the path, and of its file name */
    int id, order;
} PathRow;

struct PlPaths {
    PathRow *rows;
    int n, cap, sorted;
};

static uint64_t hash(const char *s) {      /* FNV-1a, as library_uid() */
    uint64_t h = 1469598103934665603ull;
    while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ull; }
    return h;
}

/* "a/./b//../c" -> "a/c", in place.  By the text alone: the file is not there
 * under this spelling, so realpath() cannot do it. */
static void tidy(char *path) {
    int root = path[0] == '/';
    char *out = path + root;
    for (const char *p = out; *p; ) {
        const char *end = strchr(p, '/');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == 2 && p[0] == '.' && p[1] == '.') {
            if (out > path + root) out--;               /* the '/' it ends with */
            while (out > path + root && out[-1] != '/') out--;
        } else if (len && !(len == 1 && p[0] == '.')) {
            memmove(out, p, len);
            out += len;
            if (end) *out++ = '/';
        }
        p += len + (end != NULL);
    }
    *out = 0;
}

static int describe(PathRow *r, const char *path) {
    size_t size = strlen(path) + 1;
    char *text = malloc(size);
    if (!text) return -1;
    memcpy(text, path, size);
    tidy(text);
    const char *slash = strrchr(text, '/');
    r->bytes = hash(text);
    r->name = hash(slash ? slash + 1 : text);
    pl_compose(text, size, text);
    r->composed = hash(text);
    free(text);
    return 0;
}

PlPaths *pl_paths_new(void) { return calloc(1, sizeof(PlPaths)); }

void pl_paths_free(PlPaths *p) {
    if (p) free(p->rows);
    free(p);
}

int pl_paths_add(PlPaths *p, const char *path, int id) {
    if (!p || !path || p->sorted) return -1;
    if (p->n == p->cap) {
        int cap = p->cap ? p->cap * 2 : 256;
        PathRow *rows = realloc(p->rows, (size_t)cap * sizeof(*rows));
        if (!rows) return -1;
        p->rows = rows;
        p->cap = cap;
    }
    PathRow *r = &p->rows[p->n];
    if (describe(r, path) != 0) return -1;
    r->id = id;
    r->order = p->n++;
    return 0;
}

static int path_cmp(const void *pa, const void *pb) {
    const PathRow *a = pa, *b = pb;
    if (a->composed != b->composed) return a->composed < b->composed ? -1 : 1;
    return a->order - b->order;
}

int pl_paths_find(PlPaths *p, const char *path, int *exact) {
    PathRow want;
    if (exact) *exact = 0;
    if (!p || !path || describe(&want, path) != 0) return -1;
    if (!p->sorted) {
        if (p->n) qsort(p->rows, (size_t)p->n, sizeof(*p->rows), path_cmp);
        p->sorted = 1;
    }
    int lo = 0, hi = p->n;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (p->rows[mid].composed < want.composed) lo = mid + 1;
        else hi = mid;
    }
    const PathRow *best = NULL;
    int points = -1;
    for (int i = lo; i < p->n && p->rows[i].composed == want.composed; i++) {
        const PathRow *r = &p->rows[i];
        int now = r->bytes == want.bytes ? 2 : r->name == want.name ? 1 : 0;
        if (now > points) { points = now; best = r; }
    }
    if (exact) *exact = points == 2;
    return best ? best->id : -1;
}

int pl_stands_for(const char *track_path, const char *line_path) {
    struct stat line, track;
    if (!track_path) return 0;
    if (stat(line_path, &line) != 0) return 1;
    return stat(track_path, &track) == 0 && line.st_dev == track.st_dev &&
           line.st_ino == track.st_ino;
}
