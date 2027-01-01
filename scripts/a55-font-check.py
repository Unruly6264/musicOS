#!/usr/bin/env python3
"""a55-font-check.py - is this file the font NW-A55 needs as font.otf?

    python3 -I scripts/a55-font-check.py FONT [--any-file]

The font is not in this repository.  The user copies it over USB to
/contents/musicOS/player/font.otf, and a wrong one shows only on the screen of
the player: Polish titles with holes.  So the file is checked before that:

  - it is the exact file chosen for NW-A55 (Sarasa UI SC Regular 1.0.44,
    unhinted, SIL OFL 1.1).  --any-file leaves this out, for trying others;
  - it has the 18 Polish letters, the Polish quotation marks, ASCII and every
    Chinese character of GB 2312, each with something drawn in it.

Only the standard library, and nothing from the file is executed.  Exit code:
0 good, 1 wrong font, 2 not a readable font.
"""
import argparse
import hashlib
import struct
import sys

SHA256 = "37723401680fb74edd1140bcff898d243ab2f7c4ad8f79af7f84f5907a97e4df"
POLISH = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ"


def gb2312():
    """The 6763 Chinese characters of GB 2312 (rows 16 to 87)."""
    out = []
    for row in range(0xB0, 0xF8):
        for cell in range(0xA1, 0xFF):
            try:
                out.append(bytes((row, cell)).decode("gb2312"))
            except UnicodeDecodeError:
                pass  # five empty cells at the end of row 55
    return "".join(out)


GROUPS = (
    ("Polish letters", POLISH),
    ("Polish quotation marks and dashes", "„”–—…"),
    ("ASCII", "".join(map(chr, range(0x21, 0x7F)))),
    ("若 and 住", "若住"),
    ("GB 2312", gb2312()),
)


class Font:
    def __init__(self, data):
        self.data = data
        if data[:4] not in (b"\0\1\0\0", b"OTTO", b"true"):
            raise ValueError("not a TrueType or OpenType file")
        self.tables = {}
        for i in range(struct.unpack_from(">H", data, 4)[0]):
            tag, _, off, length = struct.unpack_from(">4sLLL", data, 12 + 16 * i)
            if off + length > len(data):
                raise ValueError(f"table {tag.decode('latin-1')} is cut off")
            self.tables[tag] = (off, length)
        self.cmap = self._cmap()

    def _table(self, tag):
        if tag not in self.tables:
            raise ValueError(f"no {tag.decode()} table")
        return self.tables[tag][0]

    def _cmap(self):
        base = self._table(b"cmap")
        found = {}
        for i in range(struct.unpack_from(">H", self.data, base + 2)[0]):
            platform, encoding, off = struct.unpack_from(">HHL", self.data, base + 4 + 8 * i)
            if (platform, encoding) in ((3, 1), (3, 10), (0, 3), (0, 4), (0, 6)):
                kind = struct.unpack_from(">H", self.data, base + off)[0]
                if kind in (4, 12):
                    found[kind] = base + off
        if 12 in found:
            return self._format12(found[12])
        if 4 in found:
            return self._format4(found[4])
        raise ValueError("no Unicode character map")

    def _format12(self, at):
        out = {}
        for i in range(struct.unpack_from(">L", self.data, at + 12)[0]):
            first, last, glyph = struct.unpack_from(">LLL", self.data, at + 16 + 12 * i)
            if last > 0x10FFFF or first > last:
                raise ValueError("bad character map")
            for c in range(first, last + 1):
                out[c] = glyph + c - first
        return out

    def _format4(self, at):
        out = {}
        n = struct.unpack_from(">H", self.data, at + 6)[0] // 2
        part = lambda k, sign="H": struct.unpack_from(f">{n}{sign}", self.data, k)
        ends, starts = part(at + 14), part(at + 16 + 2 * n)
        deltas, ranges = part(at + 16 + 4 * n, "h"), part(at + 16 + 6 * n)
        for i in range(n):
            for c in range(starts[i], ends[i] + 1):
                glyph = c
                if ranges[i]:
                    where = at + 16 + 6 * n + 2 * i + ranges[i] + 2 * (c - starts[i])
                    glyph = struct.unpack_from(">H", self.data, where)[0]
                    if not glyph:
                        continue
                glyph = (glyph + deltas[i]) & 0xFFFF
                if glyph and c != 0xFFFF:
                    out[c] = glyph
        return out

    def drawn(self, char):
        """The character has a glyph, and the glyph is not empty."""
        glyph = self.cmap.get(ord(char), 0)
        if not glyph:
            return False
        if b"loca" not in self.tables:
            return True  # CFF outlines: only the map is checked
        loca = self._table(b"loca")
        if struct.unpack_from(">h", self.data, self._table(b"head") + 50)[0]:
            start, end = struct.unpack_from(">LL", self.data, loca + 4 * glyph)
        else:
            start, end = struct.unpack_from(">HH", self.data, loca + 2 * glyph)
        return end > start


def check(data, any_file=False):
    """The list of what is wrong, empty for a good font."""
    wrong = []
    digest = hashlib.sha256(data).hexdigest()
    if not any_file and digest != SHA256:
        wrong.append(f"another file: SHA-256 {digest}, expected {SHA256}")
    font = Font(data)
    for name, chars in GROUPS:
        missing = [c for c in chars if not font.drawn(c)]
        if missing:
            more = " ..." if len(missing) > 20 else ""
            wrong.append(f"{name}: {len(missing)} of {len(chars)} missing: "
                         + " ".join(missing[:20]) + more)
    return wrong


def main():
    ap = argparse.ArgumentParser(description="check font.otf for NW-A55")
    ap.add_argument("font")
    ap.add_argument("--any-file", action="store_true", help="do not ask for the exact file")
    args = ap.parse_args()
    try:
        with open(args.font, "rb") as f:
            wrong = check(f.read(), args.any_file)
    except (OSError, ValueError, struct.error) as e:
        print(f"a55-font-check: cannot read {args.font}: {e}", file=sys.stderr)
        return 2
    for w in wrong:
        print(f"a55-font-check: {w}", file=sys.stderr)
    if wrong:
        return 1
    print("a55-font-check: OK" + (" (characters only)" if args.any_file else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
