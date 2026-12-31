#!/usr/bin/env bash
#
# Tests scripts/a55-ci-base.sh and a55-ci-base-check.sh as far as it goes without
# building: what changes the key of the base, what the check refuses, that a base
# is never used unchecked, and that a55-image.yml uses both as intended.  Works on
# a copy; needs neither Docker nor Buildroot.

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
cp "$ROOT/scripts/a55-ci-base.sh" "$ROOT/scripts/a55-ci-base-check.sh" "$C/scripts/"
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
	player/x.c scripts/a55-ci-base-check.sh scripts/a55-ci-image.sh; do touched keeps "$f"; done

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
SYS=$B/out/host/arm-buildroot-linux-gnueabihf/sysroot
export A55_BASE_TREE=$B A55_BASE_PKG=$T/pkg
VERSION=$(tr -d '[:space:]' <"$C/br2-external/board/musicos/buildroot-version")
mkdir -p "$T/bin"
printf 'BR2_arm=y\nBR2_PACKAGE_FFMPEG=y\n# BR2_PACKAGE_FFMPEG_GPL is not set\n' >"$T/good-options"

# What Buildroot leaves when the packages are built one by one, as seen in
# 2026.02.3.  There is no out/staging: only staging-finalize makes that link, and
# the first real base failed because this stand-in had it.  No images either, and
# no build/packages-file-list.txt.
cat >"$T/bin/fill" <<'EOS'
#!/bin/sh
o=$1 x=arm-buildroot-linux-gnueabihf
mkdir -p "$o/host/bin" "$o/host/$x/sysroot/usr/lib" "$o/target/bin" "$o/target/usr/bin" "$o/target/usr/lib" \
	"$o/build/busybox-1.37.0/libbb" "$o/build/buildroot-config"
printf '#!/bin/sh\necho 14\n' >"$o/host/bin/toolchain-wrapper"
ln -s toolchain-wrapper "$o/host/bin/$x-gcc"
printf '#!/bin/sh\ntail -n +2 "$2"\n' >"$o/host/bin/$x-readelf"
echo x >"$o/target/bin/busybox"
chmod +x "$o/host/bin"/* "$o/target/bin/busybox"
for f in bluealsa bluealsa-aplay bluealsa-cli; do printf '\177ELF\nNEEDED libasound.so.2\n' >"$o/target/usr/bin/$f"; done
printf '\177ELF\nNEEDED libavutil.so.59\n' >"$o/target/usr/lib/libavcodec.so.61.19.101"
ln -s libavcodec.so.61.19.101 "$o/target/usr/lib/libavcodec.so.61"
ln -s libavcodec.so.61.19.101 "$o/target/usr/lib/libavcodec.so"
for f in .stamp_built .files-list.txt .config libbb/x.c Makefile; do echo x >"$o/build/busybox-1.37.0/$f"; done
echo x >"$o/build/buildroot-config/auto.conf"
EOS
# Buildroot itself, as far as the two scripts call it.
cat >"$T/bin/make" <<EOS
#!/bin/sh
for a; do case \$a in O=*) o=\${a#O=} ;; esac; done
mkdir -p "\$o"
case " \$* " in
*" musicos_defconfig "*) [ ! -e "$T/make-fails" ] || exit 2; cp "$T/options" "\$o/.config" ;;
*" show-targets "*) echo "toolchain busybox ffmpeg musicos-bluez-alsa musicos-player musicos-webd rootfs-ext2" ;;
*" legal-info "*) [ ! -e "$T/legal-fails" ] || exit 2; mkdir -p "\$o/legal-info/licenses/busybox"; echo x >"\$o/legal-info/manifest.csv" ;;
*" busybox "*) case " \$* " in *" musicos-player "*|*" rootfs-ext2 "*) exit 3 ;; esac
	echo x >"$T/dl/busybox.tar.bz2"; [ ! -e "$T/build-fails" ] || exit 2; fill "\$o" ;;
*) echo "make: unexpected: \$*" >&2; exit 4 ;;
esac
EOS
cat >"$T/bin/zstd" <<'EOS'
#!/bin/sh
case " $* " in
*" -d "*) for f; do :; done; cat "$f" ;;
*) while [ "$1" != -o ]; do shift; done; cat >"$2" ;;
esac
EOS
printf '#!/bin/sh\necho "$*" >>"%s"\n' "$T/chowned" >"$T/bin/chown"
printf '#!/bin/sh\nexit 0\n' >"$T/bin/apt-get"
printf '#!/bin/sh\necho 2\n' >"$T/bin/nproc"
# shellcheck disable=SC2016 # for the stand-in
printf '#!/bin/sh\nmkdir -p "$BR_SRC" "$BUILD_DIR/tmp"\n' >"$C/scripts/buildroot.sh"
chmod +x "$T/bin"/* "$C/scripts/buildroot.sh"

base() { # a tree that passes, made of stand-ins
	rm -rf "${B:?}" "${T:?}"/*-fails
	mkdir -p "$B/buildroot-$VERSION" "$B/out"
	"$T/bin/fill" "$B/out"
	printf 'key=%s\nbuilt=2026-12-30T12:00:00Z\n' "$KEY" >"$B/a55-base-info"
	cp "$T/good-options" "$B/out/.config"
	cp "$T/good-options" "$T/options"
}
run() { # run <script> <command>
	PATH="$T/bin:$PATH" OWNER=1:1 COMMIT=0123 bash "$C/scripts/$1" "$2" >"$T/out" 2>&1
}
tree() { run a55-ci-base-check.sh "check-$1"; }
accepted() { if tree "$1"; then ok; else bad "$2: refused: $(tail -n 1 "$T/out")"; fi; }
not_run() { ! run "$@"; }
refused() { # refused tree|config <label> <words of the reason>
	if tree "$1"; then bad "$2: accepted"
	elif grep -q "a55-ci-base-check.sh: .*$3" "$T/out"; then ok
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
base; echo x >"$SYS/usr/lib/libfdk-aac.a"; refused tree "fdk-aac for the compiler only" "fdk-aac in the base"
base; echo x >"$SYS/usr/lib/libFDK-AAC.a"; refused tree "fdk-aac in capitals" "fdk-aac in the base"
base; rm -rf "${SYS:?}"; refused tree "no sysroot" "no .*/sysroot"
base; mv "$SYS" "$B/out/staging"; refused tree "a sysroot only as out/staging" "no .*/sysroot"
base; ln -s host/arm-buildroot-linux-gnueabihf/sysroot "$B/out/staging"; accepted tree "also with the link"
base; printf '#!/bin/sh\ncase "$*" in *fdk-aac*) exit 1 ;; esac\nexec %s "$@"\n' "$(command -v find)" >"$T/bin/find"; chmod +x "$T/bin/find"
refused tree "find fails" "cannot search"; rm "${T:?}/bin/find"
base; echo 'NEEDED libfdk-aac.so.2' >>"$R/bin/bluealsa"; refused tree "bluealsa with fdk-aac" "links fdk-aac"
base; echo 'NEEDED libfdk-aac.so.2' >>"$R/lib/libavcodec.so.61.19.101"; refused tree "libavcodec with fdk-aac" "links fdk-aac"
base; echo 'NEEDED libFDK-AAC.so.2' >>"$R/bin/bluealsa"; refused tree "bluealsa with fdk-aac in capitals" "links fdk-aac"
base; rm "${R:?}"/bin/bluealsa*; refused tree "no bluealsa" "no .*bluealsa"
base; rm "${R:?}"/bin/bluealsa?*; echo '#!/bin/sh' >"$R/bin/bluealsa"; refused tree "bluealsa is only a script" "no program among"
base; rm "${R:?}"/lib/libavcodec.so*; refused tree "no libavcodec" "no .*libavcodec"
base; printf '#!/bin/sh\nexit 1\n' >"$B/out/host/bin/arm-buildroot-linux-gnueabihf-readelf"; refused tree "readelf fails" "readelf cannot"
base; echo 'BR2_PACKAGE_NEW=y' >>"$T/options"; refused config "one option more now" "options differ"
base; echo 'BR2_PACKAGE_OLD=y' >>"$B/out/.config"; refused config "one option less now" "options differ"
base; : >"$T/make-fails"; refused config "make fails" "cannot make the options"

# --- from building to checking, with the same stand-ins ----------------------------
empty() { [ -d "$B" ] && [ -z "$(ls -A "$B")" ]; }
fresh() { # an empty container
	base; rm -rf "${B:?}" "${A55_BASE_PKG:?}" "${T:?}/dl" "${T:?}/chowned"; mkdir -p "$B" "$A55_BASE_PKG" "$T/dl"
}
packed() { fresh; run a55-ci-base.sh inside-build; }
taken() { grep -q '/dl /download$' "$T/chowned" 2>/dev/null; } # by the user the workflow runs as
check "a base is built and packed" packed
check "nothing but the finished file" [ "$(ls "$A55_BASE_PKG")" = base.tar.zst ]
check "the tree is cleared for the next step" empty
check "the downloads can be saved" taken
check "the packed base passes its check" run a55-ci-base-check.sh inside-check
check "it can be used now" test -x "$B/out/target/bin/busybox"
check "its description is there" grep -qx "key=$KEY" "$A55_BASE_PKG/info.txt"
check "the user of the workflow can read and replace it" grep -qxF "1:1 $A55_BASE_PKG/info.txt" "$T/chowned"
check "it says how legal-info went" grep -qx legal-info=ok "$A55_BASE_PKG/info.txt"
check "licenses are in the base" test -s "$R/share/licenses/buildroot/manifest.csv"
kept() { (cd "$B/out/build" && find . -type f | LC_ALL=C sort | tr '\n' ' '); }
check "stamps, lists and options stay, sources go" [ "$(kept)" = \
	"./buildroot-config/auto.conf ./busybox-1.37.0/.config ./busybox-1.37.0/.files-list.txt ./busybox-1.37.0/.stamp_built " ]

fresh; : >"$T/build-fails"
check "a build that fails is an error" not_run a55-ci-base.sh inside-build
check "it leaves no base" [ -z "$(ls "$A55_BASE_PKG")" ]
check "its downloads can be saved" taken
fresh; : >"$T/legal-fails"
check "legal-info fails: still a base" run a55-ci-base.sh inside-build
check "legal-info fails: it passes the check" run a55-ci-base-check.sh inside-check
check "legal-info fails: it is written down" grep -qx legal-info=failed "$A55_BASE_PKG/info.txt"
fresh; echo BR2_PACKAGE_FDK_AAC=y >>"$T/options"
check "a forbidden option stops the build" not_run a55-ci-base.sh inside-build
check "before anything is built" [ ! -e "$T/dl/busybox.tar.bz2" ]

# --- never used unchecked ------------------------------------------------------------
unusable() { # unusable <label> <words of the reason>: refused, and nothing left of it
	echo old >"$A55_BASE_PKG/info.txt"
	if run a55-ci-base-check.sh inside-check; then bad "$1: accepted"
	elif ! grep -q "$2" "$T/out"; then bad "$1: other reason: $(tail -n 1 "$T/out")"
	elif ! empty; then bad "$1: the tree can still be used"
	elif [ -e "$A55_BASE_PKG/info.txt" ]; then bad "$1: still described"
	else ok; fi
}
repack() { # repack <command>: the packed base after this change
	packed || bad "repack: no base"
	mkdir "$T/again"; tar -C "$T/again" -xf "$A55_BASE_PKG/base.tar.zst"
	(cd "$T/again" && eval "$1"); tar -C "$T/again" -cf "$A55_BASE_PKG/base.tar.zst" .
	rm -rf "${T:?}/again"
}
repack 'echo x >out/host/arm-buildroot-linux-gnueabihf/sysroot/usr/lib/libfdk-aac.a'; unusable "packed with fdk-aac" "fdk-aac in the base"
repack 'echo key=x >a55-base-info'; unusable "packed for another tree" "base of another tree"
repack 'echo BR2_PACKAGE_OLD=y >>out/.config'; unusable "packed with other options" "options differ"
packed; head -c 3000 "$A55_BASE_PKG/base.tar.zst" >"$T/cut"; cp "$T/cut" "$A55_BASE_PKG/base.tar.zst"; unusable "cut off" . # zstd itself, tar or the check: whoever sees it first
packed; rm "${A55_BASE_PKG:?}/base.tar.zst"; unusable "no file" "no .*base.tar.zst"
packed; echo x >"$B/old"
check "not unpacked over an older tree" not_run a55-ci-base-check.sh inside-check
rm -rf "${B:?}"
# Only the check unpacks it, whoever uses it.
readers=$(cd "$ROOT" && grep -rlE 'base\.tar\.zst' .github scripts br2-external | LC_ALL=C sort | tr '\n' ' ')
check "no other script knows the packed base: $readers" [ "$readers" = \
	"scripts/a55-ci-base-check.sh scripts/a55-ci-base-test.sh scripts/a55-ci-base.sh " ]
check "the builder does not unpack it" [ "$(grep -cE 'zstd.* -d|tar .*-x' "$ROOT/scripts/a55-ci-base.sh")" = 0 ]

# --- the workflow ------------------------------------------------------------------
Y=$ROOT/.github/workflows/a55-image.yml
grep -vE '^ *#' "$Y" >"$T/yml"
absent() { ! grep -nE "$1" "$T/yml"; }
check "workflow: contents: read and nothing else" \
	[ "$(sed -n '/^permissions:/,/^$/p' "$T/yml" | tr -d '\n')" = 'permissions:  contents: read' ]
check "workflow: no permission for a single job" [ "$(grep -c 'permissions:' "$T/yml")" = 1 ]
check "workflow: one upload, the reports (a55-ci-image-test.sh)" [ "$(grep -c 'upload-artifact' "$T/yml")" = 1 ]
check "workflow: nothing published" absent 'ghcr\.io|docker push|gh release|docker/login'
check "workflow: actions found" [ "$(grep -c 'uses:' "$T/yml")" -ge 6 ]
check "workflow: every action pinned to a commit" \
	[ "$(grep -c 'uses:' "$T/yml")" = "$(grep -cE 'uses: [^@ ]+@[0-9a-f]{40}( |$)' "$T/yml")" ]
# shellcheck disable=SC2016 # words of the workflow
check "workflow: the key comes from the script" grep -qF 'key=$(scripts/a55-ci-base.sh key)' "$T/yml"
# Only the downloaded sources may be similar.
check "workflow: restore-keys only for the sources" \
	[ "$(grep 'restore-keys:' "$T/yml")" = '          restore-keys: a55-sources-' ]
# The names of the two packages are those of a55-qemu.py, see a55-ci-image-test.sh.
check "workflow: nothing cached but the base, the sources and two packages" \
	[ "$(awk '/^      - name: / { on = 0 } /uses: actions\/cache/ { on = 1 } on' "$T/yml" | sed -n 's/^ *path: \([^|]\)/\1/p; s/^            //p' |
	LC_ALL=C sort -u | sed 's/_.*\.deb$/.deb/' | tr '\n' ' ')" = \
	'build/a55-base build/a55-debs/busybox-static.deb build/a55-debs/linux-image-6.12.117+deb13-armmp.deb build/dl build/download ' ]
check "workflow: not cancelled by the next push" grep -qx '  cancel-in-progress: false' "$T/yml"
line() { grep -n -- "- name: $1\$" "$T/yml" | cut -d: -f1; }
steps() { # steps <job>: the names of its steps
	awk -v job="  $1:" '/^  [a-z]+:$/ { on = $0 == job } on && sub(/^      - name: /, "")' "$T/yml"
}
step() { # step <name>: that step without its name
	awk -v name="      - name: $1" '/^      - name: / || /^  [a-z]/ { on = $0 == name; next } on && NF' "$T/yml"
}
after() { steps "$1" | grep -xA 1 "$2" | tail -n 1; }
check "workflow: the base is saved right after it was packed" [ "$(after base 'Build and pack the base')" = 'Save the base' ]
check "workflow: only looked for where it is built" \
	[ "$(step 'Look for the base' | grep -c 'lookup-only: true')" = 1 ]
check "workflow: used right after it was restored" [ "$(after image 'Restore the base')" = 'Build and check the image' ]
# That script begins with the check of the base, see a55-ci-image-test.sh.
check "workflow: only by the script that checks it" \
	[ "$(step 'Build and check the image' | sed -n 's/^        run: //p')" = 'scripts/a55-ci-image.sh build' ]
check "workflow: no base is an error" [ "$(step 'Restore the base' | grep -c 'fail-on-cache-miss: true')" = 1 ]
# Steps without a condition do not run after one that failed.  The reports are
# kept all the same.
check "workflow: only the last two steps of that job have a condition" \
	[ "$(sed -n '/^  image:/,$p' "$T/yml" | grep -E '^ *(- )?(if|continue-on-error):')" = \
	"        if: \${{ always() && steps.qemu.outcome != 'skipped' && steps.debs.outputs.cache-hit != 'true' }}
        if: \${{ always() && steps.image.outcome != 'skipped' }}" ]
check "workflow: they are the packages of Debian and the reports" \
	[ "$(steps image | tail -n 2 | tr '\n' ',')" = 'Save the packages of Debian,Keep the reports,' ]
check "workflow: no error is ignored" absent 'continue-on-error'
check "workflow: the packed base is looked for, saved and restored" \
	[ "$(grep -c 'path: build/a55-base$' "$T/yml")" = 3 ]
check "workflow: does not read it itself" absent 'base\.tar\.zst'
save=$(step 'Save downloaded sources')
check "workflow: sources are saved also when the build fails" grep -qxF \
	"        if: \${{ always() && steps.build.outcome != '' && steps.build.outcome != 'skipped' }}" <<<"$save"
check "workflow: that is the step that builds" grep -qx '        id: build' <<<"$(step 'Build and pack the base')"
# shellcheck disable=SC2016 # words of the workflow
check "workflow: a half-finished lot of sources can be completed" grep -qF 'github.run_id }}-${{ github.run_attempt }}' <<<"$save"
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
done < <(cat "$T/files"; echo scripts/a55-ci-base-check.sh)

echo "a55-ci-base-test: $passed passed, $failed failed"
[ $failed -eq 0 ]
