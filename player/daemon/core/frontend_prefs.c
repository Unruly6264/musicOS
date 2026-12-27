// SPDX-License-Identifier: GPL-3.0-or-later
/* daemon/core/frontend_prefs.c - see daemon/core/frontend_prefs.h (RFC-0002). */
#define _GNU_SOURCE
#include "daemon/core/frontend_prefs.h"

#include "shared/fsutil.h"
#include "shared/log.h"
#include "shared/pathcfg.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    FP_BOOL = 0,
    FP_INT = 1,
    FP_ENUM = 2,
    FP_STRING = 3
} FpType;

typedef struct {
    FpType type;
    int bval;
    int ival;
    char sval[FRONTEND_PREFS_STR_LEN];
} FpVal;

typedef struct {
    char key[FRONTEND_PREFS_KEY_LEN];
    char title[FRONTEND_PREFS_TITLE_LEN];
    char group[FRONTEND_PREFS_TITLE_LEN];
    FpType type;
    FpVal def;
    int min_val;
    int max_val;
    int enum_count;
    char enum_vals[FRONTEND_PREFS_MAX_ENUM][FRONTEND_PREFS_TITLE_LEN];
    char enum_labels[FRONTEND_PREFS_MAX_ENUM][FRONTEND_PREFS_TITLE_LEN];
    FpVal cur;
} FpItem;

typedef struct {
    int used;
    char ns[FRONTEND_PREFS_NS_LEN];
    char title[FRONTEND_PREFS_TITLE_LEN];
    int count;
    FpItem items[FRONTEND_PREFS_MAX_KEYS];
} FpNamespace;

typedef struct {
    char key[FRONTEND_PREFS_KEY_LEN];
    FpVal val;
} FpKv;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static FpNamespace g_ns[FRONTEND_PREFS_MAX_NS];

static int fail_err(const char **code, const char **msg,
                    const char *c, const char *m) {
    if (code) *code = c;
    if (msg) *msg = m;
    return -1;
}

int frontend_prefs_ns_valid(const char *ns) {
    if (!ns || !ns[0]) return 0;
    size_t n = strlen(ns);
    if (n >= FRONTEND_PREFS_NS_LEN) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)ns[i];
        int ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                 (i > 0 && (ch == '_' || ch == '-'));
        if (!ok) return 0;
    }
    return 1;
}

int frontend_prefs_key_valid(const char *key) {
    if (!key || !key[0]) return 0;
    size_t n = strlen(key);
    if (n >= FRONTEND_PREFS_KEY_LEN) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)key[i];
        int ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                 (ch >= '0' && ch <= '9') ||
                 (i > 0 && (ch == '_' || ch == '-' || ch == '.'));
        if (!ok) return 0;
    }
    return 1;
}

static void prefs_dir(char *out, size_t cap) {
    snprintf(out, cap, "%s/frontends", music_config_dir());
}

static void prefs_path(const char *ns, char *out, size_t cap) {
    snprintf(out, cap, "%s/frontends/%s.json", music_config_dir(), ns);
}

static const char *type_name(FpType t) {
    switch (t) {
    case FP_BOOL: return "bool";
    case FP_INT: return "int";
    case FP_ENUM: return "enum";
    case FP_STRING: return "string";
    }
    return "string";
}

static int parse_type(const char *s, FpType *out) {
    if (!s) return -1;
    if (!strcmp(s, "bool")) { *out = FP_BOOL; return 0; }
    if (!strcmp(s, "int")) { *out = FP_INT; return 0; }
    if (!strcmp(s, "enum")) { *out = FP_ENUM; return 0; }
    if (!strcmp(s, "string")) { *out = FP_STRING; return 0; }
    return -1;
}

static int json_is_int(const JsonVal *v, int *out) {
    if (!v || v->type != JSON_NUM) return 0;
    if (v->num < (double)INT_MIN || v->num > (double)INT_MAX) return 0;
    long long ll = (long long)v->num;
    if ((double)ll != v->num) return 0;
    *out = (int)ll;
    return 1;
}

static int parse_scalar_any(const JsonVal *v, FpVal *out) {
    if (!v || !out) return -1;
    memset(out, 0, sizeof(*out));
    if (v->type == JSON_BOOL) {
        out->type = FP_BOOL;
        out->bval = v->bval ? 1 : 0;
        return 0;
    }
    if (v->type == JSON_NUM) {
        int iv = 0;
        if (!json_is_int(v, &iv)) return -1;
        out->type = FP_INT;
        out->ival = iv;
        return 0;
    }
    if (v->type == JSON_STR) {
        out->type = FP_STRING;
        if (!json_str_to(v, out->sval, sizeof(out->sval))) return -1;
        return 0;
    }
    return -1;
}

static int parse_val_for_item(const FpItem *it, const JsonVal *v, FpVal *out) {
    if (!it || !v || !out) return -1;
    memset(out, 0, sizeof(*out));
    out->type = it->type;
    if (it->type == FP_BOOL) {
        if (v->type == JSON_BOOL) { out->bval = v->bval ? 1 : 0; return 0; }
        int iv = 0;
        if (json_is_int(v, &iv) && (iv == 0 || iv == 1)) {
            out->bval = iv;
            return 0;
        }
        return -1;
    }
    if (it->type == FP_INT) {
        int iv = 0;
        if (!json_is_int(v, &iv)) return -1;
        if (iv < it->min_val || iv > it->max_val) return -1;
        out->ival = iv;
        return 0;
    }
    if (it->type == FP_ENUM) {
        if (!json_str_to(v, out->sval, sizeof(out->sval))) return -1;
        for (int i = 0; i < it->enum_count; i++) {
            if (!strcmp(it->enum_vals[i], out->sval)) return 0;
        }
        return -1;
    }
    if (!json_str_to(v, out->sval, sizeof(out->sval))) return -1;
    return 0;
}

static void write_fp_val(JsonWriter *w, const char *key, const FpVal *v) {
    switch (v->type) {
    case FP_BOOL: json_bool(w, key, v->bval); break;
    case FP_INT: json_int(w, key, v->ival); break;
    case FP_ENUM:
    case FP_STRING: json_str(w, key, v->sval); break;
    }
}

static int extract_key(const JsonVal *c, char out[FRONTEND_PREFS_KEY_LEN]) {
    if (!c || !c->key || c->key_len == 0 || c->key_len >= FRONTEND_PREFS_KEY_LEN)
        return 0;
    memcpy(out, c->key, c->key_len);
    out[c->key_len] = 0;
    return frontend_prefs_key_valid(out);
}

static int load_disk_kvs(const char *ns, FpKv *kvs, int max_kvs) {
    char path[384];
    prefs_path(ns, path, sizeof(path));
    char *buf = (char *)malloc(FRONTEND_PREFS_MAX_BYTES + 1);
    if (!buf) return 0;
    int len = fsutil_read_text(path, buf, FRONTEND_PREFS_MAX_BYTES + 1);
    if (len <= 0) { free(buf); return 0; }

    JsonVal *arena = (JsonVal *)calloc(512, sizeof(JsonVal));
    if (!arena) { free(buf); return 0; }
    JsonVal *root = json_parse(buf, (size_t)len, arena, 512);
    int n = 0;
    if (!root || root->type != JSON_OBJ) {
        LOG_I("frontend_prefs", "ignoring corrupt prefs file %s\n", path);
    } else {
        for (const JsonVal *c = root->child; c && n < max_kvs; c = c->next) {
            char k[FRONTEND_PREFS_KEY_LEN];
            FpVal v;
            if (!extract_key(c, k) || parse_scalar_any(c, &v) != 0) continue;
            snprintf(kvs[n].key, sizeof(kvs[n].key), "%s", k);
            kvs[n++].val = v;
        }
    }
    free(arena);
    free(buf);
    return n;
}

static int save_disk_kvs(const char *ns, const FpKv *kvs, int count,
                         const char **code, const char **msg) {
    char *buf = (char *)malloc(FRONTEND_PREFS_MAX_BYTES);
    if (!buf) return fail_err(code, msg, "INTERNAL", "out of memory");
    JsonWriter w;
    json_init(&w, buf, FRONTEND_PREFS_MAX_BYTES - 1);
    json_obj_open(&w, NULL);
    for (int i = 0; i < count; i++) write_fp_val(&w, kvs[i].key, &kvs[i].val);
    json_obj_close(&w);
    const char *doc = json_done(&w);
    if (!doc) {
        free(buf);
        return fail_err(code, msg, "TOO_LARGE", "preferences exceed 16 KiB limit");
    }
    size_t len = strlen(doc);
    buf[len++] = '\n';
    char dir[384], path[384];
    prefs_dir(dir, sizeof(dir));
    prefs_path(ns, path, sizeof(path));
    if (fsutil_mkdir_p(dir) != 0 || fsutil_write_atomic(path, buf, len) != 0) {
        free(buf);
        return fail_err(code, msg, "IO_ERROR", "cannot persist frontend prefs");
    }
    free(buf);
    return 0;
}

static FpNamespace *find_ns_locked(const char *ns) {
    for (int i = 0; i < FRONTEND_PREFS_MAX_NS; i++) {
        if (g_ns[i].used && !strcmp(g_ns[i].ns, ns)) return &g_ns[i];
    }
    return NULL;
}

static FpItem *find_item(FpNamespace *slot, const char *key) {
    for (int i = 0; i < slot->count; i++) {
        if (!strcmp(slot->items[i].key, key)) return &slot->items[i];
    }
    return NULL;
}

static void write_ns_object(JsonWriter *w, const char *key,
                            const FpNamespace *slot) {
    json_obj_open(w, key);
    json_str(w, "namespace", slot->ns);
    json_str(w, "title", slot->title);
    json_bool(w, "registered", 1);
    json_arr_open(w, "settings");
    for (int i = 0; i < slot->count; i++) {
        const FpItem *it = &slot->items[i];
        json_obj_open(w, NULL);
        json_str(w, "key", it->key);
        json_str(w, "title", it->title);
        if (it->group[0]) json_str(w, "group", it->group);
        json_str(w, "type", type_name(it->type));
        write_fp_val(w, "default", &it->def);
        if (it->type == FP_INT) {
            json_int(w, "min", it->min_val);
            json_int(w, "max", it->max_val);
        } else if (it->type == FP_ENUM) {
            json_arr_open(w, "values");
            for (int j = 0; j < it->enum_count; j++)
                json_str(w, NULL, it->enum_vals[j]);
            json_arr_close(w);
            json_arr_open(w, "labels");
            for (int j = 0; j < it->enum_count; j++)
                json_str(w, NULL, it->enum_labels[j]);
            json_arr_close(w);
        }
        write_fp_val(w, "value", &it->cur);
        json_obj_close(w);
    }
    json_arr_close(w);
    json_obj_open(w, "values");
    for (int i = 0; i < slot->count; i++)
        write_fp_val(w, slot->items[i].key, &slot->items[i].cur);
    json_obj_close(w);
    json_obj_close(w);
}

static int parse_schema_item(const JsonVal *obj, FpItem *it,
                             const char **code, const char **msg) {
    if (!obj || obj->type != JSON_OBJ)
        return fail_err(code, msg, "BAD_PARAMS", "setting descriptor must be object");
    memset(it, 0, sizeof(*it));
    if (!json_str_to(json_get(obj, "key"), it->key, sizeof(it->key)) ||
        !frontend_prefs_key_valid(it->key))
        return fail_err(code, msg, "BAD_PARAMS", "invalid setting key");
    if (!json_str_to(json_get(obj, "title"), it->title, sizeof(it->title)) ||
        !it->title[0]) {
        size_t kl = strlen(it->key);
        if (kl >= sizeof(it->title)) kl = sizeof(it->title) - 1;
        memcpy(it->title, it->key, kl);
        it->title[kl] = 0;
    }
    (void)json_str_to(json_get(obj, "group"), it->group, sizeof(it->group));
    char tstr[16] = "";
    if (!json_str_to(json_get(obj, "type"), tstr, sizeof(tstr)) ||
        parse_type(tstr, &it->type) != 0)
        return fail_err(code, msg, "BAD_PARAMS", "invalid setting type");
    if (it->type == FP_INT) {
        if (!json_is_int(json_get(obj, "min"), &it->min_val) ||
            !json_is_int(json_get(obj, "max"), &it->max_val) ||
            it->min_val > it->max_val)
            return fail_err(code, msg, "BAD_PARAMS", "invalid int min/max");
    } else if (it->type == FP_ENUM) {
        const JsonVal *vals = json_get(obj, "values");
        const JsonVal *lbls = json_get(obj, "labels");
        if (!vals || vals->type != JSON_ARR || !vals->child)
            return fail_err(code, msg, "BAD_PARAMS", "enum requires values array");
        const JsonVal *lv = (lbls && lbls->type == JSON_ARR) ? lbls->child : NULL;
        for (const JsonVal *ev = vals->child; ev; ev = ev->next) {
            if (it->enum_count >= FRONTEND_PREFS_MAX_ENUM)
                return fail_err(code, msg, "BAD_PARAMS", "too many enum values");
            char *dst_v = it->enum_vals[it->enum_count];
            char *dst_l = it->enum_labels[it->enum_count];
            if (!json_str_to(ev, dst_v, sizeof(it->enum_vals[0])) || !dst_v[0])
                return fail_err(code, msg, "BAD_PARAMS", "enum values must be strings");
            if (!lv || !json_str_to(lv, dst_l, sizeof(it->enum_labels[0])) || !dst_l[0]) {
                size_t vl = strlen(dst_v);
                if (vl >= sizeof(it->enum_labels[0])) vl = sizeof(it->enum_labels[0]) - 1;
                memcpy(dst_l, dst_v, vl);
                dst_l[vl] = 0;
            }
            if (lv) lv = lv->next;
            it->enum_count++;
        }
    }
    const JsonVal *defv = json_get(obj, "default");
    if (!defv || parse_val_for_item(it, defv, &it->def) != 0)
        return fail_err(code, msg, "BAD_PARAMS", "invalid default value");
    it->cur = it->def;
    return 0;
}

static void overlay_disk_on_slot(FpNamespace *slot) {
    FpKv *kvs = (FpKv *)calloc(FRONTEND_PREFS_MAX_KEYS, sizeof(FpKv));
    if (!kvs) return;
    int n = load_disk_kvs(slot->ns, kvs, FRONTEND_PREFS_MAX_KEYS);
    for (int i = 0; i < n; i++) {
        FpItem *it = find_item(slot, kvs[i].key);
        if (!it) continue;
        const FpVal *dv = &kvs[i].val;
        if (it->type == FP_BOOL && dv->type == FP_BOOL) {
            it->cur.bval = dv->bval;
        } else if (it->type == FP_INT && dv->type == FP_INT &&
                   dv->ival >= it->min_val && dv->ival <= it->max_val) {
            it->cur.ival = dv->ival;
        } else if (it->type == FP_ENUM && dv->type == FP_STRING) {
            for (int j = 0; j < it->enum_count; j++) {
                if (!strcmp(it->enum_vals[j], dv->sval)) {
                    snprintf(it->cur.sval, sizeof(it->cur.sval), "%s", dv->sval);
                    break;
                }
            }
        } else if (it->type == FP_STRING && dv->type == FP_STRING) {
            snprintf(it->cur.sval, sizeof(it->cur.sval), "%s", dv->sval);
        }
    }
    free(kvs);
}

int frontend_prefs_register(const JsonVal *params, JsonWriter *out,
                            const char **err_code, const char **err_msg) {
    char ns[FRONTEND_PREFS_NS_LEN] = "";
    if (!params || !json_str_to(json_get(params, "namespace"), ns, sizeof(ns)) ||
        !frontend_prefs_ns_valid(ns))
        return fail_err(err_code, err_msg, "BAD_PARAMS", "invalid namespace");
    const JsonVal *arr = json_get(params, "settings");
    if (!arr || arr->type != JSON_ARR)
        return fail_err(err_code, err_msg, "BAD_PARAMS", "settings array is required");
    FpNamespace *tmp = (FpNamespace *)calloc(1, sizeof(FpNamespace));
    if (!tmp) return fail_err(err_code, err_msg, "INTERNAL", "out of memory");
    tmp->used = 1;
    snprintf(tmp->ns, sizeof(tmp->ns), "%s", ns);
    if (!json_str_to(json_get(params, "title"), tmp->title, sizeof(tmp->title)) ||
        !tmp->title[0])
        snprintf(tmp->title, sizeof(tmp->title), "%s", ns);
    for (const JsonVal *el = arr->child; el; el = el->next) {
        if (tmp->count >= FRONTEND_PREFS_MAX_KEYS) {
            free(tmp); return fail_err(err_code, err_msg, "BAD_PARAMS", "too many settings");
        }
        FpItem *it = &tmp->items[tmp->count];
        if (parse_schema_item(el, it, err_code, err_msg) != 0) { free(tmp); return -1; }
        if (find_item(tmp, it->key)) {
            free(tmp); return fail_err(err_code, err_msg, "BAD_PARAMS", "duplicate setting key");
        }
        tmp->count++;
    }

    pthread_mutex_lock(&g_mu);
    FpNamespace *slot = find_ns_locked(ns);
    if (!slot) {
        for (int i = 0; i < FRONTEND_PREFS_MAX_NS; i++)
            if (!g_ns[i].used) { slot = &g_ns[i]; break; }
    }
    if (!slot) {
        pthread_mutex_unlock(&g_mu);
        free(tmp);
        return fail_err(err_code, err_msg, "OVERLOAD", "too many registered frontends");
    }
    overlay_disk_on_slot(tmp);
    *slot = *tmp;
    write_ns_object(out, NULL, slot);
    pthread_mutex_unlock(&g_mu);
    free(tmp);
    return 0;
}

int frontend_prefs_get(const char *ns, JsonWriter *out,
                       const char **err_code, const char **err_msg) {
    pthread_mutex_lock(&g_mu);
    if (!ns || !ns[0]) {
        json_obj_open(out, NULL);
        json_arr_open(out, "frontends");
        for (int i = 0; i < FRONTEND_PREFS_MAX_NS; i++)
            if (g_ns[i].used) write_ns_object(out, NULL, &g_ns[i]);
        json_arr_close(out);
        json_obj_close(out);
        pthread_mutex_unlock(&g_mu);
        return 0;
    }
    if (!frontend_prefs_ns_valid(ns)) {
        pthread_mutex_unlock(&g_mu);
        return fail_err(err_code, err_msg, "BAD_PARAMS", "invalid namespace");
    }
    FpNamespace *slot = find_ns_locked(ns);
    if (slot) {
        write_ns_object(out, NULL, slot);
        pthread_mutex_unlock(&g_mu);
        return 0;
    }
    FpKv *kvs = (FpKv *)calloc(FRONTEND_PREFS_MAX_KEYS, sizeof(FpKv));
    int n = kvs ? load_disk_kvs(ns, kvs, FRONTEND_PREFS_MAX_KEYS) : 0;
    pthread_mutex_unlock(&g_mu);

    json_obj_open(out, NULL);
    json_str(out, "namespace", ns);
    json_str(out, "title", ns);
    json_bool(out, "registered", 0);
    json_arr_open(out, "settings");
    json_arr_close(out);
    json_obj_open(out, "values");
    for (int i = 0; i < n; i++) write_fp_val(out, kvs[i].key, &kvs[i].val);
    json_obj_close(out);
    json_obj_close(out);
    free(kvs);
    return 0;
}

static void write_values_reply(JsonWriter *w, const char *ns,
                               const FpKv *kvs, int n) {
    json_obj_open(w, NULL);
    json_str(w, "namespace", ns);
    json_obj_open(w, "values");
    for (int i = 0; i < n; i++) write_fp_val(w, kvs[i].key, &kvs[i].val);
    json_obj_close(w);
    json_obj_close(w);
}

static int apply_registered_locked(const char *ns, FpNamespace *slot,
                                   const JsonVal *vals, FpKv *kvs, int *count,
                                   const char **code, const char **msg) {
    FpNamespace *next = (FpNamespace *)malloc(sizeof(FpNamespace));
    if (!next) return fail_err(code, msg, "INTERNAL", "out of memory");
    *next = *slot;
    for (const JsonVal *c = vals->child; c; c = c->next) {
        char k[FRONTEND_PREFS_KEY_LEN];
        if (!extract_key(c, k)) { free(next); return fail_err(code, msg, "BAD_PARAMS", "invalid key"); }
        FpItem *it = find_item(next, k);
        if (!it) { free(next); return fail_err(code, msg, "BAD_PARAMS", "unknown setting key"); }
        FpVal nv;
        if (parse_val_for_item(it, c, &nv) != 0) {
            free(next); return fail_err(code, msg, "BAD_PARAMS", "value out of range");
        }
        it->cur = nv;
    }
    for (int i = 0; i < next->count; i++) {
        snprintf(kvs[i].key, sizeof(kvs[i].key), "%s", next->items[i].key);
        kvs[i].val = next->items[i].cur;
    }
    *count = next->count;
    if (save_disk_kvs(ns, kvs, *count, code, msg) != 0) { free(next); return -1; }
    *slot = *next;
    free(next);
    return 0;
}

static int apply_unregistered_locked(const char *ns, const JsonVal *vals,
                                     FpKv *kvs, int *count,
                                     const char **code, const char **msg) {
    int n = load_disk_kvs(ns, kvs, FRONTEND_PREFS_MAX_KEYS);
    for (const JsonVal *c = vals->child; c; c = c->next) {
        char k[FRONTEND_PREFS_KEY_LEN];
        FpVal nv;
        if (!extract_key(c, k)) return fail_err(code, msg, "BAD_PARAMS", "invalid key");
        if (parse_scalar_any(c, &nv) != 0)
            return fail_err(code, msg, "BAD_PARAMS", "scalar value required");
        int idx = -1;
        for (int i = 0; i < n; i++) if (!strcmp(kvs[i].key, k)) { idx = i; break; }
        if (idx < 0) {
            if (n >= FRONTEND_PREFS_MAX_KEYS) return fail_err(code, msg, "OVERLOAD", "too many keys");
            idx = n++;
            snprintf(kvs[idx].key, sizeof(kvs[idx].key), "%s", k);
        }
        kvs[idx].val = nv;
    }
    *count = n;
    return save_disk_kvs(ns, kvs, n, code, msg);
}

int frontend_prefs_set(const JsonVal *params, JsonWriter *out,
                       char *event_out, size_t event_cap,
                       const char **err_code, const char **err_msg) {
    char ns[FRONTEND_PREFS_NS_LEN] = "";
    if (!params || !json_str_to(json_get(params, "namespace"), ns, sizeof(ns)) ||
        !frontend_prefs_ns_valid(ns))
        return fail_err(err_code, err_msg, "BAD_PARAMS", "invalid namespace");
    const JsonVal *vals = json_get(params, "values");
    if (!vals || vals->type != JSON_OBJ)
        return fail_err(err_code, err_msg, "BAD_PARAMS", "values object is required");
    FpKv *kvs = (FpKv *)calloc(FRONTEND_PREFS_MAX_KEYS, sizeof(FpKv));
    if (!kvs) return fail_err(err_code, err_msg, "INTERNAL", "out of memory");
    int count = 0;

    pthread_mutex_lock(&g_mu);
    FpNamespace *slot = find_ns_locked(ns);
    int rc = slot ? apply_registered_locked(ns, slot, vals, kvs, &count, err_code, err_msg)
                  : apply_unregistered_locked(ns, vals, kvs, &count, err_code, err_msg);
    pthread_mutex_unlock(&g_mu);
    if (rc != 0) { free(kvs); return -1; }

    write_values_reply(out, ns, kvs, count);
    if (event_out && event_cap > 0) {
        JsonWriter ew;
        json_init(&ew, event_out, event_cap);
        write_values_reply(&ew, ns, kvs, count);
        if (!json_done(&ew)) event_out[0] = 0;
    }
    free(kvs);
    return 0;
}

void frontend_prefs_reset(void) {
    pthread_mutex_lock(&g_mu);
    memset(g_ns, 0, sizeof(g_ns));
    pthread_mutex_unlock(&g_mu);
}
