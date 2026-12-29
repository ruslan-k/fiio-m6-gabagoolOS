#!/bin/sh
# The listening history put back from .scrobbler.log (histrecover_test.c). ASAN=1: under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-histrecover.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror -Wno-unused-function $san -o "$work/histrecover_test" "$test_dir/histrecover_test.c"
cd "$work" && ./histrecover_test
