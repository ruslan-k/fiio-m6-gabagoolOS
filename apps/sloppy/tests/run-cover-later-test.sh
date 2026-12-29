#!/bin/sh
# A cover made after its song sounds, with the real buffer code, JPEG decoder
# and scaler (cover_later_test.c): makes a picture and a stand-in song, builds
# the test with the harness's include flags, runs it.
# SLOPPY_ASAN=1: built with AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
support=${SLOPPY_SUPPORT:-$repo/../build-support}
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-cover-later.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/inc"
# a cover as songs carry them: 1400 px, a photograph
sips -s format jpeg -z 1400 1400 "$test_dir/../wallpapers/pillars.png" --out "$work/cover.jpg" >/dev/null
head -c 900000 /dev/urandom > "$work/song.bin"
# the simulator's lang.h names the folder it was made in
sed "s#\"/[^\"]*/build-sim/#\"$support/build-sim/#" "$support/build-sim/lang/lang.h" > "$work/inc/lang.h"
flags=$(python3 - "$support" "$repo" "$work/inc" <<'PY'
import re, shlex, sys
from pathlib import Path
support, repo, inc = Path(sys.argv[1]), sys.argv[2], sys.argv[3]
line = next(l for l in (support / 'compile-sloppy.log').read_text().splitlines() if 'gcc-15 -I' in l)
line = re.sub(r'/[^\s]*/work/sloppyos', '/tmp/sloppyos-r1', line)
line = re.sub(r'/[^\s]*/work/build-support', '/tmp/sloppy-build-r1', line)
a = shlex.split(line); a = a[1:a.index('-c')]
a = [x for x in a if x != '-Wimplicit-fallthrough=0']
a = ['-I' + inc] + a
a += ['-I' + str(support / 'build-sim'), '-I' + repo + '/firmware/include', '-I' + repo + '/firmware/kernel/include',
      '-I' + repo + '/firmware/export', '-I' + repo + '/firmware', '-I' + repo + '/firmware/target/hosted/sdl',
      '-I' + repo + '/firmware/target/hosted', '-I' + repo + '/firmware/target/hosted/hiby/r1', '-I' + repo + '/uisimulator/common',
      '-I' + repo + '/apps', '-I' + repo + '/apps/recorder', '-I' + repo + '/apps/gui', '-I' + repo + '/lib/skin_parser', '-I' + repo + '/apps/sloppy',
      '-I' + repo + '/lib/rbcodec/metadata', '-I' + repo + '/lib/rbcodec', '-I' + repo + '/lib/rbcodec/dsp', '-I' + repo + '/lib/rbcodec/codecs',
      '-I' + repo + '/lib/fixedpoint', '-I' + repo + '/lib/tlsf/src', '-I' + repo + '/firmware/asm',
      '-O1', '-w', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-Wno-incompatible-function-pointer-types']
print(shlex.join(a))
PY
)
[ "${SLOPPY_ASAN:-0}" = 1 ] && flags="$flags -fsanitize=address -fno-omit-frame-pointer"
eval "clang $flags \"$test_dir/cover_later_test.c\" \"$repo/apps/recorder/jpeg_load.c\" \"$repo/apps/recorder/resize.c\" \"$repo/apps/recorder/bmp.c\" \"$repo/firmware/common/linked_list.c\" \
    \"$repo/apps/sloppy/sloppy_stream.c\" \"$test_dir/cover_later_stubs.c\" -o \"$work/cover-later-test\"" 2> "$work/build.log" || { grep -E "error|Undefined|duplicate|ld:|\"_" "$work/build.log" | head -40; exit 1; }
"$work/cover-later-test" "$work/cover.jpg" "$work/song.bin"
