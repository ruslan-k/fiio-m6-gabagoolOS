#!/bin/bash
# A monitored playback run in the simulator. It starts the player detached and
# headless, plays the card in order, and records what the player reports
# (position, length, playing) beside what the kernel reports (RSS, threads, CPU).
#
#   tests/sim-soak.sh [minutes] [out.csv]
#
# The sequence matters: the API answers about a second after start, but a play
# issued before the audio path is up is dropped without an error, and a player
# that is a child of this shell behaves worse than a detached one.
MIN=${1:-15}
OUT=${2:-/tmp/m6-sim-soak.csv}
repo=$(cd "$(dirname "$0")/.." && pwd)
SIM=${SIM:-$repo/../sim-build}
ROOT=${ROOT:-$repo/../simdisk}
TOK=0123456789abcdef0123456789abcdef
B=http://127.0.0.1:4400
STEP=5
STALL=6
RSS_MAX_KB=$((200 * 1024))

j() { curl -s -m 3 -b "gbtok=$TOK" "$B$1"; }
# Only the player this run started is ours to stop: a `pkill -x rockboxui`
# would kill somebody else's simulator, which the brief forbids.
PIDF=/tmp/m6-sim-soak.pid
cleanup() { [ -f "$PIDF" ] && kill "$(cat "$PIDF")" 2>/dev/null; rm -f "$PIDF"; }
trap cleanup EXIT INT TERM

# One player or none: a survivor keeps port 4400 and every sample would then
# describe the wrong process. Say so and stop; do not kill it.
pgrep -x rockboxui >/dev/null && { echo "FAIL another player is running"; exit 1; }

mkdir -p "$ROOT/.rockbox/gabagool" "$ROOT/.gabagoolos-m6/gabagool"
printf '%s\n' "$TOK" > "$ROOT/.rockbox/gabagool/remote-phones"
printf '%s\n' "$TOK" > "$ROOT/.gabagoolos-m6/gabagool/remote-phones"
( cd "$SIM" && SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    setsid sh -c 'echo $$ >'"$PIDF"'; exec ./rockboxui --root '"$ROOT"     >/tmp/m6-sim-soak.log 2>&1 < /dev/null & )

for _ in $(seq 1 30); do j "/api/hello" >/dev/null 2>&1 && break; sleep 1; done
j "/api/hello" >/dev/null 2>&1 || { echo "FAIL the player never answered"; exit 1; }
sleep 12

for _ in $(seq 1 15); do
    ids=$(j "/api/search?q=t-" | grep -o '"t":[0-9]*' | cut -d: -f2)
    [ -n "$ids" ] && break
    sleep 2
done
[ -z "$ids" ] && { echo "FAIL no songs on the card"; exit 1; }
set -- $ids; n=$#; i=0

echo "run=$(date +%Y%m%d-%H%M%S) artifact=$(sha256sum "$SIM/rockboxui" | cut -c1-16) songs=$n" | tee "$OUT"
echo "t_s,track,playing,pos_ms,len_ms,rss_kb,threads,cpu_ticks" >> "$OUT"

# Queue the card first: a single /api/play plays one track and stops, which
# makes every sample land between tracks.
for x in $ids; do j "/api/play?t=$x&m=queue" >/dev/null; done
j "/api/play?t=$(echo $ids | cut -d' ' -f1)" >/dev/null
started=0
for _ in $(seq 1 20); do
    sleep 1
    j "/api/now" | grep -q '"playing":true' && { started=1; break; }
done
[ $started = 1 ] || { echo "FAIL playback did not start"; exit 1; }

pid=; last=-1; still=0; played=0; t=0; reason=OK
while [ $t -lt $((MIN * 60)) ]; do
    sleep $STEP; t=$((t + STEP))
    [ -z "$pid" ] && pid=$(pgrep -x rockboxui | head -1)
    [ -z "$pid" ] && { reason=DIED; break; }
    nw=$(j "/api/now")
    pos=$(echo "$nw" | sed -n 's/.*"pos":\([0-9]*\).*/\1/p'); pos=${pos:-0}
    len=$(echo "$nw" | sed -n 's/.*"len":\([0-9]*\).*/\1/p'); len=${len:-0}
    pl=$(echo "$nw" | grep -o '"playing":[a-z]*' | cut -d: -f2); pl=${pl:-false}
    ttl=$(echo "$nw" | sed -n 's/.*"title":"\([^"]*\)".*/\1/p')
    rss=$(awk '/VmRSS/{print $2}' /proc/$pid/status 2>/dev/null); rss=${rss:-0}
    thr=$(awk '/Threads/{print $2}' /proc/$pid/status 2>/dev/null); thr=${thr:-0}
    cpu=$(awk '{print $14+$15}' /proc/$pid/stat 2>/dev/null); cpu=${cpu:-0}
    echo "$t,\"$ttl\",$pl,$pos,$len,$rss,$thr,$cpu" >> "$OUT"
    [ "$pl" = "true" ] && played=$((played + STEP))
    if [ "$pl" = "true" ] && [ "$pos" = "$last" ]; then
        still=$((still + 1)); [ $still -ge $STALL ] && { reason=STALL; break; }
    else still=0; fi
    last=$pos
    [ "$rss" -gt "$RSS_MAX_KB" ] && { reason=RSS; break; }
    if [ "$pl" = "false" ]; then                 # the queue ran out: fill it again
        for x in $ids; do j "/api/play?t=$x&m=queue" >/dev/null; done
        j "/api/play?t=$(echo $ids | cut -d' ' -f1)" >/dev/null
    fi
done

verdict=PASS
[ "$reason" != OK ] && verdict=FAIL
[ $played -lt $((t / 2)) ] && verdict=FAIL   # the clock ran but the audio did not
echo "verdict=$verdict reason=$reason elapsed=${t}s playing=${played}s rss_peak=$(awk -F, 'NR>2{if($6>m)m=$6}END{print m+0}' "$OUT")kB" | tee -a "$OUT"
[ "$verdict" = PASS ]
