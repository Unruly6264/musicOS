#!/usr/bin/env bash
#
# Is build/a55-base/base.tar.zst, built by scripts/a55-ci-base.sh, a good base
# for this tree?  Not part of its key: a correction here costs no new base.
#
#   a55-ci-base-check.sh check          unpack and check it, in the container
#   a55-ci-base-check.sh inside-check   the same for a script that is already in
#                                       that container and goes on to use it
#
# The base in the cache was never checked before.  So nothing else unpacks it,
# and when a check fails nothing of it is left behind.
#
# scripts/a55-ci-base-test.sh tests this too.

set -euo pipefail

# shellcheck disable=SC1007 # CDPATH is meant to be empty
# shellcheck source=scripts/a55-ci-base.sh
. "$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)/a55-ci-base.sh"

CROSS=$OUT/host/bin/arm-buildroot-linux-gnueabihf
# out/staging is a link that only staging-finalize makes, with the image.  The
# base is built package by package and does not have it.
SYSROOT=$OUT/host/arm-buildroot-linux-gnueabihf/sysroot

# What the authors ask of their base, but a tool that fails is not a yes here.
check_tree() {
	local f found needed key has programs=0
	[ -f "$INFO" ] || die "not a base: no $INFO"
	key=$(base_key)
	has=$(sed -n 's/^key=//p' "$INFO")
	[ "$has" = "$key" ] || die "base of another tree: $has, wanted $key"
	grep -qE '^built=[0-9-]+T[0-9:]+Z$' "$INFO" || die "no date in $INFO"
	[ -d "$(buildroot_src)" ] || die "no $(buildroot_src)"
	[ -x "$OUT/target/bin/busybox" ] || die "no busybox"
	"$CROSS-gcc" --version >/dev/null || die "the compiler does not start"
	check_options "$OUT/.config"
	[ -d "$SYSROOT/usr/lib" ] || die "no $SYSROOT/usr/lib"
	found=$(find "$OUT/target" "$SYSROOT" -iname '*fdk-aac*') || die "cannot search for fdk-aac"
	[ -z "$found" ] || die "fdk-aac in the base: $found"
	for f in "$OUT"/target/usr/bin/bluealsa* "$OUT"/target/usr/lib/libavcodec.so*; do
		[ -e "$f" ] || die "no $f"
		# Next to bluealsa there may be a script.
		case $f in *.so*) ;; *) [ "$(head -c 4 "$f" | tail -c 3)" = ELF ] || continue; programs=$((programs + 1)) ;; esac
		needed=$("$CROSS-readelf" -d "$f") || die "readelf cannot read $f"
		case $needed in *[Ff][Dd][Kk]-[Aa][Aa][Cc]*) die "$f links fdk-aac" ;; esac
	done
	[ $programs -gt 0 ] || die "no program among $OUT/target/usr/bin/bluealsa*"
}

# The options as musicos_defconfig gives them now.  Packages outside the key
# (musicos-player, musicos-webd) can change them too: then the base no longer
# fits, although its key does.
check_config() {
	local again=$TREE/config-again
	rm -rf "$again"; mkdir "$again"
	br_make "$again" musicos_defconfig >/dev/null || die "cannot make the options again"
	diff "$OUT/.config" "$again/.config" >&2 ||
		die "the options differ from those of the base.  If that is meant: change a55-ci-base.sh, for a new key"
	rm -rf "$again"
}

inside_check() {
	rm -f "$PKG/info.txt"
	[ -s "$PKG/base.tar.zst" ] || die "no $PKG/base.tar.zst"
	prepare_container
	empty_tree
	# Whatever ends this script before the last line, nobody can use the tree.
	trap 'find "$TREE" -mindepth 1 -maxdepth 1 -exec rm -rf {} +' EXIT
	zstd -q -d -c "$PKG/base.tar.zst" | tar -C "$TREE" -xpf -
	check_tree
	check_config
	cp "$INFO" "$PKG/info.txt"
	chown "$OWNER" "$PKG/info.txt"
	trap - EXIT
	log "the base fits this tree"
}

case ${1:-} in
check) in_container a55-ci-base-check.sh inside-check ;;
inside-check) inside_check ;;
check-tree) check_tree ;;     # these two for the test
check-config) check_config ;;
*) die "usage: a55-ci-base-check.sh check|inside-check" ;;
esac
