// SPDX-License-Identifier: GPL-3.0-or-later
/* daemon/core/frontend_prefs.h - namespaced frontend custom settings (RFC-0002).
 *
 * Persists per-frontend scalar preferences atomically under
 * `<music_config_dir()>/frontends/<namespace>.json` and maintains optional
 * in-memory declarative schemas registered by active frontends so remote
 * controllers (musicos-webd / Web UI / musicos-ctl) can render & edit them.
 */
#ifndef PLAYER_CORE_FRONTEND_PREFS_H
#define PLAYER_CORE_FRONTEND_PREFS_H

#include "shared/wire/json.h"

#include <stddef.h>

#define FRONTEND_PREFS_MAX_NS       8
#define FRONTEND_PREFS_MAX_KEYS    32
#define FRONTEND_PREFS_MAX_ENUM     8
#define FRONTEND_PREFS_MAX_BYTES 16384
#define FRONTEND_PREFS_NS_LEN      32
#define FRONTEND_PREFS_KEY_LEN     48
#define FRONTEND_PREFS_TITLE_LEN   64
#define FRONTEND_PREFS_STR_LEN    128

/* Validate namespace `^[a-z0-9][a-z0-9_-]{0,31}$` (1 when valid). */
int frontend_prefs_ns_valid(const char *ns);

/* Validate key `^[a-zA-Z0-9][a-zA-Z0-9._-]{0,47}$` (1 when valid). */
int frontend_prefs_key_valid(const char *key);

/* Register/update declarative schema for `ns`, overlay persisted values from
 * disk, and write `{namespace, title, registered, settings, values}` to `out`.
 * Returns 0 on success, -1 on error (sets *err_code / *err_msg). */
int frontend_prefs_register(const JsonVal *params, JsonWriter *out,
                            const char **err_code, const char **err_msg);

/* Read one namespace (when `ns` is non-NULL and non-empty) or list all
 * currently registered namespaces (`{"frontends":[...]}`). */
int frontend_prefs_get(const char *ns, JsonWriter *out,
                       const char **err_code, const char **err_msg);

/* Merge and persist `values` for `ns`, writing `{"namespace", "values"}` into
 * `out` and (when `event_out` is non-NULL) the same JSON payload for the
 * `frontend.prefs_changed` broadcast event. */
int frontend_prefs_set(const JsonVal *params, JsonWriter *out,
                       char *event_out, size_t event_cap,
                       const char **err_code, const char **err_msg);

/* Clear all in-memory registered schemas (for unit tests / clean shutdown). */
void frontend_prefs_reset(void);

#endif /* PLAYER_CORE_FRONTEND_PREFS_H */
