/* trial_sim.c - see trial_sim.h.  Main thread only. */
#include "platform/sim/trial_sim.h"
#include "platform/sim/sim.h"
#include "daemon/core/trial.h"
#include "shared/log.h"
#include "shared/platform.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FILE_LEFT "/run/trial-boot.left"
#define FILE_OK   "/run/trial-boot.ok"
#define FILE_END  "/run/trial-boot.end"
#define SAVE_MS   2000
#define LATE_MS   5000
#define SYNC_MS   4000

#if MUSICOS_FEATURE_TRIAL
static enum { T_NONE, T_OK, T_FAIL, T_LATE, T_STOPPED } g_how;
static int g_left, g_saving, g_over;
static int64_t g_second_at, g_save_at, g_late_at, g_off_at;

static int64_t mono(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void put(const char *path, int value) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%d\n", value);
    fclose(f);
}

static int save_start(void) {
    if (g_over) return -1;
    g_saving = 1;
    g_save_at = mono() + SAVE_MS;
    return 0;
}

static int save_running(void) { return g_saving; }

static const TrialRunner g_runner = { save_start, save_running };

void trial_sim_start(void) {
    static const char *const names[] = { "", "ok", "fail", "late", "stopped" };
    const char *how = getenv("SIM_TRIAL"), *left = getenv("SIM_TRIAL_LEFT");
    for (int i = T_OK; how && i <= T_STOPPED; i++)
        if (!strcmp(how, names[i])) g_how = i;
    if (g_how == T_NONE) return;
    g_left = left ? atoi(left) : 0;
    if (g_left < 1 || g_left > 300) g_left = 300;
    put(FILE_LEFT, g_left);
    g_second_at = mono() + 1000;
    trial_setup("/run", NULL, &g_runner);
    LOG_I("sim", "trial start '%s', %d s\n", how, g_left);
}

void trial_sim_poll(void) {
    if (g_how == T_NONE) return;
    int64_t now = mono();
    if (g_off_at && now >= g_off_at) {
        g_off_at = 0;
        sim_poweroff(1);        /* here Sony's system would start */
    }
    if (g_over) return;
    int saved = 0;
    if (g_saving && now >= g_save_at) {
        g_saving = 0;
        saved = g_how == T_OK || g_how == T_STOPPED;
        if (g_how == T_LATE) g_late_at = now + LATE_MS;
    }
    if (g_late_at && now >= g_late_at) saved = 1;
    if (saved) {
        put(FILE_OK, 1);
        g_over = 1;
        return;
    }
    if (g_how == T_STOPPED || now < g_second_at) return;
    g_second_at += 1000;
    if (g_left > 1) {
        put(FILE_LEFT, --g_left);
        return;
    }
    if (symlink("restart", FILE_END) != 0) LOG_I("sim", "no " FILE_END "\n");
    g_over = 1;
    g_off_at = now + SYNC_MS;
}
#else
void trial_sim_start(void) {}
void trial_sim_poll(void) {}
#endif
