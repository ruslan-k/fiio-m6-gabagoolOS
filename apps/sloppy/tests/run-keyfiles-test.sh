#!/bin/sh
# The sign-in files and their copies (keyfiles_test.c). ASAN=1: under AddressSanitizer. OLD=<folder>: on that build's headers.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-keyfiles.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror -Wno-empty-body $san -I "${OLD:-$test_dir/..}" -o "$work/keyfiles_test" "$test_dir/keyfiles_test.c"
TMPDIR="$work" "$work/keyfiles_test"
