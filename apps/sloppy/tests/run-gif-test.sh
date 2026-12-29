#!/bin/sh
# The GIF reader (gif_test.c): stills of every colour depth, interlaced ones, an animation with its own
# colour tables, clear colours and delays, cut and damaged files. On a Mac it also reads a GIF that
# sips made from a picture drawn here. ASAN=1: under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-gif.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -std=gnu99 -Wall -Wextra -Werror -O1 $san -o "$work/gif_test" "$test_dir/gif_test.c"
if command -v sips >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1; then
    # a 96 x 64 picture of 12 flat colours as a BMP and as plain pixels; sips turns the BMP into a GIF
    python3 - "$work" <<'PY'
import struct, sys
d = sys.argv[1]; w, h = 96, 64
cols = [(8*i*3 % 256 & 0xf8, 16*i % 256 & 0xfc, 255 - 20*i & 0xf8) for i in range(12)]
px = [[cols[(x // 8 + y // 8 * 5) % 12] for x in range(w)] for y in range(h)]
row = lambda r: b''.join(bytes((b, g, rr)) for rr, g, b in r)
body = b''.join(row(px[y]) for y in range(h - 1, -1, -1))
open(d + '/a.bmp', 'wb').write(b'BM' + struct.pack('<IHHI', 54 + len(body), 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(body), 2835, 2835, 0, 0) + body)
open(d + '/a.ppm', 'wb').write(b'P6 %d %d 255\n' % (w, h) + b''.join(bytes(c) for r in px for c in r))
PY
    if sips -s format gif "$work/a.bmp" --out "$work/a.gif" >/dev/null 2>&1; then
        TMPDIR="$work" "$work/gif_test" "$work/a.gif" "$work/a.ppm"
        exit 0
    fi
fi
TMPDIR="$work" "$work/gif_test"
