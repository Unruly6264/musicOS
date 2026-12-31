/*
 * old-kernel - makes a new ARM kernel say "no such call" where 3.10 does.
 *
 *   old-kernel PROGRAM     filter, then PROGRAM in place of this one
 *   old-kernel             ask only: what do getrandom and statx say here?
 *
 * For scripts/a55-qemu.py: switch_root starts it before /sbin/init, and every
 * program inherits the filter.  The last call of 3.10 on ARM is 379; those from
 * 380 to 0xeffff give ENOSYS.  From 0xf0000 on they are private ones of ARM, such
 * as set_tls, which 3.10 has too.
 *
 * It is never in the image.  Without libc, so that any ARM compiler will do:
 *   cc -Os -marm -static -nostdlib -ffreestanding -fno-stack-protector
 */
#include <linux/filter.h>
#include <linux/seccomp.h>

#define SYS_exit 1
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_execve 11
#define SYS_prctl 172
#define SYS_getrandom 384
#define SYS_statx 397
#define SET_SECCOMP 22
#define AUDIT_ARM 0x40000028u
#define FIRST_NEW 380
#define FIRST_PRIVATE 0xf0000

static long call(long number, long a, long b, long c, long d, long e) {
    register long r7 __asm__("r7") = number;
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r3 __asm__("r3") = d;
    register long r4 __asm__("r4") = e;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4) : "memory");
    return r0;
}

static void put(int to, const char *text) {
    long n = 0;
    while (text[n]) n++;
    call(SYS_write, to, (long)text, n, 0, 0);
}

/* Only ENOSYS matters; anything else means that the kernel has the call. */
static void ask(int to, const char *when) {
    static char room[256] __attribute__((aligned(8)));
    static const struct { const char *name; long number; } calls[] = {
        {" getrandom=", SYS_getrandom}, {" statx=", SYS_statx}};
    for (int i = 0; i < 2; i++) {
        long r = i == 0 ? call(calls[i].number, (long)room, 8, 1, 0, 0)
                        : call(calls[i].number, -100, (long)"/", 0, 0x7ff, (long)room);
        put(to, when);
        put(to, calls[i].name);
        put(to, r == -38 ? "ENOSYS\n" : "there\n");
    }
}

static int filter(void) {
    static struct sock_filter rules[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 4), /* kind of computer */
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARM, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 0), /* number of the call */
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, FIRST_PRIVATE, 2, 0),
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, FIRST_NEW, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | 38),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    static struct sock_fprog all;
    all.len = sizeof(rules) / sizeof(rules[0]);
    all.filter = rules;
    return (int)call(SYS_prctl, SET_SECCOMP, SECCOMP_MODE_FILTER, (long)&all, 0, 0);
}

__attribute__((used, noreturn)) void begin(long *stack) {
    long argc = stack[0];
    char **argv = (char **)(stack + 1), **env = argv + argc + 1;
    if (argc < 2) {
        ask(1, "inside");
    } else {
        int to = (int)call(SYS_open, (long)"/dev/a55test", 1, 0, 0, 0);
        ask(to, "before");
        put(to, filter() == 0 ? "filter=on\n" : "filter=failed\n");
        ask(to, "after");
        call(SYS_close, to, 0, 0, 0, 0); /* the port opens only once at a time */
        call(SYS_execve, (long)argv[1], (long)(argv + 1), (long)env, 0, 0);
    }
    call(SYS_exit, 0, 0, 0, 0, 0);
    for (;;) {}
}

__asm__(".globl _start\n_start:\n mov r0, sp\n bic sp, sp, #7\n b begin\n");
