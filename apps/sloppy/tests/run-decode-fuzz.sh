#!/bin/bash
# The playback decoders (lib/rbcodec/codecs) against damaged files, under
# ASan and UBSan: Rockbox's own warble player is built for the R1's config
# with a stand-in SDL, then plays the files in decode/ that once crashed or
# hung a codec, and each file given, damaged the same way each run.
# A hang is a play that has not finished in 10 s. Each file plays from its
# start and from its middle, and a division by zero fails it.
#
#   run-decode-fuzz.sh [-n mutants a file] [file ...]      default 1000
set -eu
n=1000
[ "${1:-}" = -n ] && { n=$2; shift 2; }
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-decode.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/runs"
san="-fsanitize=address,undefined -fno-sanitize-recover=address"
conf="--with-address-sanitizer --with-ubsan"
. "$test_dir/warble-build.inc"
cat > "$work/mut.c" <<'EOF'
/* mut <file> <seed> <out>: one damaged copy, the same for the same seed */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static unsigned rs;
static unsigned rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 8; }
int main(int argc, char **argv)
{
    static const uint32_t words[] = { 0xffffffffu, 0x7fffffffu, 0x80000000u, 0, 0xfffffff0u, 0x10000 };
    static const unsigned char bytes[] = { 0, 0xff, 0x7f, 0x80, 0xfe, 1 };
    FILE *f = argc == 4 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    fseek(f, 0, SEEK_END); size_t len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *m = malloc(len + 4);
    if (!len || fread(m, 1, len, f) != len) return 2;
    fclose(f);
    rs = (unsigned)atoi(argv[2]);
    for (int j = 0, k = 1 + rnd() % 8; j < k; j++) {
        size_t at = rnd() % len;
        if (rnd() % 2) at = rnd() % (len < 4096 ? len : 4096);   /* half in the headers */
        uint32_t v;
        switch (rnd() % 6) {
        case 0: m[at] ^= 1u << (rnd() % 8); break;
        case 1: m[at] = bytes[rnd() % 6]; break;
        case 2: v = words[rnd() % 6]; if (at + 4 <= len) memcpy(m + at, &v, 4); break;
        case 3: v = __builtin_bswap32(words[rnd() % 6]); if (at + 4 <= len) memcpy(m + at, &v, 4); break;
        case 4: if (rnd() % 3 == 0) len = at + 1; else m[at] ^= 0x80; break;
        default: m[at] = (unsigned char)rnd(); break;
        }
    }
    f = fopen(argv[3], "wb"); fwrite(m, 1, len, f); fclose(f);
    return 0;
}
EOF
clang -O1 -w -o "$work/mut" "$work/mut.c"

export ASAN_OPTIONS=detect_leaks=0:allocator_may_return_null=1 UBSAN_OPTIONS=print_stacktrace=1
# play one file, from its start and then from its middle (a byte offset, as
# Your taste starts its clips); prints why it failed, if it did. A division
# by zero is a crash on the R1 (MIPS traps it): UBSan's report of one counts.
play1() {
    local rc=0
    timeout -s KILL 10 "$B/warble.hibyr1" -c "wait=13230000:halt=1$2" "$1" /dev/null >/dev/null 2>"$work/err" || rc=$?
    if [ $rc -eq 137 ]; then echo "hang$3"
    elif grep -q "ERROR: AddressSanitizer\|ROCKBOX ASSERT\|runtime error: division by zero" "$work/err"; then
        echo "$(grep -m1 -E "ERROR: AddressSanitizer|ROCKBOX ASSERT|runtime error: division by zero" "$work/err")$3"
        grep -m3 -E "^ +#[0-9]+ " "$work/err"
    elif [ $rc -ge 128 ]; then echo "signal $((rc - 128))$3"
    fi
}
play() {
    local why size
    why=$(play1 "$1" "" "")
    [ -n "$why" ] && { echo "$why"; return; }
    size=$(wc -c < "$1" | tr -d ' ')
    play1 "$1" ":offset=$((size / 2))" " (from byte $((size / 2)))"
}
status=0
# Gapless: a tone of an odd number of frames, encoded the way a Mac or
# iTunes does (AAC with its priming and padding noted) and as FLAC, comes
# out of the decoder the same length to the frame: the encoder's silence is
# trimmed, nothing of the song is. (MP3: no encoder here to make one.)
python3 -I - "$work/tone.wav" <<'PY'
import math, struct, sys, wave
n = 88237                                   # 2 s and 37 frames at 44.1 kHz
w = wave.open(sys.argv[1], 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(b''.join(struct.pack('<hh', int(9000 * math.sin(i * 0.0627)), int(9000 * math.sin(i * 0.0313))) for i in range(n)))
w.close()
PY
frames() { python3 -I -c 'import sys,wave; print(wave.open(sys.argv[1]).getnframes())' "$1"; }
want=$(frames "$work/tone.wav")
for kind in "m4af aac m4a" "flac flac flac"; do
    read -r ff df ext <<< "$kind"
    if ! afconvert -f "$ff" -d "$df" "$work/tone.wav" "$work/tone.$ext" >/dev/null 2>&1; then echo "skip gapless .$ext: afconvert can't write it"; continue; fi
    "$B/warble.hibyr1" "$work/tone.$ext" "$work/out-$ext.wav" >/dev/null 2>"$work/err" || true
    got=$(frames "$work/out-$ext.wav" 2>/dev/null || echo 0)
    if [ "$got" = "$want" ]; then echo "ok  gapless .$ext: $got frames in, $got out"
    else echo "FAIL gapless .$ext: $want frames in, $got out ($(grep -m1 Trim "$work/err" || echo no trim))"; status=1; fi
done
for f in "$test_dir"/decode/*; do
    why=$(play "$f")
    if [ -n "$why" ]; then echo "FAIL decode/$(basename "$f"): $why"; status=1; fi
done
[ $status = 0 ] && echo "ok  decode/: $(ls "$test_dir/decode" | wc -l | tr -d ' ') files that once crashed or hung"
for s in "$@"; do
    b=$(basename "$s"); bad=0
    for i in $(seq 1 "$n"); do
        m="$work/runs/$i.${b##*.}"
        "$work/mut" "$s" "$i" "$m"
        why=$(play "$m")
        if [ -n "$why" ]; then
            cp "$m" "/tmp/sloppy-decode-$b-$i.${b##*.}"
            echo "FAIL $b, damaged copy $i (kept in /tmp/sloppy-decode-$b-$i.${b##*.}): $why"; bad=1; status=1
        fi
        rm -f "$m"
    done
    [ $bad = 0 ] && echo "ok  $b: $n damaged copies played"
done
exit $status
