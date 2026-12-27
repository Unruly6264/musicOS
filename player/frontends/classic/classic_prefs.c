// SPDX-License-Identifier: GPL-3.0-or-later
/* frontends/classic/classic_prefs.c - see classic_prefs.h (RFC-0002). */
#include "classic_prefs.h"

#include "classic_i18n.h"
#include "classic_nav.h"

#include <stdio.h>
#include <string.h>

#define CLASSIC_PREFS_NS "classic"

/* Same switch as shared/platform.h, which this frontend must not include;
 * player/Makefile passes 0 for DEVICE=a55. */
#ifndef MUSICOS_FEATURE_WIRELESS
#define MUSICOS_FEATURE_WIRELESS 1
#endif

static const char *const k_theme_vals[] = { "silver", "black" };
static const char *const k_theme_labels[] = { "Silver", "Black" };

static const char *const k_clicker_vals[] = {
    "off", "wired", "wired_bt", "all"
};
static const char *const k_clicker_labels[] = {
    "Off", "Headphones", "Headphones + BT", "All"
};

static const char *clicker_mode_str(ClassicClickerMode mode) {
    switch (mode) {
    case CLASSIC_CLICKER_WIRED:    return "wired";
    case CLASSIC_CLICKER_WIRED_BT: return "wired_bt";
    case CLASSIC_CLICKER_ALL:      return "all";
    default:                       return "off";
    }
}

static ClassicClickerMode parse_clicker_mode(const char *s) {
    if (!s) return CLASSIC_CLICKER_OFF;
    if (!strcmp(s, "wired"))    return CLASSIC_CLICKER_WIRED;
    if (!strcmp(s, "wired_bt")) return CLASSIC_CLICKER_WIRED_BT;
    if (!strcmp(s, "all"))      return CLASSIC_CLICKER_ALL;
    return CLASSIC_CLICKER_OFF;
}

static void sync_setting_if_diff(MfClient *mf, const char *key, int want) {
    int cur = classic_nav_setting_bool(mf, key) ? 1 : 0;
    if (cur == want) return;
    MfOpId op = 0;
    (void)mf_cmd_settings_set(mf, key, want, &op);
}

static void sync_daemon_sfx(ClassicApp *app, ClassicClickerMode mode) {
    if (!app || !app->mf) return;
    int master = (mode != CLASSIC_CLICKER_OFF) ? 1 : 0;
    int wired  = (mode != CLASSIC_CLICKER_OFF) ? 1 : 0;
    int bt     = (mode == CLASSIC_CLICKER_WIRED_BT ||
                  mode == CLASSIC_CLICKER_ALL) ? 1 : 0;
    int ap     = (mode == CLASSIC_CLICKER_ALL) ? 1 : 0;
    sync_setting_if_diff(app->mf, "sound.ui_sfx", master);
    if (master) {
        sync_setting_if_diff(app->mf, "sound.ui_sfx_wired", wired);
        sync_setting_if_diff(app->mf, "sound.ui_sfx_bt", bt);
        sync_setting_if_diff(app->mf, "sound.ui_sfx_airplay", ap);
    }
}

void classic_prefs_register(ClassicApp *app) {
    if (!app || !app->mf) return;
    MfPrefItemDesc items[2];
    memset(items, 0, sizeof(items));

    items[0].key = "theme";
    items[0].title = "Appearance";
    items[0].group = "Classic UI";
    items[0].type = MF_PREF_ENUM;
    items[0].def_str = "silver";
    items[0].enum_values = k_theme_vals;
    items[0].enum_labels = k_theme_labels;
    items[0].enum_count = 2;

    items[1].key = "clicker";
    items[1].title = "Click Wheel Sound";
    items[1].group = "Classic UI";
    items[1].type = MF_PREF_ENUM;
    items[1].def_str = "off";
    items[1].enum_values = k_clicker_vals;
    items[1].enum_labels = k_clicker_labels;
    items[1].enum_count = 4;

    MfOpId op = 0;
    (void)mf_cmd_frontend_settings_register(app->mf, CLASSIC_PREFS_NS,
                                            "Classic UI", items, 2, &op);
}

void classic_prefs_on_update(ClassicApp *app) {
    if (!app || !app->mf) return;
    const MfPrefSnapshot *snap = mf_frontend_prefs_view(app->mf);
    if (!snap || strcmp(snap->ns, CLASSIC_PREFS_NS) != 0) return;

    if (!app->theme_cli_override) {
        const char *th = mf_pref_get_str(snap, "theme", "silver");
        ClassicTheme next = (!strcmp(th, "black"))
                                ? CLASSIC_THEME_BLACK
                                : CLASSIC_THEME_SILVER;
        if (next != app->theme) {
            app->theme = next;
            app->body_dirty = true;
        }
    }

    const char *ck = mf_pref_get_str(snap, "clicker", "off");
    ClassicClickerMode mode = parse_clicker_mode(ck);
    app->clicker_mode = mode;
    sync_daemon_sfx(app, mode);
    app->dirty = true;
}

const char *classic_prefs_clicker_label(const ClassicApp *app) {
    ClassicClickerMode mode = app ? app->clicker_mode : CLASSIC_CLICKER_OFF;
    switch (mode) {
    case CLASSIC_CLICKER_WIRED:    return classic_tr("耳机", "Headphones");
    case CLASSIC_CLICKER_WIRED_BT: return classic_tr("耳机+蓝牙", "Wired + BT");
    case CLASSIC_CLICKER_ALL:      return classic_tr("全部", "All");
    default:                       return classic_tr("关", "Off");
    }
}

void classic_prefs_cycle_clicker(ClassicApp *app, uint32_t now_ms) {
    if (!app || !app->mf) return;
    ClassicClickerMode next =
        (ClassicClickerMode)(((int)app->clicker_mode + 1) % 4);
    /* The remaining modes only add Bluetooth and AirPlay. */
    if (!MUSICOS_FEATURE_WIRELESS && next > CLASSIC_CLICKER_WIRED)
        next = CLASSIC_CLICKER_OFF;
    app->clicker_mode = next;
    sync_daemon_sfx(app, next);

    MfPrefEntry e;
    memset(&e, 0, sizeof(e));
    snprintf(e.key, sizeof(e.key), "clicker");
    e.val.type = MF_PREF_ENUM;
    snprintf(e.val.sval, sizeof(e.val.sval), "%s", clicker_mode_str(next));
    MfOpId op = 0;
    MfError err = mf_cmd_frontend_prefs_set(app->mf, CLASSIC_PREFS_NS,
                                            &e, 1, &op);
    classic_nav_toast_err(app, classic_tr("按键音效", "clicker"), err, now_ms);
    app->dirty = true;
}

void classic_prefs_toggle_theme(ClassicApp *app, uint32_t now_ms) {
    if (!app || !app->mf) return;
    app->theme = (app->theme == CLASSIC_THEME_SILVER)
                     ? CLASSIC_THEME_BLACK
                     : CLASSIC_THEME_SILVER;
    app->theme_cli_override = false;
    app->body_dirty = true;
    app->dirty = true;

    MfPrefEntry e;
    memset(&e, 0, sizeof(e));
    snprintf(e.key, sizeof(e.key), "theme");
    e.val.type = MF_PREF_ENUM;
    snprintf(e.val.sval, sizeof(e.val.sval), "%s",
             app->theme == CLASSIC_THEME_BLACK ? "black" : "silver");
    MfOpId op = 0;
    MfError err = mf_cmd_frontend_prefs_set(app->mf, CLASSIC_PREFS_NS,
                                            &e, 1, &op);
    classic_nav_toast_err(app, classic_tr("外观", "appearance"), err, now_ms);
}
