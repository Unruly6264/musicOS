// SPDX-License-Identifier: GPL-3.0-or-later
/* daemon/rpc/rpc_frontend_prefs.c - RPC handlers for RFC-0002 custom settings. */
#define _GNU_SOURCE
#include "daemon/core/frontend_prefs.h"
#include "daemon/rpc/rpc_internal.h"

#include <stdlib.h>

static int rpc_m_frontend_settings_register(RpcServer *srv, RpcClient *c,
                                            const JsonVal *params,
                                            JsonWriter *out, const char **code,
                                            const char **msg) {
    (void)srv;
    if (c && c->role != RPC_ROLE_PRIMARY && c->role != RPC_ROLE_CONTROLLER) {
        if (code) *code = "ROLE_TAKEN";
        if (msg) *msg = "primary or controller role required";
        return -1;
    }
    return frontend_prefs_register(params, out, code, msg);
}

static int rpc_m_frontend_prefs_get(RpcServer *srv, RpcClient *c,
                                    const JsonVal *params, JsonWriter *out,
                                    const char **code, const char **msg) {
    (void)srv; (void)c;
    char ns[FRONTEND_PREFS_NS_LEN] = "";
    const JsonVal *nsv = params ? json_get(params, "namespace") : NULL;
    if (nsv) {
        if (!json_str_to(nsv, ns, sizeof(ns))) {
            if (code) *code = "BAD_PARAMS";
            if (msg) *msg = "namespace must be a string";
            return -1;
        }
    }
    return frontend_prefs_get(nsv ? ns : NULL, out, code, msg);
}

static int rpc_m_frontend_prefs_set(RpcServer *srv, RpcClient *c,
                                    const JsonVal *params, JsonWriter *out,
                                    const char **code, const char **msg) {
    (void)c;
    char *ev = (char *)malloc(FRONTEND_PREFS_MAX_BYTES);
    if (!ev) {
        if (code) *code = "INTERNAL";
        if (msg) *msg = "out of memory";
        return -1;
    }
    ev[0] = 0;
    int rc = frontend_prefs_set(params, out, ev, FRONTEND_PREFS_MAX_BYTES,
                                code, msg);
    if (rc == 0 && srv && ev[0])
        rpc_server_emit(srv, "frontend.prefs_changed", ev);
    free(ev);
    return rc;
}

const RpcMethod rpc_frontend_prefs_methods[] = {
    { "frontend.settings_register", rpc_m_frontend_settings_register },
    { "frontend.prefs_get", rpc_m_frontend_prefs_get },
    { "frontend.prefs_set", rpc_m_frontend_prefs_set },
    { NULL, NULL }
};
