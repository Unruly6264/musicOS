#!/bin/sh
#
# The boot files for NW-A55 must not change anything for ZX300A and WM1A.
#
#   scripts/boot-unchanged-test.sh            everything
#   scripts/boot-unchanged-test.sh authors    only ZX300A / WM1A
#   scripts/boot-unchanged-test.sh a55        only the A55 ramdisk
#
# Compares this working tree with the authors' commit BASE: the start scripts,
# the object code of the boot menu and the finished ramdisk.  build.sh really
# runs, on made-up device files and with a stand-in for zig that compiles each
# source with OBJ_CC and writes a digest instead of a program.  Equal results
# mean "no change in the code", not "works on these players".
#
# WAIT N marks a check that needs step N of PLAN-MENU.md, which is not done yet.
# It runs like any other.  Once it passes that is an error: take the mark off.
#
# Environment: OBJ_CC, default arm-linux-gnueabihf-gcc if present, else cc.
set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BASE=${BASE:-bfca267}
FILES="initramfs bootui scripts panel_geometry.h player/platform"
S00=br2-external/board/musicos/rootfs-overlay/etc/init.d/S00musicos
want=${1:-all}
case $want in all|authors|a55) ;; *) echo "usage: $0 [authors|a55]" >&2; exit 2 ;; esac
if [ -z "${OBJ_CC:-}" ]; then
	OBJ_CC=cc
	command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1 && OBJ_CC="arm-linux-gnueabihf-gcc -U_TIME_BITS"
fi
export OBJ_CC
cd "$ROOT" || exit 2
git cat-file -e "$BASE^{commit}" 2>/dev/null || {
	echo "commit $BASE is missing here (shallow clone?): git fetch --depth=1 origin $BASE" >&2; exit 2; }

mkdir -p .tmp
T=$(mktemp -d "$ROOT/.tmp/unchanged-test.XXXXXX") || exit 2
trap 'rm -rf "${T:?}"' EXIT
trap 'exit 1' INT TERM
unset DEVICE PANEL_H BASE_ROOT ASSETS STOCK_BOOT BUILD OUT

pass=0 fail=0 waiting=0
check() { # check <label> <command...>
	label=$1; shift
	if "$@"; then pass=$((pass + 1)); printf 'ok    %s\n' "$label"
	else fail=$((fail + 1)); printf 'FAIL  %s\n' "$label"; return 1; fi
}
not() { ! "$@"; }
waits() { # waits <step> check <label> <command...>
	step=$1 label=$3; shift 3
	if "$@"; then fail=$((fail + 1)); printf 'FAIL  %s: passes, but is marked as waiting for step %s\n' "$label" "$step"
	else waiting=$((waiting + 1)); printf 'WAIT%s %s\n' "$step" "$label"; fi
}

# --- two source trees and made-up device files ------------------------------------
mkdir "$T/old" "$T/new" "$T/bin"
# shellcheck disable=SC2086 # list of paths
git archive "$BASE" $FILES | tar -xf - -C "$T/old" || exit 2
# shellcheck disable=SC2086
git ls-files -co --exclude-standard -- $FILES >"$T/files"
tar -cf - -T "$T/files" | tar -xf - -C "$T/new" || exit 2

cat >"$T/bin/zig" <<'E'
#!/bin/sh
# zig cc -target X ARGS -o OUT: OUT becomes a list of flags and object hashes.
set -u
out= srcs= flags=
while [ $# -gt 0 ]; do
	case $1 in
	cc|-shared|-L*|-l*|-Wl,*) ;;
	-target) shift ;;
	-o) out=$2; shift ;;
	*.c) srcs="$srcs $1" ;;
	*) flags="$flags $1" ;;
	esac
	shift
done
o=$TMPDIR/obj.$$
{
	echo "flags$flags"
	for s in $srcs; do
		if $OBJ_CC $flags -c "$s" -o "$o" 2>"$o.err"; then echo "object ${s##*/} $(cksum <"$o")"
		else echo "uncompiled ${s##*/} $(cksum <"$s")"; cat "$o.err" >&2; fi
	done
} >"$out"
rm -f "${o:?}" "$o.err"
E
printf '#!/bin/sh\necho "ELF 32-bit LSB executable, ARM"\n' >"$T/bin/file"
if ! find "$T/bin" -maxdepth 0 -printf '' 2>/dev/null; then # BSD find
	cat >"$T/bin/find" <<'E'
#!/usr/bin/env python3
import os, sys
if "-printf" not in sys.argv:
    os.execv("/usr/bin/find", ["find"] + sys.argv[1:])
for d, dirs, files in os.walk("."):
    dirs.sort()
    for n in sorted(dirs + files):
        sys.stdout.write(os.path.relpath(os.path.join(d, n), ".") + "\0")
E
fi
chmod +x "$T"/bin/*

# list.py IMAGE: kernel and every file of the ramdisk, without times and inodes.
cat >"$T/list.py" <<'E'
import hashlib, struct, sys, zlib
d = open(sys.argv[1], "rb").read()
page, ksize = struct.unpack_from("<I", d, 36)[0], struct.unpack_from("<I", d, 8)[0]
print("kernel", hashlib.sha1(d[page:page + ksize]).hexdigest())
c = zlib.decompressobj(31).decompress(d[d.index(b"\x1f\x8b\x08", page + ksize):])
p, out = 0, []
while True:
    f = [int(c[p + 6 + 8 * i:p + 14 + 8 * i], 16) for i in range(13)]
    name = c[p + 110:p + 110 + f[11] - 1].decode()
    if name == "TRAILER!!!":
        break
    q = (p + 110 + f[11] + 3) & ~3
    data = c[q:q + f[6]]
    out.append("%s %o %d:%d %d,%d %s" % (name, f[1], f[2], f[3], f[9], f[10],
               "-" if f[1] >> 12 == 4 else hashlib.sha1(data).hexdigest()))
    p = (q + f[6] + 3) & ~3
print("\n".join(sorted(out)))
E
python3 -I - "$T/stock.img" <<'E'
import gzip, struct, sys
page, kernel = 2048, bytes(range(1, 251)) * 20
h = bytearray(b"ANDROID!".ljust(page, b"\0"))
struct.pack_into("<I", h, 8, len(kernel)); struct.pack_into("<I", h, 36, page)
pad = b"\0" * (-len(kernel) % page)
open(sys.argv[1], "wb").write(bytes(h) + kernel + pad + b"\x88\x16\x88\x58" + b"\0" * 508 + gzip.compress(b"x", 9))
E

APPLETS="ash awk cat chmod cp cut date dmesg echo grep insmod kill losetup ls lsmod mkdir mknod mount mv poweroff ps reboot rm sed sh sleep switch_root sync tail tr umount"
base_root() { # base_root <dir>: Sony's ramdisk, as far as build.sh looks at it
	mkdir -p "$1/sbin" "$1/lib"
	echo "sony init" >"$1/init"; echo "on boot" >"$1/init.rc"; chmod 750 "$1/init"
	# shellcheck disable=SC2086
	{ echo "BusyBox v1.22.1 multi-call binary"; printf '%s\0' $APPLETS; } >"$1/sbin/busybox"
	chmod 755 "$1/sbin/busybox"
	ln -s ../init "$1/sbin/ueventd"
}
base_root "$T/stock"
base_root "$T/previous" # an older musicOS image with everything it left behind
mv "$T/previous/init" "$T/previous/init.real"
for f in init boot.sh lcd.ko wm_key.ko bootshow bootui lib/libMali_linux.so; do echo "old $f" >"$T/previous/$f"; done

n=0
build() { # build <old|new> <base root> [VAR=value...]: result in $T/list
	tree=$1 broot=$2; shift 2; n=$((n + 1)); mkdir "$T/$n"
	(cd "$T/$tree" && env PATH="$T/bin:$PATH" ZIG="$T/bin/zig" STOCK_BOOT="$T/stock.img" \
		BASE_ROOT="$broot" BUILD="$T/$n/build" OUT="$T/$n/out" "$@" ./initramfs/build.sh) >"$T/$n/log" 2>&1 || return 1
	python3 -I "$T/list.py" "$T/$n/out/boot-initramfs.img" >"$T/list"
	cp "$T/$tree/bootui/bootui" "$T/bootui.digest"
}
show_log() { tail -n 5 "$T/$n/log" | sed 's/^/      /'; }

# --- ZX300A and WM1A ------------------------------------------------------------------
same_start() {
	git diff --quiet "$BASE" -- initramfs/root "$S00" &&
		[ -z "$(git ls-files --others -- initramfs/root)" ]
}
same_ramdisk() { # same_ramdisk <base root> <"vars for old"> <"vars for new">
	# shellcheck disable=SC2086
	build old "$1" $2 || { show_log; return 1; }
	mv "$T/list" "$T/list.old"; mv "$T/bootui.digest" "$T/bootui.old"
	# shellcheck disable=SC2086
	build new "$1" $3 || { show_log; return 1; }
	diff "$T/list.old" "$T/list"
}
menu_compiled() { grep -q '^object bootui.c ' "$T/bootui.old" && grep -q '^object ums.c ' "$T/bootui.old"; }
same_menu() { diff "$T/bootui.old" "$T/bootui.digest"; }
if [ "$want" != a55 ]; then
	echo "== ZX300A and WM1A against $BASE, objects by: $OBJ_CC"
	check "start scripts and S00musicos unchanged" same_start
	for h in 800 854; do
		[ $h = 800 ] && d=zx300a || d=wm1a
		for b in stock previous; do
			check "$d: ramdisk from $b files unchanged" same_ramdisk "$T/$b" PANEL_H=$h PANEL_H=$h
			check "$d: same with DEVICE=$d" same_ramdisk "$T/$b" PANEL_H=$h "PANEL_H=$h DEVICE=$d"
		done
		check "$d: boot menu was really compiled" menu_compiled
		check "$d: boot menu has the same object code" same_menu
	done
	check "zx300a: same without PANEL_H" same_ramdisk "$T/stock" "" ""
	# The comparison has to notice a changed limit and a changed script.
	cp "$T/new/bootui/bootui.c" "$T/keep.c"
	sed 's/deadline_ms = 10000/deadline_ms = 10001/' "$T/keep.c" >"$T/new/bootui/bootui.c"
	check "test notices one changed number in the menu" not same_ramdisk "$T/stock" "" "" >"$T/out"
	grep '^ok\|^FAIL' "$T/out"
	cp "$T/keep.c" "$T/new/bootui/bootui.c"
	cp "$T/new/initramfs/root/init" "$T/keep.sh"; echo "#" >>"$T/new/initramfs/root/init"
	check "test notices one changed line in init" not same_ramdisk "$T/stock" "" "" >"$T/out"
	grep '^ok\|^FAIL' "$T/out"
	cp "$T/keep.sh" "$T/new/initramfs/root/init"
	echo "boot-unchanged-test, zx300a,wm1a: $pass passed, $fail failed"
fi

# --- A55: what build.sh has to put in and to refuse --------------------------------------
sha() { python3 -I -c 'import hashlib, sys; print(hashlib.sha1(open(sys.argv[1], "rb").read()).hexdigest())' "$1"; }
has() { grep -q "^$1 " "$T/list"; }
has_own() { [ -f "initramfs/root-a55/$1" ] && grep -q "^$1 100755 0:0 .* $(sha "initramfs/root-a55/$1")\$" "$T/list"; }
refused() { # refused <base root> [VAR=value...]: refused, and said so itself
	not build new "$@" && grep -q '^build.sh: ' "$T/$n/log"
}
if [ "$want" != authors ]; then
	total=$fail pass=0 fail=0
	echo "== A55 ramdisk"
	for b in stock previous; do
		check "from $b files: builds" build new "$T/$b" DEVICE=a55 || { show_log; continue; }
		for f in init menu.sh start-musicos.sh; do waits 4 check "from $b files: A55 $f inside" has_own $f; done
		for f in boot.sh bootshow; do waits 4 check "from $b files: no $f" not has $f; done
		for f in lcd.ko wm_key.ko; do check "from $b files: no $f" not has $f; done
		check "from $b files: Sony's init kept" grep -q "^init.real 100700 .* $(sha "$T/stock/init")\$" "$T/list"
		waits 4 check "from $b files: menu built for A55" grep -q '^flags.* -DMUSICOS_DEVICE_A55' "$T/bootui.digest"
	done
	waits 4 check "refuses an unknown DEVICE" refused "$T/stock" DEVICE=a-55
	waits 4 check "refuses the WM1A panel height" refused "$T/stock" DEVICE=a55 PANEL_H=854
	base_root "$T/noinit"; rm "${T:?}/noinit/init"
	check "refuses a base without Sony's init" refused "$T/noinit" DEVICE=a55
	base_root "$T/nobox"; rm "${T:?}/nobox/sbin/busybox"
	waits 4 check "refuses a base without busybox" refused "$T/nobox" DEVICE=a55
	all=$APPLETS
	for a in mount umount switch_root reboot sync; do
		APPLETS=$(echo " $all " | sed "s/ $a / /"); base_root "$T/no-$a"
		waits 4 check "refuses a busybox without $a" refused "$T/no-$a" DEVICE=a55
	done
	for f in init menu.sh start-musicos.sh; do
		mkdir -p "$T/new/initramfs/root-a55"
		s=$T/new/initramfs/root-a55/$f; [ ! -f "$s" ] || cp "$s" "$T/keep.sh"
		echo 'if then fi (' >>"$s"
		waits 4 check "refuses a syntax error in $f" refused "$T/stock" DEVICE=a55
		if [ -f "initramfs/root-a55/$f" ]; then cp "$T/keep.sh" "$s"; else rm "${s:?}"; fi
	done
	echo "boot-unchanged-test, a55: $pass passed, $fail failed, $waiting waiting for step 4"
	fail=$((fail + total))
fi
[ "$fail" -eq 0 ]
