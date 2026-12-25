#!/bin/bash
# net_link_test: what goes out with a sign-in, and to whom. No arguments; about 10 s.
# CC, CFLAGS and RUN (what runs the program) may be set, BOX too (see net_real.h).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; A="$HERE/.."
D="$(mktemp -d)"; trap 'kill $SP 2>/dev/null || true; wait $SP 2>/dev/null || true; rm -rf "$D"' EXIT
mkdir "$D/inc"; : > "$D/inc/config.h"
sed 's#"/data/mnt/sd_0"#getenv("CARD")#' "$A/sloppy_net.c" > "$D/net.c"
awk '/^static char \*sj_tmp_read/{p=1} /^struct sj_pic /{print} /^static bool sj_pic_sink/{p=1} /^static void sj_folder_cover/{p=1} p{print} /^}/{p=0}' "$A/sloppy_subjob.inc" > "$D/cover.inc"
case "$(uname)" in Darwin) U="-Wl,-undefined,dynamic_lookup" ;; *) U="-no-pie -fno-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy" ;; esac
${CC:-cc} -std=gnu99 -g -O1 -w ${CFLAGS:--fsanitize=address,undefined} ${INC:--I"$D/inc"} -I"$A" -DNETFILE="\"$D/net.c\"" -DCOVERFILE="\"$D/cover.inc\"" \
    "$HERE/net_link_test.c" -o "$D/t" $U -lpthread -lm -ldl
mkdir -p "$D/card/.rockbox/certs" "$D/card/.rockbox/gabagool"
python3 "$HERE/net_link_server.py" "$D/s" 300 & SP=$!
for i in $(seq 600); do [ -f "$D/s/ready" ] && break; sleep .1; done
cp "$D/s/ca.pem" "$D/card/.rockbox/certs/ca.pem"
export DATA="$D/s" CARD="$D/card"
$RUN "$D/t" "$(cat "$D/s/ready")"
echo "the clock set:"
: > "$D/s/requests.log"; rm -f "$D/card/.rockbox/gabagool/tls-pins"
$RUN "$D/t" "$(cat "$D/s/ready")" clock
