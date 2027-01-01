/* pl_library_test.c - NW-A55: real files with names and tags written both ways,
 * through the real scanner, database, shell projection and list pages.
 *
 * A file system that keeps the bytes of a name (ext4, exFAT) is needed for two
 * files with one name; on a Mac those parts say so and are left out. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE         /* nftw() */
#endif
#include "daemon/library/internal.h"
#include "frontends/lvgl/browser/internal.h"

#include <ftw.h>
#include <uninorm.h>

static int failed, checks;
#define CHECK(ok, ...) do { checks++; if (!(ok)) { failed++; printf("FAIL %d: ", __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *nfd(const char *s) {
    static char out[4][512];
    static int k;
    char *o = out[k = (k + 1) % 4];
    size_t n = 511;
    u8_normalize(UNINORM_NFD, (const uint8_t *)s, strlen(s), (uint8_t *)o, &n);
    o[n] = 0;
    return o;
}

/* ---- the shell: an SDK client that holds the daemon's library ------- */
static MfTrackInfo *g_rows;
static MfArtistInfo g_artists[64];
static int g_rows_n, g_artists_n, g_indexed = 1;

static uint32_t g_newer;
uint32_t mf_lib_generation(const MfClient *c) { (void)c; return library_generation() + g_newer; }
int64_t mf_lib_track_count(const MfClient *c) { (void)c; return g_rows_n; }
int64_t mf_lib_visible_count(const MfClient *c) { (void)c; return g_rows_n; }
bool mf_lib_scanning(const MfClient *c) { (void)c; return false; }
bool mf_lib_dir_ignored(const MfClient *c, const char *d) { (void)c; (void)d; return false; }
const MfTrackInfo *mf_lib_row_at(const MfClient *c, int i) { (void)c; return i >= 0 && i < g_rows_n ? &g_rows[i] : NULL; }
int mf_lib_artist_count(const MfClient *c) { (void)c; return g_artists_n; }
bool mf_lib_artist_at(const MfClient *c, int i, MfArtistInfo *out) {
    (void)c;
    if (i < 0 || i >= g_artists_n) return false;
    *out = g_artists[i];
    return true;
}
int mf_lib_playlist_count(const MfClient *c) { (void)c; return 0; }
bool mf_lib_playlist_at(const MfClient *c, int i, MfPlaylistInfo *o) { (void)c; (void)i; (void)o; return false; }
MfError mf_lib_playlist_tracks_request(MfClient *c, const char *p) { (void)c; (void)p; return g_indexed ? MF_OK : MF_ERR_IO; }
int mf_lib_playlist_track_count(const MfClient *c, const char *p) { (void)c; (void)p; return 0; }
bool mf_lib_playlist_track_at(const MfClient *c, const char *p, int i, int32_t *o) { (void)c; (void)p; (void)i; (void)o; return false; }
MfError mf_cmd_set_dir_ignored(MfClient *c, const char *d, bool on, MfOpId *op) { (void)c; (void)d; (void)on; (void)op; return MF_OK; }
MfError mf_cmd_library_scan(MfClient *c, MfOpId *op) { (void)c; (void)op; return MF_OK; }
MfError mf_cmd_library_rebuild(MfClient *c, MfOpId *op) { (void)c; (void)op; return MF_OK; }
MfError mf_cmd_playlist_refresh(MfClient *c, const char *p, MfOpId *op) { (void)c; (void)p; (void)op; return MF_OK; }
const MfView *mf_view(const MfClient *c) { (void)c; return NULL; }

static void shell_sync(void) {
    free(g_rows);
    g_rows_n = library_count();
    g_rows = calloc((size_t)g_rows_n + 1, sizeof(*g_rows));
    g_artists_n = 0;
    for (int i = 0; i < g_rows_n; i++) {
        const LibraryTrack *t = library_get(i);
        MfTrackInfo *m = &g_rows[i];
        m->id = t->id;
        snprintf(m->path, sizeof(m->path), "%s", t->path);
        snprintf(m->title, sizeof(m->title), "%s", t->title);
        snprintf(m->artist, sizeof(m->artist), "%s", t->artist);
        snprintf(m->album, sizeof(m->album), "%s", t->album);
        snprintf(m->album_artist, sizeof(m->album_artist), "%s", t->album_artist);
        m->disc_no = t->disc_no;
        m->track_no = t->track_no;
    }
    for (int i = 0; i < library_artist_count() && i < 64; i++)          /* backwards */
        snprintf(g_artists[g_artists_n++].name, sizeof(g_artists[0].name), "%s",
                 library_artist_name(library_artist_count() - 1 - i));
}

/* ---- what the list pages call in the rest of the shell -------------- */
static char g_titles[64][128], g_args[64][512];
static int g_items;
void item_add(BrowserUI *b, int type, int index, const char *path, const char *name, const char *icon,
              const char *title, const char *sub, const char *value, int chevron) {
    (void)b; (void)type; (void)index; (void)name; (void)icon; (void)sub; (void)value; (void)chevron;
    snprintf(g_titles[g_items], sizeof(g_titles[0]), "%s", title);
    snprintf(g_args[g_items++], sizeof(g_args[0]), "%s", path ? path : "");
}
void set_section(BrowserUI *b, const char *t) { (void)b; (void)t; }
void set_empty(BrowserUI *b, const char *t) { (void)b; (void)t; }
int ui_is_audio(const char *n) { return media_is_audio_path(n); }
void ui_human_size(long long v, char *o, size_t n) { snprintf(o, n, "%lld", v); }
int ui_dirconfig_own_ignore(const char *d) { (void)d; return 0; }
int ui_dirconfig_effective(const char *d) { (void)d; return 0; }
void ui_trim(char *s) { s[strcspn(s, "\r\n")] = 0; }
int ui_has_suffix(const char *s, const char *x) { size_t n = strlen(s), m = strlen(x); return n >= m && !strcmp(s + n - m, x); }
void add_track_item(BrowserUI *b, int i, const char *s) { (void)b; (void)i; (void)s; }
const char *ui_base_name(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
void ui_path_dirname(const char *p, char *o, size_t n) { snprintf(o, n, "%s", p); *strrchr(o, '/') = 0; }

/* ---- files ---------------------------------------------------------- */
static char g_root[256];
static const char *at(const char *rel) {
    static char out[4][512];
    static int k;
    k = (k + 1) % 4;
    snprintf(out[k], sizeof(out[0]), "%s/%s", g_root, rel);
    return out[k];
}

static void u32(FILE *f, unsigned v, int big) {
    for (int i = 0; i < 4; i++) fputc((int)(v >> (big ? 24 - 8 * i : 8 * i) & 0xFF), f);
}

static size_t frame(char *o, const char *id, const char *text) {       /* ID3v2.4, UTF-8 */
    size_t n = strlen(text) + 1;
    if (n == 1) return 0;
    memcpy(o, id, 4);
    o[4] = o[5] = 0; o[6] = (char)(n >> 7); o[7] = (char)(n & 127); o[8] = o[9] = 0; o[10] = 3;
    memcpy(o + 11, text, n - 1);
    return n + 10;
}

/* A short WAV with an ID3 tag. */
static void wav(const char *path, const char *title, const char *artist, const char *album, const char *album_artist) {
    char dir[512], tag[2048];
    for (char *p = strcpy(dir, path) + strlen(g_root) + 1; (p = strchr(p, '/')); *p++ = '/') { *p = 0; mkdir(dir, 0755); }
    size_t n = 10;
    n += frame(tag + n, "TIT2", title);
    n += frame(tag + n, "TPE1", artist);
    n += frame(tag + n, "TALB", album);
    n += frame(tag + n, "TPE2", album_artist);
    memcpy(tag, "ID3\4\0\0\0\0", 8);
    tag[8] = (char)((n - 10) >> 7); tag[9] = (char)((n - 10) & 127);
    if (n & 1) tag[n++] = 0;
    FILE *f = fopen(path, "wb");
    if (!f) { CHECK(0, "cannot write %s", path); return; }
    fwrite("RIFF", 1, 4, f); u32(f, (unsigned)(4 + 24 + 8 + 3200 + 8 + n), 0); fwrite("WAVEfmt ", 1, 8, f);
    u32(f, 16, 0); u32(f, 1 | 1 << 16, 0); u32(f, 16000, 0); u32(f, 32000, 0); u32(f, 2 | 16 << 16, 0);
    fwrite("data", 1, 4, f); u32(f, 3200, 0);
    for (int i = 0; i < 3200; i++) fputc(0, f);
    fwrite("id3 ", 1, 4, f); u32(f, (unsigned)n, 0); fwrite(tag, 1, n, f);
    fclose(f);
}

static void scan(void) {
    CHECK(library_rescan() == 0, "scan");
    while (library_scanning()) usleep(1000);
    library_reload();
    shell_sync();
}

static int gone(const char *p, const struct stat *s, int t, struct FTW *f) { (void)s; (void)t; (void)f; return remove(p); }

static int cmp_daemon(const void *a, const void *b) {
    return library_track_order_cmp(library_get(*(const int *)a), library_get(*(const int *)b));
}
static int cmp_shell(const void *a, const void *b) { return ui_lib_index_cmp(*(const int *)a, *(const int *)b); }

static const char *title_of(int id) { int i = library_find_id(id); return i < 0 ? "?" : library_get(i)->title; }

static int ids_of(const char *m3u, int *ids) { return library_playlist_track_ids(m3u, ids, 32); }

/* ui_library.c is built with -Dpl_track_ranks=test_ranks. */
static int g_no_memory;
int *test_ranks(int n, void (*get)(void *ctx, int i, PlTrack *out), void *ctx) {
    return g_no_memory ? NULL : pl_track_ranks(n, get, ctx);
}

/* The shell against the tracks and artists it has right now. */
static int in_order(void) {
    for (int i = 0; i < g_rows_n; i++) for (int j = 0; j < g_rows_n; j++) {
        const MfTrackInfo *a = &g_rows[i], *b = &g_rows[j];
        PlTrack x = { a->album_artist, a->artist, a->album, a->title, a->path, (int)a->disc_no, (int)a->track_no };
        PlTrack y = { b->album_artist, b->artist, b->album, b->title, b->path, (int)b->disc_no, (int)b->track_no };
        int want = pl_track_cmp(&x, &y), got = ui_lib_index_cmp(i, j);
        if ((want > 0) != (got > 0) || (want < 0) != (got < 0)) return 0;
    }
    return 1;
}
static int artists_in_order(void) {
    MfArtistInfo a = { .name = "" }, b = { .name = "" };
    for (int i = 1; i < g_artists_n - 1; i++) {                       /* the last one is the unknown */
        ui_lib_artist_at(i - 1, &a);
        ui_lib_artist_at(i, &b);
        if (pl_compare(a.name, b.name) >= 0) return 0;
    }
    return 1;
}
static void swap_rows(int a, int b) { MfTrackInfo t = g_rows[a]; g_rows[a] = g_rows[b]; g_rows[b] = t; }

/* Each sign of a new library alone makes the shell sort again. */
static void sorted_again(void) {
    for (int i = 0; i < g_rows_n; i++) {                               /* one album, many of everything */
        MfTrackInfo *t = &g_rows[i];
        snprintf(t->album, sizeof(t->album), "Jeden");
        snprintf(t->artist, sizeof(t->artist), "Gość %d", i % 4);
        snprintf(t->album_artist, sizeof(t->album_artist), "%s", i % 3 ? "Zespół" : "");
        t->disc_no = 1 + i % 2;
        t->track_no = i * 7 % 5;
    }
    g_newer++;
    CHECK(in_order(), "album artist, disc and number");
    swap_rows(0, g_rows_n - 1);
    g_newer++;
    CHECK(in_order(), "another generation");
    MfTrackInfo *was = g_rows;
    g_rows = calloc((size_t)g_rows_n + 1, sizeof(*g_rows));
    for (int i = 0; i < g_rows_n; i++) g_rows[i] = was[g_rows_n - 1 - i];
    CHECK(in_order(), "another copy");
    free(was);
    swap_rows(0, g_rows_n - 2);
    g_rows_n--;
    CHECK(in_order(), "another count");
    CHECK(artists_in_order(), "artists");
    for (int i = 0; i + 1 < g_artists_n; i++) snprintf(g_artists[i].name, sizeof(g_artists[i].name), "%c", 'a' + i * 5 % 17);
    g_artists_n--;
    CHECK(artists_in_order(), "other artists");
    g_no_memory = 1;
    g_newer++;
    CHECK(in_order(), "without memory");
    g_no_memory = 0;
    g_newer++;
}

#define TRACKS 13            /* before "Two files with one name" */

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(g_root, sizeof(g_root), "%s/pl-library-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(g_root)) return 2;
    setenv("MUSICOS_MUSIC_ROOT", g_root, 1);
    setenv("MUSICOS_MUSIC_SD_ROOT", at("none"), 1);

    ui_lib_bind((MfClient *)&g_rows);           /* only ever handed back to the functions above */

    /* One album in both spellings, in the tag and in the name. */
    wav(at(nfd("Łona/Żal/1 Świt.wav")), nfd("Świt"), nfd("Żółć"), nfd("Żal"), nfd("Żółć"));
    wav(at("Łona/Żal/2 Łąka.wav"), "Łąka", "Żółć", "Żal", "Żółć");
    wav(at(nfd("Bez tagu/Źródło.wav")), "", "", "", "");
    wav(at("x/a.wav"), "a", "Świetliki", "Ogród", "");
    wav(at("x/b.wav"), "b", "Żywiołak", "Nowa", "");
    wav(at("x/c.wav"), "c", nfd("Čechomor"), "Proměny", "");
    wav(at("x/d.wav"), "d", nfd("Björk"), "Debut", "");
    wav(at("x/e.wav"), "e", "Motörhead", "Bomber", "");
    wav(at("x/f.wav"), "f", "T.Love", "King", "");
    wav(at("x/g.wav"), "g", "2 plus 1", "Irlandzki", "");
    wav(at("x/h.wav"), "h", nfd("Łona"), "Absurd", "");
    wav(at("x/i.wav"), "i", "AC/DC", "Powerage", "");
    wav(at("x/j.wav"), "j", "AC Acoustics", "Understanding", "");
    FILE *f = fopen(at(nfd("Ćwiczenia.m3u")), "w");
    fprintf(f, "\xEF\xBB\xBF#EXTM3U\r\nŁona/Żal/1 Świt.wav\r\n%s\r\n", nfd("Łona/Żal/2 Łąka.wav"));
    fprintf(f, "%s/1 Świt.wav\r\n", nfd("Łona/Żal"));                 /* again, mixed: no second time */
    fprintf(f, "x/../Bez tagu/Źródło.wav\nx/a.wav\nx/żaden.wav\n");
    fclose(f);
    static const char *const lists[] = { "Zorza.m3u", "ćma.m3u", "Cz.m3u", "Żuk.m3u", "ala.m3u" };
    for (int i = 0; i < 5; i++) { f = fopen(at(lists[i]), "w"); fputs("x/a.wav\n", f); fclose(f); }

    library_init(at("db/library.db"));
    scan();
    CHECK(library_count() == TRACKS, "%d tracks", library_count());

    /* Shown composed; the path has the bytes of the card. */
    int i = library_find_path(at(nfd("Łona/Żal/1 Świt.wav")));
    if (i < 0) i = library_find_path(at("Łona/Żal/1 Świt.wav"));      /* APFS may compose */
    const LibraryTrack *t = library_get(i);
    CHECK(t && !strcmp(t->title, "Świt") && !strcmp(t->album, "Żal") && !strcmp(t->artist, "Żółć") &&
          !strcmp(t->album_artist, "Żółć"), "tags: %s", t ? t->title : "no track");
    CHECK(t && access(t->path, R_OK) == 0, "the path opens");
    int no_tag = -1, n;
    for (i = 0; i < library_count(); i++) if (strstr(library_get(i)->path, "Bez tagu")) no_tag = i;
    CHECK(no_tag >= 0 && !strcmp(library_get(no_tag)->title, "Źródło"), "title of a file without one");

    /* One artist, one album, and the order of lists, queue and daemon. */
    static const char *const artists[] = { "2 plus 1", "AC Acoustics", "AC/DC", "Björk", "Čechomor", "Łona", "Motörhead", "Świetliki",
                                           "T.Love", "Żółć", "Żywiołak" };
    CHECK(ui_lib_artist_count() == 12, "%d artists", ui_lib_artist_count());
    for (i = 0; i < 11; i++) {
        MfArtistInfo a = { .name = "" };
        ui_lib_artist_at(i, &a);
        CHECK(!strcmp(a.name, artists[i]), "artist %d of the shell: \"%s\"", i, a.name);
    }
    for (i = 0, n = 0; i < library_artist_count(); i++) {
        if (!strcmp(library_artist_name(i), "Unknown Artist") || n == 11) continue;
        CHECK(!strcmp(library_artist_name(i), artists[n]), "artist %d of the daemon: \"%s\"", i, library_artist_name(i));
        n++;
    }
    CHECK(n == 11, "%d artists of the daemon", n);
    int by_daemon[TRACKS], by_shell[TRACKS];
    for (i = 0; i < TRACKS; i++) by_daemon[i] = by_shell[i] = TRACKS - 1 - i;
    qsort(by_daemon, TRACKS, sizeof(int), cmp_daemon);
    qsort(by_shell, TRACKS, sizeof(int), cmp_shell);
    CHECK(!memcmp(by_daemon, by_shell, sizeof(by_shell)), "the shell and the daemon sort in two ways");
    static const char *const titles[] = { "g", "j", "i", "d", "c", "h", "e", "a", "f", "Łąka", "Świt", "b", "Źródło" };
    for (i = 0; i < TRACKS; i++) CHECK(!strcmp(library_get(by_shell[i])->title, titles[i]), "track %d: \"%s\"", i, library_get(by_shell[i])->title);
    /* The page of artists and the list of tracks: artists in one order. */
    int place = -1;
    for (i = 0; i < ui_lib_artist_count(); i++) {
        MfArtistInfo a = { .name = "" };
        ui_lib_artist_at(i, &a);
        int first = 0;
        while (first < TRACKS && strcmp(library_get(by_shell[first])->artist, a.name)) first++;
        CHECK(first > place && first < TRACKS, "artist %d, \"%s\", is elsewhere in the tracks", i, a.name);
        place = first;
    }

    /* Playlists: every line found once, in the order of names. */
    int ids[32];
    LibraryPlaylist pl;
    static const char *const sorted[] = { "ala", "Cz", "ćma", "Ćwiczenia", "Zorza", "Żuk" };
    CHECK(library_playlist_count() == 6, "%d playlists", library_playlist_count());
    for (i = 0; i < 6; i++) {
        CHECK(library_playlist_get(i, &pl) == 0 && !strcmp(pl.name, sorted[i]), "playlist %d: \"%s\"", i, pl.name);
    }
    library_playlist_get(3, &pl);
    CHECK(access(pl.path, R_OK) == 0, "the playlist opens");
    n = ids_of(pl.path, ids);
    static const char *const lines[] = { "Świt", "Łąka", "Źródło", "a" };
    CHECK(n == 4, "%d lines found", n);
    for (i = 0; i < n && i < 4; i++) CHECK(!strcmp(title_of(ids[i]), lines[i]), "line %d: \"%s\"", i, title_of(ids[i]));
    static BrowserUI ui;
    int from_file[32];
    CHECK(m3u_load(&ui, pl.path, from_file, 32) == 4, "the shell reads the same file");
    for (i = 0; i < n && i < 4; i++) CHECK(library_get(from_file[i])->id == ids[i], "line %d of the shell", i);
    ui.m3u_count = 0;
    scan_m3u_dir(&ui, g_root, 0);
    m3u_sort(&ui);
    CHECK(ui.m3u_count == 6, "%d playlists of the shell", ui.m3u_count);
    for (i = 0; i < 6; i++) CHECK(!strcmp(ui.m3u[i].name, sorted[i]), "playlist %d of the shell: \"%s\"", i, ui.m3u[i].name);

    /* A track the library knows by the path of a link. */
    CHECK(symlink("x", at("link")) == 0, "link");
    f = fopen(at("link.m3u"), "w");
    fputs("link/b.wav\n", f);
    fclose(f);
    i = library_find_path(at("x/b.wav"));
    snprintf(g_rows[i].path, sizeof(g_rows[i].path), "%s", at("link/b.wav"));
    CHECK(m3u_load(&ui, at("link.m3u"), from_file, 32) == 1 && from_file[0] == i, "a line through a link");
    unlink(at("link"));
    unlink(at("link.m3u"));

    /* The page of a folder: letters composed, paths that open. */
    snprintf(ui.page.arg, sizeof(ui.page.arg), "%s", at("Łona/Żal"));
    if (access(ui.page.arg, R_OK) != 0) snprintf(ui.page.arg, sizeof(ui.page.arg), "%s", at(nfd("Łona/Żal")));
    build_files_dir(&ui);
    CHECK(g_items >= 1 && strstr("1 Świt.wav 2 Łąka.wav", g_titles[0]), "row: \"%s\"", g_titles[0]);
    for (i = 0; i < g_items; i++) CHECK(access(g_args[i], R_OK) == 0, "row %d does not open", i);

    /* Its order is that of the letters shown, not of the bytes on the card. */
    wav(at(nfd("litery/Żaba.wav")), "", "", "", "");
    wav(at("litery/Zz.wav"), "", "", "", "");
    wav(at(nfd("litery/ąb.wav")), "", "", "", "");
    wav(at("litery/az.wav"), "", "", "", "");
    g_items = 0;
    snprintf(ui.page.arg, sizeof(ui.page.arg), "%s", at("litery"));
    build_files_dir(&ui);
    static const char *const letters[] = { "az.wav", "ąb.wav", "Zz.wav", "Żaba.wav" };
    CHECK(g_items == 4, "%d rows", g_items);
    for (i = 0; i < 4; i++) CHECK(!strcmp(g_titles[i], letters[i]), "row %d: \"%s\"", i, g_titles[i]);

    /* A folder plays one subfolder after the other. */
    wav(at("f/Album 2/a.wav"), "", "", "", "");
    wav(at("f/Album/b.wav"), "", "", "", "");
    scan();
    int queue[2] = { library_find_path(at("f/Album 2/a.wav")), library_find_path(at("f/Album/b.wav")) }, second = queue[1];
    folder_order(queue, 2);
    CHECK(second >= 0 && queue[0] == second, "\"Album 2\" plays before \"Album\"");
    sorted_again();
    shell_sync();

    /* Two files with one name. */
    wav(at("dwa/Ż.wav"), "złożony", "x", "y", "");
    wav(at(nfd("dwa/Ż.wav")), "rozłożony", "x", "y", "");
    wav(at("dwa/ą.wav"), "ą", "x", "y", "");
    wav(at("dwa/az.wav"), "az", "x", "y", "");
    struct stat one, two;
    stat(at("dwa/Ż.wav"), &one);
    stat(at(nfd("dwa/Ż.wav")), &two);
    if (one.st_ino == two.st_ino) {
        printf("two files with one name: left out, this file system has one\n");
    } else {
        f = fopen(at("dwa.m3u"), "w");
        fprintf(f, "%s\ndwa/Ż.wav\n", nfd("dwa/Ż.wav"));
        fclose(f);
        scan();
        int a = library_find_path(at("dwa/Ż.wav")), b = library_find_path(at(nfd("dwa/Ż.wav")));
        CHECK(a >= 0 && b >= 0 && a != b, "two files are two tracks");
        CHECK(!strcmp(library_get(a)->title, "złożony") && !strcmp(library_get(b)->title, "rozłożony"), "each has its own tags");
        n = ids_of(at("dwa.m3u"), ids);
        CHECK(n == 2 && !strcmp(title_of(ids[0]), "rozłożony") && !strcmp(title_of(ids[1]), "złożony"), "each line has its own file");
        CHECK(m3u_load(&ui, at("dwa.m3u"), from_file, 32) == 2 && from_file[0] == b && from_file[1] == a, "so in the shell");
        g_items = 0;
        snprintf(ui.page.arg, sizeof(ui.page.arg), "%s", at("dwa"));
        build_files_dir(&ui);
        CHECK(g_items == 4 && !strcmp(g_titles[0], "az.wav") && !strcmp(g_titles[1], "ą.wav") && !strcmp(g_titles[2], "Ż.wav") &&
              !strcmp(g_titles[3], "Ż.wav") && strcmp(g_args[2], g_args[3]), "the folder shows both, in order");
        int play[4];
        for (i = 0, n = 0; i < library_count(); i++) if (strstr(library_get(i)->path, "/dwa/")) play[n++] = i;
        folder_order(play, n);
        for (i = 0; i < 4; i++) CHECK(!strcmp(library_get(play[i])->path, g_args[i]), "the folder plays in another order, %d", i);
        /* One goes; a line with its bytes now means the other, a line with the
         * bytes of a file outside the library means nothing. */
        unlink(at("dwa/Ż.wav"));
        CHECK(access(at(nfd("dwa/Ż.wav")), F_OK) == 0, "the other file stays");
        scan();
        CHECK(library_find_path(at("dwa/Ż.wav")) < 0 && library_find_path(at(nfd("dwa/Ż.wav"))) >= 0, "only one track is gone");
        CHECK(ids_of(at("dwa.m3u"), ids) == 1, "both lines mean the one that is left");
        f = fopen(at("dwa/Ż.wav"), "w");
        fputs("not music", f);
        fclose(f);
        f = fopen(at("dwa.m3u"), "w");
        fputs("dwa/Ż.wav\n", f);
        fclose(f);
        scan();
        CHECK(ids_of(at("dwa.m3u"), ids) == 0, "a file that does not play is not another one");
        CHECK(m3u_load(&ui, at("dwa.m3u"), from_file, 32) == 0, "so in the shell");
    }
    library_shutdown();
    nftw(g_root, gone, 16, FTW_DEPTH | FTW_PHYS);
    free(g_rows);
    printf("pl-library-test: %d of %d\n", checks - failed, checks);
    return failed != 0;
}
