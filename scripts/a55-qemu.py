#!/usr/bin/env python3
"""a55-qemu.py - does the finished NW-A55 image start?  In an emulated computer.

    a55-qemu.py --image rootfs-a.ext4 --work FOLDER --packages FOLDER
                --report FILE --console FILE
                [--short] [--cc COMPILER] [--qemu PROGRAM] [--qemu-option=OPTION ...]

An ARM computer of QEMU (machine virt) with Debian's kernel 6.12 and an SD card
that has the partitions 19, 27 and 29 of the player, so that they get the same
names and numbers there: mmcblk0p27 is 179:27.  Every scenario is one start of
that computer with the same card; qemu-a55/init does its part.

  prepare  p19, p27 and p29 made anew, the image copied to both slots
  refused  start-musicos.sh, unchanged, with the image as it was built: it says
           install=no, so nothing is mounted and nothing remembered
  allow    install=yes in slot a, in the copy on that card and nowhere else
  start    start-musicos.sh for slot b: refused, slot a comes next and starts, up
           to a musicosd and a musicos-webd that answer, also with files from
           the disk, with dbus, avahi and dropbear
  old      the same from the card as it was before start, but every program gets
           ENOSYS for the calls that came after Linux 3.10 (qemu-a55/old-kernel.c)

  trial    as old, and nobody confirms: S00a55-trial restarts the computer after
           5 minutes; the marker for Sony's system is still there then
  confirm  as old, confirmed over musicosd: no restart, also a minute after the
           time; then musicos-shutdown switches the computer off
  off      looks at the disks confirm has left: all clean, unmounted or read-only at
           the end.  trial has shown that a restart without that is noticed

--short leaves out all but prepare, allow and start: for a55-mistakes.py, which
only asks whether a broken service is noticed.  Never a reason to call an image good.

--packages keeps what was downloaded, for the next time; the checksum is looked
at every time.

A green result means "works in QEMU", never "works on the A55": see LIMITS.

Exit status: 0 good, 1 errors, 2 the test could not run.
"""
from __future__ import annotations

import argparse
import hashlib
import http.client
import io
import lzma
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tarfile
import time
import urllib.request
import uuid
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ext4_features  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
START = os.path.join(HERE, "..", "initramfs", "root-a55", "start-musicos.sh")

# From snapshot.debian.org, where a file stays when Debian has a newer one.
SNAPSHOT = "https://snapshot.debian.org/archive/debian/20261229T000000Z/pool/main/"
KERNEL = "6.12.117+deb13-armmp"
DEBS = {
    "kernel": ("l/linux/linux-image-6.12.117+deb13-armmp_6.12.117-1_armhf.deb",
               "5eaa6e3941a84c91e9327fa28c63ce39b18834481d1247295e2715ad60fe70ea"),
    "busybox": ("b/busybox/busybox-static_1.37.0-6+b9_armhf.deb",
                "8b35210e08d559ecc0ddb660dd96f6f9694f69eb27f1dc608f5eeda56d94509e"),
}
MODULES = ["sdhci-pci", "virtio_blk", "loop", "crc32c_generic", "ext4", "vfat",
           "nls_cp437", "nls_ascii", "nls_iso8859-1", "nls_utf8"]

MIB = 1024 * 1024
CARD = 1024 * MIB        # a power of two, QEMU wants that
PARTS = {19: (1, 16), 27: (17, 600), 29: (617, 400)}   # number: first MiB, MiB
SECONDS = {"prepare": 900, "refused": 300, "allow": 600, "start": 400, "old": 400,
           "trial": 1200, "confirm": 1200, "off": 300}   # about 5 times what a Mac needs
SHORT = ("prepare", "allow", "start")   # with --short
FRESH = ("old", "trial", "confirm")     # begin with the card from before "start", and are behind the filter
RESTARTS = ("trial", "confirm")         # may restart; anywhere else that is the end
TRIAL = 300                             # seconds, from S00a55-trial
# What the kernel says when a program or it itself crashes; needs print-fatal-signals=1.
CRASH = re.compile("fatal signal|Oops|segfault|unhandled|BUG:|Kernel panic|Out of memory")
MESSAGE = re.compile(CRASH.pattern + "|a55test: |musicos-trial: |musicos-shutdown: ")


LIMITS = """\
What this does not say: it is not Sony's kernel.  "old" only takes away the calls
that 3.10 does not have.  New options of old calls, and what Sony has switched off
in its kernel, are not tested.  Nor are the display, touch, buttons, Mali, sound
and its safety, USB, the hardware watchdog, sleep and the start from our /init."""


class CannotRun(Exception):
    pass


# --- the computer --------------------------------------------------------------------
TRIES, PAUSE = 4, 10      # seconds, twice as long each time


def fetch(url: str) -> bytes:
    with urllib.request.urlopen(url, timeout=120) as answer:
        return answer.read()


def package(folder: str, name: str) -> bytes:
    """From the folder or from Debian; the right checksum either way."""
    path, wanted = DEBS[name]
    file = os.path.join(folder, os.path.basename(path))
    if os.path.exists(file):
        data = read(file)
        if hashlib.sha256(data).hexdigest() == wanted:
            return data
        print(f"a55-qemu: wrong checksum in {folder}, once more from Debian: {os.path.basename(path)}", file=sys.stderr)
        os.remove(file)
    why = ""
    for n in range(TRIES):
        if n:
            time.sleep(PAUSE * 2 ** (n - 1))
        try:
            data = fetch(SNAPSHOT + path.replace("+", "%2B"))
        except (OSError, http.client.HTTPException) as error:
            why = f"cannot download {path}: {error}"
            continue
        if hashlib.sha256(data).hexdigest() == wanted:
            os.makedirs(folder, exist_ok=True)
            with open(file + ".new", "wb") as out:
                out.write(data)
            os.replace(file + ".new", file)
            return data
        why = f"wrong checksum: {path}"
    raise CannotRun(f"{why} ({TRIES} times)")


def deb_files(deb: bytes, wanted) -> dict[str, bytes]:
    """Path without the leading ./ -> content, for the paths wanted() says yes to."""
    at = 8
    while at + 60 <= len(deb):
        name, size = deb[at:at + 16].decode().strip().rstrip("/"), int(deb[at + 48:at + 58])
        if name.startswith("data.tar"):
            with tarfile.open(fileobj=io.BytesIO(deb[at + 60:at + 60 + size])) as tar:
                return {m.name[2:]: tar.extractfile(m).read() for m in tar
                        if m.isfile() and wanted(m.name[2:])}
        at += 60 + size + size % 2
    raise CannotRun("no data in the package")


def module_order(files: dict[str, bytes]) -> list[tuple[str, bytes]]:
    """MODULES and whatever they need, each behind what it needs."""
    known = {os.path.basename(p)[:-len(".ko.xz")].replace("-", "_"): p for p in files if p.endswith(".ko.xz")}
    order: dict[str, bytes] = {}

    def add(name: str) -> None:
        name = name.replace("-", "_")
        if name in order:
            return
        if name not in known:
            raise CannotRun(f"the kernel package has no module {name}")
        data = lzma.decompress(files[known[name]])
        needs = re.search(rb"\0depends=([^\0]*)", data)
        for other in needs.group(1).decode().split(",") if needs else []:
            if other:
                add(other)
        order[name] = data

    for name in MODULES:
        add(name)
    return list(order.items())


def cpio(files: list[tuple[str, int, bytes]]) -> bytes:
    out = bytearray()
    for number, (name, mode, data) in enumerate(files + [("TRAILER!!!", 0, b"")], 1):
        head = [number, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name) + 1, 0]
        out += b"070701" + b"".join(b"%08X" % x for x in head) + name.encode() + b"\0"
        out += b"\0" * (-len(out) % 4) + data
        out += b"\0" * (-len(out) % 4)
    return bytes(out)


def read(path: str) -> bytes:
    with open(path, "rb") as f:
        return f.read()


def old_kernel(work: str, cc: str) -> bytes:
    """The program with the filter, for ARM."""
    out = os.path.join(work, "old-kernel")
    subprocess.run([cc, "-Os", "-marm", "-static", "-nostdlib", "-ffreestanding", "-fno-stack-protector",
                    "-o", out, os.path.join(HERE, "qemu-a55", "old-kernel.c")], check=True)
    return read(out)


def first_programs(work: str, packages: str, cc: str) -> tuple[str, str]:
    """Kernel and initramfs as files."""
    kernel = deb_files(package(packages, "kernel"), lambda p: p.startswith("boot/vmlinuz") or p.endswith(".ko.xz"))
    busybox = deb_files(package(packages, "busybox"), lambda p: p.endswith("bin/busybox"))
    modules = module_order(kernel)
    files = [(d, 0o040755, b"") for d in ("sbin", "modules", "dev")]
    files += [("sbin/busybox", 0o100755, next(iter(busybox.values()))),
              ("init", 0o100755, read(os.path.join(HERE, "qemu-a55", "init"))),
              ("probe", 0o100755, read(os.path.join(HERE, "qemu-a55", "probe"))),
              ("old-kernel", 0o100755, old_kernel(work, cc)),
              ("start-musicos.sh", 0o100755, read(START)),
              ("modules/order", 0o100644, "".join(f"{n}.ko\n" for n, _ in modules).encode())]
    files += [(f"modules/{n}.ko", 0o100644, data) for n, data in modules]
    paths = os.path.join(work, "vmlinuz"), os.path.join(work, "initramfs")
    for path, data in zip(paths, (next(v for k, v in kernel.items() if "vmlinuz" in k), cpio(files))):
        with open(path, "wb") as out:
            out.write(data)
    return paths


def make_card(path: str) -> None:
    """An empty card with a GPT, the partitions under the numbers of the player."""
    entries = bytearray(128 * 128)
    for number, (first, size) in PARTS.items():
        at = (number - 1) * 128
        entries[at:at + 16] = uuid.UUID("0FC63DAF-8483-4772-8E79-3D69D8477DE4").bytes_le
        entries[at + 16:at + 32] = uuid.uuid5(uuid.NAMESPACE_DNS, f"p{number}").bytes_le
        struct.pack_into("<QQ", entries, at + 32, first * 2048, (first + size) * 2048 - 1)
    last = CARD // 512 - 1

    def header(here: int, there: int, table: int) -> bytes:
        def pack(crc: int) -> bytes:
            return struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, crc, 0, here, there, 34, last - 33,
                               uuid.uuid5(uuid.NAMESPACE_DNS, "a55").bytes_le, table, 128, 128, zlib.crc32(entries))
        return pack(zlib.crc32(pack(0))).ljust(512, b"\0")

    protective = bytearray(512)
    struct.pack_into("<B3sB3sII", protective, 446, 0, b"\0\2\0", 0xEE, b"\xff\xff\xff", 1, last)
    protective[510:] = b"\x55\xaa"
    with open(path, "wb") as f:
        f.truncate(CARD)
        f.write(bytes(protective) + header(1, last, 2) + entries)
        f.seek((last - 32) * 512)
        f.write(bytes(entries) + header(last, 1, last - 32))


def copy_card(old: str, new: str) -> None:
    """Without writing what is empty, which is most of it."""
    with open(old, "rb") as a, open(new, "wb") as b:
        b.truncate(CARD)
        while True:
            data = a.read(MIB)
            if not data:
                break
            if data.count(0) != len(data):
                b.seek(a.tell() - len(data))
                b.write(data)


class Computer:
    def __init__(self, qemu: list[str], work: str, image: str, console, packages: str, cc: str):
        self.qemu, self.work, self.image, self.console = qemu, work, image, console
        self.kernel, self.initramfs = first_programs(work, packages, cc)
        self.card = os.path.join(work, "card.img")
        make_card(self.card)

    def start(self, scenario: str) -> list[str]:
        """What the scenario has said, line by line."""
        port = os.path.join(self.work, "port.txt")
        open(port, "wb").close()
        # Without highmem=off the PCI bus is above 4 GiB, where this kernel cannot reach.
        command = self.qemu + ([] if scenario in RESTARTS else ["-no-reboot"]) + [
            "-M", "virt,highmem=off", "-cpu", "cortex-a7", "-smp", "2", "-m", "512", "-nodefaults",
            "-display", "none", "-serial", "stdio",
            "-kernel", self.kernel, "-initrd", self.initramfs,
            "-append", f"console=ttyAMA0 panic=-1 loglevel=7 print-fatal-signals=1 a55test={scenario}",
            "-drive", f"if=none,id=card,format=raw,file={self.card}",
            "-device", "sdhci-pci", "-device", "sd-card,drive=card",
            "-drive", f"if=none,id=image,format=raw,readonly=on,file={self.image}",
            "-device", "virtio-blk-pci,drive=image",
            "-device", "virtio-serial-pci", "-chardev", f"file,id=port,path={port}",
            "-device", "virtserialport,chardev=port,name=a55test"]
        self.console.write(f"\n===== {scenario}\n".encode())
        self.console.flush()
        began = self.console.tell()
        with subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=self.console,
                              stderr=subprocess.STDOUT, start_new_session=True) as run:
            try:
                code = run.wait(SECONDS[scenario])
                note = [] if code == 0 else [f"qemu code={code}"]
            except subprocess.TimeoutExpired:
                note = [f"too slow={SECONDS[scenario]} s"]
            finally:
                if run.poll() is None:
                    os.killpg(run.pid, signal.SIGKILL)
        with open(port, encoding="utf-8", errors="replace") as f:
            said = f.read().splitlines() + note
        with open(self.console.name, "rb") as f:
            f.seek(began)
            lines = f.read().decode("utf-8", "replace").splitlines()
        return said + [f"console:{line.rstrip()}" for line in lines if MESSAGE.search(line)]


# --- what has to be true ---------------------------------------------------------------
class Verdict:
    def __init__(self) -> None:
        self.lines: list[str] = []
        self.bad = 0

    def check(self, what: str, good: bool, instead: str = "") -> None:
        self.lines.append(f"{'ok  ' if good else 'BAD '} {what}" + ("" if good or not instead else f": {instead}"))
        self.bad += not good


def value(said: list[str], name: str) -> str:
    """The one value of a name; nothing when it is missing or there twice."""
    found = [line[len(name) + 1:] for line in said if line.startswith(name + "=")]
    return found[0] if len(found) == 1 else ""


def text(said: list[str], name: str) -> list[str]:
    return [line[len(name) + 1:] for line in said if line.startswith(name + ":")]


def ended(v: Verdict, scenario: str, said: list[str]) -> None:
    failed = [line for line in said if line.startswith(("failed=", "too slow=", "qemu code="))]
    v.check(f"{scenario}: came to its end", value(said, "scenario") == scenario and value(said, "end") == "0"
            and not failed, "; ".join(failed) or "stopped before")


REFUSED = "refused /opt3/musicOS/rootfs-{}.ext4: device=a55 1 of 1 lines, install=yes 0 of 1"


def has(lines: list[str], end: str) -> bool:
    return any(line.endswith(end) for line in lines)


def judge(v: Verdict, scenario: str, said: list[str], image_sum: str) -> None:
    ended(v, scenario, said)
    log = text(said, "boot.log")
    if scenario == "prepare":
        for slot in "ab":
            v.check(f"slot {slot} is the image as built", value(said, f"sum {slot}") == f"{image_sum}  -")
        v.check("partitions have the numbers of the player",
                "p19=179:19 p27=179:27 p29=179:29" in said)
    elif scenario == "refused":
        v.check("start-musicos.sh refuses", value(said, "start code") == "1", value(said, "start code"))
        for slot in "ab":
            v.check(f"boot.log says why, slot {slot}", has(log, REFUSED.format(slot)))
        v.check("nothing to start is handed over", "image.missing=1" in said and "init.missing=1" in said)
        v.check("boot.default is not written", "boot.default.missing=1" in said)
        v.check("nothing stays mounted", value(said, "newroot mounts") == "0", value(said, "newroot mounts"))
        v.check("no loop device stays in use", "loops=" in said, value(said, "loops"))
    elif scenario == "allow":
        diff = [line for line in text(said, "diff") if line[:1] in "+-<>" and not line.startswith(("+++", "---"))]
        v.check("only install= was changed", [line.lstrip("+-<> ") for line in diff] == ["install=no", "install=yes"],
                str(diff))
        v.check("slot b is still the image as built", value(said, "sum b") == f"{image_sum}  -")
        v.check("slot a is another file now", value(said, "sum a") not in ("", f"{image_sum}  -"))
    elif scenario == "trial":
        judge_trial(v, said)
    elif scenario == "confirm":
        judge_confirm(v, said)
    elif scenario == "off":
        judge_off(v, said)
    else:
        judge_start(v, said, log)
    if scenario == "old":
        judge_old(v, said)
    if scenario in FRESH:
        v.check("the filter is on", value(said, "filter") == "on")


def judge_start(v: Verdict, said: list[str], log: list[str]) -> None:
    v.check("start-musicos.sh finds an image", value(said, "start code") == "0", value(said, "start code"))
    v.check("slot b refused first", has(log, REFUSED.format("b")))
    v.check("then slot a", text(said, "image") == ["/opt3/musicOS/rootfs-a.ext4"], str(text(said, "image")))
    v.check("slot a is remembered", text(said, "boot.default") == ["a"], str(text(said, "boot.default")))
    judge_up(v, said, "dmesg")
    v.check("musicosd still answers 20 s later", value(said, "musicosd later") == "0")
    pid = value(said, "musicosd pid")
    v.check("it is the same musicosd", pid.isdigit() and pid == value(said, "musicosd pid later"))
    v.check("the trial counts", value(said, "trial left").isdigit() and 0 < int(value(said, "trial left")) < 300)
    mounts = {m.split()[1]: m.split() for m in text(said, "mount") if len(m.split()) > 3}
    for where, device, kind, mode in (("/", "/dev/loop0", "ext4", "ro"), ("/data", "/dev/loop1", "ext4", "rw"),
                                      ("/opt3", "/dev/block/mmcblk0p27", "ext4", "rw"),
                                      ("/contents", "/dev/block/mmcblk0p29", "vfat", "rw")):
        m = mounts.get(where, ["nothing"] * 4)
        v.check(f"{where} is {device}, {kind}, {mode}",
                [m[0], m[2], m[3].split(",")[0]] == [device, kind, mode], " ".join(m[:4]))
    v.check("the sound tables are missing and dac.log says so",
            sum("the player stays silent" in line for line in text(said, "dac")) == 2, str(text(said, "dac")))
    judge_services(v, said)
    judge_data(v, value(said, "data features"))
    v.check("the messages of the kernel were read", bool(text(said, "dmesg")))


def judge_up(v: Verdict, said: list[str], messages: str) -> None:
    v.check("musicosd answers", value(said, "musicosd code").startswith("0 "), value(said, "musicosd code"))
    v.check("all services were started", value(said, "rcS ended") == "yes")
    dead = [line for line in text(said, messages) if CRASH.search(line)]
    v.check("no program crashed", not dead, "; ".join(dead[:3]))


def judge_services(v: Verdict, said: list[str]) -> None:
    v.check("musicos-webd answers", value(said, "webd").startswith("{") and '"' in value(said, "webd"), value(said, "webd"))
    judge_pages(v, said)
    v.check("dropbear answers", value(said, "dropbear").startswith("SSH-2.0-"), value(said, "dropbear"))
    v.check("avahi says it runs", value(said, "avahi code") == "0", value(said, "avahi code"))
    v.check("dbus answers", value(said, "dbus code") == "0", value(said, "dbus code"))
    for name in SERVICES:
        v.check(f"{name} is there at the end", value(said, f"pid {name}").isdigit())


def judge_pages(v: Verdict, said: list[str]) -> None:
    """Only a webd that can ask for the kind of a file gives these, see qemu-a55/probe."""
    page = "\n".join(text(said, "page"))
    script = value(said, "asset")
    v.check("the first page is the one of webui", '<div id="root">' in page, page or "nothing")
    v.check("it names its script", bool(re.fullmatch(r"/assets/[\w.-]+\.js", script)) and f'src="{script}"' in page, script)
    for name, what in (("index", "the first page"), ("asset", "its script")):
        answer, file = value(said, f"{name} answer"), value(said, f"{name} file")
        v.check(f"musicos-webd gives {what} as it is on the disk",
                bool(re.fullmatch("[0-9a-f]{64}  -", file)) and file != NOTHING and answer == file, f"{answer}, not {file}")


WORKS = "qemu: works in QEMU"            # the last line, only after the whole test
NOTHING = hashlib.sha256(b"").hexdigest() + "  -"
SERVICES = ("musicosd", "musicos-webd", "dropbear", "avahi-daemon", "dbus-daemon")


def judge_data(v: Verdict, digits: str) -> None:
    """The file system S00musicos has made with the mkfs.ext4 of the image."""
    what = "the features of /data are all known to Linux 3.10"
    try:
        words = bytes.fromhex(digits)
    except ValueError:
        words = b""
    if len(words) != ext4_features.SIZE or "extent" not in ext4_features.names(words):
        v.check(what, False, f"cannot be read: {digits}")
        return
    wrong = ext4_features.forbidden(words, mounted=True)
    v.check(what, not wrong, ", ".join(wrong))


def judge_old(v: Verdict, said: list[str]) -> None:
    for call in ("getrandom", "statx"):
        v.check(f"this kernel has {call}", value(said, f"before {call}") == "there")
        v.check(f"behind the filter it says ENOSYS to {call}", value(said, f"after {call}") == "ENOSYS")
        v.check(f"inside musicOS too: {call}", value(said, f"inside {call}") == "ENOSYS")
    for name in ("init",) + SERVICES:
        v.check(f"{name} runs behind the filter", value(said, f"seccomp {name}") == "2")


# --- the trial start and switching off
def at(said: list[str], words: str) -> float:
    """Second since the start at which the kernel's messages say that, once."""
    found = [m for m in (re.search(r"\[ *(\d+\.\d+)\] " + re.escape(words), line) for line in text(said, "console")) if m]
    return float(found[0].group(1)) if len(found) == 1 else -1.0


def disk(said: list[str], name: str) -> str:
    """How it was left: "clean", "in use" or what else is wrong."""
    state = value(said, f"disk {name}")
    if name == "p29":
        return {"00": "clean", "01": "in use"}.get(state, f"cannot be read: {state}")
    try:
        block = bytes.fromhex(state)
    except ValueError:
        block = b""
    if len(block) != 48 or block[:2] != b"\x53\xef":
        return f"cannot be read: {state}"
    if "needs_recovery" in ext4_features.names(block[36:48]):
        return "in use"
    return "clean" if block[2:4] == b"\1\0" else f"state {block[2:4].hex()}"


DISKS = {"p27": "/opt3", "p29": "/contents", "data": "/data"}


def judge_running(v: Verdict, said: list[str]) -> None:
    """What trial and confirm have in common."""
    judge_up(v, said, "console")
    v.check("the time of the trial runs", at(said, f"musicos-trial: restart in {TRIAL} s unless confirmed") > 0)


def judge_trial(v: Verdict, said: list[str]) -> None:
    console = [line for line in said if line.startswith("console:")]
    lines = [line for line in said if not line.startswith("console:")]
    split = lines.index("restarted=yes") if "restarted=yes" in lines else len(lines)
    before, after = lines[:split], lines[split:]
    judge_running(v, said)
    for name in ("p27", "p29"):
        v.check(f"{DISKS[name]} was clean before", disk(before, name) == "clean", disk(before, name))
    v.check("musicosd does not confirm without the screen", has(text(before, "confirm without the screen"), "the trial screen is not visible"),
            str(text(before, "confirm without the screen")))
    begin, end = at(console, f"musicos-trial: restart in {TRIAL} s unless confirmed"), at(console, "musicos-trial: not confirmed, restart")
    v.check("S00a55-trial says that it restarts, after 5 minutes", end > 0 and TRIAL <= end - begin < TRIAL * 1.2,
            f"{end - begin:.0f} s" if end > 0 else "says nothing")
    alive = [line for line in console if "a55test: " in line][-1:]
    last = re.search(r"a55test: \d+ musicosd=0 left=(\d+) ok=$", "".join(alive))
    v.check("musicosd answered until then", bool(last) and int(last.group(1)) <= 40, str(alive))
    v.check("the computer has restarted", split < len(lines))
    files = text(after, "file")
    v.check("the marker for Sony's system is still there", "boot.menu" in files and "boot.ok" not in files, str(files))
    for name, where in DISKS.items():
        v.check(f"{where} was in use, and that is noticed", disk(after, name) == "in use", disk(after, name))


def judge_confirm(v: Verdict, said: list[str]) -> None:
    judge_running(v, said)
    for name in ("p27", "p29"):
        v.check(f"{DISKS[name]} was clean before", disk(said, name) == "clean", disk(said, name))
    left = value(said, "confirmed with left")
    v.check("confirmed within the time", left.isdigit() and 0 < int(left) < TRIAL, left)
    v.check("S00a55-trial says so", at(said, "musicos-trial: confirmed") > 0)
    now = text(said, "now")
    v.check("the marker for Sony's system was there", "boot.menu" in text(said, "file"), str(text(said, "file")))
    v.check("the marker for Sony's system is gone", "boot.ok" in now and "boot.menu" not in now, str(now))
    v.check("nobody counts any more", value(said, "left later") == left and value(said, "counter") == "0",
            f"{value(said, 'left later')}, {value(said, 'counter')} programs")
    v.check("no restart", "restarted=yes" not in said and at(said, "musicos-trial: not confirmed, restart") < 0)
    v.check("musicosd still answers a minute after the time", value(said, "musicosd later") == "0")
    down = [line for line in text(said, "console") if "musicos-shutdown: " in line]
    v.check("musicos-shutdown gets to its end", at(said, "musicos-shutdown: begin poweroff") > 0
            and at(said, "musicos-shutdown: shutting down") > at(said, "musicos-shutdown: begin poweroff"), str(down))
    # Its time limit is not a complaint: shutdown_times() tells, for a person to judge.
    wrong = [line for line in down if WRONG.search(line) and "musicos-shutdown: timeout after " not in line]
    v.check("and has nothing to complain about", not wrong, "; ".join(wrong))


WRONG = re.compile("fail|abort|busy|still|has not arrived")


def shutdown_times(said: list[str]) -> list[str]:
    """How long musicos-shutdown needed for each step, from the kernel's messages."""
    steps = [(float(m.group(1)), m.group(2)) for m in
             (re.search(r"\[ *(\d+\.\d+)\] musicos-shutdown: (.*)", line) for line in text(said, "console")) if m]
    if not steps:
        return ["musicos-shutdown: no messages"]
    out = ["musicos-shutdown, seconds since its begin, and until the next message:"]
    for (now, words), later in zip(steps, [s[0] for s in steps[1:]] + [None]):
        out.append(f"  {now - steps[0][0]:6.1f} {'' if later is None else f'{later - now:.1f}':>6}  {words}")
    late = [words for _, words in steps if words.startswith("timeout after ")]
    out.append(f"NOTE its time limit was over: {late[0]}" if late else "its time limit was not reached")
    return out


def judge_off(v: Verdict, said: list[str]) -> None:
    files = text(said, "file")
    v.check("the marker for Sony's system stays away", "boot.ok" in files and "boot.menu" not in files, str(files))
    v.check("slot a is still remembered", text(said, "boot.default") == ["a"], str(text(said, "boot.default")))
    for name, where in DISKS.items():
        v.check(f"{where} is clean after that", disk(said, name) == "clean", disk(said, name))


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--image", "--work", "--packages", "--report", "--console"):
        p.add_argument(name, required=True)
    p.add_argument("--cc", default="arm-linux-gnueabihf-gcc", help="a compiler for 32-bit ARM")
    p.add_argument("--qemu", default="qemu-system-arm")
    p.add_argument("--qemu-option", action="append", default=[])
    p.add_argument("--short", action="store_true")
    a = p.parse_args()
    qemu = [a.qemu] + a.qemu_option
    v = Verdict()
    try:
        for program in (a.qemu, a.cc):
            if not shutil.which(program):
                raise CannotRun(f"no {program}")
        version = subprocess.run([a.qemu, "--version"], capture_output=True, text=True, check=True).stdout.splitlines()[0]
        os.makedirs(a.work, exist_ok=True)
        before = hashlib.sha256(read(a.image)).hexdigest()
        with open(a.report, "w", encoding="utf-8") as report, open(a.console, "wb") as console:
            def tell(line: str) -> None:
                print(line, flush=True)
                report.write(line + "\n")
            tell(f"qemu={version}")
            for name, (path, digest) in DEBS.items():
                tell(f"{name} package={os.path.basename(path)} sha256={digest}")
            tell(f"image sha256={before}")
            computer = Computer(qemu, a.work, os.path.abspath(a.image), console, a.packages, a.cc)
            fresh = computer.card + ".fresh"
            for scenario in SHORT if a.short else SECONDS:
                if scenario == "start":
                    copy_card(computer.card, fresh)
                elif scenario in FRESH:      # as if the ones since had not been
                    copy_card(fresh, computer.card)
                said = computer.start(scenario)
                judge(v, scenario, said, before)
                tell(f"--- {scenario}")
                for line in v.lines:
                    tell(line)
                v.lines = []
                report.write("".join(f"     | {line}\n" for line in said))
                if scenario == "confirm":
                    for line in shutdown_times(said):
                        tell(line)
                if scenario == "allow":
                    tell(f"changed copy in slot a, install=yes instead of install=no: sha256={value(said, 'sum a')[:64]}")
                if value(said, "end") != "0" and scenario in ("prepare", "refused", "allow"):
                    tell("the rest needs this one")
                    break
            v.check("the image itself is unchanged", hashlib.sha256(read(a.image)).hexdigest() == before)
            tell(v.lines[-1])
            tell(LIMITS)
            tell(f"qemu: {v.bad} errors" if v.bad else "qemu: no errors in the short test" if a.short else WORKS)
    except (CannotRun, OSError, subprocess.SubprocessError) as error:
        print(f"a55-qemu: {error}", file=sys.stderr)
        return 2
    return 1 if v.bad else 0


if __name__ == "__main__":
    sys.exit(main())
