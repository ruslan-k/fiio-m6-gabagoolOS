#!/bin/sh
# The tag readers (lib/rbcodec/metadata) against damaged files, under ASan
# and UBSan: every format the generators and afconvert can make, mutated
# the same way each run, plus the files in meta/ that once hung or crashed
# them. A divide by zero is a crash on the R1 (MIPS traps it).
#
#   run-meta-fuzz.sh [mutants a seed]      default 4000
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-meta.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/bin" "$work/build" "$work/seeds" "$work/gen"
# Xcode's ASan runtime: the Command Line Tools' hangs before main on macOS 27
[ -d /Applications/Xcode.app ] && export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
unset SDKROOT || true
san="-fsanitize=address,undefined -fno-sanitize-recover=undefined -g"
printf '#!/bin/sh\nexec clang -Wno-everything %s -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -I"%s/lib/skin_parser" "$@"\n' "$san" "$repo" > "$work/bin/gcc-15"
printf '#!/bin/sh\nexec clang -E "$@"\n' > "$work/bin/cpp-15"
printf '#!/bin/sh\nexec ar "$@"\n' > "$work/bin/gcc-ar-15"
printf '#!/bin/sh\n[ "$1" = --version ] && echo 2.30.0\nexit 0\n' > "$work/bin/sdl2-config"
chmod +x "$work/bin/"*
export PATH="$work/bin:$PATH"
B="$work/build"
# the database tool's objects (its own link is not needed, and fails under ASan)
(cd "$B" && "$repo/tools/configure" --target=hibyr1 --type=d >configure.log 2>&1 && make -j8 >make.log 2>&1) || true
# struct mp3entry's size follows MEMORYSIZE: the tool's own, so the year fields read back where the readers put them
mem=$(sed -n 's/^export MEMORYSIZE=//p' "$B/Makefile")
cc() {
    clang -O1 -w -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -std=gnu99 \
        -DROCKBOX -DMEMORYSIZE=${mem:-8} -DHIBY_R1 -DTARGET_ID=124 '-DTARGET_NAME="hibyr1"' -DAPPLICATION -D__PCTOOL__ -DDBTOOL -DDEBUG \
        -I"$B" -I"$B/lang" -I"$repo/firmware/target/hosted/sdl/database" -I"$repo/firmware/target/hosted/sdl" \
        -I"$repo/firmware/target/hosted" -I"$repo/lib/fixedpoint" -I"$repo/apps/gui" -I"$repo/firmware/kernel/include" \
        -I"$repo/firmware/export" -I"$repo/firmware/include" -I"$repo/apps" -I"$repo/apps/recorder" -I"$repo/lib/rbcodec" \
        -I"$repo/lib/rbcodec/metadata" -I"$repo/lib/rbcodec/dsp" -I"$repo/tools/database" -I"$repo/lib/skin_parser" \
        -I"$repo/apps/sloppy" -I"$repo/lib/lvgl" -I"$repo/uisimulator/sdl" "$@"
}
cc $san -c "$test_dir/meta_fuzz.c" -o "$B/meta_fuzz.o"
objs=$(cd "$B" && find apps firmware lib -name '*.o' ! -path 'lib/fixedpoint/*' ! -name database.o ! -name main.o | sed "s|^|$B/|")
clang $san -o "$B/meta-fuzz" "$B/meta_fuzz.o" $objs "$B/lib/libfixedpoint.a"
# A cover in an Ogg comment, through the tags and then the picture decoders (ogg_cover_test.c).
# The JPEG decoder, the scaler and inflate shift into the sign bit on purpose: ASan only for them.
mkdir -p "$B/cover"
cc $san -c "$test_dir/ogg_cover_test.c" -o "$B/cover/test.o"
cc $san -c "$repo/apps/recorder/png_load.c" -o "$B/cover/png_load.o"
cc $san -c "$repo/firmware/common/adler32.c" -o "$B/cover/adler32.o"
for f in apps/recorder/jpeg_load apps/recorder/resize firmware/common/inflate; do
    cc -fsanitize=address -g -c "$repo/$f.c" -o "$B/cover/$(basename $f).o"
done
clang $san -o "$B/ogg-cover-test" "$B"/cover/*.o $objs "$B/lib/libfixedpoint.a"

# the seeds: one file of each kind
S="$work/seeds"
python3 -I "$test_dir/gen_dsd.py" "$work/gen" >/dev/null
python3 -I "$test_dir/gen_midi.py" "$work/gen" >/dev/null
mkdir -p "$work/cover"
python3 -I "$test_dir/gen_ogg_cover.py" "$work/cover" "$test_dir/../art/gabagool.jpg"
cp "$work/cover/png64-d2.opus" "$S/png-cover.opus"
cp "$work/cover/jpg-d2.opus" "$S/jpg-cover.opus"
cp "$work/gen/tone64.dsf" "$work/gen/arp.mid" "$work/gen/tone440.rmi" "$test_dir/tone.flac" "$test_dir/tone-flac.ogg" \
   "$test_dir/tone-opus.ogg" "$test_dir/wvdsd/tone64-fast.wv" "$test_dir/wvdsd/mono64-fast.wv" "$S/"
python3 -I - "$test_dir" "$S" <<'PY'
import sys, os, importlib.util, wave, struct, math
spec = importlib.util.spec_from_file_location('g', sys.argv[1] + '/gen_library.py')
g = importlib.util.module_from_spec(spec); spec.loader.exec_module(g)
g.song(os.path.join(sys.argv[2], 'id3.mp3'), 'Title', 'Artist', 'Album', 'AA', 3, 1, 1999, 'Rock',
       [('TDOR', '1969-02-28'), ('TORY', '1970'), ('TXXX', 'originalyear\x001971')])
g.flac(os.path.join(sys.argv[2], 'orig.flac'), ['TITLE=T', 'DATE=1999', 'ORIGINALDATE=1969-02-28', 'ORIGINALYEAR=1970'])
g.flac(os.path.join(sys.argv[2], 'cue.flac'), ['TITLE=Inside', 'ARTIST=Cue Artist', 'CUESHEET=' + g.SHEET % ('Sheet inside', 'Inside.flac')])
# FLACs with a PICTURE block: a short description, and one longer than the
# reader's buffer (bug 0b: its picture size was read from past the buffer)
def picture(path, desc):
    jpg = b'\xff\xd8\xff\xe0' + b'\x00\x10JFIF\x00' + bytes(400) + b'\xff\xd9'
    mime = b'image/jpeg'
    pic = struct.pack('>II', 3, len(mime)) + mime + struct.pack('>I', len(desc)) + desc + struct.pack('>IIIII', 500, 500, 24, 0, len(jpg)) + jpg
    g.flac(path, ['TITLE=Pic', 'ARTIST=A'])
    b = bytearray(open(path, 'rb').read())
    b[b.index(b'\x84', 4 + 4 + 34)] = 0x04          # the comments are no longer the last block
    open(path, 'wb').write(bytes(b) + bytes([0x86]) + struct.pack('>I', len(pic))[1:] + pic + bytes(64))
picture(os.path.join(sys.argv[2], 'pic.flac'), b'Front')
picture(os.path.join(sys.argv[2], 'pic-long.flac'), b'x' * 700)
w = wave.open(os.path.join(sys.argv[2], 't.wav'), 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(b''.join(struct.pack('<hh', int(8000 * math.sin(i * 0.06)), 0) for i in range(22050))); w.close()
PY
afconvert -f m4af -d aac "$S/t.wav" "$S/aac.m4a"
afconvert -f m4af -d alac "$S/t.wav" "$S/alac.m4a"
afconvert -f AIFF -d BEI16 "$S/t.wav" "$S/t.aiff"
# afconvert's files carry no tags: the same AAC file with every tag the MP4
# reader knows, first in its moov so the damage lands on them (GitHub #7: a
# track number of 0 crashed the scan, and no seed had a track number at all)
python3 -I - "$S/aac.m4a" "$S/tagged.m4a" <<'PY'
import struct, sys
def box(t, body): return struct.pack('>I', 8 + len(body)) + t + body
def data(kind, body): return box(b'data', struct.pack('>II', kind, 0) + body)
def text(t, v): return box(t, data(1, v.encode()))
def free(name, v): return box(b'----', box(b'mean', b'\0\0\0\0com.apple.iTunes') + box(b'name', b'\0\0\0\0' + name.encode()) + data(1, v.encode()))
ilst = box(b'ilst',
    text(b'\xa9nam', 'Title') + text(b'\xa9ART', 'Artist') + text(b'aART', 'Album Artist') + text(b'\xa9alb', 'Album') +
    text(b'\xa9grp', 'Group') + text(b'\xa9wrt', 'Composer') + text(b'\xa9cmt', 'Comment') + text(b'\xa9day', '1999-05-01') +
    text(b'\xa9gen', 'Rock') + box(b'gnre', data(0, struct.pack('>H', 18))) +
    box(b'trkn', data(0, struct.pack('>HHHH', 0, 3, 12, 0))) + box(b'disk', data(0, struct.pack('>HHH', 0, 1, 2))) +
    box(b'covr', data(13, b'\xff\xd8\xff\xe0' + b'\0' * 28)) +
    free('iTunSMPB', ' 00000000 00000840 000001C0 0000000000005622 00000000 00000000 00000000 00000000') +
    free('replaygain_track_gain', '-6.50 dB') + free('replaygain_album_peak', '0.98') +
    free('MusicBrainz Track Id', '0f0e0d0c-1111-2222-3333-444455556666') + free('album artist', 'AA') + free('composer', 'C') +
    free('ORIGINALDATE', '1969-02-28'))
udta = box(b'udta', box(b'meta', b'\0\0\0\0' + box(b'hdlr', b'\0' * 8 + b'mdirappl' + b'\0' * 9) + ilst))
src = open(sys.argv[1], 'rb').read()
out, at = b'', 0
while at + 8 <= len(src):
    size, kind = struct.unpack('>I4s', src[at:at + 8])
    if size < 8: size = len(src) - at
    out += box(b'moov', udta + src[at + 8:at + size]) if kind == b'moov' else src[at:at + size]
    at += size
assert b'ilst' in out
open(sys.argv[2], 'wb').write(out)
PY
# the formats nothing here can encode, by their headers and tags, with music's worth of bytes behind them:
# a damaged one must not send its reader through the whole file
python3 -I - "$S" <<'PY'
import os, random, struct, sys, uuid
random.seed(5)
noise = bytes(random.getrandbits(8) for _ in range(24000))
def put(name, b): open(os.path.join(sys.argv[1], name), 'wb').write(b)
def apev2(items):
    body = b''.join(struct.pack('<II', len(v), 0) + k.encode() + b'\0' + v for k, v in items)
    end = lambda flags: b'APETAGEX' + struct.pack('<IIII', 2000, len(body) + 32, len(items), flags) + bytes(8)
    return end(0xa0000000) + body + end(0x80000000)
tags = apev2([('Title', b'Title'), ('Artist', b'Artist'), ('Album', b'Album'), ('Year', b'1999'), ('Track', b'3/12'), ('Disc', b'1/2'),
              ('Genre', b'Rock'), ('replaygain_track_gain', b'-6.50 dB'), ('Cover Art (Front)', b'c.jpg\0' + b'\xff\xd8\xff\xe0' + bytes(400))])
put('new.ape', b'MAC ' + struct.pack('<HHIIIIIII', 3990, 0, 52, 24, 40, 0, len(noise), 0, 0) + bytes(16) +
    struct.pack('<HHIIIHHI', 2000, 0, 73728, 5000, 10, 16, 2, 44100) + struct.pack('<10I', *range(76, 2076, 200)) + noise + tags)
put('sv7.mpc', b'MP+\x07' + struct.pack('<IIIIII', 3000, 0x0f000000, 0, 0, 0, 0) + noise + tags)
put('sv8.mpc', b'MPCK' + b'SH' + bytes([14]) + bytes(4) + b'\x08' + b'\x81\x80\x00' + b'\x00' + b'\x1f\x10' + b'RG' + bytes([12]) + b'\x01' + bytes(8) +
    b'AP' + b'\x8c\x9a\x40' + noise + tags)
put('x.tta', b'TTA1' + struct.pack('<HHHIII', 1, 2, 16, 44100, 441000, 0) + noise + tags)
put('adts.aac', b''.join(b'\xff\xf1\x50\x80' + struct.pack('>H', 107 << 5 | 0x1f) + b'\xfc' + noise[i * 100:i * 100 + 100] for i in range(200)))
put('x.au', b'.snd' + struct.pack('>IIIII', 28, 100000, 3, 44100, 2) + b'tag\0' + noise)
g = lambda s: uuid.UUID(s).bytes_le
obj = lambda i, b: g(i) + struct.pack('<Q', 24 + len(b)) + b
u = lambda s: s.encode('utf-16-le') + b'\0\0'
cd = [u('Title'), u('Artist'), b'', b'', b'']
ext = [('WM/AlbumTitle', 'Album'), ('WM/Year', '1999'), ('WM/TrackNumber', '3'), ('WM/Genre', 'Rock'), ('replaygain_track_gain', '-6.5 dB')]
ec = struct.pack('<H', len(ext)) + b''.join(struct.pack('<H', len(u(k))) + u(k) + struct.pack('<HH', 0, len(u(v))) + u(v) for k, v in ext)
wfx = struct.pack('<HHIIHHH', 0x161, 2, 44100, 16000, 2973, 16, 10) + bytes(10)
sp = g('F8699E40-5B4D-11CF-A8FD-00805F5C442B') + g('BFC3CD50-618F-11CF-8BB2-00AA00B4E220') + struct.pack('<QIIHI', 0, len(wfx), 0, 1, 0) + wfx
fp = bytes(16) + struct.pack('<QQQQQIIII', 200000, 0, 60, 100000000, 100000000, 3000, 2, 2973, 2973) + struct.pack('<I', 128000)[:0]
parts = [obj('8CABDCA1-A947-11CF-8EE4-00C00C205365', fp), obj('B7DC0791-A9B7-11CF-8EE6-00C00C205365', sp),
         obj('75B22633-668E-11CF-A6D9-00AA0062CE6C', struct.pack('<5H', *map(len, cd)) + b''.join(cd)),
         obj('D2D0A440-E307-11D2-97F0-00A0C95EA850', ec)]
put('x.wma', obj('75B22630-668E-11CF-A6D9-00AA0062CE6C', struct.pack('<IBB', len(parts), 1, 2) + b''.join(parts)) +
    obj('75B22636-668E-11CF-A6D9-00AA0062CE6C', bytes(16) + struct.pack('<QH', 60, 0x101) + noise))
put('x.adx', b'\x80\0\x01\x1c' + bytes([3, 18, 4, 2]) + struct.pack('>II', 44100, 441000) + b'\x01\xf4\x03\0' + bytes(4) +
    struct.pack('>IIIII', 1, 0, 0, 44100, 90000) + bytes(0x11a - 44) + b'(c)CRI' + noise)
put('x.oma', b'EA3\x02\0\x60\xff\xff' + bytes(24) + b'\0' + (1 << 17 | 1 << 13 | 48).to_bytes(3, 'big') + bytes(60) + noise)
put('x.ac3', (b'\x0b\x77\0\0\x14' + noise[:763]) * 200)
def page(serial, seq, gran, flags, body): return b'OggS\0' + bytes([flags]) + struct.pack('<QIII', gran, serial, seq, 0) + bytes([len(body) // 255 + 1]) + b'\xff' * (len(body) // 255) + bytes([len(body) % 255]) + body
vc = lambda *t: struct.pack('<I', 4) + b'test' + struct.pack('<I', len(t)) + b''.join(struct.pack('<I', len(x)) + x.encode() for x in t)
put('vorbis.ogg', page(7, 0, 0, 2, b'\x01vorbis' + struct.pack('<IBIIII', 0, 2, 44100, 0, 160000, 0) + b'\xb8\x01') +
    page(7, 1, 0, 0, b'\x03vorbis' + vc('TITLE=Title', 'ARTIST=Artist', 'ALBUM=Album', 'DATE=1999', 'TRACKNUMBER=3/12') + b'\x01') +
    b''.join(page(7, 2 + i, 4096 * (i + 1), 4 if i == 39 else 0, noise[i * 500:i * 500 + 4000]) for i in range(40)))
put('long.mp3', open(os.path.join(sys.argv[1], 'id3.mp3'), 'rb').read() + noise * 10)   # as long as a song
PY

export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
status=0
mkdir -p "$work/card"; cd "$work/card"
# the original release year, as Picard writes it, read from each seed that has one
for s in id3.mp3 orig.flac tagged.m4a; do
    if "$B/meta-fuzz" 0 "$S/$s" 2>"$work/err" | grep -q "original 1969$"; then echo "ok  $s: original release year 1969 read"
    else echo "FAIL $s: original release year not read"; "$B/meta-fuzz" 0 "$S/$s" | head -1; status=1; fi
done
"$B/meta-fuzz" -1 "$test_dir"/meta/* >/dev/null 2>"$work/err" || { echo "FAIL: a file in meta/"; tail -20 "$work/err"; status=1; }
# both FLAC pictures found where they are: 413 bytes of JPEG each
for s in pic.flac pic-long.flac; do
    if "$B/meta-fuzz" 0 "$S/$s" 2>"$work/err" | grep -q "picture at [0-9]*, 413 bytes$"; then echo "ok  $s: its picture found"
    else echo "FAIL $s: picture not found where it is"; "$B/meta-fuzz" 0 "$S/$s"; cat "$work/err"; status=1; fi
done
# Opus covers: found by the tags, decoded where they lie, a PNG as its plain file; damaged copies read
if (cd "$work/cover" && "$B/ogg-cover-test" "${1:-4000}" png64-*.opus jpg-*.opus) >"$work/out" 2>"$work/err"
then echo "ok  $(grep -c '^ok' "$work/out") Opus files with a PNG or JPEG cover: decoded, ${1:-4000} damaged copies of each read"
else echo "FAIL: Opus covers"; grep FAIL "$work/out" || true; grep -a -m8 -E 'ERROR: AddressSanitizer|runtime error|HANG|SUMMARY|ogg-cover-test ' "$work/err" || true; status=1; fi
for f in "$test_dir"/meta/*.opus; do cp "$f" "$work/cover/once-$(basename "$f")"; done
if (cd "$work/cover" && "$B/ogg-cover-test" -1 once-*.opus) >"$work/out" 2>"$work/err"
then echo "ok  $(grep -c '^ok' "$work/out") Opus files whose cover once crashed or hung the player: read"
else echo "FAIL: an Opus file in meta/"; grep -a -m6 -E 'ERROR: AddressSanitizer|runtime error|HANG|SUMMARY|ogg-cover-test ' "$work/err" || true; status=1; fi
if (cd "$work/cover" && "$B/ogg-cover-test" 0 png700-*.opus) >"$work/out" 2>"$work/err"
then echo "ok  $(grep -c '^ok' "$work/out") Opus files with a 700 px PNG cover over several pages: decoded"
else echo "FAIL: large Opus PNG covers"; grep FAIL "$work/out" || true; tail -3 "$work/err"; status=1; fi
for s in "$S"/*; do
    if "$B/meta-fuzz" "${1:-4000}" "$s" >"$work/out" 2>"$work/err"
    then echo "ok  $(basename "$s"): ${1:-4000} damaged copies read, $(sed -n 's/.*read, //p' "$work/out")"
    else echo "FAIL $(basename "$s"):"; grep -m3 -E 'ERROR: AddressSanitizer|runtime error|HANG|SUMMARY|PICTURE OUT' "$work/err"; status=1; fi
done
exit $status
