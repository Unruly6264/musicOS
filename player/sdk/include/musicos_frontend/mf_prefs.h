/* SPDX-License-Identifier: MIT */
/* mf_prefs.h - namespaced frontend custom settings & schema (RFC-0002).
 *
 * Pure ISO C99 public header: frontends register declarative setting schemas
 * and read/write typed scalar preferences without touching JsonVal or disk.
 */
#ifndef MUSICOS_FRONTEND_MF_PREFS_H
#define MUSICOS_FRONTEND_MF_PREFS_H

#include <stdbool.h>
#include <stdint.h>

#include "musicos_frontend/mf_types.h"

#define MF_PREFS_MAX_NS    32
#define MF_PREFS_MAX_KEY   48
#define MF_PREFS_MAX_STR  128
#define MF_PREFS_MAX_ENUM   8
#define MF_PREFS_MAX_ITEMS 32

typedef enum MfPrefType {
    MF_PREF_BOOL = 0,
    MF_PREF_INT = 1,
    MF_PREF_ENUM = 2,
    MF_PREF_STRING = 3
} MfPrefType;

typedef struct MfPrefValue {
    MfPrefType type;
    bool bval;
    int32_t ival;
    char sval[MF_PREFS_MAX_STR];
} MfPrefValue;

typedef struct MfPrefItemDesc {
    const char *key;
    const char *title;
    const char *group;              /* optional */
    MfPrefType type;
    bool def_bool;                  /* MF_PREF_BOOL */
    int32_t def_int;                /* MF_PREF_INT */
    int32_t min;                    /* MF_PREF_INT */
    int32_t max;                    /* MF_PREF_INT */
    const char *def_str;            /* MF_PREF_ENUM / MF_PREF_STRING */
    const char *const *enum_values; /* MF_PREF_ENUM */
    const char *const *enum_labels; /* optional (defaults to enum_values) */
    int32_t enum_count;
} MfPrefItemDesc;

typedef struct MfPrefEntry {
    char key[MF_PREFS_MAX_KEY];
    MfPrefValue val;
} MfPrefEntry;

typedef struct MfPrefSnapshot {
    char ns[MF_PREFS_MAX_NS];
    int32_t count;
    MfPrefEntry entries[MF_PREFS_MAX_ITEMS];
} MfPrefSnapshot;

/* Register declarative schema for `ns` and fetch persisted values.
 * Delivers MF_EV_FRONTEND_PREFS once the daemon replies. */
MfError mf_cmd_frontend_settings_register(MfClient *mf, const char *ns,
                                          const char *title,
                                          const MfPrefItemDesc *items,
                                          int count, MfOpId *op_out);

/* Read persisted values for `ns` (delivers MF_EV_FRONTEND_PREFS on reply). */
MfError mf_frontend_prefs_get(MfClient *mf, const char *ns);

/* Merge and persist `entries[0..count-1]` for `ns`. */
MfError mf_cmd_frontend_prefs_set(MfClient *mf, const char *ns,
                                  const MfPrefEntry *entries, int count,
                                  MfOpId *op_out);

/* Borrowed pointer to the last received snapshot (NULL before first reply). */
const MfPrefSnapshot *mf_frontend_prefs_view(const MfClient *mf);

/* Typed lookup helpers against a snapshot (safe when snap is NULL). */
bool mf_pref_get_bool(const MfPrefSnapshot *snap, const char *key, bool def);
int32_t mf_pref_get_int(const MfPrefSnapshot *snap, const char *key,
                        int32_t def);
const char *mf_pref_get_str(const MfPrefSnapshot *snap, const char *key,
                            const char *def);

#endif /* MUSICOS_FRONTEND_MF_PREFS_H */
