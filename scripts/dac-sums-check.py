#!/usr/bin/env python3
"""No checksum of the made-up test tables in a program for NW-A55.

  scripts/dac-sums-check.py PROGRAM TEST_PROGRAM

dac_guard.c only lets through volume tables whose SHA-256 it knows.  Its tests
have sums of their own (player/tests/dac_guard_test_config.h); in a player they
would let a table through that is not Sony's.  Looks for every one of them as
bytes and as text, also for a part of it.

TEST_PROGRAM is dac_guard.c built with -DDAC_GUARD_TEST for the same processor.
The same search has to find every sum there, otherwise it proves nothing.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONFIG = os.path.join(ROOT, "player/tests/dac_guard_test_config.h")
PART = 8  # bytes: a compiler may cut a constant into pieces, not into smaller ones


def test_sums():
    with open(CONFIG, encoding="utf-8") as f:
        text = f.read()
    found = [bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", body))
             for body in re.findall(r"#define TEST_\w+_SUM \{(.*?)\}", text, re.S)]
    if len(found) != 2 or any(len(s) != 32 for s in found):
        sys.exit("dac-sums-check: cannot read the test sums in " + CONFIG)
    return found


def contains(data, lower, total):
    parts = [total[i:i + PART] for i in range(0, len(total), PART)]
    return any(p in data or p.hex().encode() in lower for p in parts)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    bad = 0
    for path, wanted in ((sys.argv[2], True), (sys.argv[1], False)):
        with open(path, "rb") as f:
            data = f.read()
        lower = data.lower()
        for total in test_sums():
            if contains(data, lower, total) != wanted:
                bad = 1
                print("FAIL dac-sums-check: %s %s test sum %s..." % (
                    path, "does not contain" if wanted else "CONTAINS", total.hex()[:16]))
    if not bad:
        print("ok dac-sums-check: no test sum in %s, all of them in %s" % (sys.argv[1], sys.argv[2]))
    return bad


if __name__ == "__main__":
    sys.exit(main())
