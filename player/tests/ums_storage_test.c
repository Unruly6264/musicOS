/* ums_storage_test.c - USB storage of the running player (storage.c).
 *
 *   make ums-storage-test DEVICE=a55       p29 whole or not at all
 *   make ums-storage-test DEVICE=zx300a    the fallbacks of the other models
 *
 * The code of the device, which no other host test runs: storage.c is included
 * here, its files live in a throwaway folder, and mounts, loop devices and the
 * gadget are made up.  ums_policy.c is included too: it reads real files, only
 * who has p29 is made up (a plain file cannot be claimed).
 *
 * Whatever a case does, the moment of the switch-on is checked against the
 * whole picture, including what no mount table shows (see usb_on()). */
#define _GNU_SOURCE
#include "daemon/core/trial.h"
#include "daemon/storage/storage.h"
#include "daemon/storage/ums_policy.h"
#include "shared/fsutil.h"
#include "shared/log.h"
#include "shared/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures, checks;
static const char *current = "";
#define CHECK(c) do { checks++; if (!(c)) { \
    printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, current, #c); failures++; } } while (0)

#define P29    "/dev/block/mmcblk0p29"
#define CARD   "/dev/block/mmcblk1p1"
#define GADGET "/sys/class/android_usb/android0"
#define IMAGE_P27 "/opt3/musicOS/rootfs-a.ext4"
#define IMAGE_P29 "/contents/musicOS/rootfs-a.ext4"
#define DATA_FILE "/contents/musicOS/data.ext4"
#define UNREADABLE "?"

/* ---- the made-up player ------------------------------------------------ */

static char top[200];
static struct {
    int contents, data, card;           /* mounted */
    int contents_busy, data_busy;       /* umount fails */
    int bind;                           /* p29 mounted somewhere else as well */
    int hidden;                         /* ... by the ramdisk: in no mount table */
    int p29_errno;                      /* opening p29 fails */
    int loop1_stays;                    /* losetup -d does nothing */
    const char *late_loop;              /* appears once /contents is gone, */
    int late_n;                         /* as this one, 0: loop2 */
    int late_mount;                     /* /contents comes back before the end */
    int trial;
    const char *stuck;                  /* writing this file fails */
    const char *stuck_value;            /* ... only this value, NULL: any */
    int ro_ignored;                     /* lun1/ro keeps its old value */
    int locked;
    int on, bad_on;                     /* times switched on; with p29 in use */
    int unmounts;                       /* of p29 and /data */
    char events[4000];
} w;

static const char *at(const char *path) {
    static char buf[8][500];
    static int n;
    char *p = buf[n++ & 7];
    snprintf(p, sizeof(buf[0]), "%s%s", top, path);
    return p;
}
static void put(const char *path, const char *text) {
    char dir[500];
    snprintf(dir, sizeof(dir), "%s", at(path));
    for (char *s = dir + strlen(top); (s = strchr(s + 1, '/')) != NULL; *s = '/') {
        *s = 0;
        if (mkdir(dir, 0755) != 0 && errno != EEXIST) { perror(dir); exit(2); }
    }
    FILE *f = fopen(at(path), "w");
    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}
static const char *get(const char *path) {      /* without the newline; "" if missing */
    static char b[300];
    FILE *f = fopen(at(path), "r");
    if (!f || !fgets(b, sizeof(b), f)) b[0] = 0;
    if (f) fclose(f);
    b[strcspn(b, "\n")] = 0;
    return b;
}
static int there(const char *path) { return access(at(path), F_OK) == 0; }
static void event(const char *a, const char *b) {
    size_t n = strlen(w.events);
    snprintf(w.events + n, sizeof(w.events) - n, "%s%s\n", a, b);
}
/* `first` happened, and `then` after it. */
static int order(const char *first, const char *then) {
    const char *a = strstr(w.events, first);
    return a && strstr(a + strlen(first), then) != NULL;
}

static void loop(int n, const char *file) {     /* NULL: free */
    char p[100], text[300];
    snprintf(p, sizeof(p), "/sys/block/loop%d/loop/backing_file", n);
    if (file && strcmp(file, UNREADABLE)) {
        snprintf(text, sizeof(text), "%s\n", file);
        put(p, text);
        return;
    }
    if (file) put(p, "");
    unlink(at(p));
    *strrchr(p, '/') = 0;
    if (!file) rmdir(at(p));
}
static const char *loop_of(int n) {
    char p[100];
    snprintf(p, sizeof(p), "/sys/block/loop%d/loop/backing_file", n);
    return get(p);
}
static void mounts(void) {
    char t[600];
    snprintf(t, sizeof(t), "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n%s%s%s%s",
             w.contents ? "20 15 179:29 / /contents rw - vfat " P29 " rw\n" : "",
             w.bind ? "21 15 179:29 /Music /srv/music rw - vfat " P29 " rw\n" : "",
             w.data ? "22 15 7:1 / /data rw - ext4 /dev/loop1 rw\n" : "",
             w.card ? "23 15 179:33 / /contents_ext rw - exfat " CARD " rw\n" : "");
    put("/proc/self/mountinfo", t);
    put("/proc/mounts", w.card ? CARD " /contents_ext exfat rw 0 0\n" : "/dev/loop0 / ext4 ro 0 0\n");
}

static int p29_open, p29_fd = -1;       /* by ums_policy.c */

/* The gadget goes on: what does the computer get? */
static void usb_on(void) {
    if (!strstr(get(GADGET "/functions"), "mass_storage")) return;
    w.on++;
    if (strcmp(get(GADGET "/f_mass_storage/lun1/file"), P29) != 0) return;
    if (strcmp(get(GADGET "/f_mass_storage/lun1/ro"), "0") != 0) return;
    CHECK(p29_open == 0);
    int used = w.contents || w.data || w.bind || w.hidden;
    for (int n = 0; n < 9; n++) used |= !strncmp(loop_of(n), "/contents/", 10);
    if (used) w.bad_on++;
}

/* ---- what storage.c calls ---------------------------------------------- */

static char fd_path[64][200];

static int fake_open(const char *path, int flags, ...) {
    va_list ap;
    va_start(ap, flags);
    int mode = flags & O_CREAT ? va_arg(ap, int) : 0;
    va_end(ap);
    if (!strncmp(path, "/sys/", 5) && (flags & O_WRONLY)) flags |= O_TRUNC;
    int ro = !strcmp(path, GADGET "/f_mass_storage/lun1/ro") && w.ro_ignored;
    int fd = ro && (flags & O_WRONLY) ? open("/dev/null", flags & ~O_TRUNC) : open(at(path), flags, mode);
    if (fd >= 0 && fd < 64) snprintf(fd_path[fd], sizeof(fd_path[0]), "%s", path);
    return fd;
}
static ssize_t fake_write(int fd, const void *data, size_t n) {
    const char *path = fd < 64 ? fd_path[fd] : "";
    char text[200];
    snprintf(text, sizeof(text), "%.*s", (int)n, (const char *)data);
    if (w.stuck && strstr(path, w.stuck) && (!w.stuck_value || !strcmp(text, w.stuck_value))) {
        errno = EBUSY;
        return -1;
    }
    ssize_t done = write(fd, data, n);
    if (!strncmp(path, GADGET, strlen(GADGET))) {
        char e[420];
        snprintf(e, sizeof(e), "%s=%s", path + strlen(GADGET), text);
        event("", e);
        if (!strcmp(path, GADGET "/enable") && !strcmp(text, "1")) usb_on();
    }
    return done;
}
static int fake_umount2(const char *target, int flags) {
    CHECK(flags == 0);                  /* never lazily */
    int *what = !strcmp(target, "/contents") ? &w.contents :
                !strcmp(target, "/data") ? &w.data : &w.card;
    int busy = what == &w.contents ? w.contents_busy || w.data : what == &w.data ? w.data_busy : 0;
    if (what != &w.card) w.unmounts++;
    if (!*what || busy) return -1;
    *what = 0;
    event("umount ", target);
    if (what == &w.contents && w.late_loop) loop(w.late_n ? w.late_n : 2, w.late_loop);
    if (what == &w.contents && w.late_mount) w.contents = 2;
    mounts();
    return 0;
}
int proc_system(const char *cmd) {
    if (strstr(cmd, "losetup -d /dev/loop1") && !w.loop1_stays && !w.data) { loop(1, NULL); event("free ", "loop1"); }
    if (strstr(cmd, "vfat") && strstr(cmd, " /contents ")) {
        w.contents = 1; w.late_mount = 0;
        event("mount ", "/contents");
    }
    if (strstr(cmd, "losetup /dev/loop1 ") && !loop_of(1)[0]) loop(1, DATA_FILE);
    if (strstr(cmd, "/dev/loop1 /data")) { w.data = 1; event("mount ", "/data"); }
    if (strstr(cmd, "mount.exfat " CARD)) { w.card = 1; event("mount ", "card"); }
    if (strstr(cmd, "/etc/init.d/S92usb start")) event("services", "");
    mounts();
    return 0;
}
pid_t proc_spawn(const char *path, char *const argv[], unsigned flags) {
    (void)path; (void)flags;
    event("guard ", argv[1]);
    return 0;
}
/* 2: comes back after storage.c has looked for the last time. */
int fsutil_mount_present(const char *target) {
    return !strcmp(target, "/contents") ? w.contents == 1 : !strcmp(target, "/data") ? w.data : 0;
}
int fsutil_device_mounted(const char *dev) {
    CHECK(!strcmp(dev, P29));
    return w.contents == 1 || w.bind;
}
int fsutil_process_alive(const char *name) { (void)name; return 1; }
void log_append_file(const char *path, unsigned max, const char *msg) { (void)path; (void)max; (void)msg; }
int trial_active(void) { return w.trial; }
int usb_mode_lock_acquire(const char *owner) {
    (void)owner;
    if (w.locked) return -1;
    w.locked = 1;
    return 60;
}
void usb_mode_lock_release(int fd) { if (fd == 60) w.locked = 0; }

/* As the kernel does it: whoever has it mounted keeps others from claiming it,
 * and without O_EXCL nobody asks. */
__attribute__((unused)) static int policy_open(const char *path, int flags) {
    if (strcmp(path, P29)) return open(path, flags);
    CHECK((flags & O_ACCMODE) == O_RDONLY && (flags & O_CLOEXEC));
    if ((flags & O_EXCL) && (w.contents || w.bind || w.hidden)) { errno = EBUSY; return -1; }
    if (w.p29_errno) { errno = w.p29_errno; return -1; }
    p29_fd = open(at(path), O_RDONLY | O_CLOEXEC);
    p29_open += p29_fd >= 0;
    return p29_fd;
}
__attribute__((unused)) static int policy_close(int fd) {
    if (fd == p29_fd) { p29_open--; p29_fd = -1; }
    return close(fd);
}
#undef P29                              /* its own */
#define open(p, f)       policy_open(p, f)
#define close(f)         policy_close(f)
#include "daemon/storage/ums_policy.c"
#undef open
#undef close
#undef P29
#define P29    "/dev/block/mmcblk0p29"

#define open(...)        fake_open(__VA_ARGS__)
#define write(f, p, n)   fake_write(f, p, n)
#define access(p, m)     access(at(p), m)
#define unlink(p)        unlink(at(p))
#define mkdir(p, m)      mkdir(at(p), m)
#define fopen(p, m)      fopen(at(p), m)
#define glob(p, f, e, g) glob(at(p), f, e, g)
#define umount2(t, f)    fake_umount2(t, f)
#define usleep(us)       ((void)(us))
#define kill(p, s)       ((void)(p), (void)(s))
#undef MUSICOS_HOST
#include "daemon/storage/storage.c"
#undef open
#undef write
#undef access
#undef unlink
#undef mkdir
#undef fopen
#undef glob
#undef umount2
#undef usleep
#undef kill

/* ---- cases --------------------------------------------------------------- */

static char err[200];

/* musicOS from p27, music on p29, a card and a cable; the card is unmounted
 * by the caller of storage_ums_start(). */
static void fresh(const char *name) {
    char cmd[260];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'/*", top);
    if (system(cmd) != 0) exit(2);
    memset(&w, 0, sizeof(w));
    current = name;
    g_ums_lock = -1;
    g_ums_faulted = 0;
    p29_open = 0; p29_fd = -1;
    w.contents = w.data = 1;
    put("/run/x", ""); put("/dev/block/x", ""); put(P29, ""); put(CARD, "");
    put("/sys/class/block/mmcblk1p1/dev", "179:33\n");
    put("/contents/musicOS/data.ext4", "");
    put(GADGET "/enable", "1\n"); put(GADGET "/state", "CONFIGURED\n");
    put(GADGET "/functions", "adb\n");
    const char *const files[] = { "/idVendor", "/idProduct", "/SelfPowered", "/MaxPower",
        "/f_mass_storage/lun/file", "/f_mass_storage/lun/ro", "/f_mass_storage/lun1/file",
        "/f_mass_storage/nluns", "/f_mass_storage/inquiry_string", NULL };
    for (int i = 0; files[i]; i++) { char p[200]; snprintf(p, sizeof(p), GADGET "%s", files[i]); put(p, "\n"); }
    put(GADGET "/f_mass_storage/lun1/ro", "1\n");
    put("/sys/block/mmcblk0/size", "1\n");
    for (int n = 0; n < 8; n++) { char p[60]; snprintf(p, sizeof(p), "/sys/block/loop%d/size", n); put(p, "0\n"); }
    loop(0, IMAGE_P27);
    loop(1, DATA_FILE);
    mounts();
    storage_ums_policy_setup(at("/sys/block"), at("/proc/self/mountinfo"));
}
static int start(void) {
    snprintf(err, sizeof(err), "-");
    int rc = storage_ums_start(err, sizeof(err));
    CHECK(w.bad_on == 0);
    return rc;
}
static int adb_only(void) {
    return !strcmp(get(GADGET "/functions"), "adb") && !strcmp(get(GADGET "/enable"), "1") &&
           !get(GADGET "/f_mass_storage/lun/file")[0] && !get(GADGET "/f_mass_storage/lun1/file")[0];
}
static int as_before(void) {            /* nothing lost, the card can come back */
    return w.contents == 1 && w.data && adb_only() && !there("/run/musicos/ums.active") &&
           !there("/run/musicos/ums.fault") && !w.locked && storage_sd_mount() == 1;
}

static void works(void) {               /* the same for every model */
    fresh("whole p29");
    CHECK(start() == 0 && !err[0] && w.on == 1);
    CHECK(!w.contents && !w.data && !loop_of(1)[0]);
    CHECK(!strcmp(get(GADGET "/f_mass_storage/lun/file"), CARD));
    CHECK(!strcmp(get(GADGET "/f_mass_storage/lun1/file"), P29));
    CHECK(!strcmp(get(GADGET "/f_mass_storage/lun1/ro"), "0"));
    CHECK(!strcmp(get(GADGET "/f_mass_storage/nluns"), "2"));
    CHECK(order("/enable=0", "umount /data") && order("umount /data", "free loop1"));
    CHECK(order("free loop1", "umount /contents"));
    CHECK(order("umount /contents", "/f_mass_storage/lun1/file=" P29));
    CHECK(order("/f_mass_storage/lun1/file=" P29, "/enable=1") && order("/enable=1", "guard "));
    CHECK(storage_ums_active() && storage_sd_mount() == -1);
    CHECK(start() == 0 && w.on == 1);                       /* already on */

    w.events[0] = 0;                                        /* resume */
    w.trial = 1;                                            /* off is never refused */
    CHECK(storage_ums_stop(err, sizeof(err)) == 0 && !err[0]);
    CHECK(order("/enable=0", "/f_mass_storage/lun1/file="));
    CHECK(order("/f_mass_storage/lun1/file=", "mount /contents") && order("mount /contents", "mount /data"));
    CHECK(as_before());

    fresh("the player died meanwhile");
    CHECK(start() == 0);
    g_ums_lock = -1; w.locked = 0; w.events[0] = 0;
    storage_ums_recover();
    CHECK(order("/enable=0", "mount /contents") && as_before());

    fresh("adb does not come back");
    CHECK(start() == 0);
    w.stuck = "lun1/file";
    CHECK(storage_ums_stop(err, sizeof(err)) != 0 && !strcmp(err, "@i18n:STOR_ADB_RESTORE_ERR"));
    CHECK(!w.contents && !w.data && there("/run/musicos/ums.fault"));
    CHECK(storage_sd_mount() == -1);
    w.stuck = NULL;
    CHECK(storage_ums_stop(err, sizeof(err)) == 0 && as_before());

    fresh("gadget cannot be set up");
    w.stuck = "idVendor";
    CHECK(start() != 0 && !strcmp(err, "@i18n:STOR_UMS_CFG_ERR") && w.on == 0 && as_before());
}

#if MUSICOS_FEATURE_UMS_STRICT

/* Refused before anything has been touched. */
static void untouched(const char *why) {
    CHECK(storage_ums_refusal() && !strcmp(storage_ums_refusal(), why));
    CHECK(start() != 0 && !strcmp(err, why));
    CHECK(!w.events[0] && w.unmounts == 0 && as_before());
}
static void refused(const char *name, int n, const char *file) {
    fresh(name);
    loop(n, file);
    CHECK(storage_ums_in_menu());
    untouched("@i18n:STOR_UMS_IN_MENU");
}
/* Found out on the way: off again and everything back. */
static void undone(const char *why) {
    CHECK(!storage_ums_refusal());
    CHECK(start() != 0 && !strcmp(err, why));
    CHECK(w.on == 0 && as_before());
}

static void strict(void) {
    refused("system on p29", 0, IMAGE_P29);
    refused("system unknown", 0, "/mnt/rootfs-a.ext4");
    refused("almost p27", 0, "/opt3x/rootfs-a.ext4");
    refused("p27 further down", 0, "/contents/opt3/rootfs-a.ext4");
    refused("system not attached", 0, NULL);
    refused("system unreadable", 0, UNREADABLE);
    refused("system empty", 0, "");
    refused("data.ext4 as the system", 0, DATA_FILE);
    refused("another file on p29", 3, "/contents/musicOS/old.ext4");
    refused("data.ext4 twice", 2, DATA_FILE);
    refused("other data file", 1, "/contents/musicOS/data.ext4 (deleted)");
    refused("another unreadable", 7, UNREADABLE);
    refused("another empty", 5, "");
    refused("two digits", 12, IMAGE_P29);

    fresh("path cut off");
    put("/sys/block/loop4/loop/backing_file", "/opt3/musicOS/a");
    untouched("@i18n:STOR_UMS_IN_MENU");
    fresh("path of data.ext4 cut off");
    put("/sys/block/loop1/loop/backing_file", DATA_FILE);
    untouched("@i18n:STOR_UMS_IN_MENU");
    fresh("only another loop on p27");
    loop(0, NULL); loop(3, IMAGE_P27);
    untouched("@i18n:STOR_UMS_IN_MENU");
    fresh("no /sys/block");
    storage_ums_policy_setup(at("/sys/nothing"), NULL);
    untouched("@i18n:STOR_UMS_IN_MENU");
    fresh("loop device of an unknown kind");
    put("/sys/block/loop8", "");
    untouched("@i18n:STOR_UMS_IN_MENU");
    fresh("trial start");
    w.trial = 1;
    untouched("@i18n:TRIAL_CONFIRM_FIRST");
    loop(0, IMAGE_P29);                                     /* that first */
    CHECK(!strcmp(storage_ums_refusal(), "@i18n:TRIAL_CONFIRM_FIRST"));

    fresh("others on p27");
    loop(3, "/opt3/musicOS/other.ext4");
    put("/sys/block/loop-control/loop/backing_file", "/contents/x\n");  /* no loop device */
    CHECK(!storage_ums_refusal() && start() == 0 && w.on == 1);
    fresh("no data.ext4");
    w.data = 0; loop(1, NULL); mounts();
    CHECK(!storage_ums_refusal() && start() == 0 && w.on == 1);

    fresh("/data busy");      w.data_busy = 1;     undone("@i18n:STOR_INTERNAL_BUSY");
    CHECK(!strstr(w.events, "umount /contents"));
    fresh("/contents busy");  w.contents_busy = 1; undone("@i18n:STOR_INTERNAL_BUSY");
    CHECK(order("umount /data", "mount /data"));
    fresh("p29 elsewhere");   w.bind = 1; mounts(); undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("loop1 stays");     w.loop1_stays = 1;   undone("@i18n:STOR_INTERNAL_BUSY");

    fresh("system on p29 meanwhile");   w.late_loop = IMAGE_P29;  undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("data.ext4 again meanwhile"); w.late_loop = DATA_FILE;  undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("... as loop1");              w.late_loop = DATA_FILE; w.late_n = 1; undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("unreadable meanwhile");      w.late_loop = UNREADABLE; undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("empty meanwhile");           w.late_loop = "";         undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("/contents again meanwhile"); w.late_mount = 1;         undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("no mount table");
    storage_ums_policy_setup(at("/sys/block"), at("/proc/nothing"));
    undone("@i18n:STOR_INTERNAL_BUSY");

    /* The mount of the ramdisk, which no table shows. */
    fresh("p29 mounted out of sight");  w.hidden = 1;             undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("p29 cannot be opened");      w.p29_errno = EIO;        undone("@i18n:STOR_INTERNAL_BUSY");
    fresh("... may not be opened");     w.p29_errno = EACCES;     undone("@i18n:STOR_INTERNAL_BUSY");

    fresh("the mount table alone");
    loop(1, NULL);
    w.contents = 0;                                         /* for policy_open() */
    CHECK(!storage_ums_released());
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n");
    CHECK(storage_ums_released());
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n22 15 0:9 / /data rw - tmpfs tmpfs rw\n");
    CHECK(!storage_ums_released());
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n20 15 0:9 / /contents rw - tmpfs tmpfs rw\n");
    CHECK(!storage_ums_released());
    put("/proc/self/mountinfo", "");
    CHECK(!storage_ums_released());
    /* One line that cannot be read, among good ones. */
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\nnonsense\n16 15 0:9 / /tmp rw - tmpfs tmpfs rw\n");
    CHECK(!storage_ums_released());
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n20 15 179:29 /\n");
    CHECK(!storage_ums_released());
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n\n");
    CHECK(!storage_ums_released());
    put("/proc/self/mountinfo", "15 1 7:0 / / ro - ext4 /dev/loop0 ro\n20 15 179:29 / /cont");
    CHECK(!storage_ums_released());
    char options[3000], table[7000];
    memset(options, 'x', sizeof(options) - 1);
    options[sizeof(options) - 1] = 0;
    snprintf(table, sizeof(table), "15 1 7:0 / / ro - ext4 /dev/loop0 %s\n", options);
    put("/proc/self/mountinfo", table);
    CHECK(storage_ums_released());                          /* long, but whole */
    snprintf(table, sizeof(table), "15 1 7:0 / / ro - ext4 /dev/loop0 %s%s\n", options, options);
    put("/proc/self/mountinfo", table);
    CHECK(!storage_ums_released());
    CHECK(p29_open == 0);

    /* No half measures: neither read-only nor the card alone. */
    fresh("lun1 not writable"); w.ro_ignored = 1;          undone("@i18n:STOR_UMS_CFG_ERR");
    fresh("lun1/ro fails");     w.stuck = "lun1/ro";       undone("@i18n:STOR_UMS_CFG_ERR");
    fresh("lun1/file fails");   w.stuck = "lun1/file"; w.stuck_value = P29; undone("@i18n:STOR_UMS_CFG_ERR");
    fresh("no p29");
    unlink(at(P29));
    CHECK(start() != 0 && !strcmp(err, "@i18n:STOR_UMS_CFG_ERR") && w.on == 0 && w.unmounts == 0 && as_before());

    fresh("cannot be undone");
    w.contents_busy = 1; w.data = 0; w.stuck = "lun/file"; w.stuck_value = "\n"; mounts();
    CHECK(start() != 0 && !strcmp(err, "@i18n:STOR_INTERNAL_BUSY") && w.on == 0);
    CHECK(there("/run/musicos/ums.fault") && storage_sd_mount() == -1);

    storage_ums_policy_setup(NULL, NULL);                   /* desktop default */
    CHECK(!storage_ums_in_menu() && storage_ums_released());
}

#else

/* ZX300A and WM1A as they were. */
static void fallbacks(void) {
    fresh("system on p29");
    loop(0, IMAGE_P29);
    CHECK(!storage_ums_refusal() && !storage_ums_in_menu() && storage_ums_released());
    fresh("/contents busy");
    w.contents_busy = 1;
    CHECK(start() == 0 && !strcmp(err, "@i18n:STOR_RO_INTERNAL") && w.on == 1);
    CHECK(!strcmp(get(GADGET "/f_mass_storage/lun1/ro"), "1") && w.contents && w.data);
    fresh("lun1 fails");
    w.stuck = "lun1/file"; w.stuck_value = P29;
    CHECK(start() == 0 && !strcmp(err, "@i18n:STOR_SD_ONLY") && w.on == 1);
    CHECK(!strcmp(get(GADGET "/f_mass_storage/nluns"), "1") && w.contents && w.data);
}

#endif

int main(void) {
    snprintf(top, sizeof(top), "/tmp/ums-storage-test.XXXXXX");
    if (!mkdtemp(top)) return 2;
    works();
#if MUSICOS_FEATURE_UMS_STRICT
    strict();
#else
    fallbacks();
#endif
    char cmd[260];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", top);
    if (system(cmd) != 0) failures++;
    printf("ums_storage_test: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
