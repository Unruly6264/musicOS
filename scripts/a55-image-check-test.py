#!/usr/bin/env python3
"""Tests scripts/a55-image-check.py with a made-up image: one mistake at a time,
and the check has to give the right reason."""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
COMMIT = "0123456789abcdef0123456789abcdef01234567"
RELEASE = "name=musicOS\ndevice=a55\ninstall=no\n"
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    if ok:
        good += 1
    else:
        bad += 1
        print("FAIL  %s\n      %s" % (label, str(more).strip().replace("\n", "\n      ")[:900]))


def file_system(compat=0x3c, incompat=0x242, ro_compat=0x6b, magic=0xef53):
    """An empty first block and the superblock of what mkfs.ext4 makes for us."""
    block = bytearray(4096)
    struct.pack_into("<H", block, 1024 + 56, magic)
    struct.pack_into("<3I", block, 1024 + 92, compat, incompat, ro_compat)
    return bytes(block)


def elf(*needed):
    """The least arm_elf.py reads: names, the dynamic section, names of sections."""
    strings, at = b"\0", []
    for name in needed:
        at.append(len(strings))
        strings += name.encode() + b"\0"
    strings = strings.ljust((len(strings) + 3) // 4 * 4, b"\0")
    dynamic = b"".join(struct.pack("<2I", 1, a) for a in at) + bytes(8)
    names = b"\0.dynstr\0.dynamic\0.shstrtab\0".ljust(28, b"\0")
    a, b, c = 52, 52 + len(strings), 52 + len(strings) + len(dynamic)
    head = b"\x7fELF\1\1\1".ljust(16, b"\0") + struct.pack("<2H5I6H", 3, 40, 1, 0, 0, c + len(names), 0, 52, 32, 0, 40, 4, 3)
    sections = bytes(40)
    for name, kind, offset, size, link in ((1, 3, a, len(strings), 0), (9, 6, b, len(dynamic), 1), (18, 3, c, len(names), 0)):
        sections += struct.pack("<10I", name, kind, 0, 0, offset, size, link, 0, 4, 0)
    return head + strings + dynamic + names + sections


class World:
    def __init__(self, top):
        self.top, self.entries = top, {}
        self.images = top + "/images"
        os.makedirs(self.images)
        for slot in "ab":
            self.write_image(slot, file_system())
        self.git, self.extra, self.sums, self.commit = COMMIT[:7], RELEASE, {}, COMMIT
        self.put("/etc/musicos-release", RELEASE.encode())
        self.put("/etc/init.d/rcS")
        self.put("/usr/lib/libc.so.6", elf("ld-linux-armhf.so.3"))
        self.put("/usr/lib/ld-linux-armhf.so.3", elf())
        self.put("/usr/lib/libsome.so.1.2", elf("libc.so.6"))
        self.link("/usr/lib/libsome.so.1", "libsome.so.1.2")
        self.link("/lib", "usr/lib")
        self.put("/usr/bin/musicos-shell", elf("libsome.so.1", "libEGL.so", "libGLESv2.so", "libc.so.6"))

    def write_image(self, slot, data):
        with open("%s/rootfs-%s.ext4" % (self.images, slot), "wb") as f:
            f.write(data)

    def put(self, path, data=b"#!/bin/sh\n"):
        os.makedirs(os.path.dirname(self.top + "/tree" + path), exist_ok=True)
        with open(self.top + "/tree" + path, "wb") as f:
            f.write(data)
        self.entries[path] = (hashlib.sha256(data).hexdigest(), "100755")

    def link(self, path, target):
        self.entries[path] = ("-> " + target, "120777")

    def remove(self, path):
        del self.entries[path]

    def run(self):
        lines = ["buildroot=1", "size=5"]
        for slot in "ab":
            with open("%s/rootfs-%s.ext4" % (self.images, slot), "rb") as f:
                lines.append("%s  rootfs-%s.ext4" % (self.sums.get(slot) or hashlib.sha256(f.read()).hexdigest(), slot))
        with open(self.images + "/musicos-rootfs.manifest", "w") as f:
            f.write("\n".join(lines) + "\n" + self.extra + "git=%s\n" % self.git)
        with open(self.top + "/list", "w") as f:
            f.write("".join("%s\t%s\t0:0\t1\tpackage\t%s\n" % (d, m, p) for p, (d, m) in self.entries.items()))
        r = subprocess.run([sys.executable, HERE + "/a55-image-check.py", "--images", self.images, "--tree", self.top + "/tree",
                            "--list", self.top + "/list", "--commit", self.commit], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        return r.returncode, r.stdout


def with_world(change):
    top = tempfile.mkdtemp(prefix="a55-image-check-test.")
    try:
        w = World(top)
        change(w)
        return w.run()
    finally:
        shutil.rmtree(top)


def accepted(label, change=lambda w: None):
    code, said = with_world(change)
    check(label, code == 0 and "a55-image-check: OK" in said, said)


def refused(label, change, *reasons, code=1):
    """Exactly these reasons."""
    got, said = with_world(change)
    lines = re.findall(r"^  (.*)$", said, re.M) if code == 1 else [said]
    ok = got == code and len(lines) == len(reasons) and all(r in line for r, line in zip(reasons, lines))
    check(label, ok, "code %d\n%s" % (got, said))


def field(name, value):
    def change(w):
        setattr(w, name, value)
    return change


accepted("a good image")
accepted("a tag in front of the commit", field("git", "v1.0-12-g" + COMMIT[:8]))
accepted("the whole commit", field("git", COMMIT))
refused("other image in b", lambda w: w.write_image("b", b"other"), "rootfs-a.ext4 and rootfs-b.ext4 differ")
refused("wrong sum of a", lambda w: w.sums.update(a="0" * 64), "SHA-256 of rootfs-a.ext4")
refused("wrong sum of b", lambda w: w.sums.update(b="0" * 64), "SHA-256 of rootfs-b.ext4")


def both(data):
    return lambda w: [w.write_image(slot, data) for slot in "ab"]


for label, data, *why in (
        ("metadata_csum", file_system(ro_compat=0x46b), "does not know metadata_csum"),
        ("64bit", file_system(incompat=0x2c2), "does not know 64bit"),
        ("orphan_file", file_system(compat=0x103c), "does not know orphan_file"),
        ("one nobody knows", file_system(incompat=0x80000242), "does not know incompat-0x80000000"),
        ("what mkfs.ext4 makes without our options", file_system(0x103c, 0x2c2, 0x46b), "orphan_file", "64bit", "metadata_csum"),
        ("not cleanly unmounted", file_system(incompat=0x246), "does not know needs_recovery"),
        ("ext3", file_system(incompat=0x2), "it has no extents"),
        ("no file system", file_system(magic=0), "not an ext4 file system"),
        ("cut off", file_system()[:2047], "not an ext4 file system")):
    refused("file system: " + label, both(data), *why)
for label, text, why in (
        ("no device", "install=no\n", "device= is missing"),
        ("no install", "device=a55\n", "install= is missing"),
        ("another device", "device=wm1a\ninstall=no\n", "device= is ['wm1a']"),
        ("device twice", "device=a55\ndevice=a55\ninstall=no\n", "device= is ['a55', 'a55']"),
        ("install twice", "device=a55\ninstall=no\ninstall=yes\n", "install= is ['no', 'yes']"),
        ("install=yes", "device=a55\ninstall=yes\n", "install= is ['yes']"),
        ("a space after it", "device=a55 \ninstall=no\n", "device= is ['a55 ']")):
    refused("manifest: " + label, field("extra", text), "manifest: " + why)
    refused("in the image: " + label, lambda w, t=text: w.put("/etc/musicos-release", t.encode()), "/etc/musicos-release: " + why)
refused("another commit", field("git", "1234567"), "git= is")
refused("a changed tree", field("git", COMMIT[:7] + "-dirty"), "git= is")
refused("unknown commit", field("git", "unknown"), "git= is")
refused("a commit too short", field("git", COMMIT[:6]), "git= is")
refused("git twice", field("git", COMMIT[:7] + "\ngit=" + COMMIT[:7]), "git= is")

refused("a library is missing", lambda w: w.remove("/usr/lib/libsome.so.1"), "/usr/bin/musicos-shell needs libsome.so.1,")
refused("a link to nothing", lambda w: w.remove("/usr/lib/libsome.so.1.2"), "/usr/bin/musicos-shell needs libsome.so.1,")
refused("a link to itself", lambda w: w.link("/usr/lib/libsome.so.1", "libsome.so.1"), "/usr/bin/musicos-shell needs libsome.so.1,")
refused("a library of a library is missing", lambda w: w.put("/usr/lib/libsome.so.1.2", elf("libother.so.3")),
        "/usr/lib/libsome.so.1.2 needs libother.so.3,")
refused("a library in another folder", lambda w: (w.put("/usr/lib/some/libother.so.3", elf()), w.put("/usr/bin/x", elf("libother.so.3"))),
        "/usr/bin/x needs libother.so.3,")
refused("another library of Mali", lambda w: w.put("/usr/bin/x", elf("libMali.so")), "/usr/bin/x needs libMali.so,")


def two_folders(w):
    w.remove("/lib")
    w.put("/lib/libother.so.3", elf())
    w.put("/usr/bin/x", elf("libother.so.3"))


accepted("/lib of its own", two_folders)
accepted("a link with the whole path", lambda w: w.link("/usr/lib/libsome.so.1", "/lib/libsome.so.1.2"))
accepted("a link upwards", lambda w: w.link("/usr/lib/libsome.so.1", "../../lib/libsome.so.1.2"))
refused("a damaged program", lambda w: w.put("/usr/bin/x", elf()[:60]), "/usr/bin/x: cannot be read")

for name in "S34wmt S35bt S36wifi S40bluetoothd S40btaddr S41bluealsa S89eq".split():
    refused("service " + name, lambda w, n=name: w.put("/etc/init.d/" + n), "/etc/init.d/%s: service of the radio" % name)
refused("a service as a link", lambda w: w.link("/etc/init.d/S35bt", "/x"), "/etc/init.d/S35bt: service of the radio")
accepted("the name of a service elsewhere", lambda w: w.put("/usr/share/S35bt"))
refused("aplay as a link", lambda w: w.link("/usr/bin/aplay", "x"), "/usr/bin/aplay: plays sound")
# The names post-build.sh stops at, whatever they are by now.
with open(HERE + "/../br2-external/board/musicos/post-build.sh") as f:
    build = f.read()
sound = re.search(r'^SOUND_PROGRAMS="(.*)"$', build, re.M).group(1)
check("names of sound programs found", len(sound.split()) >= 14, sound)
with open(HERE + "/a55-image-check.py") as f:
    own = re.search(r'^SOUND = \((.*?)\)\.split\(\)$', f.read(), re.M | re.S).group(1)
check("the same names in a55-image-check.py", sorted(re.sub(r'"\s*"|"', "", own).split()) == sorted(sound.split()), own)
for name in sound.split():
    refused("program " + name, lambda w, n=name: w.put("/usr/sbin/" + n), "/usr/sbin/%s: plays sound" % name)
services = re.search(r"for s in (S34wmt.*); do", build).group(1).split()
for name in services:
    refused("removed by post-build.sh: " + name, lambda w, n=name: w.put("/etc/init.d/" + n), "service of the radio")

two = {"a": "0" * 64}
refused("two mistakes, two reasons", lambda w: (w.sums.update(two), w.put("/etc/init.d/S35bt")), "SHA-256 of rootfs-a.ext4", "S35bt")
refused("not a commit", field("commit", "HEAD"), "not a full commit", code=2)
refused("a list of something else", lambda w: w.entries.update({"no path": ("x", "100644")}), "not a list of image-guard.py", code=2)
refused("an empty list", lambda w: w.entries.clear(), "no files", code=2)
refused("no release file", lambda w: os.remove(w.top + "/tree/etc/musicos-release"), "cannot check", code=2)


def no_programs(w):
    for path in [p for p in w.entries if p.startswith(("/usr", "/lib"))]:
        w.remove(path)


refused("no programs at all", no_programs, "no programs in the image")

print("a55-image-check-test: %d of %d passed" % (good, good + bad))
sys.exit(1 if bad else 0)
