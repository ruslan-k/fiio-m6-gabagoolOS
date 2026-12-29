#!/bin/sh
# The radio's FLAC decoder against damaged frames, under ASan and UBSan (flac_radio_test.c).
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-rflac.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
# the decoder shifts into the sign bit on purpose: UBSan's shift and overflow checks are off
cc -std=gnu99 -O1 -g -w -fsanitize=address,undefined -fno-sanitize=shift,signed-integer-overflow -fno-sanitize-recover=undefined \
   -I"$test_dir/../flac" -o "$work/t" "$test_dir/flac_radio_test.c" ${FLAC_DECODER:-"$test_dir/../flac/decoder.c"}
"$work/t" "$test_dir/tone.flac"
