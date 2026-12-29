#!/bin/sh
# build-hosted-bundle.sh — assemble a self-contained, immutable hosted candidate
# bundle for rooted FiiO M6 (Android 7.0 + Magisk) with build-time provenance.
#
# Usage:
#   utils/m6-hosted/build-hosted-bundle.sh \
#     --version v1.5.1-m6-candidate \
#     --player /path/to/rockbox.m6 \
#     --codecs-dir /path/to/lib/rbcodec/codecs \
#     --cc /path/to/arm-buildroot-linux-musleabihf-gcc \
#     [--build-dir /path/to/m6-arm-fresh] \
#     [--ssh-target /path/to/buildroot/output/target] \
#     [--allow-dirty] \
#     [--out dist]
#
# Output:
#   <out>/<version>/
#     rootfs/              Minimal self-contained musl root for /data/local/br
#       m6-gaba-launch
#       lib/{libc.so,ld-musl-armhf.so.1,libgcc_s.so.1,libatomic.so.1.2.0}
#       opt/gabagool/{rockbox.m6,codecs/*.codec}
#       usr/sbin/{m6-wpa-ctrl-scan,m6-seccomp-wrap[,dropbear]}
#       [bin/busybox]
#       etc/{passwd,group,hosts,protocols,services,shells}
#       .gabagoolos-m6 -> data/mnt/sd_0/.gabagoolos-m6
#     gabagool/            Scripts for /data/local/gabagool
#     adb/                 Magisk hooks for /data/adb/{post-fs-data.d,service.d}
#     PROVENANCE.json      Build-time provenance (source SHA, toolchain, hashes)
#     MANIFEST.txt         Human-readable bundle manifest
#     SHA256SUMS           SHA-256 of every shipped regular file
#   <out>/<version>.tar.gz
#
# License boundary: ships clean-room GPLv2+ m6-bt (m6-bt-a2dp); refuses any BlueKitchen BTstack artifact or symbols.
set -eu

VERSION=""; PLAYER=""; CODECS_DIR=""; CC_BIN=""; BUILD_DIR=""; SSH_TARGET=""; OPENSSL_DIR=""
OUT="dist"; ALLOW_DIRTY=0

while [ $# -gt 0 ]; do
    case "$1" in
        --version)     VERSION=${2:-}; shift 2 ;;
        --player)      PLAYER=${2:-}; shift 2 ;;
        --codecs-dir)  CODECS_DIR=${2:-}; shift 2 ;;
        --cc)          CC_BIN=${2:-}; shift 2 ;;
        --build-dir)   BUILD_DIR=${2:-}; shift 2 ;;
        --ssh-target)  SSH_TARGET=${2:-}; shift 2 ;;
        --openssl-dir) OPENSSL_DIR=${2:-}; shift 2 ;;
        --out)         OUT=${2:-}; shift 2 ;;
        --allow-dirty) ALLOW_DIRTY=1; shift ;;
        *) echo "usage: $0 --version VER --player FILE --codecs-dir DIR --cc GCC [--build-dir DIR] [--ssh-target DIR] [--openssl-dir DIR] [--out DIR]" >&2; exit 2 ;;
    esac
done

[ -n "$VERSION" ] || { echo "FAIL: --version required" >&2; exit 2; }
[ -n "$PLAYER" ] && [ -f "$PLAYER" ] || { echo "FAIL: --player must exist" >&2; exit 2; }
[ -n "$CODECS_DIR" ] && [ -d "$CODECS_DIR" ] || { echo "FAIL: --codecs-dir must exist" >&2; exit 2; }
[ -n "$CC_BIN" ] && [ -x "$CC_BIN" ] || { echo "FAIL: --cc must be an executable cross-compiler" >&2; exit 2; }

case "$VERSION" in
    v*-m6-candidate) STATUS="candidate"; GATE="unverified" ;;
    v*-m6)
        [ "${M6_STABLE_GATE:-}" = "verified" ] || {
            echo "FAIL: stable version '$VERSION' requires M6_STABLE_GATE=verified" >&2; exit 1
        }
        STATUS="stable"; GATE="verified" ;;
    *) echo "FAIL: version '$VERSION' must end in -m6 or -m6-candidate" >&2; exit 2 ;;
esac

ROOT=$(git -C "$(dirname "$0")/../.." rev-parse --show-toplevel)
COMMIT=$(git -C "$ROOT" rev-parse HEAD)
DIRTY_COUNT=$(git -C "$ROOT" status --porcelain | wc -l | tr -d ' ')
if [ "$DIRTY_COUNT" != "0" ] && [ "$ALLOW_DIRTY" != "1" ]; then
    echo "FAIL: working tree is dirty ($DIRTY_COUNT files); commit before freezing a bundle" >&2
    exit 1
fi

for f in "$ROOT"/firmware/target/hosted/fiio/fiio_m6/*.c \
         "$ROOT"/firmware/target/hosted/fiio/fiio_m6/*.h \
         "$ROOT"/firmware/common/timefuncs.c \
         "$ROOT"/apps/sloppy/sloppy*.c \
         "$ROOT"/apps/sloppy/sloppy*.inc; do
    [ -e "$f" ] || continue
    if [ "$f" -nt "$PLAYER" ]; then
        echo "FAIL: $(basename "$f") is newer than $PLAYER; rebuild before freezing bundle" >&2
        exit 1
    fi
done

SYSROOT=$("$CC_BIN" -print-sysroot)
[ -d "$SYSROOT/lib" ] || { echo "FAIL: toolchain sysroot/lib missing ($SYSROOT)" >&2; exit 1; }
[ -f "$SYSROOT/lib/libc.so" ] || { echo "FAIL: musl libc.so missing in $SYSROOT/lib" >&2; exit 1; }
CC_VER=$("$CC_BIN" --version | head -n 1)
CC_MACHINE=$("$CC_BIN" -dumpmachine)
BUILD_TS=$(date -u +%Y-%m-%dT%H:%M:%SZ)

STAGE="$OUT/$VERSION"
rm -rf "$STAGE"
mkdir -p \
    "$STAGE/rootfs/bin" \
    "$STAGE/rootfs/dev" \
    "$STAGE/rootfs/etc/dropbear" \
    "$STAGE/rootfs/lib" \
    "$STAGE/rootfs/mnt" \
    "$STAGE/rootfs/opt/gabagool/codecs" \
    "$STAGE/rootfs/proc" \
    "$STAGE/rootfs/root" \
    "$STAGE/rootfs/run" \
    "$STAGE/rootfs/sbin" \
    "$STAGE/rootfs/sys" \
    "$STAGE/rootfs/tmp" \
    "$STAGE/rootfs/usr/bin" \
    "$STAGE/rootfs/usr/data/tmp" \
    "$STAGE/rootfs/usr/data/m6-bt-req" \
    "$STAGE/rootfs/usr/lib" \
    "$STAGE/rootfs/usr/sbin" \
    "$STAGE/rootfs/data/mnt/sd_0" \
    "$STAGE/gabagool" \
    "$STAGE/adb/post-fs-data.d" \
    "$STAGE/adb/service.d"

# 1. Player binary + codecs
cp "$PLAYER" "$STAGE/rootfs/opt/gabagool/rockbox.m6"
chmod 0755 "$STAGE/rootfs/opt/gabagool/rockbox.m6"

CODEC_COUNT=0
for c in "$CODECS_DIR"/*.codec; do
    [ -f "$c" ] || continue
    cp "$c" "$STAGE/rootfs/opt/gabagool/codecs/"
    chmod 0644 "$STAGE/rootfs/opt/gabagool/codecs/$(basename "$c")"
    CODEC_COUNT=$((CODEC_COUNT + 1))
done
[ "$CODEC_COUNT" -ge 10 ] || { echo "FAIL: too few codecs ($CODEC_COUNT) in $CODECS_DIR" >&2; exit 1; }

# 2. Compile hosted launcher and native helpers directly from repo HEAD
"$CC_BIN" -static -O2 -Wall -Wextra \
    -o "$STAGE/rootfs/m6-gaba-launch" \
    "$ROOT/utils/m6-hosted/m6_gaba_launch.c"
"$CC_BIN" -static -O2 -Wall -Wextra \
    -o "$STAGE/rootfs/usr/sbin/m6-wpa-ctrl-scan" \
    "$ROOT/utils/m6-native/m6-wpa-ctrl-scan.c"
"$CC_BIN" -static -O2 -Wall -Wextra \
    -o "$STAGE/rootfs/usr/sbin/m6-seccomp-wrap" \
    "$ROOT/utils/m6-native/m6-seccomp-wrap.c"
"$CC_BIN" -static -O2 -Wall -Wextra \
    -o "$STAGE/rootfs/usr/sbin/m6-wifi-broker" \
    "$ROOT/utils/m6-native/m6-wifi-broker.c"
"$CC_BIN" -static -O2 -Wall -Wextra \
    -o "$STAGE/rootfs/usr/sbin/m6-dhcp-service" \
    "$ROOT/utils/m6-native/m6-dhcp-service.c"
"$CC_BIN" -static -O2 -Wall -Wextra \
    -o "$STAGE/rootfs/usr/sbin/m6-deploy-watch" \
    "$ROOT/utils/m6-native/m6-deploy-watch.c"
cp "$ROOT/utils/m6-native/m6-tailscale.sh" "$STAGE/rootfs/usr/sbin/m6-tailscale"
"$CC_BIN" -O2 -Os -s -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    "$ROOT/utils/m6-bt/m6_sbc.c" \
    "$ROOT/utils/m6-bt/m6_bt_hci.c" \
    "$ROOT/utils/m6-bt/m6_bt_l2cap.c" \
    "$ROOT/utils/m6-bt/m6_bt_a2dp.c" \
    "$ROOT/utils/m6-bt/m6_bt_ctl.c" \
    "$ROOT/utils/m6-bt/m6_bt_bes.c" \
    "$ROOT/utils/m6-bt/m6_bt_brands.c" \
    "$ROOT/utils/m6-bt/m6_bt_batt.c" \
    "$ROOT/utils/m6-bt/m6_bt_ble.c" \
    "$ROOT/utils/m6-bt/m6_bt_main.c" \
    -lm -o "$STAGE/rootfs/usr/data/m6-bt-a2dp"
chmod 0755 \
    "$STAGE/rootfs/m6-gaba-launch" \
    "$STAGE/rootfs/usr/sbin/m6-wpa-ctrl-scan" \
    "$STAGE/rootfs/usr/sbin/m6-seccomp-wrap" \
    "$STAGE/rootfs/usr/sbin/m6-wifi-broker" \
    "$STAGE/rootfs/usr/sbin/m6-dhcp-service" \
    "$STAGE/rootfs/usr/sbin/m6-deploy-watch" \
    "$STAGE/rootfs/usr/sbin/m6-tailscale" \
    "$STAGE/rootfs/usr/data/m6-bt-a2dp"

# 3. Minimal musl runtime libraries from toolchain sysroot
cp -L "$SYSROOT/lib/libc.so" "$STAGE/rootfs/lib/libc.so"
chmod 0755 "$STAGE/rootfs/lib/libc.so"
ln -sf libc.so "$STAGE/rootfs/lib/ld-musl-armhf.so.1"
for extra in libgcc_s.so.1 libatomic.so.1.2.0; do
    if [ -f "$SYSROOT/lib/$extra" ]; then
        cp -L "$SYSROOT/lib/$extra" "$STAGE/rootfs/lib/$extra"
        chmod 0755 "$STAGE/rootfs/lib/$extra"
    fi
done
[ -f "$STAGE/rootfs/lib/libatomic.so.1.2.0" ] && ln -sf libatomic.so.1.2.0 "$STAGE/rootfs/lib/libatomic.so.1"
ln -sf lib "$STAGE/rootfs/lib32"

# Required symlink for GabagoolOS settings/library on SD card
ln -sf data/mnt/sd_0/.gabagoolos-m6 "$STAGE/rootfs/.gabagoolos-m6"

# 4. Minimal /etc files for chroot user/group/network resolution
cat > "$STAGE/rootfs/etc/passwd" <<'EOF'
root:x:0:0:root:/root:/bin/sh
nobody:x:65534:65534:nobody:/nonexistent:/bin/false
EOF
cat > "$STAGE/rootfs/etc/group" <<'EOF'
root:x:0:
media_rw:x:1023:root
inet:x:3003:root
nogroup:x:65534:
EOF
cat > "$STAGE/rootfs/etc/hosts" <<'EOF'
127.0.0.1 localhost
::1 localhost
EOF
cat > "$STAGE/rootfs/etc/shells" <<'EOF'
/bin/sh
EOF
cat > "$STAGE/rootfs/etc/resolv.conf" <<'EOF'
options timeout:1 attempts:1
EOF
chmod 0644 "$STAGE/rootfs/etc/passwd" "$STAGE/rootfs/etc/group" "$STAGE/rootfs/etc/hosts" "$STAGE/rootfs/etc/shells" "$STAGE/rootfs/etc/resolv.conf"

# 5. Optional legally-distributable SSH components (busybox GPLv2 + dropbear MIT)
SSH_INCLUDED="false"
if [ -n "$SSH_TARGET" ]; then
    [ -x "$SSH_TARGET/bin/busybox" ] || { echo "FAIL: --ssh-target missing bin/busybox" >&2; exit 1; }
    [ -x "$SSH_TARGET/usr/sbin/dropbear" ] || { echo "FAIL: --ssh-target missing usr/sbin/dropbear" >&2; exit 1; }
    cp "$SSH_TARGET/bin/busybox" "$STAGE/rootfs/bin/busybox"
    cp "$SSH_TARGET/usr/sbin/dropbear" "$STAGE/rootfs/usr/sbin/dropbear"
    chmod 0755 "$STAGE/rootfs/bin/busybox" "$STAGE/rootfs/usr/sbin/dropbear"
    ln -sf busybox "$STAGE/rootfs/bin/sh"
    ln -sf busybox "$STAGE/rootfs/bin/ash"
    ln -sf ../bin/busybox "$STAGE/rootfs/usr/bin/sha256sum"
    SSH_INCLUDED="true"
fi

# 5b. Optional OpenSSL 3 runtime libraries for verified HTTPS (dlopen'd at runtime; Apache-2.0)
OPENSSL_INCLUDED="false"
if [ -n "$OPENSSL_DIR" ]; then
    [ -f "$OPENSSL_DIR/libcrypto.so.3" ] || { echo "FAIL: --openssl-dir missing libcrypto.so.3" >&2; exit 1; }
    [ -f "$OPENSSL_DIR/libssl.so.3" ] || { echo "FAIL: --openssl-dir missing libssl.so.3" >&2; exit 1; }
    cp -L "$OPENSSL_DIR/libcrypto.so.3" "$STAGE/rootfs/usr/lib/libcrypto.so.3"
    cp -L "$OPENSSL_DIR/libssl.so.3" "$STAGE/rootfs/usr/lib/libssl.so.3"
    chmod 0755 "$STAGE/rootfs/usr/lib/libcrypto.so.3" "$STAGE/rootfs/usr/lib/libssl.so.3"
    ln -sf libcrypto.so.3 "$STAGE/rootfs/usr/lib/libcrypto.so"
    ln -sf libssl.so.3 "$STAGE/rootfs/usr/lib/libssl.so"
    OPENSSL_INCLUDED="true"
fi

# 6. Hosted scripts (/data/local/gabagool) and Magisk boot hooks (/data/adb)
cp "$ROOT/utils/m6-native/hosted-autostart.sh" "$STAGE/gabagool/autostart.sh"
cp "$ROOT/utils/m6-hosted/start-player.sh"     "$STAGE/gabagool/start-player.sh"
cp "$ROOT/utils/m6-native/m6-wifi-broker.sh"   "$STAGE/gabagool/m6-wifi-broker.sh"
cp "$ROOT/utils/m6-hosted/power-profile.sh"    "$STAGE/gabagool/power-profile.sh"
cp "$ROOT/utils/m6-hosted/soak-monitor.sh"     "$STAGE/gabagool/soak-monitor.sh"
cp "$ROOT/utils/m6-native/start-sshd.sh"       "$STAGE/gabagool/start-sshd.sh"
chmod 0755 "$STAGE/gabagool/"*.sh

cp "$ROOT/utils/m6-hosted/hooks/50-m6-wpa-reply.sh"  "$STAGE/adb/post-fs-data.d/50-m6-wpa-reply.sh"
cp "$ROOT/utils/m6-hosted/hooks/90-gabagool-boot.sh" "$STAGE/adb/post-fs-data.d/90-gabagool-boot.sh"
cp "$ROOT/utils/m6-hosted/hooks/90-gabagool.sh"      "$STAGE/adb/service.d/90-gabagool.sh"
cp "$ROOT/utils/m6-hosted/hooks/40-m6-sshd.sh"       "$STAGE/adb/service.d/40-m6-sshd.sh"
chmod 0755 "$STAGE/adb/post-fs-data.d/"*.sh "$STAGE/adb/service.d/"*.sh

# 7. Hard license audit: BTstack binary must NEVER enter public bundles (by name OR symbols)
if find "$STAGE" -iname '*btstack*' -o -iname '*bluekitchen*' | grep -q .; then
    echo "FAIL: prohibited BTstack artifact filename detected in bundle" >&2
    exit 1
fi
for bf in $(find "$STAGE/rootfs" -type f); do
    if grep -a -i -q -E 'bluekitchen|btstack_run_loop' "$bf" 2>/dev/null; then
        echo "FAIL: prohibited BTstack symbols/strings detected in $bf" >&2
        exit 1
    fi
done

# 8. Compute exact hashes and unpacked size
sha_of() { sha256sum "$1" | cut -d' ' -f1; }
PLAYER_SHA=$(sha_of "$STAGE/rootfs/opt/gabagool/rockbox.m6")
LAUNCHER_SHA=$(sha_of "$STAGE/rootfs/m6-gaba-launch")
WPA_SCAN_SHA=$(sha_of "$STAGE/rootfs/usr/sbin/m6-wpa-ctrl-scan")
SECCOMP_SHA=$(sha_of "$STAGE/rootfs/usr/sbin/m6-seccomp-wrap")
WIFI_BROKER_BIN_SHA=$(sha_of "$STAGE/rootfs/usr/sbin/m6-wifi-broker")
DHCP_SVC_SHA=$(sha_of "$STAGE/rootfs/usr/sbin/m6-dhcp-service")
DEPLOY_WATCH_SHA=$(sha_of "$STAGE/rootfs/usr/sbin/m6-deploy-watch")
TAILSCALE_SHA=$(sha_of "$STAGE/rootfs/usr/sbin/m6-tailscale")
BT_A2DP_SHA=$(sha_of "$STAGE/rootfs/usr/data/m6-bt-a2dp")
LIBC_SHA=$(sha_of "$STAGE/rootfs/lib/libc.so")
AUTOSTART_SHA=$(sha_of "$STAGE/gabagool/autostart.sh")
START_PLAYER_SHA=$(sha_of "$STAGE/gabagool/start-player.sh")
BROKER_SHA=$(sha_of "$STAGE/gabagool/m6-wifi-broker.sh")
HOOK_GABA_SHA=$(sha_of "$STAGE/adb/service.d/90-gabagool.sh")
HOOK_GABA_BOOT_SHA=$(sha_of "$STAGE/adb/post-fs-data.d/90-gabagool-boot.sh")
HOOK_WPA_SHA=$(sha_of "$STAGE/adb/post-fs-data.d/50-m6-wpa-reply.sh")
HOOK_SSHD_SHA=$(sha_of "$STAGE/adb/service.d/40-m6-sshd.sh")
UNPACKED_KIB=$(du -sk "$STAGE/rootfs" "$STAGE/gabagool" "$STAGE/adb" | awk '{s+=$1} END {print s}')

BUILD_MODEL="fiiom6linux"; BUILD_TARGET="-DFIIO_M6_LINUX"; BUILD_MEM="32"
if [ -n "$BUILD_DIR" ] && [ -f "$BUILD_DIR/Makefile" ]; then
    BUILD_MODEL=$(sed -n 's/^export MODELNAME=//p' "$BUILD_DIR/Makefile" | head -n 1)
    BUILD_TARGET=$(sed -n 's/^export TARGET=//p' "$BUILD_DIR/Makefile" | head -n 1)
    BUILD_MEM=$(sed -n 's/^export MEMORYSIZE=//p' "$BUILD_DIR/Makefile" | head -n 1)
fi

cat > "$STAGE/PROVENANCE.json" <<EOF
{
  "schema": "m6-hosted-bundle-v1",
  "version": "$VERSION",
  "release_status": "$STATUS",
  "stable_gate": "$GATE",
  "build_timestamp_utc": "$BUILD_TS",
  "source_commit": "$COMMIT",
  "git_dirty": $([ "$DIRTY_COUNT" = "0" ] && echo "false" || echo "true"),
  "upstream_base": "SmallGaps/gabagoolOS v1.6.6 (GabagoolOS-1.6.6-source.tar.gz)",
  "device": {
    "model": "FiiO M6",
    "board": "smdk7270",
    "firmware_tested": "1.0.4"
  },
  "toolchain": {
    "cc_version": "$CC_VER",
    "target_triple": "$CC_MACHINE"
  },
  "build_config": {
    "modelname": "$BUILD_MODEL",
    "target": "$BUILD_TARGET",
    "memorysize_mb": "$BUILD_MEM"
  },
  "unpacked_kib": $UNPACKED_KIB,
  "codecs_count": $CODEC_COUNT,
  "ssh_included": $SSH_INCLUDED,
  "openssl_included": $OPENSSL_INCLUDED,
  "bluetooth_backend": "m6-bt-gplv2",
  "artifacts_sha256": {
    "rootfs/opt/gabagool/rockbox.m6": "$PLAYER_SHA",
    "rootfs/m6-gaba-launch": "$LAUNCHER_SHA",
    "rootfs/usr/sbin/m6-wpa-ctrl-scan": "$WPA_SCAN_SHA",
    "rootfs/usr/sbin/m6-seccomp-wrap": "$SECCOMP_SHA",
    "rootfs/usr/sbin/m6-wifi-broker": "$WIFI_BROKER_BIN_SHA",
    "rootfs/usr/sbin/m6-dhcp-service": "$DHCP_SVC_SHA",
    "rootfs/usr/sbin/m6-deploy-watch": "$DEPLOY_WATCH_SHA",
    "rootfs/usr/sbin/m6-tailscale": "$TAILSCALE_SHA",
    "rootfs/usr/data/m6-bt-a2dp": "$BT_A2DP_SHA",
    "rootfs/lib/libc.so": "$LIBC_SHA",
    "gabagool/autostart.sh": "$AUTOSTART_SHA",
    "gabagool/start-player.sh": "$START_PLAYER_SHA",
    "gabagool/m6-wifi-broker.sh": "$BROKER_SHA",
    "adb/service.d/90-gabagool.sh": "$HOOK_GABA_SHA",
    "adb/post-fs-data.d/90-gabagool-boot.sh": "$HOOK_GABA_BOOT_SHA",
    "adb/post-fs-data.d/50-m6-wpa-reply.sh": "$HOOK_WPA_SHA",
    "adb/service.d/40-m6-sshd.sh": "$HOOK_SSHD_SHA"
  }
}
EOF

cat > "$STAGE/MANIFEST.txt" <<EOF
version: $VERSION
bundle_format: m6-hosted-bundle-v1
release_status: $STATUS
stable_gate: $GATE
build_timestamp_utc: $BUILD_TS
source_commit: $COMMIT
git_dirty: $([ "$DIRTY_COUNT" = "0" ] && echo "false" || echo "true")
upstream_base: SmallGaps/gabagoolOS v1.6.6 (GabagoolOS-1.6.6-source.tar.gz)
device: FiiO M6 (smdk7270, rooted stock Android 7.0 + Magisk)
toolchain: $CC_VER ($CC_MACHINE)
build_config: MODELNAME=$BUILD_MODEL TARGET=$BUILD_TARGET MEMORYSIZE=$BUILD_MEM
unpacked_kib: $UNPACKED_KIB
codecs_count: $CODEC_COUNT
ssh_included: $SSH_INCLUDED
openssl_included: $OPENSSL_INCLUDED
bluetooth_backend: m6-bt (clean-room GPLv2+ A2DP Source stack, bundled)

player_sha256: $PLAYER_SHA
launcher_sha256: $LAUNCHER_SHA
wpa_ctrl_scan_sha256: $WPA_SCAN_SHA
seccomp_wrap_sha256: $SECCOMP_SHA
wifi_broker_bin_sha256: $WIFI_BROKER_BIN_SHA
dhcp_service_sha256: $DHCP_SVC_SHA
deploy_watch_sha256: $DEPLOY_WATCH_SHA
tailscale_mgr_sha256: $TAILSCALE_SHA
bt_a2dp_sha256: $BT_A2DP_SHA
musl_libc_sha256: $LIBC_SHA
autostart_sha256: $AUTOSTART_SHA
start_player_sha256: $START_PLAYER_SHA
wifi_broker_sha256: $BROKER_SHA
hook_gabagool_sha256: $HOOK_GABA_SHA
hook_gabagool_boot_sha256: $HOOK_GABA_BOOT_SHA
hook_wpa_reply_sha256: $HOOK_WPA_SHA
hook_sshd_sha256: $HOOK_SSHD_SHA
EOF

# Generate SHA256SUMS for every regular file in the bundle (deterministic sorted order)
(
    cd "$STAGE"
    find rootfs gabagool adb PROVENANCE.json MANIFEST.txt -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS
)

tar -C "$OUT" -czf "$OUT/$VERSION.tar.gz" "$VERSION"
echo "BUNDLE_OK version=$VERSION commit=$COMMIT player=$PLAYER_SHA unpacked_kib=$UNPACKED_KIB archive=$OUT/$VERSION.tar.gz"
