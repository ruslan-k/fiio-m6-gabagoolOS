#!/bin/bash
# Host-only transport regression: generate a throwaway card, start the
# simulator on it, and make tests/api-transport-check.sh drive the real remote.
# The point is a reproducible user-scenario check, not a second unit test of the
# HTTP parser: every assertion reads state back from /api/now.
#
# Exit 77 when the simulator or ffmpeg is absent, so CI can distinguish a
# skipped check from a pass.
set -eu
repo=$(cd "$(dirname "$0")/.." && pwd)
bin=$repo/../sim-build/rockboxui
[ -x "$bin" ] || { echo "SKIP: no simulator at $bin"; exit 77; }
command -v ffmpeg >/dev/null 2>&1 || { echo "SKIP: ffmpeg is not installed"; exit 77; }
command -v ffprobe >/dev/null 2>&1 || { echo "SKIP: ffprobe is not installed"; exit 77; }

root=$(mktemp -d "${TMPDIR:-/tmp}/m6-sim-transport.XXXXXX")
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/Music" "$root/.rockbox/gabagool" "$root/.gabagoolos-m6/gabagool"
printf '0123456789abcdef0123456789abcdef\n' >"$root/.rockbox/gabagool/remote-phones"
printf '0123456789abcdef0123456789abcdef\n' >"$root/.gabagoolos-m6/gabagool/remote-phones"

gen() { local name=$1 freq=$2 dur=$3; shift 3
    ffmpeg -hide_banner -loglevel error -f lavfi \
        -i "sine=frequency=$freq:sample_rate=44100:duration=$dur" \
        -ac 2 "$@" "$root/Music/$name"
}
gen t1-wav.wav    440 6 -c:a pcm_s16le
gen t2-flac.flac  554 6 -c:a flac
gen t3-aac.m4a    659 6 -c:a aac -b:a 128k
gen t4-vorbis.ogg 880 6 -c:a libvorbis -q:a 4
gen t5-opus.opus 1046 6 -c:a libopus -b:a 96k
# The transport check seeks to 20 s; keep one file comfortably longer.
gen t-long-flac.flac 1318 30 -c:a flac

bash "$repo/tests/api-transport-check.sh" "$root"
