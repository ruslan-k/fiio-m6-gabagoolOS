#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
SRC=apps/sloppy/tests/lock_auth_test.c
BIN=$(mktemp "${TMPDIR:-/tmp}/lock-auth-test.XXXXXX")
trap 'rm -f "$BIN"' EXIT
SAN=$(bash apps/sloppy/tests/sanflags.sh 2>/dev/null || true)
# shellcheck disable=SC2086
cc -O2 -Wall -Wextra -Werror -std=c11 $SAN "$SRC" -o "$BIN"
"$BIN"
