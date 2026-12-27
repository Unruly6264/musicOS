/* SPDX-License-Identifier: MIT */
/* sdk/src/mf_prefs.c - namespaced frontend custom settings (RFC-0002). */
#include "mf_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MF_PREFS_BUF_CAP 16384

static const char *pref_type_str(MfPrefType t) {
    switch (t) {
    case MF_PREF_BOOL: return "bool";
    case MF_PREF_INT: return "int";
    case MF_PREF_ENUM: return "enum";
    case MF_PREF_STRING: return "string";
    }
    return "string";
}

static void write_pref_val(JsonWriter *w, const char *key,
                           const MfPrefValue *v) {
    switch (v->type) {
    case MF_PREF_BOOL: json_bool(w, key, v->bval ? 1 : 0); break;
    case MF_PREF_INT: json_int(w, key, v->ival); break;
    case MF_PREF_ENUM:
    case MF_PREF_STRING: json_str(w, key, v->sval); break;
    }
}

static void parse_values_obj(MfClient *mf, const char *ns,
                             const JsonVal *vals, uint32_t seq) {
    if (!mf || !ns || !ns[0] || !vals || vals->type != JSON_OBJ) return;
    if (!mf->prefs) {
        mf->prefs = (MfPrefSnapshot *)calloc(1, sizeof(MfPrefSnapshot));
        if (!mf->prefs) return;
    }
    MfPrefSnapshot *snap = mf->prefs;
    memset(snap, 0, sizeof(*snap));
    snprintf(snap->ns, sizeof(snap->ns), "%s", ns);

    for (const JsonVal *c = vals->child; c && snap->count < MF_PREFS_MAX_ITEMS;
         c = c->next) {
        if (!c->key || c->key_len == 0 || c->key_len >= MF_PREFS_MAX_KEY)
            continue;
        MfPrefEntry *e = &snap->entries[snap->count];
        memcpy(e->key, c->key, c->key_len);
        e->key[c->key_len] = 0;
        if (c->type == JSON_BOOL) {
            e->val.type = MF_PREF_BOOL;
            e->val.bval = c->bval != 0;
        } else if (c->type == JSON_NUM) {
            e->val.type = MF_PREF_INT;
            e->val.ival = (int32_t)c->num;
        } else if (c->type == JSON_STR) {
            e->val.type = MF_PREF_STRING;
            if (!mf__json_str(c, e->val.sval, sizeof(e->val.sval))) continue;
        } else {
            continue;
        }
        snap->count++;
    }

    MfEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = MF_EV_FRONTEND_PREFS;
    ev.seq = seq;
    snprintf(ev.u.frontend_prefs.ns, sizeof(ev.u.frontend_prefs.ns), "%s", ns);
    mf__emit(mf, &ev);
}

void mf__handle_prefs_response(MfClient *mf, MfOpId op, const JsonVal *root,
                               const JsonVal *errv) {
    MfOpSlot *slot = op ? mf__op_find(mf, op) : NULL;
    if (errv) {
        char cname[32] = "INTERNAL";
        char msg[MF_MAX_MESSAGE] = "";
        const JsonVal *e = json_get(root, "error");
        mf__json_str(json_get(e, "code"), cname, sizeof(cname));
        mf__json_str(json_get(e, "message"), msg, sizeof(msg));
        MfError code = mf_error_from_code(cname);
        if (slot) {
            MfOpState st = code == MF_ERR_STALE ? MF_OP_STALE : MF_OP_REJECTED;
            mf__op_set(mf, slot, st, code, cname, msg);
        }
        mf__seterr(mf, code, msg);
        if (code == MF_ERR_STALE && slot)
            mf__enter_resync(mf, MF_SYNC_REASON_STALE,
                             "daemon rejected a stale commit point");
        return;
    }
    if (slot) mf__op_set(mf, slot, MF_OP_APPLIED, MF_OK, NULL, NULL);
    const JsonVal *res = json_get(root, "result");
    if (!res || res->type != JSON_OBJ) return;
    char ns[MF_PREFS_MAX_NS] = "";
    if (!mf__json_str(json_get(res, "namespace"), ns, sizeof(ns)) || !ns[0])
        return;
    parse_values_obj(mf, ns, json_get(res, "values"), (uint32_t)mf->view.seq);
}

void mf__apply_prefs_event(MfClient *mf, uint32_t seq, const JsonVal *data) {
    if (!mf || !data || data->type != JSON_OBJ) return;
    char ns[MF_PREFS_MAX_NS] = "";
    if (!mf__json_str(json_get(data, "namespace"), ns, sizeof(ns)) || !ns[0])
        return;
    if (mf->prefs && mf->prefs->ns[0] && strcmp(mf->prefs->ns, ns) != 0)
        return;
    parse_values_obj(mf, ns, json_get(data, "values"), seq);
}

void mf__prefs_free(MfClient *mf) {
    if (!mf) return;
    free(mf->prefs);
    mf->prefs = NULL;
}

MfError mf_cmd_frontend_settings_register(MfClient *mf, const char *ns,
                                          const char *title,
                                          const MfPrefItemDesc *items,
                                          int count, MfOpId *op_out) {
    if (op_out) *op_out = 0;
    if (!mf || !ns || !ns[0] || count < 0 || count > MF_PREFS_MAX_ITEMS ||
        (count > 0 && !items))
        return MF_ERR_INVALID_ARG;

    char *buf = (char *)malloc(MF_PREFS_BUF_CAP);
    if (!buf) return MF_ERR_NOMEM;
    JsonWriter w;
    json_init(&w, buf, MF_PREFS_BUF_CAP);
    json_obj_open(&w, NULL);
    json_str(&w, "namespace", ns);
    if (title && title[0]) json_str(&w, "title", title);
    json_arr_open(&w, "settings");
    for (int i = 0; i < count; i++) {
        const MfPrefItemDesc *it = &items[i];
        if (!it->key || !it->key[0]) { free(buf); return MF_ERR_INVALID_ARG; }
        json_obj_open(&w, NULL);
        json_str(&w, "key", it->key);
        json_str(&w, "title", (it->title && it->title[0]) ? it->title : it->key);
        if (it->group && it->group[0]) json_str(&w, "group", it->group);
        json_str(&w, "type", pref_type_str(it->type));
        if (it->type == MF_PREF_BOOL) {
            json_bool(&w, "default", it->def_bool ? 1 : 0);
        } else if (it->type == MF_PREF_INT) {
            json_int(&w, "min", it->min);
            json_int(&w, "max", it->max);
            json_int(&w, "default", it->def_int);
        } else if (it->type == MF_PREF_ENUM) {
            if (!it->enum_values || it->enum_count <= 0 ||
                it->enum_count > MF_PREFS_MAX_ENUM || !it->def_str) {
                free(buf);
                return MF_ERR_INVALID_ARG;
            }
            json_arr_open(&w, "values");
            for (int j = 0; j < it->enum_count; j++)
                json_str(&w, NULL, it->enum_values[j] ? it->enum_values[j] : "");
            json_arr_close(&w);
            if (it->enum_labels) {
                json_arr_open(&w, "labels");
                for (int j = 0; j < it->enum_count; j++)
                    json_str(&w, NULL,
                             it->enum_labels[j] ? it->enum_labels[j] : "");
                json_arr_close(&w);
            }
            json_str(&w, "default", it->def_str);
        } else {
            json_str(&w, "default", it->def_str ? it->def_str : "");
        }
        json_obj_close(&w);
    }
    json_arr_close(&w);
    json_obj_close(&w);

    const char *doc = json_done(&w);
    if (!doc) { free(buf); return MF_ERR_OVERLOAD; }
    MfError rc = mf__command_kind(mf, MF_REQ_FRONTEND_PREFS,
                                  "frontend.settings_register", doc,
                                  strlen(doc), op_out);
    free(buf);
    return rc;
}

MfError mf_frontend_prefs_get(MfClient *mf, const char *ns) {
    if (!mf || !ns || !ns[0]) return MF_ERR_INVALID_ARG;
    if (!mf->tp_open) return MF_ERR_NOT_CONNECTED;
    char body[128];
    JsonWriter w;
    json_init(&w, body, sizeof(body));
    json_obj_open(&w, NULL);
    json_str(&w, "namespace", ns);
    json_obj_close(&w);
    const char *doc = json_done(&w);
    if (!doc) return MF_ERR_PROTOCOL;
    return mf__enqueue_read_kind(mf, MF_REQ_FRONTEND_PREFS, 0,
                                 "frontend.prefs_get", doc);
}

MfError mf_cmd_frontend_prefs_set(MfClient *mf, const char *ns,
                                  const MfPrefEntry *entries, int count,
                                  MfOpId *op_out) {
    if (op_out) *op_out = 0;
    if (!mf || !ns || !ns[0] || count <= 0 || count > MF_PREFS_MAX_ITEMS ||
        !entries)
        return MF_ERR_INVALID_ARG;

    char *buf = (char *)malloc(MF_PREFS_BUF_CAP);
    if (!buf) return MF_ERR_NOMEM;
    JsonWriter w;
    json_init(&w, buf, MF_PREFS_BUF_CAP);
    json_obj_open(&w, NULL);
    json_str(&w, "namespace", ns);
    json_obj_open(&w, "values");
    for (int i = 0; i < count; i++) {
        if (!entries[i].key[0]) { free(buf); return MF_ERR_INVALID_ARG; }
        write_pref_val(&w, entries[i].key, &entries[i].val);
    }
    json_obj_close(&w);
    json_obj_close(&w);

    const char *doc = json_done(&w);
    if (!doc) { free(buf); return MF_ERR_OVERLOAD; }
    MfError rc = mf__command_kind(mf, MF_REQ_FRONTEND_PREFS,
                                  "frontend.prefs_set", doc,
                                  strlen(doc), op_out);
    free(buf);
    return rc;
}

const MfPrefSnapshot *mf_frontend_prefs_view(const MfClient *mf) {
    return mf ? mf->prefs : NULL;
}

static const MfPrefEntry *find_entry(const MfPrefSnapshot *snap,
                                     const char *key) {
    if (!snap || !key || !key[0]) return NULL;
    for (int i = 0; i < snap->count; i++) {
        if (!strcmp(snap->entries[i].key, key)) return &snap->entries[i];
    }
    return NULL;
}

bool mf_pref_get_bool(const MfPrefSnapshot *snap, const char *key, bool def) {
    const MfPrefEntry *e = find_entry(snap, key);
    if (!e) return def;
    if (e->val.type == MF_PREF_BOOL) return e->val.bval;
    if (e->val.type == MF_PREF_INT) return e->val.ival != 0;
    return def;
}

int32_t mf_pref_get_int(const MfPrefSnapshot *snap, const char *key,
                        int32_t def) {
    const MfPrefEntry *e = find_entry(snap, key);
    if (!e || e->val.type != MF_PREF_INT) return def;
    return e->val.ival;
}

const char *mf_pref_get_str(const MfPrefSnapshot *snap, const char *key,
                            const char *def) {
    const MfPrefEntry *e = find_entry(snap, key);
    if (!e || (e->val.type != MF_PREF_STRING && e->val.type != MF_PREF_ENUM))
        return def;
    return e->val.sval;
}
