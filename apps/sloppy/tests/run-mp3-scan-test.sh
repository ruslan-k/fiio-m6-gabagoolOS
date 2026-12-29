#!/bin/sh
# The search for an MP3's first frame (mp3_scan_test.c). ASAN=1: under AddressSanitizer.
#   run-mp3-scan-test.sh [an older mp3data.c to compare with]
set -eu
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$test_dir/../../.." && pwd)
build=${SLOPPY_BUILD_SIM:-$repo/../build-support/build-sim}
work=$(mktemp -d "${TMPDIR:-/tmp}/sloppy-mp3scan.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
san=""
[ "${ASAN:-0}" = 1 ] && san="-fsanitize=address,undefined -g"
flags="-std=gnu99 -O1 -w $san -I$build -I$repo/firmware/include -I$repo/firmware/export -I$repo/firmware/kernel/include
 -I$repo/firmware/target/hosted/sdl -I$repo/firmware/target/hosted -I$repo/firmware -I$repo/apps -I$repo/lib/rbcodec
 -I$repo/lib/rbcodec/metadata -I$repo/uisimulator/common -DROCKBOX -DMEMORYSIZE=16 -DHIBY_R1 -DTARGET_ID=124 -DAPPLICATION -D__PCTOOL__"
# the reader with its reads and seeks counted
one() {
    { printf '#include <sys/types.h>\n#include <unistd.h>\n#include "config.h"\n#include "platform.h"\n#include "mp3data.h"\n#include "metadata.h"\n#include "metadata/metadata_parsers.h"\n'
      printf '#undef read\n#undef lseek\nssize_t scan_read(int, void *, size_t); off_t scan_lseek(int, off_t, int);\n#define read scan_read\n#define lseek scan_lseek\n#define filesize scan_filesize\n#define sl_meta_filesize scan_filesize\nstatic off_t scan_filesize(int fd) { off_t a = lseek(fd, 0, SEEK_CUR), e = lseek(fd, 0, SEEK_END); lseek(fd, a, SEEK_SET); return e; }\nstatic int scan_v1(int fd) { (void)fd; return 0; }\n#define getid3v1len scan_v1\n'
      [ -z "$2" ] || printf '#define get_mp3file_info %sget_mp3file_info\n#define find_next_frame %sfind_next_frame\n#define bytes2int %sbytes2int\n' "$2" "$2" "$2"
      cat "$1"; } > "$work/$2reader.c"
    cc $flags -c "$work/$2reader.c" -o "$work/$2reader.o"
}
one "$repo/lib/rbcodec/metadata/mp3data.c" ""
[ $# = 0 ] || one "$1" old_
cc $flags -c "$test_dir/mp3_scan_test.c" -o "$work/test.o"
cc $san -Wl,-U,_old_get_mp3file_info -o "$work/mp3-scan-test" "$work"/*.o
TMPDIR="$work" "$work/mp3-scan-test"
