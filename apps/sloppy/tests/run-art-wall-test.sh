#!/bin/sh
# "Set as wallpaper"'s maker with the real stb_image (art_wall_test.c):
# makes its test pictures, builds it with the current simulator's flags, runs it.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-wall.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/root/pics" "$work/root/.rockbox"
python3 - "$work/root/pics" <<'PY'
import struct, sys, zlib
d = sys.argv[1]
def png(name, w, h, px):
    raw = b''.join(b'\0' + bytes(c for x in range(w) for c in px(x, y)) for y in range(h))
    def chunk(t, b): return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
    open(f'{d}/{name}', 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                                    + chunk(b'IDAT', zlib.compress(raw, 1)) + chunk(b'IEND', b''))
png('wide.png', 1600, 900, lambda x, y: (230, 20, 20) if 530 <= x < 1070 else (20, 20, 230))
png('tall.png', 900, 3000, lambda x, y: (20, 230, 20) if 750 <= y < 2250 else (20, 20, 230))
png('small.png', 120, 90, lambda x, y: (30, 30, 30) if x < 60 else (220, 220, 220))
png('white.png', 400, 300, lambda x, y: (255, 255, 255))
def gif(name, w, h, frames, cut=None):
    b = b'GIF89a' + struct.pack('<HH', w, h) + b'\x91\0\0' + bytes((0, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255))
    for px in frames:
        v = n = 0; o = bytearray(); k = 0
        def put(c):
            nonlocal v, n
            v |= c << n; n += 8
            while n >= 8: o.append(v & 255); v >>= 8; n -= 8
        for y in range(h):
            for x in range(w):
                if k % 100 == 0: put(128)          # cleared often: the codes stay 8 bits
                put(px(x, y)); k += 1
        put(129)
        b += b'\x21\xf9\4\0\x0a\0\0\0\x2c' + struct.pack('<HHHH', 0, 0, w, h) + b'\0\7'
        b += b''.join(bytes((len(o[i:i + 255]),)) + bytes(o[i:i + 255]) for i in range(0, len(o), 255)) + b'\0'
    b += b'\x3b'
    open(f'{d}/{name}', 'wb').write(b[:cut] if cut else b)
black = lambda x, y: 0
split = lambda x, y: 1 if x < 120 else 2
gif('fades-in.gif', 240, 400, (black, black, split))
gif('black.gif', 240, 400, (black, black))
gif('cut-off.gif', 240, 400, (split, split), 130000)
gif('too-large.gif', 481, 100, (black,))
gif('damaged.gif', 240, 400, (split,), 20)
def bmp(name, w, h, px):
    row = (w * 3 + 3) & ~3
    b = b''.join(b''.join(bytes(reversed(px(x, y))) for x in range(w)).ljust(row, b'\0') for y in range(h - 1, -1, -1))
    open(f'{d}/{name}', 'wb').write(b'BM' + struct.pack('<IHHI', 54 + len(b), 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(b), 2835, 2835, 0, 0) + b)
bmp('plain.bmp', 121, 90, lambda x, y: (255, 0, 0) if y < 45 else (0, 0, 255))
def deep(name, w, h):                          # 16 bits a colour
    raw = (b'\0' + b'\x80\0' * (w * 4)) * h
    def chunk(t, b): return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
    open(f'{d}/{name}', 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 16, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
deep('deep.png', 1080, 1920)
png('flat.png', 1080, 1920, lambda x, y: (128, 128, 128))
open(f'{d}/empty.gif', 'wb').close()
open(f'{d}/notes.txt', 'w').write('not a picture\n')
PY
if command -v sips >/dev/null 2>&1; then
    sips -s format jpeg "$test_dir/../wallpapers/pillars.png" --out "$work/root/pics/photo.jpg" >/dev/null
    sips -s format jpeg -z 6000 4000 "$test_dir/../wallpapers/pillars.png" --out "$work/root/pics/phone.jpg" >/dev/null
elif command -v ffmpeg >/dev/null 2>&1; then
    ffmpeg -loglevel error -y -i "$test_dir/../wallpapers/pillars.png" "$work/root/pics/photo.jpg"
    ffmpeg -loglevel error -y -i "$test_dir/../wallpapers/pillars.png" -vf scale=4000:6000 "$work/root/pics/phone.jpg"
else
    echo "art test: SKIP (no sips or ffmpeg to make the JPEG)"
    exit 77
fi
. "$test_dir/art-test-flags.sh"
art_build "$test_dir/art_wall_test.c" "$work/art-wall-test" 2> "$work/build.log" \
    || { grep -E "error" "$work/build.log" | head -20; exit 1; }
"$work/art-wall-test" "$work/root"
