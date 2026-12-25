#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
bin=$(mktemp /tmp/noise-test.XXXXXX)
trap 'rm -f "$bin"' EXIT
cc -O2 -Wall -Wextra -Werror apps/sloppy/tests/noise_test.c -lm -o "$bin"
"$bin"
