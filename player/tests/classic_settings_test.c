// SPDX-License-Identifier: GPL-3.0-or-later
/* classic_settings_test.c - every row of the settings of musicos-ui-classic
 * does what its label says, with and without the High Gain row.
 *
 * The real classic_lists.c; what it would call is replaced below and only
 * notes its name.  The same source runs for each DEVICE.
 *
 *   make classic-settings-test DEVICE=a55
 *   make classic-settings-test DEVICE=zx300a
 */
#define CLASSIC_I18N_IMPL
#include "classic_i18n.h"
#include "classic_library.h"
#include "classic_nav.h"
#include "classic_prefs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef EXPECT_HIGH_GAIN
#error "the Makefile passes EXPECT_HIGH_GAIN per DEVICE"
#endif

static int failures;
#define CHECK(c, ...) do { if (!(c)) { \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); \
    printf("\n"); failures++; } } while (0)

static MfView g_view;
static char g_did[128];         /* what the last row did */

static void did(const char *what) {
    CHECK(!g_did[0], "\"%s\" after \"%s\"", what, g_did);
    snprintf(g_did, sizeof(g_did), "%s", what);
}

const MfView *mf_view(const MfClient *mf) { (void)mf; return &g_view; }
MfError mf_cmd_set_shuffle(MfClient *mf, bool on, MfOpId *op) {
    (void)mf; (void)on; (void)op; did("shuffle"); return MF_OK;
}
MfError mf_cmd_set_mode(MfClient *mf, const char *mode, MfOpId *op) {
    (void)mf; (void)mode; (void)op; did("mode"); return MF_OK;
}
MfError mf_cmd_set_loudness(MfClient *mf, bool on, MfOpId *op) {
    (void)mf; (void)on; (void)op; did("loudness"); return MF_OK;
}
MfError mf_cmd_settings_set(MfClient *mf, const char *key, int value, MfOpId *op) {
    (void)mf; (void)value; (void)op; did(key); return MF_OK;
}
MfError mf_cmd_region_set_locale(MfClient *mf, const char *locale, MfOpId *op) {
    (void)mf; (void)locale; (void)op; did("locale"); return MF_OK;
}
MfError mf_cmd_library_scan(MfClient *mf, MfOpId *op) {
    (void)mf; (void)op; did("scan"); return MF_OK;
}
MfError mf_system_switch_frontend(MfClient *mf, const char *path, MfOpId *op) {
    (void)mf; (void)op;
    CHECK(!strcmp(path, "shell"), "switches to \"%s\"", path);
    did("switch"); return MF_OK;
}
void classic_prefs_cycle_clicker(ClassicApp *app, uint32_t now) { (void)app; (void)now; did("clicker"); }
void classic_prefs_toggle_theme(ClassicApp *app, uint32_t now) { (void)app; (void)now; did("theme"); }

/* What a row shows at its right end. */
const char *classic_prefs_clicker_label(const ClassicApp *app) { (void)app; return "clicker"; }
bool classic_nav_setting_bool(const MfClient *mf, const char *key) {
    (void)mf;
    CHECK(EXPECT_HIGH_GAIN && !strcmp(key, "sound.high_gain"), "asks for \"%s\"", key);
    return true;
}
void classic_nav_toast_err(ClassicApp *app, const char *what, MfError err, uint32_t now) {
    (void)app; (void)what; (void)err; (void)now;
}
void classic_toast(ClassicApp *app, const char *msg, uint32_t now, uint32_t ms) {
    (void)app; (void)msg; (void)now; (void)ms;
}

/* The other screens are not looked at. */
#define NOT_HERE(type, name, args) type name args { printf("FAIL called " #name "\n"); exit(1); }
#pragma GCC diagnostic ignored "-Wunused-parameter"
NOT_HERE(MfError, mf_cmd_play_track, (MfClient *mf, const MfTrackRef *ref, MfOpId *op))
NOT_HERE(MfError, mf_cmd_queue_set, (MfClient *mf, const MfCommitPoint *c, const MfQueueItem *items,
                                     int count, int start, const char *label, MfOpId *op))
NOT_HERE(MfError, mf_cmd_queue_set_shuffled, (MfClient *mf, const MfCommitPoint *c, const MfQueueItem *items,
                                              int count, const char *label, MfOpId *op))
NOT_HERE(MfCommitPoint, mf_commit_point, (const MfClient *mf))
NOT_HERE(bool, mf_lib_make_queue_item, (const MfClient *mf, int index, MfQueueItem *out))
NOT_HERE(bool, mf_lib_playlist_at, (const MfClient *mf, int index, MfPlaylistInfo *out))
NOT_HERE(int, mf_lib_playlist_count, (const MfClient *mf))
NOT_HERE(bool, mf_lib_playlist_track_at, (const MfClient *mf, const char *path, int index, int32_t *row))
NOT_HERE(int, mf_lib_playlist_track_count, (const MfClient *mf, const char *path))
NOT_HERE(const MfTrackInfo *, mf_lib_row_at, (const MfClient *mf, int index))
NOT_HERE(bool, mf_queue_make_ref, (const MfClient *mf, int row, MfTrackRef *out))
NOT_HERE(bool, mf_queue_row_at, (const MfClient *mf, int row, MfQueueRow *out))
NOT_HERE(int, mf_queue_row_count, (const MfClient *mf))
NOT_HERE(int, classic_lib_albums_for_artist, (const ClassicLib *lib, const MfClient *mf, const char *artist,
                                              ClassicAlbum *out, int cap))
NOT_HERE(int, classic_lib_find_id, (const ClassicLib *lib, int32_t id))
NOT_HERE(int, classic_lib_folder_entries, (const MfClient *mf, const char *dir, ClassicFolderEntry *out, int cap))
NOT_HERE(int, classic_lib_tracks_for_album, (const ClassicLib *lib, const MfClient *mf, const char *album,
                                             const char *artist, int *out, int cap))
NOT_HERE(int, classic_lib_tracks_for_artist, (const ClassicLib *lib, const MfClient *mf, const char *artist,
                                              int *out, int cap))
NOT_HERE(void, classic_nav_push, (ClassicApp *app, ClassicScreenKind kind, const char *title, const char *arg,
                                  const char *arg2, uint32_t now))

int main(void) {
    static const struct { const char *label, *value, *does; } k_rows[] = {
        { "Shuffle", "Off", "shuffle" }, { "Repeat", NULL, "mode" }, { "Loudness", "On", "loudness" },
#if EXPECT_HIGH_GAIN
        { "High Gain", "On", "sound.high_gain" },
#endif
        { "Clicker", "clicker", "clicker" }, { "Appearance", "Black", "theme" },
        { "Language", "English", "locale" }, { "Rescan Library", "Run", "scan" },
        { "Switch to musicOS", "", "switch" },
    };
    const int rows = (int)(sizeof(k_rows) / sizeof(k_rows[0]));
    static ClassicApp app;
    app.depth = 1;
    app.stack[0].kind = SCR_SETTINGS;
    app.theme = CLASSIC_THEME_BLACK;
    g_view.playback.mode = MF_MODE_SEQ;
    g_view.volume.loudness = true;

    CHECK(classic_nav_row_count(&app) == rows, "%d rows", classic_nav_row_count(&app));
    for (int i = 0; i <= rows; i++) {   /* the last one is behind the end */
        char label[96], sub[96], value[96];
        bool chevron, playing;
        classic_i18n_set_lang(CLASSIC_LANG_EN_US);
        classic_nav_row_info(&app, i, label, sizeof(label), sub, sizeof(sub),
                             value, sizeof(value), &chevron, &playing);
        g_did[0] = '\0';
        app.stack[0].sel = i;
        classic_nav_activate_row(&app, 1000);
        const char *want = i < rows ? k_rows[i].label : "", *does = i < rows ? k_rows[i].does : "";
        CHECK(!strcmp(label, want), "row %d is \"%s\", not \"%s\"", i, label, want);
        CHECK(!strcmp(g_did, does), "row %d, \"%s\", does \"%s\"", i, label, g_did);
        if (i < rows && k_rows[i].value)
            CHECK(!strcmp(value, k_rows[i].value), "row %d, \"%s\", shows \"%s\"", i, label, value);
        CHECK(chevron == (i == rows - 1), "row %d: arrow", i);
    }

    if (failures) {
        printf("classic_settings_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("classic_settings_test: OK (%d rows)\n", rows);
    return 0;
}
