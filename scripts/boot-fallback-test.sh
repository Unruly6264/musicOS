#!/bin/sh
#
# Does every failure of our start code on NW-A55 end in Sony's own system?
#
#   scripts/boot-fallback-test.sh            everything
#   scripts/boot-fallback-test.sh a55        only the A55 cases
#   scripts/boot-fallback-test.sh trial      only the 5 minutes in which musicOS has to be confirmed
#   scripts/boot-fallback-test.sh authors    only ZX300A / WM1A
#   scripts/boot-fallback-test.sh only 'c_module_hang lcd.ko'   one case, with traces
#   scripts/boot-fallback-test.sh --mutate   breaks the code on purpose: do the tests notice?
#                                            takes over an hour, --short some minutes; see --help
#
# The real scripts run against scripts/boot-fallback-fake.c: absolute paths are
# moved into a throwaway root and every command goes to a stand-in.  Time runs
# faster.  Nothing is mounted, no foreign process is touched.  It shows what
# the scripts decide, not that they work on a player.
#
# Environment: BOOT_TEST_SH (shell to test, e.g. "/bin/busybox ash"),
# BOOT_TEST_SECOND (length of a simulated second), BOOT_TEST_JOBS, KEEP=1,
# BOOT_TEST_CASES (only the cases that match this regular expression),
# BOOT_TEST_AGAIN=0 (no second try).
#
# A computer that stalls can make a case fail.  So what has failed runs once
# more, alone, after all the others; only the second failure counts.  More than
# 3 cases that needed it are an error too: then it is not the computer.
#
# What the A55 files must keep to, besides behaving as tested here:
#   initramfs/root-a55/{init,menu.sh,start-musicos.sh}, installed in /
#   every command through $BB, a bare `kill` is refused
#   paths as "$d/stat", not "$d"/stat, or they are moved into the test root
#   PID 1 waits with `$BB sleep` itself, its seconds are counted
#   the process list comes from /proc/N/stat, fresh after $BB kill and sleep
#   /contents/musicOS/boot.menu   the marker, only its existence counts
#   /tmp/marker.ok                the marker was confirmed in this boot
#   /tmp/watchdog.pid             process that watches PID 1
#   /tmp/bootui.alive             changes with every frame bootui has shown
#   /tmp/bootui.ums               exists while UMS is on or being stopped, which
#                                 it says with "on" or "stopping"
#   /tmp/boot.choice              a, b, sony or shutdown, with exit code 0
#   boot.log gets "boot_mode=N icx_boot_option=N bootreason=WORD"
set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
[ "${1:-}" != --mutate ] || { shift; exec python3 "$ROOT/scripts/mutate.py" "$@"; }
A55=$ROOT/initramfs/root-a55
AUTHORS=$ROOT/initramfs/root
BOARD=$ROOT/br2-external/board/musicos
# Shorter is faster, but a computer that stalls for ten of these looks like a
# storage that hangs: at 0.04 that takes 0.4 s, and it did happen.
SECOND=${BOOT_TEST_SECOND:-0.1}
if [ -z "${BOOT_TEST_SH:-}" ]; then
	BOOT_TEST_SH=/bin/sh
	[ -x /bin/dash ] && BOOT_TEST_SH=/bin/dash
fi
export BOOT_TEST_SH

# --- a player ----------------------------------------------------------------
world() { # world authors|a55
	CAP=260 PANIC=7 BOOTS=0 FIRST=1 SEQ=
	W=${T:?}/w/${ID:?}; R=$W/r
	[ ! -d "$W" ] || { chmod -R u+w "$W"; rm -rf "${W:?}"; }
	mkdir -p "$R/sbin" "$R/lib" "$R/dev" "$W/disk/p19/lib/modules" "$W/disk/p19/bin" \
		"$W/disk/p27/musicOS" "$W/disk/p29/musicOS" "$W/disk/p29/Music"
	# A copy for each case, so that none removes links to what another one runs.
	cp "$T/fake" "$W/fake"
	for f in r/sbin/busybox r/sbin/ueventd r/init.real r/bootui r/bootshow; do
		ln "$W/fake" "$W/$f"
	done
	ln -s /dev/null "$R/dev/null"
	: >"$W/kmsg"; ln -s "$W/kmsg" "$R/dev/kmsg"
	for f in lcd wm_key icx_carddet; do echo ko >"$W/disk/p19/lib/modules/$f.ko"; done
	echo rootfs >"$W/disk/p27/musicOS/rootfs-a.ext4"
	echo song >"$W/disk/p29/Music/song.flac"
	echo rw >"$W/p29mode"; echo 0 >"$W/boot_mode"; echo 0 >"$W/boot_option"
	: >"$W/faults"; : >"$W/events"; : >"$W/console"
	reason power_key
	bootui frames 2 choose sony
	if [ "$1" = a55 ]; then
		for f in init menu.sh start-musicos.sh bootlog.sh; do place "$A55/$f" "$f"; done
	else
		for f in init boot.sh; do place "$AUTHORS/$f" "$f"; done
	fi
}
# Move absolute paths into the test root.  /dev/kmsg is a plain file here, so
# it has to be appended to.
place() { # place <source> <name in the test root>
	[ -f "$1" ] || return 0
	if sed -E -e 's/^[[:space:]]*#.*//' -e 's/\$BB (kill|killall|pkill)//g' "$1" |
		grep -nE '(^|[^A-Za-z0-9_.-])(kill|killall|pkill)[[:space:]]+[-$0-9"]' >&2; then
		echo "$1: bare kill, refusing to run it" >&2
		: >"$T/abort"; exit 2
	fi
	mkdir -p "$(dirname "$R/$2")"
	# S00a55-trial and S00musicos name their commands without $BB, see own_commands().
	case $2 in */S00*) sed "1r $T/functions" "$1" ;; *) cat "$1" ;; esac |
		sed -E -e 's@(^|[^0-9&>])>[[:space:]]*"?/dev/kmsg"?@\1>>/dev/kmsg@g' \
		-e 's@(^|[^]A-Za-z0-9_.}/*?)])/([a-z])@\1'"$R"'/\2@g' >"$R/$2"
	chmod 755 "$R/$2"
}
reason() { # reason <bootreason, or empty for none>
	echo "console=ttyMT0 androidboot.serialno=TESTUNIT0123${1:+ androidboot.bootreason=$1} loglevel=4" >"$W/cmdline"
}
bootui() { echo "$*" >"$W/bootui"; }
fault() { echo "$*" >>"$W/faults"; }
no_faults() {
	: >"$W/faults"; echo rw >"$W/p29mode"
	rm -f "${W:?}/immortal-watchdog" "${W:?}/sysrq-broken" "${W:?}/usb-fault" "${W:?}/usb-at-start"
}
marker() { [ -e "$W/disk/p29/musicOS/boot.menu" ]; }

boot() { # one power-up, sets RES
	BOOTS=$((BOOTS + 1))
	for d in tmp contents system opt3 newroot proc sys; do
		[ ! -d "$R/$d" ] || { chmod -R u+w "$R/$d"; rm -rf "${R:?}/$d"; }
		mkdir "$R/$d"
	done
	# Cut off in the middle of a write-back.
	[ -d "$W/disk/p29" ] || mv "$W/disk/p29.new" "$W/disk/p29"
	for f in run outcome sysrq stuck loop state state.stuck; do rm -rf "${W:?}/$f"; done
	mkdir "$W/run"
	: >"$W/mounts"; : >"$W/sysrq"; echo "$PANIC" >"$W/panic"
	rm -rf "${W:?}/usb"; mkdir "$W/usb"; echo 0 >"$W/usb/enable"; echo >"$W/usb/lun"; echo >"$W/usb/lun2"
	[ ! -e "$W/usb-at-start" ] || FAKE_W=$W "$W/fake" usb-share
	[ "$(id -u)" != 0 ] || chown -R 65534:65534 "$W"
	# shellcheck disable=SC2086 # the shell may be "busybox ash"
	RES=$(FAKE_W=$W FAKE_BOOT=$BOOTS FAKE_SECOND=$SECOND FAKE_SH=$BOOT_TEST_SH \
		"$W/fake" launch "$CAP" $BOOT_TEST_SH "$R/init")
	[ ! -f "$W/run/sleeps" ] ||
		awk -v p="$(cat "$W/initpid")" '$1 == p {s += $2} END {print int(s)}' "$W/run/sleeps" >"$W/waited.$BOOTS"
	echo "$BOOTS result $RES" >>"$W/events"
}
# Switch on and follow the restarts.  SEQ is what happened, FIRST the first boot.
power_on() {
	SEQ= FIRST=$((BOOTS + 1))
	while :; do
		boot
		SEQ="${SEQ:+$SEQ }$RES"
		case $RES in reboot|sysrq|panic) ;; *) break ;; esac
		[ $((BOOTS - FIRST)) -lt 5 ] || { SEQ="$SEQ ..."; break; }
	done
}

# --- checks --------------------------------------------------------------------
say() { printf '%-5s %s: %s\n' "$1" "$GROUP" "$2"; } # say ok|FAIL <text>
check() { # check <label> <command...>
	label=$1; shift
	if "$@"; then say ok "$label"; else say FAIL "$label (went: ${SEQ:-nothing})"; return 1; fi
}
not() { ! "$@"; }
went() { [ "$SEQ" = "$1" ]; }
menu() { grep -q "^$FIRST bootui start" "$W/events"; }
# PID 1 waited this many of its own seconds in the first boot of this power-up.
waited() {
	s=$(cat "$W/waited.$FIRST" 2>/dev/null || echo 0)
	[ "$s" -ge "$1" ] && [ "$s" -le "$2" ]
}
clean() { cmp -s "$T/baseline" "$W/state"; } # same as the authors' handoff
unclean() { went init.real && [ -s "$W/state" ] && ! clean; }
no_serial() { ! grep -rq TESTUNIT0123 "$W/disk" "$W/kmsg"; }
to_sony() { # to_sony <label>: one restart at most, clean handoff, menu next time
	check "$1: restart, then Sony" went "reboot init.real" || return
	check "$1: Sony finds the usual state" clean
	menu_returns "$1"
}
menu_returns() {
	no_faults; bootui frames 1 choose sony
	power_on
	check "$1: the menu is back next time" menu
}
no_menu_sony() { # no_menu_sony <label>
	check "$1: straight to Sony" went init.real && check "$1: no menu" not menu
}
# Five power-ups in a row, none may restart by itself.
five_times_sony() {
	for i in 1 2 3 4 5; do
		power_on
		went init.real || { check "$1: Sony without a restart, power-up $i of 5" false; return 1; }
	done
	say ok "$1: Sony without a restart, 5 of 5 power-ups"
}

# --- A55: start mode (PLAN-MENU, 1) -----------------------------------------------
abnormal() { # abnormal <label>
	power_on
	no_menu_sony "$1" || return
	check "$1: no marker written" not marker
	check "$1: Sony finds the usual state" clean
	check "$1: logged" grep -qs 'boot_mode=.*icx_boot_option=.*bootreason=' "$W/disk/p29/musicOS/boot.log"
	check "$1: no serial number in the log" no_serial
	: >"$W/disk/p29/musicOS/boot.menu"
	power_on
	no_menu_sony "$1, marker present"
	check "$1, marker present: marker left alone" marker
}
c_mode() { world a55; echo "$1" >"$W/boot_mode"; abnormal "boot_mode $1"; }
c_mode_unreadable() { world a55; rm "${W:?}/boot_mode"; abnormal "no boot_mode"; }
c_mode_empty() { world a55; : >"$W/boot_mode"; abnormal "empty boot_mode"; }
c_option() { world a55; echo 1 >"$W/boot_option"; abnormal "Sony update (icx_boot_option 1)"; }
c_option_unreadable() { world a55; rm "${W:?}/boot_option"; abnormal "no icx_boot_option"; }
c_reason() { world a55; reason "$1"; abnormal "bootreason ${1:-missing}"; }
c_reason_ok() {
	world a55; reason "$1"; power_on
	check "bootreason $1: menu shown" menu
}

# --- A55: what the user can choose ---------------------------------------------------
c_choose_sony() {
	world a55; power_on; to_sony "Sony chosen"
	check "Sony chosen: no serial number in any log" no_serial
}
c_choose_music() {
	world a55; echo a >"$W/disk/p29/musicOS/boot.default"; bootui frames 3 choose a; power_on
	check "musicOS chosen: started" went switch_root || return
	check "musicOS chosen: asked only once" [ "$(grep -c "^$FIRST bootui start" "$W/events")" = 1 ]
	check "musicOS chosen: marker still on disk" marker
	check "musicOS chosen: started by PID 1" grep -qx pid1=yes "$W/state"
	check "musicOS chosen: none of our processes left" grep -qx processes=0 "$W/state"
	grep '^mount=/newroot' "$W/state" | sort >"$W/m1"
	check "musicOS chosen: same mounts as on ZX300A" cmp -s "$T/baseline-music" "$W/m1"
	bootui frames 1 choose sony; power_on
	check "musicOS never confirmed: Sony next time" went init.real
}
c_shutdown() {
	world a55; bootui frames 2 choose shutdown; power_on
	check "Shutdown: switched off" went poweroff || return
	check "Shutdown: marker removed" not marker
	menu_returns "Shutdown"
}
c_once() {
	world a55; echo sony >"$W/disk/p29/musicOS/boot.once"; power_on
	no_menu_sony "boot.once=sony"
	check "boot.once=sony: Sony finds the usual state" clean
	check "boot.once=sony: request removed" not test -e "$W/disk/p29/musicOS/boot.once"
	menu_returns "boot.once=sony"
}

# --- A55: before the marker is confirmed (steps 2, 3, 4) --------------------------------
stuck_contents() { fault "* mount /contents $1 hang"; fault "* umount /contents * hang"; }
c_step2_hang() {
	world a55; echo 8 >"$W/boot_mode"; stuck_contents '*'
	five_times_sony "step 2, /contents hangs for good" && check "step 2: gives up in time" waited 9 60
}
c_step3_hang() {
	world a55; stuck_contents '*'
	five_times_sony "step 3, /contents hangs for good" || return
	check "step 3: gives up in time" waited 9 60
	check "step 3: no menu" not menu
}
c_step4_hang() {
	world a55; stuck_contents 2
	five_times_sony "step 4, mounting again hangs for good"
}
c_umount_hang() {
	world a55; fault "* umount /contents * hang"
	five_times_sony "unmounting /contents hangs for good"
}
c_sync_hang() { world a55; fault "* sync - * hang"; five_times_sony "sync hangs for good"; }
c_rm_hang() {
	world a55; : >"$W/disk/p29/musicOS/boot.menu"; fault "* rm /contents/musicOS/boot.menu * hang"
	five_times_sony "removing the marker hangs for good"
}
c_log_hang() { # opening a pipe nobody reads blocks like a dead disk
	world a55; mkfifo "$W/disk/p29/musicOS/boot.log"; echo "$1" >"$W/boot_mode"
	: >"$W/disk/p29/musicOS/boot.menu"
	power_on; check "writing boot.log hangs, boot_mode $1: Sony" went init.real
}

# --- A55: marker and state of /contents (table 4) ------------------------------------------
c_full() {
	world a55; echo full >"$W/p29mode"; power_on
	check "/contents full: menu works" menu
	check "/contents full: restart, then Sony" went "reboot init.real"
}
c_no_marker_possible() { # noentry: no room for a name, ro: read-only, lossy: writes vanish
	world a55; echo "$1" >"$W/p29mode"
	five_times_sony "marker cannot be kept ($1)" || return
	check "marker cannot be kept ($1): no menu" not menu
	no_faults; bootui frames 1 choose sony; power_on
	check "marker cannot be kept ($1): menu once repaired" menu
}
c_marker_stays() {
	world a55; : >"$W/disk/p29/musicOS/boot.menu"; echo ro >"$W/p29mode"
	five_times_sony "marker cannot be removed" && check "marker cannot be removed: no menu" not menu
}
c_marker_damaged() {
	world a55; printf '\377\000junk' >"$W/disk/p29/musicOS/boot.menu"; power_on
	no_menu_sony "damaged marker"
	check "damaged marker: removed" not marker
}
c_contents_broken() {
	world a55; fault "* mount /contents * fail"
	five_times_sony "/contents cannot be mounted" || return
	check "/contents cannot be mounted: tried for 10 s, not longer" waited 9 25
	check "/contents cannot be mounted: no menu" not menu
	check "/contents cannot be mounted: no repair tried" not grep -q fsck "$W/events"
}
c_contents_late() { # the partition is not there yet when we start
	world a55; fault "* mount /contents * late3"; power_on
	check "/contents ready after 3 s: menu" menu
	to_sony "/contents ready after 3 s"
}
c_contents_late_mode() {
	world a55; echo 8 >"$W/boot_mode"; fault "* mount /contents * late3"; power_on
	no_menu_sony "/contents ready after 3 s, boot_mode 8"
	check "/contents ready after 3 s, boot_mode 8: logged" grep -qs 'boot_mode=8' "$W/disk/p29/musicOS/boot.log"
}
c_contents_fails_then_hangs() {
	world a55; fault "* mount /contents 1 fail"; fault "* mount /contents 2+ hang"
	five_times_sony "/contents fails, then hangs" || return
	check "/contents fails, then hangs: no menu" not menu
}
c_contents_second_mount_late() { # the kernel has not let go of it yet
	world a55; fault "1 mount /contents 2 fail"; power_on
	check "/contents mounts again at the second attempt: menu" menu
	to_sony "/contents mounts again at the second attempt"
}
# The authors' version restarts for ever here, see c_authors_loop.
c_contents_second_mount() { # fine at first, but not when the marker is read back
	world a55; fault "* mount /contents 2+ fail"
	five_times_sony "/contents cannot be mounted again" || return
	check "/contents cannot be mounted again: no menu" not menu
}
c_contents_gone() { # c_contents_gone <choice> fail|hang|lossy|ro: from the first restart on
	l="$1 chosen, then /contents: $2"
	world a55; rm "${W:?}/disk/p27/musicOS/rootfs-a.ext4"; bootui frames 2 choose "$1"
	FIRST=1; boot; SEQ=$RES
	check "$l: one restart" went reboot || return
	check "$l: menu had been shown" menu
	case $2 in fail|hang) fault "* mount /contents * $2" ;; *) echo "$2" >"$W/p29mode" ;; esac
	five_times_sony "$l" || return
	menu_returns_after_sony "$l"
}
c_contents_flaky() { # every second start cannot mount it
	world a55; for i in 2 4 6 8; do fault "$i mount /contents * fail"; done
	for i in 1 2 3; do
		power_on
		case $SEQ in init.real|"reboot init.real") ;; *) check "/contents comes and goes, power-up $i" false; return ;; esac
	done
	say ok "/contents comes and goes: never more than one restart"
}
menu_returns_after_sony() { # repaired: the old marker leads to Sony once more
	no_faults; bootui frames 1 choose sony
	power_on; check "$1, repaired: Sony once more" went init.real
	power_on; check "$1, repaired: then the menu" menu
}
c_no_folder() {
	world a55; rmdir "$W/disk/p29/musicOS"; power_on
	check "no musicOS folder yet: menu works" menu
}
c_power_cut() {
	world a55; bootui frames 4 power-cut; power_on
	check "power lost in the menu: marker on disk" marker || return
	bootui frames 1 choose sony; power_on
	no_menu_sony "power-up after power loss"
	menu_returns "power lost in the menu"
}

# --- A55: display and menu (table 2) ----------------------------------------------------------
c_module_hang() { world a55; fault "1 insmod $1 * hang"; power_on; to_sony "$1 hangs"; }
c_p27_hang() { world a55; fault "1 mount /opt3 * hang"; power_on; to_sony "mounting p27 hangs"; }
c_system_hang() { world a55; fault "1 mount /system * hang"; power_on; to_sony "mounting /system hangs"; }
c_first_frame() {
	world a55; bootui hang; power_on
	check "no first frame: gives up in time" waited 18 60
	to_sony "no first frame"
}
c_first_frame_late() {
	world a55; bootui silent 15 frames 3 choose a; power_on
	check "first frame after 15 s: menu may go on" went switch_root
}
c_menu_broken() { # c_menu_broken syntax|missing
	world a55
	if [ "$1" = syntax ]; then echo 'if then fi (' >"$R/menu.sh"; else rm -f "${R:?}/menu.sh"; fi
	power_on; check "menu.sh $1: restart, then Sony" went "reboot init.real"
	check "menu.sh $1: no menu" not menu
}
c_bootui_missing() {
	world a55; rm "${R:?}/bootui"; power_on
	check "no /bootui: restart, then Sony" went "reboot init.real"
}
c_bootui_ends() { # c_bootui_ends <label> <words...>
	l=$1; shift; world a55; echo a >"$W/disk/p29/musicOS/boot.default"; bootui "$@"; power_on; to_sony "$l"
}
c_menu_freezes() {
	world a55; bootui frames 3 silent 999; power_on
	check "menu freezes: noticed after 10 s, not by the 90 s limit" waited 10 50
	to_sony "menu freezes"
}
c_menu_gap() {
	world a55; bootui frames 3 silent 6 frames 3 choose a; power_on
	check "menu slow for 6 s: may go on" went switch_root
}
c_menu_endless() {
	world a55; bootui frames 999; boot; SEQ=$RES
	check "menu without an end: restart" went reboot || return
	check "menu without an end: after 90 s" waited 85 130
	power_on; check "menu without an end: then Sony" went init.real
}

# Without these the menu would be black or could not be used, which only means
# Sony for the user, so no other case would notice.
before_menu() { sed -n "/^$FIRST bootui start/q;p" "$W/events" | grep -qxF "$FIRST $1"; }
c_menu_prepared() {
	world a55; power_on
	check "before the menu: /system mounted read-only" before_menu "mount /system ro"
	check "before the menu: display driver" before_menu "insmod lcd.ko"
	check "before the menu: ueventd running" before_menu "ueventd start"
	check "before the menu: p27 mounted read-only" before_menu "mount /opt3 ro"
	check "before the menu: key driver" before_menu "insmod wm_key.ko eint_num_key_wake=6"
}
c_menu_without_p27() {
	world a55; fault "1 mount /opt3 * fail"; power_on
	check "p27 cannot be mounted: menu all the same" menu
	to_sony "p27 cannot be mounted"
}

# --- A55: which image starts ------------------------------------------------------------------------
images() { # images <place/file...>: only these exist, last used was Sony
	rm -f "${W:?}"/disk/p27/musicOS/* "${W:?}"/disk/p29/musicOS/rootfs*
	for i in "$@"; do echo rootfs >"$W/disk/${i%%/*}/musicOS/${i#*/}"; done
	echo sony >"$W/disk/p29/musicOS/boot.default"
}
runs() { went switch_root && [ "$(cat "$W/loop")" = "$R/$1" ]; }
remembered() { [ "$(cat "$W/r/contents/musicOS/boot.default" 2>/dev/null || cat "$W/disk/p29/musicOS/boot.default")" = "$1" ]; }
c_slot() { # c_slot <choice> <image that has to start> <slot to remember> <images...>
	l="slot $1 of $(echo "$*" | cut -d' ' -f4-)"; pick=$1 start=$2 slot=$3; shift 3
	world a55; images "$@"; bootui frames 2 choose "$pick"; power_on
	check "$l: starts $start" runs "$start" || return
	check "$l: remembers $slot" remembered "$slot"
}
c_slot_bad() { # c_slot_bad junk|rootfs-noinit: the other one starts, nothing of this one is left
	world a55; images p27/rootfs-a.ext4 p27/rootfs-b.ext4; echo "$1" >"$W/disk/p27/musicOS/rootfs-a.ext4"
	bootui frames 2 choose a; power_on
	check "slot a holds $1: slot b starts" runs opt3/musicOS/rootfs-b.ext4 || return
	grep '^mount=/newroot' "$W/state" | sort >"$W/m1"
	check "slot a holds $1: mounts as usual" cmp -s "$T/baseline-music" "$W/m1"
}
release() { printf "rootfs\n$1" >"$W/disk/p27/musicOS/rootfs-a.ext4"; } # release <its /etc/musicos-release, for printf>
default_kept() { [ "$(cat "$W/disk/p29/musicOS/boot.default")" = sony ]; }
refused() { grep -qE " refused $R/opt3/musicOS/rootfs-a.ext4: $1\$" "$W/disk/p29/musicOS/boot.log"; }
c_refused() { # c_refused <label> <reason in boot.log> <musicos-release, or the word for the stand-in>
	world a55; images p27/rootfs-a.ext4
	case $3 in rootfs-*) echo "$3" >"$W/disk/p27/musicOS/rootfs-a.ext4" ;; *) release "$3" ;; esac
	bootui frames 2 choose a; power_on
	check "image refused, $1: not remembered" default_kept
	check "image refused, $1: boot.log says why" refused "$2" || grep refused "$W/disk/p29/musicOS/boot.log"
	to_sony "image refused, $1"
}
c_refused_next() { # the other slot starts, and nothing of the refused one is left
	world a55; images p27/rootfs-a.ext4 p27/rootfs-b.ext4; release 'device=a55\ninstall=no\n'
	bootui frames 2 choose a; power_on
	check "slot a refused: slot b starts" runs opt3/musicOS/rootfs-b.ext4 || return
	check "slot a refused: remembers b" remembered b
	grep '^mount=/newroot' "$W/state" | sort >"$W/m1"
	check "slot a refused: mounts as usual" cmp -s "$T/baseline-music" "$W/m1"
}
c_release_real() { # the file that post-build.sh has written, see image()
	world a55; images p27/rootfs-a.ext4; image=$W/disk/p27/musicOS/rootfs-a.ext4
	{ echo rootfs; cat "$T/image/etc/musicos-release"; } >"$image"; bootui frames 2 choose a; power_on
	check "release file of a real build: refused" refused 'device=a55 1 of 1 lines, install=yes 0 of 1'
	check "release file of a real build: not remembered" default_kept
	{ echo rootfs; sed 's/^install=no$/install=yes/' "$T/image/etc/musicos-release"; } >"$image"
	check "release file of a real build: has the other lines too" [ "$(grep -cE '^(board|git|musicosd|watchdog)=.' "$image")" = 4 ]
	bootui frames 2 choose a; power_on
	check "release file of a real build, install=yes: starts" runs opt3/musicOS/rootfs-a.ext4
}
c_image_access() {
	world a55; bootui frames 2 choose a; power_on
	check "image attached read-only" grep -qxF "$FIRST losetup - -r" "$W/events"
	check "p27 made writable for musicOS" grep -qxF "$FIRST mount /opt3 remount,rw" "$W/events"
}

# --- A55: musicOS does not start ------------------------------------------------------------------
c_image() { # c_image <label> missing|damaged|noinit
	world a55; bootui frames 2 choose a; f=$W/disk/p27/musicOS/rootfs-a.ext4
	case $2 in missing) rm "${f:?}" ;; damaged) echo junk >"$f" ;; noinit) echo rootfs-noinit >"$f" ;; esac
	power_on; to_sony "musicOS image $1"
}
c_image_hang() { # c_image_hang <applet> <target>
	world a55; bootui frames 2 choose a; fault "1 $1 $2 * hang"; power_on
	to_sony "musicOS image: $1 hangs"
}
c_switch_root() {
	world a55; bootui frames 2 choose a; fault "1 switch_root - * fail"; power_on
	check "switch_root fails: kernel restarts, then Sony" went "panic init.real"
}

# --- A55: musicOS runs, trial start -----------------------------------------------------------------------
# The services are those of the finished image, see image().  S00a55-trial,
# S00b-a55log and S00musicos are the real ones, the others only report that they
# were started.  The log goes on in the folder that the menu has made.
COMMANDS="awk cat chmod chown cp date dd df dmesg grep head hostname ip killall ln losetup ls mkdir mkfs.ext4
	mknod mount mountpoint mv pgrep poweroff reboot rm sed sleep sync tail tr truncate umount wc"
musicos_root() { # what the second system needs; / is read-only there
	mkdir -p "$R/run" "$R/var" "$R/data" "$R/mnt" "$R/etc/init.d" "$R/etc/out"; chmod 555 "$R/run"
	for a in $COMMANDS; do ln "$W/fake" "$R/sbin/$a"; done
	: >"$W/busy"
}
run_musicos() { # run_musicos [LINE...]: the menu chooses musicOS, then LINEs run after its services
	# Slower as long as bootlog.sh has a time limit, see logs_world().
	fast=$SECOND; world a55; SECOND=1; bootui frames 2 choose a; power_on; SECOND=$fast
	went switch_root && marker || { check "trial start: musicOS chosen" false; return 1; }
	[ -s "$R/newroot/dev/musicos-log/folder" ] || { check "trial start: the menu has begun a log" false; return 1; }
	CAP=${LIMIT:-1200}
	mv "$R/init" "$W/init.a55"
	musicos_root; LD=$W/disk/p29/musicOS/logs
	# From the /dev of the menu, which is the one of musicOS.
	rm -rf "${R:?}/dev/musicos-log"; mv "$R/newroot/dev/musicos-log" "$R/dev/musicos-log"
	for f in "$T"/image/etc/init.d/S??*; do
		s=${f##*/}
		case $s in
		S00*) place "$f" "etc/init.d/$s" ;;
		*) printf '#!/bin/sh\n[ "$1" != start ] || /sbin/busybox insmod %s.ko\n' "$s" >"$W/stub"; place "$W/stub" "etc/init.d/$s" ;;
		esac
	done
	case ${A55LOG:-} in
	missing) rm "$R/etc/init.d/S00b-a55log" ;;
	syntax) { echo ')'; cat "$SVC"; } >"$W/stub"; cat "$W/stub" >"$R/etc/init.d/S00b-a55log" ;; # at its end it would come too late
	hangs) fault "2 dd conv=fsync * hang" ;;
	esac
	[ -z "${EDIT:-}" ] || { sed "$EDIT" "$R/etc/init.d/S00a55-trial" >"$W/stub"; cat "$W/stub" >"$R/etc/init.d/S00a55-trial"; }
	rcs
	{
		echo 'BB=/sbin/busybox'
		echo '$BB mount -t tmpfs tmpfs /dev; $BB mount -t proc proc /proc; $BB mount -t sysfs sysfs /sys'
		echo '$BB mount -t vfat /dev/block/mmcblk0p29 /contents'
		echo '$BB sh /etc/init.d/rcS'"${RCS:-}"
		[ $# -eq 0 ] || printf '%s\n' "$@"
		echo 'while :; do $BB sleep 5; done'
	} >"$W/init.src"
	place "$W/init.src" init
	[ -z "${FAULTS:-}" ] || echo "$FAULTS" | while read -r f; do fault "2 $f"; done
	[ -z "${OLD_OK:-}" ] || : >"$W/disk/p29/musicOS/boot.ok"
	[ -z "${MODE:-}" ] || echo "$MODE" >"$W/p29mode"
	boot; SEQ=$RES
	mv "$W/init.a55" "$R/init"; CAP=260
	check "trial start: no unknown program" not grep -i "not found" "$W/console"
}
# A process of its own, as on the player: what loses its parent goes to PID 1
# and would look like a service otherwise.  The stand-in for /proc is only made
# anew by some commands, sleep among them.
rcs() {
	echo 'BB=/sbin/busybox; $BB sleep 0; for i in /etc/init.d/S??*; do $BB sh $i start; done' >"$W/stub"; place "$W/stub" etc/init.d/rcS
}
TRIAL_SH='$BB sh /etc/init.d/S00a55-trial'
started() { grep -q "^2 insmod $1.ko" "$W/events"; }
counted() { # seconds that the counter let pass, without the waiting for the restart
	n=$(awk '$3 == "S00a55-trial" {ours[$1] = 1} $2 == "1.000" {n[$1]++}
		END {for (p in n) if ((p in ours) && n[p] > m) m = n[p]; print m + 0}' "$W/run/sleeps")
	[ "$n" -ge "$1" ] && [ "$n" -le "$2" ]
}
then_sony() { # then_sony <label> [how it restarted]: after 5 minutes, and Sony is next
	check "$1: restart" went "${2:-reboot}" || return
	check "$1: after 5 min" counted 300 300 || return
	check "$1: marker still on disk" marker
	no_faults; power_on
	check "$1: then Sony, without a restart" went init.real
	check "$1: Sony finds the usual state" clean
}
c_trial() {
	RCS=' > /etc/out/rcS.log 2>&1' run_musicos '$BB openfiles /contents' '$BB openfiles /tmp' '$BB openfiles /run' \
		'$BB openfiles /etc/out' "$TRIAL_SH stop" 'echo song > /contents/unsaved' || return
	check "trial start: output of the services was in a file" test -f "$R/etc/out/rcS.log"
	check "trial start: what was not written yet is on the disk after the restart" [ -s "$W/disk/p29/unsaved" ]
	check "trial start: all services started" [ "$(grep -c '^2 insmod S' "$W/events")" = "$(ls "$T"/image/etc/init.d | grep -vc S00)" ]
	check "trial start: counter runs before S00musicos" [ "$(grep -n 'musicos-trial\|musicos: ' "$W/kmsg" | head -n 1 | grep -c trial)" = 1 ]
	check "trial start: test looked at the open files" [ "$(grep -c '^looked at [1-9]' "$W/open")" = 4 ]
	check "trial start: S00musicos could mount /contents anew" not grep -q BUSY "$W/events"
	# A write that hangs keeps its own file open, of course.
	[ "${A55LOG:-}" != hangs ] || { grep -v '/contents/musicOS/logs/0001/stage.txt$' "$W/open" >"$W/open.3"; mv "$W/open.3" "$W/open"; }
	check "trial start: no file open on /contents, /tmp, /run or where the services write" not grep '^open' "$W/open"
	check "trial start: seconds left can be read" [ "$(cat "$R/run/trial-boot.left")" = 1 ]
	check "trial start: player kept awake" grep -qx musicos_trial "$R/sys/power/wake_lock"
	check "trial start: spared when memory runs out" grep -qx -e -1000 "$R/proc/self/oom_score_adj"
	then_sony "trial start not confirmed" && menu_returns "trial start not confirmed"
}
c_trial_log() { # c_trial_log missing|syntax|hangs: the same as with a log that works
	A55LOG=$1; begun=0; [ "$1" != hangs ] || begun=1
	{ c_trial; check "trial start: writes begun: $begun" [ "$(writes)" = $begun ]; } | sed "s/: trial start/: trial start, log $1/"
}
in_log() { # in_log <label> <stage>: there is time enough to notice it
	check "$1: is in the log" [ "$(stages | tr '|' '\n' | grep -cxF "$2")" = 1 ] || cat "$LD/0001/stage.txt"
}
c_trial_hang() { # c_trial_hang <service>: it never comes back
	next=$(ls "$T/image/etc/init.d" | sed -n "/^$1\$/{n;p;}")
	FAULTS="insmod $1.ko * hang" run_musicos || return
	check "trial start, $1 hangs: it had been started" started "$1"
	[ -z "$next" ] || check "trial start, $1 hangs: $next not started" not started "$next"
	in_log "trial start, $1 hangs" "musicos: $1"
	then_sony "trial start, $1 hangs"
}
c_trial_hang_s00() { # c_trial_hang_s00 <applet> <target> <nth>: S00musicos never comes back
	FAULTS="$1 $2 $3 hang" run_musicos || return
	check "trial start, S00musicos hangs, $1 $2: next service not started" not started S15nvp
	# Unless /contents is not mounted by then.
	[ "$1 $2" = "mount /contents" ] || in_log "trial start, S00musicos hangs, $1 $2" "musicos: S00musicos"
	then_sony "trial start, S00musicos hangs, $1 $2"
}
c_trial_sync_hangs() { FAULTS="sync - * hang" run_musicos && then_sony "trial start, sync hangs"; }
c_trial_reboot() { # c_trial_reboot hang|ignore
	FAULTS="reboot - * $1" run_musicos && then_sony "trial start, reboot: $1" sysrq
}
c_trial_all_hangs() {
	FAULTS="sync - * hang
reboot - * hang" run_musicos && then_sony "trial start, sync and reboot hang" sysrq
}
c_trial_counter_dies() { # as without memory for a new process: the shell ends
	EDIT='s|^\([[:space:]]*\)sleep 1$|\1[ $left -gt 290 ] \&\& sleep 1 \|\| : > /no/such/file|' run_musicos || return
	check "trial start, counter dies: restart at once" went sysrq || return
	check "trial start, counter dies: marker still on disk" marker
	power_on; check "trial start, counter dies: then Sony" went init.real
}
c_trial_signals() {
	run_musicos '$BB kill -HUP -1' '$BB kill -INT -1' '$BB kill -TERM -1' && then_sony "trial start, signals to everyone"
}
c_trial_marker_deleted() { # by a computer or a file manager
	run_musicos '$BB rm -f /contents/musicOS/boot.menu; $BB sync' || return
	check "trial start, marker deleted by hand: no confirmation" went reboot && check "trial start, marker deleted by hand: after 5 min" counted 300 300
}
c_trial_confirmed() {
	FAULTS="insmod none * fail" run_musicos '$BB sleep 20' "$TRIAL_SH confirm; echo \$? > /confirm.rc" '$BB sleep 5' '$BB openfiles /nowhere' || return
	check "trial start confirmed: reported" [ "$(cat "$R/confirm.rc")" = 0 ]
	check "trial start confirmed: keeps running" went hang
	check "trial start confirmed: counter has ended" counted 5 60
	check "trial start confirmed: said so" grep -q 'musicos-trial: confirmed' "$W/kmsg"
	check "trial start confirmed: marker removed from the disk" not marker
	check "trial start confirmed: player may sleep" grep -qx musicos_trial "$R/sys/power/wake_unlock"
	menu_returns "trial start confirmed"
}
c_trial_refused() { # c_trial_refused <how>: the marker cannot be removed for certain
	l="trial start, confirmed but $1"; mode= faults= before= old=
	case $1 in
	read-only) mode=ro ;;
	"writes vanish") mode=lossy ;;
	"writes vanish next to an older boot.ok") mode=lossy old=1 ;;
	"sync hangs") faults="sync - 1 hang" ;;
	"renaming hangs") faults="mv * * hang" ;;
	"the last word cannot be written") faults="ln /run/trial-boot.end * fail" ;;
	"writing the last word hangs") faults="ln /run/trial-boot.end * hang" ;;
	"the folder is unreadable") faults="ls * * fail" ;;
	"/contents is not mounted") before='$BB umount /contents; $BB mkdir -p /contents/musicOS; echo > /contents/musicOS/boot.menu' ;;
	esac
	OLD_OK=$old MODE=$mode FAULTS=$faults run_musicos '$BB sleep 20' "${before:-:}" "$TRIAL_SH confirm; echo \$? > /confirm.rc" || return
	check "$l: reported" [ "$(cat "$R/confirm.rc")" = 1 ]
	then_sony "$l"
}
# Confirmed at the very end of the time.  Either it was confirmed and nothing
# restarts, or it was not and the player restarts; never "confirmed" and then a
# restart.  Whatever is on the disk by then, no loop follows.
# A second is short here, and a computer that stalls lets some of them pass: so
# it is tried at that second or the next one that is seen, the result is judged by
# the seconds that were left, and much too late means once more.  At 0 only a
# part of the last second is left, on a slow computer less than a program needs to
# start: every further try begins earlier in that second.
c_trial_last() { # c_trial_last <second, or restart: when that has begun> <seconds a sync takes>
	l="trial start, confirmed at $1, sync takes $2 s"
	case $1 in
	restart) at='until $BB grep -q "not confirmed, restart" /dev/kmsg; do $BB sleep 0.2; done' ;;
	0) at='l=99; until [ "${l:-99}" -le 1 ]; do $BB sleep 0.1; read -r l < /run/trial-boot.left; done; $BB sleep $PAUSE' ;;
	*) at="l=99; until [ \"\${l:-99}\" -le $1 ]; do \$BB sleep 0.2; read -r l < /run/trial-boot.left; done" ;;
	esac
	case $1 in 20) least=15 ;; 3) least=2 ;; *) least=1 ;; esac
	try=0
	for pause in 0.8 0.5 0.2; do
		try=$((try + 1))
		EDIT='s/^TRIAL=300 /TRIAL=60 /' LIMIT=300 FAULTS="sync - * slow$2" run_musicos "PAUSE=$pause; $at" \
			'until read -r l < /run/trial-boot.left; do :; done; echo $l > /confirm.at' \
			"$TRIAL_SH confirm; echo \$? > /confirm.rc" || return
		at_s=$(cat "$R/confirm.at" 2>/dev/null)
		[ "${at_s:-0}" -lt $least ] || break
		echo "note  $l: try $try came too late, ${at_s:-no} s left"
	done
	check "$l: was tried (${at_s:-no} s left)" [ "${at_s:-0}" -ge $least ] || return
	rc=$(cat "$R/confirm.rc" 2>/dev/null)
	case "$rc $SEQ" in
	"0 hang") check "$l: confirmed, marker removed" not marker; check "$l: confirmed, the screen can say so" [ -e "$R/run/trial-boot.ok" ] ;;
	"1 reboot" | " reboot") check "$l: refused, the screen does not say confirmed" [ ! -e "$R/run/trial-boot.ok" ] ;;
	*) check "$l: one answer (confirm said: ${rc:-nothing})" false ;;
	esac
	case "$1 $2" in
	"20 "*) check "$l: in time" [ "$rc" = 0 ] ;;
	restart*) check "$l: marker left alone" not grep -q '^2 mv /contents/musicOS/boot.ok' "$W/events"; check "$l: Sony is next" marker ;;
	"3 5") check "$l: too late" [ "$rc" = 1 ]; check "$l: marker is back" marker ;;
	esac
	no_faults; bootui frames 1 choose sony
	for i in 1 2 3; do
		power_on
		went init.real || { menu && went "reboot init.real"; } || # one restart is how the menu gets to Sony
			check "$l: no loop, power-up $i after it" false || return
	done
	check "$l: no loop" true
}
c_trial_last_word() { # c_trial_last_word hang|fail: nothing may keep the counter from restarting
	FAULTS="ln /run/trial-boot.end * $1" run_musicos && then_sony "trial start, writing the last word: $1"
}
body() { sed -n "/^$1() {/,/^}/p" "$2"; }
c_trial_file() {
	f=$T/image/etc/init.d/S00a55-trial
	check "trial start: valid syntax" sh -n "$f"
	check "trial start: counter does not touch /contents" [ "$( (body count "$f"; body restart "$f") | grep -c 'contents\|MARKER\|DONE\|remove_marker')" = 0 ]
	check "trial start: test read the counter" [ "$( (body count "$f"; body restart "$f") | grep -c 'sleep')" -ge 4 ]
}

# --- A55: cleaning up and restarting ------------------------------------------------------------------
had_watchdog() { [ -s "$W/watchdog-seen" ]; }
c_watchdog_immortal() { # c_watchdog_immortal a|sony
	world a55; : >"$W/immortal-watchdog"; bootui frames 2 choose "$1"; power_on
	check "watchdog cannot be stopped, choice $1: no start next to it" went "reboot init.real" || return
	check "watchdog cannot be stopped, choice $1: there was one" had_watchdog
}
c_restart_broken() { # reboot -f does nothing
	world a55; fault "* reboot - * ignore"; power_on
	check "reboot has no effect: sysrq, then Sony" went "sysrq init.real"
}
c_restart_dead() { # neither does sysrq
	world a55; fault "* reboot - * ignore"; : >"$W/sysrq-broken"; power_on
	check "no way to restart, all clean: Sony directly" went init.real || return
	check "no way to restart: Sony finds the usual state" clean
	check "no way to restart: menu had been shown" menu
}
c_restart_dead_dirty() { # c_restart_dead_dirty umount|watchdog
	world a55; fault "1 reboot - * ignore"; : >"$W/sysrq-broken"
	if [ "$1" = umount ]; then fault "1 umount /tmp * fail"; else : >"$W/immortal-watchdog"; fi
	power_on
	l="no way to restart, $1 left over"
	check "$l: waits for the user" went hang || return
	check "$l: menu had been shown" menu
	check "$l: marker on disk" marker || return
	no_faults; power_on; check "$l: Sony after switching off and on" went init.real
}
c_init_hangs() { world a55; bootui frames 3 stop-init frames 999; power_on; to_sony "PID 1 hangs"; }
c_init_dies() {
	world a55; PANIC=0; bootui frames 3 kill-init frames 999; power_on
	check "PID 1 dies: kernel restarts, then Sony" went "panic init.real"
}

# --- A55: USB mass storage -----------------------------------------------------------------------------
c_ums() {
	world a55; CAP=600
	bootui frames 2 ums-on frames 150 host-deletes-marker ums-stopping 90 ums-off frames 5 choose a
	power_on
	check "UMS for 240 s: limits wait" went switch_root || return
	check "UMS: marker written again" marker
	awk '/ ums on$/ {u = 1; next} / ums off$/ {u = 0}
		u && ($2 == "sync" || (($2 == "mount" || $2 == "umount" || $2 == "rm" || $2 == "touch") && $3 ~ "^/contents"))' \
		"$W/events" >"$W/touched"
	check "UMS: /contents left alone meanwhile" not test -s "$W/touched"
}
c_ums_fresh_limit() {
	world a55; CAP=600; bootui frames 45 ums-on frames 5 ums-off frames 55 choose a; power_on
	check "UMS: the menu gets its full time again" went switch_root && check "UMS: marker on disk" marker
}
c_ums_stop_hangs() {
	world a55; CAP=600; bootui frames 2 ums-on frames 5 ums-stopping 9999; power_on
	check "UMS cannot be stopped: Sony, no restart" went init.real || return
	check "UMS cannot be stopped: menu had been shown" menu
	check "UMS cannot be stopped: waited 120 s" waited 115 220
	usb_off "UMS cannot be stopped"
}
c_ums_crash() {
	world a55; bootui frames 2 ums-on frames 5 crash; power_on
	check "menu crashes during UMS: Sony, no restart" went init.real || return
	check "menu crashes during UMS: menu had been shown" menu
	usb_off "menu crashes during UMS"
	check "menu crashes during UMS: Sony finds the usual state" clean
}
c_ums_marker_lost() { # the marker cannot be confirmed again
	world a55; CAP=600; bootui frames 2 ums-on host-deletes-marker frames 5 ums-off frames 999
	fault "1 mount /contents 3+ fail"; power_on
	check "marker not confirmed after UMS: Sony, no restart" went init.real || return
	check "marker not confirmed after UMS: menu had been shown" menu
}
c_ums_init_hangs() {
	world a55; bootui frames 2 ums-on stop-init frames 999; power_on
	check "PID 1 hangs during UMS: watchdog does not restart" went hang
	check "PID 1 hangs during UMS: there was a watchdog" had_watchdog
}
# A computer that can still write to /contents destroys it once Sony mounts it.
# So nothing may be shared any more at any /init.real and any restart.
usb_off() { check "$1: USB off by then" not grep -q ' usb on at ' "$W/events"; }
c_usb_left() { # c_usb_left <result> <label> <words...>: bootui failed to switch it off and did not notice
	want=$1 l="USB left on, $2"; shift 2
	world a55; CAP=600; bootui frames 2 usb-left-on "$@"; power_on
	check "$l: $want" went "$want" || return
	usb_off "$l"
}
c_usb_left_no_restart() { # c_usb_left_no_restart sony|shutdown: ends in Sony without one
	world a55; CAP=600; bootui frames 2 usb-left-on frames 1 choose "$1"
	fault "* reboot - * ignore"; fault "* poweroff - * ignore"; : >"$W/sysrq-broken"; power_on
	check "USB left on, $1 without effect: Sony directly" went init.real || return
	usb_off "USB left on, $1 without effect"
}
c_usb_left_sysrq() {
	world a55; bootui frames 2 usb-left-on frames 1 choose sony; fault "* reboot - * ignore"; power_on
	check "USB left on, restart by sysrq" went "sysrq init.real" || return
	usb_off "USB left on, restart by sysrq"
}
c_usb_at_start() { # c_usb_at_start mode|once|broken|noentry: the ways to Sony without a menu
	world a55; : >"$W/usb-at-start"
	case $1 in
	mode) echo 8 >"$W/boot_mode" ;;
	once) echo sony >"$W/disk/p29/musicOS/boot.once" ;;
	broken) fault "* mount /contents * fail" ;;
	noentry) echo noentry >"$W/p29mode" ;;
	esac
	power_on
	no_menu_sony "USB on from the start, $1" || return
	usb_off "USB on from the start, $1"
}
c_usb_late() { # the kernel refuses to take the medium away at first
	world a55; echo late >"$W/usb-fault"; bootui frames 2 ums-on frames 5 crash; power_on
	check "host keeps the medium for a moment: Sony" went init.real || return
	usb_off "host keeps the medium for a moment"
}
c_usb_stays_on() { # c_usb_stays_on refuse|hang: better no Sony than a destroyed /contents
	l="USB cannot be switched off ($1)"
	world a55; echo "$1" >"$W/usb-fault"; bootui frames 2 ums-on frames 5 crash; power_on
	check "$l: waits for the user" went hang || return
	check "$l: menu had been shown" menu
	no_faults; bootui frames 1 choose sony
	power_on; check "$l: Sony after switching off and on" went init.real
}
c_usb_dog() { # the watchdog must not wait for USB
	world a55; echo hang >"$W/usb-fault"; bootui frames 2 usb-left-on stop-init frames 999; power_on
	check "PID 1 hangs and so does USB: restart all the same" went "reboot init.real"
}
c_usb_unreadable() { # but if we never shared anything, nothing may keep Sony from starting
	world a55; echo 8 >"$W/boot_mode"; echo hang >"$W/usb-fault"; : >"$W/usb-at-start"
	five_times_sony "looking at USB hangs, boot_mode 8"
}

# --- A55: the files themselves ----------------------------------------------------------------------------
same_body() {
	[ -f "$A55/start-musicos.sh" ] && [ -n "$(body "$1" "$AUTHORS/boot.sh")" ] &&
		[ "$(body "$1" "$AUTHORS/boot.sh")" = "$(body "$1" "$A55/start-musicos.sh")" ]
}
code() { sed -E 's/^[[:space:]]*#.*//' "$1"; }
no_code() { [ -f "$1" ] && ! code "$1" | grep -qE "$2"; }
only_final_exec() {
	[ -f "$A55/init" ] && ! code "$A55/init" | grep -E '(^|[^A-Za-z0-9_-])exec([[:space:]]|$)' |
		grep -vqE 'exec (/init\.real|\$BB switch_root )'
}
c_files() {
	for f in init menu.sh start-musicos.sh; do
		check "A55 has its own $f" test -f "$A55/$f" || continue
		check "$f: valid syntax" sh -n "$A55/$f"
		check "$f: no bootshow, no fsck" no_code "$A55/$f" 'bootshow|fsck'
		[ $f = init ] || check "$f: leaves restarts to init" no_code "$A55/$f" 'reboot|poweroff|switch_root|sysrq'
	done
	# In dash a failed `: >file`, `. file` or `exec` ends the shell, here PID 1.
	check "init: no redirection on ':'" no_code "$A55/init" '(^|[;&|{(]|then|do|else)[[:space:]]*:[[:space:]]*[0-9]*>'
	check "init: no '. file'" no_code "$A55/init" '(^|[;&|{(]|then|do|else)[[:space:]]*\.[[:space:]]'
	check "init: exec only for Sony and musicOS" only_final_exec
	for f in make_root_mounts cleanup_newroot try_rootfs; do
		check "start-musicos.sh: $f as in boot.sh" same_body $f
	done
}

# --- A55: bootlog.sh on its own (PLAN-LOGI, step 3) --------------------------------------------------------
# /tmp as init and the menu leave it, /contents mounted.  Nobody restarts here.
bb() { FAKE_W=$W FAKE_BOOT=1 FAKE_SECOND=$SECOND FAKE_SH=$BOOT_TEST_SH "$R/sbin/busybox" "$@"; }
bootlog() { bb sh "$R/bootlog.sh" "$@" >>"$W/console" 2>&1; }
log_start() { # the next start; what was not written back before is lost
	for d in tmp contents proc sys newroot; do
		[ ! -d "$R/$d" ] || { chmod -R u+w "$R/$d"; rm -rf "${R:?}/$d"; }
		mkdir "$R/$d"
	done
	rm -rf "${W:?}/run" "${W:?}/mounts"; mkdir "$W/run"; : >"$W/mounts"
	bb mount -t proc proc "$R/proc"; bb mount -t sysfs sysfs "$R/sys"
	bb mount -t vfat /dev/block/mmcblk0p29 "$R/contents"
	echo "boot_mode=0 icx_boot_option=0 bootreason=power_key" >"$R/tmp/boot.mode"
	echo "init: hello" >"$R/tmp/log.boot"
	log_stage "menu: starting"
}
log_stage() { echo "12.00 $1" >>"$R/tmp/stage.log"; echo "$1" >"$R/tmp/stage.now"; }
log_world() { world a55; LD=$W/disk/p29/musicOS/logs; log_start; }
folders() { [ "$(ls "$LD" | tr '\n' ' ')" = "$1" ]; }
file_of() { cat "$LD/$1"; }
has() { grep -qF -- "$2" "$LD/$1"; }          # has FILE TEXT, on the disk
ends() { [ "$(tail -n 1 "$LD/$1")" = "$2" ]; } # ends FILE LINE
no_repeats() { [ -s "$LD/$1" ] && [ -z "$(sort "$LD/$1" | uniq -d)" ]; }
below() { [ "$(wc -c <"$LD/$1")" -le $(($2 * 1024)) ]; } # below FILE KIB
filler() { awk -v n="$1" -v t="$2" 'BEGIN {for (i = 0; i < n; i++) printf "<6>[%8d.0] %s line %d, %50s\n", i, t, i, "."}'; } # about 90 bytes each
c_log_number() { # c_log_number <what is there: folders, files with f:> <number expected>
	log_world; l="log, there is: ${1:-nothing}"
	for i in $1; do case $i in f:*) mkdir -p "$LD"; : >"$LD/${i#f:}" ;; *) mkdir -p "$LD/$i" ;; esac; done
	log_start
	if [ "$2" = none ]; then
		check "$l: no number, says so" not bootlog new
		folders "$(printf '%s ' $1)" || check "$l: nothing changed" false
		return
	fi
	check "$l: runs" bootlog new
	check "$l: folder $2" has "$2/stage.txt" "menu: starting"
}
c_log_ten() {
	log_world
	for i in 0008 0009 0010 0011 0012 0013 0014 0015 0016 0017 0018 0019 001 00200 notes; do mkdir -p "$LD/$i"; echo keep >"$LD/$i/kernel.txt"; done
	: >"$LD/0007"; log_start; bootlog new
	check "log: ten folders stay, other names are left alone" \
		folders "0007 001 0011 0012 0013 0014 0015 0016 0017 0018 0019 0020 00200 notes " || ls "$LD"
	check "log: folders that stay keep their files" has 0011/kernel.txt keep
}
c_log_masked() {
	log_world
	printf 'x\nTESTUNIT0123 is me\nwlan0: 02-00-5E-10-0A-FF\nSerial: abc\nat fe80::200:5eff:fe10:aff%%wlan0\n' >"$R/tmp/keydiag.txt"
	echo "got 192.0.2.99 and 2001:db8:0:0:0:0:0:99" >"$R/tmp/bootui.log"; echo "enable -> 1 (02:00:5e:10:0a:ff)" >"$R/tmp/ums.log"
	printf 'UNIT0123 androidboot.x=1\nold kernel, TESTUNIT0123\nold kernel at 192.0.2.5\n' >"$W/last_kmsg"
	bb mount -t proc proc "$R/proc"
	bootlog new; bootlog write
	log_start; bootlog new; bootlog sony; bb sync
	cat "$LD"/*/* >"$W/all"
	check "log: test looked at every file" [ "$(ls "$LD/0002" | tr '\n' ' ')" = "boot.txt kernel.txt last_kmsg.txt stage.txt state.txt " ]
	check "log: no serial number, not even a part of it" not grep -i 'UNIT0123\|serial\|command line' "$W/all"
	check "log: no addresses" not grep -i '5e.10.0a.ff\|192\.0\.2\|2001:\|fe80\|:db8' "$W/all"
	check "log: the rest of such a line stays" grep -qF 'wlan0: address [mac], gateway [ip], [ip]' "$LD/0001/kernel.txt"
	check "log: the rest of such a line stays, last_kmsg" grep -qF 'old kernel at [ip]' "$LD/0001/last_kmsg.txt"
	check "log: times and versions are no addresses" grep -qF '[    1.000000] wm_key: probe' "$LD/0001/kernel.txt"
}
c_log_new_lines() {
	log_world; echo "touch 1" >"$R/tmp/bootui.log"; echo "enable -> 0" >"$R/tmp/ums.log"; bootlog new
	echo "touch 2" >>"$R/tmp/bootui.log"; echo "menu: more" >>"$R/tmp/log.boot"
	echo "<6>[    3.0] lcd: probe" >>"$W/run/dmesg"; log_stage "menu: loading lcd.ko"
	bootlog write; bootlog write; echo "<6>[    4.0] key: probe" >>"$W/run/dmesg"; bootlog write; bb sync
	check "log: kernel, each line once" no_repeats 0001/kernel.txt
	check "log: kernel, complete" [ "$(grep -c 'probe' "$LD/0001/kernel.txt")" = 3 ]
	check "log: kernel, nothing missing noted" not has 0001/kernel.txt gap
	check "log: messages, each line once" [ "$(grep -c 'touch\|hello\|more' "$LD/0001/boot.txt")" = 4 ]
	check "log: messages with their source" has 0001/boot.txt "== bootui.log"
	check "log: messages of the USB mode" has 0001/boot.txt "enable -> 0"
	check "log: state once for each stage" [ "$(grep '^== ' "$LD/0001/state.txt" | tr '\n' ' ')" = "== 12.34 menu: starting == 12.34 menu: loading lcd.ko " ]
	check "log: state has the mounts" has 0001/state.txt "/contents vfat"
	check "log: stages, then signs of life" [ "$(tr '\n' '|' <"$LD/0001/stage.txt")" = \
		"12.00 menu: starting|12.00 menu: loading lcd.ko|12.34 alive, menu: loading lcd.ko|12.34 alive, menu: loading lcd.ko|" ]
}
c_log_gap() {
	log_world; bootlog new; : >"$W/run/wrapped"
	printf '<6>[    7.0] cut off\n<6>[    8.0] later\n<6>[    9.0] last\n' >"$W/run/dmesg"; bootlog write; bootlog write; bb sync
	check "log: lost kernel lines are noted, once" [ "$(grep -c '^== gap' "$LD/0001/kernel.txt")" = 1 ]
	check "log: goes on after lost kernel lines" [ "$(tail -n 2 "$LD/0001/kernel.txt" | tr '\n' '|')" = "<6>[    8.0] later|<6>[    9.0] last|" ]
}
c_log_limits() { # c_log_limits dd|no-dd
	log_world; l="log limits, $1"; [ "$1" = dd ] || : >"$W/$1"
	{ echo cut; filler 5000 old; echo "newest old"; } >"$W/last_kmsg"; bb mount -t proc proc "$R/proc"
	bootlog new
	filler 14000 first >"$W/run/dmesg"; filler 1500 first >>"$R/tmp/bootui.log"; filler 800 first >>"$R/tmp/stage.log"; bootlog write
	filler 1500 second >>"$W/run/dmesg"; filler 1500 second >>"$R/tmp/bootui.log"; filler 800 second >>"$R/tmp/stage.log"; bootlog write; bb sync
	for i in stage.txt boot.txt kernel.txt; do cp "$LD/0001/$i" "$W/$i.before"; done
	echo "<6>[99.0] newest" >>"$W/run/dmesg"; echo newest >>"$R/tmp/bootui.log"; log_stage "menu: newest"; bootlog write; bb sync
	check "$l: beginning of the kernel log stays" has 0001/kernel.txt "wm_key: probe"
	check "$l: beginning of the stages stays" has 0001/stage.txt "12.00 menu: starting"
	if [ "$1" = dd ]; then
		for i in "stage.txt 64" "boot.txt 128" "kernel.txt 1024" "last_kmsg.txt 256"; do
			check "$l: ${i% *} at most ${i#* } KiB" below 0001/$i
			check "$l: ${i% *} has the newest line" grep -q newest "$LD/0001/${i% *}"
			check "$l: ${i% *} says where something is missing, once" [ "$(grep -c '^== cut ==$' "$LD/0001/${i% *}")" = 1 ]
		done
		check "$l: nothing else left behind" [ "$(ls "$LD/0001" | wc -l)" -eq 5 ]
	else
		for i in stage.txt boot.txt kernel.txt; do check "$l: $i has stopped growing" cmp -s "$LD/0001/$i" "$W/$i.before"; done
	fi
}
c_log_last_full() { # c_log_last_full dd|no-dd: a full stage.txt of the last start is no reason to have none now
	log_world; l="log, last stage.txt full, $1"; [ "$1" = dd ] || : >"$W/$1"
	mkdir -p "$LD/0001"; filler 900 old >"$LD/0001/stage.txt"; log_start
	check "$l: runs" bootlog new; log_stage "menu: loading lcd.ko"; check "$l: goes on" bootlog write; bb sync
	check "$l: the new folder has its stages" [ "$(tr '\n' '|' 2>/dev/null <"$LD/0002/stage.txt")" = "12.00 menu: starting|12.00 menu: loading lcd.ko|" ]
}
c_log_fsync() { # c_log_fsync yes|no-dd-fsync|no-dd: is it on the disk without sync?
	log_world; [ "$1" = yes ] || : >"$W/$1"; l="log, fsync: $1"
	check "$l: runs" bootlog new
	check "$l: folder and stage are written back before the rest" [ "$(awk '$2 == "sync" || $2 == "dmesg" {print $2; exit}' "$W/events")" = sync ]
	log_stage "menu: loading lcd.ko"; check "$l: goes on" bootlog write
	grep -q '^1 sync' "$W/events" || check "$l: sync for the new folder" false
	[ "$(grep -c '^1 sync' "$W/events")" -le 2 ] || check "$l: no sync later on" false
	if [ "$1" = yes ]; then check "$l: a stage is on the disk at once" ends 0001/stage.txt "12.00 menu: loading lcd.ko"
	else bb sync; check "$l: a stage is there" ends 0001/stage.txt "12.00 menu: loading lcd.ko"; fi
}
c_log_space() { # c_log_space <KiB free> <yes|no>
	log_world; mkdir -p "$LD/0001"; log_start; echo "$1" >"$W/free"; bootlog new; rc=$?; bb sync
	if [ "$2" = yes ]; then
		check "log, $1 KiB free: written" [ "$rc" = 0 ] && check "log, $1 KiB free: folder" has 0002/stage.txt "menu: starting"
		echo 100 >"$W/free"; check "log, no space later on: reported" not bootlog write
		bb sync; check "log, no space later on: nothing written" ends 0002/stage.txt "12.00 menu: starting"
	else
		check "log, $1 KiB free: reported" [ "$rc" != 0 ]; check "log, $1 KiB free: nothing written" folders "0001 "
		[ -z "$(ls "$LD/0001")" ] || check "log, $1 KiB free: nothing noted either" false
	fi
}
c_log_no_contents() {
	log_world; bootlog new; bb umount "$R/contents"; mkdir -p "$R/contents/musicOS/logs/0001"
	check "log, /contents not mounted: reported" not bootlog write
	check "log, /contents not mounted: nothing written" [ -z "$(ls "$R/contents/musicOS/logs/0001")" ]
	check "log, /contents not mounted: no new folder either" not bootlog new
	bootlog sony; check "log, /contents not mounted: nothing noted" [ -z "$(find "$R/contents" -type f)" ]
	log_start; bootlog new; rm -r "${R:?}/contents/musicOS/logs"
	check "log, folder deleted: reported" not bootlog write
	check "log, folder deleted: not made again" not test -e "$R/contents/musicOS/logs"
	log_start; check "log, no start of a log before: reported" not bootlog write
	check "log, unknown request: refused" not bootlog something
}
c_log_sony() {
	log_world; echo "cut
crashed here" >"$W/last_kmsg"; bb mount -t proc proc "$R/proc"
	bootlog sony; bb sync; check "log, straight to Sony: no folder for it" not test -e "$LD"
	bootlog new; log_start; bootlog sony
	check "log, straight to Sony: still none" folders "0001 "
	check "log, straight to Sony: noted in the last one" ends 0001/stage.txt "next start: straight to Sony, boot_mode=0 icx_boot_option=0 bootreason=power_key"
	bb sync; check "log, straight to Sony: with the kernel log from before" [ "$(grep -c 'crashed here' "$LD/0001/last_kmsg.txt")" = 2 ]
	log_start; bootlog new; bb sync
	check "log: the next start is noted, too" ends 0001/stage.txt "next start: boot_mode=0 icx_boot_option=0 bootreason=power_key"
	check "log: the next start has its own folder" folders "0001 0002 "
}
c_log_boot_log() {
	log_world; o=$W/disk/p29/musicOS; filler 100 small >"$o/boot.log"; echo older >"$o/boot.log.old"; log_start; bootlog new; bb sync
	check "boot.log, small: left alone" [ "$(wc -l <"$o/boot.log")" -eq 100 ]
	filler 4000 big >"$o/boot.log"; log_start; bootlog new; bb sync
	check "boot.log above 256 KiB: put aside" not test -e "$o/boot.log"
	check "boot.log above 256 KiB: one old copy" [ "$(wc -l <"$o/boot.log.old")" -eq 4000 ]
}
c_log_for_musicos() {
	log_world; bootlog new; bootlog write; check "log: nothing for musicOS in the menu" not test -e "$R/newroot/dev"
	mkdir "$R/newroot/dev"; bb mount -t tmpfs tmpfs "$R/newroot/dev"; bootlog write
	check "log: musicOS gets the number of the folder" grep -qx 0001 "$R/newroot/dev/musicos-log/folder"
	check "log: musicOS gets the last kernel line" grep -q 'wlan0: address' "$R/newroot/dev/musicos-log/last"
}
c_log_file() {
	f=$A55/bootlog.sh
	check "bootlog.sh: valid syntax" sh -n "$f"
	check "bootlog.sh: leaves restarts and the marker to init" no_code "$f" 'reboot|poweroff|switch_root|sysrq|boot\.menu|marker|bootshow|fsck|umount'
	check "bootlog.sh: never waits by itself" no_code "$f" 'sleep'
}
log_cases() {
	printf '%s\n' "c_log_number '' 0001" "c_log_number 0008 0009" "c_log_number 0099 0100" "c_log_number '0001 0999' 1000" \
		"c_log_number '0003 f:0012' 0013" "c_log_number 'old 12 00010' 0001" "c_log_number 9999 none" \
		"c_log_limits dd" "c_log_limits no-dd" "c_log_last_full dd" "c_log_last_full no-dd" "c_log_fsync yes" "c_log_fsync no-dd-fsync" "c_log_fsync no-dd" \
		"c_log_space 51199 no" "c_log_space 51200 yes"
	printf 'c_log_%s\n' ten masked new_lines gap no_contents sony boot_log for_musicos file
}

# --- A55: bootlog.sh called by init and the menu -----------------------------------------------------------
# Slower, so that the 2 s for a log job are enough where nothing is wrong, also
# on a busy computer: a job takes about 0.2 real seconds.
logs_world() { world a55; SECOND=1 CAP=400 LD=$W/disk/p29/musicOS/logs; }
jobs() { [ "$(awk -v b="$FIRST" '$1 == b && $2 == "bootlog" {print $3}' "$W/events" | uniq | tr '\n' ' ')" = "$1" ]; }
nth_last() { [ "$(tail -n "$2" "$LD/$1" | head -n 1 | cut -d' ' -f2-)" = "$3" ]; } # without the time
c_logs_menu() { # c_logs_menu <choice> <result> <last stage> <lines after it>
	l="log, $1 chosen"; logs_world; bootui frames 3 choose "$1"; power_on
	check "$l: $2" went "$2" || return
	check "$l: jobs" jobs "new write "
	check "$l: ends with $3" nth_last 0001/stage.txt "$4" "$3" || tail -n 3 "$LD/0001/stage.txt"
	# Not the signs of life, they name the stage as well.
	check "$l: every stage of the menu, once" [ "$(grep -v ' alive, ' "$LD/0001/stage.txt" | cut -d' ' -f2- | grep '^menu: ' | tr '\n' '|')" = \
		"menu: starting, next: $R/system, lcd.ko|menu: mounting $R/system|menu: loading lcd.ko|menu: mounting p27|menu: loading wm_key.ko|menu: bootui started|" ]
	for i in "init: choice $1" "menu: lcd.ko loaded" "== keydiag.txt" "== interrupts"; do
		check "$l: in the log: $i" grep -qxF "$i" "$LD/0001/boot.txt"
	done
	check "$l: kernel lines once" no_repeats 0001/kernel.txt
	check "$l: no serial number anywhere" no_serial
	check "$l: nothing written past the log" not test -e "$W/disk/p29/musicOS/keydiag.txt"
}
c_logs_for_musicos() {
	logs_world; bootui frames 2 choose a; power_on
	check "log, musicOS: gets the folder" grep -qx 0001 "$R/newroot/dev/musicos-log/folder"
	check "log, musicOS: how the image was mounted" grep -q '^musicos-boot: ready: ' "$LD/0001/boot.txt"
	check "log, musicOS: mounting the image has its stage" grep -q 'init: mounting the image for slot a$' "$LD/0001/stage.txt"
}
c_logs_other_mode() { # c_logs_other_mode mode|option|reason|noentry|ro|lossy: only boot.log may change
	logs_world; mkdir -p "$LD/0001"; filler 4000 big >"$W/disk/p29/musicOS/boot.log"; echo "crashed" >"$W/last_kmsg"
	case $1 in mode) echo 8 >"$W/boot_mode" ;; option) echo 1 >"$W/boot_option" ;; reason) reason usb ;; *) echo "$1" >"$W/p29mode" ;; esac
	cp -R "$W/disk/p29" "$W/before"; power_on
	check "no log, $1: Sony" went init.real
	check "no log, $1: not even tried" jobs ""
	rm -f "$W/before/musicOS/boot.log"; mv "$W/disk/p29/musicOS/boot.log" "$W/boot.log"
	check "no log, $1: boot.log not cut" [ "$(wc -l <"$W/boot.log")" -ge 4000 ]
	check "no log, $1: nothing else changed" diff -r "$W/before" "$W/disk/p29"
}
c_logs_sony() { # straight to Sony is noted in the last folder
	logs_world; bootui frames 1 choose sony; power_on
	check "log, second start: straight to Sony is noted" grep -q '^next start: straight to Sony, boot_mode=0' "$LD/0001/stage.txt"
	echo sony >"$W/disk/p29/musicOS/boot.once"; power_on
	check "log, boot.once=sony: noted" [ "$(grep -c '^next start: straight' "$LD/0001/stage.txt")" = 2 ]
	check "log, straight to Sony: one job" jobs "sony "; check "log, straight to Sony: no folder" folders "0001 "
}
used_during_ums() { # did a log job touch /contents while a computer had it?
	awk '/ ums on$/ {u = 1; next} / ums off$/ {u = 0} u && $2 ~ /^(bootlog|dd|df|dmesg|sync|mkdir|rm|mv|cp|wc|tail|head|sed)$/' "$W/events" | grep .
}
c_logs_ums() { # c_logs_ums [FAULT]: USB starts between two writes, and in the middle of one
	l="log and UMS${1:+, $1}"; logs_world; [ -z "${1:-}" ] || fault "$1"
	bootui frames 3 ums-on frames 25 ums-off frames 13 choose sony; power_on
	check "$l: Sony" went "reboot init.real" || return
	check "$l: USB was on" grep -q ' ums on$' "$W/events"
	check "$l: nothing written meanwhile" not used_during_ums
	check "$l: goes on afterwards" nth_last 0001/stage.txt 2 "END sony"
	check "$l: signs of life" grep -q 'alive, menu: bootui started' "$LD/0001/stage.txt"
}
c_logs_wait() { # chosen while a job is running
	logs_world; fault "1 df /contents 2+ slow1"; bootui frames 1 choose sony; power_on
	check "log, chosen during a write: Sony" went "reboot init.real"
	check "log, chosen during a write: END is the last line" nth_last 0001/stage.txt 2 "END sony"
	check "log, chosen during a write: kernel lines once" no_repeats 0001/kernel.txt
}
# A job that takes too long is not killed, only left behind.  The start has to end
# as it does without bootlog.sh, with the same state for the next system.
RESULT= # of the start without
without_log() { rm -f "$T/w/$ID.state"; logs_world; SECOND=0.2; rm "${R:?}/bootlog.sh"; bootui "$@"; power_on; RESULT=$SEQ; cp "$W/state" "$T/w/$ID.state" 2>/dev/null; rm -rf "${W:?}/disk"; }
as_without() { check "$1: as without a log, $RESULT" went "$RESULT" && { [ ! -e "$T/w/$ID.state" ] || check "$1: same state" cmp -s "$T/w/$ID.state" "$W/state"; }; }
c_logs_late() { # c_logs_late new|write|last <choice>: goes on for 40 s
	l="log job '$1' takes too long, $2 chosen"
	without_log frames 3 choose "$2"
	logs_world; bootui frames 3 ums-on ums-off frames 3 choose "$2"
	case $1 in
	new) fault "1 df /contents 1 slow40"; n=1 ;;
	write) fault "1 df /contents 2 slow40"; n=2 ;;
	last) bootui frames 3 choose "$2"; fault "1 cp /newroot/dev/musicos-log/ 1 slow40"; n= ;;
	esac
	power_on
	as_without "$l"
	[ -z "$n" ] || check "$l: USB is refused meanwhile" grep -q ' ums refused$' "$W/events"
	[ -z "$n" ] || check "$l: no other job in this start" [ "$(grep -c "^$FIRST bootlog" "$W/events")" = $n ]
	[ "$1" != last ] || check "$l: was the last one" grep -q "^$FIRST cp /newroot/dev/musicos-log/" "$W/events"
	check "$l: gives up in time" waited 0 60
}
c_logs_late_ends() { # init.contents goes with the job, so USB works again
	l="log job too long, but it ends"; logs_world; fault "1 df /contents 1 slow8"
	bootui frames 1 ums-on frames 5 ums-off frames 13 choose sony; power_on
	check "$l: Sony" went "reboot init.real"
	check "$l: USB waits for it" grep -q ' ums on$' "$W/events"
	check "$l: no other job in this start" [ "$(grep -c "^$FIRST bootlog" "$W/events")" = 1 ]
}
c_logs_late_sony() { # there is no menu then, and so nobody to ask for USB
	l="log job 'sony' takes too long"
	logs_world; rm "${R:?}/bootlog.sh"; : >"$W/disk/p29/musicOS/boot.menu"; power_on; RESULT=$SEQ; cp "$W/state" "$T/w/$ID.state"
	logs_world; mkdir -p "$LD/0001"; : >"$W/disk/p29/musicOS/boot.menu"; fault "* df /contents 1 $1"; power_on
	check "$l ($1): was running" jobs "sony "
	if [ "$1" = hang ]; then check "$l ($1): Sony" went "$RESULT"; else as_without "$l ($1)"; fi
	check "$l ($1): no menu" not menu; check "$l ($1): marker removed" not marker; check "$l ($1): gives up in time" waited 0 40
	menu_returns "$l ($1)"
}
c_logs_stuck() { # c_logs_stuck <choice> <result>: not even kill -9 ends it, so musicOS cannot start
	l="log job stuck in the kernel, $1 chosen"; logs_world; fault "1 dmesg - * hang"
	# key_report in menu.sh asks for the kernel log, too, and comes later.
	sed 's/\$BB dmesg/true/' "$R/menu.sh" >"$W/stub"; cat "$W/stub" >"$R/menu.sh"
	bootui frames 3 ums-on ums-off frames 3 choose "$1"; power_on
	check "$l: $2" went "$2"
	check "$l: USB refused" grep -q ' ums refused$' "$W/events"
	check "$l: the first stage is on the disk" grep -q " menu: starting, next: $R/system, lcd.ko\$" "$LD/0001/stage.txt"
}
c_logs_storage() { # c_logs_storage <label> <p29mode> [FAULT]: from the first log on
	l="log, storage $1"; without_log frames 3 choose sony
	logs_world; echo "$2" >"$W/p29mode"; [ -z "${3:-}" ] || fault "$3"; bootui frames 3 choose sony; power_on
	check "$l: as without a log, $RESULT" went "$RESULT"; check "$l: menu" menu
	check "$l: gives up in time" waited 0 70
}
c_logs_broken() { # c_logs_broken missing|syntax
	for i in a sony shutdown; do
		without_log frames 2 choose $i
		logs_world; if [ "$1" = missing ]; then rm "${R:?}/bootlog.sh"; else echo 'if then fi (' >"$R/bootlog.sh"; fi
		bootui frames 2 ums-on frames 2 ums-off frames 2 choose $i; power_on
		as_without "bootlog.sh $1, $i chosen"
		check "bootlog.sh $1, $i chosen: USB works" grep -q ' ums on$' "$W/events"
	done
}
logs_cases() {
	printf '%s\n' "c_logs_menu sony 'reboot init.real' 'END sony' 2" "c_logs_menu a switch_root 'init: switch_root' 1" \
		"c_logs_menu shutdown poweroff 'END shutdown' 1" c_logs_for_musicos c_logs_sony c_logs_wait c_logs_late_ends \
		c_logs_ums "c_logs_ums '1 df /contents 2+ slow1'" "c_logs_late_sony slow40" "c_logs_late_sony hang" \
		"c_logs_stuck sony 'reboot init.real'" "c_logs_stuck shutdown poweroff" "c_logs_stuck a 'reboot init.real'" \
		"c_logs_storage hangs rw '1 dd conv=fsync 2+ hang'" "c_logs_storage full full"
	for i in mode option reason noentry ro lossy; do echo "c_logs_other_mode $i"; done
	for i in new write; do for j in a sony shutdown; do echo "c_logs_late $i $j"; done; done
	echo "c_logs_late last a"; for i in missing syntax; do echo "c_logs_broken $i"; done
}
# --- A55: S00b-a55log on its own (PLAN-LOGI, step 4) ----------------------------------------------------------
# musicOS starts after bootlog.sh has made a folder.  S00musicos is the real one,
# the others are made up here.
SVC=$BOARD/a55/S00b-a55log
SETGID='$BB mount -t vfat -o rw,gid=3010 /dev/block/mmcblk0p29 /contents'
svc_world() {
	log_world; bootlog new; mkdir "$R/newroot/dev"; bb mount -t tmpfs tmpfs "$R/newroot/dev"; bootlog write; bb sync
	rm -rf "${R:?}/dev/musicos-log"; mv "$R/newroot/dev/musicos-log" "$R/dev/musicos-log"
	SECOND=0.25; musicos_root
	ln -s "$W/events" "$R/events"; ln -s "$W/run/dmesg" "$R/dmesg.more"; ln -s "$W/run/sleeps" "$R/sleeps"
	place "$SVC" etc/init.d/S00b-a55log
	place "$BOARD/rootfs-overlay/etc/init.d/S00musicos" etc/init.d/S00musicos
}
# Lines for a made-up service.  How long the log takes depends on the computer, so whoever needs
# it to have got somewhere waits for that and not for some seconds:
# a whole look around, from its beginning to its end
LOOKED='n=$($BB grep -c " S00b-a55log$" /sleeps); until [ "$($BB grep -c " S00b-a55log$" /sleeps)" -ge $((n + 2)) ]; do $BB sleep 0.1; done'
# the end of a job; the next one is 10 s away, unless there is a new stage (a path would be moved by place())
JOB_OVER='n=$($BB grep -c "^2 rm .*-log/cut" /events); until [ "$($BB grep -c "^2 rm .*-log/cut" /events)" -gt $n ]; do $BB sleep 0.1; done'
# text in a file of the log, on the disk
logged() { echo 'until $BB grep -q "'"$2"'" /contents/musicOS/logs/0001/'"$1"'; do $BB sleep 0.2; done'; } # logged FILE REGEX
OPT3_KNOWN='until [ -e /dev/musicos-log/opt3 ]; do $BB sleep 0.1; done'
service() { # service NAME START [STOP]: lines for a made-up service
	printf 'BB=/sbin/busybox\ncase $1 in\nstart)\n%s\n;;\nstop)\n%s\n;;\nesac\n' "$2" "${3:-:}" >"$W/stub"; place "$W/stub" "etc/init.d/$1"
}
svc() { # svc SECONDS [LINE...]: LINEs run after rcS
	CAP=$1; shift
	rcs
	{
		echo 'BB=/sbin/busybox; $BB mount -t tmpfs tmpfs /dev; $BB mount -t proc proc /proc; $BB mount -t sysfs sysfs /sys'
		echo '$BB mount -t vfat /dev/block/mmcblk0p29 /contents; $BB sh /etc/init.d/rcS'
		[ $# -eq 0 ] || printf '%s\n' "$@"
		echo 'while :; do $BB sleep 5; done'
	} >"$W/init.src"
	place "$W/init.src" init; BOOTS=1; boot; SEQ=$RES
	! grep -i "not found\|syntax" "$W/console" || check "S00b-a55log: no unknown program" false
}
stages() { grep -v ' alive, ' "$LD/0001/stage.txt" | sed -En 's/^12.34 (musicos: |END )/\1/p' | tr '\n' '|'; }
# A service may be over between two looks, so a short one can have a stage or none.
stages_but() { stages | tr '|' '\n' | grep -vxE "musicos: ($1)" | tr '\n' '|'; } # stages_but SHORT|SHORT...
writes() { grep -c '^2 dd conv=fsync' "$W/events"; }
gave_up() { [ "$(grep -c ' 1.000 S00b-a55log$' "$W/run/sleeps")" -le "$1" ]; } # stopped looking after so many seconds
c_svc_file() {
	check "S00b-a55log: valid syntax" sh -n "$SVC"
	for f in mounted room clean kernel_part state_part size; do
		check "S00b-a55log: $f as in bootlog.sh" [ -n "$(body $f "$SVC")" -a "$(body $f "$SVC")" = "$(body $f "$A55/bootlog.sh")" ]
	done
	check "S00b-a55log: leaves mounts, restarts and the marker alone" no_code "$SVC" \
		'reboot|poweroff|sysrq|boot\.menu|boot\.once|wake|umount|(^|[;&|({ ])(sync|mount|mkdir)([ ;&|)]|$)'
	for f in contents is_service may_write stage ready look; do
		check "S00b-a55log: $f starts no program" [ -z "$(body $f "$SVC" | sed 's/( job & )//; s/#.*//' |
			grep -E '`|\$\([^(]|[^|]\|[^|]|[^&]&([^&]|$)|(^|[;&|({!]|then|do|else)[[:space:]]*(cat|cp|date|dd|df|dmesg|grep|head|ls|mv|rm|sed|tail|tr|wc|awk)[[:space:]]')" ]
	done
	check "S00b-a55log: looks for what trial.c writes" grep -qF "LOG_I(\"trial\", \"$(sed -n "s/.*grep -q '\([^']*\)' .*/\1/p" "$SVC")\\n\")" \
		"$ROOT/player/frontends/lvgl/page/trial.c"
	check "S00b-a55log: asked for nothing: refused" not sh "$SVC" 2>/dev/null
}
c_svc_stages() {
	svc_world
	service S15nvp "$LOOKED"'; echo "<6>[    5.0] nvp: probe" >> /dmesg.more; echo "<6>[    5.1] TESTUNIT0123 last" >> /dmesg.more'
	service S90musicosd "$(logged stage.txt "alive, musicos: S90musicosd")"
	svc 60
	check "S00b-a55log: every service has its stage" [ "$(stages_but S00musicos)" = \
		"musicos: S15nvp|musicos: S90musicosd|musicos: services done|" ] || cat "$LD/0001/stage.txt"
	check "S00b-a55log: signs of life" grep -q '^12.34 alive, musicos: S90musicosd' "$LD/0001/stage.txt"
	check "S00b-a55log: goes on in the folder of the menu" [ "$(folders "0001 " && head -n 1 "$LD/0001/stage.txt")" = "12.00 menu: starting" ]
	check "S00b-a55log: kernel, each line once" [ "$(grep -c 'wm_key: probe' "$LD/0001/kernel.txt") $(grep -c 'nvp: probe' "$LD/0001/kernel.txt")" = "1 1" ]
	check "S00b-a55log: kernel, nothing missing noted" not has 0001/kernel.txt gap
	check "S00b-a55log: state of the services" has 0001/state.txt "musicos: S15nvp"
	check "S00b-a55log: last line of dmesg had the serial number" grep -q TESTUNIT0123 "$R/dev/musicos-log/last"
	check "S00b-a55log: nobody else can read what it keeps in memory" [ "$(ls -l "$R/dev/musicos-log/done" | cut -c1-10)" = "-rw-------" ]
	check "S00b-a55log: no serial number on the disk" no_serial
	check "S00b-a55log: S00musicos could mount /contents anew" not grep -q BUSY "$W/events"
	check "S00b-a55log: rcS has not waited for it" [ "$(grep -n '^2 dd\|^2 mount /contents rw,gid' "$W/events" | head -n 1 | grep -c mount)" = 1 ]
}
c_svc_hang() { # a service hangs: that is the last stage, and on the disk without a sync
	svc_world; service S00b-other '$BB sleep 4'; service S15nvp :; service S17dac '$BB insmod S17dac.ko'; service S90musicosd :; fault "2 insmod S17dac.ko * hang"; svc 40
	check "S00b-a55log, S17dac hangs: last stage" [ "$(stages | sed 's/|$//; s/.*|//')" = "musicos: S17dac" ]
	check "S00b-a55log, S17dac hangs: alive" [ "$(tail -n 1 "$LD/0001/stage.txt")" = "12.34 alive, musicos: S17dac" ]
	check "S00b-a55log, S17dac hangs: a service before S00musicos is none to wait for" not has 0001/stage.txt S00b
	check "S00b-a55log, S17dac hangs: S00musicos could mount /contents anew" not grep -q BUSY "$W/events"
	check "S00b-a55log, S17dac hangs: every 10 s, not more" [ "$(grep -c alive "$LD/0001/stage.txt")" -le 5 ]
}
c_svc_s00_hangs() {
	svc_world; fault "2 mount /mnt 1 hang"; fault "2 mount /tmp 1 hang"; svc 15
	check "S00b-a55log, S00musicos hangs: nothing for 15 s" [ "$(writes)" = 0 ]
	svc_world; fault "2 mount /tmp 1 hang"; svc 70
	check "S00b-a55log, S00musicos hangs: is in the log" [ "$(tail -n 1 "$LD/0001/stage.txt")" = "12.34 musicos: S00musicos" ]
	check "S00b-a55log, S00musicos hangs: written once" [ "$(grep -c '^2 df' "$W/events")" = 1 ]
	# With /contents mounted anew there is no need to wait.  Nothing else sleeps here.
	svc_world; fault "2 mount /data 1 hang"; svc 40
	check "S00b-a55log, S00musicos hangs later: is in the log" [ "$(stages)" = "musicos: S00musicos|" ]
	check "S00b-a55log, S00musicos hangs later: at once" [ "$(awk '$2 == "mount" {n = 0} $2 == "sleep" {n++} $2 == "dd" {print n; exit}' "$W/run/calls")" -le 12 ]
}
c_svc_no_gid() { # S00musicos could only mount it in another way: the next service tells that it is over
	svc_world; fault "2 mount /contents 2 fail"; fault "2 mount /contents 3 fail"; service S15nvp '$BB sleep 9999'; svc 40
	check "S00b-a55log, /contents without the group: mounted" grep -q '^2 mount /contents rw,umask=0000' "$W/events"
	check "S00b-a55log, /contents without the group: is in the log" grep -q 'musicos: S15nvp$' "$LD/0001/stage.txt"
}
c_svc_slow_write() { # what happens meanwhile is noted all the same: it ends only after the loop has gone on for three services
	svc_world; fault "2 dd conv=fsync 1 until:note_third"; for i in S15nvp S17dac; do service $i "$LOOKED"; done
	service S90musicosd "$LOOKED"'; $BB note third'; svc 60
	check "S00b-a55log, slow write: the loop goes on meanwhile" grep -q '^2 note third' "$W/events"
	check "S00b-a55log, slow write: every service has its stage" [ "$(stages_but S00musicos)" = \
		"musicos: S15nvp|musicos: S17dac|musicos: S90musicosd|musicos: services done|" ] || cat "$LD/0001/stage.txt"
}
c_svc_dmesg_hangs() { # the stage goes first
	svc_world; fault "2 dmesg - * hang"; service S15nvp '$BB sleep 9999'; svc 30
	check "S00b-a55log, dmesg hangs: the stage is in the log" [ -n "$(stages)" ]
}
c_svc_signals() {
	svc_world; svc 60 '$BB sleep 3; $BB kill -HUP -1; $BB kill -INT -1; $BB kill -TERM -1; $BB note sent'
	check "S00b-a55log, signals to everyone: goes on" [ "$(sed -n '/^2 note sent/,$p' "$W/events" | grep -c '^2 dd conv=fsync')" -ge 2 ]
}
c_svc_flood() { # of the kernel
	svc_world; service S15nvp '$BB awk "BEGIN {for (i = 0; i < 9000; i++) printf \"<6>[%8d.0] flood %d, %40s\\n\", i, i, i}" > /run/flood; $BB cat /run/flood >> /dmesg.more; $BB sleep 25'; svc 45
	f=$LD/0001/kernel.txt
	check "S00b-a55log, flood of the kernel: only its end" [ "$(grep -c 'flood 8999,' "$f") $(grep -c 'flood 0,' "$f")" = "1 0" ]
	check "S00b-a55log, flood of the kernel: says so" [ "$(grep -c '^== cut ==$' "$f")" = 1 ]
	check "S00b-a55log, flood of the kernel: whole lines" whole_after_cut "$f" '^<6>\[ *[0-9]*\.0\] flood [0-9]*, '
}
whole_after_cut() { grep -A 1 '^== cut ==$' "$1" | tail -n 1 | grep -q "$2"; } # whole_after_cut FILE REGEX
c_svc_opt3_late() { # first jobs before /opt3 is mounted: what is old stays old
	svc_world; p27=$W/disk/p27/musicOS/data; mkdir -p "$p27"; echo "old daemon" >"$p27/musicosd.log"; fault "2 mount /opt3 1 until:rm_/dev/musicos-log/cut"
	service S90musicosd "$OPT3_KNOWN"'; echo "new daemon" >> /opt3/musicOS/data/musicosd.log; '"$(logged services.txt "new daemon")"; svc 75 '$BB sync'
	check "S00b-a55log, /opt3 mounted late: had begun before" [ "$(sed '/^2 mkdir \/opt3\/musicOS/q' "$W/events" | grep -c '^2 dd conv=fsync')" -ge 1 ]
	check "S00b-a55log, /opt3 mounted late: only what is new" [ "$(grep -c 'new daemon' "$LD/0001/services.txt") $(grep -c 'old daemon' "$LD/0001/services.txt")" = "1 0" ]
}
c_svc_unmounted() { # by something that leaves no mark
	svc_world; service S15nvp '( $BB sleep 12; '"$JOB_OVER"'; until $BB umount /contents; do $BB sleep 0.2; done; $BB note off; $BB sleep 20; '"$SETGID"'; $BB note on ) &'
	svc 70; check "S00b-a55log, /contents away for a while: nothing written" [ "$(sed -n '/^2 note off/,/^2 note on/p' "$W/events" | grep -c '^2 dd conv=fsync')" = 0 ]
	check "S00b-a55log, /contents away for a while: goes on afterwards" [ "$(sed -n '/^2 note on/,$p' "$W/events" | grep -c '^2 dd conv=fsync')" -ge 1 ]
}
c_svc_s00_slow() { # goes on just when a job had been allowed, but had not written yet
	svc_world; fault "2 mount /tmp 1 until:df_/contents"; fault "2 df /contents 1 until:mount_/data"; service S15nvp '$BB sleep 90'; svc 90
	check "S00b-a55log, S00musicos goes on late: looked at the space before" grep -q '^2 df' "$W/events" || return
	check "S00b-a55log, S00musicos goes on late: that job writes nothing" \
		[ "$(awk '/^2 df /{n++} /^2 dd /{print n; exit}' "$W/events")" = 2 ]
	check "S00b-a55log, S00musicos goes on late: mounted anew" not grep -q BUSY "$W/events"
	check "S00b-a55log, S00musicos goes on late: nothing lost" [ "$(stages)" = "musicos: S00musicos|musicos: S15nvp|" ] || cat "$LD/0001/stage.txt"
}
# As ums_start() and ums_stop() in the player do it.
USB='echo on > /run/musicos/ums.active; $BB sleep 0.5; $BB note ums on
	n=0; until $BB umount /contents; do n=$((n + 1)); [ $n -lt 7 ] || break; $BB sleep 0.1; done
	[ $n -lt 7 ] || $BB note ums refused; $BB note away; $BB sleep 25; $BB note ums off
	'"$SETGID"'; $BB rm /run/musicos/ums.active'
numbered() { # numbered FILE WORD: "[   10.0] WORD" or "10 WORD", then 11 and so on, none missing or twice
	grep -oE "[0-9][0-9](\\.0\\])? $2\$" "$1" | awk '$1 + 0 != NR + 9 {bad = 1} END {exit bad || NR < 3}'
}
c_svc_usb() { # c_svc_usb during|after|before: USB while a file is being written, right after that, and before the first one
	l="S00b-a55log and USB, $1 a write"; svc_world
	[ "$1" != during ] || fault "2 dd conv=fsync * slow0.8"
	wait='until [ "$($BB grep -c "^2 dd conv=fsync" /events)" -ge 5 ]; do $BB sleep 0.1; done'
	[ "$1" = during ] || wait="$wait; \$BB sleep 1"
	if [ "$1" = before ]; then # the job is still looking at the space
		fault "2 df /contents 1 until:note_away"; wait='until $BB grep -q "^2 df" /events; do $BB sleep 0.1; done'
		service S17dac "$LOOKED; \$BB sleep 10"; service S18usb "$LOOKED; \$BB sleep 23"
	fi
	service S15nvp "( $wait
		$USB ) &"
	service S16carddet '( n=10; while :; do echo "<6>[   $n.0] during" >> /dmesg.more; echo "$n card" >> /var/log/carddet.log; n=$((n + 1)); $BB sleep 7; done ) &'
	svc 115 '$BB sleep 60; $BB sync'
	check "$l: was tried" grep -q '^2 note on' "$W/events" || return
	check "$l: USB gets /contents" not grep -q 'note refused' "$W/events"
	check "$l: nothing touches it meanwhile" [ -z "$(sed -n '/^2 note on/,/^2 note off/p' "$W/events" |
		grep -v 'umount\|rm /run\|^2 mount' | grep '^2 d[df] \|/contents')" ]
	check "$l: goes on afterwards" [ "$(sed -n '/^2 note off/,$p' "$W/events" | grep -c '^2 dd conv=fsync')" -ge 2 ]
	check "$l: no job meanwhile" [ "$(sed -n '/^2 note on/,/^2 note off/p' "$W/events" | grep -c '^2 rm /dev/musicos-log/cut')" -le 1 ]
	services=; [ "$1" != before ] || services="musicos: S17dac|musicos: S18usb|"
	check "$l: no stage lost" [ "$(stages_but 'S00musicos|S15nvp|S16carddet')" = "${services}musicos: services done|" ] || cat "$LD/0001/stage.txt"
	check "$l: no line of the kernel lost" numbered "$LD/0001/kernel.txt" during || cat "$LD/0001/kernel.txt"
	check "$l: no line of a service lost" numbered "$LD/0001/services.txt" card || cat "$LD/0001/services.txt"
	[ "$1" != before ] || check "$l: first state not lost" grep -qE '^== 12.34 musicos: (S00musicos|S15nvp|S16carddet|S17dac)$' "$LD/0001/state.txt"
}
calls() { awk '$2 == "note" {on = 1; next} on && $2 != "sleep" && $2 != "sync" {print}' "$W/run/calls"; } # since `note`
c_svc_confirmed() { # c_svc_confirmed new|quiet: with new lines in the kernel log, or without
	l="S00b-a55log, confirmed, $1"; svc_world
	[ "$1" = quiet ] || service S15nvp '( n=10; while :; do $BB sleep 7; n=$((n + 1)); echo "<6>[   $n.0] more" >> /dmesg.more; done ) &'
	service S91musicos-ui '( $BB sleep 15; $BB note ok; echo ok > /run/trial-boot.ok ) &'
	service S92usb '$BB sleep 9999'
	svc 225
	calls | awk '{if ($1 - last > 5000) print int(($1 - first) / 1000), first = $1; last = $1}' >"$W/bursts" # seconds between the jobs
	check "$l: is in the log" [ "$(stages | sed 's/|$//; s/.*|//')" = "musicos: confirmed" ]
	check "$l: no signs of life" [ "$(tail -n 1 "$LD/0001/stage.txt")" = "12.34 musicos: confirmed" ]
	check "$l: programs only once a minute" [ "$(wc -l <"$W/bursts")" -ge 3 -a "$(wc -l <"$W/bursts")" -le 5 -a "$(sed 1d "$W/bursts" | awk '$1 < 58' | wc -l)" -eq 0 ] ||
		cat "$W/bursts"
	check "$l: does not ask for the service any more" [ "$(calls | grep -c ' tr ')" = 0 ]
	n=$(sed -n '/^2 note/,$p' "$W/events" | grep -c '^2 dd conv=fsync')
	if [ "$1" = quiet ]; then check "$l: writes nothing without new lines" [ "$n" -le 3 ]
	else check "$l: writes new lines" [ "$n" -ge 5 ]; fi
}
c_svc_logs() { # the logs of the services
	svc_world; p27=$W/disk/p27/musicOS/data; mkdir -p "$p27"; echo "old daemon" >"$p27/musicosd.log"; filler 900 oldpower >"$p27/power.log"
	printf '2026-01-01 S00 start\nold rootfs\n' >"$W/disk/p29/musicOS/rootfs.log"
	service S17dac 'printf "dac one\nunit TESTUN" > /var/log/dac.log; '"$OPT3_KNOWN; $JOB_OVER; $JOB_OVER"'; printf "IT0123 two\nMAC 02:00:5e:10:0a:ff\ndac three" >> /var/log/dac.log'
	service S90musicosd 'cd /opt3/musicOS/data; echo "new daemon" >> musicosd.log; echo "after rotation" > power.log; echo "early" > shell.log
		'"$(logged services.txt "^early")"'; echo "[trial] screen shown" >> shell.log; '"$(logged stage.txt "screen shown")"'
		$BB awk "BEGIN {m = \"02:00:5e:10:0a:ff\"; for (i = 0; i < 6500; i++) print \"flood\", i, m, m, m, m}" > /run/flood; $BB cat /run/flood >> shell.log' # half as long once cleaned
	svc 90 "$(logged services.txt "^flood 6499 "); $JOB_OVER; \$BB sync"; f=$LD/0001/services.txt # a new file: fsync does not save its name
	check "S00b-a55log, logs: whole lines" grep -qx 'dac one' "$f"
	check "S00b-a55log, logs: no unfinished one" not grep -q 'dac three' "$f"
	check "S00b-a55log, logs: no serial number in two halves" not grep -q 'TESTUN\|IT0123' "$f"
	check "S00b-a55log, logs: no addresses" grep -qx 'MAC \[mac\]' "$f"
	check "S00b-a55log, logs: nothing from earlier starts" not grep -q 'old daemon\|oldpower\|old rootfs' "$f"
	check "S00b-a55log, logs: what is new" [ "$(grep -cE '^(new daemon|after rotation|early)$' "$f")" = 3 ]
	check "S00b-a55log, logs: rootfs.log of this start" [ "$(grep -c 'S00 start$' "$f") $(grep -c 'rootfs ready' "$f")" = "1 1" ]
	check "S00b-a55log, logs: a flood is cut, its end stays" [ "$(grep -c '^== cut ==$' "$f") $(grep -c '^flood 6499 ' "$f") $(grep -c '^flood 0 ' "$f")" = "1 1 0" ]
	check "S00b-a55log, logs: whole lines after the cut" whole_after_cut "$f" '^flood [0-9]* \[mac\]'
	check "S00b-a55log, logs: the screen was shown" grep -q 'musicos: screen shown$' "$LD/0001/stage.txt"
	check "S00b-a55log, logs: shown once" [ "$(grep -v alive "$LD/0001/stage.txt" | grep -c 'screen shown')" = 1 ]
}
c_svc_limits() {
	svc_world; filler 12600 first >>"$LD/0001/kernel.txt"; filler 800 first >>"$LD/0001/stage.txt"; filler 6300 first >"$LD/0001/services.txt"
	service S15nvp 'echo newest >> /var/log/nvp.log; $BB sleep 25; echo newest >> /var/log/nvp.log; echo "<6>[   99.0] newest" >> /dmesg.more'; svc 45
	for i in "stage.txt 64 done" "kernel.txt 1024 newest" "services.txt 512 newest"; do set -- $i
		check "S00b-a55log, limits: $1 at most $2 KiB" below "0001/$1" "$2"
		check "S00b-a55log, limits: $1 has the newest line" grep -q "$3" "$LD/0001/$1"
		check "S00b-a55log, limits: $1 keeps its beginning" grep -q 'first line 0,' "$LD/0001/$1"
		check "S00b-a55log, limits: $1 says so once" [ "$(grep -c '^== cut ==$' "$LD/0001/$1")" = 1 ]
	done
	check "S00b-a55log, limits: nothing else left behind" [ "$(ls "$LD/0001" | wc -l)" -eq 5 ]
}
c_svc_ends() { # c_svc_ends <why>: no log, and no further tries
	l="S00b-a55log, $1"; svc_world; n=2
	case $1 in
	"no folder known") rm -r "${R:?}/dev/musicos-log" ;;
	"junk for a folder") echo ../../x >"$R/dev/musicos-log/folder" ;;
	"folder deleted") rm -r "${LD:?}/0001"; n=15 ;;
	"no space") echo 51199 >"$W/free"; n=15 ;;
	"read-only") echo ro >"$W/p29mode"; n=15 ;;
	"sleep fails") fault "2 sleep 1 * fail" ;;
	esac
	cp -R "$W/disk/p29/musicOS/logs" "$W/before"; service S15nvp '$BB sleep 12'; service S90musicosd '$BB note reached'; svc 40
	check "$l: nothing written" diff -r "$W/before" "$LD"
	case $1 in "sleep fails") check "$l: gives up" [ "$(grep -c ' sleep ' "$W/run/calls")" -le 40 ] ;; *) check "$l: gives up" gave_up $n ;; esac
	case $1 in folder*|"no space"|read-only) check "$l: says so" grep -q 'musicos-log: .*, no log from here on' "$W/kmsg" ;; esac
	check "$l: the start goes on" grep -q '^2 note reached' "$W/events"
}
c_svc_dd_hangs() {
	svc_world; fault "2 dd conv=fsync 2+ hang"; service S15nvp '$BB sleep 12'; service S90musicosd '$BB note reached'; svc 60
	check "S00b-a55log, a write hangs: the start goes on" grep -q '^2 note reached' "$W/events"
	check "S00b-a55log, a write hangs: no other one" [ "$(writes)" = 2 ]
	check "S00b-a55log, a write hangs: no other job" [ "$(grep -c '^2 df' "$W/events")" -le 2 ]
}
c_svc_trial_end() { # with 6 s left there is one more sign of life, begun after the job with the last stage was over
	svc_world; service S15nvp "( $(logged stage.txt "musicos: S90musicosd"); $JOB_OVER"'; echo 6 > /run/trial-boot.left; '"$JOB_OVER"'; $BB note end; echo 5 > /run/trial-boot.left; $BB sleep 2; echo 1 > /run/trial-boot.left; $BB sleep 45; $BB note ok; echo ok > /run/trial-boot.ok ) &'
	service S90musicosd '$BB sleep 9999'; svc 50
	check "S00b-a55log, 5 minutes over: last line" [ "$(tail -n 1 "$LD/0001/stage.txt")" = "12.34 END trial timeout" ]
	check "S00b-a55log, 5 minutes over: nothing big left in memory" [ -z "$(cd "$R/dev/musicos-log" && ls | grep -E '^(dmesg|new|whole|sizes|cut)$')" ]
	check "S00b-a55log, 5 minutes over: silence" [ "$(sed -n '/^2 note end/,$p' "$W/events" | grep -c '^2 df')" = 1 ]
	BOOTS=1; CAP=100; no_faults; rm -rf "${LD:?}/0001"; mkdir "$LD/0001"; : >"$LD/0001/stage.txt"; boot
	check "S00b-a55log, confirmed at the last moment" [ "$(stages | sed 's/|$//; s/.*|END/END/')" = "END trial timeout|musicos: confirmed" ] || cat "$LD/0001/stage.txt"
}
# The real musicos-shutdown.  What it does, how it ends and how long it waits has to be the same without the log.
# Waiting is what it asks of sleep itself: the clock also counts how slow the computer is, so it is only a loose limit.
shut() { # shut <with|without> <poweroff|reboot> <what a write does> [--force]
	svc_world; [ "$1" = with ] || rm "$R/etc/init.d/S00b-a55log"
	sed 's/kill "/$BB &/; s/killall/$BB &/; s/^PATH=/BB=\/sbin\/busybox\n&/' "${DOWN:-$BOARD/rootfs-overlay/usr/bin/musicos-shutdown}" >"$W/stub"
	mkdir -p "$R/usr/bin"; { sed -n 1p "$W/stub"; cat "$T/functions"; sed 1d "$W/stub"; } >"$W/stub2"; place "$W/stub2" usr/bin/musicos-shutdown
	[ -z "$3" ] || fault "2 dd conv=fsync $3"
	[ -z "${HANG:-}" ] || fault "2 $HANG"
	[ -z "${DEV:-}" ] || { echo "device=$DEV" >"$W/stub"; place "$W/stub" etc/musicos-release; }
	# 4 s: a slow write that has just begun and the last words, which come up to 2 s later, both fit in.
	service S90musicosd : '$BB sleep 4'; service S91musicos-ui : 'echo "<6>[   99.0] stopping" >> /dmesg.more; $BB note down'
	service S92usb '( '"$WHEN"'; $BB note begin; $BB sh /usr/bin/musicos-shutdown '"$2 ${4:-}"'; : ) &' # a process of its own, whose sleep is counted
	svc 90; mv "$W/run/calls" "$T/w/$ID.calls.$1"
	sed -n '/^2 note begin/,$p' "$W/events" | grep -E '^2 (mount|umount|sync|poweroff|reboot|losetup|outcome|BUSY)' >"$T/w/$ID.steps.$1"
	WENT=$SEQ TOOK=$(awk '$2 == "note" && !b {b = $1} b && ($2 == "poweroff" || $2 == "reboot") {print int(($1 - b) / 100); exit}' "$T/w/$ID.calls.$1") # 0.1 s
	SLEPT=$(LC_ALL=C awk 'FNR == NR {b = b || $2 == "note"; if (b && !p && ($2 == "poweroff" || $2 == "reboot")) p = $3; next}
		$1 == p {s += $2} END {if (p) printf "%.1f", s}' "$T/w/$ID.calls.$1" "$W/run/sleeps")
}
c_svc_shutdown() { # c_svc_shutdown <poweroff|reboot> <idle|write|hang> [--force]
	l="S00b-a55log, $*"; how=; WHEN='$BB sleep 16'
	shut without "$1" "" "${3:-}"; went0=$WENT took0=$TOOK slept0=$SLEPT
	case $2 in
	write) how='* slow1'; WHEN='until [ "$($BB grep -c "^2 dd conv=fsync" /events)" -ge 5 ]; do $BB sleep 0.1; done' ;;
	hang) how='5 hang'; WHEN='until [ "$($BB grep -c "^2 dd conv=fsync" /events)" -ge 5 ]; do $BB sleep 0.1; done; $BB sleep 0.5' ;;
	esac
	shut with "$1" "$how" "${3:-}"
	check "$l: $1, as without a log" [ "$WENT" = "$went0" -a "$WENT" = "$1" ]
	check "$l: waits as long itself (${SLEPT:-?} and ${slept0:-?} s)" [ -n "$SLEPT" -a "$SLEPT" = "$slept0" ]
	check "$l: not much slower (${TOOK:-?} and ${took0:-?} tenths of a second)" [ "${TOOK:-999}" -le $((took0 + 80)) ]
	if [ "$2" = hang ]; then sed '/^2 BUSY/d' "$T/w/$ID.steps.with" >"$W/steps"; else cp "$T/w/$ID.steps.with" "$W/steps"; fi
	check "$l: the same steps" cmp "$T/w/$ID.steps.without" "$W/steps" || diff -U 999 "$T/w/$ID.steps.without" "$W/steps"
	[ "$2" != hang ] || return
	if [ -n "${3:-}" ]; then check "$l: no write is begun" [ "$(sed -n '/^2 note begin/,$p' "$W/events" | grep -c '^2 dd')" = 0 ]; return; fi
	check "$l: last line" [ "$(tail -n 1 "$LD/0001/stage.txt")" = "12.34 END shutdown" ]
	check "$l: only that, without a look at the space" [ "$(sed -n '/^2 note down/,$p' "$W/events" | grep -c '^2 df') $(grep -c stopping "$LD/0001/kernel.txt")" = "0 0" ]
}
# The restart 10 s after a codec that never answers (PLAN-DZWIEK, step 7), without the log.
MARK='$BB mkdir -p /run/musicos; echo > /run/musicos/dac-table'
tenner() { grep -c ' 10.000 ' "$W/run/sleeps"; } # its parent may be gone, so whoever asks
before() { # before <poweroff|reboot> [--force]: musicos-shutdown without the part of NW-A55, see boot-unchanged-test.sh
	sed '/^	# NW-A55: /,/^	# NW-A55 end$/d' "$BOARD/rootfs-overlay/usr/bin/musicos-shutdown" >"$T/w/$ID.old"
	DOWN=$T/w/$ID.old shut without "$1" "" "${2:-}"; mv "$T/w/$ID.steps.without" "$T/w/$ID.steps.before"; slept0=$SLEPT took0=$TOOK
}
# The other part of NW-A55: p27 read-only before the umount, which takes away only one of its two mounts.
steps_before() { # what `before` has done, on an A55 with that
	awk -v a55="$([ "$DEV" != a55 ] || echo 1)" 'a55 && $0 == "2 umount /opt3" {print "2 sync -\n2 mount /opt3 remount,ro"} 1' "$T/w/$ID.steps.before"
}
c_down() { # c_down <device> <mark|none> <poweroff|reboot> [--force]: nothing else changes while the kernel switches off
	l="musicos-shutdown, $*"; DEV=$1 WHEN='$BB sleep 16'; [ "$2" = none ] || WHEN="$WHEN; $MARK"
	before "$3" "${4:-}"; shut without "$3" "" "${4:-}"
	check "$l: $3" [ "$WENT" = "$3" ]
	steps_before >"$W/steps"
	check "$l: /opt3 is unmounted once" [ "$(grep -c '^2 umount /opt3$' "$W/steps")" = 1 ]
	check "$l: the same steps, on an A55 p27 read-only first" cmp "$W/steps" "$T/w/$ID.steps.without"
	check "$l: no word about p27" not grep -q "p27 stays in use" "$W/kmsg"
	check "$l: waits as long itself (${SLEPT:-?} and ${slept0:-?} s)" [ -n "$SLEPT" -a "$SLEPT" = "$slept0" ]
	check "$l: not much slower (${TOOK:-?} and ${took0:-?} tenths of a second)" [ "${TOOK:-999}" -le $((took0 + 20)) ]
	n=0; [ "$1 $2" != "a55 mark" ] || n=1
	check "$l: restart in 10 s: $n" [ "$(tenner)" -le $n ]
	[ $n = 0 ] || check "$l: says so" grep -q "a volume table has not arrived, restart in 10 s if $3 hangs" "$W/kmsg"
}
c_down_stuck() { # c_down_stuck <device> <mark|none> <poweroff|reboot> <result> [--force]: the kernel does not switch off
	l="musicos-shutdown, $3 hangs, $1, $2${5:+, $5}"; DEV=$1 WHEN='$BB sleep 16'; [ "$2" = none ] || WHEN="$WHEN; $MARK"
	before "$3" "${5:-}"; HANG="$3 - * hang" shut without "$3" "" "${5:-}"
	check "$l: $4" [ "$WENT" = "$4" ]
	steps_before | sed '/^2 outcome/d' >"$W/steps"
	check "$l: the same steps before that" cmp "$W/steps" "$T/w/$ID.steps.without"
	if [ "$4" = sysrq ]; then check "$l: after 10 s" [ "$(tenner)" = 1 ]; else check "$l: no restart" [ "$(tenner)" = 0 ]; fi
}
c_down_umount() { # nor does it get as far as that: the limit of 12 s ends in the same place
	DEV=a55 WHEN="\$BB sleep 16; $MARK" HANG="umount /opt3 * hang
2 poweroff - * hang" shut without poweroff ""
	check "musicos-shutdown, umount and poweroff hang: restart" [ "$WENT $(tenner)" = "sysrq 1" ]
}
c_down_opt3() { # c_down_opt3 <fail|hang>: p27 cannot be made read-only, by the third mount of /opt3 in this start
	DEV=a55 WHEN='$BB sleep 16' HANG="mount /opt3 3 $1" shut without poweroff ""
	check "musicos-shutdown, p27 read-only: $1: switches off" [ "$WENT" = poweroff ]
	check "musicos-shutdown, p27 read-only: $1: that was the one" [ "$(grep -A 1 '^2 sync -$' "$T/w/$ID.steps.without" | grep -c '^2 mount /opt3 remount,ro$')" = 1 ]
	n=1; [ "$1" = fail ] || n=0
	check "musicos-shutdown, p27 read-only: $1: says so: $n" [ "$(grep -c 'opt3 remount ro failed, p27 stays in use' "$W/kmsg")" = $n ]
	check "musicos-shutdown, p27 read-only: $1: unmounted after that: $n" [ "$(grep -c '^2 umount /opt3$' "$T/w/$ID.steps.without")" = $n ]
}
c_down_not() { # a service cannot be stopped: the player stays on, so no restart either
	svc_world; echo device=a55 >"$W/stub"; place "$W/stub" etc/musicos-release
	sed 's/kill "/$BB &/; s/killall/$BB &/; s/^PATH=/BB=\/sbin\/busybox\n&/' "$BOARD/rootfs-overlay/usr/bin/musicos-shutdown" >"$W/stub"
	mkdir -p "$R/usr/bin"; { sed -n 1p "$W/stub"; cat "$T/functions"; sed 1d "$W/stub"; } >"$W/stub2"; place "$W/stub2" usr/bin/musicos-shutdown
	service S90musicosd : 'exit 1'
	service S92usb "( $MARK; "'$BB sh /usr/bin/musicos-shutdown poweroff; $BB note gave-up ) &'; svc 45
	check "musicos-shutdown, not switched off: it gave up" grep -q '^2 note gave-up' "$W/events"
	check "musicos-shutdown, not switched off: no restart" [ "$SEQ $(tenner)" = "hang 0" ]
}
down_cases() {
	for i in "zx300a mark" "wm1a mark" "a55 none" "a55 mark"; do
		for j in poweroff reboot "poweroff --force" "reboot --force"; do echo "c_down $i $j"; done; done
	for i in poweroff reboot; do echo "c_down_stuck a55 mark $i sysrq"; echo "c_down_stuck a55 mark $i sysrq --force"; done
	echo "c_down_stuck a55 none poweroff hang"; echo "c_down_stuck zx300a mark reboot hang"
	echo "c_down_opt3 fail"; echo "c_down_opt3 hang"; echo c_down_umount; echo c_down_not
}
c_svc_not_down() { # musicos-shutdown gives up when a service cannot be stopped
	svc_world; service S15nvp '( $BB sleep 12; '"$JOB_OVER"'; echo stopping > /run/musicos/shutdown-phase; $BB note begin; echo > /run/musicos/shutdown
		$BB sleep 25; $BB note end; $BB rm /run/musicos/shutdown ) &'; svc 75
	check "S00b-a55log, not switched off: silence while it is tried" [ "$(sed -n '/^2 note begin/,/^2 note end/p' "$W/events" | grep -c '^2 dd conv=fsync')" -le 1 ]
	check "S00b-a55log, not switched off: goes on" [ "$(stages | sed 's/|$//; s/.*|END/END/')" = "END shutdown|musicos: not switched off, goes on" ]
	check "S00b-a55log, not switched off: signs of life" [ "$(tail -n 1 "$LD/0001/stage.txt")" = "12.34 alive, musicos: not switched off, goes on" ]
}
c_svc_stopped() { # a slow write ends only after musicos-shutdown has stopped the services
	svc_world; fault "2 dd conv=fsync 3 until:note_stopped"; service S15nvp '( until [ "$($BB grep -c "^2 dd conv=fsync" /events)" -ge 3 ]; do $BB sleep 0.1; done
		echo stopping > /run/musicos/shutdown-phase; echo > /run/musicos/shutdown; '"$LOOKED"'; echo stopped > /run/musicos/shutdown-phase; $BB note stopped ) &'; svc 60
	check "S00b-a55log, services stopped: was tried" grep -q '^2 note stopped' "$W/events"
	check "S00b-a55log, services stopped: no write is begun" [ "$(sed -n '/^2 note stopped/,$p' "$W/events" | grep -c '^2 dd')" = 0 ]
}
svc_cases() {
	for i in file stages hang s00_hangs s00_slow no_gid slow_write dmesg_hangs signals flood opt3_late unmounted "usb during" "usb after" "usb before" "confirmed new" "confirmed quiet" logs limits \
		"ends 'no folder known'" "ends 'junk for a folder'" "ends 'folder deleted'" "ends 'no space'" "ends read-only" "ends 'sleep fails'" dd_hangs trial_end \
		"shutdown poweroff idle" "shutdown poweroff write" "shutdown poweroff hang" "shutdown reboot write" "shutdown reboot hang" \
		"shutdown poweroff idle --force" "shutdown poweroff write --force" not_down stopped; do echo "c_svc_$i"; done
}
# --- ZX300A and WM1A: the authors' files, as they behave today -------------------------------------------------
# Also proves that the stand-ins can tell these endings apart.
c_authors() {
	world authors; echo sony >"$W/disk/p29/musicOS/boot.once"; power_on
	check "boot.once=sony: Sony" went init.real
	check "boot.once=sony: no menu" not menu
	check "boot.once=sony: request removed" not test -e "$W/disk/p29/musicOS/boot.once"
	printf 'what=init.real\npid1=yes\nprocesses=0\ncwd=/\npanic=7\n' >"$W/expected"
	check "boot.once=sony: same process, nothing left over" cmp -s "$W/state" "$W/expected"
	world authors; power_on
	check "Sony chosen: restart, then Sony" went "reboot init.real"
	world authors; bootui frames 2 choose a; power_on
	check "musicOS chosen: started" went switch_root
	check "musicOS chosen: rescue flag on disk" grep -qsx sony "$W/disk/p29/musicOS/boot.once"
	power_on
	check "musicOS hung: Sony next time" went init.real
	world authors; bootui frames 2 choose shutdown; power_on
	check "Shutdown: switched off" went poweroff
	world authors; echo a >"$W/disk/p29/musicOS/boot.default"; bootui frames 2 crash; power_on
	check "menu crashes: remembered musicOS" went switch_root
	world authors; rm "${W:?}/disk/p27/musicOS/rootfs-a.ext4"; bootui frames 2 choose a; power_on
	check "image missing: Sony" went init.real
}
# The reason for the A55 files: these hang on the authors' version.
c_authors_hang() {
	world authors; CAP=60; fault "* mount /contents 1 hang"; power_on
	check "mount hangs: stays there (known)" went hang
	world authors; CAP=60; bootui hang; power_on
	check "menu hangs: stays there (known)" went hang
}
# The reason for the marker: without storage a restart does not know why it came.
c_authors_loop() {
	world authors; bootui frames 1 choose sony; fault "* mount /contents * fail"; power_on
	check "/contents cannot be mounted, Sony chosen: restarts for ever (known)" \
		went "reboot reboot reboot reboot reboot reboot ..."
}
# A check that cannot fail proves nothing: small wrong handoffs must be noticed.
c_controls() {
	for wrong in 'sleep 99 &' 'trap "" TERM' 'cd /tmp' 'mount -t proc proc /proc' 'echo 1 > /panic'; do
		world authors; ln -s "$W/panic" "$R/panic"
		case $wrong in sleep*|mount*) line="/sbin/busybox $wrong" ;; *) line=$wrong ;; esac
		printf 'cd /\n%s\nexec /init.real\n' "$line" >"$W/init.src"
		place "$W/init.src" init; power_on
		check "test notices: $wrong" unclean
	done
	world authors; printf 'cd /\nexec /init.real\n' >"$W/init.src"; place "$W/init.src" init; power_on
	check "test accepts a correct handoff" clean
	trap '' HUP INT QUIT TERM; power_on; trap - HUP INT QUIT TERM
	check "test accepts it too when its own caller ignores signals" clean
	printf '/sbin/busybox sh -c "exec /init.real"\n' >"$W/init.src"; place "$W/init.src" init; power_on
	check "test notices: Sony not started as PID 1" unclean
}

# --- runner ------------------------------------------------------------------------------------------------------
authors_cases() { printf '%s\n' c_authors c_authors_hang c_authors_loop c_controls; }
refused_cases() { # label | lines with device=a55, with device=, install=yes, install= | the file
	while IFS='|' read -r l n f; do
		set -- $n
		printf '%s\n' "c_refused '$l' 'device=a55 $1 of $2 lines, install=yes $3 of $4' '$f'" # echo may read the \n
	done <<-'END'
		install=no|1 1 0 1|device=a55\ninstall=no\n
		for NW-ZX300A|0 1 1 1|device=zx300a\ninstall=yes\n
		no install|1 1 0 0|device=a55\n
		no device|0 0 1 1|install=yes\n
		install twice|1 1 2 2|device=a55\ninstall=yes\ninstall=yes\n
		device twice|2 2 1 1|device=a55\ndevice=a55\ninstall=yes\n
		install no and yes|1 1 1 2|device=a55\ninstall=no\ninstall=yes\n
		install yes and no|1 1 1 2|device=a55\ninstall=yes\ninstall=no\n
		two devices, a55 last|1 2 1 1|device=zx300a\ndevice=a55\ninstall=yes\n
		two devices, a55 first|1 2 1 1|device=a55\ndevice=zx300a\ninstall=yes\n
		space after install|1 1 0 1|device=a55\ninstall=yes \n
		space before install|1 1 0 1|device=a55\n install=yes\n
		space after device|0 1 1 1|device=a55 \ninstall=yes\n
		space before device|0 1 1 1| device=a55\ninstall=yes\n
		CR after install|1 1 0 1|device=a55\ninstall=yes\r\n
		CR after device|0 1 1 1|device=a55\r\ninstall=yes\n
		one more character in install|1 1 0 1|device=a55\ninstall=yes1\n
		one more character in device|0 1 1 1|device=a55x\ninstall=yes\n
		a second install inside a line|1 1 1 2|device=a55\ninstall=yes\n#install=no\n
		a second device inside a line|1 2 1 1|device=a55\ninstall=yes\nold device=wm1a\n
		both in one line|0 1 0 1|device=a55 install=yes\n
		backslash|1 1 0 1|device=a55\ninstall=y\\es\n
		contradiction without a line end|1 1 1 2|device=a55\ninstall=yes\ninstall=no
		empty line only|0 0 0 0|\n
	END
	echo "c_refused 'empty file' 'device=a55 0 of 0 lines, install=yes 0 of 0' rootfs-emptyrelease"
	echo "c_refused 'no file' 'musicos-release is missing or a link' rootfs-norelease"
	echo "c_refused 'a link' 'musicos-release is missing or a link' rootfs-linkrelease"
	printf 'c_%s\n' refused_next release_real
}
a55_cases() {
	echo c_files
	log_cases
	logs_cases
	svc_cases; down_cases
	for i in 1 2 3 4 5 6 7 8 9 10 11; do echo "c_mode $i"; done
	for i in usb kernel_panic ""; do echo "c_reason '$i'"; done
	for i in power_key wdt_by_pass_pwk; do echo "c_reason_ok $i"; done
	for i in syntax missing; do echo "c_menu_broken $i"; done
	for i in noentry ro lossy; do echo "c_no_marker_possible $i"; done
	for i in a sony; do echo "c_watchdog_immortal $i"; done
	for i in umount watchdog; do echo "c_restart_dead_dirty $i"; done
	for i in 0 8; do echo "c_log_hang $i"; done
	for i in lcd.ko wm_key.ko; do echo "c_module_hang $i"; done
	for i in junk rootfs-noinit; do echo "c_slot_bad $i"; done
	refused_cases
	echo "c_slot a opt3/musicOS/rootfs-a.ext4 a p27/rootfs-a.ext4 p27/rootfs-b.ext4"
	echo "c_slot b opt3/musicOS/rootfs-b.ext4 b p27/rootfs-a.ext4 p27/rootfs-b.ext4"
	echo "c_slot a opt3/musicOS/rootfs-b.ext4 b p27/rootfs-b.ext4"
	echo "c_slot a contents/musicOS/rootfs-a.ext4 a p29/rootfs-a.ext4"
	echo "c_slot a opt3/musicOS/rootfs-a.ext4 a p27/rootfs-a.ext4 p29/rootfs-a.ext4"
	for i in $(ls "$T/image/etc/init.d" | grep -v S00); do echo "c_trial_hang $i"; done
	for i in missing syntax hangs; do echo "c_trial_log $i"; done
	for i in "mount /mnt 1" "mount /run 1" "mount /tmp 1" "umount /contents 1" "mount /contents 2" "mount /data 1" "mount /opt3 1"; do
		echo "c_trial_hang_s00 $i"
	done
	for i in read-only "writes vanish" "writes vanish next to an older boot.ok" "sync hangs" "renaming hangs" "the last word cannot be written" "writing the last word hangs" "the folder is unreadable" "/contents is not mounted"; do
		echo "c_trial_refused '$i'"
	done
	for i in 20 3 2 1 0; do for j in 0 2 5; do echo "c_trial_last $i $j"; done; done
	# With a sync of 0 s the restart is over before anything could be confirmed.
	for j in 1 2 5; do echo "c_trial_last restart $j"; done
	printf 'c_trial%s\n' "_last_word hang" "_last_word fail" "" _sync_hangs "_reboot hang" "_reboot ignore" _all_hangs _counter_dies _signals \
		_marker_deleted _confirmed _file
	printf 'c_%s\n' mode_unreadable mode_empty option option_unreadable \
		choose_sony choose_music shutdown once \
		step2_hang step3_hang step4_hang umount_hang sync_hang rm_hang \
		"contents_gone sony fail" "contents_gone sony hang" "contents_gone sony lossy" "contents_gone sony ro" \
		"contents_gone a fail" "contents_gone a lossy" contents_second_mount contents_second_mount_late contents_flaky \
		contents_late contents_late_mode contents_fails_then_hangs \
		full marker_stays marker_damaged contents_broken no_folder power_cut \
		menu_prepared menu_without_p27 image_access p27_hang system_hang first_frame first_frame_late bootui_missing \
		"bootui_ends 'menu crashes' frames 2 crash" \
		"bootui_ends 'menu ends without a choice' frames 2" \
		"bootui_ends 'menu ends with an error' frames 2 choose a exit 3" \
		"bootui_ends 'unknown choice' frames 2 choose xyz" \
		menu_freezes menu_gap menu_endless \
		"image missing missing" "image damaged damaged" "image 'without init' noinit" \
		"image_hang losetup -" "image_hang mount /newroot" switch_root \
		restart_broken restart_dead init_hangs init_dies \
		ums ums_fresh_limit ums_stop_hangs ums_crash ums_marker_lost ums_init_hangs \
		"usb_left 'reboot init.real' 'Sony chosen' frames 1 choose sony" \
		"usb_left 'reboot init.real' 'menu crashes' crash" \
		"usb_left 'reboot init.real' 'PID 1 hangs' stop-init frames 999" \
		"usb_left_no_restart sony" "usb_left_no_restart shutdown" usb_left_sysrq \
		"usb_at_start mode" "usb_at_start once" "usb_at_start broken" "usb_at_start noentry" \
		usb_late "usb_stays_on refuse" "usb_stays_on hang" usb_unreadable usb_dog
}
# The services of the finished image: post-build.sh on the overlay, with
# made-up programs.
image() {
	mkdir -p "$T/image/usr/bin" "$T/image/bin" "$T/image/sbin" "$T/image/lib"
	cp -R "$BOARD/rootfs-overlay/etc" "$T/image/etc"
	for f in usr/bin/musicosd usr/bin/musicos-airplayd usr/bin/musicos-launcher usr/bin/musicos-shell \
		usr/bin/musicos-ui-classic usr/bin/musicos-ctl usr/bin/sha256sum bin/busybox sbin/init sbin/mkfs.ext4 \
		etc/init.d/rcS lib/ld-linux-armhf.so.3; do echo fake >"$T/image/$f"; chmod +x "$T/image/$f"; done
	DEVICE=a55 "$BOARD/post-build.sh" "$T/image" >"$T/image.log" 2>&1 || return 1
	rm "$T/image/etc/init.d/rcS"
	[ -f "$T/image/etc/init.d/S17dac" ]
}
# A shell may have a command built in and not look for the stand-in at all, as
# the ash of busybox 1.36.1 in Ubuntu does with sleep: 5 minutes would then be
# real ones.  A function comes before a built-in command, so it calls the
# stand-in; the services get these functions as their second line.  If that does
# not help either, stop: the results would mean nothing.
own_commands() {
	mkdir "$T/path"; : >"$T/functions"
	for a in $COMMANDS; do
		printf '#!/bin/sh\n' >"$T/path/$a"; chmod +x "$T/path/$a"
		# Only asked for, never run: one of them is reboot.
		# shellcheck disable=SC2086 # the shell may be "busybox ash"
		is=$($BOOT_TEST_SH -c "PATH=$T/path; type $a" 2>&1)
		case $is in *"$T/path/$a"*) continue ;; esac
		line="$a() { /sbin/$a \"\$@\"; }"
		# shellcheck disable=SC2086
		now=$($BOOT_TEST_SH -c "PATH=$T/path; $line
			type $a" 2>&1)
		case $now in
		*function*) echo "$line" >>"$T/functions"; echo "note  $BOOT_TEST_SH: $is; stand-in called by a function" ;;
		*) echo "$BOOT_TEST_SH uses its own $a and cannot be made to call the stand-in: $is" >&2; return 1 ;;
		esac
	done
}
baselines() {
	GROUP=setup
	ID=baseline; world authors; echo sony >"$W/disk/p29/musicOS/boot.once"; power_on
	[ "$SEQ" = init.real ] && cp "$W/state" "$T/baseline" || return 1
	ID=baseline-music; world authors; bootui frames 1 choose a; power_on
	[ "$SEQ" = switch_root ] && grep '^mount=/newroot' "$W/state" | sort >"$T/baseline-music"
}

if [ "${1:-}" = --job ]; then # --job <group> <number> <case>, started below
	case ${T:?} in "$ROOT"/.tmp/boot-test.*) ;; *) echo "unexpected test directory $T" >&2; exit 2 ;; esac
	GROUP=$2 ID=$3
	eval "$4" >"$T/out/$ID" 2>&1
	[ -s "$T/out/$ID" ] || say FAIL "$4: no result" >"$T/out/$ID"
	# In every case: no umount, no USB and no second log job while one is running.
	! grep 'LOG JOB' "$T/w/$ID/events" 2>/dev/null || say FAIL "$4: log job left running" >>"$T/out/$ID"
	# What our own start code said, to tell a stalled computer from a mistake.
	! grep -q '^FAIL' "$T/out/$ID" || sed 's/^/        /' "$T/w/$ID/kmsg" 2>/dev/null >>"$T/out/$ID"
	exit 0
fi

mkdir -p "$ROOT/.tmp"
T=$(mktemp -d "$ROOT/.tmp/boot-test.XXXXXX") || exit 2
chmod 755 "$T"
export T
if [ -n "${KEEP:-}" ]; then trap 'echo "kept: $T"' EXIT
else trap 'chmod -R u+w "$T"; rm -rf "${T:?}"' EXIT; fi
trap 'exit 1' INT TERM
mkdir "$T/w" "$T/out"
${CC:-cc} -O1 -Wall -o "$T/fake" "$ROOT/scripts/boot-fallback-fake.c" || exit 2
own_commands || { echo "no test with this shell, choose another one in BOOT_TEST_SH" >&2; exit 2; }
image || { tail -n 5 "$T/image.log"; echo "post-build.sh fails: test setup broken"; exit 2; }
baselines || { echo "the authors' files do not reach Sony or musicOS here: test setup broken"; exit 2; }

case ${1:-all} in
all) { authors_cases | sed 's/^/zx300a,wm1a|/'; a55_cases | sed 's/^/a55|/'; } ;;
authors) authors_cases | sed 's/^/zx300a,wm1a|/' ;;
a55) a55_cases | sed 's/^/a55|/' ;;
trial) a55_cases | grep '^c_trial' | sed 's/^/a55|/' ;;
only) echo "a55|${2:?case missing}" ;;
*) echo "usage: $0 [a55|trial|authors|only CASE|--mutate ...]" >&2; exit 2 ;;
esac >"$T/all-jobs"
BOOT_TEST_CASES=${BOOT_TEST_CASES:-} awk -F'|' '$2 ~ ENVIRON["BOOT_TEST_CASES"]' "$T/all-jobs" >"$T/jobs"
[ -s "$T/jobs" ] || { echo "no case matches $BOOT_TEST_CASES" >&2; exit 2; }
# Three arguments per job: group, number, case.
awk -F'|' '{printf "%s|%04d|%s\n", $1, NR, $2}' "$T/jobs" | tr '|\n' '\000\000' |
	xargs -0 -n 3 -P "${BOOT_TEST_JOBS:-$(getconf _NPROCESSORS_ONLN)}" sh "$0" --job
[ ! -e "$T/abort" ] || { cat "$T"/out/*; exit 2; }
# The second try.  With more than 3 failures the run has failed in any case, so
# after 10 of them there is nothing more to learn.
case_of() { sed -n "$((1$1 - 10000))p" "$T/jobs"; } # case_of NUMBER: "group|case"
AGAIN=${BOOT_TEST_AGAIN:-1}; [ "${1:-}" != only ] || AGAIN=0
tried=0 saved=0
: >"$T/first"; : >"$T/saved"
[ "$AGAIN" = 0 ] || for id in $(grep -l '^FAIL' "$T"/out/* | sed 's@.*/@@'); do
	[ $tried -lt 10 ] || { echo "note  more than 10 cases failed: no second try for the others" >>"$T/first"; break; }
	tried=$((tried + 1)); job=$(case_of "$id")
	{ echo "note  ${job#*|}: failed, once more alone.  The first try:"; grep -v '^ok ' "$T/out/$id" | sed 's/^/first try: /'; } >>"$T/first"
	sh "$0" --job "${job%%|*}" "$id" "${job#*|}"
	[ ! -e "$T/abort" ] || { cat "$T"/out/*; exit 2; }
	grep -q '^FAIL' "$T/out/$id" || { saved=$((saved + 1)); echo "${job#*|}" >>"$T/saved"; }
done
cat "$T/first" "$T"/out/* >"$T/all"
[ "${1:-}" != only ] || { cat "$T/w/0001/events"; tail -n 20 "$T/w/0001/console"; }
cat "$T/all"
bad=0
for g in zx300a,wm1a a55; do
	p=$(grep -c "^ok  *$g: " "$T/all"); f=$(grep -c "^FAIL  *$g: " "$T/all"); bad=$((bad + f))
	[ $((p + f)) -eq 0 ] || echo "boot-fallback-test, $g: $p passed, $f failed"
done
if grep -h UNMODELLED "$T"/w/*/events | sort | uniq -c | grep .; then
	echo "applets missing in boot-fallback-fake.c, results above are not reliable"; bad=1
fi
[ $saved -eq 0 ] || echo "passed only at the second try, $saved: $(paste -s -d ';' "$T/saved" | sed 's/;/; /g')"
[ $saved -le 3 ] || { echo "more than 3 cases needed a second try: this run counts as failed"; bad=1; }
[ "$bad" -eq 0 ]
