#!/usr/bin/env python3
"""a55-image-check.py - is the finished NW-A55 image complete, and what it says it is?

    a55-image-check.py --images FOLDER --tree FOLDER --list FILE --commit SHA

--images is Buildroot's folder with rootfs-a.ext4 and the manifest, --tree and
--list are from image-guard.py.  Looks at the image, not at Buildroot's target/:

- rootfs-a and rootfs-b are the same and have the SHA-256 the manifest gives
- their file system has only features that Linux 3.10 knows (ext4_features.py)
- manifest and /etc/musicos-release: exactly one device=a55 and one install=no,
  and the manifest names the commit the image was built from, without changes
- every library a program needs is in /lib or /usr/lib, but for the two of Mali,
  which come from the player itself
- none of the services of the radio, none of the programs that play sound past
  musicosd

Exit status: 0 good, 1 errors, 2 the check could not run.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import posixpath
import re
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import arm_elf  # noqa: E402
import ext4_features  # noqa: E402

# scripts/gen-egl-stub.sh links against stand-ins of these.
FROM_PLAYER = {"libEGL.so", "libGLESv2.so"}
FOLDERS = ("/lib", "/usr/lib")
RADIO = "S34wmt S35bt S36wifi S40bluetoothd S40btaddr S41bluealsa S89eq".split()
# SOUND_PROGRAMS of post-build.sh; the test compares the two.
SOUND = ("aplay arecord amixer speaker-test bluealsa-aplay mpg123 out123 "
         "alsamixer alsactl alsaloop alsaucm aserver tinyplay tinymix").split()


def read(path):
    with open(path, "rb") as f:
        return f.read()


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


class Image:
    """The files as image-guard.py listed them."""

    def __init__(self, tree, listing):
        self.tree, self.files, self.links = tree, set(), {}
        for line in read(listing).decode("utf-8", "surrogateescape").splitlines():
            field = line.split("\t")
            if len(field) != 6 or not field[5].startswith("/"):
                raise ValueError("%s: not a list of image-guard.py: %r" % (listing, line))
            detail, mode, path = field[0], field[1], field[5]
            if detail.startswith("-> "):
                self.links[path] = detail[3:]
            elif mode.startswith("10"):
                self.files.add(path)
        if not self.files:
            raise ValueError("%s: no files" % listing)

    def resolve(self, path):
        """Where path leads inside the image, through links of folders too."""
        for _ in range(40):
            done = "/"
            parts = [p for p in path.split("/") if p]
            for i, part in enumerate(parts):
                done = posixpath.join(done, part)
                if done in self.links:
                    path = posixpath.normpath(posixpath.join(posixpath.dirname(done), self.links[done], *parts[i + 1:]))
                    break
            else:
                return done
        return None

    def read(self, path):
        return read(os.path.join(self.tree, path.lstrip("/")))


def values(data, name):
    return re.findall(r"^%s=(.*)$" % re.escape(name), data.decode("utf-8", "replace"), re.M)


def check_identity(where, data, errors):
    for name, wanted in (("device", "a55"), ("install", "no")):
        found = values(data, name)
        if found != [wanted]:
            errors.append("%s: %s= is %s, wanted exactly one %s" % (where, name, found or "missing", wanted))


def check_images(folder, commit, errors):
    manifest = read(os.path.join(folder, "musicos-rootfs.manifest"))
    sums = {}
    for slot in "ab":
        name = "rootfs-%s.ext4" % slot
        sums[slot] = sha256(os.path.join(folder, name))
        print("sha256 %s  %s" % (sums[slot], name))
        named = re.findall(r"^([0-9a-f]{64})  %s$" % re.escape(name), manifest.decode("utf-8", "replace"), re.M)
        if named != [sums[slot]]:
            errors.append("manifest: not the one SHA-256 of %s: %s" % (name, named or "missing"))
    if sums["a"] != sums["b"]:
        errors.append("rootfs-a.ext4 and rootfs-b.ext4 differ")
    check_identity("manifest", manifest, errors)
    git = values(manifest, "git")
    # "git describe --always --dirty": a tag in front is fine, changes are not.
    short = re.fullmatch(r"(?:.*-g)?([0-9a-f]{7,40})", git[0]) if len(git) == 1 else None
    if not short or not commit.startswith(short.group(1)):
        errors.append("manifest: git= is %s, wanted the commit %s" % (git or "missing", commit))


def check_file_system(folder, errors):
    name = "rootfs-a.ext4"
    try:
        words = ext4_features.of_file(os.path.join(folder, name))
    except ValueError as e:
        errors.append("%s: %s" % (name, e))
        return
    print("features of %s: %s" % (name, " ".join(ext4_features.names(words))))
    if "extent" not in ext4_features.names(words):
        errors.append("%s: not ext4, it has no extents" % name)
    for feature in ext4_features.forbidden(words):
        errors.append("%s: Linux 3.10 does not know %s" % (name, feature))


def check_libraries(image, errors):
    programs = 0
    for path in sorted(image.files):
        data = image.read(path)
        if data[:4] != b"\x7fELF":
            continue
        try:
            needed = arm_elf.Elf(data).libraries
        except arm_elf.ElfError as e:
            errors.append("%s: cannot be read: %s" % (path, e))
            continue
        programs += 1
        for library in needed:
            if library in FROM_PLAYER:
                continue
            if not any(image.resolve(folder + "/" + library) in image.files for folder in FOLDERS):
                errors.append("%s needs %s, which is not in the image" % (path, library))
    if not programs:
        errors.append("no programs in the image")
    print("programs and libraries: %d" % programs)


def check_left_out(image, errors):
    for path in sorted(image.files | set(image.links)):
        folder, name = posixpath.split(path)
        if folder == "/etc/init.d" and name in RADIO:
            errors.append("%s: service of the radio" % path)
        if name in SOUND:
            errors.append("%s: plays sound past musicosd" % path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--images", "--tree", "--list", "--commit"):
        ap.add_argument(name, required=True)
    args = ap.parse_args()
    if not re.fullmatch(r"[0-9a-f]{40}", args.commit):
        raise ValueError("not a full commit: %r" % args.commit)

    errors, image = [], Image(args.tree, args.list)
    check_images(args.images, args.commit, errors)
    check_file_system(args.images, errors)
    check_identity("/etc/musicos-release", image.read("/etc/musicos-release"), errors)
    check_libraries(image, errors)
    check_left_out(image, errors)
    if errors:
        print("BLOCKED by a55-image-check.py: %d reason(s)" % len(errors))
        for e in errors:
            print("  " + e)
        return 1
    print("a55-image-check: OK")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:                        # fail closed
        print("a55-image-check.py: cannot check, refusing: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
        sys.exit(2)
