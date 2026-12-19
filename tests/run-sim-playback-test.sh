#!/bin/bash
# Host-only codec playback regression: generated files, a private simulator
# root, and tests/sim-playback-check.sh calling the same /api the remote uses.
# A codec passes only when the reported position advances to the end of the
# file, not merely when a track loads.
#
# Exit 77 when the simulator or ffmpeg is absent.
set -eu
trap 'echo "playback: failed at line $LINENO rc=$?"' ERR
repo=$(cd "$(dirname "$0")/.." && pwd)
bin=$repo/../sim-build/rockboxui
[ -x "$bin" ] || { echo "SKIP: no simulator at $bin"; exit 77; }
command -v ffmpeg >/dev/null 2>&1 || { echo "SKIP: ffmpeg is not installed"; exit 77; }
command -v curl >/dev/null 2>&1 || { echo "SKIP: curl is not installed"; exit 77; }

root=$(mktemp -d "${TMPDIR:-/tmp}/m6-sim-playback.XXXXXX")
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/Music" "$root/.rockbox/gabagool" "$root/.gabagoolos-m6/gabagool"
printf '0123456789abcdef0123456789abcdef\n' >"$root/.rockbox/gabagool/remote-phones"
printf '0123456789abcdef0123456789abcdef\n' >"$root/.gabagoolos-m6/gabagool/remote-phones"

gen() { local name=$1 freq=$2 dur=$3; shift 3
    ffmpeg -hide_banner -loglevel error -f lavfi \
        -i "sine=frequency=$freq:sample_rate=44100:duration=$dur" \
        -ac 2 "$@" "$root/Music/$name"
}
gen t1-mp3.mp3    440 6 -c:a libmp3lame -b:a 128k
gen t2-flac.flac  554 6 -c:a flac
gen t3-wav.wav    659 6 -c:a pcm_s16le
gen t4-aac.m4a    880 6 -c:a aac -b:a 128k
gen t5-vorbis.ogg 1046 6 -c:a libvorbis -q:a 4
gen t6-opus.opus  1318 6 -c:a libopus -b:a 96k

# Start exactly this simulator and stop exactly this pid.  The player resolves
# its codecs relative to the build directory.
( cd "$(dirname "$bin")" && exec env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    "$bin" --root "$root" >/tmp/m6-sim-playback.log 2>&1 </dev/null ) &
pid=$!
cleanup() {
    kill "$pid" 2>/dev/null || true
    for _ in $(seq 1 20); do kill -0 "$pid" 2>/dev/null || break; sleep 0.1; done
    kill -9 "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    rm -rf "$root"
}
trap cleanup EXIT
B=http://127.0.0.1:4400
TOK=0123456789abcdef0123456789abcdef
for _ in $(seq 1 40); do
    curl -s -m 2 -b "gbtok=$TOK" "$B/api/hello" >/dev/null 2>&1 && break
    sleep 1
done
sleep 12   # the audio path swallows a play sent before it is ready
echo "playback: scan wait"
ids=
for _ in $(seq 1 120); do
    ids=$(curl -s -m 4 -b "gbtok=$TOK" "$B/api/search?q=t-" | grep -o '"t":[0-9]*' | cut -d: -f2 | sort -un)
    n=$(printf '%s\n' "$ids" | sed '/^$/d' | wc -l)
    [ "$n" -ge 6 ] && break
    sleep 1
done
n=$(printf '%s\n' "$ids" | sed '/^$/d' | wc -l)
[ "$n" -ge 6 ] || { echo "FAIL: only ${n:-0} of 6 tracks scanned"; exit 1; }
echo "playback: ids=$ids"
# shellcheck disable=SC2086
set +e
out=$(B=$B TOK=$TOK bash "$repo/tests/sim-playback-check.sh" $ids)
rc=$?
set -e
printf '%s\n' "$out"
if [ "$rc" -ne 0 ]; then
    tail -5 /tmp/m6-sim-playback.log
    exit 1
fi
