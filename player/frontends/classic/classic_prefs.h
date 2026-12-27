// SPDX-License-Identifier: GPL-3.0-or-later
/* frontends/classic/classic_prefs.h - Classic UI custom settings (RFC-0002). */
#ifndef CLASSIC_PREFS_H
#define CLASSIC_PREFS_H

#include "classic_app.h"

#include <stdint.h>

/* Register the `"classic"` declarative schema with musicosd and fetch
 * persisted preferences. Safe to call after connect or reconnect. */
void classic_prefs_register(ClassicApp *app);

/* Apply the latest MF_EV_FRONTEND_PREFS snapshot for `"classic"` live. */
void classic_prefs_on_update(ClassicApp *app);

/* Localized label for the active clicker route preset. */
const char *classic_prefs_clicker_label(const ClassicApp *app);

/* Cycle clicker mode (Off -> Headphones -> Wired + BT -> All -> Off), persist
 * in `"classic"` prefs, and synchronize daemon sound.ui_sfx* routes. */
void classic_prefs_cycle_clicker(ClassicApp *app, uint32_t now_ms);

/* Toggle Silver/Black casing theme and persist in `"classic"` prefs. */
void classic_prefs_toggle_theme(ClassicApp *app, uint32_t now_ms);

#endif /* CLASSIC_PREFS_H */
