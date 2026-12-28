#!/bin/sh
# Build the musicOS p8 initramfs image from a stock/previous ramdisk + p8 kernel.
#
# Device binaries are no longer embedded: lcd.ko / wm_key.ko / libMali_linux.so
# are loaded at boot from the stock /system partition (p19).  The build only
# needs the p8 kernel/header and a base ramdisk, both obtainable with
# scripts/fetch-device-assets.sh.
#
# DEVICE=a55 builds for NW-A55: the start files from root-a55/ instead of root/,
# no bootshow, and a check of everything without which the player could not even
# get back to Sony's system.  Without DEVICE the result is that for ZX300A, or
# with PANEL_H=854 that for WM1A.
set -eu

die() { echo "build.sh: $*" >&2; exit 1; }
if [ -n "${DEVICE+set}" ]; then
    case $DEVICE in
    a55|zx300a|wm1a) ;;
    *) die "unknown DEVICE '$DEVICE': a55, zx300a or wm1a" ;;
    esac
fi
DEVICE=${DEVICE:-}

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ "$DEVICE" = a55 ]; then
    # An image for another player must never be taken for this one.
    BUILD=${BUILD:-"$HERE/build/a55"}
    OUT=${OUT:-"$HERE/out/a55"}
    rm -f "$OUT/boot-initramfs.img" "$OUT/boot-initramfs-16m.img"
    [ "${PANEL_H:-800}" = 800 ] || die "PANEL_H=$PANEL_H does not fit DEVICE=a55, which has 800"
fi
REPO=$(dirname "$HERE")
ASSETS=${ASSETS:-"$HERE/../../.tmp/m1/dual"}
STOCK_BOOT=${STOCK_BOOT:-"$HERE/../../.tmp/m1/boot-current.img"}
BASE_ROOT=${BASE_ROOT:-}
BUILD=${BUILD:-"$HERE/build"}
OUT=${OUT:-"$HERE/out"}
ZIG=${ZIG:-zig}
PANEL_H=${PANEL_H:-800}
CC="$ZIG cc -target arm-linux-gnueabihf.2.23"

# Keep all compiler temporaries inside build/; some sandboxes/HOME setups make
# ~/.cache read-only, which otherwise breaks zig before the first compile.
mkdir -p "$BUILD/tmp" "$BUILD/zig-cache"
BUILD=$(CDPATH= cd -- "$BUILD" && pwd)
export TMPDIR="$BUILD/tmp"
export ZIG_GLOBAL_CACHE_DIR="$BUILD/zig-cache"
export ZIG_LOCAL_CACHE_DIR="$BUILD/zig-cache"

need() { [ -e "$1" ] || die "missing $1 (set STOCK_BOOT/BASE_ROOT/ASSETS)"; }

SONY_RAMDISK="$ASSETS/sony-ramdisk.cpio.gz"
need "$STOCK_BOOT"
if [ -n "$BASE_ROOT" ]; then
    [ -d "$BASE_ROOT" ] || die "BASE_ROOT is not a directory: $BASE_ROOT"
else
    need "$SONY_RAMDISK"
fi
echo "==> stock boot: $STOCK_BOOT"
if [ -n "$BASE_ROOT" ]; then
    echo "==> base root:  $BASE_ROOT"
else
    echo "==> base root:  $SONY_RAMDISK"
fi

for c in cpio gzip python3 make "$ZIG"; do
    command -v "$c" >/dev/null 2>&1 || die "missing command: $c"
done

# --- NW-A55: a mistake in these files or a gap in the base ramdisk would leave a
# player that starts nothing at all, so it has to end here.
A55_FILES="init menu.sh start-musicos.sh"
check_a55_scripts() {
    for f in $A55_FILES; do
        s=$HERE/root-a55/$f
        [ -s "$s" ] || die "missing or empty: $s"
        # The kernel takes this line literally, a DOS line end included.
        [ "$(head -n 1 "$s")" = "#!/sbin/busybox sh" ] || die "first line of $s is not '#!/sbin/busybox sh'"
        # sh is always there, the other two are closer to the player's shell.
        for shell in "busybox ash" dash sh; do
            $shell -c : 2>/dev/null || continue
            $shell -n "$s" || die "syntax error in $s, found by $shell"
        done
    done
}
check_a55_root() { # with Sony's init already renamed
    r=$BUILD/root
    [ -f "$r/init.real" ] && [ ! -L "$r/init.real" ] && [ -s "$r/init.real" ] ||
        die "/init.real is missing or empty: the base ramdisk has no usable Sony /init"
    ! grep -q 'init\.real' "$r/init.real" ||
        die "/init.real is musicOS's own /init, not Sony's: use the player's original ramdisk"
    [ -f "$r/sbin/busybox" ] && [ ! -L "$r/sbin/busybox" ] && [ -x "$r/sbin/busybox" ] ||
        die "/sbin/busybox is missing in the base ramdisk or is not an executable file"
    # shellcheck disable=SC2086 # list of names
    (cd "$HERE/root-a55" && python3 "$HERE/busybox-needs.py" check "$r/sbin/busybox" $A55_FILES) ||
        die "/sbin/busybox does not fit the start files of NW-A55, see above"
}
check_a55_ramdisk() { # find and cpio may have failed inside the pipe
    (cd "$BUILD/root" && find . -mindepth 1) | sed 's|^\./||' | LC_ALL=C sort >"$BUILD/files"
    gzip -dc "$BUILD/ramdisk.cpio.gz" >"$BUILD/ramdisk.cpio" &&
        cpio -it --quiet <"$BUILD/ramdisk.cpio" >"$BUILD/packed" &&
        sed 's|^\./||' "$BUILD/packed" | LC_ALL=C sort | cmp -s - "$BUILD/files" ||
        die "the ramdisk is incomplete: find, cpio or gzip failed"
}
[ "$DEVICE" != a55 ] || check_a55_scripts

echo "==> generating EGL/GLES link stubs"
set -- "$REPO/bootui/bootui.c" \
    "$REPO/player/platform/device/present_fbdev.c" \
    "$REPO/player/platform/device/present_fbdev_upload.c"
[ "$DEVICE" = a55 ] || set -- "$@" "$HERE/src/bootshow.c"
"$REPO/scripts/gen-egl-stub.sh" --cc "$CC" --out "$BUILD/egl-stub" "$@"

echo "==> building bootui"
make -B -C "$REPO/bootui" EGL_LIBS="$BUILD/egl-stub" CROSS_CC="$CC" PANEL_H="$PANEL_H"
[ "$(file -b "$REPO/bootui/bootui" | cut -d, -f1)" = "ELF 32-bit LSB executable" ] || die "bootui is not an ARM 32-bit binary"

echo "==> preparing root"
rm -rf "$BUILD/root"
mkdir -p "$BUILD/root" "$OUT"
if [ -n "$BASE_ROOT" ]; then
    cp -a "$BASE_ROOT"/. "$BUILD/root"/
else
    # Selector architecture: start from the real stock Sony ramdisk so the
    # stock init.rc and Sony root layout are preserved.
    gzip -dc "$SONY_RAMDISK" | (cd "$BUILD/root" && cpio -idm --quiet)
fi
[ -f "$BUILD/root/init" ] || die "base root has no /init"

# If starting from a stock or early musicOS ramdisk, Sony init becomes init.real.
if [ ! -f "$BUILD/root/init.real" ]; then
    mv "$BUILD/root/init" "$BUILD/root/init.real"
fi
chmod 700 "$BUILD/root/init.real"

if [ "$DEVICE" = a55 ]; then
    check_a55_root
    rm -f "$BUILD/root/boot.sh" "$BUILD/root/bootshow"
    for f in $A55_FILES; do
        cp "$HERE/root-a55/$f" "$BUILD/root/$f"
        chmod 755 "$BUILD/root/$f"
    done
else
    cp "$HERE/root/init" "$HERE/root/boot.sh" "$BUILD/root/"
    chmod 755 "$BUILD/root/init" "$BUILD/root/boot.sh"
fi

# ueventd is the Sony init binary, NOT the shell /init (recursion bug).
rm -f "$BUILD/root/sbin/ueventd"
ln -s /init.real "$BUILD/root/sbin/ueventd"

# A base root may be an older musicOS image that still embeds the device blobs.
# Drop them unconditionally: the current image loads them from /system.
rm -f "$BUILD/root/lcd.ko" "$BUILD/root/wm_key.ko" \
      "$BUILD/root/lib/libMali_linux.so" \
      "$BUILD/root/lib/libEGL.so" "$BUILD/root/lib/libEGL.so.1" "$BUILD/root/lib/libEGL.so.1.4" \
      "$BUILD/root/lib/libGLESv2.so" "$BUILD/root/lib/libGLESv2.so.2" "$BUILD/root/lib/libGLESv2.so.2.0"

echo "==> installing musicOS binaries"
cp "$REPO/bootui/bootui" "$BUILD/root/bootui"
chmod 755 "$BUILD/root/bootui"

if [ "$DEVICE" != a55 ]; then
    "$ZIG" cc -target arm-linux-gnueabihf.2.23 -O2 \
        -DMUSICOS_PANEL_H="$PANEL_H" \
        -o "$BUILD/root/bootshow" "$HERE/src/bootshow.c" \
        -L"$BUILD/egl-stub" -lEGL -lGLESv2 -lm
    chmod 755 "$BUILD/root/bootshow"
fi

echo "==> packing cpio"
(cd "$BUILD/root" && find . -mindepth 1 -printf '%P\0' | \
    cpio --null -o -H newc -R 0:0 --quiet) | gzip -9 -n > "$BUILD/ramdisk.cpio.gz"
[ "$DEVICE" != a55 ] || check_a55_ramdisk

echo "==> making boot image"
python3 "$HERE/mkboot.py" "$STOCK_BOOT" "$BUILD/ramdisk.cpio.gz" \
    "$OUT/boot-initramfs.img" "$OUT/boot-initramfs-16m.img"

ls -lh "$OUT/boot-initramfs.img" "$OUT/boot-initramfs-16m.img"
md5sum "$OUT/boot-initramfs.img" "$OUT/boot-initramfs-16m.img"
[ "$DEVICE" != a55 ] || echo "==> NW-A55: built, not tested on a player. Do not flash it yet."
