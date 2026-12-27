#!/usr/bin/env python3
"""guard-private-files.py - keep device dumps and vendor files out of Git.

.gitignore only stops accidental `git add`; `git add -f`, a renamed dump or a
file committed before the rule existed all get past it.  This check looks at
the blobs themselves and is used in three places:

    --staged           pre-commit: everything staged for the next commit
    --pre-push         pre-push: every commit no remote has yet (hook stdin)
    --tree REV         CI: every file in REV (default HEAD)

A file that was added in one commit and deleted in the next is still published
by a push, so --pre-push walks each commit instead of the final tree.

It cannot recognise vendor data pasted as text (hex, base64, a C array).

Exit status: 0 clean, 1 blocked, 2 the check itself could not run.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys

MAX_TEXT = 1024 * 1024          # largest tracked source file is ~550 KB
MAX_IMAGE = 512 * 1024

DENY_DIRS = {"backup", "private", "firmware"}
DENY_EXT = {
    # partition images, firmware, kernel modules, audio tables
    "img", "bin", "dump", "raw", "upg", "ext4", "squashfs", "dtb", "ko", "tbl",
    # build output and shared libraries
    "so", "a", "o",
    # archives: their content cannot be checked here
    "gz", "tgz", "xz", "bz2", "zst", "lz4", "zip", "7z", "tar", "cpio",
    # databases, fonts and media copied from a player
    "db", "sqlite", "ttf", "otf", "ttc",
    "mp3", "flac", "wav", "m4a", "aac", "ogg", "opus", "dsf", "dff", "ape",
    # secrets
    "env", "pem", "key", "p12", "keystore",
}
# Sony volume/tone tables, also without an extension: ov_1291, tc_1291_cew.
DENY_NAME = re.compile(r"^(?:(?:ov|tc)_\d+|ovt(?:\.|$)|\.env(?:\.|$)|id_(?:rsa|ed25519)$)",
                       re.I)

# Magic numbers at a fixed offset.
MAGIC = (
    (0, b"ANDROID!", "Android boot image"),
    (512, b"ANDROID!", "Android boot image behind a MediaTek header"),
    (0, b"\x88\x16\x88\x58", "MediaTek partition header"),
    (0, b"MMM\x01", "MediaTek preloader/download agent"),
    (0, b"EMMC_BOOT", "eMMC boot area"),
    (0, b"\x7fELF", "compiled ELF binary"),
    (0, b"hsqs", "squashfs image"),
    (0, b"070701", "cpio archive"),
    (0, b"SQLite format 3\0", "SQLite database"),
    (0x438, b"\x53\xef", "ext2/3/4 image"),
)
# Only searched in binary data: scripts legitimately mention these strings.
MAGIC_ANYWHERE = (
    (b"ANDROID!", "contains an Android boot image"),
    (b"\x88\x16\x88\x58", "contains a MediaTek partition header"),
)
IMAGES = {
    "png": (b"\x89PNG\r\n\x1a\n",),
    "jpg": (b"\xff\xd8\xff",),
    "jpeg": (b"\xff\xd8\xff",),
    "gif": (b"GIF87a", b"GIF89a"),
    "webp": (b"RIFF",),
    "ico": (b"\0\0\1\0",),
}
SECRET = re.compile(rb"-----BEGIN [A-Z ]*PRIVATE KEY-----"
                    rb"|\bgh[pousr]_[A-Za-z0-9]{36}"
                    rb"|\bgithub_pat_[A-Za-z0-9_]{40}")


def git(*args: str, stdin: bytes | None = None) -> bytes:
    r = subprocess.run(["git", *args], input=stdin, capture_output=True, check=False)
    if r.returncode != 0:
        raise RuntimeError(f"git {' '.join(args[:3])}: "
                           f"{r.stderr.decode(errors='replace').strip()}")
    return r.stdout


def check_name(path: str) -> str | None:
    parts = path.lower().split("/")
    for d in parts[:-1]:
        if d in DENY_DIRS:
            return f"directory '{d}/' is private"
    base = parts[-1]
    if DENY_NAME.match(base):
        return "name of a Sony audio table or a secret"
    ext = base.rsplit(".", 1)[-1] if "." in base else ""
    if ext in DENY_EXT:
        return f"forbidden extension .{ext}"
    return None


def check_content(path: str, data: bytes) -> str | None:
    for off, magic, what in MAGIC:
        if data[off:off + len(magic)] == magic:
            return what
    if SECRET.search(data):
        return "contains a private key or an access token"
    if b"\0" not in data:
        if len(data) > MAX_TEXT:
            return f"text file of {len(data)} bytes (limit {MAX_TEXT})"
        return None
    for magic, what in MAGIC_ANYWHERE:
        if magic in data:
            return what
    ext = path.lower().rsplit(".", 1)[-1]
    if data.startswith(IMAGES.get(ext, ())):
        if len(data) > MAX_IMAGE:
            return f"image of {len(data)} bytes (limit {MAX_IMAGE})"
        return None
    return f"unknown binary file ({len(data)} bytes)"


def raw_entries(out: bytes) -> list[tuple[str, str]]:
    """Parse `git diff --raw -z --no-renames` into (blob, path)."""
    found = []
    fields = out.split(b"\0")
    i = 0
    while i + 1 < len(fields):
        meta = fields[i].decode().lstrip(":").split()
        path = fields[i + 1].decode("utf-8", "surrogateescape")
        i += 2
        mode, blob, status = meta[1], meta[3], meta[4]
        if status != "D" and mode != "160000":     # 160000: submodule, no data
            found.append((blob, path))
    return found


def staged() -> list[tuple[str, str]]:
    return raw_entries(git("diff", "--cached", "--raw", "-z", "--no-abbrev",
                           "--no-renames", "--no-ext-diff", "--ignore-submodules=none"))


def tree(rev: str) -> list[tuple[str, str]]:
    found = []
    for rec in git("ls-tree", "-r", "-z", "--full-tree", rev).split(b"\0"):
        if rec:
            meta, path = rec.split(b"\t", 1)
            _mode, kind, blob = meta.decode().split()
            if kind == "blob":
                found.append((blob, path.decode("utf-8", "surrogateescape")))
    return found


def pre_push(lines: list[str]) -> list[tuple[str, str]]:
    found = []
    seen = set()
    for line in lines:
        if not line.strip():
            continue
        local_ref, local_sha, _remote_ref, _remote_sha = line.split()
        if not local_sha.strip("0"):
            continue                                # deleting a remote ref
        kind = git("cat-file", "-t", local_sha + "^{}").decode().strip()
        if kind != "commit":
            raise RuntimeError(f"{local_ref} points to a {kind}, not a commit")
        for commit in git("rev-list", local_sha, "--not", "--remotes").decode().split():
            if commit in seen:
                continue
            seen.add(commit)
            found += raw_entries(git("diff-tree", "-r", "-m", "--root", "--raw", "-z",
                                     "--no-abbrev", "--no-renames", "--no-commit-id",
                                     commit))
    print(f"guard: {len(seen)} unpublished commit(s)", file=sys.stderr)
    return found


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--staged", action="store_true")
    mode.add_argument("--pre-push", action="store_true")
    mode.add_argument("--tree", nargs="?", const="HEAD", metavar="REV")
    args = ap.parse_args()

    if args.staged:
        entries = staged()
    elif args.pre_push:
        entries = pre_push(sys.stdin.read().splitlines())
    else:
        entries = tree(args.tree)

    problems = []
    for blob, path in sorted(set(entries), key=lambda e: e[1]):
        why = check_name(path) or check_content(path, git("cat-file", "blob", blob))
        if why:
            problems.append(f"  {path.encode('utf-8', 'replace').decode()}: {why}")
    if problems:
        print("BLOCKED by guard-private-files.py:", *problems, sep="\n", file=sys.stderr)
        print("Device dumps, Sony/MediaTek files and secrets must stay outside "
              "the repository.", file=sys.stderr)
        return 1
    print(f"guard: OK ({len(set(entries))} file(s))", file=sys.stderr)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:                        # fail closed
        print(f"guard-private-files.py: cannot check, refusing: {exc}", file=sys.stderr)
        sys.exit(2)
