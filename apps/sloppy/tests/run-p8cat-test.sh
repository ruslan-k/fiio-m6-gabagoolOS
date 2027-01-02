#!/bin/sh
# Host test for the Lexaloffle BBS online PICO-8 catalog backend (sloppy_p8cat.c).
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-p8cat.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

build() {
    mkdir -p "$work/$1"
    ${CC:-cc} -std=gnu99 -O1 -Wall -Wextra -Werror -DSLOPPY_NET_TEST $2 \
        -I"$repo/apps/sloppy" -c "$repo/apps/sloppy/sloppy_p8cat.c" -o "$work/$1/p8cat.o"
    ${CC:-cc} -std=gnu99 -O1 -Wall -Wextra -DSLOPPY_NET_TEST $2 \
        -I"$repo/apps/sloppy" -c "$test_dir/p8cat_test.c" -o "$work/$1/test.o"
    ${CC:-cc} $2 "$work/$1/p8cat.o" "$work/$1/test.o" -lpthread -o "$work/$1/p8cat-test"
}

build plain "-O2 -g"
mkdir -p "$work/card"
"$work/plain/p8cat-test" "$work/card"

build san "-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
mkdir -p "$work/card-san"
ASAN_OPTIONS=detect_leaks=0 "$work/san/p8cat-test" "$work/card-san" >/dev/null
echo "PASS: p8cat backend under ASan + UBSan"
