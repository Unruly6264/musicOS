#!/usr/bin/env python3
"""Writes player/shared/pl_text_table.h: which letter and accent make one letter
(Latin, Greek, Cyrillic and kana), the order of accents, and where a
Latin letter stands in a sorted list.  Run by hand after a change here; the
header is committed.  `--check` compares and writes nothing."""
import pathlib
import sys
import unicodedata as u

OUT = pathlib.Path(__file__).resolve().parent.parent / "player/shared/pl_text_table.h"
POLISH = {"a": "ą", "c": "ć", "e": "ę", "l": "ł", "n": "ń", "o": "ó", "s": "ś", "z": "źż"}
# Letters Unicode does not take apart.
PLAIN = {"ø": "o", "đ": "d", "ð": "d", "ħ": "h", "ı": "i", "ĸ": "k", "ŀ": "l", "ŉ": "n",
         "ŋ": "n", "ŧ": "t", "ſ": "s", "ƀ": "b", "ƒ": "f", "ƶ": "z", "ǥ": "g", "ȷ": "j"}
TWO = {"æ": "ae", "œ": "oe", "ß": "ss", "þ": "th", "ĳ": "ij", "ǆ": "dz", "ǉ": "lj", "ǌ": "nj", "ǳ": "dz"}


def is_mark(cp):
    return 0x300 <= cp <= 0x36F or cp in (0x3099, 0x309A)


def pairs():
    out = []
    for cp in range(0xA0, 0x10000):
        d = u.decomposition(chr(cp))
        if not d or "<" in d:
            continue
        p = [int(x, 16) for x in d.split()]
        if len(p) == 2 and is_mark(p[1]) and u.normalize("NFC", chr(p[0]) + chr(p[1])) == chr(cp):
            out.append((p[0], p[1], cp))
    return sorted(out)


def codes():
    """a=0x61, ą=0x62, b=0x63 ...: one byte each, below every lead byte of UTF-8."""
    code, n = {}, 0x61
    for c in "abcdefghijklmnopqrstuvwxyz":
        for x in c + POLISH.get(c, ""):
            code[x] = n
            n += 1
    return code


def place(cp, code):
    c = chr(cp).lower()[:1]
    if c in code:
        return code[c]
    if c in PLAIN:
        return code[PLAIN[c]]
    if c in TWO:
        return 0xF0 + list(TWO).index(c)
    base = u.normalize("NFD", c)[0]
    if base in PLAIN:
        return code[PLAIN[base]]
    if base in TWO:
        return 0xF0 + list(TWO).index(base)
    return code.get(base, 0) if base.isascii() and base.isalpha() else 0


def rows(values, per):
    values = list(values)
    return "".join("    " + " ".join(values[i:i + per]) + "\n" for i in range(0, len(values), per))


def text():
    code = codes()
    s = "/* pl_text_table.h - written by scripts/gen-pl-text.py, do not edit. */\n"
    s += "/* { letter, accent, the two as one }, in order. */\n"
    s += "static const unsigned short k_pairs[][3] = {\n"
    s += rows((f"{{0x{a:x},0x{b:x},0x{c:x}}}," for a, b, c in pairs()), 4) + "};\n"
    s += "/* Canonical class of the accents from U+0300. */\n"
    s += "static const unsigned char k_class[0x70] = {\n"
    s += rows((f"{u.combining(chr(c))}," for c in range(0x300, 0x370)), 16) + "};\n"
    s += "/* Place of a-z in a list, with room for the nine Polish letters. */\n"
    s += "static const unsigned char k_ascii[26] = {\n"
    s += rows((f"0x{code[c]:x}," for c in "abcdefghijklmnopqrstuvwxyz"), 13) + "};\n"
    s += "/* The same for U+00C0-U+024F and U+1E00-U+1EFF; 0: not a Latin letter,\n"
    s += " * 0xf0 and up: k_two. */\n"
    for name, lo, hi in (("k_latin", 0xC0, 0x250), ("k_latin_more", 0x1E00, 0x1F00)):
        s += f"static const unsigned char {name}[0x{hi - lo:x}] = {{\n"
        s += rows((f"0x{place(c, code):x}," for c in range(lo, hi)), 16) + "};\n"
    s += "static const unsigned char k_two[][2] = {\n"
    s += rows((f"{{0x{code[v[0]]:x},0x{code[v[1]]:x}}}," for v in TWO.values()), 8) + "};\n"
    return s


if __name__ == "__main__":
    if "--check" in sys.argv:
        if OUT.read_text() != text():
            sys.exit(f"{OUT.name} is not what gen-pl-text.py writes")
    else:
        OUT.write_text(text())
