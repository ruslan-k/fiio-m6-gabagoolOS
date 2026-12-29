#!/bin/sh
# 24-bit sound through the real DSP output, PCM buffer and mixer (pcm_low_test.c).
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
build=${SLOPPY_BUILD_SIM:-$repo/../build-support/build-sim}
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-low.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
${CC:-cc} -std=gnu99 -O1 -g -Wall -Wno-unused-function -fsanitize=${SANITIZERS:-address,undefined} \
 -I"$build" -I"$build/lang" -I"$repo/firmware/include" -I"$repo/firmware/export" -I"$repo/firmware/kernel/include" \
 -I"$repo/firmware/target/hosted/sdl" -I"$repo/firmware/target/hosted" -I"$repo/firmware/target/hosted/hiby/r1" \
 -I"$repo/firmware" -I"$repo/lib/rbcodec" -I"$repo/lib/rbcodec/dsp" -I"$repo/lib/rbcodec/metadata" -I"$repo/lib/fixedpoint" -I"$repo/lib/skin_parser" \
 -I"$repo/apps" -I"$repo/apps/recorder" -I"$repo/apps/gui" -I"$repo/uisimulator/common" \
 -DHIBY_R1 -DHAVE_PCM_LOW_BITS "$test_dir/pcm_low_test.c" -lm -o "$work/pcm-low-test"
ASAN_OPTIONS=detect_leaks=0 "$work/pcm-low-test"
