#!/usr/bin/env bash
#
# The base of the NW-A55 image for GitHub Actions: compiler and libraries built
# by Buildroot, without the player, webd and the image itself.  The authors' own
# base (rootfs-base.yml) is a private container image.
#
#   a55-ci-base.sh key       name of the base in the cache: changes with every
#                            file that decides what is in it
#   a55-ci-base.sh files     those files
#   a55-ci-base.sh build     build, check, and pack it as build/a55-base/base.tar.zst
#   a55-ci-base.sh check     unpack that file again: is it the base of this tree?
#
# build and check run themselves in the container below (inside-...).  Everything
# that decides what the base is like is in this file and not in the workflow, so
# this file is part of the key and .github/workflows/a55-image.yml is not.
# Any change here, even in a comment, costs a new base: 40 to 110 minutes.
#
# scripts/a55-ci-base-test.sh tests what can be tested without building.

set -euo pipefail

# shellcheck disable=SC1007 # CDPATH is meant to be empty
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
# ubuntu:24.04 of 2026-12-30, as in rootfs-base.yml but pinned.
CONTAINER=ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09
PACKAGES="build-essential bc bison flex cpio unzip rsync file
	libncurses-dev python3 wget curl git perl patch
	gzip bzip2 xz-utils zstd tar sed make binutils g++
	autoconf automake libtool pkg-config ed ca-certificates"
# Codecs that must not be in anything public, and files from the player.
FORBIDDEN='^BR2_PACKAGE_(FDK_AAC|MUSICOS_BLUEZ_ALSA_AAC|FFMPEG_NONFREE|FFMPEG_GPL|MALI_BLOB|SONY_ADBD)=y'

# Always here: the finished tree contains this path.  Another one only in tests.
TREE=${A55_BASE_TREE:-/opt/musicos-br2}
OUT=$TREE/out
CROSS=$OUT/host/bin/arm-buildroot-linux-gnueabihf
INFO=$TREE/a55-base-info

die() { echo "a55-ci-base.sh: $*" >&2; exit 1; }
log() { printf '==> %s\n' "$*"; }
sums() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

# The `paths` of rootfs-base.yml, that file itself, and this one.
base_files() {
	cd "$ROOT"
	local f
	for f in br2-external/board/musicos/buildroot-version br2-external/configs/musicos_defconfig \
		br2-external/external.desc br2-external/external.mk br2-external/Config.in \
		.github/docker/br2-base.Dockerfile .github/workflows/rootfs-base.yml \
		scripts/a55-ci-base.sh; do
		[ -f "$f" ] || die "$f is missing"
		echo "$f"
	done
	for f in br2-external/package br2-external/patches; do
		[ -d "$f" ] || die "$f is missing"
	done
	find br2-external/package br2-external/patches ! -type d ! -name .DS_Store \
		! -path 'br2-external/package/musicos-player/*' ! -path 'br2-external/package/musicos-webd/*'
}

# With the names, so that a renamed patch counts as well.
base_key() {
	cd "$ROOT"
	local list
	list=$(base_files | LC_ALL=C sort)
	list=$(printf '%s\n' "$list" | while IFS= read -r f; do sums "$f"; done)
	printf 'a55-base-%s\n' "$(printf '%s\n' "$list" | sums | cut -d' ' -f1)"
}

buildroot_src() { echo "$TREE/buildroot-$(tr -d '[:space:]' <"$ROOT/br2-external/board/musicos/buildroot-version")"; }
br_make() { # br_make <output directory> <arguments>
	local o=$1; shift
	make --no-print-directory -C "$(buildroot_src)" O="$o" BR2_EXTERNAL="$ROOT/br2-external" "$@"
}

check_options() { # check_options <.config>
	[ -s "$1" ] || die "$1 is missing"
	! grep -E "$FORBIDDEN" "$1" >&2 || die "option that must not be on in public builds"
}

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
	found=$(find "$OUT/target" "$OUT/staging/" -iname '*fdk-aac*')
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
	br_make "$again" musicos_defconfig >/dev/null
	diff "$OUT/.config" "$again/.config" >&2 ||
		die "the options differ from those of the base.  If that is meant: change this file, for a new key"
	rm -rf "$again"
}

# The same variables for every make: some end up in the options.
prepare_container() {
	export FORCE_UNSAFE_CONFIGURE=1 BR2_DL_DIR=/dl TMPDIR=/work-tmp
	export BR2_PRIMARY_SITE=https://sources.buildroot.net
	export DEBIAN_FRONTEND=noninteractive
	apt-get -o Acquire::Retries=3 update -q
	# shellcheck disable=SC2086 # a list
	apt-get -o Acquire::Retries=3 install -yq --no-install-recommends $PACKAGES
}

empty_tree() { mkdir -p "$TREE"; [ -z "$(ls -A "$TREE")" ] || die "$TREE is not empty"; }

inside_build() {
	local targets legal=ok d
	empty_tree
	prepare_container
	BUILD_DIR="$TREE" BR_TARBALL="/download/$(basename "$(buildroot_src)").tar.gz" \
		BR_SRC="$(buildroot_src)" OUT="$OUT" "$ROOT/scripts/buildroot.sh" fetch
	br_make "$OUT" musicos_defconfig
	check_options "$OUT/.config" # now, not after an hour

	targets=$(br_make "$OUT" show-targets | tr ' ' '\n' | grep -vE '^(musicos-player|musicos-webd|rootfs-.*|)$')
	for d in toolchain busybox ffmpeg musicos-bluez-alsa; do
		printf '%s\n' "$targets" | grep -x "$d" >/dev/null || die "$d is not among the packages"
	done
	log "packages: $(printf '%s' "$targets" | tr '\n' ' ')"
	# shellcheck disable=SC2086 # a list
	br_make "$OUT" BR2_PRIMARY_SITE="$BR2_PRIMARY_SITE" -j"$(nproc)" $targets

	# The authors ignore an error here.  It does not make the base worse, but
	# it is written down.
	br_make "$OUT" BR2_PRIMARY_SITE="$BR2_PRIMARY_SITE" legal-info || legal=failed
	[ -s "$OUT/legal-info/manifest.csv" ] || legal=failed
	if [ -d "$OUT/legal-info" ]; then
		mkdir -p "$OUT/target/usr/share/licenses/buildroot"
		for d in manifest.csv licenses; do
			[ ! -e "$OUT/legal-info/$d" ] || cp -a "$OUT/legal-info/$d" "$OUT/target/usr/share/licenses/buildroot/"
		done
	fi

	# About 9.5 GB of sources and objects.  The stamps, file lists and options
	# stay, the image is built from them.
	for d in "$OUT"/build/*/; do
		case $(basename "$d") in buildroot-config|buildroot-fs) continue ;; esac
		find "$d" -mindepth 1 -maxdepth 1 ! -name '.stamp_*' ! -name '.files-list*.txt' ! -name .config -exec rm -rf {} +
	done
	rm -rf "$OUT/images" "$OUT/legal-info" "$TREE/tmp"

	{
		echo "key=$(base_key)"
		echo "built=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
		echo "commit=${COMMIT:?}"
		echo "container=$CONTAINER"
		echo "buildroot=$(basename "$(buildroot_src)")"
		echo "legal-info=$legal"
	} >"$INFO"
	check_tree
	check_config
	du -sh "$TREE"/* "$OUT"/*
	log "packing"
	tar -C "$TREE" -cf - . | zstd -q -T0 -10 -o /pkg/base.tar.zst.part
	mv /pkg/base.tar.zst.part /pkg/base.tar.zst
	cp "$INFO" /pkg/info.txt
	ls -l /pkg
	find "$TREE" -mindepth 1 -maxdepth 1 -exec rm -rf {} +
	chown -R "$OWNER" /pkg /dl /download
}

inside_check() {
	prepare_container
	inside_unpack
	check_config
	cp "$INFO" /pkg/info.txt
	chown "$OWNER" /pkg/info.txt
	log "the base fits this tree"
}

# Also for the script that builds the image, in its own container.
inside_unpack() {
	[ -s /pkg/base.tar.zst ] || die "no /pkg/base.tar.zst"
	empty_tree
	zstd -q -d -c /pkg/base.tar.zst | tar -C "$TREE" -xpf -
	check_tree
}

in_container() { # in_container <command>: the tree itself is read-only there
	local w=$ROOT/build commit
	commit=$(git -C "$ROOT" rev-parse HEAD)
	mkdir -p "$w/a55-base" "$w/a55-tree" "$w/a55-tmp" "$w/dl" "$w/download"
	docker run --rm -e COMMIT="$commit" -e OWNER="$(id -u):$(id -g)" \
		-v "$ROOT:/workspace:ro" -v "$w/a55-tree:/opt/musicos-br2" -v "$w/a55-base:/pkg" \
		-v "$w/dl:/dl" -v "$w/download:/download" -v "$w/a55-tmp:/work-tmp" \
		-w /workspace "$CONTAINER" bash scripts/a55-ci-base.sh "$1"
}

case ${1:-} in
key) base_key ;;
files) base_files | LC_ALL=C sort ;;
build) in_container inside-build ;;
check) in_container inside-check ;;
inside-build) inside_build ;;
inside-check) inside_check ;;
inside-unpack) inside_unpack ;;
check-tree) check_tree ;;     # these two for the test
check-config) check_config ;;
*) die "usage: a55-ci-base.sh key|files|build|check" ;;
esac
