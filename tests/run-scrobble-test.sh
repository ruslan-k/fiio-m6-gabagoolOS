#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/m6-scrobble-test.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

if [ "$(uname)" = "Darwin" ]; then
    UNDEF="-Wl,-undefined,dynamic_lookup"
else
    UNDEF="-no-pie -fno-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy"
fi

"${CC:-cc}" -std=gnu99 -D_GNU_SOURCE -O1 -g -w -fsanitize=address,undefined \
    -DSLOPPY_NET_TEST \
    -I"$ROOT/apps/sloppy" -I"$ROOT/apps/sloppy/tests/stubs" \
    "$ROOT/apps/sloppy/tests/scrobble_test.c" \
    $UNDEF -lpthread -lm -ldl -o "$TMP/scrobble_test"

"$TMP/scrobble_test"
