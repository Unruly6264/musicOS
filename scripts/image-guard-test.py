#!/usr/bin/env python3
"""Tests scripts/image-guard.py with made-up images: one forged file for every
rule, and each has to be refused for that rule and nothing else.

The rules are tested on folders, everywhere.  Real ext4 images need debugfs and
mke2fs: without them that part fails, except on a Mac, where it is left out.
Nothing here comes from a player; "tables" have a made-up sum.
"""
import gzip
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
os.environ["PATH"] += ":/usr/sbin:/sbin"
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    if ok:
        good += 1
    else:
        bad += 1
        print("FAIL  %s\n      %s" % (label, more.strip().replace("\n", "\n      ")[:900]))


def elf(kind=3, machine=40, start=b"\x7fELF\1\1\1", more=b""):
    return start.ljust(16, b"\0") + struct.pack("<HHI", kind, machine, 1) + b"\0" * 40 + more


def put(top, path, data=b"text\n", link=None):
    where = os.path.join(top, path)
    os.makedirs(os.path.dirname(where), exist_ok=True)
    if os.path.lexists(where):
        os.remove(where)
    if link:
        os.symlink(link, where)
    else:
        with open(where, "wb") as f:
            f.write(data if isinstance(data, bytes) else data.encode())


class World:
    """A copy of the scripts with one more approved table, an output folder and
    the content of an image that passes."""

    def __init__(self, top):
        self.top, self.repo, self.out, self.tree = top, top + "/repo", top + "/out", top + "/tree"
        for d in ("scripts", "br2-external/board", "LICENSES"):
            shutil.copytree(os.path.join(ROOT, d), os.path.join(self.repo, d), symlinks=True,
                            ignore=shutil.ignore_patterns("__pycache__", ".DS_Store"))
        for f in ("LICENSE.md", "webd/LICENSE", "player/COPYING"):
            put(self.repo, f, open(os.path.join(ROOT, f), "rb").read())
        self.table = b"made-up volume table\n"
        s17 = self.repo + "/br2-external/board/musicos/a55/S17dac"
        text = open(s17).read()
        first = next(line for line in text.splitlines() if len(line) == 64)
        open(s17, "w").write(text.replace(first, first + "\n" + hashlib.sha256(self.table).hexdigest()))
        self.board = self.repo + "/br2-external/board/musicos/"

        overlay = self.board + "rootfs-overlay"
        shutil.copytree(overlay, self.tree, symlinks=True)
        for name in ("S34wmt", "S35bt", "S36wifi", "S40btaddr", "S41bluealsa", "S89eq"):
            os.remove(self.tree + "/etc/init.d/" + name)
        for name in ("S00a55-trial", "S00b-a55log", "S17dac"):
            put(self.tree, "etc/init.d/" + name, open(self.board + "a55/" + name, "rb").read())
        self.package = {"busybox": ["bin/busybox", "bin/sh", "bin/["], "glibc": ["lib/libc.so.6"],
                        "alsa-utils": ["usr/share/sounds/alsa/Front_Center.wav"], "skeleton": ["etc/passwd"],
                        "avahi": ["etc/avahi/avahi-daemon.conf"], "ffmpeg": ["usr/lib/libavutil.so.58"], "gone": ["usr/share/man/x.1"],
                        "initscripts": ["etc/init.d/rcS", "etc/init.d/rcK"], "dbus": ["etc/init.d/S30dbus-daemon"],
                        "e2fsprogs": ["sbin/mke2fs", "sbin/mkfs.ext4"]}
        for path in self.package["initscripts"] + self.package["dbus"]:
            put(self.tree, path)
        put(self.tree, "bin/busybox", elf(2))
        put(self.tree, "bin/sh", link="busybox")
        put(self.tree, "bin/[", link="busybox")
        put(self.tree, "sbin/mke2fs", elf(2))
        put(self.tree, "sbin/mkfs.ext4", link="mke2fs")
        # Programs do know these two, without a value.
        put(self.tree, "lib/libc.so.6", elf(3, more=b"-----BEGIN %s-----\0-----BEGIN %s-----\n\0androidboot.serialno=\0" % ((b"RSA PRIVATE KEY",) * 2)))
        put(self.tree, "usr/share/sounds/alsa/Front_Center.wav", b"RIFF\0\0")
        put(self.tree, "etc/passwd")
        # As ffmpeg.mk and "make install" of OpenSSL really leave them.
        put(self.tree, "usr/lib/libavutil.so.58", elf(more=b"--disable-nonfree --disable-libfdk-aac --disable-libcdio\0"))
        os.makedirs(self.tree + "/etc/ssl/private")
        for f in ("usr/lib/os-release", "etc/hostname", "etc/issue", "etc/musicos-release",
                  "usr/lib/locale/C.utf8/LC_CTYPE", "usr/lib/locale/zh_CN.utf8/LC_MESSAGES/SYS_LC_MESSAGES",
                  "usr/lib/gconv/gconv-modules", "usr/share/glib-2.0/schemas/gschemas.compiled",
                  "usr/share/licenses/buildroot/manifest.csv",
                  "usr/share/licenses/buildroot/licenses/zlib-1.3/LICENSE"):
            put(self.tree, f)
        put(self.tree, "usr/lib/gconv/GB18030.so", elf())
        put(self.tree, "etc/os-release", link="../usr/lib/os-release")
        put(self.tree, "etc/avahi/services", link="/run/avahi/services")
        put(self.tree, "root/.ssh", link="/opt3/musicOS/data/ssh")
        for name, source in (("LICENSE.md", "LICENSE.md"), ("WEBD-MIT.txt", "webd/LICENSE"), ("MIT.txt", "LICENSES/MIT.txt"),
                             ("GPL-3.0-or-later.txt", "player/COPYING")):
            put(self.tree, "usr/share/licenses/musicOS/" + name, open(os.path.join(self.repo, source), "rb").read())
        web = "usr/share/musicos/web/"
        self.package["musicos-webd"] = [web + "index.html", web + "index.html.gz"]
        put(self.tree, web + "index.html", b"<p>page\n")
        put(self.tree, web + "index.html.gz", gzip.compress(b"<p>page\n"))
        os.makedirs(self.tree + "/dev")
        self.write_out()

    def write_out(self, options="BR2_arm=y\n# BR2_PACKAGE_FDK_AAC is not set\n# not BR2_PACKAGE_FDK_AAC=y\nBR2_PACKAGE_MALI_BLOB=yes\n"):
        put(self.out, "build/packages-file-list.txt",
            "".join("%s,./%s\n" % (p, f) for p in self.package for f in self.package[p]))
        put(self.out, ".config", options)

    def installed(self, path, data=b"text\n", package="skeleton", link=None):
        """A file a package brings: its origin is no reason to refuse it."""
        self.package.setdefault(package, []).append(path)
        self.write_out()
        put(self.tree, path, data, link)

    def run(self, *what, path=None):
        r = subprocess.run([sys.executable, self.repo + "/scripts/image-guard.py", *(what or ("--unpacked", "--tree", self.tree)),
                            "--out", self.out, "--list", self.top + "/list"], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, env=dict(os.environ, PATH=path or os.environ["PATH"]))
        return r.returncode, r.stdout


def with_world(use):
    top = tempfile.mkdtemp(prefix="image-guard-test.")
    try:
        return use(World(top))
    finally:
        shutil.rmtree(top)


def refused(label, change, *reasons):
    def use(w):
        change(w)
        rc, said = w.run()
        got = [line.strip() for line in said.splitlines()[1:]]
        check(label, rc == 1 and sorted(got) == sorted(reasons), "code %d\n%s" % (rc, said))
    with_world(use)


def cannot(label, change, reason):
    def use(w):
        change(w)
        rc, said = w.run()
        check(label, rc == 2 and reason in said, "code %d\n%s" % (rc, said))
    with_world(use)


def content(label, data, why, path="usr/lib/thing", package="skeleton"):
    refused(label, lambda w: w.installed(path, data(w) if callable(data) else data, package), "/%s: %s" % (path, why))


def named(path, why, package="skeleton", data=b"text\n"):
    refused("name " + path, lambda w: w.installed(path, data, package), "/%s: %s" % (path, why))


def edit(w, path, old, new):
    text = open(w.repo + "/" + path).read()
    assert old in text
    open(w.repo + "/" + path, "w").write(text.replace(old, new))


def test_origin():
    def fine(w):
        rc, said = w.run()
        check("an image as it should be", rc == 0 and "image-guard: OK" in said, said)
        rows = [line.split("\t") for line in open(w.top + "/list").read().splitlines()]
        by = {r[5]: r for r in rows}
        check("list: every name once", len(by) == len(rows) == sum(len(d) + len(f) for _, d, f in os.walk(w.tree)))
        for path, who in (("/bin/busybox", "busybox"), ("/etc/init.d/S17dac", "musicOS"), ("/etc/hostname", "buildroot"),
                          ("/etc/avahi/avahi-daemon.conf", "musicOS"), ("/root/.ssh", "post-build"), ("/bin/sh", "busybox"),
                          ("/usr/share/licenses/musicOS/MIT.txt", "musicOS"), ("/etc", "folder"),
                          ("/usr/share/licenses/buildroot/manifest.csv", "legal-info")):
            check("list: origin of " + path, by[path][4] == who, str(by[path]))
        check("list: sum", by["/bin/busybox"][0] == hashlib.sha256(elf(2)).hexdigest())
        check("list: link", by["/bin/sh"][0] == "-> busybox")
    with_world(fine)

    unknown = "of unknown origin"
    for path in ("usr/bin/new", "etc/init.e/S99new", "usr/lib/locale/new", "usr/lib/locale/locale-archive", "usr/share/licenses/musicOS/NEW.txt", "dev/new",
                 "etc/hostname2", "usr/lib/gconv/sub/x.so", "usr/share/licenses/buildroot/new"):
        refused("unknown file " + path, lambda w, p=path: put(w.tree, p), "/%s: %s" % (path, unknown))
    refused("unknown link", lambda w: put(w.tree, "usr/bin/new", link="/bin/busybox"), "/usr/bin/new: " + unknown)
    refused("all of them are named", lambda w: (put(w.tree, "a"), put(w.tree, "b"), put(w.tree, "c.img")),
            "/a: " + unknown, "/b: " + unknown, "/c.img: " + unknown, "/c.img: forbidden extension .img")
    # Services: its origin does not help one that is not named in a55/services.
    other = "not in a55/services"
    for name, package in (("S40bluetoothd", "bluez5_utils"), ("S50telnet", "busybox"), ("S99new", "skeleton"), ("S05x.sh", "avahi"),
                          ("S30dbus-daemon2", "dbus"), ("S30dbus", "dbus"), ("K01x", "skeleton"), (".x", "skeleton")):
        content("service " + name, b"#!/bin/sh\n", other, "etc/init.d/" + name, package)
    refused("service that is a link", lambda w: w.installed("etc/init.d/S99new", link="S92usb"), "/etc/init.d/S99new: " + other)
    refused("service of the overlay that is not for this model", lambda w: shutil.copy(
        w.board + "rootfs-overlay/etc/init.d/S36wifi", w.tree + "/etc/init.d/"), "/etc/init.d/S36wifi: " + other)
    refused("folder among the services", lambda w: w.installed("etc/init.d/S99new/rcS"),
            "/etc/init.d/S99new: " + other, "/etc/init.d/S99new/rcS: " + other)
    refused("service of unknown origin", lambda w: put(w.tree, "etc/init.d/S99new"),
            "/etc/init.d/S99new: " + unknown, "/etc/init.d/S99new: " + other)
    refused("service only in the comment of the list", lambda w: (w.installed("etc/init.d/S40bluetoothd"), edit(
        w, "br2-external/board/musicos/a55/services", "\nrcS\n", "\n# S40bluetoothd\n#S40bluetoothd\nrcS\n")),
            "/etc/init.d/S40bluetoothd: " + other)
    refused("no rcS", lambda w: os.remove(w.tree + "/etc/init.d/rcS"), "/etc/init.d/rcS: is missing")
    with_world(lambda w: (w.installed("usr/share/etc/init.d/S99new"), check("the same name elsewhere is no service", w.run()[0] == 0)))
    cannot("no list of services", lambda w: os.remove(w.board + "a55/services"), "a55/services")
    cannot("empty list of services", lambda w: put(w.repo, "br2-external/board/musicos/a55/services", b""), "a55/services")
    board = "is not br2-external/board/musicos/"
    refused("changed file of the overlay", lambda w: put(w.tree, "etc/fstab"), "/etc/fstab: %srootfs-overlay/etc/fstab" % board)
    refused("changed file of the overlay that a package has too", lambda w: put(w.tree, "etc/avahi/avahi-daemon.conf"),
            "/etc/avahi/avahi-daemon.conf: %srootfs-overlay/etc/avahi/avahi-daemon.conf" % board)
    refused("link instead of a file of the overlay", lambda w: put(w.tree, "etc/fstab", link="/etc/passwd"),
            "/etc/fstab: %srootfs-overlay/etc/fstab" % board)
    refused("S17dac of the other models", lambda w: put(w.tree, "etc/init.d/S17dac", open(
        w.board + "rootfs-overlay/etc/init.d/S17dac", "rb").read()), "/etc/init.d/S17dac: %sa55/S17dac" % board)
    refused("changed license", lambda w: put(w.tree, "usr/share/licenses/musicOS/WEBD-MIT.txt"),
            "/usr/share/licenses/musicOS/WEBD-MIT.txt: is not webd/LICENSE")
    refused("link to the same content", lambda w: (os.rename(w.tree + "/etc/fstab", w.tree + "/etc/issue"),
                                                   put(w.tree, "etc/fstab", link="issue")),
            "/etc/fstab: %srootfs-overlay/etc/fstab" % board)
    refused("keys of ssh elsewhere", lambda w: put(w.tree, "root/.ssh", link="/data/ssh"),
            "/root/.ssh: is not the link to /opt3/musicOS/data/ssh")
    refused("file instead of a link", lambda w: put(w.tree, "etc/avahi/services"),
            "/etc/avahi/services: is not the link to /run/avahi/services")
    refused("special file", lambda w: os.mkfifo(w.tree + "/etc/pipe"), "/etc/pipe: special file outside /dev")
    refused("special file in /dev that is no device", lambda w: os.mkfifo(w.tree + "/dev/pipe"),
            "/dev/pipe: special file outside /dev")


def test_names():
    for ext in ("img", "bin", "upg", "ext4", "ko", "tbl", "a", "o", "gz", "zst", "db", "ttf", "mp3", "flac", "wav", "pem", "key", "env"):
        named("usr/lib/thing." + ext, "forbidden extension ." + ext)
    # Only this link of this package.
    refused("mkfs.ext4 that is a file", lambda w: (os.remove(w.tree + "/sbin/mkfs.ext4"), put(w.tree, "sbin/mkfs.ext4", elf(2))),
            "/sbin/mkfs.ext4: forbidden extension .ext4")
    refused("mkfs.ext4 of another package", lambda w: (w.package.update({"e2fsprogs": ["sbin/mke2fs"], "skeleton": ["etc/passwd", "sbin/mkfs.ext4"]}),
                                                       w.write_out()), "/sbin/mkfs.ext4: forbidden extension .ext4")
    for path in ("usr/sbin/mkfs.ext4", "sbin/fsck.ext4", "sbin/mkfs.ext4.ext4"):
        refused("link " + path, lambda w, p=path: w.installed(p, package="e2fsprogs", link="mke2fs"), "/%s: forbidden extension .ext4" % path)
    named("usr/lib/THING.KO", "forbidden extension .ko")
    named("usr/share/sounds/alsa/Front_Center2.wav", "forbidden extension .wav", "alsa-utils")
    named("usr/share/music/a.wav", "forbidden extension .wav", "alsa-utils")
    named("usr/share/sounds/alsa/Noise.wav", "forbidden extension .wav", "mpg123")
    page, why = "usr/share/musicos/web/index.html.gz", "is not the packed file next to it"
    for label, data in (("another page", gzip.compress(b"<p>\n")), ("not packed", b"<p>page\n"), ("cut off", gzip.compress(b"<p>page\n")[:-3]),
                        ("more after it", gzip.compress(b"<p>page\n") + b"more")):
        refused("packed page: " + label, lambda w, d=data: put(w.tree, page, d), "/%s: %s" % (page, why))
    refused("packed page alone", lambda w: os.remove(w.tree + "/" + page[:-3]), "/%s: %s" % (page, why))
    named("usr/share/musicos/web/thing.bin.gz", "forbidden extension .gz", "musicos-webd")
    named("usr/share/web/index.html.gz", "forbidden extension .gz", "musicos-webd")
    refused("packed page of another package", lambda w: (w.package.update({"musicos-webd": [page[:-3]], "skeleton": ["etc/passwd", page]}),
                                                         w.write_out()), "/%s: forbidden extension .gz" % page)
    for name in ("ov_1291", "tc_1291_cew", "OV_1291", "ovt", "id_rsa", ".env"):
        named("usr/lib/" + name, "name of a Sony audio table or a secret")
    for name in ("libMali_linux.so", "libmali.so.1", "libEGL.so", "libEGL.so.1.4", "libGLESv2.so.2", "libfdk-aac.so.2"):
        named("usr/lib/" + name, "library that must not be in the image", data=elf())
    refused("link named like Mali", lambda w: w.installed("usr/lib/libMali_linux.so", link="/system/lib/x"),
            "/usr/lib/libMali_linux.so: library that must not be in the image")
    for d in ("firmware", "backup", "private"):
        refused("folder " + d, lambda w, d=d: w.installed("usr/%s/x" % d),
                "/usr/%s: folder '%s'" % (d, d), "/usr/%s/x: folder '%s'" % (d, d))
    refused("key of OpenSSL", lambda w: w.installed("etc/ssl/private/x"), "/etc/ssl/private/x: folder 'private'")
    refused("folder in that of OpenSSL", lambda w: os.makedirs(w.tree + "/etc/ssl/private/x"),
            "/etc/ssl/private/x: folder 'private'")
    refused("such a folder elsewhere", lambda w: os.makedirs(w.tree + "/etc/private"), "/etc/private: folder 'private'")
    refused("empty folder", lambda w: os.makedirs(w.tree + "/lib/firmware"), "/lib/firmware: folder 'firmware'")
    for option in ("FDK_AAC", "MUSICOS_BLUEZ_ALSA_AAC", "FFMPEG_NONFREE", "FFMPEG_GPL", "MALI_BLOB", "SONY_ADBD"):
        line = "BR2_PACKAGE_%s=y" % option
        refused("option " + option, lambda w, o=line: w.write_out("BR2_arm=y\n%s\nBR2_x=y\n" % o), ".config: " + line)
    for package in ("mali-blob", "sony-adbd", "fdk-aac"):
        refused("package " + package, lambda w, p=package: w.installed("usr/lib/x", package=p), "packages: " + package)


def test_content():
    content("volume table, renamed", lambda w: w.table, "volume table of Sony")
    content("serial number in a text", "a androidboot.serialno=1234567\n", "contains a serial number")
    content("serial number in a program", elf(more=b"androidboot.serialno=A1\0"), "contains a serial number")
    for data, what in ((b"ANDROID!\0", "contains an Android boot image"), (b"ANDROID!text", "Android boot image"),
                       (b"x" * 700 + b"ANDROID!\0", "contains an Android boot image"),
                       (b"y" * 512 + b"ANDROID!", "Android boot image behind a MediaTek header"),
                       (b"\x88\x16\x88\x58lk", "MediaTek partition header"),
                       (b"\0\0\x88\x16\x88\x58lk", "contains a MediaTek partition header"),
                       (b"MMM\x01x", "MediaTek preloader/download agent"), (b"EMMC_BOOT", "eMMC boot area"),
                       (b"hsqs", "squashfs image"), (b"070701", "cpio archive"), (b"SQLite format 3\0", "SQLite database"),
                       (b"\0" * 0x438 + b"\x53\xef", "ext2/3/4 image")):
        content(what, data, what)
    content("boot image in a program", elf(more=b"ANDROID!"), "contains an Android boot image")
    content("kernel module, renamed", elf(1), "kernel module or object file")
    content("memory of a program", elf(4), "kernel module or object file")
    for label, data in (("64 bit", elf(start=b"\x7fELF\2\1\1")), ("big endian", elf(start=b"\x7fELF\1\2\1")),
                        ("x86", elf(machine=3)), ("cut off", elf()[:51])):
        content("program: " + label, data, "program for another processor")
    content("program with fdk-aac", elf(more=b"libfdk-aac.so.2\0"), "uses fdk-aac")
    content("FFmpeg with fdk-aac", elf(more=b"--disable-libx264 --enable-libfdk-aac\0"), "uses fdk-aac")
    content("FFmpeg without, but linked to it", elf(more=b"libfdk-aac.so.2\0--disable-libfdk-aac\0"), "uses fdk-aac")
    begin = b"-----BEGIN %s-----\n" % b"RSA PRIVATE KEY"
    secret = "contains a private key or an access token"
    content("key", begin + b"abc", secret)
    content("key in a program", elf(more=begin + b"A" * 64), secret)
    content("key with a header in a program", elf(more=begin + b"Proc-Type: 4,ENCRYPTED\n\n" + b"A" * 64), secret)
    content("token in a program", elf(more=b"\0" + b"ghp_" + b"a1" * 18), secret)
    content("newer token in a program", elf(more=b"\0" + b"github_pat_" + b"a1" * 20), secret)
    text = "usr/share/licenses/buildroot/licenses/x/COPYING"
    refused("binary license", lambda w: put(w.tree, text, b"a\0b"), "/%s: binary file where only text belongs" % text)
    refused("program as a license", lambda w: put(w.tree, text, elf()), "/%s: program where only text belongs" % text)
    refused("program as musicos-release", lambda w: put(w.tree, "etc/musicos-release", elf()),
            "/etc/musicos-release: program where only text belongs")


def test_cannot():
    lists = "build/packages-file-list.txt"
    cannot("no list of packages", lambda w: os.remove(w.out + "/" + lists), "FileNotFoundError")
    cannot("empty list of packages", lambda w: put(w.out, lists, b""), "is empty")
    cannot("strange list of packages", lambda w: put(w.out, lists, b"x,/etc/passwd\n"), "packages-file-list.txt: ")
    cannot("no options", lambda w: os.remove(w.out + "/.config"), "FileNotFoundError")
    cannot("no sums in S17dac", lambda w: put(w.board, "a55/S17dac"), "sums of the volume tables")
    cannot("one sum in S17dac", lambda w: put(w.board, "a55/S17dac", b"0" * 64 + b"\n"), "sums of the volume tables")
    louder = next(line for line in open(HERE + "/dac-table-test.py") if line.startswith("LOUDER = ")).split('"')[1]
    cannot("the louder table is approved", lambda w: edit(w, "br2-external/board/musicos/a55/S17dac", 'S="', 'S="\n' + louder),
           "sums of the volume tables")

    def louder_too(w):
        edit(w, "scripts/dac-table-test.py", louder, hashlib.sha256(b"loud").hexdigest())
        w.installed("usr/lib/thing", b"loud")
    refused("the louder table", louder_too, "/usr/lib/thing: volume table of Sony")
    cannot("no sum of the louder table", lambda w: edit(w, "scripts/dac-table-test.py", 'LOUDER = "', 'LOUD = "'),
           "sums of the volume tables")


def test_images():
    if not shutil.which("debugfs") or not shutil.which("mke2fs"):
        if sys.platform == "darwin":
            print("image-guard-test: no debugfs here, real images LEFT OUT")
        else:
            check("debugfs and mke2fs", False, "missing")
        return

    def use(w):
        image, new = w.top + "/a.ext4", w.top + "/unpacked"

        def make(*commands):
            shutil.rmtree(new, ignore_errors=True)
            if os.path.exists(image):
                os.remove(image)
            # As in musicos_defconfig, only smaller.
            subprocess.run(["mke2fs", "-q", "-t", "ext4", "-O", "^64bit,^metadata_csum,^orphan_file", "-d", w.tree, image, "16M"],
                           check=True)
            script = "\n".join(("mkdir /dev/pts", "cd /dev", "mknod null c 1 3", "mknod loop0 b 7 0", "cd /") + commands) + "\n"
            subprocess.run(["debugfs", "-w", "-f", "-", image], input=script.encode(), check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        def run(path=None):
            return w.run("--image", image, "--tree", new, path=path)

        def image_case(label, code, reasons, *commands, before=None):
            make(*commands)
            if before:
                before()
            rc, said = run()
            check("image: " + label, rc == code and (reasons in said) and (code != 1 or len(said.splitlines()) == 2),
                  "code %d\n%s" % (rc, said))

        w.run()
        folder = {r.split("\t")[5]: r.split("\t")[0] for r in open(w.top + "/list").read().splitlines()}
        image_case("as it should be", 0, "2 node")
        rows = {r.split("\t")[5]: r.split("\t") for r in open(w.top + "/list").read().splitlines()}
        extra = {"/lost+found", "/dev/pts", "/dev/null", "/dev/loop0"}
        check("image: the same files as in the folder", {p: r[0] for p, r in rows.items() if p not in extra} == folder and
              extra <= set(rows), str(set(rows) ^ set(folder)))
        check("image: a device in the list", rows["/dev/null"][4] == "device table" and rows["/dev/null"][1][:2] == "02",
              str(rows["/dev/null"]))
        rc, said = run()
        check("image: the folder is not empty", rc == 2 and "is not empty" in said, said)

        image_case("device outside /dev", 1, "/null: special file outside /dev", "mknod null c 1 3")
        image_case("pipe in /dev", 1, "/dev/p: special file outside /dev", "cd /dev", "mknod p p")
        put(w.top, "forged", b"text\n")
        image_case("unknown file", 1, "/new: of unknown origin", "write %s/forged new" % w.top)
        image_case("file without a name", 1, "files in use, but", "unlink /etc/hostname")
        image_case("name with a backslash", 2, "unusual name", "write %s/forged a\\b" % w.top)

        def at_the_end(data, back=65536):
            def write():
                with open(image, "r+b") as f:
                    f.seek(-back, 2)
                    assert not f.read(4096).strip(b"\0")
                    f.seek(-back, 2)
                    f.write(data)
            return write
        image_case("serial number in free space", 1, "the image: contains a serial number", before=at_the_end(b"androidboot.serialno=7"))
        image_case("boot image in free space", 1, "the image: contains an Android boot image", before=at_the_end(b"ANDROID!"))
        image_case("the same word in the middle of a sector", 0, "OK", before=at_the_end(b"xANDROID!"))
        image_case("the word in the middle, then first in a sector", 1, "the image: contains an Android boot image",
                   before=at_the_end(b"xANDROID!".ljust(512, b"\0") + b"ANDROID!"))
        image_case("the word first in a sector, then a header", 1, "the image: contains a MediaTek partition header",
                   before=at_the_end(b"\x88\x16\x88\x58" + b"\x01\x88\x16\x88\x58"))
        image_case("cut off", 2, "cannot check", before=lambda: os.truncate(image, 1024 * 1024))
        image_case("no image at all", 2, "cannot check", before=lambda: put(w.top, "a.ext4", b"x" * 9999))

        # debugfs ends with 0 whatever it did.
        real = shutil.which("debugfs")
        for label, answer, reason in (
                ("nothing listed", "debugfs: ls -p /", "the image is empty"),
                ("a folder left out", "", "not every folder was listed"),
                ("a line of another form", "debugfs: ls -p /\n/12/100644/0/0/name/", "cannot read"),
                ("a line before the first folder", "/12/100644/0/0/name/5/", "cannot read")):
            put(w.top, "bin/debugfs", "#!/bin/sh\ncat >/dev/null\ncat <<'END'\n%s\nEND\n" % answer)
            os.chmod(w.top + "/bin/debugfs", 0o755)
            shutil.rmtree(new, ignore_errors=True)
            rc, said = run(path=w.top + "/bin:" + os.environ["PATH"])
            check("image: " + label, rc == 2 and reason in said, "code %d\n%s" % (rc, said))
        for label, lines, reason in (
                ("one file not unpacked", 'if grep -q rdump "$T"; then rm "%s/etc/hostname"; fi' % new, "did not unpack /etc/hostname"),
                ("one file cut off", 'if grep -q rdump "$T"; then : >"%s/etc/hostname"; fi' % new, "did not unpack /etc/hostname"),
                ("one file too many", 'if grep -q rdump "$T"; then echo x >"%s/more"; fi' % new, "but not in the image: ['more']"),
                ("a link as long as the file", 'if grep -q rdump "$T"; then ln -sf 12345 "%s/etc/hostname"; fi' % new,
                 "did not unpack /etc/hostname"),
                ("an error of rdump", 'if grep -q rdump "$T"; then echo "rdump: something" >&2; fi', "debugfs: rdump: something"),
                ("an error on stderr", 'echo "ls: something" >&2', "debugfs: ls: something"),
                ("an exit code", "exit 3", "debugfs: code 3")):
            make()
            put(w.top, "bin/debugfs", '#!/bin/sh\nT="%s/asked"\ncat >"$T"\n%s "$@" <"$T"\n%s\n' % (w.top, real, lines))
            os.chmod(w.top + "/bin/debugfs", 0o755)
            rc, said = run(path=w.top + "/bin:" + os.environ["PATH"])
            check("image: " + label, rc == 2 and reason in said, "code %d\n%s" % (rc, said))
    with_world(use)


test_origin()
test_names()
test_content()
test_cannot()
test_images()
print("image-guard-test: %d of %d passed" % (good, good + bad))
sys.exit(1 if bad else 0)
