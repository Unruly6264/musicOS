#!/usr/bin/env python3
"""Tests scripts/a55-mistakes.py: with the real checks and a small made-up image
every mistake is noticed; then one check at a time is made blind, or refuses for
another reason, and that has to be an error.

QEMU is a stand-in here, a55-qemu-test.py tests the real script.  The rest needs
debugfs and mke2fs: without them that part fails, except on a Mac, where it is
left out.  Nothing here comes from a player.
"""
import hashlib
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
os.environ["PATH"] += ":/usr/sbin:/sbin"
import arm_elf  # noqa: E402

spec = importlib.util.spec_from_file_location("a55_mistakes", os.path.join(HERE, "a55-mistakes.py"))
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
COMMIT = "0123456789abcdef0123456789abcdef01234567"
RELEASE = "device=a55\ninstall=no\n"
CONTROLS = ("image-guard.py", "kernel-310-check.py", "a55-image-check.py")
NAMES = [what for what, *_ in m.MISTAKES]
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    if ok:
        good += 1
    else:
        bad += 1
        print("FAIL  %s\n      %s" % (label, str(more).strip().replace("\n", "\n      ")[-1500:]))


def elf(*needed, more=b""):
    """A program for Linux 3.2 with these libraries."""
    note = struct.pack("<3I4s4I", 4, 16, 1, b"GNU\0", 0, 3, 2, 0)
    strings, at = b"\0", []
    for name in needed:
        at.append(len(strings))
        strings += name.encode() + b"\0"
    dynamic = b"".join(struct.pack("<2I", 1, a) for a in at) + bytes(8)
    body, sections, names = b"", bytes(40), b"\0.x\0"
    for kind, data, link in ((3, strings, 0), (6, dynamic, 1), (1, more, 0), (3, names, 0)):
        sections += struct.pack("<10I", 1, kind, 0, 0, 116 + len(body), len(data), link, 0, 4, 0)
        body += data
    return (b"\x7fELF\1\1\1".ljust(16, b"\0") + struct.pack("<2H5I6H", 2, 40, 1, 0, 52, 116 + len(body), 0, 52, 32, 1, 40, 5, 4)
            + struct.pack("<8I", 4, 84, 0, 0, 32, 32, 4, 4) + note + body + sections)


# --- the made-up program -----------------------------------------------------------------
for numbers in ((3, 11, 0), (3, 10, 0)):
    program = arm_elf.Elf(m.program_for(numbers))
    check("made-up program for %d.%d" % numbers[:2], program.program and program.kernel == numbers and not program.libraries)
check("no reasons without the line with their number", m.reasons("  a\n", "x.py") == [])
check("no reasons when their number is wrong", m.reasons("BLOCKED by x.py: 2 reason(s)\n  a\n", "x.py") == [])
check("no reasons of another check", m.reasons("BLOCKED by xxpy: 1 reason(s)\n  a\n", "x.py") == [])
check("reasons", m.reasons("z\nBLOCKED by x.py: 2 reason(s)\n  a\n  b\nend\n", "x.py") == ["a", "b"])

# Runs a check, or something in its place, and changes what it says.
WRAPPER = """import os, subprocess, sys
REAL = %r
if __name__ != "__main__":
    exec(compile(open(REAL).read(), REAL, "exec"))
else:
    r = subprocess.run([sys.executable, REAL] + sys.argv[1:], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    code, said = r.returncode, r.stdout
    work = " ".join(sys.argv)
    %s
    print(said, end="")
    sys.exit(code)
"""
# In place of main() of a55-qemu.py.
QEMU = """
def main():
    p = argparse.ArgumentParser()
    for name in "image work packages report console cc qemu".split(): p.add_argument("--" + name, required=True)
    p.add_argument("--qemu-option", action="append"); p.add_argument("--short", action="store_true")
    a = p.parse_args()
    image = read(a.image)
    broken = b"\\nexit 1\\n" in image
    code, sum, lines = int(broken), hashlib.sha256(image).hexdigest(), ["BAD  " + x for x in %r] if broken else []
    parts = list(SHORT) if a.short else list(SECONDS)
    os.makedirs(a.work)
    %s
    with open(a.report, "w") as f:
        f.write("\\n".join(["image sha256=" + sum] + ["--- " + x for x in parts] + ["ok   something"] + lines) + "\\n")
    with open(%r, "a") as f: f.write(" ".join(sys.argv[1:]) + "\\n")
    return code


if __name__ == "__main__":
"""


class World:
    def __init__(self, top):
        self.top, self.repo, self.out = top, top + "/repo", top + "/out"
        os.makedirs(self.repo)
        shutil.copytree(HERE, self.repo + "/scripts", ignore=shutil.ignore_patterns("__pycache__"))
        for name in ("br2-external", "webd", "player", "LICENSES", "LICENSE.md"):
            os.symlink(os.path.join(ROOT, name), os.path.join(self.repo, name))
        self.release = self.inside = RELEASE     # in the manifest, in the image
        self.package = {
            "initscripts": {"etc/init.d/rcS": b"#!/bin/sh\n"},
            "musicos-webd": {"usr/bin/musicos-webd": elf(more=b"\0getrandom\0statx\0")},
            "avahi": {"usr/sbin/avahi-daemon": elf(m.LIBRARY), "usr/sbin/avahi-dnsconfd": elf(),
                      "usr/lib/libavahi-core.so.7.1.0": elf(), "usr/lib/libavahi-core.so.7": "libavahi-core.so.7.1.0",
                      "usr/bin/avahi-other": elf(m.LIBRARY)},
            "skeleton": {"etc/passwd": b"root\n", "lib": "usr/lib", "usr/share/text": b"text\n"}}
        self.proof = "image sha256={}\n" + "".join("--- %s\nok   x\n" % s for s in m.qemu_test.SECONDS) + m.qemu_test.WORKS + "\n"
        self.qemu("pass")

    def qemu(self, change):
        path = self.repo + "/scripts/a55-qemu.py"
        text = open(os.path.join(HERE, "a55-qemu.py")).read()
        end = '\nif __name__ == "__main__":\n'
        assert text.count(end) == 1
        open(path, "w").write(text.replace(end, QEMU % (m.IN_QEMU, change, self.top + "/asked")))

    def wrap(self, name, change):
        path = self.repo + "/scripts/" + name
        os.rename(path, path[:-3] + "-real.py")
        open(path, "w").write(WRAPPER % (path[:-3] + "-real.py", change))

    def build(self):
        tree, self.images = self.top + "/tree", self.out + "/images"
        os.makedirs(self.images)
        os.makedirs(self.out + "/build")
        for files in self.package.values():
            for path, data in files.items():
                where = os.path.join(tree, path)
                os.makedirs(os.path.dirname(where), exist_ok=True)
                if isinstance(data, str):
                    os.symlink(data, where)
                else:
                    open(where, "wb").write(data)
        open(tree + "/etc/musicos-release", "w").write(self.inside)
        open(self.out + "/.config", "w").write("BR2_arm=y\n")
        open(self.out + "/build/packages-file-list.txt", "w").write(
            "".join("%s,./%s\n" % (p, f) for p, files in self.package.items() for f in files))
        a, b = (self.images + "/rootfs-%s.ext4" % slot for slot in "ab")
        subprocess.run(["mke2fs", "-q", "-t", "ext4", "-b", "1024", "-O", "^64bit,^metadata_csum,^orphan_file", "-d", tree, a, "8M"], check=True)
        shutil.copyfile(a, b)
        self.sum = hashlib.sha256(open(a, "rb").read()).hexdigest()
        open(self.images + "/musicos-rootfs.manifest", "w").write(
            "%s  rootfs-a.ext4\n%s  rootfs-b.ext4\n%sgit=%s\n" % (self.sum, self.sum, self.release, COMMIT[:7]))
        open(self.top + "/qemu.txt", "w").write(self.proof.format(self.sum))

    def run(self, path=None):
        r = subprocess.run([sys.executable, self.repo + "/scripts/a55-mistakes.py", "--images", self.images, "--out", self.out,
                            "--commit", COMMIT, "--work", self.top + "/work", "--qemu-report", self.top + "/qemu.txt",
                            "--packages", self.top + "/debs", "--report", self.top + "/report", "--cc", "CC", "--qemu", "QEMU",
                            "--qemu-option=-L", "--qemu-option=x"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           env=dict(os.environ, PATH=path or os.environ["PATH"]))
        return r.returncode, r.stdout


def with_world(change, then, path=None):
    top = tempfile.mkdtemp(prefix="a55-mistakes-test.")
    try:
        w = World(top)
        change(w)
        w.build()
        code, said = w.run(path and path(w))
        check("the image is never written to", all(
            hashlib.sha256(open(w.images + "/rootfs-%s.ext4" % s, "rb").read()).hexdigest() == w.sum for s in "ab"))
        then(w, code, said)
    finally:
        shutil.rmtree(top)


def part(said, name):
    """What the report says about one mistake."""
    return said.split("--- %s\n" % name, 1)[-1].split("\n--- ", 1)[0]


def error(label, change, where, words, path=None):
    """Exactly one part of the report has errors, and says these words."""
    def then(_, code, said):
        wrong = [name for name in ["no mistake"] + NAMES if "BAD " in part(said, name) and "--- " + name in said]
        lines = [line for line in part(said, where).splitlines() if line.startswith("BAD ")]
        check(label, code == 1 and wrong == [where] and len(lines) == 1 and words in lines[0] and "were noticed" not in said, said)
        check(label + ": the rest only behind a copy that passes", (("--- " + NAMES[0]) in said) == (where != "no mistake"), said)
    with_world(change, then, path)


def cannot(label, change, words, path=None):
    with_world(change, lambda w, code, said: check(label, code == 2 and words in said and "were noticed" not in said, said), path)


def tests():
    def fine(w, code, said):
        check("every mistake is noticed", code == 0 and "BAD " not in said and said.endswith("mistakes: all 4 were noticed\n"), said)
        check("the report is what was said", open(w.top + "/report").read() == said)
        check("in this order", re.findall("^--- (.*)$", said, re.M) == ["no mistake"] + NAMES, said)
        check("no copy is left", os.listdir(w.top + "/work") == [], os.listdir(w.top + "/work"))
        for name, who in zip(NAMES, ("image-guard.py", "a55-image-check.py", "kernel-310-check.py", "a55-qemu.py")):
            check(name + ": noticed by " + who, re.findall(r"^ok   (\S+) refuses it", part(said, name), re.M) == [who], said)
            check(name + ": all others accept it", len(re.findall("accepts it$", part(said, name), re.M)) == 3 - (who in CONTROLS), said)
        check("all programs that miss the library", "avahi-other needs" in said and "avahi-daemon needs" in said, said)
        asked = open(w.top + "/asked").read().splitlines()
        check("QEMU once, the short test", len(asked) == 1 and asked[0].startswith("--short --image %s/work/mistake-3/" % w.top), asked)
        check("QEMU as asked for", asked[0].endswith("--packages %s/debs --report %s/work/mistake-3/qemu.txt --console %s/work/mistake-3/console.txt"
                                                     " --cc CC --qemu QEMU --qemu-option=-L --qemu-option=x" % ((w.top,) * 3)), asked)
        # As debugfs has left it, for a kernel to mount.
        for number, (what, path, data, *_) in enumerate(m.MISTAKES):
            image = w.top + "/again"
            shutil.copyfile(w.images + "/rootfs-a.ext4", image)
            path = "/usr/lib/libavahi-core.so.7.1.0" if path == m.LIBRARY else path
            m.edit(image, path, data, number > 0, w.top + "/forged")
            r = subprocess.run(["e2fsck", "-f", "-n", image], capture_output=True, text=True, check=False)
            check(what + ": the file system is whole", r.returncode == 0, r.stdout + r.stderr)
            r = subprocess.run(["debugfs", "-R", "stat " + path, image], capture_output=True, text=True, check=False)
            check(what + ": can be started, or is gone", ("Mode:  0755" in r.stdout) == (data is not None), r.stdout + r.stderr)
    with_world(lambda w: None, fine)

    # A check that notices nothing, for each mistake.  It still writes its list.
    for name, who, reason in zip(NAMES, ("image-guard.py", "a55-image-check.py", "kernel-310-check.py"),
                                 ("/usr/share/a55-mistake.txt: of unknown origin", "avahi-daemon needs libavahi-core.so.7", "avahi-dnsconfd: made for Linux")):
        error(who + " is blind", lambda w: w.wrap(who, "code = 0"), name, who + " refuses it")
        error(who + " has no reason", lambda w: w.wrap(who, "said = 'no' if code else said"), name, who + " refuses it")
        error(who + " could not run", lambda w: w.wrap(who, "code = code and 2"), name, who + " refuses it")
        error(who + " has another reason", lambda w: w.wrap(
            who, "said = 'BLOCKED by %s: 1 reason(s)\\n  /x: y\\n' if code else said" % who), name, who + " refuses it")
        error(who + " has one reason more", lambda w: w.wrap(
            who, "said = 'BLOCKED by %s: 2 reason(s)\\n  /x: y\\n  %s\\n' if code else said" % (who, reason)), name, who + " refuses it")
        error(who + " refuses the image", lambda w: w.wrap(who, "code = 1"), "no mistake", who + " accepts it")
        other = NAMES[3]
        error(who + " refuses the broken service too", lambda w: w.wrap(who, "code = int(code or 'mistake-3' in work)"), other, who + " accepts it")

    q, first = NAMES[3], "no mistake"
    error("QEMU notices nothing", lambda w: w.qemu("code, lines = 0, []"), q, "a55-qemu.py refuses it")
    error("QEMU says so but ends well", lambda w: w.qemu("code = 0"), q, "a55-qemu.py refuses it")
    error("QEMU could not run", lambda w: w.qemu("code = 2"), q, "a55-qemu.py refuses it")
    error("QEMU finds more", lambda w: w.qemu("lines.append('BAD  musicosd answers')"), q, "a55-qemu.py refuses it")
    error("QEMU finds less", lambda w: w.qemu("lines.pop()"), q, "a55-qemu.py refuses it")
    error("QEMU had another image", lambda w: w.qemu("sum = '0' * 64"), q, "a55-qemu.py has started")
    error("QEMU did not get to the start", lambda w: w.qemu("parts.pop()"), q, "a55-qemu.py has started")
    for label, old, new in (("of another image", "{}", "0" * 64), ("with errors", m.qemu_test.WORKS, "qemu: 1 errors"),
                            ("only the short test", m.qemu_test.WORKS, "qemu: no errors in the short test"),
                            ("with a bad line", "ok   x\n--- old", "BAD  x\n--- old"), ("without a start", "--- start\n", "")):
        def other_proof(w, old=old, new=new):
            assert old in w.proof
            w.proof = w.proof.replace(old, new)
        error("proof for QEMU " + label, other_proof, first, "have passed prepare, allow, start")

    for where in ("release", "inside"):
        def installable(w, where=where):
            setattr(w, where, RELEASE.replace("=no", "=yes"))
            w.wrap("a55-image-check.py", "code = 0")
        error(f"a copy for a player ({where}), and the check is blind", installable, first, "the copy says install=no")

    def full_folder(w):
        """/usr/share gets a second block with the next name, so its size changes."""
        w.package["skeleton"].update({"usr/share/" + str(n) * size: b"" for n, size in enumerate((240, 240, 240, 230))})

    def grown(w, code, said):
        again, sizes = w.top + "/again", []
        shutil.copyfile(w.images + "/rootfs-a.ext4", again)
        m.edit(again, m.UNKNOWN, b"x", False, w.top + "/forged")
        for image in (w.images + "/rootfs-a.ext4", again):
            r = subprocess.run(["debugfs", "-R", "stat /usr/share", image], capture_output=True, text=True, check=True)
            sizes.append(r.stdout.split("Size: ")[1].split()[0])
        check("a folder that grows is no other change", code == 0 and sizes == ["1024", "2048"], f"{said} {sizes}")
    with_world(full_folder, grown)

    def debugfs(change):
        def path(w):
            os.makedirs(w.top + "/bin")
            with open(w.top + "/bin/debugfs", "w") as f:
                f.write('#!/bin/sh\ncat >"%s/commands"\n%s\nexec %s "$@" <"%s/commands"\n' % (w.top, change, shutil.which("debugfs"), w.top))
            os.chmod(w.top + "/bin/debugfs", 0o755)
            return w.top + "/bin:" + os.environ["PATH"]
        return path
    two = '[ "$1" != -w ] || ! grep -q dnsconfd "$(dirname "$0")/../commands" || echo "rm /usr/share/text" >>"$(dirname "$0")/../commands"'
    error("one file more was changed", lambda w: None, NAMES[2], "nothing else was changed", debugfs(two))
    other = """f=$(sed -n 's/^write "\\(.*\\)" a55-mistake.txt$/\\1/p' "$(dirname "$0")/../commands"); [ -z "$f" ] || echo x >>"$f\""""
    error("another file than the made-up one", lambda w: None, NAMES[0], "the made-up file is in the copy", debugfs(other))
    cannot("debugfs complains", lambda w: None, "debugfs: rm: no", debugfs('[ "$1" != -w ] || echo "rm: no" >&2'))
    cannot("debugfs fails", lambda w: None, "debugfs: 3", debugfs('[ "$1" != -w ] || exit 3'))
    cannot("the file is no longer there", lambda w: w.package["avahi"].pop("usr/sbin/avahi-dnsconfd"), "choose another file: /usr/sbin/avahi-dnsconfd")

    def unknown(w):
        w.package["skeleton"]["usr/share/a55-mistake.txt"] = b"x\n"
    cannot("the new file is there already", unknown, "choose another file: /usr/share/a55-mistake.txt")

    def no_library(w):
        for path in list(w.package["avahi"]):
            if "core" in path:
                del w.package["avahi"][path]
        w.package["avahi"].update({"usr/sbin/avahi-daemon": elf(), "usr/bin/avahi-other": elf()})
    cannot("the library is not there", no_library, "choose another file: libavahi-core.so.7")
    cannot("something is left of an earlier run", lambda w: os.makedirs(w.top + "/work"), "FileExistsError")


if all(map(shutil.which, ("debugfs", "mke2fs", "e2fsck"))):
    tests()
elif sys.platform == "darwin":
    print("a55-mistakes-test: no debugfs here, copies of images LEFT OUT")
else:
    check("debugfs, mke2fs and e2fsck", False, "missing")
print("a55-mistakes-test: %d of %d passed" % (good, good + bad))
sys.exit(1 if bad else 0)
