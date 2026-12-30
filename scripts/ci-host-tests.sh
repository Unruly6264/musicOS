#!/usr/bin/env bash
# Host unit and protocol tests, as run by .github/workflows/nw-a55.yml.
#
#   scripts/ci-host-tests.sh <device> [repository root]
#
# The root may be another checkout, so that the authors' code gets exactly the
# same tests.  Every test runs even if an earlier one fails; the list of
# failures is printed at the end.
#
# Not here: the trial start of NW-A55, which has its own steps in the workflow;
# ref and shell-render tests need a display, session and tap-live tests need a
# sound device.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
device=${1:?usage: ci-host-tests.sh <device> [repository root]}
cd "${2:-$here/..}"

make -C player -j"$(nproc)" daemon-host ctl DEVICE="$device"
# rpc-test and mf-test need a library with real tracks.
python3 "$here/make-test-library.py" player

failed=
run() {
  echo "::group::$1"
  timeout 600 "${@:2}" || failed="$failed $1"
  echo "::endgroup::"
}
for t in airplay artwork audio-policy classic-settings classic-wheel eq frontend-prefs \
         jack json loudness-calc loudness-target loudness mf mix \
         platform png queue-order rpc settings settings-features \
         sfx-shm sink tap tone visualizer volume volume-cal \
         volume-fader wifi; do
  run "$t" make -C player "$t-test" DEVICE="$device"
done
# These targets only build the test.
for t in audio display-config mix-engine power; do
  run "$t (build)" make -C player "$t-test" DEVICE="$device"
  run "$t" env -C player "./${t//-/_}_test"
done
# Without the real interfaces: switching between those needs a display, and
# ref_switch_test.sh skips itself.  launcher_test.c brings scripts instead.
run launcher make -C player launcher-test LAUNCHER_TEST_GUI_DEPS= DEVICE="$device"
# Its flags are not those of the other interfaces.  Only built: it needs a display.
run "ui-classic (build)" make -C player ui-classic DEVICE="$device"
# Only NW-A55 has dac_guard.c.
if [ "$device" = a55 ]; then
  run dac-guard make -C player dac-guard-test DEVICE="$device"
  run out-guard make -C player out-guard-test DEVICE="$device"
  run audio-guard make -C player audio-guard-test DEVICE="$device"
  run dac-source make -C player dac-source-check DEVICE="$device"
  run dac-table python3 "$here/dac-table-test.py"
fi
run bootui-ums make -C bootui test DEVICE="$device"
if [ -n "$failed" ]; then
  echo "::error::failed ($device):$failed"
  exit 1
fi
echo "ci-host-tests: OK ($device)"
