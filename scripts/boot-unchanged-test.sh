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

pass=0 fail=0
check() { # check <label> <command...>
	label=$1; shift
	if "$@"; then pass=$((pass + 1)); printf 'ok    %s\n' "$label"
	else fail=$((fail + 1)); printf 'FAIL  %s\n' "$label"; return 1; fi
}
not() { ! "$@"; }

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
python3 -I - "$T/stock.img" "$T/kernel" <<'E'
import gzip, struct, sys
page, kernel = 2048, bytes(range(1, 251)) * 20
h = bytearray(b"ANDROID!".ljust(page, b"\0"))
struct.pack_into("<I", h, 8, len(kernel)); struct.pack_into("<I", h, 36, page)
pad = b"\0" * (-len(kernel) % page)
open(sys.argv[2], "wb").write(kernel)
open(sys.argv[1], "wb").write(bytes(h) + kernel + pad + b"\x88\x16\x88\x58" + b"\0" * 508 + gzip.compress(b"x", 9))
E

APPLETS="ash awk cat chmod cp cut date dmesg echo grep insmod kill losetup ls lsmod mkdir mknod mount mv poweroff ps reboot rm sed sh sleep switch_root sync tail tr umount"
base_root() { # base_root <dir>: Sony's ramdisk, as far as build.sh looks at it
	mkdir -p "$1/sbin" "$1/lib"
	echo "sony init" >"$1/init"; echo "on boot" >"$1/init.rc"; chmod 750 "$1/init"
	# As in a real one: commands in a sorted table, and the same words elsewhere.
	# shellcheck disable=SC2086
	{ printf 'BusyBox v1.22.1 multi-call binary\0'; printf '%s\0' $APPLETS
		printf '%s\0' "usage:" umount mount switch_root sync reboot "mount: failed" sh; } >"$1/sbin/busybox"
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
build_default() { # where the image goes if nobody says so
	(cd "$T/new" && env PATH="$T/bin:$PATH" ZIG="$T/bin/zig" STOCK_BOOT="$T/stock.img" BASE_ROOT="$T/stock" \
		DEVICE=a55 ./initramfs/build.sh) >"$T/$n/log" 2>&1 && [ -s "$T/new/initramfs/out/a55/boot-initramfs-16m.img" ]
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
has_own() { [ -f "initramfs/root-a55/$1" ] && grep -q "^$1 100755 0:0 .* $(sha "initramfs/root-a55/$1")\$" "$T/list"; }
only_files() { # the ramdisk holds these files and no others
	cut -d' ' -f1 "$T/list" | LC_ALL=C sort | tr '\n' ' ' >"$T/names"
	[ "$(cat "$T/names")" = "bootui init init.rc init.real kernel lib menu.sh sbin sbin/busybox sbin/ueventd start-musicos.sh " ] || {
		sed 's/^/      /' "$T/names"; echo; return 1; }
}
refused() { # refused <reason> <base root> [VAR=value...]: refused, says why, leaves no image
	reason=$1; shift
	if build new "$@"; then echo "      was built"; return 1; fi
	grep '^build.sh: ' "$T/$n/log" | grep -q "$reason" || { show_log; return 1; }
	[ -z "$(find "$T/$n" -name '*.img')" ]
}
check_changed() { # check_changed <label> <file> <sed script> <reason>: build.sh with this file changed
	cp "$T/new/$2" "$T/keep"
	sed "$3" "$T/keep" >"$T/new/$2"
	check "$1: test changes the file" not cmp -s "$T/keep" "$T/new/$2" >"$T/out" || cat "$T/out"
	check "$1" refused "$4" "$T/stock" DEVICE=a55
	cp "$T/keep" "$T/new/$2"
}
program() { # its path; an ash that prefers its own commands gives only the name
	path=$(command -v "$1") || return 1
	case $path in /*) echo "$path" ;; *) ls "/usr/bin/$1" 2>/dev/null ;; esac
}
needs() { python3 -I initramfs/busybox-needs.py "$@"; }
if [ "$want" != authors ]; then
	total=$fail pass=0 fail=0
	echo "== A55 ramdisk"
	for b in stock previous; do
		check "from $b files: builds" build new "$T/$b" DEVICE=a55 || { show_log; continue; }
		for f in init menu.sh start-musicos.sh; do check "from $b files: A55 $f inside" has_own $f; done
		check "from $b files: nothing else inside" only_files
		check "from $b files: Sony's init kept" grep -q "^init.real 100700 .* $(sha "$T/stock/init")\$" "$T/list"
		printf /init.real >"$T/link"
		check "from $b files: ueventd is Sony's init" grep -q "^sbin/ueventd 120[0-7]* .* $(sha "$T/link")\$" "$T/list"
		check "from $b files: menu inside" grep -q "^bootui 100755 .* $(sha "$T/bootui.digest")\$" "$T/list"
		check "from $b files: menu built for A55" grep -q '^flags.* -DMUSICOS_DEVICE_A55' "$T/bootui.digest"
		check "from $b files: Sony's kernel kept" grep -q "^kernel $(sha "$T/kernel")\$" "$T/list"
	done
	check "says that usleep is missing and not needed" grep -q 'no usleep, init can do without' "$T/$n/log"
	mkdir -p "$T/new/initramfs/out"; echo zx300a >"$T/new/initramfs/out/boot-initramfs-16m.img"
	check "own output directory" build_default
	check "the image of another player is left alone" grep -qx zx300a "$T/new/initramfs/out/boot-initramfs-16m.img"

	echo "== A55: refused, with the reason"
	check "unknown DEVICE" refused "unknown DEVICE 'a-55'" "$T/stock" DEVICE=a-55
	check "DEVICE in capitals" refused "unknown DEVICE 'A55'" "$T/stock" DEVICE=A55
	check "empty DEVICE" refused "unknown DEVICE ''" "$T/stock" DEVICE=
	check "panel height of WM1A" refused "PANEL_H=854" "$T/stock" DEVICE=a55 PANEL_H=854
	base_root "$T/noinit"; rm "${T:?}/noinit/init"
	check "base without Sony's init" refused "no /init" "$T/noinit" DEVICE=a55
	base_root "$T/emptyinit"; : >"$T/emptyinit/init"
	check "base with an empty init" refused "init.real is missing or empty" "$T/emptyinit" DEVICE=a55
	base_root "$T/linkinit"; mv "$T/linkinit/init" "$T/linkinit/init.sony"; ln -s init.sony "$T/linkinit/init"
	check "base where init is only a link" refused "init.real is missing or empty" "$T/linkinit" DEVICE=a55
	for f in root/init root-a55/init; do
		base_root "$T/own"; cp "initramfs/$f" "$T/own/init"
		check "base whose only init is our $f" refused "not Sony's" "$T/own" DEVICE=a55
		rm -r "${T:?}/own"
	done
	base_root "$T/nobox"; rm "${T:?}/nobox/sbin/busybox"
	check "base without busybox" refused "sbin/busybox is missing" "$T/nobox" DEVICE=a55
	base_root "$T/linkbox"; mv "$T/linkbox/sbin/busybox" "$T/linkbox/sbin/bb"; ln -s bb "$T/linkbox/sbin/busybox"
	check "busybox is only a link" refused "sbin/busybox is missing" "$T/linkbox" DEVICE=a55
	base_root "$T/plainbox"; chmod 644 "$T/plainbox/sbin/busybox"
	check "busybox not executable" refused "sbin/busybox is missing" "$T/plainbox" DEVICE=a55
	base_root "$T/oddbox"; echo "something else" >"$T/oddbox/sbin/busybox"
	check "busybox without a list of commands" refused "busybox does not fit" "$T/oddbox" DEVICE=a55
	check "busybox without a list of commands: named" grep -q "^cannot find the list of commands" "$T/$n/log"
	all=$APPLETS
	for a in mount umount switch_root reboot sync; do # words that also occur elsewhere in the file
		APPLETS=$(echo " $all " | sed "s/ $a / /"); base_root "$T/no-$a"
		check "busybox without $a" refused "busybox does not fit" "$T/no-$a" DEVICE=a55
		check "busybox without $a: named" grep -q "^busybox has no $a, used by [a-z]" "$T/$n/log"
	done
	cat >"$T/sample" <<'E'
#!/sbin/busybox sh
# $BB comment -x
a=$($BB cat /x 2>/dev/null | $BB tr -d '|;') && $BB rm -f "a b" # $BB tail
echo "#"; $BB grep -E 'a|b' \
	/y || $BB sync
E
	printf '%s\n' "cat /x" "grep -E 'a|b' /y" 'rm -f "a b"' sh sync "tr -d '|;'" >"$T/told"
	needs list "$T/sample" | sed -n 's/^    \(.*\)    # sample$/\1/p' >"$T/read"
	check "every command of a line is found, none in comments" diff "$T/told" "$T/read"
	needs list initramfs/root-a55/* >"$T/needs"
	check "commands of the start files are found" [ "$(grep -c '^[a-z]' "$T/needs")" -gt 20 ]
	for a in $(grep '^[a-z]' "$T/needs" | grep -v optional); do
		APPLETS=$(echo " $all " | sed "s/ $a / /"); rm -rf "${T:?}/one"; base_root "$T/one"
		check "every command counts: $a" not needs check "$T/one/sbin/busybox" initramfs/root-a55/* >"$T/out" 2>&1
		grep -q "^busybox has no $a," "$T/out" || check "every command counts: $a is named" false
	done
	APPLETS=$all
	S=initramfs/root-a55
	for f in init menu.sh start-musicos.sh; do
		check_changed "syntax error in $f" $S/$f '1a\
if then fi (
' "syntax error in .*$f"
		check_changed "$f with DOS line ends" $S/$f "s/\$/$(printf '\r')/" "first line of .*$f"
		check_changed "$f: a command that busybox does not have" $S/$f '1a\
$BB fsck.vfat -a /dev/null
' "busybox does not fit"
		# shellcheck disable=SC2016 # $BB as it stands in the file
		check_changed "$f: a command without \$BB" $S/$f '1a\
sleep 1
' "busybox does not fit"
		mv "$T/new/$S/$f" "$T/keep"
		check "$f missing" refused "missing .*$f" "$T/stock" DEVICE=a55
		mv "$T/keep" "$T/new/$S/$f"
	done
	# cpio fails half way; sh does not notice that inside a pipe.
	cpio=$(program cpio) || exit 2
	cat >"$T/bin/cpio" <<E
#!/bin/sh
case " \$* " in *" -o "*) $cpio "\$@" | head -c 1500; exit 1 ;; esac
exec $cpio "\$@"
E
	chmod +x "$T/bin/cpio"
	check "cpio breaks off" refused "ramdisk is incomplete" "$T/stock" DEVICE=a55
	cat >"$T/bin/cpio" <<E
#!/bin/sh
case " \$* " in *" -o "*) tr '\\0' '\\n' | grep -v menu.sh | tr '\\n' '\\0' | $cpio "\$@"; exit ;; esac
exec $cpio "\$@"
E
	check "a file is not packed" refused "ramdisk is incomplete" "$T/stock" DEVICE=a55
	rm "${T:?}/bin/cpio"
	stale() { # an image from an earlier build must not look like the new one
		mkdir -p "$T/stale"; echo old >"$T/stale/boot-initramfs.img"; echo old >"$T/stale/boot-initramfs-16m.img"
		refused "sbin/busybox is missing" "$T/nobox" DEVICE=a55 OUT="$T/stale" && [ -z "$(ls "$T/stale")" ]
	}
	check "no older image left after a refusal" stale

	# The table is read from the file, see busybox-needs.py: compare with a real one.
	if box=$(program busybox); then
		needs names "$box" | LC_ALL=C sort >"$T/read"
		"$box" --list | LC_ALL=C sort >"$T/told"
		same_names() { ! LC_ALL=C comm -3 "$T/read" "$T/told" | tr -d '\t' | grep -vFx '['; }
		check "commands read from $box are those it lists" same_names
	else
		echo "skip  no busybox here to compare the list of commands with"
	fi
	echo "boot-unchanged-test, a55: $pass passed, $fail failed"
	fail=$((fail + total))
fi
[ "$fail" -eq 0 ]
