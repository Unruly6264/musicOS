/* boot-fallback-fake.c - stand-ins for scripts/boot-fallback-test.sh.
 *
 * One host program, installed under several names in a throwaway root:
 *
 *   busybox            the applets the start scripts call through $BB.  Mounts,
 *                      block devices, reboot and the process list are only
 *                      simulated; harmless applets run the host's own tool.
 *   init.real, the rootfs init
 *                      record in which state they were started, then stop.
 *   bootui, ueventd, bootshow
 *                      play the part written down by the test case.
 *   launch             runs one power-on and reports how it ended.
 *
 * Nothing outside $FAKE_W is written and no process outside the session that
 * `launch` opened is ever signalled.
 *
 * World directory ($FAKE_W):
 *   r/          root of the initramfs      disk/pN/    partition contents
 *   mounts      simulated /proc/mounts     events      what happened, in order
 *   faults      "BOOTS APPLET TARGET NTH ACTION", '*' matches anything, NTH "3+"
 *               the third call and all after it; ACTION is hang, fail, ignore,
 *               lateN: fails until N seconds after the first such call,
 *               slowN: works, but takes N seconds, or until:EVENT: works, but
 *               only once events has such a line in this boot, which may go
 *               on after EVENT; '_' stands for a space.  That is for what has
 *               to come in a certain order however slow the computer is
 *   p29mode     rw, ro, noentry, lossy or full
 *   free        KiB free on p29, if not plenty
 *   rootfs*.ext4  an image: "rootfs", or "rootfs-noinit", "rootfs-norelease",
 *               "rootfs-emptyrelease" and "rootfs-linkrelease" for what is wrong
 *               with it; anything else is damaged.  Lines after the first are its
 *               /etc/musicos-release, which otherwise allows the start
 *   no-dd, no-dd-fsync    busybox without dd, or without its conv=fsync
 *   last_kmsg   what /proc/last_kmsg says, if there is one
 *   run/dmesg   more lines of the kernel log; with run/wrapped only these are left
 *   busy        /contents and /data behave as on the player while a process has a file
 *               open there: no umount, and with one open for writing no remount,ro
 *   run/calls   "MS NAME PARENT" for every program started, MS simulated
 *   run/sleeps  "PARENT SECONDS SERVICE", SERVICE as in /etc/init.d/SERVICE, or -
 *   open        "open PID PATH", from openfiles: open there for a second at least
 *   usb/        what the kernel shares over USB: enable, lun, lun2
 *   usb-fault   refuse: it cannot be switched off, hang: looking at it hangs,
 *               late: the host keeps the medium for a moment after that
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/sysctl.h>
#endif

#define NOBODY 65534
#define MAXP 512

static const char *W; /* world */
static char R[600];   /* its root */

/* --- small helpers ------------------------------------------------------ */

static const char *wpath(const char *rel) {
    static char buf[4][1200];
    static int n;
    char *p = buf[n++ & 3];
    snprintf(p, sizeof buf[0], "%s/%s", W, rel);
    return p;
}

static void put(const char *path, const char *mode, const char *fmt, ...) {
    FILE *f = fopen(path, mode);
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

static int get(const char *path, char *buf, size_t n) {
    buf[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t r = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[r] = 0;
    while (r && (buf[r - 1] == '\n' || buf[r - 1] == ' ')) buf[--r] = 0;
    return 0;
}

static int get_int(const char *path, int def) {
    char b[64];
    return get(path, b, sizeof b) == 0 && b[0] ? atoi(b) : def;
}

static int sh(const char *fmt, ...) {
    char cmd[4000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    pid_t p = fork();
    if (p == 0) {
        setenv("PATH", "/usr/bin:/bin:/usr/sbin:/sbin", 1);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (p < 0 || waitpid(p, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* One simulated second is FAKE_SECOND real seconds. */
static void fsleep(double s) {
    const char *e = getenv("FAKE_SECOND");
    double d = s * (e ? atof(e) : 0.04);
    struct timespec ts = {(time_t)d, (long)((d - (time_t)d) * 1e9)};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}

/* Paths are logged the way they look on the player. */
static const char *vis(const char *p) {
    size_t n = strlen(R);
    if (strncmp(p, R, n) == 0) return p[n] ? p + n : "/";
    return p;
}

static void event(const char *fmt, ...) {
    char line[1500];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    put(wpath("events"), "a", "%s %s\n", getenv("FAKE_BOOT") ? getenv("FAKE_BOOT") : "?", line);
}

/* Does a computer still have a partition of ours, or could it get one? */
static int usb_on(void) {
    static const char *lun[] = {"usb/lun", "usb/lun2"};
    char b[300];
    struct stat sb;
    if (stat(wpath("usb/enable"), &sb) != 0 || !S_ISREG(sb.st_mode)) return 1;
    if (get(wpath("usb/enable"), b, sizeof b) != 0 || strcmp(b, "0") != 0) return 1;
    for (int i = 0; i < 2; i++)
        if (get(wpath(lun[i]), b, sizeof b) == 0 && b[0]) return 1;
    return 0;
}

static void usb_share(void) {
    char f[16];
    get(wpath("usb-fault"), f, sizeof f);
    put(wpath("usb/lun"), "w", "/dev/block/mmcblk0p29\n");
    put(wpath("usb/lun2"), "w", "/dev/block/mmcblk1\n");
    put(wpath("usb/enable"), "w", "1\n");
    if (!strcmp(f, "refuse")) chmod(wpath("usb/enable"), 0444);
    if (!strcmp(f, "refuse") || !strcmp(f, "late")) {
        chmod(wpath("usb/lun"), 0444);
        chmod(wpath("usb/lun2"), 0444);
    }
    if (!strcmp(f, "hang")) {
        unlink(wpath("usb/enable"));
        mkfifo(wpath("usb/enable"), 0644);
    }
}

/* The host lets go of the medium some time after it was disconnected. */
static void usb_let_go(void) {
    char b[16];
    if (get(wpath("usb-fault"), b, sizeof b) != 0 || strcmp(b, "late") != 0) return;
    if (get(wpath("usb/enable"), b, sizeof b) != 0 || strcmp(b, "0") != 0) return;
    chmod(wpath("usb/lun"), 0644);
    chmod(wpath("usb/lun2"), 0644);
}

static void outcome(const char *what) {
    if (usb_on()) event("usb on at %s", what);
    event("outcome %s", what);
    put(wpath("outcome.tmp"), "w", "%s\n", what);
    rename(wpath("outcome.tmp"), wpath("outcome"));
}

static void forever(void) {
    for (;;) pause();
}

/* A process stuck in the kernel: not even kill -9 gets rid of it. */
static void stuck(void) {
    for (int s = 1; s < 32; s++) signal(s, SIG_IGN);
    put(wpath("stuck"), "a", "%d\n", (int)getpid());
    forever();
}

/* --- processes ----------------------------------------------------------- */

struct proc { int pid, ppid; char st; };

/* Everything in this session.  Nothing else is visible to the scripts. */
static int session(struct proc *out, int max) {
    pid_t sid = getsid(0);
    int n = 0;
#ifdef __APPLE__
    int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
    size_t len = 0;
    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0) return 0;
    len += 100 * sizeof(struct kinfo_proc);
    struct kinfo_proc *k = malloc(len);
    if (!k || sysctl(mib, 3, k, &len, NULL, 0) != 0) { free(k); return 0; }
    for (size_t i = 0; i < len / sizeof *k && n < max; i++) {
        int pid = k[i].kp_proc.p_pid;
        if (pid <= 1 || getsid(pid) != sid) continue;
        out[n].pid = pid;
        out[n].ppid = k[i].kp_eproc.e_ppid;
        out[n++].st = k[i].kp_proc.p_stat == SZOMB ? 'Z' : 'S';
    }
    free(k);
#else
    DIR *d = opendir("/proc");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < max) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        char p[300], b[1024];
        snprintf(p, sizeof p, "/proc/%s/stat", e->d_name);
        if (get(p, b, sizeof b) != 0) continue;
        char *c = strrchr(b, ')');
        int ppid, pgrp, s;
        char st;
        if (!c || sscanf(c + 1, " %c %d %d %d", &st, &ppid, &pgrp, &s) != 4) continue;
        if (s != sid) continue;
        out[n].pid = atoi(e->d_name);
        out[n].ppid = ppid;
        out[n++].st = st == 'Z' ? 'Z' : 'S';
    }
    if (d) closedir(d);
#endif
    return n;
}

static int in_file(const char *path, int pid) {
    FILE *f = fopen(path, "r");
    int v, hit = 0;
    if (!f) return 0;
    while (!hit && fscanf(f, "%d", &v) == 1) hit = v == pid;
    fclose(f);
    return hit;
}

/* The words a process was started with, each with its NUL, as in /proc/N/cmdline. */
static size_t command_line(int pid, char *out, size_t n) {
#ifdef __APPLE__
    int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid}, words;
    static char b[1 << 20]; /* ARG_MAX, or sysctl leaves out the beginning */
    size_t len = sizeof b, at = sizeof words, used = 0;
    if (sysctl(mib, 3, b, &len, NULL, 0) != 0 || len <= at) return 0;
    memcpy(&words, b, sizeof words);
    while (at < len && b[at]) at++; /* the program itself, then padding */
    while (at < len && !b[at]) at++;
    while (words > 0 && at < len && used < n) {
        if (!b[at]) words--;
        out[used++] = b[at++];
    }
    return used;
#else
    char p[64];
    snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    FILE *f = fopen(p, "r");
    size_t used = f ? fread(out, 1, n, f) : 0;
    if (f) fclose(f);
    return used;
#endif
}

/* Rewrite /proc/N/stat and cmdline.  Called by the applets after which a script may look
 * at the process list: kill, sleep, usleep, umount.  Orphans belong to PID 1,
 * kernel threads to 2, as on the player. */
static void refresh_proc(void) {
    if (access(wpath("r/proc/mounts"), F_OK) != 0) return; /* not mounted */
    struct proc p[MAXP];
    int n = session(p, MAXP), init = get_int(wpath("initpid"), 0), me = getpid();
    char path[1300], tmp[1300];
    DIR *d = opendir(wpath("r/proc"));
    struct dirent *e;
    while (d && (e = readdir(d))) {
        int pid = atoi(e->d_name), keep = pid == 2 || pid == 3;
        if (pid <= 0) continue;
        for (int i = 0; i < n; i++) keep |= p[i].pid == pid && pid != me;
        if (keep) continue;
        snprintf(path, sizeof path, "%s/proc/%d/stat", R, pid);
        unlink(path);
        snprintf(path, sizeof path, "%s/proc/%d/cmdline", R, pid);
        unlink(path);
        snprintf(path, sizeof path, "%s/proc/%d", R, pid);
        rmdir(path);
    }
    if (d) closedir(d);
    for (int i = -2; i < n; i++) {
        int pid = i < 0 ? i + 4 : p[i].pid, ppid = i < 0 ? (i == -2 ? 0 : 2) : p[i].ppid;
        char st = i < 0 ? 'S' : p[i].st;
        if (pid == me) continue;
        if (i >= 0) {
            int known = 0;
            for (int j = 0; j < n; j++) known |= p[j].pid == ppid;
            if (pid == init) ppid = 0;
            else if (!known || ppid == me) ppid = init;
            if (in_file(wpath("stuck"), pid)) st = 'D';
        }
        snprintf(path, sizeof path, "%s/proc/%d", R, pid);
        mkdir(path, 0755);
        snprintf(tmp, sizeof tmp, "%s/proc/.stat.%d", R, me);
        char words[4096];
        size_t len = i < 0 ? 0 : command_line(pid, words, sizeof words);
        FILE *f = fopen(tmp, "w");
        if (f) {
            fwrite(words, 1, len, f);
            fclose(f);
            snprintf(path, sizeof path, "%s/proc/%d/cmdline", R, pid);
            rename(tmp, path);
        }
        snprintf(path, sizeof path, "%s/proc/%d/stat", R, pid);
        put(tmp, "w", "%d (%s) %c %d 0 0 0 -1 0 0\n", pid, i < 0 ? "kthreadd" : "sh", st, ppid);
        rename(tmp, path);
    }
}

static int do_kill(int argc, char **argv) {
    int sig = SIGTERM, i = 1, rc = 0;
    static const struct { const char *n; int s; } names[] = {
        {"KILL", SIGKILL}, {"TERM", SIGTERM}, {"INT", SIGINT}, {"HUP", SIGHUP},
        {"STOP", SIGSTOP}, {"CONT", SIGCONT}, {"USR1", SIGUSR1}, {"USR2", SIGUSR2}};
    const char *s = NULL;
    if (i + 1 < argc && !strcmp(argv[i], "-s")) { s = argv[i + 1]; i += 2; }
    else if (i < argc && argv[i][0] == '-' && strcmp(argv[i], "-1") != 0) s = argv[i++] + 1;
    if (s) {
        if (!strncmp(s, "SIG", 3)) s += 3;
        if (isdigit((unsigned char)*s)) sig = atoi(s);
        for (size_t k = 0; k < sizeof names / sizeof *names; k++)
            if (!strcmp(s, names[k].n)) sig = names[k].s;
    }
    struct proc p[MAXP];
    int n = session(p, MAXP), init = get_int(wpath("initpid"), 0);
    int guard = access(wpath("immortal-watchdog"), F_OK) == 0
                    ? get_int(wpath("r/tmp/watchdog.pid"), 0) : 0;
    for (; i < argc; i++) {
        int want = atoi(argv[i]), hit = 0;
        for (int k = 0; k < n; k++) {
            int pid = p[k].pid;
            if (pid == getpid() || (want == -1 ? pid == init : pid != want)) continue;
            hit = 1;
            if (sig && (pid == guard || in_file(wpath("stuck"), pid))) continue;
            kill(pid, sig);
        }
        if (!hit) rc = 1;
    }
    struct timespec ts = {0, 3000000};
    nanosleep(&ts, NULL);
    refresh_proc();
    return rc;
}

/* --- mounts and partitions ------------------------------------------------ */

static int mounted(const char *dst) {
    char l[1500], s[700], d[700];
    FILE *f = fopen(wpath("mounts"), "r");
    int hit = 0;
    while (f && fgets(l, sizeof l, f))
        if (sscanf(l, "%699s %699s", s, d) == 2 && !strcmp(d, dst)) hit++;
    if (f) fclose(f);
    return hit;
}

/* What reaches the partition: the cached copy in /contents is only written
 * back by sync and umount, so a forced reboot loses the rest. */
static void writeback_locked(const char *c) {
    char mode[32];
    get(wpath("p29mode"), mode, sizeof mode);
    if (!strcmp(mode, "ro") || !strcmp(mode, "noentry") || !strcmp(mode, "lossy")) return;
    if (!strcmp(mode, "full")) {
        /* No free cluster: new names fit, new data does not. */
        sh("cd '%s' && find . -type f | while read -r f; do [ -e '%s/disk/p29'/\"$f\" ] || "
           "{ mkdir -p '%s/disk/p29'/\"${f%%/*}\"; : > '%s/disk/p29'/\"$f\"; }; done; "
           "cd '%s/disk/p29' && find . -type f | while read -r f; do "
           "[ -e '%s'/\"$f\" ] || rm -f \"$f\"; done", c, W, W, W, W, c);
        return;
    }
    sh("rm -rf '%s/disk/p29.new' && cp -R '%s' '%s/disk/p29.new' && "
       "rm -rf '%s/disk/p29' && mv '%s/disk/p29.new' '%s/disk/p29'", W, c, W, W, W, W);
}

static void writeback(void) {
    char c[700];
    snprintf(c, sizeof c, "%s/contents", R);
    if (!mounted(c)) return;
    /* Two at a time would mix up p29.new.  Closed right after the write: bootui
     * unmounts /contents and lives on, and the next writer must not wait for it. */
    int lock = open(wpath("writeback.lock"), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    flock(lock, LOCK_EX);
    writeback_locked(c);
    close(lock);
}

static void add_mount(const char *src, const char *dst, const char *type, const char *opts) {
    put(wpath("mounts"), "a", "%s %s %s %s 0 0\n", src, dst, type, *opts ? opts : "rw");
}

/* Does one of our processes have a file open in FOLDER, for writing if WRITE,
 * or its current folder there?  Only asked in the worlds with "busy". */
static int in_folder(const char *path, const char *top) {
    size_t n = strlen(top);
    return !strncmp(path, top, n) && (!path[n] || path[n] == '/');
}
static int folder_busy(const char *folder, int write) {
    struct proc p[MAXP];
    char top[PATH_MAX], c[700];
    snprintf(c, sizeof c, "%s%s", R, folder);
    if (access(wpath("busy"), F_OK) != 0 || !realpath(c, top)) return 0;
    int n = session(p, MAXP);
    for (int i = 0; i < n; i++) {
        if (p[i].pid == getpid() || p[i].st == 'Z') continue;
#ifdef __APPLE__
        struct proc_fdinfo fd[256];
        struct proc_vnodepathinfo cwd;
        struct vnode_fdinfowithpath v;
        if (!write && proc_pidinfo(p[i].pid, PROC_PIDVNODEPATHINFO, 0, &cwd, sizeof cwd) > 0 &&
            in_folder(cwd.pvi_cdir.vip_path, top)) return 1;
        int m = proc_pidinfo(p[i].pid, PROC_PIDLISTFDS, 0, fd, sizeof fd) / (int)sizeof fd[0];
        for (int k = 0; k < m; k++)
            if (fd[k].proc_fdtype == PROX_FDTYPE_VNODE &&
                proc_pidfdinfo(p[i].pid, fd[k].proc_fd, PROC_PIDFDVNODEPATHINFO, &v, sizeof v) > 0 &&
                in_folder(v.pvip.vip_path, top) && (!write || (v.pfi.fi_openflags & 2 /* FWRITE */))) return 1;
#else
        char d[64], l[900], to[PATH_MAX], info[400];
        snprintf(d, sizeof d, "/proc/%d/cwd", p[i].pid);
        ssize_t len = readlink(d, to, sizeof to - 1);
        if (len > 0) { to[len] = 0; if (!write && in_folder(to, top)) return 1; }
        snprintf(d, sizeof d, "/proc/%d/fd", p[i].pid);
        DIR *fds = opendir(d);
        struct dirent *e;
        int hit = 0;
        while (fds && !hit && (e = readdir(fds))) {
            snprintf(l, sizeof l, "%s/%s", d, e->d_name);
            if ((len = readlink(l, to, sizeof to - 1)) <= 0) continue;
            to[len] = 0;
            if (!in_folder(to, top)) continue;
            snprintf(l, sizeof l, "/proc/%d/fdinfo/%s", p[i].pid, e->d_name);
            get(l, info, sizeof info);
            char *f = strstr(info, "flags:");
            hit = !write || (f && (strtol(f + 6, NULL, 8) & (O_WRONLY | O_RDWR)));
        }
        if (fds) closedir(fds);
        if (hit) return 1;
#endif
    }
    return 0;
}

static int do_mount(int argc, char **argv) {
    const char *type = "auto", *opts = "", *src = NULL, *dst = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t") && i + 1 < argc) type = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) opts = argv[++i];
        else if (argv[i][0] == '-') continue;
        else if (!src) src = argv[i];
        else dst = argv[i];
    }
    if (!strncmp(opts, "remount", 7)) { /* not errors=remount-ro */
        const char *last = vis(argv[argc - 1]);
        if (strcmp(opts, "remount,ro") || strcmp(last, "/contents") || !folder_busy("/contents", 1)) return 0;
        event("BUSY remount,ro /contents");
        return 1;
    }
    if (!src || !dst) return 1;
    struct stat sb;
    if (stat(dst, &sb) != 0) return 1;
    const char *part = strstr(src, "mmcblk0p");
    if (!strcmp(type, "proc")) {
        sh("cd '%s' && ln -sf '%s/mounts' mounts && ln -sf '%s/cmdline' cmdline && "
           "mkdir -p sys/kernel bus/input && ln -sf '%s/panic' sys/kernel/panic && "
           "ln -sf '%s/sysrq' sysrq-trigger && : > interrupts && : > bus/input/devices && "
           "mkdir -p sys/vm self && : > sys/vm/drop_caches && : > self/oom_score_adj && "
           "echo '12.34 20.00' > uptime && echo 'lcd 100 0 - Live 0x0' > modules && "
           "{ [ ! -e '%s/last_kmsg' ] || ln -sf '%s/last_kmsg' last_kmsg; }",
           dst, W, W, W, W, W, W);
    } else if (!strcmp(type, "sysfs")) {
        sh("cd '%s' && mkdir -p power class/BOOT/BOOT/boot module/icx_pm_helper/parameters && "
           ": > power/wake_lock && : > power/wake_unlock && "
           "( u=class/android_usb/android0 && mkdir -p $u/f_mass_storage/lun $u/f_mass_storage/lun2 && "
           "ln -sf '%s/usb/enable' $u/enable && ln -sf '%s/usb/lun' $u/f_mass_storage/lun/file && "
           "ln -sf '%s/usb/lun2' $u/f_mass_storage/lun2/file ) && "
           "{ [ ! -e '%s/boot_mode' ] || ln -sf '%s/boot_mode' class/BOOT/BOOT/boot/boot_mode; } && "
           "{ [ ! -e '%s/boot_option' ] || ln -sf '%s/boot_option' "
           "module/icx_pm_helper/parameters/icx_boot_option; }", dst, W, W, W, W, W, W, W);
    } else if (part) {
        char disk[700], mode[32];
        snprintf(disk, sizeof disk, "%s/disk/p%d", W, atoi(part + 8));
        if (stat(disk, &sb) != 0 || mounted(dst)) return 1;
        sh("cp -R '%s/.' '%s/'", disk, dst);
        if (!strcmp(disk + strlen(disk) - 3, "p29")) {
            get(wpath("p29mode"), mode, sizeof mode);
            if (!strcmp(mode, "ro") || !strcmp(mode, "noentry"))
                sh("chmod -R a-w '%s'", dst);
        }
    } else if (strstr(src, "loop0")) {
        char img[900], b[64];
        if (get(wpath("loop"), img, sizeof img) != 0 || !img[0]) return 1;
        get(img, b, sizeof b);
        b[strcspn(b, "\n")] = 0;
        if (strncmp(b, "rootfs", 6) != 0) return 1; /* damaged image */
        sh("cd '%s' && mkdir -p sbin dev proc sys contents opt3 etc", dst);
        if (!strcmp(b, "rootfs-linkrelease"))
            sh("cd '%s/etc' && printf 'device=a55\\ninstall=yes\\n' >release && ln -s release musicos-release", dst);
        else if (!strcmp(b, "rootfs-emptyrelease"))
            sh(": >'%s/etc/musicos-release'", dst);
        else if (strcmp(b, "rootfs-norelease") != 0)
            sh("if [ \"$(wc -l <'%s')\" -gt 1 ]; then tail -n +2 '%s'; else printf 'device=a55\\ninstall=yes\\n'; fi "
               ">'%s/etc/musicos-release'", img, img, dst);
        if (strcmp(b, "rootfs-noinit") != 0)
            sh("cp '%s/fake' '%s/sbin/init'", W, dst);
    } else if (!strcmp(type, "tmpfs") && strcmp(vis(dst), "/dev") != 0) {
        /* Whatever was there before is out of sight now. */
        sh("chmod u+w '%s'; cd '%s' && find . -mindepth 1 -maxdepth 1 -exec rm -rf {} +", dst, dst);
    }
    add_mount(src, dst, type, opts);
    return 0;
}

/* One file reaches the disk by itself.  As on vfat that does not include the
 * name of a new one: the folder is only written back by sync. */
static void write_through(int fd) {
    char path[PATH_MAX] = "", top[PATH_MAX], disk[PATH_MAX + 800], mode[32], c[700];
#ifdef __APPLE__
    if (fcntl(fd, F_GETPATH, path) != 0) return;
#else
    char link[64];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, path, sizeof path - 1);
    if (n < 0) return;
    path[n] = 0;
#endif
    snprintf(c, sizeof c, "%s/contents", R);
    if (!mounted(c) || !realpath(c, top) || strncmp(path, top, strlen(top)) != 0) return;
    get(wpath("p29mode"), mode, sizeof mode);
    if (strcmp(mode, "rw") != 0) return;
    int lock = open(wpath("writeback.lock"), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    flock(lock, LOCK_EX);
    snprintf(disk, sizeof disk, "%s/disk/p29%s", W, path + strlen(top));
    if (access(disk, F_OK) == 0) sh("cp '%s' '%s.part' && mv '%s.part' '%s'", path, disk, disk, disk);
    close(lock);
}

static int do_dd(int argc, char **argv) {
    const char *in = NULL, *of = NULL;
    long bs = 512, count = -1, skip = 0;
    int save = 0;
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "if=", 3)) in = argv[i] + 3;
        else if (!strncmp(argv[i], "of=", 3)) of = argv[i] + 3;
        else if (!strncmp(argv[i], "bs=", 3)) bs = atol(argv[i] + 3);
        else if (!strncmp(argv[i], "count=", 6)) count = atol(argv[i] + 6);
        else if (!strncmp(argv[i], "skip=", 5)) skip = atol(argv[i] + 5);
        else if (!strcmp(argv[i], "conv=fsync") && access(wpath("no-dd-fsync"), F_OK) != 0) save = 1;
        else return 1;
    }
    char *b = malloc((size_t)bs);
    int fd = in ? open(in, O_RDONLY) : -1, out = of ? open(of, O_WRONLY | O_CREAT | O_TRUNC, 0644) : 1;
    if (!b || out < 0 || fd < 0 || lseek(fd, skip * bs, SEEK_SET) < 0) return 1;
    for (ssize_t n; count != 0 && (n = read(fd, b, (size_t)bs)) > 0; count--)
        if (write(out, b, (size_t)n) != n) return 1;
    if (save) write_through(out);
    return 0;
}

/* After drop_caches a look at /contents shows what really is on the disk. */
static void reread(void) {
    char b[16], c[700];
    snprintf(c, sizeof c, "%s/contents", R);
    if (get(wpath("r/proc/sys/vm/drop_caches"), b, sizeof b) != 0 || strcmp(b, "3") != 0 || !mounted(c)) return;
    put(wpath("r/proc/sys/vm/drop_caches"), "w", "%s", "");
    sh("chmod -R u+w '%s'; cd '%s' && find . -mindepth 1 -maxdepth 1 -exec rm -rf {} + ; cp -R '%s/disk/p29/.' '%s/'", c, c, W, c);
}

/* bootlog.sh may outlive its time limit, but never the moment WHEN. */
static void no_log_job(const char *when) {
    struct proc p[MAXP];
    int n = session(p, MAXP), pid = get_int(wpath("run/bootlog.pid"), 0);
    for (int i = 0; pid && i < n; i++)
        if (p[i].pid == pid && pid != getpid() && p[i].st != 'Z') event("LOG JOB still running at %s", when);
}

/* Files that our processes have open below DIR, their current folder included. */
static int look_open(const char *dir, const char *to) {
    struct proc p[MAXP];
    int n = session(p, MAXP);
#ifdef __APPLE__
    char pids[8 * MAXP] = "";
    for (int i = 0; i < n; i++)
        if (p[i].pid != getpid()) snprintf(pids + strlen(pids), sizeof pids - strlen(pids), "%s%d", *pids ? "," : "", p[i].pid);
    sh("lsof -n -P -w -F pn -p %s | awk '/^p/ {p = substr($0, 2)} /^n/ {print \"open\", p, substr($0, 2)}' |"
       " grep -F '%s/' | sort -u > '%s/%s'", pids, dir, W, to);
#else
    put(wpath(to), "w", "%s", "");
    for (int i = 0; i < n; i++)
        if (p[i].pid != getpid())
            sh("for f in /proc/%d/fd/* /proc/%d/cwd; do readlink \"$f\"; done | grep -F '%s/' | sort -u | sed 's/^/open %d /' >> '%s/%s'",
               p[i].pid, p[i].pid, dir, p[i].pid, W, to);
#endif
    return n;
}

/* Two looks: a job of S00b-a55log has a file open for a moment, which is fine. */
static int open_files(const char *dir) {
    look_open(dir, "open.1");
    fsleep(1);
    put(wpath("open"), "a", "looked at %d\n", look_open(dir, "open.2"));
    sh("grep -xFf '%s/open.1' '%s/open.2' >> '%s/open'", W, W, W);
    return 0;
}

static int umount_one(const char *dst) {
    if (!mounted(dst)) return 1;
    const char *v = vis(dst);
    if ((!strcmp(v, "/contents") || !strcmp(v, "/data")) && folder_busy(v, 0)) { event("BUSY umount %s", v); return 1; }
    if (!strcmp(v, "/contents")) { no_log_job("umount /contents"); writeback(); }
    /* Drop the last matching line, the most recent mount. */
    sh("awk -v d='%s' '{l[NR]=$0; if ($2==d) k=NR} END {for(i=1;i<=NR;i++) if(i!=k) print l[i]}' "
       "'%s/mounts' > '%s/mounts.%d' && cat '%s/mounts.%d' > '%s/mounts'; rm -f '%s/mounts.%d'",
       dst, W, W, (int)getpid(), W, (int)getpid(), W, W, (int)getpid());
    if (!strcmp(v, "/dev"))
        sh("cd '%s' && find . -mindepth 1 ! -name null ! -name kmsg -exec rm -rf {} + ", dst);
    else if (strncmp(v, "/newroot/", 9) != 0)
        sh("chmod -R u+w '%s'; cd '%s' && find . -mindepth 1 -maxdepth 1 -exec rm -rf {} +", dst, dst);
    return 0;
}

/* --- faults ---------------------------------------------------------------- */

/* Has it been less than N simulated seconds since the first call of this kind? */
static int too_early(const char *key, int seconds) {
    char path[1200];
    struct timespec ts;
    const char *e = getenv("FAKE_SECOND");
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int now = (int)(ts.tv_sec % 1000000 * 1000 + ts.tv_nsec / 1000000);
    snprintf(path, sizeof path, "%s/run/first.%s", W, key);
    int first = get_int(path, -1);
    if (first < 0) put(path, "w", "%d\n", first = now);
    return now - first < seconds * 1000 * (e ? atof(e) : 0.04);
}

/* Returns the action for this call or NULL.  Counts calls per boot. */
static const char *fault(const char *applet, const char *target) {
    static char act[100];
    char l[400], b[32], a[32], t[200], nth[16], cnt[1200];
    char key[200];
    snprintf(key, sizeof key, "count.%s.%s", applet, target);
    for (char *p = key; *p; p++) if (*p == '/') *p = '_';
    snprintf(cnt, sizeof cnt, "%s/run/%s", W, key);
    int n = get_int(cnt, 0) + 1, hit = 0;
    put(cnt, "w", "%d\n", n);
    FILE *f = fopen(wpath("faults"), "r");
    const char *boot = getenv("FAKE_BOOT") ? getenv("FAKE_BOOT") : "0";
    while (f && !hit && fgets(l, sizeof l, f)) {
        if (sscanf(l, "%31s %31s %199s %15s %99s", b, a, t, nth, act) != 5) continue;
        hit = (!strcmp(b, "*") || !strcmp(b, boot)) && !strcmp(a, applet) &&
              (!strcmp(t, "*") || !strcmp(t, target)) &&
              (!strcmp(nth, "*") || atoi(nth) == n || (strchr(nth, '+') && n > atoi(nth)));
    }
    if (f) fclose(f);
    if (hit && !strncmp(act, "late", 4)) return too_early(key, atoi(act + 4)) ? "fail" : NULL;
    return hit ? act : NULL;
}

static void wait_for_event(const char *what) {
    char want[120], l[1500];
    snprintf(want, sizeof want, "%s %s", getenv("FAKE_BOOT") ? getenv("FAKE_BOOT") : "?", what);
    for (char *p = want; *p; p++) if (*p == '_') *p = ' ';
    for (;; usleep(5000)) {
        FILE *f = fopen(wpath("events"), "r");
        int seen = 0;
        while (f && !seen && fgets(l, sizeof l, f)) seen = !strncmp(l, want, strlen(want));
        if (f) fclose(f);
        if (seen) return;
    }
}

/* --- parts played by other programs ----------------------------------------- */

static void snapshot(const char *what) {
    struct proc p[MAXP];
    int n = session(p, MAXP), init = get_int(wpath("initpid"), 0), others = 0, stuck_n = 0;
    char cwd[900] = "?", panic[32], l[1500];
    for (int i = 0; i < n; i++) {
        if (p[i].pid == getpid() || p[i].st == 'Z') continue;
        if (in_file(wpath("stuck"), p[i].pid)) stuck_n++;
        else others++;
    }
    if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
    get(wpath("panic"), panic, sizeof panic);
    const char *path = wpath("state");
    put(path, "w", "what=%s\npid1=%s\nprocesses=%d\ncwd=%s\npanic=%s\n", what,
        getpid() == init ? "yes" : "no", others, vis(cwd), panic);
    put(wpath("state.stuck"), "w", "%d\n", stuck_n);
    /* The root may be spelled differently (/tmp, /private/tmp on macOS). */
    char real[PATH_MAX]; /* realpath() wants all of it, whatever the length */
    if (realpath(R, real) && !strcmp(cwd, real)) sh("sed 's|^cwd=.*|cwd=/|' '%s' > '%s.n' && mv '%s.n' '%s'", path, path, path, path);
    sigset_t m;
    sigprocmask(SIG_BLOCK, NULL, &m);
    for (int s = 1; s < 32; s++) {
        struct sigaction sa;
        if (s == SIGKILL || s == SIGSTOP || sigaction(s, NULL, &sa) != 0) continue;
        if (sa.sa_handler == SIG_IGN) put(path, "a", "ignored=%d\n", s);
        if (sigismember(&m, s) == 1) put(path, "a", "blocked=%d\n", s);
    }
    FILE *f = fopen(wpath("mounts"), "r");
    while (f && fgets(l, sizeof l, f)) {
        char s[700], d[700];
        if (sscanf(l, "%699s %699s", s, d) == 2) put(path, "a", "mount=%s\n", vis(d));
    }
    if (f) fclose(f);
}

/* The words of FAKE_W/bootui.<boot> or FAKE_W/bootui, see the test script. */
static int play_bootui(void) {
    char name[64], words[1000], contents[700];
    snprintf(name, sizeof name, "bootui.%s", getenv("FAKE_BOOT"));
    if (get(wpath(name), words, sizeof words) != 0) get(wpath("bootui"), words, sizeof words);
    snprintf(contents, sizeof contents, "%s/contents", R);
    event("bootui start");
    int beat = 0, refused = 0, init = get_int(wpath("initpid"), 0);
    /* Tells the test that the process watching PID 1 was really running. */
    struct proc ps[MAXP];
    int nps = session(ps, MAXP), dog = get_int(wpath("r/tmp/watchdog.pid"), 0);
    for (int i = 0; i < nps; i++)
        if (dog && ps[i].pid == dog) put(wpath("watchdog-seen"), "w", "%d\n", dog);
    char *save, *w = strtok_r(words, " \n", &save);
#define ARG() strtok_r(NULL, " \n", &save)
    for (; w; w = ARG()) {
        if (!strcmp(w, "frames")) {
            for (int n = 2 * atoi(ARG()); n > 0; n--) {
                put(wpath("r/tmp/bootui.alive"), "w", "%d\n", ++beat);
                fsleep(0.5);
            }
        } else if (!strcmp(w, "silent")) {
            fsleep(atoi(ARG()));
        } else if (!strcmp(w, "hang")) {
            event("bootui hang");
            stuck();
        } else if (!strcmp(w, "choose")) {
            char *c = ARG();
            event("bootui choose %s", c);
            put(wpath("r/tmp/boot.choice"), "w", "%s\n", c);
        } else if (!strcmp(w, "exit")) {
            return atoi(ARG());
        } else if (!strcmp(w, "crash")) {
            signal(SIGSEGV, SIG_DFL);
            raise(SIGSEGV);
        } else if (!strcmp(w, "ums-on")) {
            put(wpath("r/tmp/bootui.ums"), "w", "on\n");
            /* init is using /contents: wait 12 s, then do without UMS. */
            for (int n = 0; n < 120 && access(wpath("r/tmp/init.contents"), F_OK) == 0; n++) fsleep(0.1);
            if (access(wpath("r/tmp/init.contents"), F_OK) == 0) {
                unlink(wpath("r/tmp/bootui.ums"));
                event("ums refused");
                refused = 1;
                continue;
            }
            no_log_job("ums on");
            unlink(wpath("r/tmp/marker.ok"));
            umount_one(contents);
            usb_share();
            event("ums on");
        } else if (refused && !strncmp(w, "ums-", 4)) {
            if (!strcmp(w, "ums-stopping")) ARG();
        } else if (!strcmp(w, "ums-stopping")) {
            put(wpath("r/tmp/bootui.ums"), "w", "stopping\n");
            event("ums stopping");
            fsleep(atoi(ARG()));
        } else if (!strcmp(w, "ums-off")) {
            event("ums off");
            put(wpath("usb/enable"), "w", "0\n");
            put(wpath("usb/lun"), "w", "\n");
            put(wpath("usb/lun2"), "w", "\n");
            sh("cp -R '%s/disk/p29/.' '%s/'", W, contents);
            add_mount("/dev/block/mmcblk0p29", contents, "vfat", "");
            unlink(wpath("r/tmp/bootui.ums"));
        } else if (!strcmp(w, "usb-left-on")) { /* bootui took it for switched off */
            usb_share();
            event("usb left on");
        } else if (!strcmp(w, "host-deletes-marker")) {
            unlink(wpath("disk/p29/musicOS/boot.menu"));
        } else if (!strcmp(w, "stop-init")) {
            event("init stopped");
            kill(init, SIGSTOP);
        } else if (!strcmp(w, "kill-init")) {
            event("init killed");
            kill(init, SIGKILL);
        } else if (!strcmp(w, "power-cut")) {
            outcome("power-cut");
            forever();
        } else {
            event("bootui: unknown word %s", w);
            return 99;
        }
    }
    return 0;
}

/* --- one power-on ----------------------------------------------------------- */

static int launch(int argc, char **argv) {
    if (argc < 4) return 2; /* launch CAP_SECONDS SHELL... SCRIPT */
    double cap = atof(argv[1]) * atof(getenv("FAKE_SECOND") ? getenv("FAKE_SECOND") : "0.04");
    pid_t c = fork();
    if (c < 0) return 2;
    if (c == 0) {
        setsid();
        if (getuid() == 0) { /* root would ignore a read-only /contents */
            if (setgroups(0, NULL) != 0 || setgid(NOBODY) != 0 || setuid(NOBODY) != 0) _exit(126);
        }
        put(wpath("initpid"), "w", "%d\n", (int)getpid());
        int in = open("/dev/null", O_RDONLY), out = open(wpath("console"), O_WRONLY | O_CREAT | O_APPEND, 0644);
        dup2(in, 0); dup2(out, 1); dup2(out, 2);
        if (in > 2) close(in);
        if (out > 2) close(out);
        if (chdir(R) != 0) _exit(126);
        /* The kernel starts PID 1 with every signal at its default.  Whoever
         * runs the test may ignore some (nohup, a job in the background), exec
         * hands that on, and no shell can undo what it was started with. */
        for (int s = 1; s < NSIG; s++)
            if (s != SIGKILL && s != SIGSTOP) signal(s, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execv(argv[2], argv + 2);
        _exit(126);
    }
    char res[64] = "", b[64];
    struct timespec t0, t, step = {0, 4000000};
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        int st;
        if (get(wpath("outcome"), res, sizeof res) == 0 && res[0]) break;
        if (get(wpath("sysrq"), b, sizeof b) == 0 && strchr(b, 'b') &&
            access(wpath("sysrq-broken"), F_OK) != 0) {
            if (usb_on()) event("usb on at sysrq");
            strcpy(res, "sysrq");
            break;
        }
        if (waitpid(c, &st, WNOHANG) == c) {
            /* PID 1 ended: a kernel panic, which reboots only if asked to. */
            c = 0;
            if (get(wpath("outcome"), res, sizeof res) == 0 && res[0]) break;
            strcpy(res, get_int(wpath("panic"), 0) > 0 ? "panic" : "dead");
            break;
        }
        clock_gettime(CLOCK_MONOTONIC, &t);
        if (t.tv_sec - t0.tv_sec + (t.tv_nsec - t0.tv_nsec) / 1e9 > cap) { strcpy(res, "hang"); break; }
        nanosleep(&step, NULL);
    }
    /* Power off: end the whole session, but only that. */
    pid_t sid = get_int(wpath("initpid"), 0);
    for (int round = 0; sid > 1 && round < 200; round++) {
        int left = 0;
#ifdef __APPLE__
        int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
        size_t len = 0;
        sysctl(mib, 3, NULL, &len, NULL, 0);
        len += 100 * sizeof(struct kinfo_proc);
        struct kinfo_proc *k = malloc(len);
        if (k && sysctl(mib, 3, k, &len, NULL, 0) == 0)
            for (size_t i = 0; i < len / sizeof *k; i++) {
                int pid = k[i].kp_proc.p_pid;
                if (pid > 1 && k[i].kp_proc.p_stat != SZOMB && getsid(pid) == sid) { left++; kill(pid, SIGKILL); }
            }
        free(k);
#else
        DIR *d = opendir("/proc");
        struct dirent *e;
        while (d && (e = readdir(d))) {
            int pid = atoi(e->d_name);
            if (pid > 1 && pid != getpid() && getsid(pid) == sid) {
                char p[300], s[1024], *q;
                snprintf(p, sizeof p, "/proc/%d/stat", pid);
                if (get(p, s, sizeof s) == 0 && (q = strrchr(s, ')')) && q[2] == 'Z') continue;
                left++;
                kill(pid, SIGKILL);
            }
        }
        if (d) closedir(d);
#endif
        if (c > 0 && waitpid(c, NULL, WNOHANG) == c) c = 0;
        if (!left) break;
        nanosleep(&step, NULL);
    }
    puts(res);
    return 0;
}

/* --- applets ----------------------------------------------------------------- */

static const char *last_arg(int argc, char **argv) {
    return argc > 1 ? vis(argv[argc - 1]) : "-";
}

static int host_tool(char **argv) {
    static const char *ok[] = {
        "cat", "tr", "grep", "mkdir", "rm", "rmdir", "chmod", "ls", "echo", "cp", "mv", "ln",
        "tail", "head", "touch", "date", "printf", "sed", "awk", "cut", "wc", "sort", "uniq",
        "true", "false", "test", "[", "basename", "dirname", "cmp", "find", "expr", "seq",
        "id", "readlink", NULL};
    for (int i = 0; ok[i]; i++) {
        if (strcmp(ok[i], argv[0]) != 0) continue;
        setenv("PATH", "/usr/bin:/bin:/usr/sbin:/sbin", 1);
        execvp(argv[0], argv);
        return 127;
    }
    event("UNMODELLED %s", argv[0]);
    fprintf(stderr, "fake busybox: applet not modelled: %s\n", argv[0]);
    return 127;
}

static int applet(int argc, char **argv) {
    const char *a = argv[0], *act;
    char tgt[300];
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    put(wpath("run/calls"), "a", "%.0f %s %d\n", ((double)(now.tv_sec % 1000000) * 1000 + now.tv_nsec / 1e6) /
        atof(getenv("FAKE_SECOND") ? getenv("FAKE_SECOND") : "0.04"), a, (int)getppid());
    snprintf(tgt, sizeof tgt, "%s", last_arg(argc, argv));
    if (!strcmp(a, "sh") || !strcmp(a, "ash")) {
        if (argc > 2 && strstr(argv[1], "/bootlog.sh")) {
            no_log_job("the start of another one");
            put(wpath("run/bootlog.pid"), "w", "%d\n", (int)getpid());
            event("bootlog %s", argv[2]);
        }
        /* FAKE_SH is the shell under test, possibly "busybox ash". */
        char *s = strdup(getenv("FAKE_SH") ? getenv("FAKE_SH") : "/bin/sh"), *nv[64];
        int n = 0;
        for (char *p = strtok(s, " "); p && n < 4; p = strtok(NULL, " ")) nv[n++] = p;
        for (int i = 1; i < argc && n < 63; i++) nv[n++] = argv[i];
        nv[n] = NULL;
        execv(nv[0], nv);
        return 127;
    }
    if (!strcmp(a, "sleep") || !strcmp(a, "usleep")) {
        double s = argc > 1 ? atof(argv[1]) : 0;
        if ((act = fault(a, tgt)) && !strcmp(act, "fail")) return 1;
        if (*a == 'u') s /= 1e6;
        char words[4096], *who = NULL;
        size_t len = command_line((int)getppid(), words, sizeof words - 1);
        for (size_t i = 0; i < len; i++) if (!words[i]) words[i] = ' ';
        words[len] = 0;
        if ((who = strstr(words, "/etc/init.d/"))) who = strtok(who + 12, " ");
        put(wpath("run/sleeps"), "a", "%d %.3f %s\n", (int)getppid(), s, who ? who : "-");
        fsleep(s);
        usb_let_go();
        refresh_proc();
        return 0;
    }
    if (!strcmp(a, "kill")) return do_kill(argc, argv);
    if (!strcmp(a, "insmod")) {
        for (int i = 1; i < argc; i++)
            if (strstr(argv[i], ".ko")) {
                const char *s = strrchr(argv[i], '/');
                snprintf(tgt, sizeof tgt, "%s", s ? s + 1 : argv[i]);
            }
    }
    if (!strcmp(a, "sync") || !strcmp(a, "reboot") || !strcmp(a, "poweroff") ||
        !strcmp(a, "losetup") || !strcmp(a, "switch_root") || !strcmp(a, "dmesg"))
        strcpy(tgt, "-");
    int busy = !strcmp(a, "echo") || !strcmp(a, "cat") || !strcmp(a, "grep") || !strcmp(a, "tr") ||
               !strcmp(a, "date") || !strcmp(a, "mknod") || !strcmp(a, "chmod");
    /* How it was mounted or loaded: -o OPTIONS, -r, module parameters. */
    char how[200] = "";
    for (int i = 1; i < argc; i++) {
        const char *h = NULL;
        if (!strcmp(a, "mount") && !strcmp(argv[i], "-o") && i + 1 < argc) h = argv[i + 1];
        else if (!strcmp(a, "losetup") && argv[i][0] == '-') h = argv[i];
        else if (!strcmp(a, "insmod") && strchr(argv[i], '=')) h = argv[i];
        if (h) snprintf(how + strlen(how), sizeof how - strlen(how), " %s", h);
    }
    if (!busy) event("%s %s%s", a, tgt, how);

    int n_umount = !strcmp(a, "umount");
    if (!n_umount && !busy) {
        act = fault(a, tgt);
        if (act && !strcmp(act, "hang")) stuck();
        if (act && !strcmp(act, "fail")) return 1;
        if (act && !strcmp(act, "ignore")) return 0;
        if (act && !strncmp(act, "slow", 4)) fsleep(atof(act + 4));
        if (act && !strncmp(act, "until:", 6)) wait_for_event(act + 6);
    }
    if (n_umount) {
        int rc = 0;
        for (int i = 1; i < argc; i++) {
            if (argv[i][0] == '-') continue;
            act = fault(a, vis(argv[i]));
            if (act && !strcmp(act, "hang")) stuck();
            if (act && !strcmp(act, "fail")) { rc = 1; continue; }
            if (umount_one(argv[i]) != 0) rc = 1;
        }
        refresh_proc();
        return rc;
    }
    if (!strcmp(a, "mount")) return do_mount(argc, argv);
    if (!strcmp(a, "mountpoint")) return !mounted(argv[argc - 1]);
    if (!strcmp(a, "note")) return 0; /* a mark in events, for the test */
    if (!strcmp(a, "openfiles")) return open_files(argv[argc - 1]);
    if (!strcmp(a, "ls")) reread();
    /* From S00musicos.  The image for /data stays small, it gets copied a lot. */
    if (!strcmp(a, "truncate")) { put(argv[argc - 1], "a", "data\n"); return 0; }
    if (!strcmp(a, "ip") || !strcmp(a, "hostname") || !strcmp(a, "mkfs.ext4")) return 0;
    if (!strcmp(a, "sync")) { writeback(); return 0; }
    if (!strcmp(a, "insmod")) {
        event("loaded %s", tgt);
        put(wpath("run/dmesg"), "a", "<6>[    3.000000] %s: probe\n", tgt);
        return 0;
    }
    if (!strcmp(a, "mknod")) {
        if (argc > 1 && access(argv[argc > 4 ? argc - 4 : 1], F_OK) != 0)
            put(argv[argc > 4 ? argc - 4 : 1], "a", "%s", "");
        return 0;
    }
    if (!strcmp(a, "losetup") && argc > 1 && strstr(argv[argc - 1 - (argc > 2 && argv[1][0] != '-')], "loop1")) return 0;
    if (!strcmp(a, "losetup")) {
        if (argc > 1 && !strcmp(argv[1], "-d")) { unlink(wpath("loop")); return 0; }
        if (access(argv[argc - 1], R_OK) != 0) return 1;
        put(wpath("loop"), "w", "%s\n", argv[argc - 1]);
        return 0;
    }
    if (!strcmp(a, "reboot") || !strcmp(a, "poweroff")) {
        int force = 0, nosync = 0;
        for (int i = 1; i < argc; i++) {
            force |= argv[i][0] == '-' && strchr(argv[i], 'f') != NULL;
            nosync |= argv[i][0] == '-' && strchr(argv[i], 'n') != NULL;
        }
        if (!force) return 0; /* only signals init, which does not listen */
        if (!nosync) {
            act = fault("sync", "-");
            if (act && !strcmp(act, "hang")) stuck();
            writeback();
        }
        outcome(*a == 'r' ? "reboot" : "poweroff");
        forever();
    }
    if (!strcmp(a, "switch_root")) {
        if (getpid() != get_int(wpath("initpid"), 0) || argc < 3) return 1;
        char p[900];
        snprintf(p, sizeof p, "%s%s", argv[1], vis(argv[2]));
        if (access(p, X_OK) != 0) return 1;
        snapshot("switch_root");
        outcome("switch_root");
        forever();
    }
    if (!strcmp(a, "dmesg")) {
        char more[1300];
        snprintf(more, sizeof more, "%s", wpath("run/dmesg"));
        if (access(wpath("run/wrapped"), F_OK) == 0) return sh("cat '%s'", more) != 0;
        /* The authors' key log greps for "key" and so catches this line. */
        puts("<5>[    0.000000] Kernel command line: androidboot.serialno=TESTUNIT0123 "
             "androidboot.bootreason=power_key");
        puts("<6>[    1.000000] wm_key: probe");
        puts("<6>[    2.000000] key store: unit TESTUNIT0123"); /* not called a serial number */
        puts("<6>[    2.100000] wlan0: address 02:00:5e:10:0a:fF, gateway 192.0.2.17, 2001:db8::17");
        fflush(stdout);
        sh("cat '%s' 2>/dev/null", more);
        return 0;
    }
    if (!strcmp(a, "dd")) {
        if (access(wpath("no-dd"), F_OK) != 0) return do_dd(argc, argv);
        fprintf(stderr, "dd: applet not found\n");
        return 127;
    }
    if (!strcmp(a, "df")) { /* breaks the line after a long name, as busybox does */
        char mode[32];
        get(wpath("p29mode"), mode, sizeof mode);
        printf("Filesystem           1K-blocks      Used Available Use%% Mounted on\n"
               "/dev/block/mmcblk0p29\n                      15000000   5000000 %9d  34%% %s\n",
               !strcmp(mode, "full") || !mounted(argv[argc - 1]) ? 0 : get_int(wpath("free"), 1000000), vis(argv[argc - 1]));
        return 0;
    }
    if (!strcmp(a, "lsmod")) return 0;
    if (!strcmp(a, "killall")) return 0; /* from musicos-shutdown, which finds nothing */
    if (!strcmp(a, "pgrep")) return 1;
    if (!strcmp(a, "chown") || !strcmp(a, "chgrp")) return 0;
    return host_tool(argv);
}

int main(int argc, char **argv) {
    const char *me = strrchr(argv[0], '/');
    me = me ? me + 1 : argv[0];
    W = getenv("FAKE_W");
    if (!W || W[0] != '/') {
        fprintf(stderr, "%s: only runs inside boot-fallback-test.sh\n", me);
        return 126;
    }
    snprintf(R, sizeof R, "%s/r", W);
    if (!strcmp(me, "fake") && argc > 1 && !strcmp(argv[1], "usb-share")) { usb_share(); return 0; }
    if (!strcmp(me, "fake")) return argc > 1 && !strcmp(argv[1], "launch") ? launch(argc - 1, argv + 1) : 2;
    if (!strcmp(me, "busybox")) return argc > 1 ? applet(argc - 1, argv + 1) : 1;
    if (!strcmp(me, "init.real")) {
        snapshot("init.real");
        outcome("init.real");
        forever();
    }
    if (!strcmp(me, "bootui")) return play_bootui();
    if (!strcmp(me, "ueventd")) { event("ueventd start"); forever(); }
    if (!strcmp(me, "bootshow")) { event("bootshow"); return 0; }
    /* Called through a link such as /sbin/reboot, as in the musicOS rootfs. */
    argv[0] = (char *)me;
    return applet(argc, argv);
}
