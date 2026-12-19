#!/bin/sh
# The card folder's move from .rockbox/sloppy to .rockbox/gabagool (cardmove_test.c). ASAN=1: under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-cardmove.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror $san -o "$work/cardmove_test" "$test_dir/cardmove_test.c"
TMPDIR="$work" "$work/cardmove_test"
