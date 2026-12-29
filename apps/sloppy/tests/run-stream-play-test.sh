#!/bin/bash
# Songs that play while they come down (stream_play_test.c), with the real
# buffer, tag and codec code: FLAC 16/44, 24/96 and 24/192, AAC and ALAC with
# their index first and last, WAV, AIFF and Opus, made here from
# noise and tones, and any files given (an MP3, which a Mac cannot make).
# Outside a sandbox: the Mac's encoders do not load inside one.
#
#   run-stream-play-test.sh [song.mp3 ...]        SLOPPY_ASAN=1: under ASan
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
keep=${STREAM_WORK:-}                    # a folder to keep the built tool in, for another run
work=${keep:-$(mktemp -d "${TMPDIR:-/tmp}/sloppy-stream.XXXXXX")}
[ -n "$keep" ] || trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work"
work=$(CDPATH= cd -- "$work" && pwd -P)
san= conf=
[ "${SLOPPY_ASAN:-0}" = 1 ] && san="-fsanitize=address -fno-omit-frame-pointer"
export ASAN_OPTIONS=report_globals=0   # a codec loaded where another was: the old one's marks are still there
B="$work/build"
if [ ! -x "$B/warble.hibyr1" ]; then rm -rf "$work/bin" "$B" "$work/stub"; . "$test_dir/warble-build.inc"; fi
export PATH="$work/bin:$PATH"
[ -d /Applications/Xcode.app ] && export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
R="$repo"
flags="-I$B -I$B/lang -I$R/lib/fixedpoint -I$R/lib/rbcodec/test -I$R/apps -I$R/apps/gui -I$R/apps/recorder -I$R/firmware/kernel/include
  -I$R/firmware/export -I$R/firmware/include -I$R/firmware/target/hosted -I$R/firmware/target/hosted/sdl -I$R/lib/tlsf/src -I$R/lib/rbcodec
  -I$R/lib/rbcodec/codecs -I$R/lib/rbcodec/dsp -I$R/lib/rbcodec/metadata -I$R/lib/skin_parser -I$work/stub -DROCKBOX -DMEMORYSIZE=8 -DHIBY_R1
  -DTARGET_ID=124 -DTARGET_NAME=\"hibyr1\" -DYEAR=2026 -DMONTH=1 -DDAY=1 -DDEBUG -DWARBLE -DAPPLICATION -D__PCTOOL__ -Wno-pointer-sign
  -fno-builtin -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -g -O1 -std=gnu99 -DSL_STREAM_QUIET_MS=6000 $san"
o="$work/test"; rm -rf "$o"; mkdir -p "$o/songs" "$o/card"
for f in "$test_dir/stream_play_test.c" "$R/apps/buffering.c" "$R/apps/sloppy/sloppy_stream.c" "$R/firmware/common/linked_list.c" "$R/lib/rbcodec/metadata/metadata.c"; do
    gcc $flags "-DCODECDIR=\"$B/lib/rbcodec/codecs\"" -c "$f" -o "$o/$(basename "$f" .c).o"
done
libs=$(find "$B" -name '*.a' | grep -v -E 'codecs/|libasap|codeclib' | tr '\n' ' ')
gcc $san -o "$o/stream-play" "$o"/*.o $(find "$B/firmware" "$B/lib/rbcodec/test" -name '*.o' ! -name warble.o 2>/dev/null | tr '\n' ' ') $libs -L"$work/stub" -lassertshim -lpthread -lm

python3 - "$o/songs" <<'EOP'
# 16 and 24 bit songs: two tones that wander, and noise so that they do not pack to nothing
import math, random, struct, sys
def wav(name, rate, bits, secs):
    random.seed(3)
    n, out, a = rate * secs, bytearray(), 0.0
    full = (1 << (bits - 1)) - 1
    for i in range(n):
        a += 2 * math.pi * (300 + 200 * math.sin(i / rate)) / rate
        l = .4 * math.sin(a) + random.uniform(-.05, .05)
        r = .4 * math.sin(a * 1.5) + random.uniform(-.05, .05)
        out += (int(l * full) & ((1 << bits) - 1)).to_bytes(bits // 8, 'little') + (int(r * full) & ((1 << bits) - 1)).to_bytes(bits // 8, 'little')
    f = bits // 8 * 2
    open(sys.argv[1] + '/' + name, 'wb').write(b'RIFF' + struct.pack('<I', 36 + len(out)) + b'WAVEfmt ' +
        struct.pack('<IHHIIHH', 16, 1, 2, rate, rate * f, f, bits) + b'data' + struct.pack('<I', len(out)) + out)
wav('cd.wav', 44100, 16, 25)
# as an AIFF (afconvert pads its own with a chunk the codec does not take)
b = open(sys.argv[1] + '/cd.wav', 'rb').read()[44:]
n = len(b) // 4
x = bytearray(b); x[0::2], x[1::2] = b[1::2], b[0::2]
rate = struct.pack('>HQ', 16383 + 15, 44100 << 48)
body = b'AIFFCOMM' + struct.pack('>IHIH', 18, 2, n, 16) + rate + b'SSND' + struct.pack('>III', len(x) + 8, 0, 0) + x
open(sys.argv[1] + '/cd.aiff', 'wb').write(b'FORM' + struct.pack('>I', len(body)) + body)
wav('hi96.wav', 96000, 24, 8)
wav('hi192.wav', 192000, 24, 6)
EOP
cd "$o/songs"
for w in cd hi96 hi192; do afconvert -f flac -d flac $w.wav $w.flac; done
afconvert -f m4af -d aac -b 256000 cd.wav aac.m4a
afconvert -f m4af -d alac cd.wav alac.m4a
python3 "$test_dir/make_opus_vector.py" tone.opus 40 >/dev/null
rm hi192.wav hi96.wav
python3 - . <<'EOP'
# the index of an .m4a ahead of its music, and behind it
import struct, sys
def boxes(b, a, e):
    while a < e:
        n, = struct.unpack('>I', b[a:a + 4])
        if n == 1: n, = struct.unpack('>Q', b[a + 8:a + 16])
        yield b[a + 4:a + 8], a, n
        a += n
def shift(b, by):
    b = bytearray(b)
    def walk(a, e):
        for t, p, n in boxes(b, a, e):
            if t in (b'moov', b'trak', b'mdia', b'minf', b'stbl'): walk(p + 8, p + n)
            elif t == b'stco':
                for i in range(struct.unpack('>I', b[p + 12:p + 16])[0]):
                    q = p + 16 + 4 * i
                    b[q:q + 4] = struct.pack('>I', struct.unpack('>I', b[q:q + 4])[0] + by)
    walk(0, len(b))
    return bytes(b)
for name in ('aac', 'alac'):
    b = open(name + '.m4a', 'rb').read()
    x = {t: b[p:p + n] for t, p, n in boxes(b, 0, len(b)) if t in (b'ftyp', b'moov', b'mdat')}
    was = next(p for t, p, n in boxes(b, 0, len(b)) if t == b'mdat')
    f, m, d = x[b'ftyp'], x[b'moov'], x[b'mdat']
    open(name + '-first.m4a', 'wb').write(f + shift(m, len(f) + len(m) - was) + d)
    open(name + '-late.m4a', 'wb').write(f + d + shift(m, len(f) - was))
EOP
rm aac.m4a alac.m4a
for f in "$@"; do cp "$f" .; done
one() {                                  # each in a folder of its own, a few at a time
    d="$o/card/$(basename "$1")$2"; mkdir -p "$d"
    STREAM_DIR="$d" "$o/stream-play" 3072 "$1" $2 2>"$d.log" || { grep -E 'FAIL|ERROR|samples, the|^    #' "$d.log" | head -12; tail -3 "$d.log"; echo "FAIL: $(basename "$1") $2 (exit $?)"; return 1; }
}
export -f one; export o
{ for f in "$PWD"/*; do printf '%s\n' "$f" all; done; printf '%s\n' "$PWD/cd.flac" ends; } | tr '\n' '\0' | xargs -0 -n2 -P5 bash -c 'one "$1" "$2"' _ || exit 1
echo "stream play test: ok"
