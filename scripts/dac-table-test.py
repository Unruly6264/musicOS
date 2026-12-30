#!/usr/bin/env python3
"""The volume tables of NW-A55 on their way to musicosd: a55/S17dac.

  scripts/dac-table-test.py [shell...]     default: dash if there is one, else sh
  scripts/dac-table-test.py --lists        only the lists, for post-build.sh

Runs the real script in a folder of its own, with made-up tables and stand-ins
for the programs that can fail or hang.  What it leaves behind has to be a table
whose checksum is in the list, or nothing.  Also compares its lists with those of
dac_guard.c: both have to know the same two tables, and not the louder one.

Exit code 0: everything passed.
"""
import hashlib
import os
import re
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, "br2-external/board/musicos/a55/S17dac")
GUARD = os.path.join(ROOT, "player/daemon/audio/dac_guard.c")
# SHA-256 of Sony's ov_1291.tbl.  Not to be approved before the quieter
# ov_1291_cew.tbl has been tried on a player; then it replaces that one.
LOUDER = "3000a4edb25f30f54f2e6e930db507fb984faea3d08dd4c39580da73512ea890"
OVT, TCT = 84950, 2888
PROGRAMS = ("sha256sum", "cp", "mv", "rm", "wc", "chmod", "mkdir", "mountpoint", "mount", "sync")
bad = good = 0


def check(label, ok, more=""):
    global bad, good
    good, bad = good + bool(ok), bad + (not ok)
    print("%-5s %s%s" % ("ok" if ok else "FAIL", label, "" if ok or not more else "\n" + str(more)))


def made_up(name, size):
    return (hashlib.sha256(name.encode()).digest() * (size // 32 + 1))[:size]


def sha(data):
    return hashlib.sha256(data).hexdigest()


CEW, LOUD, TONE = made_up("cew", OVT), made_up("loud", OVT), made_up("tone", TCT)
SUMS = {"OVT_SUMS": [sha(CEW), sha(LOUD)], "TCT_SUMS": [sha(TONE)]}
NOW = dict(SUMS, OVT_SUMS=[sha(CEW)])     # as in the image: only the quieter one
LATER = dict(SUMS, OVT_SUMS=[sha(LOUD)])  # the louder one instead of it


# --- the lists -------------------------------------------------------------------
def lists_of_script(text):
    found = {}
    for name in SUMS:
        values = re.findall(r'^%s="([^"]*)"$' % name, text, re.M)
        if len(values) != 1:
            raise ValueError("%s: %d times in S17dac" % (name, len(values)))
        found[name] = values[0].split()
        for s in found[name]:
            if not re.fullmatch(r"[0-9a-f]{64}", s) or s == "0" * 64:
                raise ValueError("%s: not a SHA-256: %s" % (name, s))
    return found


def lists_of_guard(text):
    """What a player gets: the lists after #else, not those of the test build."""
    text = re.sub(r"\\\n", " ", re.sub(r"/\*.*?\*/", " ", text, flags=re.S))
    found = {}
    for name in SUMS:
        values = re.findall(r"^#define DAC_GUARD_%s\s+\{(.*)\}\s*$" % name, text, re.M)
        if len(values) != 1:
            raise ValueError("%s: %d times in dac_guard.c" % (name, len(values)))
        found[name] = []
        if re.sub(r"\{[^{}]*\}|[\s,]", "", values[0]):
            raise ValueError("%s: cannot read %s" % (name, values[0]))
        for one in re.findall(r"\{([^{}]*)\}", values[0]):
            numbers = [int(n, 0) for n in one.replace(",", " ").split()]
            if numbers == [0]:
                continue  # stands for "none", see table_load()
            if len(numbers) != 32 or not any(numbers) or max(numbers) > 255:
                raise ValueError("%s: not a SHA-256: %s" % (name, one))
            found[name].append(bytes(numbers).hex())
    return found


def same(script, guard):
    """"", or what is different."""
    try:
        a, b = lists_of_script(script), lists_of_guard(guard)
    except ValueError as e:
        return str(e)
    return "" if a == b else "different: %s and %s" % (a, b)


def not_approved(script, guard):
    """"", or why there must not be an image with these lists."""
    why = same(script, guard)
    if why:
        return why
    for name, sums in lists_of_script(script).items():
        if len(sums) != 1:
            return "%s: %d tables instead of one" % (name, len(sums))
        if LOUDER in sums:
            return "%s: ov_1291, the louder table, is not approved" % name
    return ""


def test_lists(script, guard):
    why = not_approved(script, guard)
    check("S17dac and dac_guard.c know the same two tables", not why, why)
    # The comparison itself, with made-up lists.
    def filled(sums):
        text = script
        for name in SUMS:
            text = with_sums(text, name, sums[name])
        return text

    def c_filled(sums):
        text = guard
        for name in SUMS:
            rows = ", ".join("{ %s }" % ", ".join("0x" + s[i:i + 2] for i in range(0, 64, 2)) for s in sums[name])
            text, n = re.subn(r"^(#define DAC_GUARD_%s\s+)(?:.*\\\n)*.*$" % name, lambda m: m.group(1) + "{ " + (rows or "{ 0 }") + " }", text, flags=re.M)
            assert n == 1
        return text

    check("lists: the same three tables", not same(filled(SUMS), c_filled(SUMS)), same(filled(SUMS), c_filled(SUMS)))
    for label, other in (("one missing", dict(SUMS, OVT_SUMS=SUMS["OVT_SUMS"][:1])),
                         ("one digit", dict(SUMS, TCT_SUMS=[SUMS["TCT_SUMS"][0][:-1] + ("1" if SUMS["TCT_SUMS"][0][-1] == "0" else "0")])),
                         ("another order", dict(SUMS, OVT_SUMS=SUMS["OVT_SUMS"][::-1])),
                         ("lists swapped", {"OVT_SUMS": SUMS["TCT_SUMS"], "TCT_SUMS": SUMS["OVT_SUMS"]})):
        check("lists: noticed, only in S17dac: " + label, same(filled(other), c_filled(SUMS)))
        check("lists: noticed, only in dac_guard.c: " + label, same(filled(SUMS), c_filled(other)))
    check("lists: noticed, capitals in S17dac", same(filled({k: [s.upper() for s in v] for k, v in SUMS.items()}), c_filled(SUMS)))
    check("lists: noticed, a byte missing in dac_guard.c",
          same(filled(SUMS), c_filled(SUMS).replace("0x%s, " % SUMS["TCT_SUMS"][0][:2], "", 1)))
    # What is the same in both may still be wrong.
    check("lists: one table each", not not_approved(filled(NOW), c_filled(NOW)), not_approved(filled(NOW), c_filled(NOW)))
    for label, both, why in (("no volume table", dict(NOW, OVT_SUMS=[]), "OVT_SUMS: 0 tables"),
                             ("no tone table", dict(NOW, TCT_SUMS=[]), "TCT_SUMS: 0 tables"),
                             ("two volume tables", SUMS, "OVT_SUMS: 2 tables"),
                             ("two tone tables", dict(NOW, TCT_SUMS=[sha(TONE), sha(CEW)]), "TCT_SUMS: 2 tables"),
                             ("the louder one", dict(NOW, OVT_SUMS=[LOUDER]), "OVT_SUMS: ov_1291,"),
                             ("the louder one as a tone table", dict(NOW, TCT_SUMS=[LOUDER]), "TCT_SUMS: ov_1291,")):
        said = not_approved(filled(both), c_filled(both))
        check("lists: noticed, in both: " + label, said.startswith(why), said)
    said = not_approved(filled(NOW), c_filled(LATER))
    check("lists: noticed, one table each, but not the same", said.startswith("different: "), said)
    for name in NOW:
        said = not_approved(filled(NOW) + '%s="\n%s\n"\n' % (name, NOW[name][0]), c_filled(NOW))
        check("lists: noticed, %s twice in S17dac" % name, said == name + ": 2 times in S17dac", said)
        said = not_approved(filled(NOW), c_filled(NOW) + "#define DAC_GUARD_%s { { 0 } }\n" % name)
        check("lists: noticed, %s twice in dac_guard.c" % name, said == name + ": 2 times in dac_guard.c", said)


def with_sums(text, name, sums):
    new, n = re.subn(r'^%s="[^"]*"$' % name, '%s="\n%s\n"' % (name, "\n".join(sums)), text, flags=re.M)
    assert n == 1
    return new


# --- a player ----------------------------------------------------------------------
def stand_ins():
    """One set for all cases: a new program takes a Mac a second to look at."""
    os.mkdir(os.path.join(TMP, "bin"))
    for name in PROGRAMS:
        do = {"mountpoint": 'grep -qx "${2#$DAC_TOP}" "$DAC_TOP/mounted"', "mount": "exit 1", "sync": "exit 0",
              "sha256sum": '[ $# -eq 0 ] || exit 9\n"%s" -I -c "import hashlib, sys; print(hashlib.sha256('
                           'sys.stdin.buffer.read()).hexdigest() + \'  -\')"' % sys.executable}.get(name, '"%s" "$@"' % (shutil.which(name) or name))
        path = os.path.join(TMP, "bin", name)
        with open(path, "w", encoding="utf-8") as f:
            # The PATH of the script begins with these stand-ins; a real program that is a script needs the usual one.
            f.write('#!/bin/sh\nPATH="%s"\necho "%s $*" >>"$DAC_TOP/calls"\n[ ! -e "$DAC_TOP/mode.%s" ] || { . "$DAC_TOP/mode.%s"; exit; }\n%s\n'
                    % (os.environ["PATH"], name, name, name, do))
        os.chmod(path, 0o755)


class Player:
    def __init__(self, shell, sums=SUMS):
        self.shell, self.sums, self.mode = shell, sums, {}
        self.top = tempfile.mkdtemp(prefix="dac-table.", dir=TMP)
        for d in ("dev", "opt3/musicOS/data/dac", "system/usr/share/audio_dac", "contents/musicOS/dac", "var/log"):
            os.makedirs(self.path(d))
        for p in ("dev/kmsg", "calls", "mounted"):
            self.write(p, "")
        self.write("mounted", "/opt3\n/system\n")

    def path(self, name):
        return os.path.join(self.top, name)

    def write(self, name, data):
        with open(self.path(name), "wb") as f:
            f.write(data.encode() if isinstance(data, str) else data)

    def read(self, name):
        with open(self.path(name), errors="replace") as f:
            return f.read()

    def sony(self, **tables):
        for n, data in tables.items():
            self.write("system/usr/share/audio_dac/%s.tbl" % n, data)
        return self

    def own(self, **tables):
        for n, data in tables.items():
            self.write("contents/musicOS/dac/%s.tbl" % n, data)
        return self

    def there(self, **tables):
        for n, data in tables.items():
            self.write("opt3/musicOS/data/dac/%s.bin" % n, data)
        return self

    def start(self, argument="start", limit=60):
        with open(SCRIPT, encoding="utf-8") as f:
            text = f.read()
        for name, sums in self.sums.items():
            text = with_sums(text, name, sums)
        text = re.sub(r"^PATH=.*$", "PATH=%s:/usr/bin:/bin" % os.path.join(TMP, "bin"), text, flags=re.M)
        text = re.sub(r"(?<![\w}\"/])/(dev/kmsg|dev/block|opt3|system|contents|var)\b", lambda m: self.path(m.group(1)), text)
        # A shell may have these built in: a function comes first.
        first, rest = text.split("\n", 1)
        functions = "\n".join('%s() { "%s" "$@"; }' % (p, os.path.join(TMP, "missing" if self.mode.get(p) == "missing" else "bin", p)) for p in PROGRAMS)
        self.write("S17dac", first + "\n" + functions + "\n" + rest)
        for p in PROGRAMS:
            if p in self.mode:
                self.write("mode." + p, self.mode[p] + "\n")
        self.write("calls", "")
        self.write("var/log/dac.log", "")
        # Every process it starts inherits the other end: closed once all of them are gone.
        self.alive, end = os.pipe()
        began = time.time()
        p = subprocess.Popen(self.shell + [self.path("S17dac"), argument], start_new_session=True, pass_fds=(end,), env=dict(os.environ, DAC_TOP=self.top),
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        os.close(end)
        try:
            self.output = p.communicate(timeout=limit)[0].decode(errors="replace")
        except subprocess.TimeoutExpired:
            self.output = "STILL RUNNING"
        self.took, self.group, self.rc = time.time() - began, p.pid, p.returncode
        return self

    def busy(self, seconds):
        return not select.select([self.alive], [], [], seconds)[0]

    def end(self, hangs=None, limit=60):
        """Wait for the part in the background, or until the program that hangs has been called."""
        stop = time.time() + limit
        while hangs and not re.search("^%s " % hangs, self.read("calls"), re.M) and time.time() < stop:
            time.sleep(0.02)
        self.hung = self.busy(0.3 if hangs else limit)
        if self.hung:
            os.killpg(self.group, signal.SIGKILL)
        os.close(self.alive)
        self.log = self.read("var/log/dac.log").replace(self.top, "")
        return self

    def tables(self):
        """{name: data}, also what should not be there."""
        found, folder = {}, self.path("opt3/musicOS/data/dac")
        for n in os.listdir(folder) if os.path.isdir(folder) else ():
            p = os.path.join(folder, n)
            if os.path.isfile(p):
                with open(p, "rb") as f:
                    found[n] = f.read()
            else:
                found[n] = "not a file"
        return found


ALL3 = dict(ov_1291_cew=CEW, ov_1291=LOUD, tc_1291=TONE)
BOTH = {"ovt.bin": CEW, "tct.bin": TONE}


def test_player(shell):
    name = " ".join(os.path.basename(s) for s in shell)

    def case(label, player, tables, log=(), hangs=None):
        """tables: what has to be there afterwards.  log: pieces of text, each has to be in dac.log."""
        player.start().end(hangs)
        label = "%s: %s" % (name, label)
        check(label, player.tables() == tables and player.hung == bool(hangs),
              "there: %s, hangs: %s\n%s" % ({n: len(d) for n, d in player.tables().items()}, player.hung, player.log))
        check(label + ": the start goes on, nothing on the console",
              player.rc == 0 and player.output == "" and player.took < 30, (player.rc, player.took, player.output))
        for piece in log:
            check("%s: log says '%s'" % (label, piece), piece in player.log, player.log)
        # An ordinary file here, so only the last line is left in it.
        check(label + ": the kernel log says the same",
              player.read("dev/kmsg").replace(player.top, "") == re.sub("^dac: ", "musicos-dac: ", "".join(player.log.splitlines(True)[-1:])), player.read("dev/kmsg"))
        return player

    def new(sums=SUMS, **mode):
        p = Player(shell, sums)
        p.mode = mode
        return p

    # Where they come from.
    p = case("the quieter table first", new().sony(**ALL3), BOTH, ["ovt.bin installed from", "tct.bin installed from"])
    calls = [l.split(" ")[0] for l in p.read("calls").splitlines()]
    check(name + ": copy, checksum of the copy, then its name, sync last",
          [c for c in calls if c in ("cp", "sha256sum", "mv", "sync")] == ["cp", "sha256sum", "mv"] * 2 + ["sync"], calls)
    copies = [l for l in p.read("calls").splitlines() if l.startswith("cp ")]
    check(name + ": the copy is next to the target", all(re.search(r"/dac/(ovt|tct)\.bin\.new$", l) for l in copies), copies)
    check(name + ": everybody may read them", all(os.stat(p.path("opt3/musicOS/data/dac/" + n)).st_mode & 0o777 == 0o644 for n in BOTH))
    p = case("next start: they stay", p, BOTH, ["ovt.bin is there, checked", "tct.bin is there, checked"])
    check(name + ": next start: nothing is written", not re.search(r"^(cp|mv|sync|mount) ", p.read("calls"), re.M), p.read("calls"))
    case("only the louder one", new().sony(ov_1291=LOUD, tc_1291=TONE), dict(BOTH, **{"ovt.bin": LOUD}))
    case("from /contents", new().own(**ALL3), BOTH, ["contents/musicOS/dac/ov_1291_cew.tbl"])
    case("quieter from /contents before louder from p19", new().own(ov_1291_cew=CEW).sony(ov_1291=LOUD, tc_1291=TONE), BOTH)
    case("p19 before /contents", new().own(**ALL3).sony(**ALL3), BOTH, ["audio_dac/ov_1291_cew.tbl"])
    case("tables of NW-ZX300A and NW-WM1A are none", new().sony(**{n: CEW for n in ("ov_1290", "ov_1288", "ov_127x", "ov_1280", "ov_dsd_1291", "tc_1290")}),
         {}, ["no ovt.bin", "no tct.bin"])
    case("the approved one stays, even the louder", new().there(ovt=LOUD, tct=TONE).sony(**ALL3), dict(BOTH, **{"ovt.bin": LOUD}))

    # Only one volume table approved.
    case("only the quieter is approved", new(NOW).sony(**ALL3), BOTH, ["ovt.bin installed from /system/usr/share/audio_dac/ov_1291_cew.tbl"])
    case("only the quieter is approved: the louder is not used", new(NOW).sony(ov_1291=LOUD, tc_1291=TONE).own(ov_1291=LOUD), {"tct.bin": TONE},
         ["audio_dac/ov_1291.tbl not used: not an approved", "musicOS/dac/ov_1291.tbl not used: not an approved", "no ovt.bin"])
    case("only the quieter is approved: the louder goes", new(NOW).there(ovt=LOUD, tct=TONE).sony(**ALL3), BOTH, ["ovt.bin removed: not an approved"])
    # A later image: the sum of the louder one replaces the other, nothing else changes.
    p = case("before the louder is approved instead", new(NOW).sony(**ALL3), BOTH)
    p.sums = LATER
    case("the louder approved instead: it replaces the quieter", p, dict(BOTH, **{"ovt.bin": LOUD}),
         ["ovt.bin removed: not an approved", "ov_1291_cew.tbl not used: not an approved", "ovt.bin installed from /system/usr/share/audio_dac/ov_1291.tbl"])
    case("the louder approved instead: it stays", p, dict(BOTH, **{"ovt.bin": LOUD}), ["ovt.bin is there, checked"])
    case("the louder approved instead, but not there: silent", new(LATER).there(ovt=CEW, tct=TONE).sony(ov_1291_cew=CEW), {"tct.bin": TONE},
         ["ovt.bin removed: not an approved", "no ovt.bin"])

    # Nothing approved.
    none = {n: [] for n in SUMS}
    case("empty lists", new(none).sony(**ALL3), {}, ["no table is approved yet", "SHA-256 " + sha(CEW), "SHA-256 " + sha(TONE)])
    case("empty lists: what is there goes", new(none).there(ovt=CEW, tct=TONE), {}, ["ovt.bin removed: not an approved", "tct.bin removed: not an approved"])
    case("the lists are not mixed up", new({"OVT_SUMS": SUMS["TCT_SUMS"], "TCT_SUMS": SUMS["OVT_SUMS"]}).sony(**ALL3), {})

    # Wrong files.
    flipped = CEW[:-1] + bytes([CEW[-1] ^ 1])
    for label, data, why in (("one bit", flipped, "not an approved table"), ("cut", CEW[:-1], "wrong size, 84949 bytes instead of 84950"),
                             ("too long", CEW + b"\0", "wrong size, 84951"), ("empty", b"", "wrong size, 0 bytes")):
        case("wrong ovt.bin, %s: removed" % label, new().there(ovt=data, tct=TONE), {"tct.bin": TONE}, ["ovt.bin removed: " + why])
        case("wrong ovt.bin, %s: replaced" % label, new().there(ovt=data).sony(**ALL3), BOTH, ["ovt.bin removed: " + why])
        case("wrong table of Sony, %s: the next one" % label, new().sony(**dict(ALL3, ov_1291_cew=data)), dict(BOTH, **{"ovt.bin": LOUD}),
             ["ov_1291_cew.tbl not used: " + why])
    case("wrong tct.bin: removed", new().there(ovt=CEW, tct=TONE[:-1]), {"ovt.bin": CEW}, ["tct.bin removed: wrong size, 2887 bytes instead of 2888"])
    p = new().sony(**ALL3)
    os.makedirs(p.path("opt3/musicOS/data/dac/ovt.bin/x"))
    os.symlink("nowhere", p.path("opt3/musicOS/data/dac/tct.bin"))
    case("a folder and a dead link instead of the tables", p, BOTH, ["ovt.bin removed: not a file", "tct.bin removed: not a file"])
    p = new()
    os.makedirs(p.path("opt3/musicOS/data/dac"), exist_ok=True)
    os.symlink("later", p.path("opt3/musicOS/data/dac/ovt.bin"))
    case("a dead link and no table of Sony", p, {}, ["ovt.bin removed: not a file", "no ovt.bin"])
    check(name + ": a dead link and no table of Sony: the link is gone", not os.path.lexists(p.path("opt3/musicOS/data/dac/ovt.bin")))
    p = new().sony(**ALL3)
    p.write("opt3/musicOS/data/dac/ovt.bin.new", LOUD)
    case("half a copy of the last start", p, BOTH)
    p = new().there(ovt=CEW, tct=TONE)
    p.write("opt3/musicOS/data/dac/ovt.bin.new", LOUD)
    case("half a copy next to a good table", p, BOTH)

    # The checksum cannot be found out.
    why = "cannot be checked, no working sha256sum"
    strange = {"no such program": "missing", "fails": "cat >/dev/null; exit 1", "says nothing": "cat >/dev/null", "no file name": "echo " + sha(CEW),
               "right, but fails": "echo '%s  -'; exit 1" % sha(CEW), "a word": "echo 'sha256sum: applet not found'", "short": "echo '%s  -'" % sha(CEW)[:63],
               "capitals": "echo '%s  -'" % sha(CEW).upper(), "two lines": "echo '%s  -'; echo '%s  -'" % (sha(CEW), sha(CEW)),
               "only spaces": "echo '   -'", "a star": "echo '*  -'", "something in front": "echo 'x%s  -'" % sha(CEW)}
    for label, mode in strange.items():
        case("sha256sum: " + label, new(sha256sum=mode).there(ovt=CEW).sony(**ALL3), {}, ["ovt.bin removed: " + why, "ov_1291.tbl not used: " + why, "no tct.bin"])

    # Programs that fail.
    cut = 'head -c 1000 "$1" >"$2"'
    case("copying ends early, without an error", new(cp=cut).sony(**ALL3), {}, ["not used: wrong size, 1000 bytes"])
    case("no space", new(cp=cut + "; exit 1").sony(**ALL3), {}, ["not used: cannot be copied"])
    case("the new name fails", new(mv="exit 1").sony(**ALL3), {}, ["not used: cannot be put in place"])
    case("chmod fails", new(chmod="exit 1").sony(**ALL3), {}, ["not used: cannot be put in place"])
    case("wc is missing", new(wc="missing").there(ovt=CEW).sony(**ALL3), {}, ["ovt.bin removed: cannot be read"])
    case("cannot be removed: nothing is put over it", new(rm="exit 1").there(ovt=LOUD[:9]).sony(**ALL3), {"ovt.bin": LOUD[:9], "tct.bin": TONE},
         ["ovt.bin cannot be removed"])
    p = new().sony(**ALL3)
    p.write("mounted", "/system\n")
    case("no /opt3", p, {}, ["no /opt3, the player stays silent"])
    check(name + ": no /opt3: nothing is copied", "cp " not in p.read("calls"))
    p = new(mkdir="exit 1").sony(**ALL3)
    shutil.rmtree(p.path("opt3/musicOS/data/dac"))
    case("no folder", p, {}, ["no /opt3/musicOS/data/dac, the player stays silent"])
    p = new().own(**ALL3)
    p.write("mounted", "/opt3\n")
    case("p19 cannot be mounted: /contents is left", p, BOTH, ["no /system"])
    check(name + ": p19 is mounted read-only", "mount -t ext4 -o ro %s %s\n" % (p.path("dev/block") + "/mmcblk0p19", p.path("system")) in p.read("calls"), p.read("calls"))
    p = new().sony(**ALL3)
    case("p19 is there already", p, BOTH)
    check(name + ": p19 is not mounted twice", "mount " not in p.read("calls"))

    # A storage that hangs: only what was checked is there, and nobody waits.
    hang = "exec sleep 90"
    for program, left in (("mountpoint", {}), ("wc", {"ovt.bin.new": CEW}), ("sha256sum", {"ovt.bin.new": CEW}), ("cp", {}), ("mv", {"ovt.bin.new": CEW}), ("sync", BOTH)):
        case(program + " hangs", new(**{program: hang}).sony(**ALL3), left, hangs=program)
    p = new(mount=hang)
    p.write("mounted", "/opt3\n")
    case("mount hangs", p, {}, hangs="mount")
    case("sha256sum hangs on the table that is there", new(sha256sum=hang).there(ovt=CEW, tct=TONE), BOTH, hangs="sha256sum")

    for argument in ("stop", "restart"):
        p = new().there(ovt=b"x").start(argument).end()
        check("%s: %s does nothing" % (name, argument), p.rc == 0 and p.read("calls") == "" and p.log == "" and p.tables() == {"ovt.bin": b"x"})


def main():
    global TMP
    if sys.argv[1:] == ["--lists"]:
        with open(SCRIPT, encoding="utf-8") as f, open(GUARD, encoding="utf-8") as g:
            why = not_approved(f.read(), g.read())
        print("dac-table-test: lists: " + (why or "the same two tables"))
        return 1 if why else 0
    os.makedirs(os.path.join(ROOT, ".tmp"), exist_ok=True)
    TMP = tempfile.mkdtemp(prefix="dac-table-test.", dir=os.path.join(ROOT, ".tmp"))
    try:
        with open(SCRIPT, encoding="utf-8") as f:
            script = f.read()
        with open(GUARD, encoding="utf-8") as f:
            guard = f.read()
        test_lists(script, guard)
        stand_ins()
        for shell in [s.split() for s in sys.argv[1:]] or [["/bin/dash" if os.path.exists("/bin/dash") else "/bin/sh"]]:
            test_player(shell)
    finally:
        shutil.rmtree(TMP, ignore_errors=True)
    print("dac-table-test: %d passed, %d failed" % (good, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
