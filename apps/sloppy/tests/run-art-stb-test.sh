#!/bin/sh
# Progressive JPEG covers (art_stb_test.c): stb_image's full decode with memory to spare, and
# with an R1's free memory too little for it, from the DC scans (sloppy_jpeg_dc.h). Makes the
# covers with the Mac's own image library (ImageIO writes progressive JPEGs), builds the test
# with the harness's include flags and runs it. Also sloppy_jpeg_dc.h's own test. ASAN=1:
# under AddressSanitizer.
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
support=${SLOPPY_SUPPORT:-$repo/../build-support}
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-stb.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
cat > "$work/mkprog.swift" <<'SW'
import Foundation
import ImageIO
import UniformTypeIdentifiers
let a = CommandLine.arguments   // in out size progressive(0/1) quality
let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: a[1]) as CFURL, nil)!
let o: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: Int(a[3])!]
let img = CGImageSourceCreateThumbnailAtIndex(src, 0, o as CFDictionary)!
let d = CGImageDestinationCreateWithURL(URL(fileURLWithPath: a[2]) as CFURL, UTType.jpeg.identifier as CFString, 1, nil)!
let p: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: Double(a[5])!, kCGImagePropertyJFIFDictionary: [kCGImagePropertyJFIFIsProgressive: a[4] == "1"]]
CGImageDestinationAddImage(d, img, p as CFDictionary)
exit(CGImageDestinationFinalize(d) ? 0 : 1)
SW
xcrun swiftc -O "$work/mkprog.swift" -o "$work/mkprog" 2>/dev/null
pic="$test_dir/../wallpapers/pillars.png"
"$work/mkprog" "$pic" "$work/prog1500.jpg" 1500 1 0.85
"$work/mkprog" "$pic" "$work/prog3000.jpg" 3000 1 0.9
"$work/mkprog" "$pic" "$work/prog600.jpg" 600 1 0.8
"$work/mkprog" "$pic" "$work/base1500.jpg" 1500 0 0.85
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
cc -O1 $san -I"$test_dir/.." "$test_dir/jpeg_dc_test.c" -o "$work/jdc" 2>/dev/null
"$work/jdc" "$work/prog1500.jpg" "$work/prog3000.jpg" "$work/prog600.jpg" "$work/base1500.jpg"
flags=$(python3 - "$support" "$repo" <<'PY'
import re, shlex, sys
from pathlib import Path
support, repo = Path(sys.argv[1]), sys.argv[2]
line = next(l for l in (support / 'compile-sloppy.log').read_text().splitlines() if 'gcc-15 -I' in l)
line = re.sub(r'/[^\s]*/work/sloppyos', '/tmp/sloppyos-r1', line)
line = re.sub(r'/[^\s]*/work/build-support', '/tmp/sloppy-build-r1', line)
a = shlex.split(line); a = a[1:a.index('-c')]
a = [x for x in a if x != '-Wimplicit-fallthrough=0']
a += ['-I' + str(support / 'build-sim'), '-I' + repo + '/firmware/include', '-I' + repo + '/firmware/kernel/include',
      '-I' + repo + '/firmware/export', '-I' + repo + '/firmware', '-I' + repo + '/firmware/target/hosted/sdl',
      '-I' + repo + '/firmware/target/hosted', '-I' + repo + '/firmware/target/hosted/hiby/r1', '-I' + repo + '/uisimulator/common',
      '-I' + repo + '/apps', '-I' + repo + '/apps/recorder', '-I' + repo + '/apps/gui', '-I' + repo + '/lib/skin_parser', '-I' + repo + '/apps/sloppy',
      '-I' + repo + '/lib/rbcodec/metadata', '-I' + repo + '/lib/rbcodec', '-I' + repo + '/lib/rbcodec/dsp', '-I' + repo + '/lib/lvgl',
      '-I' + str(support / 'build-sim/lib/lvgl'), '-O1', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-Wno-incompatible-function-pointer-types']
print(shlex.join(a))
PY
)
eval "clang $flags $san \"$test_dir/art_stb_test.c\" -o \"$work/art-stb-test\"" 2> "$work/build.log" || { grep -E "error|Undefined|\"_" "$work/build.log" | head -20; exit 1; }
# memory to spare: the full decode below an eighth's thumbnail, the DC scans for the big ones
"$work/art-stb-test" "$work/prog600.jpg" 2> "$work/log1"; grep -q "from its DC scans" "$work/log1" && { echo "FAIL: a 600 px cover made from its DC scans"; exit 1; } || true
"$work/art-stb-test" "$work/prog3000.jpg" 2> "$work/log2"
# an R1 with 14 MB free: the full decode would need 11 MB more than that leaves; the DC scans do it
ART_MEM_KB=14000 "$work/art-stb-test" "$work/prog1500.jpg" 2> "$work/log3"
grep -q "made at an eighth" "$work/log3" || { echo "FAIL: no line saying the cover was made at an eighth"; cat "$work/log3"; exit 1; }
ART_MEM_KB=14000 "$work/art-stb-test" "$work/prog3000.jpg" 2> "$work/log4"
# and a baseline cover is not this one's (Rockbox's decoders are stubbed out here: skipped is right)
[ "$(ART_MEM_KB=14000 STB_SURVEY=1 "$work/art-stb-test" "$work/base1500.jpg" 2>/dev/null)" = skipped ] || { echo "FAIL: a baseline cover too big for the memory was made"; exit 1; }
echo "PASS: progressive covers: the full decode with memory to spare, the DC scans for big ones and when an R1's memory is short; baseline ones left alone"
