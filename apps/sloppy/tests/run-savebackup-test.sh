#!/bin/sh
# The copy of the saves at a new build's first start (savebackup_test.c). ASAN=1: under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-savebackup.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror $san -o "$work/savebackup_test" "$test_dir/savebackup_test.c"
TMPDIR="$work" "$work/savebackup_test"
