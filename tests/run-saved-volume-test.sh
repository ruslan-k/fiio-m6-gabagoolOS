#!/bin/sh
# A saved volume above the configured limit, or a malformed one, must not
# reach the DAC at boot.  Runs the simulator with synthetic config.cfg files;
# skips without a simulator.
set -eu
cd "$(dirname "$0")/.."
SIM=${SIM:-sim-build/rockboxui}
[ -x "$SIM" ] || { echo "saved-volume-test: no simulator, skip"; exit 77; }
TOK=0123456789abcdef0123456789abcdef
pid=
root=

cleanup()
{
    [ -n "$pid" ] && kill -9 "$pid" 2>/dev/null || true
    [ -n "$pid" ] && wait "$pid" 2>/dev/null || true
    [ -n "$root" ] && rm -rf "$root" || true
    return 0
}
trap cleanup EXIT

check()
{
    vol=$1 lim=$2 want=$3 label=$4
    root=$(mktemp -d "${TMPDIR:-/tmp}/m6-savedvol.XXXXXX")
    mkdir -p "$root/.gabagoolos-m6/gabagool" "$root/.rockbox/gabagool"
    printf '%s\n' "$TOK" > "$root/.gabagoolos-m6/gabagool/remote-phones"
    printf '%s\n' "$TOK" > "$root/.rockbox/gabagool/remote-phones"
    printf 'volume: %s\nvolume limit: %s\n' "$vol" "$lim" \
        > "$root/.gabagoolos-m6/config.cfg"

    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        "$SIM" --root "$root" >"$root/sim.out" 2>&1 &
    pid=$!

    i=0
    while [ $i -lt 60 ]; do
        curl -s -m 1 -o /dev/null http://127.0.0.1:4400/api/hello && break
        i=$((i + 1)); sleep 0.25
    done
    curl -s -m 1 -o /dev/null http://127.0.0.1:4400/api/hello \
        || { echo "saved-volume-test: simulator did not start ($label)" >&2; exit 1; }

    got=$(curl -s -m 2 -H "Cookie: gbtok=$TOK" http://127.0.0.1:4400/api/now \
          | sed 's/.*"vol":\([0-9]*\).*/\1/')
    [ "$got" = "$want" ] \
        || { echo "saved-volume-test: $label: vol=$got, want $want" >&2; exit 1; }

    kill -9 "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    pid=; rm -rf "$root"; root=
    echo "  $label: ok ($got%)"
}

# -37 dB is 50 % of the -74..0 range; an unclamped 0 dB would read 100
check 0 -37 50 "saved 0 dB with a -37 dB limit"
# INT_MIN * 10 would overflow; a wrapped zero would be full volume
check -2147483648 -37 0 "saved INT_MIN"
# a malformed limit must not put the level outside the codec range
check 0 -2147483648 0 "limit INT_MIN"

echo "saved-volume-test: ok (limits and malformed values clamp at boot)"
