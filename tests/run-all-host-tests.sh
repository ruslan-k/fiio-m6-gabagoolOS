#!/bin/bash
# Every host test in one place, so "the suite passes" means one command.
# Suites that skip (no ffmpeg, no sanitizer runtime) report 77 and are counted
# as skipped, never as a pass.
set -u
cd "$(dirname "$0")/.."
fail=0
skipped=0
# the saved-volume boot test needs the simulator; skip cleanly without it
[ -x ../sim-build/rockboxui ] && export SIM=../sim-build/rockboxui
for t in \
    tests/run-art-suites.sh \
    apps/sloppy/tests/run-album-shuffle-test.sh \
    apps/sloppy/tests/run-cardmove-test.sh \
    apps/sloppy/tests/run-savebackup-test.sh \
    apps/sloppy/tests/run-net-caller-test.sh \
    apps/sloppy/tests/run-net-link-test.sh \
    tests/run-apps-test.sh \
    tests/run-noise-test.sh \
    tests/run-lock-auth-test.sh \
    apps/sloppy/tests/run-p8-test.sh \
    apps/sloppy/tests/run-p8cat-test.sh \
    tests/run-cmd-channel-test.sh \
    tests/run-bad-track-test.sh \
    tests/run-release-packaging-test.sh \
    tests/run-ogg-library-test.sh \
    tests/run-ota-guard-test.sh \
    tests/run-install-preflight-test.sh \
    tests/run-m6-update-test.sh \
    tests/run-hosted-install-test.sh \
    tests/run-m6-bt-test.sh \
    tests/run-m6-bt-stack-test.sh \
    tests/run-m6-dhcp-test.sh \
    tests/run-abs-sync-test.sh \
    tests/run-tailscale-test.sh \
    tests/run-wifi-broker-test.sh \
    apps/sloppy/tests/run-meta-origyear-test.sh \
    tests/run-power-profile-test.sh \
    tests/run-volume-mapping-test.sh \
    tests/run-codec-test.sh \
    tests/run-saved-volume-test.sh \
    tests/run-sim-transport-test.sh \
    tests/run-sim-playback-test.sh \
    utils/m6-hosted/tests/run-launcher-args-test.sh \
    tests/run-soak-monitor-test.sh \
    tests/run-m6-gate-test.sh \
    tests/run-adb-watchdog-guard-test.sh \
    tests/run-adb-watchdog-lock-test.sh
do
    printf '%-46s ' "$(basename "$t")"
    out=$(bash "$t" 2>&1); rc=$?
    case $rc in
        0)  echo ok ;;
        77) echo SKIP ; skipped=$((skipped+1)) ;;
        *)  echo "FAIL (rc=$rc)"; fail=1
            printf '%s\n' "$out" | tail -12 | sed 's/^/      /' ;;
    esac
done
python3 -m unittest discover -s utils/m6-native/tests -p 'test_*.py' >/dev/null 2>&1 \
    && echo "m6-native/tests (unittest)                          ok" \
    || { echo "m6-native/tests (unittest)                          FAIL"; fail=1; }
[ "$fail" = 0 ] || { echo "FAILURES"; exit 1; }
# A skipped suite is not a pass. 77 says "this run did not cover everything".
[ "$skipped" = 0 ] || { echo "host tests pass, $skipped suite(s) skipped"; exit 77; }
echo "all host tests pass"
exit 0
