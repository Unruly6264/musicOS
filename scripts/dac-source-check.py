#!/usr/bin/env python3
"""Nothing in the player of NW-A55 reaches the codec past dac_guard.c.

  make -C player dac-source-check DEVICE=a55

Runs the C preprocessor over every source file the Makefile puts into musicosd
of NW-A55, with the flags of that device, and looks through what is left: what
an #if removed does not count, what a macro or a header brings in does.  The
headers of the system are left out, so no ALSA library is needed.

RULES says who may do what.  An exception nobody uses is an error as well: then
the search is broken or the list is out of date.  The same search over the
player of NW-ZX300A, which has no guard, has to find somebody who breaks the rule.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAKE = os.environ.get("MAKE") or ("gmake" if shutil.which("gmake") else "make")
GUARD, OUT, OUT_GUARD, JACK = ("daemon/audio/" + n for n in ("dac_guard.c", "out_alsa.c", "out_alsa_guard.h", "jack.c"))

# (what, regular expression, where it is looked for, files that may have it)
CODE, TEXT, BOTH = "code", "text", "both"
RULES = [
    ("changes a control of the codec", r"\bsnd_ctl_elem_(?:write|tlv_write|tlv_command|lock|unlock|add\w*|remove)\b|\bSNDRV_CTL_\w+", BOTH, (GUARD,)),
    ("opens the controls of the codec", r"\bsnd_ctl_open\w*", BOTH, (GUARD, JACK)),
    ("opens a sound device", r"\bsnd_pcm_open\w*|\bSNDRV_PCM_\w+", BOTH, (OUT,)),
    ("uses the ALSA mixer", r"\bsnd_(?:mixer|hctl|sctl)_\w+", BOTH, ()),
    ("uses ALSA", r"\bsnd_\w+", BOTH, (GUARD, OUT, OUT_GUARD, JACK)),
    ("names the tables of the codec in /proc", r"icx_audio|cxd3778gf_data|/proc/asound", TEXT, (GUARD,)),
    ("names a device node of ALSA", r"/dev/snd", TEXT, ()),
    ("runs a sound program", r"\b(?:amixer|alsamixer|alsactl|aplay|arecord|speaker-test|tinymix|tinyplay)\b", TEXT, ()),
    # Only as a name: whoever opens it is caught above.
    ("names the codec", r"\b(?:plug)?hw:(?!0,0$)", TEXT, (GUARD, JACK)),
    # Whoever sets the clock looks like sleep (dac_clock.h) and stops the music.
    ("sets the clock", r"^(?:clock_settime|settimeofday|adjtimex|clock_adjtime|stime)$|(?:^|/)(?:ntpd|hwclock)$", BOTH, ("daemon/rpc/rpc_region.c",)),
    ("names the output of the codec", r"^(?:plug)?hw:0,0$", TEXT, (OUT, "daemon/audio/audio.c", "daemon/core/route.c")),
]
# NW-ZX300A does this only in jack.c or, through the mixer, not at all; that these
# two are searched for properly shows in dac_guard.c itself.
# The main loop has to look whether the device slept: an exception nobody uses is
# an error, so this one says that it does.
RULES.append(("looks for sleep", r"^dac_guard_poll$", CODE, (GUARD, GUARD[:-1] + "h", "daemon/core/daemon_poll.c")))
NOT_IN_CONTROL = RULES[:2] + [r for r in RULES if r[0] in ("sets the clock", "looks for sleep")]
TOKEN = re.compile(r'(?P<mark>^# \d+ "[^"\n]*".*$)'
                   r'|(?P<text>"(?:\\.|[^"\\\n])*")'
                   r"|(?P<char>'(?:\\.|[^'\\\n])*')"
                   r"|(?P<code>\w+)|(?P<line>\n)|(?P<other>\S)", re.M)


def sources(device):
    """What the Makefile compiles for that device: its -D flags and its files."""
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    p = subprocess.run([MAKE, "-s", "--no-print-directory", "-C", os.path.join(ROOT, "player"),
                        "print-daemon-src", "DEVICE=" + device],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    words = p.stdout.split()
    files = [w for w in words if w.endswith(".c")]
    flags = [w for w in words if w.startswith("-D")]
    if p.returncode or len(files) < 80 or "-DMUSICOS_DEVICE" not in flags:
        sys.exit("dac-source-check: no list of sources for %s from make\n%s" % (device, p.stderr[-2000:]))
    return flags, files


def copy_without_system_headers(target):
    """player/ with every #include <...> as an empty line, so the numbers stay."""
    for top in ("daemon", "shared", "platform", "sdk"):
        for folder, _, names in os.walk(os.path.join(ROOT, "player", top)):
            for name in names:
                if name.endswith((".c", ".h")):
                    path = os.path.join(folder, name)
                    with open(path, encoding="utf-8") as f:
                        text = f.read()
                    to = os.path.join(target, os.path.relpath(path, os.path.join(ROOT, "player")))
                    os.makedirs(os.path.dirname(to), exist_ok=True)
                    with open(to, "w", encoding="utf-8") as f:
                        f.write(re.sub(r"^[ \t]*#[ \t]*include[ \t]*<.*$", "", text, flags=re.M))


def words_of(tree, flags, name):
    """[(file, line, is it a string, word)]; strings next to each other are one."""
    p = subprocess.run(["cc", "-E", "-nostdinc", "-w", "-U__APPLE__", "-D__linux__=1"] + flags +
                       ["-I.", "-Iplatform/include", name], cwd=tree,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if p.returncode:
        sys.exit("dac-source-check: cannot preprocess %s\n%s" % (name, p.stderr[-2000:]))
    found, path, line, joined = [], name, 1, False
    for m in TOKEN.finditer(p.stdout):
        kind, word = m.lastgroup, m.group()
        if kind == "mark":
            _, number, rest = word.split(" ", 2)
            path, line = os.path.normpath(rest.split('"')[1]), int(number) - 1
        elif kind == "line":
            line += 1
        elif kind == "text":
            if joined:
                found[-1] = found[-1][:3] + (found[-1][3] + word[1:-1],)
            else:
                found.append((path, line, True, word[1:-1]))
            joined = True
        else:
            joined = False
            if kind == "code":
                found.append((path, line, False, word))
    if len(found) < 5:
        sys.exit("dac-source-check: nothing left of %s" % name)
    return found


def search(tree, device):
    """{rule number: {file: {(line, word)}}}"""
    flags, files = sources(device)
    hits = [{} for _ in RULES]
    for name in files:
        for path, line, is_text, word in words_of(tree, flags, name):
            for hit, (_, pattern, where, _) in zip(hits, RULES):
                if where in (BOTH, TEXT if is_text else CODE) and re.search(pattern, word):
                    hit.setdefault(path, set()).add((line, word))
    return len(files), hits


def main():
    bad = 0
    with tempfile.TemporaryDirectory(prefix="dac-source.") as tree:
        copy_without_system_headers(tree)
        count, hits = search(tree, "a55")
        for hit, (what, _, _, allowed) in zip(hits, RULES):
            for path in sorted(set(hit) - set(allowed)):
                for line, word in sorted(hit[path]):
                    bad += 1
                    print("FAIL dac-source-check: %s:%d %s: %s" % (path, line, what, word[:80]))
            for path in sorted(set(allowed) - set(hit)):
                bad += 1
                print("FAIL dac-source-check: %s no longer %s; is the search broken?" % (path, what))
        _, control = search(tree, "zx300a")
        for hit, rule in zip(control, RULES):
            if rule not in NOT_IN_CONTROL and not set(hit) - set(rule[3]):
                bad += 1
                print("FAIL dac-source-check: nobody in NW-ZX300A %s; is the search broken?" % rule[0])
    print("dac-source-check: %d files of NW-A55, %d rules, %d failed" % (count, len(RULES), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
