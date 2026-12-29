/* mf_trial_test.c - the trial start of NW-A55 as a frontend sees it.
 *
 * Part of `make trial-test`: the real SDK against the real daemon code over
 * the in-process bridge.  /run is a throwaway folder and the confirmation a
 * stand-in, so nothing here starts a process. */
#define _GNU_SOURCE
#include "daemon/core/player.h"
#include "daemon/core/trial.h"
#include "daemon/rpc/rpc_internal.h"
#include "daemon/storage/ums_policy.h"
#include "musicos_frontend/mf.h"
#include "platform/inproc/inproc_bridge.h"
#include "shared/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char dir[200];
static RpcServer *srv;
static MusicosInprocBridge *bridge;
static int ext_events, op_results;
static MfOpState last_op;

static const char *path(const char *name) {
    static char p[300];
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    return p;
}

static void put(const char *name, const char *text) {
    FILE *f = fopen(path(name), "w");
    if (!f) { perror(name); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void on_event(void *ctx, const MfEvent *ev) {
    (void)ctx;
    if (ev->kind == MF_EV_EXT_STATUS && ev->u.ext.domain == MF_EXT_TRIAL) ext_events++;
    if (ev->kind == MF_EV_OP_RESULT) { op_results++; last_op = ev->u.op_result.state; }
}

static int job;     /* 1: running */
static int job_start(void) { job = 1; return 0; }
static int job_running(void) { return job; }
static const TrialRunner runner = { job_start, job_running };

/* What the daemon's main loop does. */
static void pump(MfClient *mf, int rounds) {
    for (int i = 0; i < rounds; i++) {
        if (trial_tick(core_now_ms(), 1)) rpc_trial_emit_changed(srv);
        musicos_inproc_bridge_pump(bridge);
        mf_tick(mf);
    }
}

#if MUSICOS_FEATURE_TRIAL
/* The answer to any storage command, here a refused one, is a fresh look. */
static int look_at_storage(MfClient *mf, bool in_menu) {
    MfOpId op = 0;
    if (mf_cmd_storage_ums(mf, false, &op) != MF_OK) return 0;
    for (int i = 0; i < 300 && mf_view(mf)->storage.ums_in_menu != in_menu; i++) {
        pump(mf, 1);
        usleep(10000);
    }
    return mf_view(mf)->storage.ums_in_menu == in_menu;
}
#endif

int main(void) {
    snprintf(dir, sizeof(dir), "/tmp/mf-trial-test.XXXXXX");
    if (!mkdtemp(dir)) return 2;
    put("trial-boot.left", "222\n");
    trial_setup(dir, NULL, &runner);
    trial_tick(core_now_ms(), 1);

    static PlayerCore core;
    memset(&core, 0, sizeof(core));
    MfTransport tp;
    memset(&tp, 0, sizeof(tp));
    bridge = musicos_inproc_bridge_open(&core, &srv, &tp);
    CHECK(bridge != NULL);
    if (!bridge) return 1;
    MfConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.client_name = "mf-trial-test";
    cfg.role = MF_ROLE_PRIMARY;
    cfg.transport = tp;
    cfg.on_event = on_event;
    MfErrorInfo err;
    MfClient *mf = mf_open(&cfg, &err);
    CHECK(mf != NULL);
    if (!mf) { printf("mf_open: %s\n", err.message); return 1; }
    const MfTrialView *t = &mf_view(mf)->trial;
    CHECK(mf_sync_state(mf) == MF_SYNC_ONLINE);     /* also where there is none */

#if MUSICOS_FEATURE_TRIAL
    /* Known with the first committed view: no moment without the screen. */
    CHECK(t->present && t->active && t->left == 222);
    CHECK(t->timer_ok && !t->ending && !t->saving && !t->failed && t->hold == 0);

    ext_events = 0;
    put("trial-boot.left", "221\n");
    pump(mf, 3);
    CHECK(t->left == 221 && ext_events >= 1);

    /* Fields that are missing: not confirmed, no time, no working counter. */
    rpc_server_emit(srv, "trial.changed", "{}");
    musicos_inproc_bridge_pump(bridge);
    mf_tick(mf);
    CHECK(t->present && t->active && t->left == -1 && !t->timer_ok);
    put("trial-boot.left", "220\n");
    pump(mf, 3);
    CHECK(t->left == 220 && t->timer_ok);

    /* The system runs from the internal storage, and then no longer. */
    const MfStorageView *st = &mf_view(mf)->storage;
    CHECK(st->present && !st->ums_in_menu);
    storage_ums_policy_setup(path("none"), NULL);
    CHECK(look_at_storage(mf, true));
    storage_ums_policy_setup(NULL, NULL);
    CHECK(look_at_storage(mf, false));

    /* Nothing shown: refused, and the caller hears about it. */
    MfOpId op = 0;
    op_results = 0;
    CHECK(mf_cmd_trial_confirm(mf, &op) == MF_OK && op != 0);
    pump(mf, 5);
    CHECK(op_results == 1 && last_op == MF_OP_REJECTED && !job && t->active);

    CHECK(mf_trial_shown(mf, true) == MF_OK);       /* put away again */
    CHECK(mf_trial_shown(mf, false) == MF_OK);
    CHECK(mf_cmd_trial_confirm(mf, &op) == MF_OK);
    pump(mf, 5);
    CHECK(last_op == MF_OP_REJECTED && !job);

    op_results = 0;
    CHECK(mf_trial_shown(mf, true) == MF_OK);
    pump(mf, 5);
    CHECK(op_results == 0);                         /* frames are no operation */
    CHECK(mf_cmd_trial_confirm(mf, &op) == MF_OK);
    pump(mf, 5);
    CHECK(op_results == 1 && last_op == MF_OP_APPLIED && job);
    CHECK(t->active && t->saving && !t->failed);

    job = 0;                                        /* ends without the file */
    pump(mf, 5);
    CHECK(t->active && !t->saving && t->failed);

    CHECK(mf_trial_shown(mf, true) == MF_OK);
    CHECK(mf_cmd_trial_confirm(mf, &op) == MF_OK);
    pump(mf, 5);
    CHECK(t->saving && !t->failed);
    put("trial-boot.ok", "ok\n");
    job = 0;
    pump(mf, 5);
    CHECK(t->present && !t->active && !t->saving && !t->failed);
#else
    CHECK(!t->present && !t->active);
    pump(mf, 5);
    CHECK(!t->present && !t->active && ext_events == 0);
    (void)last_op;
#endif
    CHECK(mf_trial_shown(NULL, true) != MF_OK);

    mf_close(mf);
    musicos_inproc_bridge_close(bridge);
    unlink(path("trial-boot.left"));
    unlink(path("trial-boot.ok"));
    CHECK(rmdir(dir) == 0);
    printf("mf_trial_test: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
