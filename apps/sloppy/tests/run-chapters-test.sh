#!/bin/sh
# Chapter marks inside one file (chapters_test.c): the MP4 chapter track, Nero's list, ID3 CHAP frames, cut and
# damaged files. ASAN=1: under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-chapters.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror $san -o "$work/chapters_test" "$test_dir/chapters_test.c"
TMPDIR="$work" "$work/chapters_test"
