#!/bin/sh
# The DLNA player against a pretend phone and music server (dlna_phone.py), on this Mac alone: nothing is announced.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
w=$(mktemp -d "${TMPDIR:-/tmp}/dlna.XXXXXX")
trap 'rm -rf "$w"' EXIT
mkdir "$w/inc" "$w/card"
: > "$w/inc/config.h"
SAN=
[ -z "${SLOPPY_ASAN:-}" ] || SAN="-fsanitize=address,undefined -fno-omit-frame-pointer"
${CC:-cc} -std=gnu11 -g -O1 -Wall -Wno-deprecated-declarations $SAN -DSLOPPY_NET_TEST -I"$w/inc" -I"$here/.." -Wl,-undefined,dynamic_lookup \
  "$here/dlna_test.c" "$here/../sloppy_stream.c" -o "$w/t"
python3 "$here/dlna_phone.py" "$w/t" "$w/card"
