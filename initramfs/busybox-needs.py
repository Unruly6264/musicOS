#!/usr/bin/env python3
"""Which busybox commands the NW-A55 start files use, and whether one has them.

  busybox-needs.py list SCRIPT...            every command with its options
  busybox-needs.py check BUSYBOX SCRIPT...   exit 1 and a reason if one is missing
  busybox-needs.py names BUSYBOX             the commands compiled into BUSYBOX

BUSYBOX is a program for the player, so it is read, not run.  That shows which
commands it has, not which options they know or what its shell has built in.
"""
import re
import sys

# Used if present: init tries it once and falls back to whole seconds.
OPTIONAL = {"usleep"}
# Only the log needs these.  Without them it is missing or shorter, that is all.
FOR_THE_LOG = "bootlog.sh"
# Part of the shell itself, never looked up in PATH.
BUILTIN = {"[", "[[", "echo", "false", "kill", "printf", "pwd", "test", "true"}


def lines(path):
    """(number, text) without comments, continued lines joined."""
    text = open(path, encoding="utf-8").read()
    start, joined = 0, ""
    for n, line in enumerate(text.split("\n"), 1):
        start = start or n
        if n > 1 and not joined and line.lstrip().startswith("#"):
            start = 0
            continue
        joined += re.sub(r"\s#\s.*", "", line)
        if joined.endswith("\\"):
            joined = joined[:-1]
            continue
        yield start, joined
        start, joined = 0, ""


def uses(scripts):
    """{command: {call as written: {script, ...}}}"""
    found = {}
    # Up to the end of the simple command; quoted text may hold | ; and ).
    call = re.compile(r"""(?:\$BB|\$\{BB\}|^\#!/sbin/busybox)\s+([a-z_]\w*)((?:'[^']*'|"[^"]*"|[^|;&<>()'"])*)""")
    for path in scripts:
        for _, line in lines(path):
            for m in call.finditer(line):
                args = re.sub(r"\s2$", "", m.group(2))  # the 2 of 2>/dev/null
                text = " ".join((m.group(1) + " " + args).split())
                found.setdefault(m.group(1), {}).setdefault(text, set()).add(path.rsplit("/", 1)[-1])
    return found


def optional(name, calls):
    return name in OPTIONAL or set().union(*calls.values()) == {FOR_THE_LOG}


def names(path):
    """The table of commands: strings one after the other, in strict order.

    The very first one, "[", is lost if the byte before the table is not 0.
    """
    word = re.compile(rb"[a-z0-9_.\[+-]{1,24}\Z")
    best, run = [], []
    for s in open(path, "rb").read().split(b"\0"):
        if not word.match(s):
            run = []
            continue
        run = run + [s] if run and run[-1] < s else [s]
        if len(run) > len(best):
            best = run
    if len(best) < 20:
        sys.exit(f"cannot find the list of commands in {path}")
    return {s.decode() for s in best}


def check(busybox, scripts):
    have, need, bad = names(busybox), uses(scripts), 0
    if not need:
        sys.exit("no busybox commands found in the start files")
    for name in sorted(set(need) - have):
        where = ", ".join(sorted(set().union(*need[name].values())))
        if optional(name, need[name]):
            print(f"busybox has no {name}, {where} can do without")
        else:
            print(f"busybox has no {name}, used by {where}", file=sys.stderr)
            bad = 1
    # Without $BB a command depends on links in PATH that may not be there.
    bare = re.compile(r"(?:^|[;&|({!]|\b(?:then|do|else|if|while|exec)\b|\blimit \S+)\s*([a-z_]\w*)(?=\s|$|[;)])")
    for path in scripts:
        own = set(re.findall(r"^\s*(\w+)\(\)", open(path, encoding="utf-8").read(), re.M))
        for n, line in lines(path):
            for m in bare.finditer(line):
                if m.group(1) in have - BUILTIN - own:
                    print(f"{path}:{n}: {m.group(1)} without $BB", file=sys.stderr)
                    bad = 1
    return bad


def main():
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == "list":
        for name, calls in sorted(uses(a[1:]).items()):
            print(name + (" (optional)" if optional(name, calls) else ""))
            for text, where in sorted(calls.items()):
                print(f"    {text}    # {', '.join(sorted(where))}")
    elif len(a) == 2 and a[0] == "names":
        print("\n".join(sorted(names(a[1]))))
    elif len(a) >= 3 and a[0] == "check":
        return check(a[1], a[2:])
    else:
        sys.exit(__doc__)
    return 0


if __name__ == "__main__":
    sys.exit(main())
