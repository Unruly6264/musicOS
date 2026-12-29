#!/usr/bin/env bash
# ARM compile against Debian armhf, as run by .github/workflows/nw-a55.yml.
#
#   scripts/ci-arm-compile.sh <device> <panel height> [repository root]
#
# Proves that the code compiles and links, nothing more: the result must not be
# installed on a player.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
device=${1:?usage: ci-arm-compile.sh <device> <panel height> [repository root]}
panel_h=${2:?usage: ci-arm-compile.sh <device> <panel height> [repository root]}
cd "${3:-$here/..}"

arm="arm-linux-gnueabihf"
# Debian's armhf compiler defaults to a 64-bit time_t.  The image does not:
# musicos_defconfig leaves BR2_TIME_BITS_64 off, and the 3.10 kernel only has
# the 32-bit ABI, where struct input_event has a `time` member.
cc="$arm-gcc -U_TIME_BITS"
cxx="$arm-g++ -U_TIME_BITS"
for c in "$cc -x c" "$cxx -x c++"; do
  printf '#include <time.h>\ntypedef char time_t_is_32_bit[sizeof(time_t) == 4 ? 1 : -1];\n' |
    $c -fsyntax-only -
done

# The Makefile expects a sysroot with usr/include and usr/lib.
sysroot=$PWD/player/build-arm/sysroot
mkdir -p "$sysroot/usr"
ln -sfn /usr/include "$sysroot/usr/include"
ln -sfn "/usr/lib/$arm" "$sysroot/usr/lib"

make -C player -j"$(nproc)" DEVICE="$device" BUILD=build-arm \
  STAGING="$sysroot" CROSS_CC="$cc" CROSS_CXX="$cxx" \
  CROSS_AR=$arm-ar CROSS_NM=$arm-nm \
  daemon airplayd-dev launcher-dev shell-dev ui-classic-dev ctl-dev
make -C bootui bootui CROSS_CC="$cc" PANEL_H="$panel_h" \
  EGL_LIBS=../player/build-arm/egl-stub

cd player/build-arm
for f in musicosd musicos-airplayd musicos-launcher.arm musicos-shell.arm \
         musicos-ui-classic.arm musicos-ctl.arm ../../bootui/bootui; do
  $arm-readelf -h "$f" | grep 'Machine: *ARM$' > /dev/null
  $arm-readelf -A "$f" | grep 'Tag_ABI_VFP_args: VFP registers' > /dev/null
  echo "ok $f"
done

if [ "$device" = a55 ]; then
  # The sums of the made-up tables of dac_guard_test.c must not be in a player.
  $cc -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -O3 -DMUSICOS_DEVICE \
    -DDAC_GUARD_TEST -DDAC_GUARD_TEST_DIR='"/nowhere"' -I.. \
    -c ../daemon/audio/dac_guard.c -o dac_guard_test.o
  python3 "$here/dac-sums-check.py" musicosd dac_guard_test.o
fi
