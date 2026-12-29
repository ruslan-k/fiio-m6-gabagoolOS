#!/bin/sh
# When a song that still comes down may start (stream_start_test.c).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
w=$(mktemp -d "${TMPDIR:-/tmp}/start.XXXXXX")
trap 'rm -rf "$w"' EXIT
${CC:-cc} -std=gnu11 -g -O1 -Wall -Wno-deprecated-declarations "$here/stream_start_test.c" -o "$w/t"
"$w/t"
