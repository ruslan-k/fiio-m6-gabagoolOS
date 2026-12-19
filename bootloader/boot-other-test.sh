#!/bin/sh
# Mac test of the R1 boot menu, the Gabagool Launcher (hibyos_linux.c with
# sloppy_boot_menu.h, sloppy_boot_other.h and sloppy_boot_touch.h): the real
# menu code runs against a pretend card in a temporary folder, with the
# screen, the buttons, the finger and the clock faked.
#   sh bootloader/boot-other-test.sh        (ASAN=1 adds the sanitizers)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/boot-other-test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/inc/bitmaps" "$tmp/inc/kernel" "$tmp/card"
# the Rockbox headers hibyos_linux.c asks for; the test defines what it uses
for h in system lcd backlight button-target button core_alloc filesystem-app font power version \
         string-extra bitmaps/rockboxicon bitmaps/toolsicon bitmaps/hibyicon kernel/kernel-internal; do
    : > "$tmp/inc/$h.h"
done
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -fno-omit-frame-pointer"
cc -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-unused-const-variable -Wno-deprecated-declarations $san \
   -DTEST_CARD="\"$tmp/card\"" -I"$tmp/inc" -I"$tmp/inc/bitmaps" -I"$here" \
   "$here/boot-other-test.c" -o "$tmp/boot-other-test"
"$tmp/boot-other-test"
