/* spelling.c - the library side of shared/pl_text.h, NW-A55 only.
 *
 * m3u files written on a Mac name the same files with other bytes than the
 * card has.  The exact path always goes first (store.c); this is for a line
 * that matched nothing. */
#include "daemon/library/internal.h"
#include "shared/log.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* Names of playlists, which SQLite hands over without a 0 at the end. */
static int name_order(void *ctx, int na, const void *a, int nb, const void *b) {
    (void)ctx;
    char x[256], y[256];
    if (na > (int)sizeof(x) - 1) na = sizeof(x) - 1;
    if (nb > (int)sizeof(y) - 1) nb = sizeof(y) - 1;
    memcpy(x, a, (size_t)na);
    memcpy(y, b, (size_t)nb);
    x[na] = 0;
    y[nb] = 0;
    return pl_compare(x, y);
}

void db_add_order(sqlite3 *db) {
    if (sqlite3_create_collation(db, PLAYLIST_ORDER, SQLITE_UTF8, NULL, name_order) != SQLITE_OK)
        LOG_I("library", "collation: %s\n", sqlite3_errmsg(db));
}

static PlPaths *all_tracks(sqlite3 *db) {
    PlPaths *p = pl_paths_new();
    sqlite3_stmt *st = NULL;
    if (!p) return NULL;
    /* By path, so the choice between two equal candidates is always the same. */
    if (sqlite3_prepare_v2(db,
        "SELECT path, id FROM tracks WHERE metadata_state=1 AND present=1 ORDER BY path",
        -1, &st, NULL) == SQLITE_OK) {
        int ok = 1;
        while (ok && sqlite3_step(st) == SQLITE_ROW)
            ok = pl_paths_add(p, (const char *)sqlite3_column_text(st, 0),
                              sqlite3_column_int(st, 1)) == 0;
        if (!ok) LOG_I("library", "m3u: no memory to compare every path\n");
    }
    sqlite3_finalize(st);
    return p;
}

int playlist_other_spelling(sqlite3 *db, PlPaths **paths, const char *line_path) {
    if (!*paths) *paths = all_tracks(db);
    int id = pl_paths_find(*paths, line_path, NULL);
    if (id < 0) return -1;
    sqlite3_stmt *st = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(db, "SELECT path FROM tracks WHERE id=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, id);
        ok = sqlite3_step(st) == SQLITE_ROW &&
             pl_stands_for((const char *)sqlite3_column_text(st, 0), line_path);
    }
    sqlite3_finalize(st);
    return ok ? id : -1;
}
