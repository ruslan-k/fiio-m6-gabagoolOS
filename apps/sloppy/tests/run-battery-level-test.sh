#!/bin/sh
# The R1's shown percentage after sleeps: the real functions, cut from their files.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-level.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
{
    echo '#define TIME_AFTER(a, b) TIME_BEFORE(b, a)'
    awk '/^static const unsigned short r1_load_mv/ { on = 1 } on' "$repo/firmware/target/hosted/hiby/r1/powermgmt-r1.c"
    awk '/^#define SL_SLEEP_LEVEL_S/ { on = 1 } on; on && /^}/ { exit }' "$repo/apps/sloppy/sloppy.c"
} > "$work/level.inc"
${CC:-cc} -std=gnu99 -Wall -Wextra -g -fsanitize=${SANITIZERS:-address,undefined} -I"$work" -I"$test_dir/pcm_stubs" \
    "$test_dir/battery_level_test.c" -o "$work/level-test"
"$work/level-test"
