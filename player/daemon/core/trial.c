/* core/trial.c - see core/trial.h. */
#define _GNU_SOURCE
#include "daemon/core/trial.h"

#include "shared/hold.h"
#include "shared/log.h"
#include "shared/platform.h"

#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#if MUSICOS_FEATURE_TRIAL

/* On the desktop there is no boot script, so no trial start unless a test or
 * the simulator asks for one. */
#ifdef MUSICOS_HOST
static char g_dir[256];
#else
static char g_dir[256] = "/run";
#endif
static char g_script[320] = "/etc/init.d/S00a55-trial";

/* --- the boot script as a process ----------------------------------------- */

/* One that hangs cannot be waited for: put aside, to be collected later. */
#define ASIDE 4
static pid_t g_pid, g_aside[ASIDE];

static int script_start(void) {
    int slot = 0;
    if (g_pid > 0) {
        while (slot < ASIDE && g_aside[slot] > 0) slot++;
        if (slot == ASIDE) return -1;
        g_aside[slot] = g_pid;
        g_pid = 0;
    }
    char *argv[] = { "/bin/sh", g_script, "confirm", NULL };
    pid_t pid = -1;
    if (access(g_script, R_OK) != 0 ||
        posix_spawn(&pid, argv[0], NULL, NULL, argv, environ) != 0)
        return -1;
    g_pid = pid;
    return 0;
}

static int script_running(void) {
    int st;
    for (int i = 0; i < ASIDE; i++)
        if (g_aside[i] > 0 && waitpid(g_aside[i], &st, WNOHANG) != 0) g_aside[i] = 0;
    if (g_pid <= 0) return 0;
    if (waitpid(g_pid, &st, WNOHANG) == 0) return 1;
    g_pid = 0;
    return 0;
}

static const TrialRunner k_script = { script_start, script_running };
static const TrialRunner *g_runner = &k_script;

/* --- state ------------------------------------------------------------------ */

static TrialSnapshot g_snap;
static int g_seen;                      /* the files have been read once */
static uint32_t g_left_ms;              /* when `left` changed */
static uint32_t g_shown_ms;
static int g_shown;
static uint32_t g_saving_ms;
static HoldTimer g_hold;
static int g_swallow;                   /* this press of Play was ours */

static int file_path(char *out, size_t n, const char *name) {
    return snprintf(out, n, "%s/trial-boot.%s", g_dir, name) < (int)n;
}

int trial_active(void) {
    char p[300];
    struct stat st;
    return g_dir[0] && file_path(p, sizeof(p), "ok") && stat(p, &st) != 0;
}

int trial_blocks_ums(void) { return trial_active(); }

/* Empty while the script writes it: keep the last value then. */
static int read_left(int last) {
    char p[300], b[16] = "";
    file_path(p, sizeof(p), "left");
    FILE *f = fopen(p, "re");
    if (!f) return -1;
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    b[n] = 0;
    char *end = b;
    long v = strtol(b, &end, 10);
    return end == b || v < 0 || v > 86400 ? last : (int)v;
}

/* The counter's last word is a link that leads nowhere. */
static int restart_begun(void) {
    char p[300];
    struct stat st;
    file_path(p, sizeof(p), "end");
    return lstat(p, &st) == 0 && stat(p, &st) != 0;
}

void trial_setup(const char *dir, const char *script, const TrialRunner *runner) {
    snprintf(g_dir, sizeof(g_dir), "%s", dir ? dir : "");
    if (script) snprintf(g_script, sizeof(g_script), "%s", script);
    g_runner = runner ? runner : &k_script;
    memset(&g_snap, 0, sizeof(g_snap));
    memset(&g_hold, 0, sizeof(g_hold));
    g_seen = g_shown = g_swallow = 0;
}

static int shown_now(uint32_t now) {
    return g_shown && ms_since(now, g_shown_ms) < TRIAL_SHOWN_MS;
}

static void end_saving(int failed) {
    g_snap.saving = 0;
    g_snap.failed = failed;
    if (failed) LOG_I("trial", "not confirmed, the trial start goes on\n");
}

int trial_tick(uint32_t now, int screen_on) {
    TrialSnapshot old = g_snap;
    TrialSnapshot *s = &g_snap;
    int running = g_runner->running();
    if (!screen_on) g_shown = 0;
    if (!trial_active()) {
        /* The file decides, also when it turns up after an error. */
        if (old.active) LOG_I("trial", "confirmed\n");
        memset(s, 0, sizeof(*s));
        hold_release(&g_hold);
        g_seen = 1;
        return memcmp(&old, s, sizeof(old)) != 0;
    }
    int left = read_left(g_seen ? s->left : -1);
    if (!g_seen || left != s->left) g_left_ms = now;
    g_seen = 1;
    s->active = 1;
    s->left = left;
    uint32_t still = now - g_left_ms;
    s->ending = restart_begun() || (left >= 0 && left <= 1 && still > 1500);
    s->timer_ok = still < (s->ending ? TRIAL_END_MS : TRIAL_STALL_MS);
    if (s->saving && !running)
        end_saving(1);
    else if (s->saving && ms_since(now, g_saving_ms) >= TRIAL_SAVE_MS)
        end_saving(1);
    if (g_hold.down && !shown_now(now)) hold_release(&g_hold);
    s->hold = hold_percent(&g_hold, now);
    if (hold_fire(&g_hold, now)) {
        s->hold = 0;
        (void)trial_confirm(now);
    }
    return memcmp(&old, s, sizeof(old)) != 0;
}

void trial_snapshot(TrialSnapshot *out) { *out = g_snap; }

void trial_shown(int on, uint32_t now) {
    g_shown = on != 0;
    g_shown_ms = now;
}

TrialResult trial_confirm(uint32_t now) {
    if (!trial_active()) return TRIAL_ALREADY;
    if (g_snap.saving) return TRIAL_STARTED;
    if (!shown_now(now)) return TRIAL_NOT_SHOWN;
    if (restart_begun()) return TRIAL_TOO_LATE;
    if (g_runner->start() != 0) {
        LOG_I("trial", "cannot start %s\n", g_script);
        g_snap.failed = 1;
        return TRIAL_NO_SCRIPT;
    }
    LOG_I("trial", "confirming\n");
    g_snap.saving = 1;
    g_snap.failed = 0;
    g_saving_ms = now;
    return TRIAL_STARTED;
}

int trial_play_key(int down, uint32_t now) {
    if (!down) {
        int ours = g_swallow;
        g_swallow = 0;
        hold_release(&g_hold);
        return ours;
    }
    if (!trial_active() || !shown_now(now)) return 0;
    g_swallow = 1;
    hold_press(&g_hold, now);
    return 1;
}

int trial_busy(void) { return g_snap.saving || g_hold.down; }

#else /* no trial start on this model */

void trial_setup(const char *dir, const char *script, const TrialRunner *runner) {
    (void)dir; (void)script; (void)runner;
}
int trial_tick(uint32_t now, int screen_on) { (void)now; (void)screen_on; return 0; }
void trial_snapshot(TrialSnapshot *out) { memset(out, 0, sizeof(*out)); }
void trial_shown(int on, uint32_t now) { (void)on; (void)now; }
TrialResult trial_confirm(uint32_t now) { (void)now; return TRIAL_ALREADY; }
int trial_play_key(int down, uint32_t now) { (void)down; (void)now; return 0; }
int trial_busy(void) { return 0; }
int trial_active(void) { return 0; }
int trial_blocks_ums(void) { return 0; }

#endif

void trial_write_json(JsonWriter *w, const char *key) {
    TrialSnapshot s;
    trial_snapshot(&s);
    json_obj_open(w, key);
    json_bool(w, "active", s.active);
    json_int(w, "left", s.left);
    json_bool(w, "timer_ok", s.timer_ok);
    json_bool(w, "ending", s.ending);
    json_bool(w, "saving", s.saving);
    json_bool(w, "failed", s.failed);
    json_int(w, "hold", s.hold);
    json_obj_close(w);
}
