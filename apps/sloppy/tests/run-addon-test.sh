#!/bin/sh
# Add-on packs: good ones, hostile ones, damaged ones (addon_test.py, addon_test.c). ASAN=1: under AddressSanitizer; APPS=1: a player that runs apps.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$test_dir/../../..
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-addon.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -O1 -Wall -Wextra -Werror -DSLOPPY_NET_TEST -DSL_APPS=${APPS:-0} $san -I"$test_dir/.." -I"$repo/firmware/include" \
    -c -o "$work/addon.o" "$test_dir/../sloppy_addon.c"
printf '#include <sys/param.h>\n#include <stdint.h>\n#include <stdbool.h>\n#define ARRAYLEN(a) (sizeof(a) / sizeof((a)[0]))\n' > "$work/system.h"   # all they take from the firmware's
cp "$work/system.h" "$work/config.h"; cp "$repo/firmware/include/inflate.h" "$work/"
cc -std=gnu99 -O1 -DSL_APPS=${APPS:-0} $san -I"$test_dir/.." -I"$work" -c -o "$work/test.o" "$test_dir/addon_test.c"
cc -std=gnu99 -O1 $san -I"$work" -I"$repo/firmware/include" -o "$work/addon_test" "$work/test.o" "$work/addon.o" \
    "$repo/firmware/common/inflate.c" "$repo/firmware/common/adler32.c" "$repo/firmware/common/crc32.c"
PYTHONDONTWRITEBYTECODE=1 python3 "$test_dir/addon_test.py" "$work/addon_test" "$work" "$repo/tools"
