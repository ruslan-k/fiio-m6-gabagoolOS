#!/bin/sh
# A song's download against a bad server (song_server.py), on this Mac: one process a case, side by side.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
w=$(mktemp -d "${TMPDIR:-/tmp}/net-song.XXXXXX")
srv=
trap '[ -z "$srv" ] || kill "$srv" 2>/dev/null || :; rm -rf "$w"' EXIT
mkdir "$w/inc"
: > "$w/inc/config.h"
SAN=
[ -z "${SLOPPY_ASAN:-}" ] || SAN="-fsanitize=address,undefined -fno-omit-frame-pointer"
${CC:-cc} -std=gnu11 -g -O1 -Wall -Wno-deprecated-declarations $SAN -DSLOPPY_NET_TEST -I"$w/inc" -I"$here/.." -Wl,-undefined,dynamic_lookup \
  "$here/net_song_test.c" "$here/../sloppy_stream.c" -o "$w/t"
python3 -c 'import random,sys; random.seed(5); sys.stdout.buffer.write(bytes(random.getrandbits(8) for _ in range(400000)))' > "$w/song"
mkfifo "$w/say"
python3 "$here/song_server.py" "$w/song" "$w/port" < "$w/say" & srv=$!
exec 7> "$w/say"
n=$("$w/t" "$w/song" "$w/port" "$w")
i=0
pids=
while [ "$i" -lt "$n" ]; do
  "$w/t" "$w/song" "$w/port" "$w" "$i" > "$w/out.$i" 2>&1 & pids="$pids $!"
  i=$((i + 1))
done
"$w/t" "$w/song" "$w/port" "$w" -2 > "$w/out.stop" 2>&1 & pids="$pids $!"
bad=0
for p in $pids; do wait "$p" || bad=1; done
i=0
while [ "$i" -lt "$n" ]; do cat "$w/out.$i"; i=$((i + 1)); done
cat "$w/out.stop"
exec 7>&-
[ "$bad" = 0 ] && echo "net song test: ok" || { echo "net song test: FAILED"; exit 1; }
