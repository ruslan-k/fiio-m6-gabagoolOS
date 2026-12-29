#!/bin/sh
# The app engine (sloppy_script.c) against good and hostile scripts. ASAN=1: under AddressSanitizer; N=<count>: quick, so many damaged scripts.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-script.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -O1 -Wall -Wextra -DSL_APPS=1 $san -o "$work/script_test" "$test_dir/script_test.c" "$test_dir/../sloppy_script.c" -lm
mkdir "$work/app"
"$work/script_test" "$work/app" ${N:+"$N"}
