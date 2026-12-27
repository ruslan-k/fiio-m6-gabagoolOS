#!/bin/sh
# Build the M6 BTstack A2DP-source probe from a clean BTstack checkout.
# Usage: BTSTACK_DIR=~/m6-build/btstack ./build.sh <peer-bd-addr>
set -eu

BTSTACK_DIR=${BTSTACK_DIR:-$HOME/m6-build/btstack}
PEER=${1:-}
PREFIX=${PREFIX:-/var/home/ruslan/m6-build/output/host/bin/arm-buildroot-linux-musleabihf-}
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

[ -n "$PEER" ] || { echo "usage: $0 <peer-bd-addr>" >&2; exit 2; }
[ -d "$BTSTACK_DIR/src/classic" ] || { echo "not a BTstack checkout: $BTSTACK_DIR" >&2; exit 2; }

echo "BTstack: $BTSTACK_DIR"
echo "HEAD:    $(git -C "$BTSTACK_DIR" rev-parse --short HEAD 2>/dev/null || echo unknown)"
echo "peer:    $PEER"

# Reset files touched by patches/copies so repeated builds stay idempotent.
git -C "$BTSTACK_DIR" checkout -- \
    example/Makefile.inc port/posix-h4/Makefile port/posix-h4/btstack_config.h \
    src/btstack_audio_generator.c platform/posix/btstack_stdin_posix.c 2>/dev/null || true
for p in "$HERE/patches/0001-classic-only.patch" "$HERE/patches/0002-stdin-eof-no-spin.patch"; do
    if git -C "$BTSTACK_DIR" apply --reverse --check "$p" >/dev/null 2>&1; then
        echo "patch:   $(basename "$p") already applied"
    else
        git -C "$BTSTACK_DIR" apply "$p"
    fi
done
cp "$HERE/platform/posix/btstack_uart_scsc.c" "$BTSTACK_DIR/platform/posix/"
cp "$HERE/port/posix-h4/main-scsc.c" "$BTSTACK_DIR/port/posix-h4/"
cp "$HERE/port/posix-h4/btstack_config.h" "$BTSTACK_DIR/port/posix-h4/"
cp "$HERE/example/a2dp_source_demo.c" "$BTSTACK_DIR/example/"
sed -i "s/^#define REMOTE_ADDR_STRING .*/#define REMOTE_ADDR_STRING \"$PEER\"/" \
    "$BTSTACK_DIR/example/a2dp_source_demo.c"

make -C "$BTSTACK_DIR/port/posix-h4" clean
make -C "$BTSTACK_DIR/port/posix-h4" -j4 \
    CC="${PREFIX}gcc -O2 -mcpu=cortex-a53 -mfpu=neon-fp-armv8 -mfloat-abi=hard" \
    AR="${PREFIX}ar" a2dp_source_demo

echo "built: $BTSTACK_DIR/port/posix-h4/a2dp_source_demo"
file "$BTSTACK_DIR/port/posix-h4/a2dp_source_demo"
