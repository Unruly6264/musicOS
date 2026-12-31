#!/usr/bin/env python3
"""Tests scripts/kernel-310-check.py and arm_elf.py with made-up ARM programs:
for a newer kernel, with a forbidden function, name or number, with an exception
that fits nothing.  The programs are put together here, byte by byte.

With arm-linux-gnueabihf-gcc also real ones, in ARM and Thumb code.  Without it
that part fails, except on a Mac, where it is left out.

Known limit: a part of the deliberate mistakes in mutations.py for these two
files goes unnoticed, most of them rare forms of Thumb instructions in arm_elf.py.
The check is a help to find programs that cannot work, not a proof that the
others do: that takes the player itself.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import arm_elf  # noqa: E402

good = bad = 0
BASE = 0x10000


def check(label, ok, more=""):
    global good, bad
    if ok:
        good += 1
    else:
        bad += 1
        print("FAIL  %s\n      %s" % (label, str(more).strip().replace("\n", "\n      ")[:900]))


def words(*w):
    return struct.pack("<%dI" % len(w), *w)


def halves(*h):
    return struct.pack("<%dH" % len(h), *h)


def make(text=b"", imports=(), kernel=(3, 2, 0), needed=(), rodata=b"\0", interp=True, kind=3, plt=(), pointer=(),
         weak=(), system=0, versions=False, machine=40):
    """An ELF file.  Sections start at 0x1000 steps, address = BASE + place in the
    file.  plt: imported functions with a stub, in this order, 16 bytes each from
    BASE + 0x3000; .text is at BASE + 0x4000, the constants at BASE + 0x8000."""
    strings, at = b"\0", {}
    for name in list(imports) + list(needed):
        at[name] = len(strings)
        strings += name.encode() + b"\0"
    symbols = bytes(16) + b"".join(struct.pack("<3I2BH", at[n], 0, 0, (2 if n in weak else 1) << 4 | 2, 0, 0) for n in imports)
    dynamic = b"".join(struct.pack("<2I", 1, at[n]) for n in needed) + bytes(8)
    got = BASE + 0x7000
    rel = b"".join(struct.pack("<2I", got + 4 * i, (list(imports).index(n) + 1) << 8 | 22) for i, n in enumerate(plt))
    rel += b"".join(struct.pack("<2I", got + 0x100 + 4 * i, (list(imports).index(n) + 1) << 8 | 21) for i, n in enumerate(pointer))
    stubs = b""
    for i, _ in enumerate(plt):
        here = BASE + 0x3000 + 16 * i
        gap = got + 4 * i - (here + 4 + 8)
        stubs += words(0x46c04778, 0xe28fc600 | gap >> 20, 0xe28cca00 | gap >> 12 & 255, 0xe5bcf000 | gap & 0xfff)
    note = struct.pack("<3I4s4I", 4, 16, 1, b"GNU\0", system, *kernel) if kernel else b""
    parts = [(".note", 7, 2, note, 0), (".dynstr", 3, 2, strings, 0), (".plt", 1, 6, stubs, 0), (".text", 1, 6, text, 0),
             (".rel.plt", 9, 2, rel, 0), (".dynsym", 11, 2, symbols, 2), (".got", 1, 3, bytes(0x200), 0), (".rodata", 1, 2, rodata, 0),
             (".dynamic", 6, 3, dynamic, 2)]
    if versions:
        parts.append((".gnu.version_d", 0x6ffffffd, 2, b"\0", 0))
    names, headers, body = b"\0", bytes(40), bytearray(0x1000)
    for i, (name, type_, flags, data, link) in enumerate(parts, 1):
        assert len(data) <= 0x1000
        headers += struct.pack("<10I", len(names), type_, flags, BASE + 0x1000 * i, 0x1000 * i, len(data), link, 0, 4, 0)
        names += name.encode() + b"\0"
        body += data.ljust(0x1000, b"\0")
    headers += struct.pack("<10I", len(names), 3, 0, 0, len(body), len(names) + 10, 0, 0, 1, 0)
    names += b".shstrtab\0"
    shoff = len(body) + len(names)
    segments = [struct.pack("<8I", 4, 0x1000, BASE + 0x1000, 0, len(note), len(note), 4, 4)]
    if interp:
        segments.append(struct.pack("<8I", 3, 0, 0, 0, 0, 0, 4, 1))
    head = b"\x7fELF\1\1\1".ljust(16, b"\0") + struct.pack("<2H5I6H", kind, machine, 1, 0, 52, shoff, 0, 52, 32,
                                                          len(segments), 40, len(parts) + 2, len(parts) + 1)
    body[:len(head)] = head
    body[52:52 + 32 * len(segments)] = b"".join(segments)
    return bytes(body) + names + headers


def numbers(*what, **options):
    return [values if how != "svc?" else "perhaps" for _, how, values in arm_elf.Elf(make(*what, **options)).calls()]


def arm_call(place, stub=0):
    """bl from .text + place to the stub"""
    return 0xeb000000 | (BASE + 0x3004 + 16 * stub - (BASE + 0x4000 + place + 8) >> 2) & 0xffffff


def test_code():
    svc, nop, none = 0xef000000, 0xe1a00000, [{None}]
    for label, code, expected in (
            ("mov", (0xe3a070f8, svc), [{248}]),
            ("mov, turned", (0xe3a07d06, svc), [{384}]),
            ("movw", (0xe300718d, svc), [{397}]),
            ("movw, all 16 bits", (0xe301718d, svc), [{0x118d}]),
            ("mvn", (0xe3e07000, svc), [{0xffffffff}]),
            ("constant after the code", (0xe59f7000, svc, 397), [{397}]),
            ("constant before the code", (397, 0xe51f700c, svc), [{397}]),
            ("constant that is not in the file", (0xe51f7ffc, svc), none),
            ("other instructions between", (0xe300718d, nop, 0xe2800001, 0xe1530002, 0xe5801000, 0xe8800006, svc), [{397}]),
            ("through another register", (0xe300318d, 0xe1a07003, svc), [{397}]),
            ("through two registers", (0xe300218d, 0xe1a03002, 0xe1a07003, svc), [{397}]),
            ("the last one counts", (0xe300718d, 0xe3a07001, svc), [{1}]),
            ("one of two", (0xe3a07001, 0x1300718d, svc), [{1, 397}]),
            ("a condition and nothing before", (0x1300718d, svc), [{397, None}]),
            ("with a condition itself", (0xe300718d, 0x0f000000), [{397}]),
            ("another register", (0xe300618d, svc), none),
            ("worked out", (0xe3a07001, 0xe2877001, svc), none),
            ("top half", (0xe300718d, 0xe3407001, svc), none),
            ("loaded", (0xe300718d, 0xe5917000, svc), none),
            ("written back", (0xe300718d, 0xe4971004, svc), none),
            ("loaded with others", (0xe300718d, 0xe8910081, svc), none),
            ("multiplied", (0xe300718d, 0xe0070291, svc), none),
            ("after a jump", (0xe300718d, 0xea000000, svc), none),
            ("after a jump with a condition", (0xe300718d, 0x0a000000, svc), [{397}]),
            ("after a return", (0xe300718d, 0xe12fff1e, svc), none),
            ("after a return from the stack", (0xe300718d, 0xe8bd8010, svc), none),
            ("after mov pc", (0xe300718d, 0xe1a0f00e, svc), none),
            ("a function call keeps r7", (0xe300718d, 0xeb000100, svc), [{397}]),
            ("a function call through a register keeps r7", (0xe300718d, 0xe12fff33, svc), [{397}]),
            ("a function call does not keep r3", (0xe300318d, 0xeb000100, 0xe1a07003, svc), none),
            ("nor does blx", (0xe300318d, 0xfa000100, 0xe1a07003, svc), none),
            ("nor does blx register", (0xe300318d, 0xe12fff34, 0xe1a07003, svc), none),
            ("too far", (0xe300718d,) + (nop,) * 60 + (svc,), none),
            ("first of all", (svc,), none),
            ("another svc", (0xe300718d, 0xef000001), []),
            ("two", (0xe3a07001, svc, 0xe300718d, svc), [{1}, {397}])):
        got = numbers(words(*code))
        check("ARM: " + label, got == expected, "%s, not %s" % (got, expected))
    svc = 0xdf00
    for label, code, expected in (
            ("movs", (0x27f8, svc), [{248}]),
            ("movw", (0xf240, 0x178d, svc), [{397}]),
            ("movw, all 16 bits", (0xf641, 0x178d, svc), [{0x198d}]),
            ("mov.w", (0xf44f, 0x77c0, svc), [{384}]),
            ("constant after the code", (0x4f00, svc, 397, 0), [{397}]),
            ("wide, constant after the code", (0xf8df, 0x7004, svc, 0, 397, 0), [{397}]),
            ("through another register", (0xf240, 0x138d, 0x461f, svc), [{397}]),
            ("through r12, others between", (0xf240, 0x1c8d, 0x2001, 0x6008, 0x4667, svc), [{397}]),
            ("movs from a register", (0x23f8, 0x001f, svc), [{248}]),
            ("not at an address of ARM", (0xbf00, 0xf240, 0x178d, svc), [{397}]),
            ("the last one counts", (0xf240, 0x178d, 0x2701, svc), [{1}]),
            ("a function call keeps r7", (0x27f8, 0xf000, 0xf800, svc), [{248}]),
            ("a function call does not keep r3", (0x23f8, 0xf000, 0xf800, 0x461f, svc), ["perhaps"]),
            ("nor does blx register", (0x23f8, 0x47a0, 0x461f, svc), ["perhaps"]),
            ("worked out", (0x27f8, 0x3701, svc), ["perhaps"]),
            ("loaded", (0x27f8, 0x680f, svc), ["perhaps"]),
            ("loaded with others", (0x27f8, 0xbc80, svc), ["perhaps"]),
            ("after a jump", (0x27f8, 0xe000, svc), ["perhaps"]),
            ("after a return", (0x27f8, 0x4770, svc), ["perhaps"]),
            ("after a return from the stack", (0x27f8, 0xbd10, svc), ["perhaps"]),
            ("nothing before", (svc,), ["perhaps"])):
        got = numbers(halves(*code))
        check("Thumb: " + label, got == expected, "%s, not %s" % (got, expected))

    libc = dict(imports=("read", "syscall"), plt=("read", "syscall"))
    for label, text, options, expected in (
            ("bl", words(0xe300018d, arm_call(4, 1)), libc, [{397}]),
            ("jump at the end", words(0xe300018d, arm_call(4, 1) & 0xfeffffff), libc, [{397}]),
            ("another function", words(0xe300018d, arm_call(4, 0)), libc, none),
            ("two", words(0xe300018d, arm_call(4, 1), 0xe3a000e0, arm_call(12, 1)), libc, [{397}, {224}]),
            ("not determined", words(0xe300018d, arm_call(4, 0), arm_call(8, 1)), libc, none),
            ("through a pointer", words(0xe300018d, arm_call(4, 1)), dict(libc, pointer=("syscall",)), [{397}, {None}]),
            ("Thumb, blx", halves(0xf240, 0x108d) + halves(0xf7ff, 0xe806), libc, [{397}]),
            ("Thumb, bl", halves(0xf240, 0x108d) + halves(0xf7ff, 0xf804), libc, [{397}]),
            ("Thumb, b.w", halves(0xf240, 0x108d) + halves(0xf7ff, 0xb804), libc, [{397}]),
            ("not imported", words(0xe300018d, arm_call(4, 1)), dict(imports=("read", "other"), plt=("read", "other")), [])):
        got = numbers(text, **options)
        check("syscall(): " + label, got == expected, "%s, not %s" % (got, expected))

    # Calls to a place further on; the stubs of make() are all before the code.
    class Code:
        addr = 0x20000
    for label, low, step in (("near", 0xf804, 8), ("4 MB", 0xf000, 0x400000), ("8 MB", 0xd800, 0x800000)):
        Code.data = halves(0xbf00, 0xf000, low)
        got = arm_elf.Elf._thumb_calls(Code, {Code.addr + 2 + 4 + step})
        check("Thumb: bl forward, " + label, got == [2], got)


def test_file():
    e = arm_elf.Elf(make(imports=("read", "statx"), weak=("statx",), needed=("libc.so.6", "libm.so.6"), kernel=(3, 2, 0)))
    check("kernel", e.kernel == (3, 2, 0), e.kernel)
    check("libraries", e.libraries == ["libc.so.6", "libm.so.6"], e.libraries)
    check("imports", e.imports == {"read": "import", "statx": "weak"}, e.imports)
    check("a program", e.program)
    check("no program: nothing starts it", not arm_elf.Elf(make(interp=False)).program)
    check("no program: libc", not arm_elf.Elf(make(versions=True)).program)
    check("a program without other files", arm_elf.Elf(make(interp=False, kind=2)).program)
    check("no note", arm_elf.Elf(make(kernel=None)).kernel is None)
    whole = make()
    for label, data in (("cut off", whole[:-60]), ("empty", b""), ("x86", make(machine=3)), ("another system", make(system=2)),
                        ("64 bit", b"\x7fELF\2" + whole[5:]), ("no sections", whole[:32] + bytes(4) + whole[36:])):
        try:
            arm_elf.Elf(data)
            check("refused: " + label, False)
        except arm_elf.ElfError:
            check("refused: " + label, True)


def run(files, allowed=None, change=None):
    """files: path -> (origin, data or link)"""
    top = tempfile.mkdtemp(prefix="kernel-310-test.")
    try:
        lines = []
        for path, (origin, data) in files.items():
            where = top + "/tree" + path
            os.makedirs(os.path.dirname(where), exist_ok=True)
            if isinstance(data, str):
                os.symlink(data, where)
                lines.append("-> %s\t120777\t0:0\t1\t%s\t%s" % (data, origin, path))
            else:
                with open(where, "wb") as f:
                    f.write(data)
                lines.append("0\t100755\t0:0\t%d\t%s\t%s" % (len(data), origin, path))
        lines.append("-\t040755\t0:0\t0\tfolder\t/etc")
        with open(top + "/list", "w") as f:
            f.write(change(lines) if change else "\n".join(lines) + "\n")
        argv = [sys.executable, HERE + "/kernel-310-check.py", "--tree", top + "/tree", "--list", top + "/list", "--report", top + "/report"]
        if allowed is not None:
            with open(top + "/allowed", "w") as f:
                f.write(allowed)
            argv += ["--exceptions", top + "/allowed"]
        r = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        report = open(top + "/report").read() if os.path.exists(top + "/report") else ""
        return r.returncode, r.stdout, report
    finally:
        shutil.rmtree(top)


OURS = {"/usr/bin/musicosd": ("musicos-player", make(needed=("libc.so.6",)))}
WHERE = " | webd/src/smoke.rs: getrandom | instead\n"


def errors(label, files, *expected, allowed="", code=1):
    rc, said, report = run(dict(OURS, **files), allowed)
    got = [line[2:] for line in said.splitlines()[1:]]
    check(label, rc == code and len(got) == len(expected) and all(any(g.startswith(e) for g in got) for e in expected) and
          "--- errors: %d\n" % len(expected) in report, "code %d\n%s" % (rc, said))


def test_check():
    def own(**options):
        return {"/usr/bin/musicos-ctl": ("musicos-player", make(**options))}

    def other(name="other", **options):
        return {"/usr/bin/" + name: ("busybox", make(**options))}
    number = words(0xe300718d, 0xef000000)
    rc, said, report = run(OURS, "")
    check("nothing wrong", rc == 0 and "OK (1 programs and libraries, 1 of them ours)" in said, said)
    rc, said, _ = run(dict(OURS, **{"/usr/bin/musicos-webd": ("musicos-webd", make(imports=("getrandom", "statx")))}))
    check("the exceptions of this repository", rc == 0, said)

    for label, kernel in (("3.11", (3, 11, 0)), ("3.10.1", (3, 10, 1)), ("5.10", (5, 10, 0))):
        errors("made for " + label, other(kernel=kernel), "/usr/bin/other: made for Linux " + label)
    errors("a library made for 4.0", other(kernel=(4, 0, 0), interp=False), "/usr/bin/other: made for Linux 4.0.0")
    for kernel in ((3, 10, 0), (2, 6, 32)):
        rc, said, _ = run(dict(OURS, **other(kernel=kernel)), "")
        check("made for %s" % (kernel,), rc == 0, said)
    errors("a program that does not say", other(kernel=None), "/usr/bin/other: does not say for which kernel")
    rc, said, report = run(dict(OURS, **other(kernel=None, interp=False)), "")
    check("a library that does not say", rc == 0 and "which kernel they are: 1\n/usr/bin/other\n" in report, said + report)
    errors("damaged", {"/usr/bin/other": ("busybox", make()[:-60])}, "/usr/bin/other: cannot be read")

    where = "/usr/bin/musicos-ctl: "
    errors("function", own(imports=("memfd_create",)), where + "memfd_create is newer than 3.10 (import memfd_create)")
    errors("weak function", own(imports=("statx",), weak=("statx",)), where + "statx is newer than 3.10 (weak statx)")
    errors("function named otherwise", own(imports=("getentropy",)), where + "getrandom is newer than 3.10 (import getentropy)")
    errors("name for dlsym", own(rodata=b"xyzgetrandom\0"), where + "getrandom is newer than 3.10 (text getrandom)")
    errors("number", own(text=number), where + "statx is newer than 3.10 (svc 397 at 0x14004)")
    errors("number for syscall()", own(text=words(0xe300018d, arm_call(4)), imports=("syscall",), plt=("syscall",)),
           where + "statx is newer than 3.10 (syscall() 397 at 0x14004)")
    errors("first new number", own(text=words(0xe300717c, 0xef000000)), where + "sched_setattr is")
    errors("number without a name", own(text=words(0xe3007320, 0xef000000)), where + "number 800 is")
    # As in arch/arm/tools/syscall.tbl of Linux.
    for n, name in ((403, "clock_gettime64"), (414, "ppoll_time64"), (422, "futex_time64"), (424, "pidfd_send_signal"),
                    (435, "clone3"), (439, "faccessat2"), (452, "fchmodat2")):
        errors("number %d" % n, own(text=words(0xe3007000 | n, 0xef000000)), where + name + " is newer than 3.10 (svc %d " % n)
    _, _, report = run(dict(OURS, **own(text=words(0x1300718d, 0xef000000))), "")
    check("a number or something else: not determined", "calls: 0 known, 1 not determined, 0 perhaps, newer: statx" in report, report)
    errors("two", own(text=number, imports=("getrandom",)), where + "statx is", where + "getrandom is")
    for label, options in (("last old number", dict(text=words(0xe300717b, 0xef000000))),
                           ("private call of ARM", dict(text=words(0xe3a0780f, 0xe59f7000, 0xef000000, 0xf0002))),
                           ("part of a name", dict(imports=("statx2", "my_getrandom"), rodata=b"getrandom failed\0")),
                           ("not determined", dict(text=words(0xef000000)))):
        rc, said, report = run(dict(OURS, **own(**options)), "")
        check("no error: " + label, rc == 0, said)
    check("not determined is counted", "/usr/bin/musicos-ctl [musicos-player] Linux 3.2.0, calls: 0 known, 1 not determined, 0 perhaps" in report, report)
    _, _, report = run(dict(OURS, **own(text=halves(0xdf00))), "")
    check("perhaps a call", "/usr/bin/musicos-ctl [musicos-player] Linux 3.2.0, calls: 0 known, 0 not determined, 1 perhaps\n" in report, report)

    wrong = other(text=number)
    rc, said, report = run(dict(OURS, **wrong), "")
    check("other program: in the report, no error", rc == 0 and
          "--- others that nothing on NW-A55 starts\n/usr/bin/other [busybox] Linux 3.2.0, calls: 1 known, 0 not determined, 0 perhaps, "
          "newer: statx (svc 397 at 0x14004)\n" in report, said + report)
    script = {"/etc/init.d/S50x": ("musicOS", b"start() { /usr/bin/alias; }\n"), "/usr/bin/alias": ("busybox", "other"),
              "/usr/lib/libz.so.1": ("zlib", "libz.so.1.3"),
              "/usr/lib/libz.so.1.3": ("zlib", make(imports=("statx",), interp=False))}
    rc, said, report = run(dict(OURS, **script, **other(text=number, needed=("libz.so.1",))), "")
    part = report.split("--- others that")[1]
    check("other program that a script starts, and its library", "NW-A55 starts" in part and "/usr/bin/other " in part and
          "/usr/lib/libz.so.1.3 " in part, report)

    def is_started(label, files):
        _, _, report = run(dict(OURS, **files, **other(text=number)), "")
        check("started: " + label, "/usr/bin/other " in report.split("--- others that")[1], report)
    for path in ("/usr/bin/tool", "/usr/lib/musicos/tool", "/etc/tool"):
        is_started("by the script " + path, {path: ("musicOS", b"#!/bin/sh\nexec /usr/bin/other\n")})
    _, _, report = run({"/usr/bin/musicosd": ("musicos-player", make(needed=("libz.so.1",))),
                        "/usr/lib/libz.so.1": ("zlib", make(imports=("statx",), interp=False))}, "")
    check("started: a library of our program", "/usr/lib/libz.so.1 " in report.split("--- others that")[1], report)

    fits = own(imports=("getrandom",))
    rc, said, report = run(dict(OURS, **fits), "musicos-ctl | getrandom" + WHERE)
    check("an exception", rc == 0 and "--- exceptions\nmusicos-ctl, getrandom: instead\n" in report, said)
    errors("exception for another program", fits, where + "getrandom is", "kernel-310-exceptions.txt: musicosd does not contain getrandom",
           allowed="musicosd | getrandom" + WHERE)
    errors("exception for another call", fits, where + "getrandom is", "kernel-310-exceptions.txt: musicos-ctl does not contain statx",
           allowed="musicos-ctl | statx" + WHERE)
    errors("exception that fits nothing any more", {}, "kernel-310-exceptions.txt: musicosd does not contain getrandom",
           allowed="musicosd | getrandom" + WHERE)
    errors("exceptions are for our programs only", other(imports=("statx",)), "kernel-310-exceptions.txt: other does not contain statx",
           allowed="other | statx" + WHERE)
    for label, line, reason in (
            ("no explanation", "musicos-ctl | getrandom | webd/src/smoke.rs: getrandom |", ":1: not program"),
            ("three fields", "musicos-ctl | getrandom | webd/src/smoke.rs: getrandom", ":1: not program"),
            ("no text", "musicos-ctl | getrandom | webd/src/smoke.rs | instead", ":1: not program"),
            ("no such file", "musicos-ctl | getrandom | webd/none.rs: getrandom | instead", ":1: webd/none.rs does not say"),
            ("text not in the file", "musicos-ctl | getrandom | webd/src/smoke.rs: nowhere | instead", ":1: webd/src/smoke.rs does not say"),
            ("twice", "\n".join(["musicos-ctl | getrandom" + WHERE.strip("\n")] * 2), ":2: twice")):
        rc, said, _ = run(dict(OURS, **fits), line + "\n")
        check("exception: " + label, rc == 2 and reason in said, said)
    rc, said, _ = run(other(), "")
    check("none of our programs", rc == 2 and "none of our own" in said, said)
    rc, said, _ = run(OURS, "", lambda lines: "\n".join(line.split("\t", 1)[1] for line in lines))
    check("a list of another form", rc == 2, said)
    rc, said, _ = run(OURS, "", lambda lines: "\n".join(lines + [lines[0] + "2"]))
    check("a file of the list is missing", rc == 2, said)


SOURCE = """
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
int main(int argc, char **argv) {
    puts("start");
    long a = syscall(NUMBER, argv, argc, 0);
    register int r7 __asm__("r7") = 384;
    register long r0 __asm__("r0") = a;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r7) : "memory");
    return r0 + syscall(224) == argc;
}
"""


def test_compiler():
    if not shutil.which("arm-linux-gnueabihf-gcc"):
        if sys.platform == "darwin":
            print("kernel-310-check-test: no ARM compiler here, real programs LEFT OUT")
        else:
            check("arm-linux-gnueabihf-gcc", False, "missing")
        return
    top = tempfile.mkdtemp(prefix="kernel-310-test.")
    try:
        with open(top + "/x.c", "w") as f:
            f.write(SOURCE)
        for flags in ("-marm -O0", "-marm -Os", "-marm -O2 -fPIE -pie", "-mthumb -O0 -fomit-frame-pointer", "-mthumb -Os", "-mthumb -O2",
                      "-marm -Os -Wl,-z,now", "-mthumb -Os -static"):
            subprocess.run(["arm-linux-gnueabihf-gcc", "-march=armv7-a", "-mfpu=neon", "-DNUMBER=397", "-s", "-o", top + "/x", top + "/x.c"] +
                           flags.split(), check=True)
            with open(top + "/x", "rb") as f:
                e = arm_elf.Elf(f.read())
            known = {(how, n) for _, how, values in e.calls() for n in values}
            expected = {("svc", 384)} | (set() if "-static" in flags else {("syscall()", 397), ("syscall()", 224)})
            check("gcc %s" % flags, expected <= known and e.program and e.kernel is not None and e.kernel <= (3, 10, 0) and
                  ("-static" in flags or known == expected), "%s, kernel %s" % (known, e.kernel))
    finally:
        shutil.rmtree(top)


test_file()
test_code()
test_check()
test_compiler()
print("kernel-310-check-test: %d of %d passed" % (good, good + bad))
sys.exit(1 if bad else 0)
