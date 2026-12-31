#!/usr/bin/env python3
"""image-guard.py - what is in the finished NW-A55 image, and where is it from?

    image-guard.py --image rootfs-a.ext4 --out BUILDROOT_OUTPUT --tree NEW_FOLDER
                   [--list FILE]
    image-guard.py --unpacked --tree FOLDER --out BUILDROOT_OUTPUT [--list FILE]

Reads the image itself with debugfs, not Buildroot's target/, and unpacks it to
NEW_FOLDER for the checks after this one.  --unpacked takes a folder instead, for
tests on a computer without debugfs; device nodes and the raw image are then not
looked at.

Every file has to come from a Buildroot package, from the overlay or board/a55
(then it must be the same, byte for byte) or from the short list MADE below.
Whatever its origin, nothing may look like a file of Sony or MediaTek, a volume
table, a dump of a player, a kernel module, a key or a serial number.  And
/etc/init.d may hold only what board/a55/services names.

--list writes every file with its SHA-256 and origin, to be compared with files
that must not leave the developer's computer.

It cannot recognise vendor data inside another file, unless that has one of the
known headers.  Exit status: 0 clean, 1 blocked, 2 the check could not run.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import mmap
import os
import re
import stat
import struct
import subprocess
import sys
import zlib

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BOARD = os.path.join(ROOT, "br2-external/board/musicos")

spec = importlib.util.spec_from_file_location("guard", os.path.join(HERE, "guard-private-files.py"))
guard = importlib.util.module_from_spec(spec)
spec.loader.exec_module(guard)

# Files that no package installs, each with who makes it.
MADE = [(re.compile(pattern + r"\Z"), origin) for pattern, origin in (
    (r"(?:usr/lib|etc)/os-release|etc/(?:hostname|issue|shells)", "buildroot"),
    (r"usr/lib/locale/[A-Za-z_]+(?:\.utf8|\.UTF-8)/(?:LC_[A-Z]+|LC_MESSAGES/SYS_LC_MESSAGES)", "buildroot"),
    (r"usr/lib/gconv/(?:[A-Za-z0-9_-]+\.so|gconv-modules)", "buildroot"),
    (r"usr/share/glib-2\.0/schemas/gschemas\.compiled", "buildroot"),
    (r"etc/musicos-release", "post-build"),
    (r"usr/share/licenses/buildroot/(?:manifest\.csv|licenses/.+)", "legal-info"),
)]
LINKS = {"etc/avahi/services": "/run/avahi/services", "root/.ssh": "/opt3/musicOS/data/ssh"}
FROM_A55 = {"etc/init.d/" + name: "a55/" + name for name in ("S00a55-trial", "S00b-a55log", "S17dac")}
LICENSES = "usr/share/licenses/musicOS/"
TEXT_ONLY = ("post-build", "legal-info")

# Libraries are what an image is made of.  The rest of the list stays forbidden,
# but alsa-utils brings recordings for speaker-test, and the web pages are there
# once more, packed.
DENY_EXT = guard.DENY_EXT - {"so"}
SOUNDS = re.compile(r"usr/share/sounds/alsa/[A-Za-z_]+\.wav\Z")
PACKED = re.compile(r"(usr/share/musicos/web/.+\.(?:html|js|css|svg))\.gz\Z")
DENY_NAME = re.compile(r"libmali|fdk-aac|lib(?:egl|glesv\d\w*)\.so", re.I)
# "make install" of OpenSSL makes it, empty.  What is in it stays forbidden.
EMPTY_FOLDER = "etc/ssl/private"
# S00musicos makes the data image with it.  A link holds no data, and mke2fs, to
# which it leads, is checked like any other file.
MAKES_EXT4 = "sbin/mkfs.ext4"
# FFmpeg's libraries hold the options they were built with, this one included.
FDK_AAC = re.compile(rb"(?<!--disable-)libfdk-aac")
DENY_PACKAGES = ("mali-blob", "sony-adbd", "fdk-aac")
DENY_OPTIONS = re.compile(r"^BR2_PACKAGE_(?:FDK_AAC|MUSICOS_BLUEZ_ALSA_AAC|FFMPEG_NONFREE|FFMPEG_GPL"
                          r"|MALI_BLOB|SONY_ADBD)=y$", re.M)
SERIAL = re.compile(rb"androidboot\.serialno=[0-9A-Za-z]")
# Programs know the first line of a key.  This is one with a key after it.
SECRET_IN_PROGRAM = re.compile(rb"-----BEGIN [A-Z ]*PRIVATE KEY-----\s+(?:[A-Za-z-]+: [^\n]*\n)*\s*[A-Za-z0-9+/=]{40}"
                               rb"|\bgh[pousr]_[A-Za-z0-9]{36}|\bgithub_pat_[A-Za-z0-9_]{40}")
NAME = re.compile(r'[ !#-\[\]-~]+\Z')     # printable, without " and \
ARM, ET_EXEC, ET_DYN = 40, 2, 3


class Entry:
    """One name in the image.  kind: file, dir, link or node."""

    def __init__(self, path, mode, uid, gid, size, inode):
        self.path, self.mode, self.uid, self.gid, self.size, self.inode = path, mode, uid, gid, size, inode
        self.kind = {stat.S_IFREG: "file", stat.S_IFDIR: "dir", stat.S_IFLNK: "link"}.get(stat.S_IFMT(mode), "node")


def read(path):
    with open(path, "rb") as f:
        return f.read()


def debugfs(image, commands, harmless=None):
    r = subprocess.run(["debugfs", "-f", "-", image], input="\n".join(commands).encode() + b"\n",
                       capture_output=True, check=False, env=dict(os.environ, LC_ALL="C"))
    # It ends with 0 whatever happens; what went wrong is only on stderr.
    said = [line for line in r.stderr.decode(errors="replace").splitlines()
            if line.strip() and not re.match(r"debugfs \d", line) and not (harmless and harmless.search(line))]
    if r.returncode != 0 or said:
        raise RuntimeError("debugfs: %s" % ("; ".join(said[:5]) or "code %d" % r.returncode))
    return r.stdout.decode("utf-8", "surrogateescape")


def list_image(image):
    """Everything in the image, folder by folder."""
    entries, level = [], [""]
    while level:
        below, folder = [], None
        asked = iter(level)
        for line in debugfs(image, ['ls -p "/%s"' % d for d in level]).splitlines():
            if line.startswith("debugfs: ls -p"):
                folder = next(asked)
                continue
            if not line.strip() or line.strip() == "debugfs:":
                continue
            field = line.split("/")
            if folder is None or len(field) != 8:
                raise RuntimeError("debugfs: cannot read %r" % line)
            inode, mode, uid, gid, name, size = field[1:7]
            if name in (".", "..") or inode == "0":
                continue
            if not NAME.match(name):
                raise RuntimeError("unusual name in the image: %r" % name)
            e = Entry((folder + "/" if folder else "") + name, int(mode, 8), int(uid), int(gid),
                      int(size or 0), int(inode))
            entries.append(e)
            if e.kind == "dir":
                below.append(e.path)
        if next(asked, None) is not None:
            raise RuntimeError("debugfs: not every folder was listed")
        level = below
    if not entries:
        raise RuntimeError("the image is empty")
    return entries


def list_folder(top):
    entries = []
    for folder, dirs, files in os.walk(top, onerror=fail):
        for name in dirs + files:
            path = os.path.join(folder, name)
            s = os.lstat(path)
            entries.append(Entry(os.path.relpath(path, top), s.st_mode, s.st_uid, s.st_gid, s.st_size, s.st_ino))
    return entries


def fail(error):
    raise error


def unpack(image, tree, entries):
    """rdump goes on after an error, so what it wrote is compared with the list."""
    if os.path.exists(tree) and os.listdir(tree):
        raise RuntimeError("%s is not empty" % tree)
    os.makedirs(tree, exist_ok=True)
    if not NAME.match(tree):
        raise RuntimeError("unusual name: %r" % tree)
    debugfs(image, ['rdump / "%s"' % tree], re.compile("while changing ownership of"))
    there = {e.path: e for e in list_folder(tree)}
    for e in entries:
        got = there.pop(e.path, None)
        if e.kind != "node" and (got is None or got.kind != e.kind or e.kind == "file" and got.size != e.size):
            raise RuntimeError("debugfs did not unpack /%s" % e.path)
    if there:
        raise RuntimeError("unpacked, but not in the image: %s" % sorted(there)[:5])


def look_at_image(image, entries):
    """What a walk through the folders cannot see."""
    with open(image, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as raw:
        if raw[0x438:0x43a] != b"\x53\xef":
            raise RuntimeError("%s is not an ext4 image" % image)
        inodes, free = struct.unpack_from("<I", raw, 1024)[0], struct.unpack_from("<I", raw, 1024 + 16)[0]
        first = struct.unpack_from("<I", raw, 1024 + 84)[0]
        named = len({e.inode for e in entries if e.inode >= first})
        if inodes - free != first - 1 + named:
            yield "the image", "%d files in use, but %d have a name" % (inodes - free, first - 1 + named)
        if SERIAL.search(raw):
            yield "the image", "contains a serial number"
        for magic, what in guard.MAGIC_ANYWHERE:
            # A header starts a sector.  Elsewhere the file it is in is judged.
            at = raw.find(magic)
            while at >= 0 and at % 512:
                at = raw.find(magic, at + 1)
            if at >= 0:
                yield "the image", what


def table_sums():
    """Every volume table known to this repository, approved or not."""
    with open(os.path.join(BOARD, "a55/S17dac")) as f:
        sums = set(re.findall(r"^[0-9a-f]{64}$", f.read(), re.M))
    with open(os.path.join(HERE, "dac-table-test.py")) as f:
        louder = re.findall(r'^LOUDER = "([0-9a-f]{64})"$', f.read(), re.M)
    if len(sums) < 2 or len(louder) != 1 or louder[0] in sums:
        raise RuntimeError("cannot find the sums of the volume tables")
    return sums | set(louder)


def services():
    """What may be in /etc/init.d."""
    with open(os.path.join(BOARD, "a55/services")) as f:
        names = {line.strip() for line in f if line.strip() and not line.startswith("#")}
    if "rcS" not in names:
        raise RuntimeError("cannot read a55/services")
    return names


def packages(out):
    """path -> package, from the lists Buildroot writes while installing."""
    found = {}
    with open(os.path.join(out, "build/packages-file-list.txt"), encoding="utf-8", errors="surrogateescape") as f:
        for line in f:
            name, _, path = line.rstrip("\n").partition(",")
            if not path.startswith("./"):
                raise RuntimeError("packages-file-list.txt: %r" % line)
            found[path[2:]] = name
    if not found:
        raise RuntimeError("packages-file-list.txt is empty")
    return found


def same_as_repository(path):
    """The file of the repository this one is a copy of, or None."""
    if path in FROM_A55:
        return os.path.join(BOARD, FROM_A55[path])
    own = os.path.join(BOARD, "rootfs-overlay", path)
    return own if os.path.lexists(own) else None


def license_source(name):
    """As in post-build.sh, which holds the only list."""
    with open(os.path.join(BOARD, "post-build.sh")) as f:
        pairs = dict(reversed(p) for p in re.findall(r'^\t"([\w./-]+):([\w.-]+)"', f.read(), re.M))
    return os.path.join(ROOT, pairs[name]) if name in pairs else None


def origin(e, tree, installed):
    """(origin, None) or (None, why not)."""
    where = os.path.join(tree, e.path)
    if e.kind == "node":
        ok = e.path.startswith("dev/") and stat.S_IFMT(e.mode) in (stat.S_IFCHR, stat.S_IFBLK)
        return ("device table", None) if ok else (None, "special file outside /dev")
    if e.path in LINKS:
        ok = e.kind == "link" and os.readlink(where) == LINKS[e.path]
        return ("post-build", None) if ok else (None, "is not the link to %s" % LINKS[e.path])
    own = same_as_repository(e.path)
    if own is None and e.path.startswith(LICENSES):
        own = license_source(e.path[len(LICENSES):])
    if own is not None:
        if os.path.islink(own):
            ok = e.kind == "link" and os.readlink(where) == os.readlink(own)
        else:
            ok = e.kind == "file" and read(where) == read(own)
        name = os.path.relpath(own, ROOT)
        return ("musicOS", None) if ok else (None, "is not %s" % name)
    if e.path in installed:
        return installed[e.path], None
    for pattern, who in MADE:
        if pattern.match(e.path):
            return who, None
    return None, "of unknown origin"


def bad_service(e, allowed):
    """rcS starts it, whoever brought it."""
    folder, _, name = e.path.partition("etc/init.d/")
    return "not in a55/services" if not folder and name and name not in allowed else None


def bad_name(e, who):
    if DENY_NAME.search(os.path.basename(e.path)):
        return "library that must not be in the image"
    parts = e.path.lower().split("/")
    for d in parts if e.kind == "dir" else parts[:-1]:
        if d in guard.DENY_DIRS and not (e.kind == "dir" and e.path == EMPTY_FOLDER):
            return "folder '%s'" % d
    if e.kind == "dir":
        return None
    if guard.DENY_NAME.match(parts[-1]):
        return "name of a Sony audio table or a secret"
    ext = parts[-1].rsplit(".", 1)[-1] if "." in parts[-1] else ""
    if ext in DENY_EXT and not (who == "alsa-utils" and SOUNDS.match(e.path)
                                or who == "musicos-webd" and PACKED.match(e.path)
                                or who == "e2fsprogs" and e.kind == "link" and e.path == MAKES_EXT4):
        return "forbidden extension .%s" % ext
    return None


def bad_packed(e, tree, data):
    """A packed page may be there because the same one is next to it."""
    page = PACKED.match(e.path)
    if not page:
        return None
    try:
        # One stream and nothing after it.
        unpack = zlib.decompressobj(31)
        same = unpack.decompress(data) == read(os.path.join(tree, page.group(1))) and unpack.eof and not unpack.unused_data
    except (OSError, zlib.error):
        same = False
    return None if same else "is not the packed file next to it"


def bad_content(data, who, tables):
    if hashlib.sha256(data).hexdigest() in tables:
        return "volume table of Sony"
    if SERIAL.search(data):
        return "contains a serial number"
    if b"\0" in data:
        for magic, what in guard.MAGIC_ANYWHERE:
            if magic in data:
                return what
    if data[:4] == b"\x7fELF":
        if len(data) < 52 or data[4:6] != b"\1\1" or struct.unpack_from("<H", data, 18)[0] != ARM:
            return "program for another processor"
        if struct.unpack_from("<H", data, 16)[0] not in (ET_EXEC, ET_DYN):
            return "kernel module or object file"
        if FDK_AAC.search(data):
            return "uses fdk-aac"
        if SECRET_IN_PROGRAM.search(data):
            return "contains a private key or an access token"
        return None if who not in TEXT_ONLY else "program where only text belongs"
    for offset, magic, what in guard.MAGIC:
        if data[offset:offset + len(magic)] == magic:
            return what
    if guard.SECRET.search(data):
        return "contains a private key or an access token"
    if who in TEXT_ONLY and b"\0" in data:
        return "binary file where only text belongs"
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    what = ap.add_mutually_exclusive_group(required=True)
    what.add_argument("--image")
    what.add_argument("--unpacked", action="store_true")
    ap.add_argument("--tree", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--list")
    args = ap.parse_args()

    tables, allowed, installed, problems = table_sums(), services(), packages(args.out), []
    options = DENY_OPTIONS.findall(read(os.path.join(args.out, ".config")).decode())
    problems += [(".config", option) for option in options]
    problems += [("packages", name) for name in sorted(set(installed.values()) & set(DENY_PACKAGES))]
    if args.image:
        entries = list_image(args.image)
        unpack(args.image, args.tree, entries)
        problems += look_at_image(args.image, entries)
    else:
        entries = list_folder(args.tree)

    if not any(e.path == "etc/init.d/rcS" and e.kind == "file" for e in entries):
        problems.append(("/etc/init.d/rcS", "is missing"))

    lines, count = [], {}
    for e in sorted(entries, key=lambda e: e.path):
        who, why = ("folder", None) if e.kind == "dir" else origin(e, args.tree, installed)
        # Both, so that one run says everything.
        reasons = [why, bad_name(e, who), bad_service(e, allowed)]
        detail = "-"
        if e.kind == "file":
            data = read(os.path.join(args.tree, e.path))
            reasons += [bad_content(data, who, tables), bad_packed(e, args.tree, data)]
            detail = hashlib.sha256(data).hexdigest()
        elif e.kind == "link":
            detail = "-> " + os.readlink(os.path.join(args.tree, e.path))
        problems += [("/" + e.path, r) for r in reasons if r]
        count[e.kind] = count.get(e.kind, 0) + 1
        lines.append("\t".join((detail, "%06o" % e.mode, "%d:%d" % (e.uid, e.gid), str(e.size), who or "?", "/" + e.path)))
    if args.list:
        with open(args.list, "w", encoding="utf-8", errors="surrogateescape") as f:
            f.write("\n".join(lines) + "\n")
    if problems:
        print("BLOCKED by image-guard.py: %d reason(s)" % len(problems), file=sys.stderr)
        for path, why in problems:
            print("  %s: %s" % (path, why), file=sys.stderr)
        return 1
    print("image-guard: OK (%s)" % ", ".join("%d %s" % (n, kind) for kind, n in sorted(count.items())))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:                        # fail closed
        print("image-guard.py: cannot check, refusing: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
        sys.exit(2)
