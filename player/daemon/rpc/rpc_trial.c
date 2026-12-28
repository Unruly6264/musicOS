/* daemon/rpc/rpc_trial.c - trial start of NW-A55 (core/trial.h) over RPC.
 *
 * Only for the player's own screen: `webd` is not on the allowlist for any of
 * these, and the frontend has to report the frames of its trial screen. */
#define _GNU_SOURCE
#include "daemon/core/trial.h"
#include "daemon/rpc/rpc_internal.h"
#include "shared/platform.h"

#include <string.h>

#if MUSICOS_FEATURE_TRIAL

static int fail(const char **code, const char **msg, const char *c, const char *m) {
    *code = c;
    *msg = m;
    return -1;
}

static int m_trial_get(RpcServer *srv, RpcClient *c, const JsonVal *params,
                       JsonWriter *out, const char **code, const char **msg) {
    (void)srv; (void)c; (void)params; (void)code; (void)msg;
    trial_write_json(out, NULL);
    return 0;
}

static int m_trial_shown(RpcServer *srv, RpcClient *c, const JsonVal *params,
                         JsonWriter *out, const char **code, const char **msg) {
    (void)srv;
    const JsonVal *on = params ? json_get(params, "on") : NULL;
    if (c->role == RPC_ROLE_OBSERVER)
        return fail(code, msg, "ROLE_TAKEN", "observer role is read-only");
    if (!on || on->type != JSON_BOOL)
        return fail(code, msg, "BAD_PARAMS", "on must be a boolean");
    trial_shown(on->bval, core_now_ms());
    json_obj_open(out, NULL);
    json_obj_close(out);
    return 0;
}

static int m_trial_confirm(RpcServer *srv, RpcClient *c, const JsonVal *params,
                           JsonWriter *out, const char **code, const char **msg) {
    (void)c; (void)params;
    TrialResult r = trial_confirm(core_now_ms());
    if (r == TRIAL_NOT_SHOWN)
        return fail(code, msg, "BUSY", "the trial screen is not visible");
    if (r == TRIAL_TOO_LATE)
        return fail(code, msg, "BUSY", "too late, the restart has begun");
    rpc_trial_emit_changed(srv);
    if (r == TRIAL_NO_SCRIPT)
        return fail(code, msg, "IO_ERROR", "cannot start the boot script");
    trial_write_json(out, NULL);
    return 0;
}

const RpcMethod rpc_trial_methods[] = {
    { "trial.get", m_trial_get },
    { "trial.shown", m_trial_shown },
    { "trial.confirm", m_trial_confirm },
    { NULL, NULL }
};

#else

const RpcMethod rpc_trial_methods[] = { { NULL, NULL } };

#endif

void rpc_trial_emit_changed(RpcServer *srv) {
    char doc[256];
    JsonWriter w;
    json_init(&w, doc, sizeof(doc));
    trial_write_json(&w, NULL);
    if (srv && json_done(&w)) rpc_server_emit(srv, "trial.changed", doc);
}
