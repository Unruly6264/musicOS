#!/usr/bin/env python3
"""Do the options we give mkfs.ext4 make a file system Linux 3.10 mounts?

Three places make one: S00musicos the data image on the player, Buildroot the
image of the system, qemu-a55/init the partitions of the emulated card.  The
options are taken from there and given to a real mkfs.ext4 that has the default
features of e2fsprogs 1.47.3, the one in the image.  A Mac has no mkfs.ext4:
there only the text is looked at.

Also tests scripts/ext4_features.py, which says what 3.10 knows."""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ext4_features as ext4  # noqa: E402

ROOT = os.path.dirname(HERE)
PLACES = {
    "S00musicos": ("br2-external/board/musicos/rootfs-overlay/etc/init.d/S00musicos", r"^[^#\n]*mkfs\.ext4 .*-O '([^']+)'"),
    "Buildroot": ("br2-external/configs/musicos_defconfig", r'^BR2_TARGET_ROOTFS_EXT2_MKFS_OPTIONS="-O (\S+)"$'),
    "qemu-a55/init": ("scripts/qemu-a55/init", r"^[^#\n]*mkfs\.ext4 .*-O '([^']+)'"),
}
# What misc/mke2fs.conf.in of e2fsprogs 1.47.3 switches on for ext4; the file in
# the image is that one (SHA-256 c998d64f...).
CONFIG = """[defaults]
	base_features = sparse_super,large_file,filetype,resize_inode,dir_index,ext_attr
	blocksize = 4096
	inode_size = 256
	inode_ratio = 16384
[fs_types]
	ext4 = {
		features = has_journal,extent,huge_file,flex_bg,metadata_csum,metadata_csum_seed,64bit,dir_nlink,extra_isize,orphan_file
	}
"""
TOO_NEW = {"metadata_csum", "metadata_csum_seed", "64bit", "orphan_file"}
good = bad = 0


def check(label, ok, more=""):
    global good, bad
    if ok:
        good += 1
    else:
        bad += 1
        print("FAIL  %s\n      %s" % (label, more))


# --- the list ---------------------------------------------------------------------------
def words(compat=0, incompat=0, ro_compat=0):
    return struct.pack("<3I", compat, incompat, ro_compat)


usual = words(0x3c, 0x242, 0x6b)
check("the usual ones", set(ext4.names(usual)) == ext4.ALLOWED and ext4.forbidden(usual) == [], ext4.names(usual))
for kind, at in (("compat", 0), ("incompat", 1), ("ro_compat", 2)):
    for bit in range(32):
        one = words(*(1 << bit if i == at else 0 for i in range(3)))
        name = " ".join(ext4.names(one))
        check("%s bit %d has a name of its own" % (kind, bit), name == ext4.KNOWN[at].get(1 << bit, "%s-0x%x" % (kind, 1 << bit)), name)
        check("%s: allowed only if on the list" % name, ext4.forbidden(one) == ([] if name in ext4.ALLOWED else [name]))
        check("%s: mounted" % name, ext4.forbidden(one, mounted=True) == ([] if name in ext4.ALLOWED | {"needs_recovery"} else [name]))
for name in TOO_NEW | {"needs_recovery", "inline_data", "encrypt", "casefold", "verity", "fast_commit"}:
    check("%s is not allowed" % name, name not in ext4.ALLOWED and any(name in known.values() for known in ext4.KNOWN))

# --- the text -----------------------------------------------------------------------------
OPTIONS = {}
for place, (path, pattern) in PLACES.items():
    with open(os.path.join(ROOT, path)) as f:
        found = re.findall(pattern, f.read(), re.M)
    check("%s: one mkfs.ext4 with options" % place, len(found) == 1, found)
    OPTIONS[place] = found[0] if found else ""
    check("%s: switches off what is too new" % place,
          {"^64bit", "^metadata_csum", "^orphan_file"} <= set(OPTIONS[place].split(",")), OPTIONS[place])

# --- a real mkfs.ext4 -----------------------------------------------------------------------
mkfs = shutil.which("mkfs.ext4", path=os.environ.get("PATH", "") + ":/usr/sbin:/sbin")
if mkfs:
    with tempfile.TemporaryDirectory(prefix="ext4-options-test.") as top:
        config, image = os.path.join(top, "mke2fs.conf"), os.path.join(top, "image")
        with open(config, "w") as f:
            f.write(CONFIG)

        def made(options):
            """What 3.10 does not know in a file system made with them."""
            with open(image, "wb") as f:
                f.truncate(64 << 20)
            run = subprocess.run([mkfs, "-q", "-F"] + (["-O", options] if options else []) + [image],
                                 env=dict(os.environ, MKE2FS_CONFIG=config), capture_output=True, text=True)
            if run.returncode:
                return {"mkfs.ext4 failed: " + run.stderr.strip()}
            found = ext4.of_file(image)
            return set(ext4.forbidden(found)) if "extent" in ext4.names(found) else {"no ext4"}

        check("without options: everything that is too new", made("") == TOO_NEW, made(""))
        for place, options in OPTIONS.items():
            check("%s: 3.10 knows all of it" % place, made(options) == set(), made(options))
            for one in options.split(","):
                rest = ",".join(o for o in options.split(",") if o != one)
                check("%s: %s is needed" % (place, one), one[1:] in made(rest), made(rest))
elif sys.platform == "darwin":
    print("note: no mkfs.ext4 here, only the text was looked at")
else:
    check("mkfs.ext4 is there", False)

print("ext4-options-test: %d of %d passed" % (good, good + bad))
sys.exit(1 if bad else 0)
