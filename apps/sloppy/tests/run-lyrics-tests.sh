#!/bin/sh
# Lyrics: the .lrc parser and the lyrics inside ID3 and FLAC tags (lyrics_test.c), and the ones in MP4, Ogg,
# Opus and APE tags (taglyrics_more_test.c). ASAN=1: under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-lyrics.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror $san -o "$work/taglyrics_more_test" "$test_dir/taglyrics_more_test.c"
TMPDIR="$work" "$work/taglyrics_more_test"
cc -std=gnu99 $san -o "$work/lyrics_test" "$test_dir/lyrics_test.c"
TMPDIR="$work" "$work/lyrics_test"
