#!/bin/sh
#
# musicOS post-build: prune development files and record what was built.
# Called by Buildroot with the target directory as the first argument.

set -eu

TARGET_DIR="$1"
BOARD_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
MUSICOS_DIR="$(CDPATH= cd -- "$BOARD_DIR/../../.." && pwd)"
BR_VERSION="$(cat "$BOARD_DIR/buildroot-version")"
# buildroot.sh exports both names; accept either so a manual invocation cannot
# disagree with the tree that built us (2026-11-26 review P0-08).
DEVICE="${DEVICE:-${MUSICOS_DEVICE:-zx300a}}"
export DEVICE
export MUSICOS_DEVICE="$DEVICE"
case "$DEVICE" in
	zx300a) BOARD_NAME="NW-ZX300A (MT8590)" ;;
	wm1a)   BOARD_NAME="NW-WM1A (MT8590)" ;;
	a55)    BOARD_NAME="NW-A55 (MT8590)" ;;
	*)
		echo "post-build: unknown DEVICE '$DEVICE'" >&2
		exit 1
		;;
esac

# NW-A55: may this image be put on a player?  No, unless whoever builds it says
# so; nothing in this repository does.  start-musicos.sh is to refuse the others.
INSTALL=
if [ "$DEVICE" = "a55" ]; then
	INSTALL="${MUSICOS_A55_INSTALL:-no}"
	case "$INSTALL" in
		yes|no) ;;
		*)
			echo "post-build: MUSICOS_A55_INSTALL must be yes or no (got '$INSTALL')" >&2
			exit 1
			;;
	esac
fi

# --- release identity -----------------------------------------------------
GIT_REV="$(git -C "$MUSICOS_DIR" describe --always --dirty 2>/dev/null || echo unknown)"
cat > "$TARGET_DIR/etc/musicos-release" <<EOF
name=musicOS
board=$BOARD_NAME
device=$DEVICE
buildroot=$BR_VERSION
git=$GIT_REV
EOF
[ -z "$INSTALL" ] || echo "install=$INSTALL" >> "$TARGET_DIR/etc/musicos-release"



# --- mount points baked into the read-only image --------------------------
# The rootfs is mounted ro, so neither the initramfs nor S00 can create these
# directories at boot. Missing /contents was the cause of a slot-A boot hang.
# opt3 is the p27 slot/state mount (ADR-0095/0096): the image must carry the
# mount point because the initramfs can only bind an existing directory in a
# read-only root.  It used to exist on the ZX300A tree by hand, which made the
# WM1A image silently run with state=tmpfs (2026-12-01).
for d in contents contents_ext data opt3 system mnt run tmp var; do
	mkdir -p "$TARGET_DIR/$d"
done

# --- split stack verification ---------------------------------------------
# The split binaries come from the same Buildroot package as the player: a
# clean tree must produce all four, and their hashes go into the release
# manifest so the flasher cannot pair a ZX300A daemon with a WM1A shell
# (2026-12-03 split review P0-01).
for b in musicosd musicos-airplayd musicos-launcher musicos-shell musicos-ui-classic musicos-ctl; do
		if [ ! -x "$TARGET_DIR/usr/bin/$b" ]; then
			echo "post-build: split stack incomplete: /usr/bin/$b missing" >&2
			echo "post-build: the package must build daemon airplayd-dev launcher-dev shell-dev ui-classic-dev ctl-dev" >&2
			exit 1
		fi
		printf '%s=%s\n' "$b" \
			"$(md5sum "$TARGET_DIR/usr/bin/$b" | cut -d' ' -f1)" \
			>> "$TARGET_DIR/etc/musicos-release"
	done
	WATCHDOG="$TARGET_DIR/etc/init.d/S96musicosd-watchdog"
	if [ ! -x "$WATCHDOG" ]; then
		echo "post-build: split watchdog missing: $WATCHDOG" >&2
		exit 1
	fi
	printf 'watchdog=%s\n' "$(md5sum "$WATCHDOG" | cut -d' ' -f1)" \
		>> "$TARGET_DIR/etc/musicos-release"
echo "post-build: split stack installed from the Buildroot package ($DEVICE)"

# --- musicos-webd (ADR-0103) verification ---------------------------------
if grep -q '^BR2_PACKAGE_MUSICOS_WEBD=y' "$TARGET_DIR/../.config" 2>/dev/null; then
	if [ ! -x "$TARGET_DIR/usr/bin/musicos-webd" ]; then
		echo "post-build: /usr/bin/musicos-webd missing" >&2
		exit 1
	fi
	printf 'musicos-webd=%s\n' \
		"$(md5sum "$TARGET_DIR/usr/bin/musicos-webd" | cut -d' ' -f1)" \
		>> "$TARGET_DIR/etc/musicos-release"
fi

# --- Avahi dynamic service dir on read-only rootfs (ADR-0102 / ADR-0103) --
if [ -d "$TARGET_DIR/etc/avahi" ]; then
	rm -rf "$TARGET_DIR/etc/avahi/services"
	ln -s /run/avahi/services "$TARGET_DIR/etc/avahi/services"
fi

# --- build identity --------------------------------------------------------
# Written from the binary that was actually installed, so the manifest cannot
# describe a different build than the one in the rootfs.  flash-slot-termux.sh
# compares `device=` with the panel size before touching a slot
# (2026-11-26 review P0-08).
BUILD_INFO="${MUSICOS_BUILD_INFO:-}"
if [ -n "$BUILD_INFO" ]; then
	mkdir -p "$(dirname -- "$BUILD_INFO")" 2>/dev/null || true
	{
		echo "device=$DEVICE"
		echo "board=$BOARD_NAME"
		echo "buildroot=$BR_VERSION"
		echo "git=$GIT_REV"
		[ -z "$INSTALL" ] || echo "install=$INSTALL"
		for b in musicosd musicos-airplayd musicos-launcher musicos-shell musicos-ui-classic musicos-ctl musicos-webd; do
				[ -x "$TARGET_DIR/usr/bin/$b" ] || continue
				printf '%s=%s\n' "$b" \
					"$(md5sum "$TARGET_DIR/usr/bin/$b" | cut -d' ' -f1)"
			done
		if [ -x "$TARGET_DIR/etc/init.d/S96musicosd-watchdog" ]; then
			printf 'watchdog=%s\n' \
				"$(md5sum "$TARGET_DIR/etc/init.d/S96musicosd-watchdog" | cut -d' ' -f1)"
		fi
	} > "$BUILD_INFO"
fi

# --- EQ tone apply helper + stock table loader ----------------------------
# Both are built out of tree (the Sony kernel is not a Buildroot kernel).
# If they are absent, S89eq logs the failure and EQ stays unavailable, but the
# rest of the image still boots.
EQ_KO="$MUSICOS_DIR/kernel/cxd3778gf_tone_apply/cxd3778gf_tone_apply.ko"
EQ_TOOL="$MUSICOS_DIR/tools/eq/musicos-eq-stock"
if [ "$DEVICE" = "a55" ]; then
	# Not part of the first NW-A55 version, and never tested on it.  An
	# output tree shared with another device may still hold its copies.
	rm -f "$TARGET_DIR/usr/lib/musicos/cxd3778gf_tone_apply.ko" \
	      "$TARGET_DIR/usr/bin/musicos-eq-stock"
	rm -rf "$TARGET_DIR/usr/lib/musicos/wifi"
	EQ_KO=/nonexistent
	EQ_TOOL=/nonexistent
fi
if [ -f "$EQ_KO" ]; then
	install -D -m 0644 "$EQ_KO" \
		"$TARGET_DIR/usr/lib/musicos/cxd3778gf_tone_apply.ko"
	echo "post-build: installed CXD3778GF tone apply module"
else
	echo "post-build: EQ module missing; build kernel/cxd3778gf_tone_apply first" >&2
fi
if [ -x "$EQ_TOOL" ]; then
	install -D -m 0755 "$EQ_TOOL" "$TARGET_DIR/usr/bin/musicos-eq-stock"
	echo "post-build: installed musicos-eq-stock"
else
	echo "post-build: musicos-eq-stock missing; build tools/eq first" >&2
fi

# --- CONSYS Wi-Fi out-of-tree kernel modules (ADR-0101, ZX300A & WM1A) ----
WIFI_KO_DIR="$MUSICOS_DIR/kernel/wifi/out"
if [ "$DEVICE" = "zx300a" ] || [ "$DEVICE" = "wm1a" ]; then
	wifi_ok=1
	for ko in cfg80211.ko mtk_wmt_wifi_soc.ko wlan_mt.ko; do
		if [ ! -f "$WIFI_KO_DIR/$ko" ]; then
			wifi_ok=0
			break
		fi
	done
	if [ "$wifi_ok" -eq 1 ]; then
		for ko in cfg80211.ko mtk_wmt_wifi_soc.ko wlan_mt.ko; do
			install -D -m 0644 "$WIFI_KO_DIR/$ko" \
				"$TARGET_DIR/usr/lib/musicos/wifi/$ko"
		done
		echo "post-build: installed $DEVICE CONSYS Wi-Fi modules"
	else
		echo "post-build: Wi-Fi modules missing; run kernel/wifi/build.sh first" >&2
	fi
fi

# --- Persistent SSH authorized_keys symlink on read-only rootfs -----------
mkdir -p "$TARGET_DIR/root"
chmod 0700 "$TARGET_DIR/root"
rm -rf "$TARGET_DIR/root/.ssh"
ln -s /opt3/musicOS/data/ssh "$TARGET_DIR/root/.ssh"

# --- device GL blobs are runtime-only -------------------------------------
# The default image loads libEGL/libGLESv2 -> libMali_linux.so from p19
# /system (S90player).  An incremental target tree may still contain an old
# blob from a previous build with BR2_PACKAGE_MALI_BLOB=y; do not carry it into
# the image unless the package is explicitly enabled again.
if ! grep -q '^BR2_PACKAGE_MALI_BLOB=y' "$TARGET_DIR/../.config" 2>/dev/null; then
	rm -f "$TARGET_DIR/usr/lib/libMali_linux.so" \
	      "$TARGET_DIR/usr/lib/libEGL.so" \
	      "$TARGET_DIR/usr/lib/libEGL.so.1" \
	      "$TARGET_DIR/usr/lib/libEGL.so.1.4" \
	      "$TARGET_DIR/usr/lib/libGLESv2.so" \
	      "$TARGET_DIR/usr/lib/libGLESv2.so.2" \
	      "$TARGET_DIR/usr/lib/libGLESv2.so.2.0"
fi

# --- open-source license texts & third-party notices ----------------------
# Ship musicOS license texts inside the rootfs so the device About -> Open
# Source Licenses screen and distributed images carry required notices.
LIC_DIR="$TARGET_DIR/usr/share/licenses/musicOS"
mkdir -p "$LIC_DIR"
for pair in \
	"LICENSE.md:LICENSE.md" \
	"THIRD_PARTY_NOTICES.md:THIRD_PARTY_NOTICES.md" \
	"player/COPYING:GPL-3.0-or-later.txt" \
	"player/LICENSE.md:PLAYER-LICENSE.md" \
	"player/LICENSE-EXCEPTION.md:PLAYER-LICENSE-EXCEPTION.md" \
	"player/sdk/LICENSE:SDK-MIT.txt" \
	"player/shared/wire/LICENSE:WIRE-MIT.txt" \
	"webd/LICENSE:WEBD-MIT.txt" \
	"webui/LICENSE:WEBUI-MIT.txt" \
	"LICENSES/GPL-2.0-only.txt:GPL-2.0-only.txt" \
	"LICENSES/MIT.txt:MIT.txt"; do
	src="$MUSICOS_DIR/${pair%%:*}"
	dst="$LIC_DIR/${pair#*:}"
	if [ -f "$src" ]; then
		install -m 0644 "$src" "$dst"
	fi
done

# --- prune build-only files ----------------------------------------------
rm -rf "$TARGET_DIR/usr/share/man" \
       "$TARGET_DIR/usr/share/doc" \
       "$TARGET_DIR/usr/share/info" \
       "$TARGET_DIR/usr/share/aclocal" \
       "$TARGET_DIR/usr/include" \
       "$TARGET_DIR/usr/lib/cmake" \
       "$TARGET_DIR/usr/lib/pkgconfig" \
       "$TARGET_DIR/usr/lib/lvgl" \
       "$TARGET_DIR/usr/share/lvgl"

find "$TARGET_DIR" -name '*.la' -type f -delete 2>/dev/null || true
find "$TARGET_DIR" -name '*.a' -type f -delete 2>/dev/null || true

# Empty documentation/news leftovers from packages are already covered above;
# /usr/share/alsa must stay: alsa-lib reads alsa.conf from there at runtime.

# musicOS manages Wi-Fi/SSH via S36wifi + musicosd; drop Buildroot's generic
# network, cron, and auto-start dropbear scripts.
rm -f "$TARGET_DIR/etc/init.d/S40network" \
      "$TARGET_DIR/etc/init.d/S50crond" \
      "$TARGET_DIR/etc/init.d/S50dropbear"

# Init scripts must stay executable even if the overlay was checked out on a
# filesystem/tool that dropped the mode bits.
chmod 0755 "$TARGET_DIR/etc/init.d/S00musicos" "$TARGET_DIR/etc/init.d/S15nvp" \
	"$TARGET_DIR/etc/init.d/S34wmt" "$TARGET_DIR/etc/init.d/S35bt" \
	"$TARGET_DIR/etc/init.d/S36wifi" "$TARGET_DIR/etc/init.d/S50avahi-daemon" \
	"$TARGET_DIR/etc/init.d/S89eq" \
	"$TARGET_DIR/etc/init.d/S90player" "$TARGET_DIR/etc/init.d/S91adbd" \
	"$TARGET_DIR/etc/init.d/S95player-watchdog" \
	2>/dev/null || true

# Programs that play, record or change the volume without asking dac_guard.c.
# The only list: NW-A55 removes them, and further down none may be left.
# arecord is a link to aplay; aserver plays for other programs.
SOUND_PROGRAMS="aplay arecord amixer alsamixer alsactl alsaloop alsaucm speaker-test aserver bluealsa-aplay mpg123 out123 tinyplay tinymix"

# First NW-A55 version: no Bluetooth, Wi-Fi or hardware EQ.  Their scripts load
# kernel modules built for other models, so they are removed rather than
# disabled.  The overlay restores them on the next build for another device.
# S40bluetoothd is from bluez5_utils; what else a package may bring is decided by
# a55/services, further down.
if [ "$DEVICE" = "a55" ]; then
	for s in S34wmt S35bt S36wifi S40bluetoothd S40btaddr S41bluealsa S89eq; do
		rm -f "$TARGET_DIR/etc/init.d/$s"
	done
	echo "post-build: a55: radio and hardware EQ services removed"
	# Restarts into Sony's system unless the user confirms that musicOS works.
	install -m 0755 "$BOARD_DIR/a55/S00a55-trial" "$TARGET_DIR/etc/init.d/S00a55-trial"
	# Takes only volume tables whose checksum it knows; the one from the overlay
	# would fall back to a table of NW-ZX300A, which could be far too loud.
	install -m 0755 "$BOARD_DIR/a55/S17dac" "$TARGET_DIR/etc/init.d/S17dac"
	# Where packages put programs; one somewhere else stops the build.
	for p in $SOUND_PROGRAMS; do
		rm -f "$TARGET_DIR/bin/$p" "$TARGET_DIR/sbin/$p" "$TARGET_DIR/usr/bin/$p" "$TARGET_DIR/usr/sbin/$p"
	done
	echo "post-build: a55: sound programs removed"
	# Buildroot writes the name of musicos_defconfig, which is for NW-ZX300A.
	echo "musicOS (NW-A55)" > "$TARGET_DIR/etc/issue"
	# Nothing uses these two: no script checks an ext4 (e2fsck stays, for a
	# person), and nobody sets a language, so C is used, which glibc has built in.
	rm -f "$TARGET_DIR/sbin/fsck.ext4" "$TARGET_DIR/usr/lib/locale/locale-archive"
	# Writes down how far the start got; nothing waits for it.
	install -m 0755 "$BOARD_DIR/a55/S00b-a55log" "$TARGET_DIR/etc/init.d/S00b-a55log"
else
	rm -f "$TARGET_DIR/etc/init.d/S00a55-trial" "$TARGET_DIR/etc/init.d/S00b-a55log"
fi
chmod 0755 "$TARGET_DIR/usr/bin/player-watchdog" \
	"$TARGET_DIR/usr/bin/musicos-ssh" \
	"$TARGET_DIR/usr/bin/usb-watch" \
	"$TARGET_DIR/usr/bin/usb-mode-busy" \
	"$TARGET_DIR/usr/bin/musicos-shutdown" \
	"$TARGET_DIR/usr/bin/usb-recover" \
	"$TARGET_DIR/usr/sbin/musicos-battd" 2>/dev/null || true

# --- sanity checks --------------------------------------------------------
fail=0
# What S17dac needs on NW-A55; the others need aplay.
[ "$DEVICE" = "a55" ] && own=usr/bin/sha256sum || own=usr/bin/aplay
for f in bin/busybox sbin/init sbin/mkfs.ext4 "$own" \
         etc/init.d/rcS etc/init.d/S00musicos etc/musicos-release; do
	if [ ! -e "$TARGET_DIR/$f" ]; then
		echo "post-build: missing /$f" >&2
		fail=1
	fi
done

if [ "$DEVICE" = "a55" ]; then
	for p in $SOUND_PROGRAMS; do
		found="$(find "$TARGET_DIR" -name "$p" ! -type d)"
		[ -z "$found" ] || {
			echo "post-build: a55: sound program in the image: $found" >&2
			fail=1
		}
	done
	allowed="$(grep -v '^#' "$BOARD_DIR/a55/services")"
	others="$(find "$TARGET_DIR/etc/init.d" -mindepth 1 | sed "s|^$TARGET_DIR/etc/init.d/||" | grep -vxF "$allowed" || true)"
	[ -z "$others" ] || {
		echo "post-build: a55: not in a55/services: $(echo "$others" | tr '\n' ' ')" >&2
		fail=1
	}
fi

if [ ! -e "$TARGET_DIR/lib/ld-linux-armhf.so.3" ] && \
   [ ! -e "$TARGET_DIR/usr/lib/ld-linux-armhf.so.3" ]; then
	echo "post-build: missing ARM glibc loader" >&2
	fail=1
fi

if [ "$fail" -ne 0 ]; then
	echo "post-build: rootfs sanity check failed" >&2
	exit 1
fi

# S17dac and dac_guard.c have to know the same approved volume tables: with an
# empty list the player would be silent, with another one it could be too loud.
if [ "$DEVICE" = "a55" ] && ! python3 "$MUSICOS_DIR/scripts/dac-table-test.py" --lists >&2; then
	echo "post-build: a55: BLOCKED, wrong lists of volume tables (S17dac, dac_guard.c)" >&2
	exit 1
fi

echo "post-build: musicOS rootfs (Buildroot $BR_VERSION, git $GIT_REV) ready"
