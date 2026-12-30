#!/usr/bin/env python3
"""kernel-310-check.py - would the programs of the NW-A55 image start on Linux 3.10?

    kernel-310-check.py --tree FOLDER --list FILE --report FILE [--exceptions FILE]

FOLDER is the unpacked image, FILE its list, both from image-guard.py.  Looks at
every ARM program and library, runs none:

- made for a newer kernel than 3.10 (the note glibc reads at the start), or a
  program that does not say: an error, whoever made it
- our own programs: a system call that 3.10 does not have is an error, unless
  kernel-310-exceptions.txt says what happens instead.  An exception that fits
  nothing is an error as well
- other programs and libraries: such calls are in the report, first those that
  NW-A55 starts.  glibc tries many new calls and falls back by itself

Found are functions of glibc, their names as text (dlsym), and numbers given to
svc or syscall().  Not found: new flags of old calls, numbers worked out while
running (the report counts them as "not determined", or as "perhaps" where the
bytes may also be something else than a call) and what Sony left out of its kernel.

Exit status: 0 good, 1 errors, 2 the check could not run.
"""
from __future__ import annotations

import argparse
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import arm_elf  # noqa: E402

KERNEL = (3, 10, 0)
OWN = ("musicos-player", "musicos-webd")
# arch/arm/kernel/calls.S of Sony's 3.10.26 ends with 379, finit_module.  The
# private calls of ARM (cacheflush, set_tls) are far above.
LAST, PRIVATE = 379, 0xf0000
NUMBERS = dict(enumerate("""sched_setattr sched_getattr renameat2 seccomp getrandom memfd_create bpf execveat
 userfaultfd membarrier mlock2 copy_file_range preadv2 pwritev2 pkey_mprotect pkey_alloc pkey_free statx rseq
 io_pgetevents migrate_pages kexec_file_load""".split(), 380))
NUMBERS.update(enumerate("""clock_gettime64 clock_settime64 clock_adjtime64 clock_getres_time64 clock_nanosleep_time64
 timer_gettime64 timer_settime64 timerfd_gettime64 timerfd_settime64 utimensat_time64 pselect6_time64 ppoll_time64
 - io_pgetevents_time64 recvmmsg_time64 mq_timedsend_time64 mq_timedreceive_time64 semtimedop_time64
 rt_sigtimedwait_time64 futex_time64 sched_rr_get_interval_time64 pidfd_send_signal io_uring_setup io_uring_enter
 io_uring_register open_tree move_mount fsopen fsconfig fsmount fspick pidfd_open clone3 close_range openat2
 pidfd_getfd faccessat2 process_madvise epoll_pwait2 mount_setattr quotactl_fd landlock_create_ruleset
 landlock_add_rule landlock_restrict_self - process_mrelease futex_waitv set_mempolicy_home_node cachestat
 fchmodat2""".split(), 403))
# Functions of glibc that are nothing without the new call.  Not here: those that
# do the same another way on an old kernel (arc4random, closefrom, posix_spawn,
# fexecve, everything with 64 bit time).
FUNCTIONS = {f: f for f in """sched_setattr sched_getattr renameat2 getrandom memfd_create execveat mlock2
 copy_file_range preadv2 pwritev2 pkey_mprotect pkey_alloc pkey_free statx pidfd_send_signal open_tree move_mount
 fsopen fsconfig fsmount fspick pidfd_open close_range openat2 pidfd_getfd process_madvise epoll_pwait2
 mount_setattr process_mrelease""".split()}
FUNCTIONS.update(getentropy="getrandom", preadv64v2="preadv2", pwritev64v2="pwritev2", pidfd_spawn="clone3",
                 pidfd_spawnp="clone3")
# Rust puts texts next to each other, so what is before it does not matter.
TEXT = re.compile(rb"(" + b"|".join(sorted((f.encode() for f in FUNCTIONS), key=len, reverse=True)) + rb")\0")
WORD = re.compile(r"[A-Za-z0-9_.+-]+")


def read(path):
    with open(path, "rb") as f:
        return f.read()


def version(numbers):
    return ".".join(map(str, numbers))


def number_name(n):
    name = NUMBERS.get(n, "-")
    return name if name != "-" else "number %d" % n


class Program:
    def __init__(self, path, package, data):
        self.path, self.package, self.name = path, package, os.path.basename(path)
        self.own = package in OWN
        self.elf = arm_elf.Elf(data)
        self.new = {}                   # system call -> how it was found
        self.unclear = self.known = self.maybe = 0
        for name, how in self.elf.imports.items():
            if name in FUNCTIONS:
                self.add(FUNCTIONS[name], how + " " + name)
        for section in self.elf.sections:
            if section.type == arm_elf.SHT_PROGBITS:        # not the names of symbols
                for name in sorted(set(TEXT.findall(section.data))):
                    self.add(FUNCTIONS[name.decode()], "text " + name.decode())
        for address, how, values in self.elf.calls():
            if how == "svc?":
                self.maybe += 1
            elif None in values:
                self.unclear += 1
            else:
                self.known += 1
            for n in sorted(v for v in values if v is not None):
                if LAST < n < PRIVATE:
                    self.add(number_name(n), "%s %d at 0x%x" % (how, n, address))

    def add(self, name, how):
        self.new.setdefault(name, []).append(how)

    def says(self):
        return "; ".join("%s (%s)" % (name, ", ".join(how[:3]) + (", ..." if len(how) > 3 else ""))
                         for name, how in sorted(self.new.items()))


def read_list(path):
    """path in the image -> (sum or link, origin)"""
    found = {}
    with open(path, encoding="utf-8", errors="surrogateescape") as f:
        for line in f.read().splitlines():
            field = line.split("\t")
            if len(field) != 6 or not field[5].startswith("/"):
                raise RuntimeError("%s: %r" % (path, line))
            found[field[5]] = (field[0], field[4], field[1])
    return found


def exceptions(path):
    found = {}
    for number, line in enumerate(read(path).decode().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        field = [f.strip() for f in line.split("|")]
        where = field[2].split(": ", 1) if len(field) == 4 else []
        if len(field) != 4 or not all(field) or len(where) != 2:
            raise RuntimeError("%s:%d: not program | system call | file: text | instead" % (path, number))
        if (field[0], field[1]) in found:
            raise RuntimeError("%s:%d: twice" % (path, number))
        source = os.path.join(ROOT, where[0])
        if not os.path.isfile(source) or where[1] not in read(source).decode():
            raise RuntimeError("%s:%d: %s does not say %r" % (path, number, where[0], where[1]))
        found[field[0], field[1]] = field[3]
    return found


def started(programs, listed, tree):
    """What NW-A55 starts, as far as names tell: our programs, busybox, every
    program named in a script of the image, and the libraries of all these."""
    words = set()
    for path, (_, _, mode) in listed.items():
        if mode.startswith("10") and path.split("/")[1] in ("etc", "usr", "bin", "sbin"):
            data = read(tree + path)
            if data[:2] == b"#!" or path.startswith("/etc/init.d/"):
                words |= set(WORD.findall(data.decode("latin-1")))
    by_name = {}
    for p in programs:
        by_name.setdefault(p.name, []).append(p)
    for path, (target, _, _) in listed.items():
        if target.startswith("-> "):
            by_name.setdefault(os.path.basename(path), []).extend(by_name.get(os.path.basename(target[3:]), []))
    todo = [p for p in programs if p.own or p.name == "busybox"]
    todo += [p for w in words for p in by_name.get(w, []) if p.elf.program]
    seen = set()
    while todo:
        p = todo.pop()
        if p.path not in seen:
            seen.add(p.path)
            todo += [q for library in p.elf.libraries for q in by_name.get(library, [])]
    return seen


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tree", required=True)
    ap.add_argument("--list", required=True)
    ap.add_argument("--report", required=True)
    ap.add_argument("--exceptions", default=os.path.join(HERE, "kernel-310-exceptions.txt"))
    args = ap.parse_args()

    listed, allowed = read_list(args.list), exceptions(args.exceptions)
    programs, errors, used = [], [], set()
    for path, (_, package, mode) in sorted(listed.items()):
        if not mode.startswith("10"):
            continue
        data = read(args.tree + path)
        if data[:4] != b"\x7fELF":
            continue
        try:
            programs.append(Program(path, package, data))
        except arm_elf.ElfError as e:
            errors.append("%s: cannot be read: %s" % (path, e))
    if not any(p.own for p in programs):
        raise RuntimeError("none of our own programs in %s" % args.tree)

    on_a55 = started(programs, listed, args.tree)
    lines, silent = [], []
    for p in programs:
        kernel = p.elf.kernel
        if kernel is None:
            if p.elf.program:
                errors.append("%s: does not say for which kernel it is" % p.path)
            else:
                silent.append(p.path)
        elif kernel > KERNEL:
            errors.append("%s: made for Linux %s or newer" % (p.path, version(kernel)))
        if p.own:
            for name in sorted(p.new):
                if (p.name, name) in allowed:
                    used.add((p.name, name))
                else:
                    errors.append("%s: %s is newer than 3.10 (%s)" % (p.path, name, ", ".join(p.new[name][:3])))
    for program, name in sorted(set(allowed) - used):
        errors.append("kernel-310-exceptions.txt: %s does not contain %s" % (program, name))

    def table(title, chosen, always=False):
        lines.append("--- %s" % title)
        for p in chosen:
            if always or p.new or p.unclear:
                lines.append("%s [%s] Linux %s, calls: %d known, %d not determined, %d perhaps%s" % (
                    p.path, p.package, version(p.elf.kernel) if p.elf.kernel else "?", p.known, p.unclear, p.maybe,
                    ", newer: " + p.says() if p.new else ""))
    table("our own programs", [p for p in programs if p.own], True)
    table("others that NW-A55 starts, with newer or unclear calls", [p for p in programs if not p.own and p.path in on_a55])
    table("others that nothing on NW-A55 starts", [p for p in programs if not p.own and p.path not in on_a55])
    lines.append("--- exceptions")
    lines += ["%s, %s: %s" % (program, name, allowed[program, name]) for program, name in sorted(used)]
    lines.append("--- libraries that do not say for which kernel they are: %d" % len(silent))
    lines += silent
    lines.append("--- errors: %d" % len(errors))
    lines += errors
    with open(args.report, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write("\n".join(lines) + "\n")
    if errors:
        print("BLOCKED by kernel-310-check.py: %d reason(s)" % len(errors), file=sys.stderr)
        for e in errors:
            print("  " + e, file=sys.stderr)
        return 1
    print("kernel-310-check: OK (%d programs and libraries, %d of them ours)" % (len(programs), sum(p.own for p in programs)))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:                        # fail closed
        print("kernel-310-check.py: cannot check, refusing: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
        sys.exit(2)
