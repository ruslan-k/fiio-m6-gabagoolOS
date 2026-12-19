#!/bin/bash
# The test-only command file must run a command once, even when a previous
# take is left behind or the host writes a burst.  This is the regression for
# the replay that used to turn one tap into many player actions.
set -eu
repo=$(cd "$(dirname "$0")/.." && pwd)
bin=${SIM:-$repo/../sim-build/rockboxui}
[ -x "$bin" ] || { echo "SKIP: no simulator at $bin"; exit 77; }

root=$(mktemp -d "${TMPDIR:-/tmp}/m6-cmd.XXXXXX")
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/.rockbox/gabagool" "$root/.gabagoolos-m6/gabagool"
log=$root/.gabagoolos-m6/gabagool/sloppy.log
cmd=$root/.gabagoolos-m6/gabagool/cmd

( cd "$(dirname "$bin")" && exec env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    M6_CMD=1 "$bin" --root "$root" >/tmp/m6-sim-cmd.log 2>&1 </dev/null ) &
pid=$!
cleanup() {
    kill "$pid" 2>/dev/null || true
    for _ in $(seq 1 20); do kill -0 "$pid" 2>/dev/null || break; sleep 0.1; done
    kill -9 "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    rm -rf "$root"
}
trap cleanup EXIT

for _ in $(seq 1 40); do [ -f "$log" ] && break; sleep 1; done
[ -f "$log" ] || { echo "FAIL: the simulator did not log"; exit 1; }
sleep 2

printf 'status\n' >"$cmd"
for _ in $(seq 1 20); do
    n=$(grep -c '^\[.*\] cmd: status$' "$log" 2>/dev/null || true)
    [ "${n:-0}" -ge 1 ] && break
    sleep 0.5
done
[ "${n:-0}" -eq 1 ] || { echo "FAIL: one status command ran ${n:-0} times"; exit 1; }

printf 'status\nstatus\n' >"$cmd"
for _ in $(seq 1 20); do
    n=$(grep -c '^\[.*\] cmd: status$' "$log" 2>/dev/null || true)
    [ "${n:-0}" -ge 3 ] && break
    sleep 0.5
done
[ "${n:-0}" -eq 3 ] || { echo "FAIL: two status commands left the count at ${n:-0}"; exit 1; }
echo "cmd-channel-test: ok (one command runs once, a two-line burst runs twice)"
