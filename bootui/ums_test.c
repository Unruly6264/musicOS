/* ums_test.c - host test for bootui/ums.c.
 *
 * Builds a fake android_usb sysfs tree and fake block devices, then checks the
 * gadget sequence and the mount bookkeeping without a Walkman.  ums.c is
 * included here: the test does not run as root and must not touch the build
 * host's /contents or /system, so mounts are made up or, for the older cases,
 * skipped (UMS_SKIP_MOUNT).
 *
 *   make test                 ZX300A and WM1A
 *   make test DEVICE=a55      the whole eMMC has to be refused, and p29 is never
 *                             shared and mounted at the same time
 */
#define _GNU_SOURCE
#include "ums.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>           /* before sys/mount.h, as in ums.c */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
static char root[256];
static char fsg[768];
static char devroot[768];

static void check(int cond, const char *what) {
    if (cond) {
        printf("PASS %s\n", what);
    } else {
        printf("FAIL %s\n", what);
        failures++;
    }
}

static void mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        mkdir(tmp, 0755);
        *p = '/';
    }
    mkdir(tmp, 0755);
}

static void touch(const char *path) {
    FILE *f = fopen(path, "w");
    if (f) fclose(f);
}

#ifdef MUSICOS_DEVICE_A55
static void put(const char *attr, const char *text) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", fsg, attr);
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}
#endif

static void read_str(const char *path, char *buf, size_t n) {
    buf[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    size_t r = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[r] = 0;
    while (r > 0 && (buf[r - 1] == '\n' || buf[r - 1] == '\r')) buf[--r] = 0;
}

/* ---- the made-up player ------------------------------------------------ */

#define TABLE_OTHERS "rootfs / rootfs rw 0 0\n/dev/block/mmcblk0p19 /system ext4 ro 0 0\n"
#define P29_LINE     UMS_DEV_INTERNAL " /contents vfat rw 0 0\n"

static struct {
    int contents;               /* so many mounts on /contents */
    int busy;                   /* umount fails */
    int no_remount;             /* mount fails so many times */
    int hidden;                 /* p29 mounted by someone, in no table */
    int p29_errno;              /* opening p29 fails */
    int back;                   /* /contents is mounted again right after umount */
    const char *table;          /* after the umount; NULL: as it is, "-": no file */
    int enable_stays, lun_stays;/* so many times switching off has no effect */
    int lun_stays_later;        /* the same, from the moment p29 is put in */
    int lun_error;              /* ... and is reported as an error */
    int deaf;                   /* lun/file does not take p29 */
    int unmounted, mounts;      /* how often */
    int on, bad;                /* switched on; shared while somebody uses it */
    int p29_fd;                 /* open right now, -1: no */
} w;
static char fd_path[64][1024];

static const char *attr(const char *rel) {
    static char buf[4][600];
    static int n;
    char path[1024];
    char *b = buf[n++ & 3];
    snprintf(path, sizeof path, "%s/%s", fsg, rel);
    read_str(path, b, sizeof buf[0]);
    return b;
}
static int shared(void) {       /* a computer can write to p29 */
    return strcmp(attr("enable"), "0") != 0 && strstr(attr("f_mass_storage/lun/file"), "mmcblk0p29") != NULL;
}
static void look(void) {
    if (shared() && (w.contents || w.hidden)) w.bad++;
}

static int t_open(const char *path, int flags) {
    if (!strncmp(path, "/dev/", 5)) { errno = ENOENT; return -1; }
    int is_p29 = strlen(path) > 11 && !strcmp(path + strlen(path) - 11, "/mmcblk0p29");
    if (is_p29) {
        if ((flags & O_ACCMODE) != O_RDONLY || !(flags & O_CLOEXEC)) w.bad++;
        if ((flags & O_EXCL) && (w.contents || w.hidden)) { errno = EBUSY; return -1; }
        if (w.p29_errno) { errno = w.p29_errno; return -1; }
    }
    int fd = open(path, flags & ~(O_TRUNC | O_EXCL));   /* the write replaces it */
    if (fd >= 0 && fd < 64) snprintf(fd_path[fd], sizeof fd_path[0], "%s", path);
    if (is_p29) w.p29_fd = fd;
    return fd;
}
static int t_close(int fd) {
    if (fd == w.p29_fd) w.p29_fd = -1;
    return close(fd);
}
static ssize_t t_write(int fd, const void *data, size_t n) {
    const char *path = fd >= 0 && fd < 64 ? fd_path[fd] : "";
    const char *name = strrchr(path, '/');
    int clears = n == 1 && *(const char *)data == '\n';
    if (name && !strcmp(name, "/enable")) {
        if (*(const char *)data == '0' && w.enable_stays > 0) { w.enable_stays--; return (ssize_t)n; }
        if (*(const char *)data == '1') {
            w.on++;
            if (w.p29_fd >= 0) w.bad++;                 /* the look is over by now */
        }
    } else if (name && !strcmp(name, "/file")) {
        if (clears && w.lun_stays > 0 && strstr(path, "/lun/")) {
            w.lun_stays--;
            if (!w.lun_error) return (ssize_t)n;
            errno = EBUSY;
            return -1;
        }
        if (!clears && w.deaf) return (ssize_t)n;
        if (!clears) w.lun_stays = w.lun_stays_later;
    }
    if (ftruncate(fd, 0) != 0) return -1;
    ssize_t done = write(fd, data, n);
    look();
    return done;
}
static FILE *t_fopen(const char *path, const char *mode) {
    if (!strcmp(path, "/tmp/ums.log")) return fopen("/dev/null", mode);
    if (strcmp(path, "/proc/mounts") != 0) return fopen(path, mode);
    if (w.table && w.unmounted && !strcmp(w.table, "-")) { errno = EMFILE; return NULL; }
    char file[300];
    snprintf(file, sizeof file, "%s/mounts", root);
    FILE *f = fopen(file, "w");
    if (!f) return NULL;
    if (w.table && w.unmounted) fputs(w.table, f);
    else {
        fputs(TABLE_OTHERS, f);
        for (int i = 0; i < w.contents; i++) fputs(P29_LINE, f);
    }
    fclose(f);
    return fopen(file, "r");
}
static int t_umount2(const char *target, int flags) {
    if (flags || strcmp(target, "/contents") != 0) { w.bad++; errno = EINVAL; return -1; }
    if (!w.contents) { errno = EINVAL; return -1; }
    if (w.busy) { errno = EBUSY; return -1; }
    w.contents--;
    w.unmounted++;
    if (w.back) { w.back = 0; w.contents++; }
    return 0;
}
static int t_mount(const char *dev, const char *target) {
    if (strcmp(dev, UMS_DEV_INTERNAL) != 0 || strcmp(target, "/contents") != 0) { w.bad++; errno = EINVAL; return -1; }
    if (w.no_remount > 0) { w.no_remount--; errno = EIO; return -1; }
    if (w.contents) { errno = EBUSY; return -1; }
    w.contents++;
    w.mounts++;
    look();
    /* The medium has to be out as well, not only the cable logically off. */
    if (attr("f_mass_storage/lun/file")[0] || strcmp(attr("enable"), "0") != 0) w.bad++;
    return 0;
}

#undef mount                            /* scripts/mac-shim/ums.h */
#undef umount2
#define open(p, f)          t_open(p, f)
#define close(f)            t_close(f)
#define write(f, p, n)      t_write(f, p, n)
#define fopen(p, m)         t_fopen(p, m)
#define umount2(t, f)       t_umount2(t, f)
#define mount(d, t, y, f, o) ((void)(y), (void)(f), (void)(o), t_mount(d, t))
#define sync()              ((void)0)
#define usleep(us)          ((void)(us))
#include "ums.c"
#undef open
#undef close
#undef write
#undef fopen
#undef umount2
#undef mount
#undef sync
#undef usleep

#ifdef MUSICOS_DEVICE_A55
static char err[128];

static void fresh(void) {
    static const char *all[] = { "enable", "f_mass_storage/lun/file", "f_mass_storage/lun1/file",
                                 "f_mass_storage/lun2/file" };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) put(all[i], i ? "\n" : "0\n");
    memset(&w, 0, sizeof w);
    w.contents = 1;
    w.p29_fd = -1;
    g_active = g_dropped_contents = g_dropped_system = g_dropped_opt3 = 0;
    err[0] = 0;
}
static void check2(int cond, const char *name, const char *what) {
    char text[200];
    snprintf(text, sizeof text, "%s: %s", name, what);
    check(cond, text);
}
/* Not shared, for this reason, and everything as before. */
static void undone(const char *name, const char *why) {
    check2(ums_start(1, 0, 1, err, sizeof err) != 0 && strstr(err, why) != NULL, name, "refused with the reason");
    check2(w.on == 0 && w.bad == 0, name, "never switched on");
    check2(!ums_active() && !strcmp(attr("enable"), "0") && !attr("f_mass_storage/lun/file")[0] &&
           !attr("f_mass_storage/lun2/file")[0], name, "gadget off and empty");
    check2(w.contents >= 1, name, "/contents is there");
}
/* The gadget does not switch off: nothing is mounted, and Stop works later. */
static void stuck(const char *name, int rc, int contents) {
    check2(rc != 0 && strstr(err, "press Stop again") != NULL, name, "says what to do");
    check2(ums_active() && w.contents == contents && w.mounts == 0 && w.bad == 0, name, "still active, nothing mounted");
    err[0] = 0;
    check2(ums_stop(err, sizeof err) != 0 && ums_active() && w.mounts == 0, name, "a second attempt may fail too");
    w.enable_stays = w.lun_stays = 0;
    err[0] = 0;
    check2(ums_stop(err, sizeof err) == 0 && !ums_active() && w.contents == 1 && w.bad == 0, name, "a later attempt works");
    check2(!shared() && !attr("f_mass_storage/lun/file")[0], name, "gadget off in the end");
}
static void table(const char *name, const char *text, int fine) {
    fresh();
    w.table = text;
    if (!fine) { undone(name, "still in use"); return; }
    check2(ums_start(1, 0, 0, err, sizeof err) == 0 && w.on == 1 && w.bad == 0, name, "starts");
}

static void p29_cases(void) {
    unsetenv("UMS_SKIP_MOUNT");

    fresh();
    check(ums_start(1, 0, 1, err, sizeof err) == 0 && w.on == 1 && !w.contents && shared(), "p29: shared once it is unmounted");
    check(w.bad == 0 && w.mounts == 0, "p29: nobody else uses it");
    check(ums_stop(err, sizeof err) == 0 && w.contents == 1 && !ums_active(), "p29: back after Stop");
    check(w.bad == 0 && !shared(), "p29: mounted only after the gadget was off");
    check(ums_start(1, 0, 0, err, sizeof err) == 0 && ums_stop(err, sizeof err) == 0 && w.bad == 0, "p29: a second time");

    fresh(); w.hidden = 1;
    check(ums_start(0, 0, 1, err, sizeof err) == 0 && w.contents == 1 && !w.unmounted, "SD alone: /contents stays");
    check(ums_stop(err, sizeof err) == 0 && w.contents == 1 && !w.mounts && !ums_active(), "SD alone: stop");

    fresh(); w.busy = 1;         undone("/contents busy", "busy");
    fresh(); w.contents = 2;     undone("/contents mounted twice", "still in use");
    fresh(); w.back = 1;         undone("/contents mounted meanwhile", "still in use");
    fresh(); w.hidden = 1;       undone("p29 mounted out of sight", "still in use");
    fresh(); w.p29_errno = EIO;  undone("p29 cannot be opened", "still in use");
    fresh(); w.p29_errno = EACCES; undone("p29 may not be opened", "still in use");

    char x[3000], text[7000];
    memset(x, 'x', sizeof x - 1);
    x[sizeof x - 1] = 0;
    table("table as usual", TABLE_OTHERS, 1);
    snprintf(text, sizeof text, "none / overlay %s 0 0\n", x);
    table("long line", text, 1);
    snprintf(text, sizeof text, "none / overlay %s%s 0 0\n", x, x);
    table("line too long", text, 0);
    table("no table", "-", 0);
    table("empty table", "", 0);
    table("nonsense in the table", "rootfs / rootfs rw 0 0\nnonsense\n" TABLE_OTHERS, 0);
    table("table cut off", TABLE_OTHERS "/dev/block/loop3 /cont", 0);
    table("p29 mounted elsewhere", TABLE_OTHERS UMS_DEV_INTERNAL " /mnt vfat rw 0 0\n" TABLE_OTHERS, 0);
    fresh(); w.table = TABLE_OTHERS "tmpfs /contents tmpfs rw 0 0\n" TABLE_OTHERS;
    check(ums_start(1, 0, 0, err, sizeof err) != 0 && w.on == 0 && !ums_active(), "something else on /contents: refused");

    /* It was on before, for whatever reason, and stays on. */
    fresh(); put("enable", "1\n"); w.enable_stays = 1000;
    int rc = ums_start(1, 0, 0, err, sizeof err);
    check(!attr("f_mass_storage/lun/file")[0], "on from before: p29 not put in");
    stuck("on from before", rc, 0);
    fresh(); put("enable", "1\n"); w.enable_stays = 2;
    check(ums_start(1, 0, 0, err, sizeof err) == 0 && w.bad == 0, "off after a moment: starts");

    fresh(); w.deaf = 1;
    check(ums_start(1, 0, 0, err, sizeof err) != 0 && strstr(err, "did not attach") && !ums_active() &&
          w.contents == 1 && w.bad == 0, "p29 does not attach: everything back");

    /* Left in by somebody, and it does not come out. */
    fresh();
    put("f_mass_storage/lun/file", "/dev/block/mmcblk0p29\n"); w.lun_stays = 1000;
    stuck("medium stays from before", ums_start(1, 0, 0, err, sizeof err), 0);

    /* Refused at the last look, and then the medium does not come out. */
    fresh(); w.hidden = 1; w.lun_stays_later = 1000;
    stuck("medium stays after a refusal", ums_start(1, 0, 0, err, sizeof err), 0);
    check(w.on == 0, "medium stays after a refusal: never switched on");

    fresh(); ums_start(1, 0, 1, err, sizeof err); w.enable_stays = 1000;
    stuck("stays on", ums_stop(err, sizeof err), 0);
    fresh(); ums_start(1, 0, 1, err, sizeof err); w.lun_stays = 1000;
    stuck("medium stays", ums_stop(err, sizeof err), 0);
    fresh(); ums_start(1, 0, 1, err, sizeof err); w.lun_stays = 1000; w.lun_error = 1;
    stuck("medium locked", ums_stop(err, sizeof err), 0);
    fresh(); ums_start(1, 0, 0, err, sizeof err); w.lun_stays = 3; w.lun_error = 1;
    check(ums_stop(err, sizeof err) == 0 && w.contents == 1 && w.bad == 0, "medium comes out after a moment");
    fresh(); ums_start(0, 0, 1, err, sizeof err); w.enable_stays = 1000;
    stuck("SD alone stays on", ums_stop(err, sizeof err), 1);

    fresh(); ums_start(1, 0, 0, err, sizeof err); w.no_remount = 1000; err[0] = 0;
    check(ums_stop(err, sizeof err) != 0 && strstr(err, "/contents failed") && !ums_active(), "/contents does not come back");
    w.no_remount = 0;
    check(ums_stop(err, sizeof err) == 0 && w.contents == 1 && w.bad == 0, "/contents comes back at the second attempt");

    fresh();                    /* a gadget with fewer LUNs, and one that cannot be read */
    char path[1024], away[1100];
    snprintf(path, sizeof path, "%s/f_mass_storage/lun1/file", fsg);
    snprintf(away, sizeof away, "%s.away", path);
    if (rename(path, away) != 0) failures++;
    check(ums_start(1, 0, 0, err, sizeof err) == 0 && ums_stop(err, sizeof err) == 0 && w.contents == 1, "LUN1 missing: works");
    fresh(); ums_start(1, 0, 0, err, sizeof err);
    unlink(path);
    if (mkdir(path, 0755) != 0) failures++;     /* opens, but cannot be read */
    check(ums_stop(err, sizeof err) != 0 && ums_active() && w.mounts == 0, "LUN1 unreadable: counts as on");
    if (rmdir(path) != 0 || rename(away, path) != 0) failures++;
    fresh(); ums_start(1, 0, 0, err, sizeof err);
    snprintf(path, sizeof path, "%s/enable", fsg);
    unlink(path);
    check(ums_stop(err, sizeof err) != 0 && ums_active() && w.mounts == 0, "enable missing: counts as on");
    put("enable", "0\n");

    fresh(); w.contents = 0;
    setenv("UMS_SKIP_MOUNT", "1", 1);
}
#endif

int main(void) {
    w.p29_fd = -1;
    snprintf(root, sizeof root, "/tmp/ums_test.XXXXXX");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }

    char path[1024];
    snprintf(fsg, sizeof fsg, "%s/sys/android_usb/android0", root);
    mkdirs(fsg);
    const char *attrs[] = { "enable", "functions", "idVendor", "idProduct" };
    for (size_t i = 0; i < sizeof(attrs) / sizeof(attrs[0]); i++) {
        snprintf(path, sizeof path, "%s/%s", fsg, attrs[i]);
        touch(path);
    }
    const char *luns[] = { "f_mass_storage/lun", "f_mass_storage/lun1",
                           "f_mass_storage/lun2", "f_mass_storage/nluns" };
    for (size_t i = 0; i < sizeof(luns) / sizeof(luns[0]); i++) {
        snprintf(path, sizeof path, "%s/%s", fsg, luns[i]);
        if (strstr(luns[i], "nluns")) { touch(path); continue; }
        mkdirs(path);
        snprintf(path, sizeof path, "%s/%s/file", fsg, luns[i]);
        touch(path);
    }

    snprintf(devroot, sizeof devroot, "%s/dev", root);
    snprintf(path, sizeof path, "%s/dev/block", devroot);
    mkdirs(path);
    const char *devs[] = { "mmcblk0p29", "mmcblk0", "mmcblk1" };
    for (size_t i = 0; i < sizeof(devs) / sizeof(devs[0]); i++) {
        snprintf(path, sizeof path, "%s/dev/block/%s", devroot, devs[i]);
        touch(path);
    }

    setenv("UMS_SYSFS_ROOT", fsg, 1);
    setenv("UMS_DEV_ROOT", devroot, 1);
    setenv("UMS_SKIP_MOUNT", "1", 1);
    setenv("UMS_SKIP_NODES", "1", 1);
    setenv("UMS_SKIP_DRIVER", "1", 1);

    char en[32], fn[64], nl[16], file[512];
    char err[128] = "";
#ifdef MUSICOS_DEVICE_A55
    p29_cases();
#endif

    int in = 0, em = 0, sd = 0;
    ums_probe(&in, &em, &sd);
#ifdef MUSICOS_DEVICE_A55
    check(in && !em && sd, "probe offers internal storage and SD, not the whole eMMC");
#else
    check(in && em && sd, "probe sees all three devices");
#endif

    check(ums_start(1, 0, 1, err, sizeof err) == 0, "start internal+sd");
    check(ums_active() == 1, "active after start");
    snprintf(path, sizeof path, "%s/enable", fsg);
    read_str(path, en, sizeof en);
    check(strcmp(en, "1") == 0, "gadget enabled");
    snprintf(path, sizeof path, "%s/functions", fsg);
    read_str(path, fn, sizeof fn);
    check(strcmp(fn, "mass_storage") == 0, "functions=mass_storage");
    snprintf(path, sizeof path, "%s/f_mass_storage/nluns", fsg);
    read_str(path, nl, sizeof nl);
    check(strcmp(nl, "3") == 0, "nluns covers LUN2");
    snprintf(path, sizeof path, "%s/f_mass_storage/lun/file", fsg);
    read_str(path, file, sizeof file);
    char want[1024];
    snprintf(want, sizeof want, "%s/dev/block/mmcblk0p29", devroot);
    check(strcmp(file, want) == 0, "LUN0 backed by p29");
    snprintf(path, sizeof path, "%s/f_mass_storage/lun1/file", fsg);
    read_str(path, file, sizeof file);
    check(file[0] == 0, "LUN1 left empty");
    snprintf(path, sizeof path, "%s/f_mass_storage/lun2/file", fsg);
    read_str(path, file, sizeof file);
    snprintf(want, sizeof want, "%s/dev/block/mmcblk1", devroot);
    check(strcmp(file, want) == 0, "LUN2 backed by the SD card");

    err[0] = 0;
    check(ums_stop(err, sizeof err) == 0, "stop");
    check(ums_active() == 0, "inactive after stop");
    snprintf(path, sizeof path, "%s/enable", fsg);
    read_str(path, en, sizeof en);
    check(strcmp(en, "0") == 0, "gadget disabled");
    for (size_t i = 0; i < sizeof(luns) / sizeof(luns[0]); i++) {
        if (strstr(luns[i], "nluns")) continue;
        snprintf(path, sizeof path, "%s/%s/file", fsg, luns[i]);
        read_str(path, file, sizeof file);
        check(file[0] == 0, "LUN file cleared on stop");
    }

#ifdef MUSICOS_DEVICE_A55
    /* Whoever asks, alone or together with the others: refused before the
     * gadget or a mount is touched. */
    static const char *kept[] = { "enable", "functions", "f_mass_storage/nluns", "f_mass_storage/lun/file",
                                  "f_mass_storage/lun1/file", "f_mass_storage/lun2/file" };
    for (int sel = 0; sel < 4; sel++) {
        int untouched = 1;
        for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) put(kept[i], "before");
        err[0] = 0;
        check(ums_start(sel & 1, 1, sel >> 1, err, sizeof err) != 0, "whole eMMC refused");
        check(strstr(err, "eMMC") != NULL, "whole eMMC refused: the message says so");
        for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) {
            snprintf(path, sizeof path, "%s/%s", fsg, kept[i]);
            read_str(path, file, sizeof file);
            if (strcmp(file, "before") != 0) untouched = 0;
        }
        check(untouched, "whole eMMC refused: gadget untouched");
        check(ums_active() == 0, "whole eMMC refused: inactive");
        err[0] = 0;
        ums_stop(err, sizeof err);
        check(strstr(err, "not active") != NULL, "whole eMMC refused: no mount dropped");
    }
    check(ums_start(1, 0, 1, err, sizeof err) == 0, "internal+sd still start after that");
    ums_stop(err, sizeof err);
#else
    check(ums_start(0, 1, 0, err, sizeof err) == 0, "start raw eMMC");
    snprintf(path, sizeof path, "%s/f_mass_storage/nluns", fsg);
    read_str(path, nl, sizeof nl);
    check(strcmp(nl, "2") == 0, "nluns covers LUN1");
    snprintf(path, sizeof path, "%s/f_mass_storage/lun1/file", fsg);
    read_str(path, file, sizeof file);
    snprintf(want, sizeof want, "%s/dev/block/mmcblk0", devroot);
    check(strcmp(file, want) == 0, "LUN1 backed by the raw eMMC");
    ums_stop(err, sizeof err);
#endif

    err[0] = 0;
    check(ums_start(0, 0, 0, err, sizeof err) != 0, "empty selection rejected");
    check(strstr(err, "at least one") != NULL, "empty selection message");

    /* Missing f_mass_storage: start must fail cleanly and stay inactive. */
    char empty[768];
    snprintf(empty, sizeof empty, "%s/empty", root);
    mkdirs(empty);
    setenv("UMS_SYSFS_ROOT", empty, 1);
    err[0] = 0;
    check(ums_start(1, 0, 0, err, sizeof err) != 0, "no f_mass_storage rejected");
    check(strstr(err, "f_mass_storage") != NULL, "no f_mass_storage message");
    check(ums_active() == 0, "inactive after failed start");

    if (failures == 0) printf("ums_test: all checks passed\n");
    else printf("ums_test: %d failure(s)\n", failures);

    /* Keep the tree for inspection only when the test fails. */
    if (failures == 0) {
        char cmd[600];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
        if (system(cmd) != 0) { /* best effort */ }
    }
    return failures ? 1 : 0;
}
