/* layout_data.c - the made-up library, queue and player state of layout-test.
 * The SDK replica is filled, so ui_library.c and mf_library.c stay real. */
#include "layout_data.h"

#include "frontends/lvgl/app/app_runtime.h"
#include "frontends/lvgl/app/shell_ui_events.h"
#include "frontends/lvgl/ui/ui_library.h"
#include "shared/fsutil.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

MfClient layout_client;

static MfLibReplica lib;
static MfTrackInfo tracks[UI_LIB_MAX_TRACKS];
static MfArtistInfo artists[MF_MAX_ARTISTS];
static LayoutSize size_now = LAYOUT_TWENTY_TWO;
static uint32_t generation;
static int bound;

#define PUT(field, ...) snprintf(field, sizeof(field), __VA_ARGS__)

int layout_data_count(void) {
    return size_now == LAYOUT_ONE ? 1 : size_now == LAYOUT_TWENTY_TWO ? 22 : 9999;
}

const char *layout_data_make_dirs(void) {
    static char dir[600];
    char cwd[512], db[640];
    if (!getcwd(cwd, sizeof(cwd))) return NULL;
    snprintf(dir, sizeof(dir), "%s/../.tmp/layout-dirs", cwd);
    if (fsutil_mkdir_p(dir) != 0) return NULL;
    snprintf(db, sizeof(db), "%s/library.db", dir);
    setenv("MUSICOS_DB_PATH", db, 1);
    /* Never opened: layout_pages.c answers for these two trees. */
    setenv("MUSICOS_MUSIC_ROOT", "/contents/Music", 1);
    setenv("MUSICOS_MUSIC_SD_ROOT", "/contents_ext/MUSIC", 1);
    return dir;
}

/* Every third name carries Chinese characters too. */
static void fill_track(MfTrackInfo *t, int i) {
    int cjk = i % 3 == 2;
    /* Half of the rows share the first album and artist: long detail pages. */
    int group = i % 2 ? 0 : i / 2;
    int who = group % MF_MAX_ARTISTS;
    memset(t, 0, sizeof(*t));
    t->id = i + 1;
    PUT(t->uid, "uid-%06d", i);
    PUT(t->title, cjk ? "Zażółć gęślą jaźń 中文超长标题测试 Symphony No. 9 in D minor (Live) %04d"
                      : "Zażółć gęślą jaźń – najdłuższy utwór świata, wersja koncertowa %04d",
        i + 1);
    PUT(t->artist, who % 3 == 2
                       ? "Zażółć gęślą jaźń 中央乐团 & Berliner Philharmoniker Chor und Solisten %03d"
                       : "Zażółć gęślą jaźń – Orkiestra Symfoniczna i Chór Filharmonii %03d",
        who + 1);
    PUT(t->album, group % 3 == 2
                      ? "Zażółć gęślą jaźń 经典唱片合集 Deutsche Grammophon Edition Vol. %04d"
                      : "Zażółć gęślą jaźń – Dzieła wszystkie, płyta jubileuszowa %04d",
        group + 1);
    PUT(t->album_artist, "%s", t->artist);
    PUT(t->path, "%s/Zażółć gęślą jaźń – bardzo długi folder z płytami %02d/"
                 "Zażółć gęślą jaźń – nagranie archiwalne z radia %04d.flac",
        i % 4 < 2 ? "/contents/Music" : "/contents_ext/MUSIC", i % 7 + 1, i + 1);
    PUT(t->codec, "FLAC");
    PUT(t->format, "FLAC");
    t->track_no = i % 99 + 1;
    if (i == 0) t->track_no = 99;
    t->disc_no = 9;
    t->duration_ms = 5999000;                          /* 99:59 */
    t->file_size = 9216000LL / 8 * 5999;               /* 9216 kbps */
    t->sample_rate = 192000;
    t->channels = 2;
    t->bit_depth = 24;
    t->artist_count = 1;
    PUT(t->artists[0], "%s", t->artist);
}

static void fill_library(void) {
    int n = layout_data_count();
    if (n > UI_LIB_MAX_TRACKS) n = UI_LIB_MAX_TRACKS;
    for (int i = 0; i < n; i++) fill_track(&tracks[i], i);

    int na = layout_data_count() < MF_MAX_ARTISTS ? layout_data_count() : MF_MAX_ARTISTS;
    memset(artists, 0, sizeof(artists));
    for (int i = 0; i < na; i++) {
        /* The names fill_track() gives, so that a detail page is not empty. */
        PUT(artists[i].name, i % 3 == 2
                                 ? "Zażółć gęślą jaźń 中央乐团 & Berliner Philharmoniker Chor und Solisten %03d"
                                 : "Zażółć gęślą jaźń – Orkiestra Symfoniczna i Chór Filharmonii %03d",
            i + 1);
        artists[i].track_count = layout_data_count();
    }

    memset(&lib, 0, sizeof(lib));
    lib.valid = true;
    lib.total = lib.visible = n;
    lib.capacity = UI_LIB_MAX_TRACKS;
    lib.count = n;
    lib.tracks = tracks;
    lib.artists = artists;
    lib.artist_count = lib.artist_cap = na;

    lib.ignored_count = layout_data_count() < 8 ? layout_data_count() : 8;
    for (int i = 0; i < lib.ignored_count; i++)
        PUT(lib.ignored[i], "/contents/Music/Zażółć gęślą jaźń – pominięte nagrania "
                            "z dyktafonu i audiobooki %02d", i + 1);

    lib.playlist_count = layout_data_count() < MF_MAX_PLAYLISTS
                             ? layout_data_count() : MF_MAX_PLAYLISTS;
    for (int i = 0; i < lib.playlist_count; i++) {
        MfPlaylistInfo *p = &lib.playlists[i];
        p->id = i + 1;
        PUT(p->name, "Zażółć gęślą jaźń – ulubione na bardzo długą podróż pociągiem %02d", i + 1);
        PUT(p->path, "/contents/Music/%s.m3u", p->name);
        p->track_count = layout_data_count();
    }
}

static void fill_queue(MfClient *c) {
    int n = lib.count;
    for (int i = 0; i < n; i++) c->queue_order[i] = c->playlist_ids[i] = i;
    c->queue_order_count = c->playlist_id_count = n;
    /* The ids of the first playlist are "already fetched". */
    PUT(c->playlist_path, "%s", lib.playlists[0].path);
    c->playlist_ready = true;
}

static void fill_view(MfClient *c) {
    MfView *v = &c->view;
    const MfTrackInfo *t = &tracks[0];
    memset(v, 0, sizeof(*v));
    v->sync_state = MF_SYNC_ONLINE;
    v->commit.library_generation = generation;

    v->playback.song = 0;
    PUT(v->playback.title, "%s", t->title);
    PUT(v->playback.artist, "%s", t->artist);
    PUT(v->playback.album, "%s", t->album);
    PUT(v->playback.path, "%s", t->path);
    v->playback.mode = (MfPlayMode)2;
    v->playback.playing = true;
    v->playback.duration_ms = t->duration_ms;
    v->playback.position_ms = t->duration_ms - 1000;

    v->queue.count = lib.count;
    v->queue.pos = 0;
    v->queue.custom = 1;
    v->queue.generation = generation;
    v->queue.epoch = generation;
    PUT(v->queue.label, "%s", lib.playlists[0].name);

    v->volume.value = 120;
    v->volume.loudness = true;

    v->power.present = true;
    PUT(v->power.state, "active");
    v->power.backlight = 100;
    v->power.battery_capacity = 100;
    v->power.battery_mv = 4350;
    v->power.charging = true;
    v->power.screen_on = true;

    v->library.tracks = v->library.visible = lib.count;
    v->library.scan_done = v->library.scan_total = layout_data_count();

    v->route.present = true;
    v->route.headphone = true;
    PUT(v->route.pcm, "default");

    v->storage.present = v->storage.sd_present = v->storage.sd_mounted = true;
    v->storage.auto_mount = 1;
    v->storage.usb_present = v->storage.ums_supported = true;
    v->storage.ums_in_menu = true;
    v->storage.total_bytes = 128000000000LL;
    v->storage.used_bytes = 127900000000LL;
    v->storage.internal_total_bytes = 11800000000LL;
    v->storage.internal_used_bytes = 11700000000LL;

    v->region.present = true;
    PUT(v->region.timezone, "America/Los_Angeles");
    PUT(v->region.locale, "pl_PL");
    v->region.clock_24h = v->region.ntp_auto = true;
    v->region.ntp_last_ok = 1830297599;                 /* 2027-12-31 */
}

static void refill(void) {
    generation++;
    fill_library();
    layout_client.lib = &lib;
    layout_client.sync = MF_SYNC_ONLINE;
    fill_view(&layout_client);
    fill_queue(&layout_client);
}

void layout_data_set(LayoutSize size) {
    size_now = size;
    refill();
    if (bound) player_ui_sync_view(&g_ui);
}

void layout_data_bind(MfClient *client) {
    if (client != &layout_client) {
        printf("FAIL layout_data_bind wants layout_client\n");
        exit(1);
    }
    refill();
    g_mf = g_ui.mf = client;
    g_ui_ready = 1;
    ui_runtime_bind(client);
    ui_lib_bind(client);
    bound = 1;
    layout_hooks_bind();
    player_ui_sync_view(&g_ui);
}
