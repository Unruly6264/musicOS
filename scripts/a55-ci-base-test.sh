#!/usr/bin/env bash
#
# Tests scripts/a55-ci-base.sh as far as it goes without building: what changes
# the key of the base, what its check refuses, and that a55-image.yml uses both
# as intended.  Works on a copy; needs neither Docker nor Buildroot.

set -uo pipefail

# shellcheck disable=SC1007 # CDPATH is meant to be empty
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
T=$(mktemp -d "${TMPDIR:-/tmp}/a55-base-test.XXXXXX") || exit 2
trap 'rm -rf "${T:?}"' EXIT
passed=0 failed=0
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAIL  $*"; }
check() { local l=$1; shift; if "$@"; then ok; else bad "$l"; fi; }

# --- the key ------------------------------------------------------------------
C=$T/copy
mkdir -p "$C/scripts" "$C/.github" "$C/player"
cp -R "$ROOT/br2-external" "$C/br2-external"
cp -R "$ROOT/.github/docker" "$ROOT/.github/workflows" "$C/.github/"
cp "$ROOT/scripts/a55-ci-base.sh" "$ROOT/scripts/buildroot.sh" "$C/scripts/"
echo 'int x;' >"$C/player/x.c"
key() { bash "$C/scripts/a55-ci-base.sh" key 2>"$T/err"; }
KEY=$(key)
check "the key has the expected form" grep -qxE 'a55-base-[0-9a-f]{64}' <<<"$KEY"
check "the same files, the same key" [ "$(key)" = "$KEY" ]
check "a copy in another folder has the key of the original" [ "$("$ROOT/scripts/a55-ci-base.sh" key)" = "$KEY" ]
check "the language of the computer does not matter" [ "$(LC_ALL=pl_PL.UTF-8 key 2>/dev/null)" = "$KEY" ]

touched() { # touched changes|keeps <file>: one more line in it, or a new file
	local had=0 now
	mkdir -p "$(dirname "$C/$2")"
	[ ! -e "$C/$2" ] || { had=1; cp -p "$C/$2" "$T/saved"; }
	echo '# one more line' >>"$C/$2"
	now=$(key)
	case $1 in
	changes) check "$2 changes the key" [ -n "$now" -a "$now" != "$KEY" ] ;;
	keeps) check "$2 keeps the key" [ "$now" = "$KEY" ] ;;
	esac
	if [ $had = 1 ]; then cp -p "$T/saved" "$C/$2"; else rm "${C:?}/${2:?}"; fi
	[ "$(key)" = "$KEY" ] || { bad "$2: test did not put it back"; exit 1; }
}
"$ROOT/scripts/a55-ci-base.sh" files >"$T/files"
while IFS= read -r f; do touched changes "$f"; done <"$T/files"
for f in br2-external/patches/bluez5_utils/0002-new.patch br2-external/patches/ffmpeg/0001-new.patch \
	br2-external/package/new/new.mk; do touched changes "$f"; done
for f in .github/workflows/a55-image.yml .github/workflows/nw-a55.yml .github/workflows/rootfs.yml \
	br2-external/package/musicos-player/musicos-player.mk br2-external/package/musicos-webd/musicos-webd.mk \
	br2-external/package/musicos-player/new.patch \
	br2-external/board/musicos/post-build.sh br2-external/board/musicos/rootfs-overlay/etc/new \
	player/x.c scripts/a55-ci-image.sh; do touched keeps "$f"; done

mv "$C/br2-external/patches/bluez5_utils" "$C/br2-external/patches/bluez5"
check "a renamed folder of patches changes the key" [ "$(key)" != "$KEY" ]
mv "$C/br2-external/patches/bluez5" "$C/br2-external/patches/bluez5_utils"
for f in br2-external/configs/musicos_defconfig .github/docker/br2-base.Dockerfile br2-external/patches; do
	mv "$C/$f" "$T/gone"
	out=$(key); rc=$?
	check "without $f: an error and no key" [ $rc -ne 0 -a -z "$out" ]
	mv "$T/gone" "$C/$f"
done

# What the authors rebuild their base for has to change ours too.
not_in_files() { ! grep -q "^$1" "$T/files"; }
sed -n '/^ *paths:/,/^ *workflow_dispatch/s/^ *- .\(.*\).$/\1/p' "$ROOT/.github/workflows/rootfs-base.yml" >"$T/paths"
check "paths found in rootfs-base.yml" [ "$(wc -l <"$T/paths")" -ge 11 ]
while IFS= read -r p; do
	case $p in
	!*) d=${p#!}; check "left out as in rootfs-base.yml: $d" not_in_files "${d%\*\*}" ;;
	*'/**') check "in the key as in rootfs-base.yml: $p" grep -q "^${p%\*\*}" "$T/files" ;;
	*) check "in the key as in rootfs-base.yml: $p" grep -qxF "$p" "$T/files" ;;
	esac
done <"$T/paths"

# --- what the check refuses ------------------------------------------------------
B=$T/base
R=$B/out/target/usr
export A55_BASE_TREE=$B
VERSION=$(tr -d '[:space:]' <"$C/br2-external/board/musicos/buildroot-version")
base() { # a tree that passes, made of stand-ins
	rm -rf "${B:?}"
	mkdir -p "$B/buildroot-$VERSION" "$B/out/host/bin" "$B/out/host/sysroot/usr/lib" "$B/out/target/bin" \
		"$B/out/target/usr/bin" "$B/out/target/usr/lib"
	ln -s host/sysroot "$B/out/staging"
	printf 'key=%s\nbuilt=2026-12-30T12:00:00Z\n' "$KEY" >"$B/a55-base-info"
	printf '#!/bin/sh\necho 14\n' >"$B/out/host/bin/arm-buildroot-linux-gnueabihf-gcc"
	# shellcheck disable=SC2016 # for the stand-in
	printf '#!/bin/sh\ntail -n +2 "$2"\n' >"$B/out/host/bin/arm-buildroot-linux-gnueabihf-readelf"
	echo x >"$B/out/target/bin/busybox"
	chmod +x "$B/out/host/bin"/* "$B/out/target/bin/busybox"
	printf '\177ELF\nNEEDED libasound.so.2\n' >"$B/out/target/usr/bin/bluealsa"
	printf '\177ELF\nNEEDED libavutil.so.59\n' >"$B/out/target/usr/lib/libavcodec.so.61"
	printf 'BR2_arm=y\nBR2_PACKAGE_FFMPEG=y\n# BR2_PACKAGE_FFMPEG_GPL is not set\n' >"$B/out/.config"
	# Buildroot itself, as far as check-config needs it.
	mkdir -p "$T/bin"
	# shellcheck disable=SC2016
	printf '#!/bin/sh\nfor a; do case $a in O=*) o=${a#O=} ;; esac; done\n[ ! -e "%s" ] || exit 2\ncp "%s" "$o/.config"\n' \
		"$T/make-fails" "$T/options" >"$T/bin/make"
	chmod +x "$T/bin/make"
	cp "$B/out/.config" "$T/options"; rm -f "${T:?}/make-fails"
}
tree() { PATH="$T/bin:$PATH" bash "$C/scripts/a55-ci-base.sh" "check-$1" >"$T/out" 2>&1; }
accepted() { if tree "$1"; then ok; else bad "$2: refused: $(tail -n 1 "$T/out")"; fi; }
refused() { # refused tree|config <label> <words of the reason>
	if tree "$1"; then bad "$2: accepted"
	elif grep -q "a55-ci-base.sh: .*$3" "$T/out"; then ok
	else bad "$2: other reason: $(tail -n 1 "$T/out")"; fi
}
base; accepted tree "a good base"; accepted config "the same options"
base; sed -i.bak 's/^key=a55-base-./key=a55-base-x/' "$B/a55-base-info"; refused tree "another key" "base of another tree"
base; sed -i.bak '/^key=/d' "$B/a55-base-info"; refused tree "no key" "base of another tree"
base; sed -i.bak '/^built=/d' "$B/a55-base-info"; refused tree "no date" "no date"
base; rm "${B:?}/a55-base-info"; refused tree "no information" "not a base"
base; rmdir "${B:?}/buildroot-$VERSION"; refused tree "no Buildroot" "no .*/buildroot-"
base; rm "${B:?}/out/target/bin/busybox"; refused tree "no busybox" "no busybox"
base; printf '#!/bin/sh\nexit 1\n' >"$B/out/host/bin/arm-buildroot-linux-gnueabihf-gcc"; refused tree "a compiler that fails" "compiler"
base; rm "${B:?}/out/.config"; refused tree "no options" "config is missing"
for o in FDK_AAC MUSICOS_BLUEZ_ALSA_AAC FFMPEG_NONFREE FFMPEG_GPL MALI_BLOB SONY_ADBD; do
	base; echo "BR2_PACKAGE_$o=y" >>"$B/out/.config"; refused tree "$o" "option that must not be on"
done
base; echo x >"$R/lib/libfdk-aac.so.2"; refused tree "fdk-aac in the system" "fdk-aac in the base"
base; echo x >"$B/out/staging/usr/lib/libfdk-aac.a"; refused tree "fdk-aac for the compiler only" "fdk-aac in the base"
base; echo 'NEEDED libfdk-aac.so.2' >>"$R/bin/bluealsa"; refused tree "bluealsa with fdk-aac" "links fdk-aac"
base; echo 'NEEDED libfdk-aac.so.2' >>"$R/lib/libavcodec.so.61"; refused tree "libavcodec with fdk-aac" "links fdk-aac"
base; rm "${R:?}/bin/bluealsa"; refused tree "no bluealsa" "no .*bluealsa"
base; echo '#!/bin/sh' >"$R/bin/bluealsa"; refused tree "bluealsa is only a script" "no program among"
base; rm "${R:?}/lib/libavcodec.so.61"; refused tree "no libavcodec" "no .*libavcodec"
base; printf '#!/bin/sh\nexit 1\n' >"$B/out/host/bin/arm-buildroot-linux-gnueabihf-readelf"; refused tree "readelf fails" "readelf cannot"
base; echo 'BR2_PACKAGE_NEW=y' >>"$T/options"; refused config "one option more now" "options differ"
base; echo 'BR2_PACKAGE_OLD=y' >>"$B/out/.config"; refused config "one option less now" "options differ"
base; : >"$T/make-fails"; if tree config; then bad "make fails: accepted"; else ok; fi

# --- the workflow ------------------------------------------------------------------
Y=$ROOT/.github/workflows/a55-image.yml
grep -vE '^ *#' "$Y" >"$T/yml"
absent() { ! grep -nE "$1" "$T/yml"; }
check "workflow: contents: read and nothing else" \
	[ "$(sed -n '/^permissions:/,/^$/p' "$T/yml" | tr -d '\n')" = 'permissions:  contents: read' ]
check "workflow: no permission for a single job" [ "$(grep -c 'permissions:' "$T/yml")" = 1 ]
check "workflow: nothing uploaded or published" absent 'upload-artifact|ghcr\.io|docker push|gh release|docker/login'
check "workflow: actions found" [ "$(grep -c 'uses:' "$T/yml")" -ge 6 ]
check "workflow: every action pinned to a commit" \
	[ "$(grep -c 'uses:' "$T/yml")" = "$(grep -cE 'uses: [^@ ]+@[0-9a-f]{40}( |$)' "$T/yml")" ]
# shellcheck disable=SC2016 # words of the workflow
check "workflow: the key comes from the script" grep -qF 'key=$(scripts/a55-ci-base.sh key)' "$T/yml"
# Only the downloaded sources may be similar.
check "workflow: restore-keys only for the sources" \
	[ "$(grep 'restore-keys:' "$T/yml")" = '          restore-keys: a55-sources-' ]
check "workflow: nothing cached but the base and the sources" \
	[ "$(sed -n 's/^ *path: *//p' "$T/yml" | LC_ALL=C sort -u | tr '\n' ' ')" = 'build/a55-base | ' ]
check "workflow: not cancelled by the next push" grep -qx '  cancel-in-progress: false' "$T/yml"
line() { grep -n -- "- name: $1\$" "$T/yml" | cut -d: -f1; }
check "workflow: the base is saved after its check" [ "$(line 'Build and check the base')" -lt "$(line 'Save the base')" ]
check "workflow: the base is saved before the sources" [ "$(line 'Save the base')" -lt "$(line 'Save downloaded sources')" ]
# A push that changes the key has to start the workflow.
sed -n "/^    paths:/,/^\$/s/^ *- '\(.*\)'\$/\1/p" "$Y" >"$T/starts"
while IFS= read -r f; do
	hit=0
	while IFS= read -r p; do
		case $p in
		*'/**') case $f in "${p%\*\*}"*) hit=1 ;; esac ;;
		"$f") hit=1 ;;
		esac
	done <"$T/starts"
	check "workflow: starts for $f" [ $hit = 1 ]
done <"$T/files"

echo "a55-ci-base-test: $passed passed, $failed failed"
[ $failed -eq 0 ]
