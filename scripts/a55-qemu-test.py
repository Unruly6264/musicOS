#!/usr/bin/env python3
"""Tests scripts/a55-qemu.py without QEMU and without Debian's packages: a
stand-in says what the emulated computer would say, one mistake at a time, and
the right check has to notice.  Also the card, the initramfs and the packages."""
import contextlib
import hashlib
import importlib.util
import io
import lzma
import os
import re
import struct
import sys
import tarfile
import tempfile
import zlib

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
spec = importlib.util.spec_from_file_location("a55_qemu", os.path.join(HERE, "a55-qemu.py"))
q = importlib.util.module_from_spec(spec)
spec.loader.exec_module(q)
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    if ok:
        good += 1
    else:
        bad += 1
        print("FAIL  %s\n      %s" % (label, str(more).strip().replace("\n", "\n      ")[:900]))


# --- the whole test, with a stand-in for QEMU ---------------------------------------------
IMAGE = b"an image, install=no"
SUM = hashlib.sha256(IMAGE).hexdigest()
HEAD = "kernel=6\np19=179:19 p27=179:27 p29=179:29\n"
NO = "boot.log:Thu Dec 31 2026 refused /opt3/musicOS/rootfs-%s.ext4: device=a55 1 of 1 lines, install=yes 0 of 1\n"
SAID = {
    "prepare": f"scenario=prepare\n{HEAD}sum a={SUM}  -\nsum b={SUM}  -\nend=0\n",
    "refused": f"scenario=refused\n{HEAD}start code=1\n{NO % 'a'}{NO % 'b'}boot.default.missing=1\n"
               "image.missing=1\ninit.missing=1\nnewroot mounts=0\nloops=\nend=0\n",
    "allow": f"scenario=allow\n{HEAD}diff:--- /tmp/before\ndiff:+++ /src/etc/musicos-release\ndiff:@@ -1,3 +1,3 @@\n"
             f"diff: device=a55\ndiff:-install=no\ndiff:+install=yes\nsum a={'1' * 64}  -\nsum b={SUM}  -\nend=0\n",
    "start": f"scenario=start\n{HEAD}start code=0\n{NO % 'b'}boot.default:a\nimage:/opt3/musicOS/rootfs-a.ext4\n"
             "init:/sbin/init\nnewroot mounts=7\nloops=/dev/loop0: 0 /opt3/musicOS/rootfs-a.ext4\nswitch_root=/sbin/init\n"
             "musicosd code=0 after 3 s\ninfo:{}\nrcS ended=yes\nmusicosd pid=535\nmusicosd later=0\n"
             "musicosd pid later=535\ntrial left=272\nmount:/dev/loop0 / ext4 ro,relatime 0 0\n"
             "mount:/dev/block/mmcblk0p27 /opt3 ext4 rw,relatime 0 0\nmount:/dev/block/mmcblk0p29 /contents vfat rw 0 0\n"
             "mount:/dev/loop1 /data ext4 rw,relatime 0 0\ndac:dac: no ovt.bin, the player stays silent\n"
             "dac:dac: no tct.bin, the player stays silent\ndmesg:[ 1.0] musicos: rootfs ready\n"
             "data features=3c000000460200006b000000\nwebd={\"x\":1}\ndropbear=SSH-2.0-dropbear\navahi code=0\ndbus code=0\n"
             + "".join(f"pid {n}={i}\nseccomp {n}=0\n" for i, n in enumerate(q.SERVICES, 500)) + "seccomp init=0\nend=0\n",
}
SAID["old"] = re.sub("(seccomp [a-z-]+)=0", r"\1=2", SAID["start"].replace(
    "scenario=start", "scenario=old")).replace("end=0", "".join(
    f"before {c}=there\nafter {c}=ENOSYS\ninside {c}=ENOSYS\n" for c in ("getrandom", "statx")) + "filter=on\nend=0")
T = tempfile.TemporaryDirectory(prefix="a55-qemu-test.")
PROGRAM = os.path.join(T.name, "qemu")
FILE = {n: os.path.join(T.name, n) for n in ("image", "report", "console")}
with open(PROGRAM, "w") as f:
    f.write(f"""#!{sys.executable}
import os, re, sys, time
if "--version" in sys.argv: print("QEMU stand-in 1\\nmore"); sys.exit()
line = " ".join(sys.argv)
name = re.search("a55test=([a-z]+)", line).group(1)
print("console of", name, flush=True)
with open(os.path.join({T.name!r}, "asked"), "a") as f: f.write(line + "\\n")
with open(os.path.join({T.name!r}, "said-" + name)) as f: text = f.read()
with open(re.search("id=port,path=([^ ]+)", line).group(1), "w") as f: f.write(text)
if "SPOIL" in text: open(re.search("readonly=on,file=([^ ]+)", line).group(1), "a").write("x")
if "HANG" in text: time.sleep(60)
sys.exit(3 if "CODE" in text else 0)
""")
os.chmod(PROGRAM, 0o755)
q.first_programs = lambda work, packages, cc: ("vmlinuz", "initramfs")


def run(changes=(), *more):
    """changes: (scenario, old, new)"""
    said = dict(SAID)
    for scenario, old, new in changes:
        assert old in said[scenario], (scenario, old)
        said[scenario] = said[scenario].replace(old, new)
    for name, words in said.items():
        with open(os.path.join(T.name, "said-" + name), "w") as f:
            f.write(words)
    with open(FILE["image"], "wb") as f:
        f.write(IMAGE)
    with contextlib.suppress(FileNotFoundError):
        os.remove(os.path.join(T.name, "asked"))
    sys.argv = ["a55-qemu.py", "--work", os.path.join(T.name, "work"), "--qemu", PROGRAM,
                "--packages", os.path.join(T.name, "packages"), "--cc", "true", *more]
    for name, path in FILE.items():
        sys.argv += ["--" + name, path]
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        code = q.main()
    return code, out.getvalue()


code, out = run()
check("everything as it should be", code == 0 and "BAD" not in out and out.endswith("qemu: works in QEMU\n"), out)
report = open(FILE["report"]).read()
check("report: all five scenarios", re.findall("^--- (.*)", report, re.M) == ["prepare", "refused", "allow", "start", "old"])
check("report: sum of the image", f"image sha256={SUM}\n" in report)
check("report: sum of the changed copy and what was changed",
      f"changed copy in slot a, install=yes instead of install=no: sha256={'1' * 64}\n" in report)
check("report: version of QEMU and the packages",
      "qemu=QEMU stand-in 1\n" in report and all(s in report and os.path.basename(p) in report for p, s in q.DEBS.values()))
check("report: also what the computer has said", "     | musicosd pid=535\n" in report)
console = open(FILE["console"]).read()
check("the console is kept, with a heading each", re.findall("^===== (.*)|^console of (.*)", console, re.M)
      == [p for n in SAID for p in ((n, ""), ("", n))], console)
asked = open(os.path.join(T.name, "asked")).read().splitlines()
check("the image cannot be written to", len(asked) == 5 and all(f"readonly=on,file={FILE['image']}" in a for a in asked))
check("the same card every time", len({re.search("id=card,format=raw,file=([^ ]+)", a).group(1) for a in asked}) == 1)
check("no network", all("-nodefaults" in a and "net" not in a.replace(T.name, "") for a in asked), asked[0])

ALL_BUT_B = NO % "b"
for label, scenario, old, new, reason in (
        ("slot a not copied well", "prepare", f"sum a={SUM}", "sum a=0", "slot a is the image as built"),
        ("slot b not copied well", "prepare", f"sum b={SUM}", "sum b=0", "slot b is the image as built"),
        ("other numbers of the partitions", "prepare", "p27=179:27", "p27=259:1", "partitions have the numbers"),
        ("a step fails", "prepare", "end=0", "failed=mount x\nend=1", "came to its end: failed=mount x"),
        ("stops", "refused", "end=0\n", "", "refused: came to its end"),
        ("another scenario", "refused", "scenario=refused", "scenario=start", "refused: came to its end"),
        ("QEMU fails", "refused", "end=0", "end=0\nx=CODE", "came to its end: qemu code=3"),
        ("not refused", "refused", "start code=1", "start code=0", "start-musicos.sh refuses"),
        ("no code", "refused", "start code=1\n", "", "start-musicos.sh refuses"),
        ("no reason, slot a", "refused", NO % "a", "", "boot.log says why, slot a"),
        ("another reason, slot b", "refused", NO % "b", "boot.log:rootfs mount fail\n", "boot.log says why, slot b"),
        ("an image is handed over", "refused", "image.missing=1", "image:/opt3/x", "nothing to start"),
        ("a program is handed over", "refused", "init.missing=1", "init:/sbin/init", "nothing to start"),
        ("the refused slot is remembered", "refused", "boot.default.missing=1", "boot.default:a", "boot.default is not"),
        ("something stays mounted", "refused", "newroot mounts=0", "newroot mounts=1", "nothing stays mounted"),
        ("loop0 stays in use", "refused", "loops=", "loops=/dev/loop0: 0 x", "no loop device"),
        ("nothing changed", "allow", "diff:-install=no\ndiff:+install=yes\n", "", "only install= was changed"),
        ("more changed", "allow", "diff:+install=yes\n", "diff:+install=yes\ndiff:+x=1\n", "only install= was changed"),
        ("slot b changed", "allow", f"sum b={SUM}", "sum b=2", "slot b is still"),
        ("slot a the same", "allow", f"sum a={'1' * 64}", f"sum a={SUM}", "slot a is another file"),
        ("no sum of slot a", "allow", f"sum a={'1' * 64}  -\n", "", "slot a is another file"),
        ("does not start", "start", "start code=0", "start code=1", "finds an image"),
        ("slot b not refused", "start", ALL_BUT_B, "", "slot b refused first"),
        ("slot b started", "start", "image:/opt3/musicOS/rootfs-a", "image:/opt3/musicOS/rootfs-b", "then slot a"),
        ("slot b remembered", "start", "boot.default:a", "boot.default:b", "slot a is remembered"),
        ("musicosd is silent", "start", "musicosd code=0", "musicosd code=1", "BAD  musicosd answers"),
        ("musicosd dies later", "start", "musicosd later=0", "musicosd later=1", "still answers"),
        ("another musicosd", "start", "pid later=535", "pid later=600", "the same musicosd"),
        ("no pid at all", "start", "musicosd pid=535\nmusicosd later=0\nmusicosd pid later=535",
         "musicosd pid=\nmusicosd later=0\nmusicosd pid later=", "the same musicosd"),
        ("rcS hangs", "start", "rcS ended=yes", "rcS ended=no", "all services"),
        ("the trial does not count", "start", "left=272", "left=", "the trial counts"),
        ("the trial stands still", "start", "left=272", "left=300", "the trial counts"),
        ("the trial is over", "start", "left=272", "left=0", "the trial counts"),
        ("/ can be written to", "start", "/ ext4 ro", "/ ext4 rw", "/ is /dev/loop0"),
        ("/data in memory", "start", "/dev/loop1 /data ext4", "tmpfs /data tmpfs", "/data is"),
        ("/opt3 in memory", "start", "/dev/block/mmcblk0p27 /opt3 ext4", "tmpfs /opt3 tmpfs", "/opt3 is"),
        ("/opt3 read-only", "start", "/opt3 ext4 rw", "/opt3 ext4 ro", "/opt3 is"),
        ("no /contents", "start", "mount:/dev/block/mmcblk0p29 /contents vfat rw 0 0\n", "", "/contents is"),
        ("no word about a table", "start", "dac:dac: no tct.bin, the player stays silent\n", "", "the sound tables"),
        ("a table is there", "start", "no ovt.bin, the player stays silent", "ovt.bin is there", "the sound tables"),
        ("no messages of the kernel", "start", "dmesg:[ 1.0] musicos: rootfs ready\n", "", "messages of the kernel"),
        ("a program crashes", "start", "end=0", "dmesg:[ 2.0] potentially unexpected fatal signal 11.\nend=0", "no program crashed"),
        ("the kernel crashes", "start", "end=0", "dmesg:[ 2.0] Internal error: Oops: 5\nend=0", "no program crashed"),
        ("webd is silent", "start", 'webd={"x":1}', "webd=wget: refused", "musicos-webd answers"),
        ("dropbear is silent", "start", "dropbear=SSH-2.0-dropbear", "dropbear=", "dropbear answers"),
        ("avahi does not run", "start", "avahi code=0", "avahi code=255", "avahi says"),
        ("dbus is silent", "start", "dbus code=0", "dbus code=1", "dbus answers"),
        ("webd is gone", "start", "pid musicos-webd=501", "pid musicos-webd=", "musicos-webd is there"),
        ("metadata_csum in /data", "start", "6b000000", "6b040000", "known to Linux 3.10: metadata_csum"),
        ("orphan_file in /data", "start", "=3c000000", "=3c100000", "known to Linux 3.10: orphan_file"),
        ("an unknown feature in /data", "start", "46020000", "46020080", "known to Linux 3.10: incompat-0x80000000"),
        ("/data cannot be read", "start", "=3c000000460200006b000000", "=", "known to Linux 3.10: cannot be read"),
        ("a kernel without getrandom", "old", "before getrandom=there", "before getrandom=ENOSYS", "this kernel has getrandom"),
        ("the filter lets statx through", "old", "after statx=ENOSYS", "after statx=there", "ENOSYS to statx"),
        ("no filter inside", "old", "inside getrandom=ENOSYS", "inside getrandom=there", "inside musicOS too: getrandom"),
        ("no filter", "old", "filter=on", "filter=failed", "the filter is on"),
        ("webd without the filter", "old", "seccomp musicos-webd=2", "seccomp musicos-webd=0", "musicos-webd runs behind"),
        ("init without the filter", "old", "seccomp init=2", "seccomp init=0", "init runs behind"),
        ("musicosd is silent on an old kernel", "old", "musicosd code=0", "musicosd code=1", "BAD  musicosd answers"),
        ("the image is changed", "start", "end=0", "end=0\nx=SPOIL", "the image itself is unchanged")):
    code, out = run([(scenario, old, new)])
    wrong = [line for line in out.splitlines() if line.startswith("BAD")]
    check(f"{label}: an error", code == 1 and re.search(r"qemu: \d+ errors", out), out)
    check(f"{label}: the right reason", any(reason in "BAD  " + w[5:] for w in wrong), wrong or out)
    check(f"{label}: no other", len(wrong) <= (2 if label == "slot b started" else 1), wrong)

before = q.SECONDS["refused"]
q.SECONDS["refused"] = 1
code, out = run([("refused", "end=0", "end=0\nx=HANG")])
check("hangs: ended, and said so", code == 1 and "refused: came to its end: too slow=1 s" in out, out)
q.SECONDS["refused"] = before
code, out = run([("prepare", "end=0", "end=1")])
check("nothing more without a card", code == 1 and "--- refused" not in out and "the rest needs this one" in out, out)
code, out = run((), "--qemu", os.path.join(T.name, "none"))
check("no QEMU: could not run", code == 2 and "no " in out, out)

# --- the card ---------------------------------------------------------------------------------
card = os.path.join(T.name, "card")
q.make_card(card)
with open(card, "rb") as f:
    start = f.read(34 * 512)
    f.seek(-33 * 512, 2)
    end = f.read()
check("card: a power of two", os.path.getsize(card) == q.CARD and q.CARD & (q.CARD - 1) == 0)
for name, head, table in (("first", start[512:1024], start[1024:]), ("second", end[-512:], end[:-512])):
    size, crc = struct.unpack_from("<II", head, 12)
    check(f"card: {name} header", head[:8] == b"EFI PART" and zlib.crc32(head[:16] + bytes(4) + head[20:size]) == crc)
    check(f"card: {name} table", zlib.crc32(table) == struct.unpack_from("<I", head, 88)[0])
used = {n + 1: struct.unpack_from("<QQ", start, 1024 + n * 128 + 32) for n in range(128) if any(start[1024 + n * 128:1152 + n * 128])}
check("card: partitions 19, 27 and 29", sorted(used) == [19, 27, 29])
ends = sorted(used.values())
check("card: none in another or outside", all(a[1] < b[0] for a, b in zip(ends, ends[1:])) and ends[-1][1] < q.CARD // 512 - 33)

# --- packages, modules and the initramfs ------------------------------------------------------------


def module(needs):
    return lzma.compress(b"\x7fELF\0license=GPL\0depends=" + needs.encode() + b"\0name=x\0")


def refuses(call, words):
    try:
        call()
    except q.CannotRun as error:
        return words in str(error)
    return False


folder = "usr/lib/modules/6/"
files = {folder + n + ".ko.xz": module(d) for n, d in
         [("a-b", "c_d,e"), ("c_d", "e"), ("e", ""), ("not-asked", "")]}
q.MODULES = ["a-b", "e"]
check("modules: each behind what it needs", [n for n, _ in q.module_order(files)] == ["e", "c_d", "a_b"])
check("modules: unpacked", all(d.startswith(b"\x7fELF") for _, d in q.module_order(files)))
del files[folder + "e.ko.xz"]
check("modules: one is missing", refuses(lambda: q.module_order(files), "no module e"))

tar = io.BytesIO()
with tarfile.open(fileobj=tar, mode="w:xz") as t:
    for name in ("./usr/bin/busybox", "./usr/share/doc"):
        info = tarfile.TarInfo(name)
        info.size = 4
        t.addfile(info, io.BytesIO(b"four"))


def member(name, data):
    return b"%-16s%-12d%-6d%-6d%-8s%-10d`\n" % (name, 0, 0, 0, b"100644", len(data)) + data + b"\n" * (len(data) % 2)


deb = b"!<arch>\n" + member(b"debian-binary", b"2.0") + member(b"data.tar.xz", tar.getvalue())
check("package: only what is asked for", q.deb_files(deb, lambda p: p.endswith("busybox")) == {"usr/bin/busybox": b"four"})
check("package: without data", refuses(lambda: q.deb_files(deb[:72], bool), "no data"))
q.PAUSE, q.fetch = 0, lambda url: b"also wrong"
q.DEBS["test"] = ("x/test.deb", hashlib.sha256(b"right").hexdigest())
path = os.path.join(T.name, "test.deb")
for content, ok in ((b"right", True), (b"wrong", False)):
    with open(path, "wb") as f:
        f.write(content)
    if ok:
        check("package: right sum", q.package(T.name, "test") == b"right")
    else:
        check("package: wrong sum", refuses(lambda: q.package(T.name, "test"), "wrong checksum"))
        check("package: a wrong one is not kept", not os.path.exists(path))

archive = q.cpio([("bin", 0o040755, b""), ("bin/x", 0o100755, b"12345")])
check("initramfs: in fours", len(archive) % 4 == 0 and archive.startswith(b"070701"))
at = archive.index(b"bin/x\0") - 110
check("initramfs: size, mode and content", int(archive[at + 54:at + 62], 16) == 5 and int(archive[at + 14:at + 22], 16) == 0o100755
      and archive[at:].split(b"bin/x\0", 1)[1].lstrip(b"\0").startswith(b"12345"))

# --- the part inside the computer has to do what the player does ------------------------------------------
init = open(os.path.join(HERE, "qemu-a55", "init")).read()
player = "".join(open(os.path.join(ROOT, "initramfs", "root-a55", n)).read() for n in ("init", "menu.sh"))
for options in ("rw,gid=3010,fmask=0002,dmask=0002,utf8,shortname=mixed",):
    check("p29 with the options of /init", options in init and options in player)
for n in (19, 27):
    check(f"p{n} read-only, as menu.sh does", f"-t ext4 -o ro /dev/block/mmcblk0p{n}" in init and f"-t ext4 -o ro /dev/block/mmcblk0p{n}" in player)
check("start-musicos.sh is the one of the player", os.path.samefile(q.START, os.path.join(ROOT, "initramfs", "root-a55", "start-musicos.sh"))
      and "sed" not in "".join(line for line in init.splitlines() if "start-musicos" in line))
check("install=yes only in the scenario allow", init.count("install=yes") == 1
      and init.index("\nallow)") < init.index("install=yes") < init.index("\nstart | old)"))

print(f"a55-qemu-test: {good} of {good + bad} passed")
sys.exit(1 if bad else 0)
