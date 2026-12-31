#!/bin/sh
#
# Checks that the device profile (zx300a, wm1a, a55) is selected explicitly
# and consistently.  Needs make and a C compiler, no toolchain or Buildroot.
#
#   scripts/device-profile-test.sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
MAKE=${MAKE:-make}
mkdir -p "$ROOT/.tmp"
T=$(mktemp -d "$ROOT/.tmp/profile-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
unset DEVICE MUSICOS_DEVICE MUSICOS_BUILD_INFO

pass=0 fail=0
check() { # check <label> <command...>
	label=$1; shift
	if "$@"; then pass=$((pass + 1)); printf 'ok    %s\n' "$label"
	else fail=$((fail + 1)); printf 'FAIL  %s\n' "$label"; fi
}
not() { ! "$@"; }

# --- player/Makefile ------------------------------------------------------
printf 'include Makefile\nprint-%%: ; @echo $($*)\n' >"$T/print.mk"
var() { # var <device> <variable>
	"$MAKE" -s --no-print-directory -C "$ROOT/player" -f "$T/print.mk" \
		DEVICE="$1" "print-$2" 2>/dev/null | tail -n 1
}
has() { case " $(var "$1" "$2") " in *" $3 "*) return 0 ;; esac; return 1; }
is()  { [ "$(var "$1" "$2")" = "$3" ]; }

check "make rejects an unknown device" not "$MAKE" -s -C "$ROOT/player" DEVICE=a-55 -n clean 2>/dev/null
check "make rejects an empty device"   not "$MAKE" -s -C "$ROOT/player" DEVICE= -n clean 2>/dev/null

check "a55: 800 px panel"              is a55 PANEL_H 800
check "a55: own model macro"           has a55 CFLAGS -DMUSICOS_DEVICE_A55
check "a55: not built as ZX300A"       not has a55 CFLAGS -DMUSICOS_DEVICE_ZX300A
for v in CFLAGS HOST_CFLAGS WASM_FLAGS; do
	check "a55: no 4.4 mm in $v"       has a55 $v -DMUSICOS_FEATURE_BALANCED=0
	check "zx300a: 4.4 mm kept in $v"  not has zx300a $v -DMUSICOS_FEATURE_BALANCED=0
	check "a55: no high gain in $v"    has a55 $v -DMUSICOS_FEATURE_HIGH_GAIN=0
	check "zx300a: high gain kept in $v" not has zx300a $v -DMUSICOS_FEATURE_HIGH_GAIN=0
done
# Which entries that hides is checked on the real pages: make wireless-ui-test.
for v in CFLAGS HOST_CFLAGS WASM_FLAGS CLASSIC_CFLAGS CLASSIC_DEV_CFLAGS; do
	check "a55: no wireless UI in $v"  has a55 $v -DMUSICOS_FEATURE_WIRELESS=0
	check "a55: no EQ UI in $v"        has a55 $v -DMUSICOS_FEATURE_EQ=0
	check "a55: strict USB storage in $v" has a55 $v -DMUSICOS_FEATURE_UMS_STRICT=1
	for d in zx300a wm1a; do
		check "$d: USB storage as before in $v" not has $d $v -DMUSICOS_FEATURE_UMS_STRICT=1
		check "$d: wireless UI kept in $v" not has $d $v -DMUSICOS_FEATURE_WIRELESS=0
		check "$d: EQ UI kept in $v"   not has $d $v -DMUSICOS_FEATURE_EQ=0
	done
done
check "a55: separate build dirs"       is a55 BUILD build-a55
check "a55: separate host dir"         is a55 HOST_BUILD build-host-a55
check "a55: separate wasm dir"         is a55 WASM_BUILD build-wasm-a55

# The existing devices keep their profile and directories.
check "zx300a: model macro"            has zx300a CFLAGS -DMUSICOS_DEVICE_ZX300A
check "zx300a: build dir"              is zx300a BUILD build
check "zx300a: host dir"               is zx300a HOST_BUILD build-host
check "zx300a: wasm output"            is zx300a WASM_DIST dist
check "wm1a: model macro"              has wm1a CFLAGS -DMUSICOS_DEVICE_WM1A
check "wm1a: 854 px panel"             is wm1a PANEL_H 854
check "wm1a: build dir"                is wm1a BUILD build-wm1a
check "wm1a: host binary"              is wm1a HOST_BIN musicos-player-host-wm1a

# --- scripts/buildroot.sh -------------------------------------------------
br() { "$ROOT/scripts/buildroot.sh" "$@" >"$T/log" 2>&1; }
export BUILD_DIR="$T/build" JOBS=1
br_rejects() { rc=0; br "$@" || rc=$?; [ "$rc" -eq 2 ]; }
check "buildroot.sh accepts a55"       br a55 help
bad_env() { DEVICE=a-55 br_rejects help; }
check "buildroot.sh rejects a typo"    bad_env
clash() { DEVICE=zx300a br_rejects a55 help; }
check "buildroot.sh rejects a conflicting device" clash

# --- post-build.sh, against a fake target tree ----------------------------
PROGRAMS=$ROOT/scripts/a55-packaged-programs.txt # of the packages, each where it belongs
SOUND="usr/bin/aplay usr/bin/arecord usr/bin/amixer usr/bin/alsamixer usr/sbin/alsactl usr/bin/speaker-test
	usr/bin/aserver usr/bin/bluealsa-aplay usr/bin/mpg123 usr/bin/out123"
ISSUE=$(sed -n 's/^BR2_TARGET_GENERIC_ISSUE="\(.*\)"$/\1/p' "$ROOT/br2-external/configs/musicos_defconfig")
OVERLAY=$ROOT/br2-external/board/musicos/rootfs-overlay
RADIO="S34wmt S35bt S36wifi S40bluetoothd S40btaddr S41bluealsa S89eq"
# What the packages of musicos_defconfig put next to those of the overlay, read
# from Buildroot 2026.02.3.
PACKAGED="rcK S01seedrng S01syslogd S02klogd S02sysctl S11modules S30dbus-daemon S40bluetoothd S40network S50crond S50dropbear"
fake_target() {
	rm -rf "$T/target"
	mkdir -p "$T/target/usr/bin" "$T/target/usr/lib/musicos/wifi" "$T/target/usr/lib/locale" "$T/target/bin" \
		"$T/target/sbin" "$T/target/lib"
	(
		set -f # busybox has a program [
		grep -v '^#' "$PROGRAMS" | while read -r _ folder names; do
			mkdir -p "$T/target/$folder"
			cd "$T/target/$folder"
			for f in $names; do echo fake >"$f"; done
			chmod +x $names
		done
	)
	cp -R "$ROOT/br2-external/board/musicos/rootfs-overlay/etc" "$T/target/etc"
	cp -R "$ROOT/br2-external/board/musicos/rootfs-overlay/usr/." "$T/target/usr"
	echo "$ISSUE" >"$T/target/etc/issue"
	for f in usr/bin/musicos-eq-stock etc/init.d/rcS lib/ld-linux-armhf.so.3 \
		usr/lib/musicos/cxd3778gf_tone_apply.ko usr/lib/musicos/wifi/wlan_mt.ko \
		usr/lib/locale/locale-archive; do
		echo fake >"$T/target/$f"
		chmod +x "$T/target/$f"
	done
	for f in $PACKAGED; do echo fake >"$T/target/etc/init.d/$f"; chmod +x "$T/target/etc/init.d/$f"; done
}
post_build() { # post_build <device>
	fake_target
	DEVICE=$1 "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1
}
runs_before() { # runs_before SERVICE SERVICE: likewise
	for l in C en_US.UTF-8; do
		[ "$(cd "$T/target/etc/init.d" && export LC_ALL=$l && printf '%s\n' S??* | grep -xA 1 "$1" | tail -n 1)" = "$2" ] || return 1
	done
}
release() { grep -qx "$1" "$T/target/etc/musicos-release"; }
first_service() { # as rcS sorts them, whatever the language
	for l in C en_US.UTF-8; do
		[ "$(cd "$T/target/etc/init.d" && export LC_ALL=$l && set -- S??* && echo "$1")" = "$1" ] || return 1
	done
}
greeting() { [ "$(cat "$T/target/etc/issue")" = "$1" ]; }
all_radio() { for s in $RADIO; do [ -e "$T/target/etc/init.d/$s" ] || return 1; done; }
unused() { [ -e "$T/target/sbin/fsck.ext4" ] && [ -e "$T/target/usr/lib/locale/locale-archive" ]; }
no_unused() { [ ! -e "$T/target/sbin/fsck.ext4" ] && [ ! -e "$T/target/usr/lib/locale/locale-archive" ]; }
no_radio()  { for s in $RADIO; do [ ! -e "$T/target/etc/init.d/$s" ] || return 1; done; }

for d in zx300a wm1a; do
	check "$d: post-build passes"      post_build $d
	check "$d: device recorded"        release "device=$d"
	check "$d: no word about installing" not grep -q install= "$T/target/etc/musicos-release"
	check "$d: radio services kept"    all_radio
	check "$d: fsck.ext4 and the languages kept" unused
	all_sound() { for f in $SOUND; do [ -x "$T/target/$f" ] || return 1; done; }
	check "$d: sound programs kept"    all_sound
	check "$d: takes its volume table as before" cmp "$OVERLAY/etc/init.d/S17dac" "$T/target/etc/init.d/S17dac"
	check "$d: greeting as Buildroot wrote it" greeting "musicOS (NW-ZX300A)"
	check "$d: no trial start"         not test -e "$T/target/etc/init.d/S00a55-trial"
	check "$d: no log of the start"    not test -e "$T/target/etc/init.d/S00b-a55log"
done
# The check itself has to stop it, not the one of the volume tables further down.
stopped() { grep -qx "post-build: rootfs sanity check failed" "$T/log" && ! grep -q BLOCKED "$T/log"; }
without() { # without DEVICE FILE: post-build says that it is missing
	fake_target; rm "$T/target/$2"
	! DEVICE=$1 "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1 && grep -qx "post-build: missing /$2" "$T/log" && stopped
}
for d in zx300a wm1a; do check "$d: aplay is required" without $d usr/bin/aplay; done
stale() { # stale DEVICE SERVICE: a target tree that an a55 build has used
	fake_target; echo stale >"$T/target/etc/init.d/$2"
	DEVICE=$1 "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1 &&
		[ ! -e "$T/target/etc/init.d/$2" ]
}
for d in zx300a wm1a; do
	check "$d: leftover trial start removed" stale $d S00a55-trial
	check "$d: leftover log of the start removed" stale $d S00b-a55log
done
check "unknown device: post-build fails" not post_build a-55

# The lists of approved volume tables, wrong ones in a copy of what post-build.sh needs.
BOARD=br2-external/board/musicos SERVICE=$T/tree/br2-external/board/musicos/a55/S17dac GUARD=$T/tree/player/daemon/audio/dac_guard.c
tree() { # tree DEVICE COMMAND...: post-build.sh there, after COMMAND
	rm -rf "$T/tree"; mkdir -p "$T/tree/$BOARD" "$T/tree/scripts" "${GUARD%/*}"
	cp -R "$ROOT/$BOARD/." "$T/tree/$BOARD"
	cp "$ROOT/scripts/dac-table-test.py" "$T/tree/scripts"
	cp "$ROOT/player/daemon/audio/dac_guard.c" "$GUARD"
	fake_target; d=$1; shift; "$@"
	DEVICE=$d "$T/tree/$BOARD/post-build.sh" "$T/target" >"$T/log" 2>&1
}
script_list() { # script_list NAME [SUM]: this list of S17dac has only SUM, or nothing
	awk -v n="$1" -v sum="${2-}" '$0 == n "=\"" { print; if (sum) print sum; skip = 1; next } $0 == "\"" { skip = 0 } !skip' "$SERVICE" >"$T/list"
	! cmp -s "$T/list" "$SERVICE" && cat "$T/list" >"$SERVICE"
}
guard_list() { # guard_list NAME: this list of dac_guard.c is empty
	awk -v n="DAC_GUARD_$1" '$2 == n { print "#define " n " { { 0 } }"; skip = 1 } !skip { print } !/\\$/ { skip = 0 }' "$GUARD" >"$T/list"
	! cmp -s "$T/list" "$GUARD" && cat "$T/list" >"$GUARD"
}
both_lists() { script_list "$1" && guard_list "$1"; }
blocked() { # blocked REASON COMMAND...
	why=$1; shift
	! tree a55 "$@" && grep -q '^post-build: a55: BLOCKED, wrong lists' "$T/log" && grep -q "^dac-table-test: lists: $why" "$T/log" &&
		! grep -q 'rootfs .* ready$' "$T/log"
}
check "a55: the copy itself passes"    tree a55 true
for l in OVT_SUMS TCT_SUMS; do
	check "a55: blocked, $l empty in S17dac" blocked different script_list $l
	check "a55: blocked, $l empty in dac_guard.c" blocked different guard_list $l
	check "a55: blocked, $l empty in both" blocked "$l: 0 tables" both_lists $l
	check "a55: blocked, another table in $l" blocked different script_list $l "$(printf '%064d' 7)"
done
check "a55: blocked if the lists cannot be compared" not tree a55 rm "$T/tree/scripts/dac-table-test.py"
check "a55: blocked for that reason"   grep -q '^post-build: a55: BLOCKED, wrong lists' "$T/log"
for d in zx300a wm1a; do check "$d: does not depend on these lists" tree $d both_lists OVT_SUMS; done

check "a55: post-build passes"         post_build a55
check "a55: post-build says so"        grep -q '^post-build: musicOS rootfs .* ready$' "$T/log"
check "a55: device recorded"           release "device=a55"
check "a55: board recorded"            release "board=NW-A55 (MT8590)"
# Not to be put on a player: one line device= and one install= in the image and in
# the manifest, also when the target tree is used again.
entries() { # entries FILE DEVICE [yes|no]: exactly these
	[ "$(grep -E '(device|install)=' "$1")" = "device=$2${3:+
install=$3}" ]
}
marked() { # marked DEVICE [yes|no]
	rm -f "$T/info"
	for again in 1 2; do
		DEVICE=$1 MUSICOS_BUILD_INFO=$T/info "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1 &&
			entries "$T/target/etc/musicos-release" "$@" && entries "$T/info" "$@" || return 1
	done
}
allowed() { fake_target; (export MUSICOS_A55_INSTALL="$1"; shift; marked "$@"); }
refused() { # refused VALUE
	fake_target
	! MUSICOS_A55_INSTALL=$1 DEVICE=a55 "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1 &&
		grep -q '^post-build: MUSICOS_A55_INSTALL must be yes or no' "$T/log"
}
check "a55: not to be installed"       marked a55 no
check "a55: the same with an empty variable" allowed "" a55 no
check "a55: to be installed only if asked for" allowed yes a55 yes
for v in 1 YES "yes no"; do check "a55: MUSICOS_A55_INSTALL=$v is an error" refused "$v"; done
for d in zx300a wm1a; do check "$d: the variable changes nothing" allowed yes $d; done
nobody_asks() { # only post-build.sh, this test and its deliberate mistakes know the name
	[ "$(cd "$ROOT" && grep -rlF MUSICOS_A55_INSTALL .github br2-external scripts initramfs tools --exclude-dir=__pycache__ | LC_ALL=C sort | tr '\n' ' ')" = \
		"br2-external/board/musicos/post-build.sh scripts/device-profile-test.sh scripts/mutations.py " ]
}
check "a55: no workflow or script asks for it" nobody_asks
post_build a55
check "a55: radio and EQ services gone" no_radio
check "a55: greeting with its own name" greeting "musicOS (NW-A55)"
check "a55: no fsck.ext4, no languages" no_unused
check "a55: e2fsck and mkfs.ext4 stay"  test -x "$T/target/sbin/e2fsck" -a -x "$T/target/sbin/mkfs.ext4"
check "a55: other services kept"       test -x "$T/target/etc/init.d/S90musicosd"
check "a55: trial start is the first service" first_service S00a55-trial
check "a55: trial start is executable" test -x "$T/target/etc/init.d/S00a55-trial"
check "a55: log of the start comes right after it" runs_before S00a55-trial S00b-a55log
check "a55: log of the start before S00musicos" runs_before S00b-a55log S00musicos
check "a55: log of the start is executable" test -x "$T/target/etc/init.d/S00b-a55log"
check "a55: its own S17dac"            cmp "$ROOT/br2-external/board/musicos/a55/S17dac" "$T/target/etc/init.d/S17dac"
check "a55: its S17dac is executable"  test -x "$T/target/etc/init.d/S17dac"
# Whoever plays past dac_guard.c could be far too loud.
NAMES='aplay|arecord|amixer|alsamixer|alsactl|alsaloop|alsaucm|aserver|speaker-test|bluealsa-aplay|mpg123|out123|tinyplay|tinymix'
no_sound() { ! find "$T/target" | grep -E "/($NAMES)\$"; }
check "a55: no sound programs"         no_sound
callers() { # callers PATH...: files that name such a program outside a comment
	grep -rnE "(^|[^A-Za-z0-9_-])($NAMES)([^A-Za-z0-9_-]|\$)" "$@" |
		grep -vE '^[^:]*:[0-9]*:[[:space:]]*(#|//|/?\*)' | cut -d: -f1 | sort -u
}
no_caller() { [ -z "$(callers "$T/target" "$ROOT/initramfs/root-a55")" ] || { callers "$T/target" "$ROOT/initramfs/root-a55"; return 1; }; }
check "a55: no script of the image calls one" no_caller
printf '#!/bin/sh\n# aplay\n[ -x /usr/bin/aplay ] && amixer -c 0 sset Master 1\n' >"$T/target/usr/bin/caller"
check "a55: a script that calls one would be noticed" not no_caller >/dev/null
rm "$T/target/usr/bin/caller"
# The daemon itself: scripts/dac-source-check.py, which sees what #if leaves out.
only_daemon() {
	# page_licenses.c only shows the names.
	[ "$(cd "$ROOT" && callers player/daemon player/frontends player/platform player/airplayd player/shared player/sdk bootui webd/src |
		grep -v /page_licenses.c)" = player/daemon/audio/out_alsa.c ]
}
check "nobody but out_alsa.c calls one" only_daemon
sound_left() { # one that a package puts somewhere else
	fake_target; mkdir -p "$T/target/usr/libexec"; echo fake >"$T/target/usr/libexec/aplay"
	! DEVICE=a55 "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1 && grep -q "sound program in the image: .*/usr/libexec/aplay" "$T/log" && stopped
}
check "a55: a sound program left over is an error" sound_left
# Services: only those of a55/services, whichever package brings another one.
service_left() { # service_left DEVICE NAME [LINK]
	fake_target
	if [ $# = 3 ]; then ln -s "$3" "$T/target/etc/init.d/$2"; else mkdir -p "$(dirname "$T/target/etc/init.d/$2")"; echo fake >"$T/target/etc/init.d/$2"; fi
	DEVICE=$1 "$ROOT/br2-external/board/musicos/post-build.sh" "$T/target" >"$T/log" 2>&1
}
stops() { ! service_left a55 "$@" && grep -q "^post-build: a55: not in a55/services:.* $1\( \|\$\)" "$T/log" && stopped; }
for s in S50telnet S41ifplugd S99new S05avahi-setup.sh S30dbus K01x .hidden S99new/rcS; do
	check "a55: $s stops the build"    stops $s
	for d in zx300a wm1a; do check "$d: $s does not" service_left $d $s; done
done
check "a55: a link as a service stops the build" stops S99new S92usb
only_known() {
	[ "$(ls -A "$T/target/etc/init.d" | LC_ALL=C sort)" = "$(grep -v '^#' "$ROOT/$BOARD/a55/services" | grep . | LC_ALL=C sort)" ]
}
post_build a55
check "a55: the list and the image are the same" only_known
no_list() { ! tree a55 rm "$T/tree/$BOARD/a55/services" && ! grep -q 'rootfs .* ready$' "$T/log"; }
check "a55: no list, no image"         no_list
empty_list() { ! tree a55 cp /dev/null "$T/tree/$BOARD/a55/services" && ! grep -q 'rootfs .* ready$' "$T/log"; }
check "a55: empty list, no image"      empty_list
for d in zx300a wm1a; do check "$d: does not need the list" tree $d rm "$T/tree/$BOARD/a55/services"; done
check "a55: sha256sum is required"     without a55 usr/bin/sha256sum
post_build a55
check "a55: no leftover Wi-Fi modules" not test -e "$T/target/usr/lib/musicos/wifi"
check "a55: no leftover EQ module"     not test -e "$T/target/usr/lib/musicos/cxd3778gf_tone_apply.ko"
check "a55: no leftover EQ tool"       not test -e "$T/target/usr/bin/musicos-eq-stock"

# Nothing on the player may override the default UI language, which is English
# (make default-lang-test checks the default itself).
check "no language set in the rootfs"  not grep -rqE 'MUSICOS_LANG|locale=|--lang' \
	"$ROOT/br2-external/board/musicos/rootfs-overlay" "$ROOT/initramfs/root" "$ROOT/initramfs/root-a55" \
	"$ROOT/br2-external/board/musicos/a55"

# --- model name read from /etc/musicos-release ----------------------------
cat >"$T/id.c" <<'C'
#include "airplayd/sender_internal.h"
#include <stdio.h>
int main(int argc, char **argv) {
    char name[64], model[32];
    airplay_detect_client_identity(argc > 1 ? argv[1] : "", name, sizeof(name), model, sizeof(model));
    printf("%s|%s\n", name, model);
    return 0;
}
C
# Only this function is needed: drop the rest of the file with its bplist deps.
sed '/^int airplay_build_setup_phase1/,$d' "$ROOT/player/airplayd/sender_setup.c" >"$T/setup.c"
identity() { [ "$("$T/id" "$T/target/etc/musicos-release")" = "$1" ]; }
check "identity helper compiles" cc -I"$ROOT/player" -o "$T/id" "$T/id.c" "$T/setup.c"
check "a55: network name and model"    identity "musicOS - A55|NW-A55"

echo "device-profile-test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
