#!/usr/bin/env python3
"""The font of NW-A55 on its way to /opt3: the real S91musicos-ui.

  scripts/a55-font-copy-test.py [shell...]     default: dash if there is one, else sh

Runs the script in a folder of its own.  The programs it uses are stand-ins that
call the real ones, write down every step and can fail or stop everything at
one: then the power is gone.  What has not been through sync by then is lost, in
two ways: the new names are there but the contents are cut in half, or
everything is as it was at the last sync.  The font has to be a whole one after
each, old or new, and the new one after the next start.

Exit code 0: everything passed.
"""
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, "br2-external/board/musicos/rootfs-overlay/etc/init.d/S91musicos-ui")
PROGRAMS = ("grep", "rm", "cmp", "wc", "df", "awk", "cp", "sync", "mv", "mkdir")
OLD, NEW = b"the old font\n" * 5000, b"the new font\n" * 6000
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    good, bad = good + bool(ok), bad + (not ok)
    print("%-5s %s%s" % ("ok" if ok else "FAIL", label, "" if ok or not more else "\n" + str(more)))


STAND_IN = r'''#!/bin/sh
# NAME ARGUMENTS: one step.  $TOP/plan: "<name> <what>" or "<name>/<the how many-th> <what>".
name=${0##*/}
echo "$name $*" >>"$TOP/steps"
n=$name/$(/usr/bin/grep -c "^$name " "$TOP/steps")
what=
while read -r which do; do
	case $which in "$n"|"$name") what=$do ;; esac
done <"$TOP/plan"
half() { /usr/bin/head -c 30000 "$1" >"$2"; }
case $what in
off) kill -9 0 ;;
half-off) [ "$name" != cp ] || half "$1" "$2"; kill -9 0 ;;
half-fail) half "$1" "$2"; exit 1 ;;
half-ok) half "$1" "$2"; exit 0 ;;
fail) exit 1 ;;
say*) echo "Filesystem 1024-blocks Used Available Capacity Mounted"; echo "/dev/x 1 1 ${what#say } 1% /opt3"; exit 0 ;;
nothing) exit 0 ;;
esac
case $name in
sync) # from here on the disk has everything
	/bin/rm -rf "${TOP:?}/disk"; /bin/cp -Rp "$TOP/opt3" "$TOP/disk"
	/bin/ls -i "$TOP/opt3/musicOS/data" >"$TOP/inodes" ;;
*) exec "${0%/bin/*}/real/$name" "$@" ;;
esac
'''


def stand_ins(top):
    """One set for all cases: a new program takes a Mac a second to look at."""
    os.mkdir(os.path.join(top, "bin"))
    os.mkdir(os.path.join(top, "real"))
    for name, text in [(name, STAND_IN) for name in PROGRAMS] + [
            ("flock", "#!/bin/sh\nexit 0\n"), ("start-stop-daemon", '#!/bin/sh\necho "start $*" >>"$TOP/started"\n')]:
        path = os.path.join(top, "bin", name)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        os.chmod(path, 0o755)
    for name in PROGRAMS:
        os.symlink(shutil.which(name, path="/usr/bin:/bin"), os.path.join(top, "real", name))


class Player:
    def __init__(self, top, shell, script=None, device="a55"):
        self.top, self.shell = tempfile.mkdtemp(dir=top), shell
        for d in ("opt3/musicOS/data", "contents/musicOS/player", "etc/musicos", "run/musicos", "usr/bin", "dev"):
            os.makedirs(self.path(d))
        self.put("usr/bin/musicos-launcher", "#!/bin/sh\n", 0o755)
        self.put("etc/musicos-release", "version=1\ndevice=%s\n" % device)
        self.put("dev/kmsg", "")
        text = script or open(SCRIPT, encoding="utf-8").read()
        text = re.sub(r"(?<![\w$])/(opt3|contents|etc|run|usr/bin|dev/kmsg|data|tmp)(?=[/\w ]|$|\")", self.top + r"/\1", text, flags=re.M)
        text, n = re.subn(r"^PATH=.*$", "PATH=%s:/usr/bin:/bin" % os.path.join(top, "bin"), text, flags=re.M)
        assert n == 1
        self.put("S91", text)
        self.font, self.source = self.path("opt3/musicOS/data/font.otf"), self.path("contents/musicOS/player/font.otf")

    def path(self, name):
        return os.path.join(self.top, name)

    def put(self, name, data, mode=0o644):
        path = name if os.path.isabs(name) else self.path(name)
        with open(path, "wb") as f:
            f.write(data if isinstance(data, bytes) else data.encode())
        os.chmod(path, mode)

    def read(self, name):
        try:
            return open(name if os.path.isabs(name) else self.path(name), "rb").read()
        except FileNotFoundError:
            return None

    def files(self, old, new, stale=False):
        for path, data in ((self.font, old), (self.source, new), (self.font + ".new", b"half" if stale else None)):
            if data is None:
                if os.path.exists(path):
                    os.remove(path)
            else:
                self.put(path, data)
        # All of this is on the disk.
        shutil.rmtree(self.path("disk"), ignore_errors=True)
        shutil.copytree(self.path("opt3"), self.path("disk"))
        self.put("inodes", "".join("%d x\n" % os.stat(os.path.join(self.path("opt3/musicOS/data"), n)).st_ino
                                   for n in os.listdir(self.path("opt3/musicOS/data"))))

    def start(self, plan=""):
        """The steps, and whether the interface was started."""
        for name, text in (("plan", plan + "\n"), ("steps", ""), ("started", ""), ("dev/kmsg", "")):
            self.put(name, text)
        self.run = subprocess.run([*self.shell.split(), self.path("S91"), "start"], env=dict(os.environ, TOP=self.top),
                                  capture_output=True, text=True, timeout=60, start_new_session=True)
        self.steps = self.read("steps").decode().replace(self.top, "").splitlines()
        self.up = self.read("started").count(b"-S ") == 1 and self.run.returncode == 0
        return self.steps

    def power_off(self, way):
        data = self.path("opt3/musicOS/data")
        if way == "contents":
            kept = {line.split()[0] for line in self.read("inodes").decode().splitlines()}
            for n in os.listdir(data):
                p = os.path.join(data, n)
                if str(os.stat(p).st_ino) not in kept:
                    os.truncate(p, os.path.getsize(p) // 2)
        else:
            shutil.rmtree(self.path("opt3"))
            shutil.copytree(self.path("disk"), self.path("opt3"))

    def left(self):
        return sorted(os.listdir(self.path("opt3/musicOS/data")))


def tests(top, shell):
    def label(text):
        return "%s: %s" % (shell, text)

    def player(old, new, **options):
        p = Player(top, shell, **{k: v for k, v in options.items() if k != "stale"})
        p.files(old, new, options.get("stale", False))
        return p

    def result(name, p, font, copied, said=False):
        check(label(name + ": the interface starts"), p.up, p.run)
        check(label(name + ": the right font"), p.read(p.font) == font, (p.steps, p.run))
        check(label(name + ": no other file left"), p.left() == (["font.otf"] if font is not None else []), p.left())
        check(label(name + ": copied: %s" % copied), any(s.startswith("cp ") for s in p.steps) == copied, p.steps)
        check(label(name + ": said so: %s" % said), (b"font.otf not copied" in p.read("dev/kmsg")) == said, p.read("dev/kmsg"))
        check(label(name + ": nothing else said"), p.run.stderr == "", p.run.stderr)

    for name, old, new, font, copied in (
            ("first start", None, NEW, NEW, True), ("another font", OLD, NEW, NEW, True),
            ("the same font", NEW, NEW, NEW, False), ("a font cut off earlier", NEW[:30000], NEW, NEW, True),
            ("an empty copy", b"", NEW, NEW, True), ("same size, one byte differs", NEW[:-1] + b"x", NEW, NEW, True),
            ("no source", OLD, None, OLD, False), ("no source and no font", None, None, None, False),
            ("empty source", OLD, b"", OLD, False)):
        for stale in (False, True):
            p = player(old, new, stale=stale)
            p.start()
            result(name + (", half a copy left" if stale else ""), p, font, copied)
    # A wrong clock: 1970 or 2038 for either file, and both the same.
    for a, b in ((0, 2 ** 31 - 10), (2 ** 31 - 10, 0), (10 ** 9, 10 ** 9)):
        for old, copied in ((OLD, True), (NEW, False)):
            p = player(old, NEW)
            os.utime(p.font, (a, a))
            os.utime(p.source, (b, b))
            p.start()
            result("copy from %d, source from %d, %s" % (a, b, "another" if copied else "the same"), p, NEW, copied)
    need = len(NEW) // 1024 + 4096
    for name, plan, old, font, copied, said in (
            ("no space", "df say 0", OLD, OLD, False, True), ("1 KB too little", "df say %d" % (need - 1), OLD, OLD, False, True),
            ("just enough space", "df say %d" % need, OLD, NEW, True, False),
            ("no space and no font", "df say 0", None, None, False, True),
            ("space unknown", "df fail", OLD, NEW, True, False),
            ("full while copying", "cp half-fail", OLD, OLD, True, True),
            ("full while copying, no font", "cp half-fail", None, None, True, True),
            ("cut off, cp does not notice", "cp half-ok", OLD, OLD, True, True),
            ("cp copies nothing", "cp nothing", OLD, OLD, True, True), ("cp fails", "cp fail", OLD, OLD, True, True),
            ("mv fails", "mv fail", OLD, OLD, True, True), ("sync fails", "sync fail", OLD, OLD, True, True)):
        p = player(old, NEW)
        p.start(plan)
        result(name, p, font, copied, said)
        p.start()
        result(name + ", next start", p, NEW, font != NEW)
    # The power goes before every step, in the middle of cp, and after the last one.
    for old in (OLD, None):
        p = player(old, NEW)
        steps = p.start()
        check(label("to the disk before and after mv"), [s.split()[0] for s in steps if s.split()[0] in ("cp", "sync", "mv")]
              == ["cp", "sync", "mv", "sync"], steps)
        names = [s.split()[0] for s in steps]
        plans = ["%s/%d off" % (n, names[:i + 1].count(n)) for i, n in enumerate(names)] + ["cp half-off", ""]
        for plan in plans:
            for way in ("nothing", "contents", "all"):
                p = player(old, NEW)
                p.start(plan)
                name = "power off, %s font, %s, %s lost" % ("old" if old else "no", plan or "after the last step", way)
                if plan:
                    check(label(name + ": stopped there"), p.run.returncode == -signal.SIGKILL and not p.up, p.run)
                if way != "nothing":
                    p.power_off(way)
                left = p.read(p.font)
                check(label(name + ": a whole font or the same as before"), left in ((NEW,) if not plan else (old, NEW)), p.steps)
                p.start()
                result(name + ", next start", p, NEW, left != NEW)
    # Without device=a55 nothing but what the authors do.
    text = open(SCRIPT, encoding="utf-8").read()
    authors = re.sub(r"^\t# NW-A55: .*?^\t# NW-A55 end\n", "", text, flags=re.M | re.S)
    check(label("the parts of NW-A55 found"), "NW-A55" not in authors and "a55" not in authors)
    for device in ("zx300a", "wm1a", "a55x"):
        for old, new in ((None, NEW), (OLD, NEW), (OLD, None), (None, None)):
            now, before = player(old, new, device=device), player(old, new, script=authors, device=device)
            for p in (now, before):
                if old and new:
                    os.utime(p.font, (1, 1))
                p.start()
            steps = [s for s in now.steps if s != "grep -qx device=a55 /etc/musicos-release"]
            check(label("%s, %s, %s: as before" % (device, old and "old", new and "new")),
                  steps == before.steps and len(now.steps) == len(steps) + 1 and now.up and before.up
                  and now.read(now.font) == before.read(before.font) and now.left() == before.left(), (now.steps, before.steps))


shells = sys.argv[1:] or [shutil.which("dash") or "sh"]
with tempfile.TemporaryDirectory(prefix="a55-font-copy.") as TOP:
    TOP = os.path.realpath(TOP)
    stand_ins(TOP)
    for one in shells:
        tests(TOP, one)
print("a55-font-copy-test: %d of %d passed" % (good, good + bad))
sys.exit(bad > 0)
