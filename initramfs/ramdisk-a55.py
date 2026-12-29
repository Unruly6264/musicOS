#!/usr/bin/env python3
"""Compare the finished NW-A55 ramdisk with the original one inside the player's p8.

  ramdisk-a55.py STOCK_BOOT RAMDISK START_FILES BOOTUI

The archive in p8 is what counts, not the folder it was unpacked to: a folder
may have lost names that differ only in capitals, owners, rights or device
nodes.  Everything has to be as in the original except what is listed here.
Exit code 1 and one line "ramdisk differs: ..." for each other difference.
"""
import os
import sys
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkboot

# --- the only changes that are allowed
START_FILES = ("init", "menu.sh", "start-musicos.sh", "bootlog.sh")  # ours, 755
#   bootui        ours, 755
#   init.real     Sony's /init under another name, 700
#   sbin/ueventd  link to /init.real
DELETED = {"boot.sh", "bootshow", "lcd.ko", "wm_key.ko", "lib/libMali_linux.so",
           "lib/libEGL.so", "lib/libEGL.so.1", "lib/libEGL.so.1.4",
           "lib/libGLESv2.so", "lib/libGLESv2.so.2", "lib/libGLESv2.so.2.0"}
# and every owner becomes 0:0, which is printed.

TYPES = {0o04: "directory", 0o10: "file", 0o12: "link", 0o02: "character device",
         0o06: "block device", 0o01: "pipe", 0o14: "socket"}


class Entry:
    def __init__(self, mode, owner=(0, 0), device=(0, 0), data=b"", group=None):
        self.mode, self.owner, self.device, self.data = mode, owner, device, data
        self.group = group  # names that are hard links to the same file

    type = property(lambda self: self.mode >> 12)
    rights = property(lambda self: self.mode & 0o7777)


def read(packed, what):
    """The entries of a gzip-packed newc archive by name."""
    unzip = zlib.decompressobj(31)
    try:
        c = unzip.decompress(packed) + unzip.flush()
    except zlib.error as e:
        sys.exit(f"ramdisk differs: {what}: {e}")
    if not unzip.eof:
        sys.exit(f"ramdisk differs: {what}: gzip data breaks off")
    if unzip.unused_data.strip(b"\0"):
        # The kernel would unpack a second archive too.
        sys.exit(f"ramdisk differs: {what}: data after the end of the gzip stream")
    entries, inodes, p = {}, {}, 0
    while True:
        if c[p:p + 6] != b"070701" or len(c) < p + 110:
            sys.exit(f"ramdisk differs: {what}: archive broken at byte {p}")
        ino, mode, uid, gid, links, _, size, dmaj, dmin, rmaj, rmin, length, _ = (
            int(c[p + 6 + 8 * i:p + 14 + 8 * i], 16) for i in range(13))
        name = os.fsdecode(c[p + 110:p + 109 + length])
        start = (p + 110 + length + 3) & ~3
        p = (start + size + 3) & ~3
        if name == "TRAILER!!!":
            break
        if start + size > len(c):
            sys.exit(f"ramdisk differs: {what}: archive breaks off in {name!r}")
        name = name[2:] if name.startswith("./") else name
        if name in entries:
            sys.exit(f"ramdisk differs: {what}: {name!r} is there twice")
        entries[name] = Entry(mode, (uid, gid), (rmaj, rmin) if mode >> 12 in (0o02, 0o06) else (0, 0), c[start:start + size])
        if links > 1 and mode >> 12 != 0o04:
            inodes.setdefault((dmaj, dmin, ino), []).append(name)
    if c[p:].strip(b"\0"):
        sys.exit(f"ramdisk differs: {what}: data after the end of the archive")
    for names in inodes.values():  # only one of them carries the content
        data = max((entries[n].data for n in names), key=len)
        for n in names:
            entries[n].data, entries[n].group = data, frozenset(names)
    return entries


def expected(original, start_files, bootui):
    """What the original has to become. Prints which of its files are deleted."""
    for name in ("init.real", "bootui") + START_FILES[1:]:
        if name in original:
            sys.exit(f"ramdisk differs: p8 already holds /{name}, so it is not the player's original one")
    if "init" not in original:
        sys.exit("ramdisk differs: the original in p8 has no /init")
    want = dict(original)
    root = want.pop(".", None)  # not packed again; the kernel's own / is 755
    if root and root.rights != 0o755:
        sys.exit(f"ramdisk differs: the original sets rights {root.rights:o} for /, which would be lost")
    for name in sorted(DELETED & set(want)):
        print(f"    deleted  {name}")
        del want[name]
    want.pop("sbin/ueventd", None)
    sony = want.pop("init")
    kept = {n: n for n in want}
    kept["init"] = "init.real"
    want["init.real"] = Entry(sony.type << 12 | 0o700, sony.owner, sony.device, sony.data, sony.group)
    for e in want.values():
        if e.group:
            e.group = frozenset(kept[n] for n in e.group if n in kept)
    for name in START_FILES:
        want[name] = Entry(0o100755, data=open(os.path.join(start_files, name), "rb").read())
    want["bootui"] = Entry(0o100755, data=open(bootui, "rb").read())
    want["sbin/ueventd"] = Entry(0o120777, data=b"/init.real")
    return want


def differences(name, want, have):
    if have is None:
        return ["missing"]
    if want is None:
        return ["not in the original"]
    if want.type != have.type:
        return [f"type {TYPES.get(have.type)}, not {TYPES.get(want.type)}"]
    bad = []
    # The rights of a link mean nothing, and systems pack them differently.
    if want.rights != have.rights and want.type != 0o12:
        bad.append(f"rights {have.rights:o}, not {want.rights:o}")
    if have.owner != (0, 0):
        bad.append("owner %d:%d, not 0:0" % have.owner)
    if want.device != have.device:
        bad.append("device number %d,%d, not %d,%d" % (have.device + want.device))
    if want.data != have.data:
        bad.append(f"content, {len(have.data)} bytes, not the expected {len(want.data)}")
    if (want.group or {name}) != (have.group or {name}):
        bad.append("hard links " + " ".join(sorted(have.group or {name})))
    return bad


def main():
    if len(sys.argv) != 5:
        sys.exit("usage: ramdisk-a55.py STOCK_BOOT RAMDISK START_FILES BOOTUI")
    stock, ramdisk, start_files, bootui = sys.argv[1:]
    p8 = open(stock, "rb").read()
    original = read(p8[mkboot.ramdisk_at(p8, "original p8") + mkboot.MTK_SIZE:], "original in p8")
    have = read(open(ramdisk, "rb").read(), "finished ramdisk")
    want = expected(original, start_files, bootui)
    for name in sorted(original):
        if original[name].owner != (0, 0):
            print("    %d:%d -> 0:0  %s" % (original[name].owner + (name,)))
    bad = [f"ramdisk differs: {n}: {d}" for n in sorted(set(want) | set(have))
           for d in differences(n, want.get(n), have.get(n))]
    print("\n".join(bad) if bad else f"    {len(have)} entries, as in the original except for the listed changes")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
