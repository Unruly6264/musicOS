/* pl_text.h - letters with accents in the music library (NW-A55).
 *
 * A Mac writes "ż" in file names as two characters, "z" and a dot above;
 * tags and other systems use one.  Both look the same and are different bytes.
 * Here they become one for what is shown and compared.  A path is never
 * changed: it opens, deletes and identifies the file, byte for byte, and two
 * files whose names differ only in this way stay two files.
 *
 * Text is composed once, when a tag or a name is read.  The order of tracks is
 * worked out once per version of the library and kept as one number per track,
 * so sorting a page compares numbers.  Nothing here has a fixed size per track.
 *
 * Pure C without the daemon or LVGL.  No state, safe from every thread; the
 * objects below belong to whoever made them. */
#ifndef PLAYER_PL_TEXT_H
#define PLAYER_PL_TEXT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* `in` with every letter and its accents as one character.  Cuts only between
 * characters, and drops a character that `in` itself ends in the middle of.
 * `in` may be `out`: the result is never longer. */
void pl_compose(char *out, size_t cap, const char *in);

/* The last part of `path`, composed, without the ending.  `ext` NULL: any
 * ending; otherwise only that one (".m3u", case ignored). */
void pl_name(char *out, size_t cap, const char *path, const char *ext);

/* Order of two composed texts: digits and signs as strcasecmp() has them, then
 * a ą b c ć ... z ź ż, other accents with their plain letter, other scripts
 * last; equal ones by their bytes.  0 only for the same bytes. */
int pl_compare(const char *a, const char *b);

/* The same order for strcmp(): writes at most strlen(s) + 1 bytes, returns the
 * length.  Equal keys do not mean equal texts. */
size_t pl_key(char *out, const char *s);

/* ---- order of tracks ------------------------------------------------ */
/* Album artist, album, disc, number, title, path.  Empty or unknown artists
 * and albums are last.  The daemon and the shell both sort by this. */
typedef struct {
    const char *album_artist, *artist;   /* `artist` stands in for an empty one */
    const char *album, *title, *path;
    int disc, track;
} PlTrack;

int pl_track_cmp(const PlTrack *a, const PlTrack *b);

/* Position of each of `n` tracks in that order, to be free()d; NULL without
 * memory or for n <= 0.  `get` is asked once per track. */
int *pl_track_ranks(int n, void (*get)(void *ctx, int i, PlTrack *out), void *ctx);

/* 0..n-1 in the order of the texts, to be free()d; NULL as above.  Names of
 * artists: as pl_compare(), so as in pl_track_cmp(); the unknown one is last.
 * Paths: "/" is before every other sign, a folder before what follows it. */
int *pl_sorted_names(int n, const char *(*get)(void *ctx, int i), void *ctx);
int *pl_sorted_paths(int n, const char *(*get)(void *ctx, int i), void *ctx);

/* ---- paths written the other way ------------------------------------ */
/* For one m3u file: filled at the first line that matches nothing, asked for
 * every later one. */
typedef struct PlPaths PlPaths;

PlPaths *pl_paths_new(void);
void pl_paths_free(PlPaths *p);
/* 0, or -1 without memory.  Not after the first pl_paths_find(). */
int pl_paths_add(PlPaths *p, const char *path, int id);
/* The id of the track at `path`, with "." and ".." resolved; -1 for none.
 * The same bytes win, then the same bytes of the file name, then whichever was
 * added first.  `exact` (may be NULL): 1 when all bytes are the same. */
int pl_paths_find(PlPaths *p, const char *path, int *exact);

/* Whether a track found so can stand for the path of the line: not when the
 * line names a file that is there and is another one. */
int pl_stands_for(const char *track_path, const char *line_path);

#ifdef __cplusplus
}
#endif
#endif
