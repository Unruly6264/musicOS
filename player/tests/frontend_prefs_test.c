// SPDX-License-Identifier: GPL-3.0-or-later
/* tests/frontend_prefs_test.c - unit & SDK/RPC tests for RFC-0002 custom prefs. */
#define _GNU_SOURCE
#include "daemon/core/frontend_prefs.h"
#include "daemon/core/player.h"
#include "daemon/core/settings.h"
#include "daemon/library/library.h"
#include "daemon/rpc/rpc.h"
#include "musicos_frontend/mf.h"
#include "platform/inproc/inproc_bridge.h"
#include "shared/pathcfg.h"
#include "shared/wire/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_fails;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_fails++; \
    } \
} while (0)

static void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void test_validation_and_persistence(void) {
    /* 1. Namespace & key validation */
    CHECK(frontend_prefs_ns_valid("classic") == 1);
    CHECK(frontend_prefs_ns_valid("my_ui-2") == 1);
    CHECK(frontend_prefs_ns_valid("") == 0);
    CHECK(frontend_prefs_ns_valid("../etc") == 0);
    CHECK(frontend_prefs_ns_valid("foo/bar") == 0);
    CHECK(frontend_prefs_ns_valid("Classic") == 0);
    CHECK(frontend_prefs_ns_valid("-bad") == 0);
    CHECK(frontend_prefs_ns_valid("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == 0); /* 32 >= cap */

    CHECK(frontend_prefs_key_valid("theme") == 1);
    CHECK(frontend_prefs_key_valid("clicker.mode_1") == 1);
    CHECK(frontend_prefs_key_valid("") == 0);
    CHECK(frontend_prefs_key_valid(".hidden") == 0);
    CHECK(frontend_prefs_key_valid("bad key") == 0);

    frontend_prefs_reset();

    /* 2. Register schema & check defaults */
    static JsonVal arena[256];
    char outbuf[4096], evbuf[2048];
    JsonWriter w;
    const char *code = NULL, *msg = NULL;

    const char *reg_json =
        "{\"namespace\":\"classic\",\"title\":\"Classic UI\",\"settings\":["
        "{\"key\":\"theme\",\"title\":\"Appearance\",\"type\":\"enum\","
        "\"default\":\"silver\",\"values\":[\"silver\",\"black\"],"
        "\"labels\":[\"Silver\",\"Black\"]},"
        "{\"key\":\"haptic\",\"title\":\"Haptic\",\"type\":\"bool\",\"default\":false},"
        "{\"key\":\"speed\",\"title\":\"Scroll Speed\",\"type\":\"int\","
        "\"min\":1,\"max\":5,\"default\":3},"
        "{\"key\":\"note\",\"title\":\"Note\",\"type\":\"string\",\"default\":\"hi\"}"
        "]}";
    JsonVal *reg = json_parse(reg_json, strlen(reg_json), arena, 256);
    CHECK(reg != NULL);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_register(reg, &w, &code, &msg) == 0);
    const char *doc = json_done(&w);
    CHECK(doc != NULL && strstr(doc, "\"theme\":\"silver\"") != NULL);

    /* Reject bad enum default */
    const char *bad_reg =
        "{\"namespace\":\"badns\",\"settings\":[{\"key\":\"k\",\"type\":\"enum\","
        "\"default\":\"gold\",\"values\":[\"silver\",\"black\"]}]}";
    JsonVal *breg = json_parse(bad_reg, strlen(bad_reg), arena, 256);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_register(breg, &w, &code, &msg) != 0);
    CHECK(code && strcmp(code, "BAD_PARAMS") == 0);

    /* 3. Set valid values, verify rejection of invalid values */
    const char *set_ok =
        "{\"namespace\":\"classic\",\"values\":{\"theme\":\"black\","
        "\"haptic\":true,\"speed\":5,\"note\":\"hello\"}}";
    JsonVal *sok = json_parse(set_ok, strlen(set_ok), arena, 256);
    json_init(&w, outbuf, sizeof(outbuf));
    evbuf[0] = 0;
    CHECK(frontend_prefs_set(sok, &w, evbuf, sizeof(evbuf), &code, &msg) == 0);
    CHECK(strstr(evbuf, "\"theme\":\"black\"") != NULL);
    CHECK(strstr(evbuf, "\"speed\":5") != NULL);

    const char *set_bad_range =
        "{\"namespace\":\"classic\",\"values\":{\"speed\":99}}";
    JsonVal *sbr = json_parse(set_bad_range, strlen(set_bad_range), arena, 256);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_set(sbr, &w, NULL, 0, &code, &msg) != 0);
    CHECK(code && strcmp(code, "BAD_PARAMS") == 0);

    const char *set_bad_key =
        "{\"namespace\":\"classic\",\"values\":{\"unknown_key\":1}}";
    JsonVal *sbk = json_parse(set_bad_key, strlen(set_bad_key), arena, 256);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_set(sbk, &w, NULL, 0, &code, &msg) != 0);

    /* 4. List all registered frontends */
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_get(NULL, &w, &code, &msg) == 0);
    doc = json_done(&w);
    CHECK(doc && strstr(doc, "\"frontends\":[") != NULL &&
          strstr(doc, "\"namespace\":\"classic\"") != NULL);

    /* 5. Simulated daemon restart: reset memory, re-register, persisted values survive! */
    frontend_prefs_reset();
    reg = json_parse(reg_json, strlen(reg_json), arena, 256);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_register(reg, &w, &code, &msg) == 0);
    doc = json_done(&w);
    CHECK(doc && strstr(doc, "\"theme\":\"black\"") != NULL &&
          strstr(doc, "\"haptic\":true") != NULL &&
          strstr(doc, "\"speed\":5") != NULL &&
          strstr(doc, "\"note\":\"hello\"") != NULL);

    /* 6. Unregistered namespace KV fallback */
    const char *unreg_set =
        "{\"namespace\":\"custom_kv\",\"values\":{\"accent\":\"amber\",\"cols\":3}}";
    JsonVal *us = json_parse(unreg_set, strlen(unreg_set), arena, 256);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_set(us, &w, NULL, 0, &code, &msg) == 0);
    json_init(&w, outbuf, sizeof(outbuf));
    CHECK(frontend_prefs_get("custom_kv", &w, &code, &msg) == 0);
    doc = json_done(&w);
    CHECK(doc && strstr(doc, "\"registered\":false") != NULL &&
          strstr(doc, "\"accent\":\"amber\"") != NULL);
}

typedef struct {
    int prefs_events;
    char last_ns[32];
} TestCtx;

static void on_ev(void *user, const MfEvent *ev) {
    TestCtx *ctx = (TestCtx *)user;
    if (ev->kind == MF_EV_FRONTEND_PREFS) {
        ctx->prefs_events++;
        snprintf(ctx->last_ns, sizeof(ctx->last_ns), "%s",
                 ev->u.frontend_prefs.ns);
    }
}

static MfOpState wait_op(MfClient *mf, MfOpId op, int max_ms) {
    for (int t = 0; t < max_ms; t += 10) {
        (void)mf_tick(mf);
        MfOpState st = mf_op_state(mf, op);
        if (st != MF_OP_PENDING && st != MF_OP_UNKNOWN) return st;
        sleep_ms(10);
    }
    return mf_op_state(mf, op);
}

static void test_sdk_roundtrip(void) {
    frontend_prefs_reset();
    PlayerCore core;
    player_core_init(&core);
    core_settings_register_defaults(&core);
    library_init(music_db_path());

    TestCtx ctx;
    memset(&ctx, 0, sizeof(ctx));

    RpcServer *srv = NULL;
    MfConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.client_name = "frontend-prefs-test";
    cfg.role = MF_ROLE_PRIMARY;
    cfg.on_event = on_ev;
    cfg.user_ctx = &ctx;

    MusicosInprocBridge *bridge =
        musicos_inproc_bridge_open(&core, &srv, &cfg.transport);
    CHECK(bridge != NULL && srv != NULL);
    if (!bridge) return;

    MfErrorInfo err;
    MfClient *mf = mf_open(&cfg, &err);
    CHECK(mf != NULL);
    if (!mf) {
        musicos_inproc_bridge_close(bridge);
        return;
    }

    for (int t = 0; t < 2000 && mf_sync_state(mf) != MF_SYNC_ONLINE; t += 10) {
        (void)mf_tick(mf);
        sleep_ms(10);
    }
    CHECK(mf_sync_state(mf) == MF_SYNC_ONLINE);

    /* Verify RFC-0001 per-route SFX settings exist in core schema. */
    const MfSettingsSchema *sc = mf_settings_schema(mf);
    int found_wired = 0, found_bt = 0, found_ap = 0;
    for (int i = 0; sc && i < sc->count; i++) {
        if (!strcmp(sc->items[i].key, "sound.ui_sfx_wired")) found_wired = 1;
        if (!strcmp(sc->items[i].key, "sound.ui_sfx_bt")) found_bt = 1;
        if (!strcmp(sc->items[i].key, "sound.ui_sfx_airplay")) found_ap = 1;
    }
    CHECK(found_wired && found_bt && found_ap);

    /* Register `"classic"` schema via MIT SDK. */
    static const char *const k_themes[] = { "silver", "black" };
    static const char *const k_clickers[] = { "off", "wired", "wired_bt", "all" };
    MfPrefItemDesc items[3];
    memset(items, 0, sizeof(items));
    items[0].key = "theme";
    items[0].title = "Appearance";
    items[0].type = MF_PREF_ENUM;
    items[0].def_str = "silver";
    items[0].enum_values = k_themes;
    items[0].enum_count = 2;

    items[1].key = "clicker";
    items[1].title = "Clicker";
    items[1].type = MF_PREF_ENUM;
    items[1].def_str = "off";
    items[1].enum_values = k_clickers;
    items[1].enum_count = 4;

    items[2].key = "haptic";
    items[2].title = "Haptic";
    items[2].type = MF_PREF_BOOL;
    items[2].def_bool = false;

    MfOpId op = 0;
    CHECK(mf_cmd_frontend_settings_register(mf, "classic", "Classic UI",
                                            items, 3, &op) == MF_OK);
    CHECK(wait_op(mf, op, 1000) == MF_OP_APPLIED);
    CHECK(ctx.prefs_events >= 1 && strcmp(ctx.last_ns, "classic") == 0);

    /* Persisted `"theme":"black"` from test_validation_and_persistence() loaded! */
    const MfPrefSnapshot *snap = mf_frontend_prefs_view(mf);
    CHECK(snap != NULL);
    CHECK(strcmp(mf_pref_get_str(snap, "theme", ""), "black") == 0);
    CHECK(strcmp(mf_pref_get_str(snap, "clicker", ""), "off") == 0);
    CHECK(mf_pref_get_bool(snap, "haptic", false) == true);

    /* Update `"clicker"` to `"wired_bt"` and verify reply + live event. */
    int before_ev = ctx.prefs_events;
    MfPrefEntry e;
    memset(&e, 0, sizeof(e));
    snprintf(e.key, sizeof(e.key), "clicker");
    e.val.type = MF_PREF_ENUM;
    snprintf(e.val.sval, sizeof(e.val.sval), "wired_bt");
    op = 0;
    CHECK(mf_cmd_frontend_prefs_set(mf, "classic", &e, 1, &op) == MF_OK);
    CHECK(wait_op(mf, op, 1000) == MF_OP_APPLIED);
    for (int i = 0; i < 10; i++) (void)mf_tick(mf);
    CHECK(ctx.prefs_events > before_ev);
    snap = mf_frontend_prefs_view(mf);
    CHECK(strcmp(mf_pref_get_str(snap, "clicker", ""), "wired_bt") == 0);

    /* Reject invalid enum value cleanly through SDK op state. */
    snprintf(e.val.sval, sizeof(e.val.sval), "invalid_mode");
    op = 0;
    CHECK(mf_cmd_frontend_prefs_set(mf, "classic", &e, 1, &op) == MF_OK);
    CHECK(wait_op(mf, op, 1000) == MF_OP_REJECTED);

    /* Explicit read via mf_frontend_prefs_get(). */
    before_ev = ctx.prefs_events;
    CHECK(mf_frontend_prefs_get(mf, "classic") == MF_OK);
    for (int t = 0; t < 500 && ctx.prefs_events == before_ev; t += 10) {
        (void)mf_tick(mf);
        sleep_ms(10);
    }
    CHECK(ctx.prefs_events > before_ev);

    mf_close(mf);
    musicos_inproc_bridge_close(bridge);
    library_shutdown();
}

int main(void) {
    char tmpdir[] = "/tmp/musicos-fprefs-XXXXXX";
    if (!mkdtemp(tmpdir)) {
        perror("mkdtemp");
        return 1;
    }
    setenv("XDG_DATA_HOME", tmpdir, 1);

    test_validation_and_persistence();
    test_sdk_roundtrip();

    /* Clean up temporary directory */
    char p[512];
    snprintf(p, sizeof(p), "%s/musicos/frontends/classic.json", tmpdir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/musicos/frontends/custom_kv.json", tmpdir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/musicos/frontends", tmpdir);
    rmdir(p);
    snprintf(p, sizeof(p), "%s/musicos/library.db", tmpdir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/musicos/library.db-wal", tmpdir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/musicos/library.db-shm", tmpdir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/musicos", tmpdir);
    rmdir(p);
    rmdir(tmpdir);

    if (g_fails == 0) {
        printf("frontend_prefs_test: OK\n");
        return 0;
    }
    fprintf(stderr, "frontend_prefs_test: FAILED (%d)\n", g_fails);
    return 1;
}
