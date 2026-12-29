/* storage/ums_policy.c - see ums_policy.h. */
#define _GNU_SOURCE
#include "daemon/storage/ums_policy.h"

#include "daemon/core/trial.h"
#include "shared/platform.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if MUSICOS_FEATURE_UMS_STRICT

#define ON_P27     "/opt3/"
#define DATA_IMAGE "/contents/musicOS/data.ext4"
#define P29        "/dev/block/mmcblk0p29"

#ifdef MUSICOS_HOST
static char g_block[256];
#else
static char g_block[256] = "/sys/block";
#endif
static char g_mountinfo[256] = "/proc/self/mountinfo";

void storage_ums_policy_setup(const char *block, const char *mountinfo) {
    snprintf(g_block, sizeof(g_block), "%s", block ? block : "");
    if (mountinfo) snprintf(g_mountinfo, sizeof(g_mountinfo), "%s", mountinfo);
}

static int is_loop(const char *name) {
    return !strncmp(name, "loop", 4) && name[4] &&
           strspn(name + 4, "0123456789") == strlen(name + 4);
}

/* The file behind a loop device: 1 found, 0 the device is free, -1 unknown. */
static int loop_file(const char *name, char *out, size_t cap) {
    char p[600];
    struct stat st;
    snprintf(p, sizeof(p), "%s/%s/loop", g_block, name);
    if (stat(p, &st) != 0) return errno == ENOENT ? 0 : -1;
    snprintf(p, sizeof(p), "%s/%s/loop/backing_file", g_block, name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    /* The kernel ends the path with a newline; without one it is cut off. */
    if (n < 2 || out[n - 1] != '\n') return -1;
    out[n - 1] = 0;
    return 1;
}

/* Whatever cannot be read or is not known counts as a file on p29. */
static int loops_ok(int released) {
    DIR *d = opendir(g_block);
    if (!d) return 0;
    int ok = 1, system_seen = 0;
    struct dirent *e;
    while (ok && (errno = 0, e = readdir(d)) != NULL) {
        char file[1024] = "";
        if (!is_loop(e->d_name)) continue;
        int found = loop_file(e->d_name, file, sizeof(file));
        if (found == 0) continue;
        if (found > 0 && !strncmp(file, ON_P27, strlen(ON_P27))) {
            if (!strcmp(e->d_name, "loop0")) system_seen = 1;
            continue;
        }
        /* /data goes together with /contents, by ums_free_contents(). */
        ok = found > 0 && !released && !strcmp(e->d_name, "loop1") &&
             !strcmp(file, DATA_IMAGE);
    }
    if (errno) ok = 0;
    closedir(d);
    return ok && system_seen;
}

/* A line that is cut off or makes no sense could be the one that matters. */
static int mounts_gone(void) {
    FILE *f = fopen(g_mountinfo, "re");
    if (!f) return 0;
    char line[4096], target[sizeof(line)];
    int lines = 0, gone = 1;
    while (fgets(line, sizeof(line), f)) {
        if (!strchr(line, '\n') ||
            sscanf(line, "%*d %*d %*s %*s %4095s", target) != 1) {
            gone = 0;
            break;
        }
        lines++;
        if (!strcmp(target, "/contents") || !strcmp(target, "/data")) gone = 0;
    }
    if (ferror(f)) gone = 0;
    fclose(f);
    return gone && lines > 0;
}

/* A mounted partition belongs to its filesystem, also when no mount table shows
 * the mount any more: the kernel then answers EBUSY.  The gadget does not claim
 * it, so lun1 may be set already. */
static int p29_free(void) {
    int fd = open(P29, O_RDONLY | O_EXCL | O_CLOEXEC);
    if (fd < 0) return 0;
    close(fd);
    return 1;
}

int storage_ums_in_menu(void) { return g_block[0] && !loops_ok(0); }

int storage_ums_released(void) {
    return !g_block[0] || (loops_ok(1) && mounts_gone() && p29_free());
}

#else /* the other models keep their own checks in storage.c */

void storage_ums_policy_setup(const char *block, const char *mountinfo) {
    (void)block; (void)mountinfo;
}
int storage_ums_in_menu(void) { return 0; }
int storage_ums_released(void) { return 1; }

#endif

const char *storage_ums_refusal(void) {
    /* The restart at the end of the trial start would cut off a computer that
     * is writing, and p29 holds the marker. */
    if (trial_active()) return "@i18n:TRIAL_CONFIRM_FIRST";
    if (storage_ums_in_menu()) return "@i18n:STOR_UMS_IN_MENU";
    return NULL;
}
