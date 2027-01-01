#!/usr/bin/env python3
"""Tests scripts/a55-font-check.py with small made-up fonts.

The real font is not in the repository.  Where it has been downloaded to
.tools/sarasa/, it has to pass too; Source Han Sans, if it is in .tools/, has to
fail, because it lacks 14 Polish letters.

Exit code 0: everything passed.
"""
import hashlib
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "a55-font-check.py")
TOOLS = os.path.join(os.path.dirname(HERE), ".tools")
spec = importlib.util.spec_from_file_location("a55_font_check", TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)
ALL = sorted({ord(c) for _, chars in tool.GROUPS for c in chars})
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    good, bad = good + bool(ok), bad + (not ok)
    print("%-5s %s%s" % ("ok" if ok else "FAIL", label, "" if ok else "\n" + str(more)))


def font(chars, empty=(), kind=12, long_loca=True, magic=b"\0\1\0\0", outlines=True):
    """Glyph i + 1 is chars[i]; a drawn glyph takes 4 bytes, an empty one none."""
    offsets = [0, 0]
    for c in chars:
        offsets.append(offsets[-1] + (0 if c in empty else 4))
    if kind == 12:
        groups = b"".join(struct.pack(">LLL", c, c, i + 1) for i, c in enumerate(chars))
        sub = struct.pack(">HHLLL", 12, 0, 16 + len(groups), 0, len(chars)) + groups
    else:  # half of the characters through the table of glyphs, half without
        segs, glyphs = [], []
        for i, c in enumerate(chars):
            segs.append((c, i + 1, i % 2))
        segs.append((0xFFFF, 0, 0))
        n = len(segs)
        ranges = []
        for k, (c, g, table) in enumerate(segs):
            if table:
                ranges.append(2 * (n - k) + 2 * len(glyphs))
                glyphs.append(g)
            else:
                ranges.append(0)
        sub = struct.pack(">HHHHHHH", 4, 0, 0, 2 * n, 0, 0, 0)
        sub += struct.pack(f">{n}H", *[s[0] for s in segs]) + b"\0\0" + struct.pack(f">{n}H", *[s[0] for s in segs])
        sub += struct.pack(f">{n}H", *[0 if t else (g - c) & 0xFFFF for c, g, t in segs])
        sub += struct.pack(f">{n}H", *ranges) + struct.pack(f">{len(glyphs)}H", *glyphs)
    tables = {b"cmap": struct.pack(">HHHHL", 0, 1, 3, 10 if kind == 12 else 1, 12) + sub}
    if outlines:
        tables[b"head"] = bytes(50) + struct.pack(">hh", int(long_loca), 0)
        tables[b"loca"] = struct.pack(f">{len(offsets)}L", *offsets) if long_loca else \
            struct.pack(f">{len(offsets)}H", *[o // 2 for o in offsets])
        tables[b"glyf"] = bytes(offsets[-1])
    out, body, at = magic + struct.pack(">HHHH", len(tables), 0, 0, 0), b"", 12 + 16 * len(tables)
    for tag, data in tables.items():
        out += struct.pack(">4sLLL", tag, 0, at + len(body), len(data))
        body += data
    return out + body


def missing(data):
    try:
        return [w.split(":")[0] for w in tool.check(data, any_file=True)]
    except (ValueError, struct.error) as e:
        return ["cannot read it: %s" % e]


check("GB 2312 has 6763 characters", len(tool.gb2312()) == 6763)
check("18 different Polish letters", len(set(tool.POLISH)) == 18 and not tool.POLISH.isascii())
for name, options in (("format 12", {}), ("format 4", {"kind": 4}), ("short loca", {"kind": 4, "long_loca": False, }),
                      ("no outlines table", {"magic": b"OTTO", "outlines": False})):
    if name == "short loca":  # only 64 KiB of characters fit: ASCII and Polish
        few = sorted(map(ord, tool.POLISH)) + list(range(0x21, 0x7F))
        r = missing(font(few, **options))
        check(name, "Polish letters" not in r and "ASCII" not in r and "GB 2312" in r, r)
        r = missing(font(few, empty=(ord("ż"),), **options))
        check(name + ", empty ż", "Polish letters" in r and "ASCII" not in r, r)
        continue
    r = missing(font(ALL, **options))
    check("complete, " + name, r == [], r)
    for c in tool.POLISH + "„”A若住啊":
        r = missing(font([x for x in ALL if x != ord(c)], **options))
        check("without %s, %s" % (c, name), r, r)
for c in "Żł„":
    check("empty %s" % c, missing(font(ALL, empty=(ord(c),))))
complete = font(ALL)
r = tool.check(complete)
check("complete, but another file", len(r) == 1 and "another file" in r[0] and hashlib.sha256(complete).hexdigest() in r[0], r)

with tempfile.TemporaryDirectory() as d:
    def run(name, data, *options):
        path = os.path.join(d, name)
        if data is not None:
            open(path, "wb").write(data)
        return subprocess.run([sys.executable, "-I", TOOL, path, *options], capture_output=True, text=True)
    for name, data, options, code in (
            ("good", complete, ["--any-file"], 0), ("another", complete, [], 1),
            ("no-l", font([x for x in ALL if x != ord("ł")]), ["--any-file"], 1),
            ("cut", complete[:-1], ["--any-file"], 2), ("text", b"hello, this is no font", ["--any-file"], 2),
            ("empty", b"", [], 2), ("none", None, [], 2)):
        r = run(name, data, *options)
        check("exit code %d, %s" % (code, name), r.returncode == code and "Traceback" not in r.stderr
              and ("OK" in r.stdout) == (code == 0), r)

for path, want in (("sarasa/SarasaUiSC-Regular.ttf", 0), ("SourceHanSansCN-Regular.otf", 14)):
    path = os.path.join(TOOLS, path)
    if not os.path.exists(path):
        print("left out: no", path)
        continue
    r = tool.check(open(path, "rb").read(), any_file=bool(want))
    check("real file " + os.path.basename(path), r == [] if not want else len(r) == 1 and "14 of 18" in r[0], r)
print("a55-font-check-test: %d of %d passed" % (good, good + bad))
sys.exit(bad > 0)
