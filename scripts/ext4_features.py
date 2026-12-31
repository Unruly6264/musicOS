"""Features of an ext4 file system, and those an NW-A55 image may have.

The kernel of the player is 3.10.  A newer one mounts more than that, so QEMU
does not notice.  The list is closed: what mkfs.ext4 of Buildroot makes once
64bit, metadata_csum and orphan_file are switched off, everything in it known to
fs/ext4/ext4.h of 3.10.26.  Anything else is an error, also what 3.10 would only
ignore.
"""
from __future__ import annotations

import struct

AT = 1024 + 92      # three words of the superblock, one behind the other
SIZE = 12
MAGIC_AT = 1024 + 56
KNOWN = (
    {0x1: "dir_prealloc", 0x4: "has_journal", 0x8: "ext_attr", 0x10: "resize_inode", 0x20: "dir_index",
     0x200: "sparse_super2", 0x400: "fast_commit", 0x800: "stable_inodes", 0x1000: "orphan_file"},
    {0x1: "compression", 0x2: "filetype", 0x4: "needs_recovery", 0x8: "journal_dev", 0x10: "meta_bg",
     0x40: "extent", 0x80: "64bit", 0x100: "mmp", 0x200: "flex_bg", 0x400: "ea_inode", 0x1000: "dirdata",
     0x2000: "metadata_csum_seed", 0x4000: "large_dir", 0x8000: "inline_data", 0x10000: "encrypt",
     0x20000: "casefold"},
    {0x1: "sparse_super", 0x2: "large_file", 0x8: "huge_file", 0x10: "uninit_bg", 0x20: "dir_nlink",
     0x40: "extra_isize", 0x100: "quota", 0x200: "bigalloc", 0x400: "metadata_csum", 0x1000: "read-only",
     0x2000: "project", 0x8000: "verity", 0x10000: "orphan_present"},
)
ALLOWED = {"has_journal", "ext_attr", "resize_inode", "dir_index", "filetype", "extent", "flex_bg",
           "sparse_super", "large_file", "huge_file", "dir_nlink", "extra_isize"}


def names(words: bytes) -> list[str]:
    """Names of the features in those SIZE bytes, also of unknown ones."""
    found = []
    for kind, known, value in zip(("compat", "incompat", "ro_compat"), KNOWN, struct.unpack("<3I", words)):
        for bit in range(32):
            if value >> bit & 1:
                found.append(known.get(1 << bit, f"{kind}-{1 << bit:#x}"))
    return found


def forbidden(words: bytes, mounted: bool = False) -> list[str]:
    """What must not be there.  A mounted one says needs_recovery, always."""
    return [n for n in names(words) if n not in ALLOWED and not (mounted and n == "needs_recovery")]


def of_file(path: str) -> bytes:
    with open(path, "rb") as f:
        head = f.read(2048)
    if len(head) < 2048 or head[MAGIC_AT:MAGIC_AT + 2] != b"\x53\xef":
        raise ValueError("not an ext4 file system")
    return head[AT:AT + SIZE]
