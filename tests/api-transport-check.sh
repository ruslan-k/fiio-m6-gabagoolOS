#!/bin/bash
# What the player's own remote says about transport, on the simulator.
#
# Every check reads state back over /api/now after the command, so a tap that
# did nothing cannot pass as a tap that worked. Starts its own headless player
# and kills only that process.
#
#   tests/api-transport-check.sh [root]        default ../simdisk beside sim-build
#
# Exit 0 when every check passes, 1 otherwise, 77 when the simulator is missing.
set -u
repo=$(cd "$(dirname "$0")/.." && pwd)
root=${1:-$repo/../simdisk}
bin=$repo/../sim-build/rockboxui
port=4400
B=http://127.0.0.1:$port

[ -x "$bin" ] || { echo "SKIP: no simulator at $bin"; exit 77; }
tok=$(cat "$root/.rockbox/gabagool/remote-phones" 2>/dev/null | head -1)
[ -n "$tok" ] || tok=$(cat "$root/.gabagoolos-m6/gabagool/remote-phones" 2>/dev/null | head -1)
[ -n "$tok" ] || { echo "SKIP: no token in $root/.rockbox/gabagool/remote-phones"; exit 77; }

j() { curl -s -m 4 -b "gbtok=$tok" "$B$1"; }
field() { j /api/now | sed -n "s/.*\"$1\":\([^,}]*\).*/\1/p"; }
pos() { field pos; }
vol() { field vol; }
ttl() { field title | tr -d '"'; }
state() { field playing; }

export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy   # no window, no sound card on the host
# the codecs are looked up relative to the working directory ("lib/rbcodec/codecs"),
# so the player must be started from its build tree, not from wherever we were called
( cd "$(dirname "$bin")" && exec "$bin" --root "$root" >/tmp/api-transport.log 2>&1 </dev/null ) &
pid=$!
trap 'kill $pid 2>/dev/null; for i in $(seq 1 20); do kill -0 $pid 2>/dev/null || break; sleep 0.1; done; kill -9 $pid 2>/dev/null; wait $pid 2>/dev/null' EXIT

for _ in $(seq 1 40); do j /api/hello >/dev/null 2>&1 && break; sleep 1; done
sleep 12   # the audio path swallows a play sent before it is ready

fail=0
ok() { if [ "$2" = "$3" ]; then echo "ok    $1 ($2)"; else echo "FAIL  $1 (got '$2', want '$3')"; fail=$((fail+1)); fi; }
ne() { if [ "$2" != "$3" ]; then echo "ok    $1 ($2 -> $3)"; else echo "FAIL  $1 (stuck at '$2')"; fail=$((fail+1)); fi; }

ids=$(j "/api/search?q=t-" | grep -o '"t":[0-9]*' | cut -d: -f2)
# A fresh root builds its database on first start; on a CI runner that can be
# slower than the audio warm-up above.  Wait for the scan instead of failing
# the whole transport check on the first empty answer.
for _ in $(seq 1 60); do
    [ -n "$ids" ] && break
    sleep 1
    ids=$(j "/api/search?q=t-" | grep -o '"t":[0-9]*' | cut -d: -f2)
done
if [ -z "$ids" ]; then echo "FAIL  search found no songs (tagcache still scanning?)"; exit 1; fi
set -- $ids
long=$(j "/api/search?q=t-long-flac" | grep -o '"t":[0-9]*' | head -1 | cut -d: -f2)

# a queue, so next/prev have somewhere to go; then wait for it to actually play,
# because a cold start swallows the first play while the audio path is still up
for x in $ids; do j "/api/play?t=$x&m=queue" >/dev/null; done
for _ in 1 2 3 4 5 6; do
    j "/api/play?t=$1" >/dev/null; sleep 2
    [ "$(state)" = true ] && break
done
ok "play starts" "$(state)" true

j "/api/cmd?c=toggle" >/dev/null; sleep 1
a=$(pos); sleep 2; b=$(pos)
ok "pause freezes the position" "$a" "$b"
ok "pause reports stopped" "$(state)" false
j "/api/cmd?c=toggle" >/dev/null; sleep 2
ne "resume moves the position" "$b" "$(pos)"

v0=$(vol); j "/api/cmd?c=down" >/dev/null; sleep 1; v1=$(vol)
ne "volume down" "$v0" "$v1"
j "/api/cmd?c=up" >/dev/null; sleep 1
ok "volume up returns" "$(vol)" "$v0"

t0=$(ttl); j "/api/cmd?c=next" >/dev/null; sleep 2; t1=$(ttl)
ne "next changes the track" "$t0" "$t1"
j "/api/cmd?c=prev" >/dev/null; sleep 2
ok "prev comes back" "$(ttl)" "$t0"

s0=$(field shuffle); j "/api/cmd?c=shuffle" >/dev/null; sleep 1
ne "shuffle toggles" "$s0" "$(field shuffle)"
j "/api/cmd?c=shuffle" >/dev/null; sleep 1
ok "shuffle holds for album mode" "$(field shuffle)" true
j "/api/cmd?c=shuffle" >/dev/null; sleep 1
ok "shuffle cycles back" "$(field shuffle)" "$s0"

r0=$(field repeat); j "/api/cmd?c=repeat" >/dev/null; sleep 1
ne "repeat advances" "$r0" "$(field repeat)"
for _ in 1 2 3; do [ "$(field repeat)" = "$r0" ] && break; j "/api/cmd?c=repeat" >/dev/null; sleep 1; done
ok "repeat cycles back" "$(field repeat)" "$r0"

if [ -n "$long" ]; then
    for _ in 1 2 3 4 5 6; do
        j "/api/play?t=$long" >/dev/null; sleep 2
        [ "$(state)" = true ] && break
    done
    j "/api/seek?ms=20000" >/dev/null; sleep 2
    p=$(pos)
    if [ "$p" -gt 15000 ]; then echo "ok    seek jumps (pos $p)"; else echo "FAIL  seek (pos $p, wanted >15000)"; fail=$((fail+1)); fi
else
    echo "SKIP  seek: no t-long-flac on this card (tests/make-synth-card.sh makes the short ones)"
fi

[ "$fail" -eq 0 ] && { echo "all transport checks pass"; exit 0; }
echo "$fail transport check(s) failed"
exit 1
