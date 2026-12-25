#!/bin/bash
# net_caller_test: callers of the player's own server that leave early. No arguments; seconds.
# CC, CFLAGS and RUN may be set as for run-net-link-test.sh.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; A="$HERE/.."
D="$(mktemp -d)"; trap 'rm -rf "$D"' EXIT
mkdir "$D/inc"; : > "$D/inc/config.h"
sed 's#"/data/mnt/sd_0"#getenv("CARD")#' "$A/sloppy_net.c" > "$D/net.c"
case "$(uname)" in Darwin) U="-Wl,-undefined,dynamic_lookup" ;; *) U="-no-pie -fno-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy" ;; esac
${CC:-cc} -std=gnu99 -g -O1 -w ${CFLAGS:--fsanitize=address,undefined} ${INC:--I"$D/inc"} -I"$A" -DNETFILE="\"$D/net.c\"" \
    "$HERE/net_caller_test.c" -o "$D/t" $U -lpthread -lm -ldl
CARD="$D" $RUN "$D/t"
