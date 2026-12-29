#!/bin/bash
# The keys of USB-C earphones and Bluetooth headphones, and a held volume key: remote_key_test.c.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-keys.XXXXXX"); trap 'rm -rf "$work"' EXIT HUP INT TERM
${CC:-cc} -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -g -fsanitize=${SANITIZERS:-address,undefined} \
    -I"$test_dir/key_stubs" -I"$repo/firmware/target/hosted" -I"$repo/firmware/target/hosted/hiby/r1" -I"$repo/apps/sloppy" \
    "$test_dir/remote_key_test.c" -o "$work/test"
"$work/test"
