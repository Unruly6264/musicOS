#!/usr/bin/env python3
"""a55-mistakes.py - would the checks of the finished NW-A55 image notice a mistake?

    a55-mistakes.py --images FOLDER --out BUILDROOT_OUTPUT --commit SHA --work NEW_FOLDER
                    --qemu-report FILE --packages FOLDER --report FILE
                    [--cc COMPILER] [--qemu PROGRAM] [--qemu-option=OPTION ...]

The checks have tests of their own, with made-up images.  This takes the image
that was really built, makes one mistake in a copy of it, and the right check has
to refuse that copy, for the right reason and for no other:

  a file nobody knows              image-guard.py
  a library is missing             a55-image-check.py
  a program for a newer kernel     kernel-310-check.py
  a service that does not start    a55-qemu.py --short, and only that one

First a copy without a mistake: it has to pass the first three.  For QEMU that
proof is --qemu-report, from the whole test of the same image in the same run.

The image is only read.  Every copy says install=no like the image, is made below
--work and is removed there; whoever calls this removes --work as well.  The bad
files are made up here, byte by byte, and hold nothing of anybody.

Exit status: 0 every mistake was noticed, 1 one was not, 2 this could not run.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))


def module(name: str):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(HERE, name + ".py"))
    found = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(found)
    return found


qemu_test, complete = module("a55-qemu"), module("a55-image-check")

LIMIT = 300                     # seconds for one check; more than that ends everything
GUARD, KERNEL, COMPLETE = "image-guard.py", "kernel-310-check.py", "a55-image-check.py"
CONTROLS = (GUARD, KERNEL, COMPLETE)
IMAGE, SECOND, MANIFEST = "rootfs-a.ext4", "rootfs-b.ext4", "musicos-rootfs.manifest"

UNKNOWN = "/usr/share/a55-mistake.txt"
PROGRAM = "/usr/sbin/avahi-dnsconfd"    # from a package, and nothing needs it
SERVICE = "/usr/sbin/avahi-daemon"      # what S50avahi-daemon starts
LIBRARY = "libavahi-core.so.7"          # what it needs


class CannotRun(Exception):
    pass


def read(path: str) -> bytes:
    with open(path, "rb") as f:
        return f.read()


def program_for(kernel: tuple[int, int, int]) -> bytes:
    """The least that is a program for ARM and says how old the kernel may be.
    It has no code."""
    note = struct.pack("<3I4s4I", 4, 16, 1, b"GNU\0", 0, *kernel)
    at = 52 + 32                        # behind the header and one segment
    names = b"\0.shstrtab\0"
    sections = at + len(note) + len(names) + 1
    head = b"\x7fELF\1\1\1".ljust(16, b"\0") + struct.pack(
        "<2H5I6H", 2, 40, 1, 0, 52, sections, 0x5000000, 52, 32, 1, 40, 2, 1)
    segment = struct.pack("<8I", 4, at, 0x10000 + at, 0x10000 + at, len(note), len(note), 4, 4)
    table = bytes(40) + struct.pack("<10I", 1, 3, 0, 0, at + len(note), len(names), 0, 0, 1, 0)
    return head + segment + note + names + b"\0" + table


# What is wrong, the file, what is put there (None: only taken away), who has to
# notice, and every reason that one may give.
MISTAKES = (
    ("a file nobody knows", UNKNOWN, b"A mistake on purpose, scripts/a55-mistakes.py.\n",
     GUARD, re.escape(UNKNOWN) + ": of unknown origin"),
    ("a library is missing", LIBRARY, None,
     COMPLETE, r"/\S+ needs " + re.escape(LIBRARY) + ", which is not in the image"),
    ("a program for a newer kernel", PROGRAM, program_for((3, 11, 0)),
     KERNEL, re.escape(PROGRAM) + r": made for Linux 3\.11\.0 or newer"),
    ("a service that does not start", SERVICE, b"#!/bin/sh\n# A mistake on purpose, scripts/a55-mistakes.py.\nexit 1\n",
     None, None),
)
# All that a55-qemu.py may find wrong with the last one, each once.
IN_QEMU = ["avahi says it runs: 1", "avahi-daemon is there at the end"]


def edit(image: str, path: str, data: bytes | None, there: bool, scratch: str) -> None:
    """Takes a file out of the image, or puts another one in."""
    folder, name = os.path.split(path)
    commands = [f"cd {folder}"] + ([f"rm {name}"] if there else [])
    if data is not None:
        with open(scratch, "wb") as f:
            f.write(data)
        commands += [f'write "{scratch}" {name}', f"sif {name} mode 0100755"]
    r = subprocess.run(["debugfs", "-w", "-f", "-", image], input="\n".join(commands) + "\n", capture_output=True,
                       text=True, check=False, timeout=LIMIT, env=dict(os.environ, LC_ALL="C"))
    # It ends with 0 whatever happens; what went wrong is only on stderr.
    said = [line for line in r.stderr.splitlines() if line.strip() and not re.match(r"debugfs \d", line)]
    if r.returncode or said:
        raise CannotRun(f"debugfs: {'; '.join(said[:3]) or r.returncode}")


def reasons(said: str, name: str) -> list[str]:
    """What a check has against the image, or nothing if it does not say how much."""
    lines = said.splitlines()
    for at, line in enumerate(lines):
        m = re.fullmatch(rf"BLOCKED by {re.escape(name)}: (\d+) reason\(s\)", line)
        if m:
            found = [other[2:] for other in lines[at + 1:] if other.startswith("  ")]
            return found if len(found) == int(m.group(1)) else []
    return []


class Report:
    def __init__(self, path: str):
        self.file, self.bad = open(path, "w", encoding="utf-8", errors="replace"), 0

    def tell(self, line: str) -> None:
        print(line, flush=True)
        self.file.write(line + "\n")
        self.file.flush()

    def check(self, what: str, good: bool, instead: str = "") -> bool:
        self.tell(f"{'ok  ' if good else 'BAD '} {what}" + ("" if good else ": " + instead.strip().replace("\n", " | ")[-600:]))
        self.bad += not good
        return good


class Copy:
    """A folder with the image as Buildroot leaves it, and what the checks make of it."""

    def __init__(self, a: argparse.Namespace, name: str):
        self.a, self.folder = a, os.path.join(a.work, name)
        self.images, self.tree, self.list = (os.path.join(self.folder, n) for n in ("images", "tree", "files.txt"))
        self.image = os.path.join(self.images, IMAGE)
        os.makedirs(self.images)
        shutil.copyfile(os.path.join(a.images, IMAGE), self.image)

    def finish(self, original: str) -> None:
        """The second slot and the manifest, so that they are no reason to refuse it."""
        self.sum = complete.sha256(self.image)
        shutil.copyfile(self.image, os.path.join(self.images, SECOND))
        manifest = read(os.path.join(self.a.images, MANIFEST))
        with open(os.path.join(self.images, MANIFEST), "wb") as f:
            f.write(manifest.replace(original.encode(), self.sum.encode()))

    def control(self, name: str) -> tuple[int, str]:
        more = {GUARD: ["--image", self.image, "--out", self.a.out, "--tree", self.tree, "--list", self.list],
                KERNEL: ["--tree", self.tree, "--list", self.list, "--report", os.path.join(self.folder, "kernel-310.txt")],
                COMPLETE: ["--images", self.images, "--tree", self.tree, "--list", self.list, "--commit", self.a.commit]}[name]
        r = subprocess.run([sys.executable, os.path.join(HERE, name), *more], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True, errors="replace", check=False, timeout=LIMIT)
        return r.returncode, r.stdout

    def files(self) -> dict[str, str]:
        """path -> everything image-guard.py has listed about it, but for folders"""
        with open(self.list, encoding="utf-8", errors="surrogateescape") as f:
            lines = [line.rstrip("\n").split("\t") for line in f]
        return {line[-1]: "\t".join(line) for line in lines if line[1][:2] != "04"}

    def not_for_a_player(self) -> bool:
        there = (os.path.join(self.images, MANIFEST), os.path.join(self.tree, "etc/musicos-release"))
        return all(complete.values(read(path), "install") == ["no"] for path in there)

    def remove(self) -> None:
        shutil.rmtree(self.folder)


def look(report: Report, copy: Copy, who: str | None, why: str | None) -> None:
    """All three checks; who has to refuse the copy, the others have to accept it."""
    for name in CONTROLS:
        code, said = copy.control(name)
        if name != who:
            report.check(f"{name} accepts it", code == 0, f"code {code}: {said}")
            continue
        found = reasons(said, name)
        right = code == 1 and bool(found) and all(re.fullmatch(why, reason) for reason in found)
        report.check(f"{name} refuses it, and only because: " + "; ".join(found if right else [why]), right, f"code {code}: {said}")
    report.check("the copy says install=no", copy.not_for_a_player())


def before(report: Report, a: argparse.Namespace, original: str) -> None:
    """What the whole test in QEMU has said about copies without a mistake."""
    lines = read(a.qemu_report).decode("utf-8", "replace").splitlines()
    good = (lines.count(f"image sha256={original}") == 1 and lines.count(qemu_test.WORKS) == 1
            and all(lines.count(f"--- {s}") == 1 for s in qemu_test.SHORT) and not any(line.startswith("BAD ") for line in lines))
    report.check(f"copies without a mistake have passed {', '.join(qemu_test.SHORT)} in this run, see qemu.txt", good,
                 "qemu.txt does not say so")


def in_qemu(report: Report, a: argparse.Namespace, copy: Copy) -> None:
    said = os.path.join(copy.folder, "qemu.txt")
    code = subprocess.run([sys.executable, os.path.join(HERE, "a55-qemu.py"), "--short", "--image", copy.image,
                           "--work", os.path.join(copy.folder, "qemu"), "--packages", a.packages, "--report", said,
                           "--console", os.path.join(copy.folder, "console.txt"), "--cc", a.cc, "--qemu", a.qemu,
                           *(f"--qemu-option={o}" for o in a.qemu_option)], stdout=subprocess.DEVNULL, check=False).returncode
    lines = read(said).decode("utf-8", "replace").splitlines() if os.path.exists(said) else []
    found = [line[5:] for line in lines if line.startswith("BAD ")]
    report.check("a55-qemu.py has started this copy", lines.count(f"image sha256={copy.sum}") == 1
                 and [line[4:] for line in lines if line.startswith("--- ")] == list(qemu_test.SHORT), str(lines[-3:]))
    report.check("a55-qemu.py refuses it, and only because: " + "; ".join(IN_QEMU), code == 1 and found == IN_QEMU, f"code {code}: {found}")


def run(report: Report, a: argparse.Namespace) -> None:
    original = complete.sha256(os.path.join(a.images, IMAGE))
    report.tell(f"image sha256={original}")
    report.tell("--- no mistake")
    copy = Copy(a, "good")
    copy.finish(original)
    report.check("the copy is the image", copy.sum == original, copy.sum)
    look(report, copy, None, None)
    before(report, a, original)
    if report.bad:
        report.tell("without this the rest would prove nothing")
        return
    listed, resolve = copy.files(), complete.Image(copy.tree, copy.list).resolve
    copy.remove()
    for number, (what, path, data, who, why) in enumerate(MISTAKES):
        report.tell(f"--- {what}")
        if path == LIBRARY:
            path = next((p for p in (resolve(f"{folder}/{LIBRARY}") for folder in complete.FOLDERS) if p in listed), "")
        if (path in listed) != (path != UNKNOWN):
            raise CannotRun(f"the image has changed, choose another file: {path or LIBRARY}")
        copy = Copy(a, f"mistake-{number}")
        edit(copy.image, path, data, path in listed, os.path.join(copy.folder, "forged"))
        copy.finish(original)
        report.tell(f"changed copy: {path} {'made up' if data else 'taken away'}, sha256={copy.sum}")
        look(report, copy, who, why)
        now = copy.files()
        differs = sorted(p for p in listed.keys() | now.keys() if listed.get(p) != now.get(p))
        report.check("nothing else was changed", differs == [path], str(differs[:5]))
        if data:
            report.check("the made-up file is in the copy", now.get(path, "").startswith(hashlib.sha256(data).hexdigest() + "\t"))
        if who is None:
            in_qemu(report, a, copy)
        copy.remove()


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--images", "--out", "--commit", "--work", "--qemu-report", "--packages", "--report"):
        p.add_argument(name, required=True)
    p.add_argument("--cc", default="arm-linux-gnueabihf-gcc")
    p.add_argument("--qemu", default="qemu-system-arm")
    p.add_argument("--qemu-option", action="append", default=[])
    a = p.parse_args()
    a.work, began = os.path.abspath(a.work), time.monotonic()
    os.environ["PATH"] += ":/usr/sbin:/sbin"
    report = Report(a.report)
    try:
        os.makedirs(a.work)             # a new one, or this ends here
        run(report, a)
    except (CannotRun, OSError, ValueError, subprocess.SubprocessError) as error:
        report.tell(f"BAD  a55-mistakes.py cannot go on: {type(error).__name__}: {error}")
        return 2
    report.tell(f"seconds={time.monotonic() - began:.0f}")
    report.tell(f"mistakes: {f'{report.bad} errors' if report.bad else f'all {len(MISTAKES)} were noticed'}")
    return 1 if report.bad else 0


if __name__ == "__main__":
    sys.exit(main())
