#!/bin/sh
# m6-hosted-install.sh — reproducible hosted installer, updater, rollback,
# recovery, and uninstaller for rooted stock FiiO M6 (Android 7.0 + Magisk).
#
# Never touches kernel, bootloader, DTB, recovery, p28, /system, /cache, or SD music.
# Dry-run by default; pass --apply to mutate the device.
#
# Usage:
#   utils/m6-hosted/m6-hosted-install.sh \
#     --serial <adb-serial> \
#     --mode <install|update|rollback|recover|uninstall|status> \
#     [--bundle <dir-or-tar.gz>] \
#     [--with-ssh] \
#     [--purge-rootfs] \
#     [--no-start] \
#     [--expected-fw <1.0.4>] \
#     [--allow-any-fw] \
#     [--allow-dirty-bundle] \
#     [--apply]
set -eu

ADB="${ADB:-adb}"
SERIAL=""
MODE=""
BUNDLE=""
WITH_SSH=0
PURGE_ROOTFS=0
NO_START=0
EXPECTED_FW="1.0.4"
ALLOW_ANY_FW=0
ALLOW_DIRTY_BUNDLE=0
APPLY=0
MIN_BATT=25
HEADROOM_KIB=16384

BASE_DIR="/data/local/gabagool"
BR_DIR="/data/local/br"
STAGE_TAR="/data/local/tmp/m6-hosted-stage.tar"
REMOTE_OP="/data/local/tmp/m6-hosted-op.sh"
TX_FILE="$BASE_DIR/.install-tx"
LOCK_DIR="$BASE_DIR/.install.lock"
LOCK_HELD=0

die() { echo "INSTALL_FAIL: $*" >&2; exit 1; }
info() { echo "INSTALL: $*"; }
warn() { echo "INSTALL_WARN: $*" >&2; }

usage() {
    sed -n '2,22p' "$0" >&2
    exit 2
}

while [ $# -gt 0 ]; do
    case "$1" in
        --serial)             SERIAL=${2:-}; shift 2 ;;
        --mode)               MODE=${2:-}; shift 2 ;;
        --bundle)             BUNDLE=${2:-}; shift 2 ;;
        --with-ssh)           WITH_SSH=1; shift ;;
        --purge-rootfs)       PURGE_ROOTFS=1; shift ;;
        --no-start)           NO_START=1; shift ;;
        --expected-fw)        EXPECTED_FW=${2:-}; shift 2 ;;
        --allow-any-fw)       ALLOW_ANY_FW=1; shift ;;
        --allow-dirty-bundle) ALLOW_DIRTY_BUNDLE=1; shift ;;
        --apply)              APPLY=1; shift ;;
        -h|--help)            usage ;;
        *) echo "unknown option: $1" >&2; usage ;;
    esac
done

[ -n "$SERIAL" ] || die "--serial is required (refusing to guess an ADB device)"
case "$MODE" in
    install|update|rollback|recover|uninstall|status) ;;
    *) die "--mode must be one of: install, update, rollback, recover, uninstall, status" ;;
esac
case "$MODE" in
    install|update)
        [ -n "$BUNDLE" ] || die "--bundle <dir-or-tar.gz> is required for --mode $MODE"
        [ -e "$BUNDLE" ] || die "bundle path does not exist: $BUNDLE"
        ;;
esac

WORK_TMP=$(mktemp -d "${TMPDIR:-/tmp}/m6-hosted-install.XXXXXX")

adb_cmd() {
    "$ADB" -s "$SERIAL" "$@"
}

# Single-line root command with NO embedded single quotes.
# Captures ADB exit status BEFORE stripping CR so remote failures are never hidden.
adb_su() {
    rc=0
    raw=$(adb_cmd shell "su -c '$1'") || rc=$?
    if [ -n "$raw" ]; then
        printf '%s\n' "$raw" | tr -d '\r'
    fi
    return "$rc"
}

# Multi-line root script execution via temp file push (avoids Android su -c quoting bugs
# and preserves exact remote exit code).
adb_su_script() {
    op_local="$WORK_TMP/op.sh"
    cat > "$op_local"
    adb_cmd push "$op_local" "$REMOTE_OP" >/dev/null || return 1
    rc=0
    raw=$(adb_cmd shell "su -c 'sh $REMOTE_OP'") || rc=$?
    adb_cmd shell "rm -f $REMOTE_OP" >/dev/null 2>&1 || true
    if [ -n "$raw" ]; then
        printf '%s\n' "$raw" | tr -d '\r'
    fi
    return "$rc"
}

release_device_lock() {
    if [ "$LOCK_HELD" = "1" ]; then
        adb_su "rm -rf $LOCK_DIR" >/dev/null 2>&1 || true
        LOCK_HELD=0
    fi
}

cleanup_all() {
    release_device_lock
    rm -rf "$WORK_TMP" 2>/dev/null || true
}
trap cleanup_all EXIT HUP INT TERM

acquire_device_lock() {
    adb_su "mkdir -p $BASE_DIR && mkdir $LOCK_DIR" >/dev/null 2>&1 || \
        die "device installer lock held ($LOCK_DIR); wait for other installer or run --mode recover --apply"
    LOCK_HELD=1
}

sha256_host() { sha256sum "$1" | cut -d' ' -f1; }
sha1_host()   { sha1sum "$1" | cut -d' ' -f1; }

valid_tx_id() {
    printf '%s' "$1" | grep -Eq '^tx-[0-9]{8}T[0-9]{6}Z$'
}

check_device_identity() {
    state=$(adb_cmd get-state 2>/dev/null | tr -d '\r' || true)
    [ "$state" = "device" ] || die "device '$SERIAL' not ready (get-state='${state:-none}')"

    model=$(adb_cmd shell getprop ro.product.model 2>/dev/null | tr -d '\r')
    board=$(adb_cmd shell getprop ro.product.device 2>/dev/null | tr -d '\r')
    fw=$(adb_cmd shell getprop ro.build.display.id 2>/dev/null | tr -d '\r')
    [ "$model" = "FiiO M6" ] || die "unexpected ro.product.model='$model' (expected 'FiiO M6')"
    [ "$board" = "smdk7270" ] || die "unexpected ro.product.device='$board' (expected 'smdk7270')"
    if [ "$ALLOW_ANY_FW" != "1" ] && [ "$fw" != "$EXPECTED_FW" ]; then
        die "unexpected firmware ro.build.display.id='$fw' (expected '$EXPECTED_FW'; pass --allow-any-fw to override)"
    fi

    uid=$(adb_su "id -u" 2>/dev/null || true)
    [ "$uid" = "0" ] || die "root via su unavailable on $SERIAL (id -u='${uid:-none}')"

    info "device=$SERIAL model='$model' board=$board fw=$fw root=ok"
}

check_battery_safe() {
    batt_out=$(adb_su "dumpsys battery 2>/dev/null || true")
    lvl=$(printf '%s\n' "$batt_out" | awk -F: '/level:/ {gsub(/[^0-9]/,"",$2); print $2; exit}')
    ac=$(printf '%s\n' "$batt_out" | awk -F: '/AC powered:|USB powered:/ {if ($2 ~ /true/) print "yes"}' | head -n 1)
    if [ -z "$lvl" ]; then
        lvl=$(adb_su "cat /sys/class/power_supply/battery/capacity 2>/dev/null || true" | tr -cd '0-9')
    fi
    if [ -z "$ac" ]; then
        st=$(adb_su "cat /sys/class/power_supply/battery/status 2>/dev/null || true")
        case "$st" in Charging|Full) ac=yes ;; esac
    fi
    [ -n "$lvl" ] || die "cannot determine battery level"
    if [ "$lvl" -lt "$MIN_BATT" ] && [ "$ac" != "yes" ]; then
        die "battery too low (${lvl}% < ${MIN_BATT}% and not charging)"
    fi
    info "battery=${lvl}% charging=${ac:-no}"
}

df_avail_kib() {
    fs="$1"
    out=$(adb_su "df -k $fs 2>/dev/null | tail -n 1")
    avail=$(printf '%s\n' "$out" | awk '{
        if (NF >= 4 && $4 ~ /^[0-9]+$/) { print $4; exit }
        if (NF >= 3 && $3 ~ /^[0-9]+$/) { print $3; exit }
    }')
    [ -n "$avail" ] || die "could not parse free space from df -k $fs: $out"
    printf '%s\n' "$avail"
}

check_device_hash_tool() {
    # Test actual execution (not -x), because a chroot musl busybox fails ENOENT outside chroot.
    if adb_su "sha256sum /dev/null >/dev/null 2>&1" >/dev/null 2>&1; then
        DEV_HASH_ALG="sha256"
        DEV_HASH_CMD="sha256sum"
    elif adb_su "sha1sum /dev/null >/dev/null 2>&1" >/dev/null 2>&1; then
        DEV_HASH_ALG="sha1"
        DEV_HASH_CMD="sha1sum"
    else
        die "device has neither working sha256sum nor sha1sum"
    fi
    info "device hash tool: $DEV_HASH_ALG"
}

device_hash_of() {
    path="$1"
    if [ "$DEV_HASH_ALG" = "sha256" ]; then
        adb_su "sha256sum $path" | awk '{print $1}'
    else
        adb_su "sha1sum $path" | awk '{print $1}'
    fi
}

host_hash_for_device_alg() {
    if [ "$DEV_HASH_ALG" = "sha256" ]; then
        sha256_host "$1"
    else
        sha1_host "$1"
    fi
}

prepare_and_verify_bundle() {
    if [ -d "$BUNDLE" ]; then
        BUNDLE_DIR="$BUNDLE"
    elif [ -f "$BUNDLE" ]; then
        mkdir -p "$WORK_TMP/ext"
        tar -xzf "$BUNDLE" -C "$WORK_TMP/ext" || die "failed to extract bundle archive: $BUNDLE"
        top=$(find "$WORK_TMP/ext" -mindepth 1 -maxdepth 1 -type d | head -n 1)
        [ -n "$top" ] || die "bundle archive has no top-level directory"
        BUNDLE_DIR="$top"
    else
        die "unsupported bundle path: $BUNDLE"
    fi

    for req in PROVENANCE.json MANIFEST.txt SHA256SUMS \
        rootfs/opt/gabagool/rockbox.m6 rootfs/m6-gaba-launch rootfs/lib/libc.so \
        gabagool/autostart.sh gabagool/start-player.sh gabagool/m6-wifi-broker.sh \
        adb/service.d/90-gabagool.sh adb/post-fs-data.d/50-m6-wpa-reply.sh \
        adb/post-fs-data.d/90-gabagool-boot.sh; do
        [ -f "$BUNDLE_DIR/$req" ] || die "bundle missing required file: $req"
    done

    # License gate: reject both BTstack filenames AND embedded BTstack strings in binaries
    if find "$BUNDLE_DIR" -iname '*btstack*' -o -iname '*bluekitchen*' | grep -q .; then
        die "bundle contains prohibited BTstack binary filename (GPLv2+ license violation)"
    fi
    for bf in $(find "$BUNDLE_DIR/rootfs" -type f); do
        if grep -a -i -q -E 'bluekitchen|btstack_run_loop' "$bf" 2>/dev/null; then
            die "bundle binary contains prohibited BTstack symbols/strings: $bf"
        fi
    done

    (cd "$BUNDLE_DIR" && sha256sum -c SHA256SUMS >/dev/null) || die "bundle SHA256SUMS verification failed"

    BUNDLE_VER=$(sed -n 's/^version: //p' "$BUNDLE_DIR/MANIFEST.txt" | head -n 1)
    BUNDLE_COMMIT=$(sed -n 's/^source_commit: //p' "$BUNDLE_DIR/MANIFEST.txt" | head -n 1)
    BUNDLE_DIRTY=$(sed -n 's/^git_dirty: //p' "$BUNDLE_DIR/MANIFEST.txt" | head -n 1)
    BUNDLE_SSH=$(sed -n 's/^ssh_included: //p' "$BUNDLE_DIR/MANIFEST.txt" | head -n 1)
    PLAYER_SHA=$(sed -n 's/^player_sha256: //p' "$BUNDLE_DIR/MANIFEST.txt" | head -n 1)
    LAUNCHER_SHA=$(sed -n 's/^launcher_sha256: //p' "$BUNDLE_DIR/MANIFEST.txt" | head -n 1)

    printf '%s' "$BUNDLE_COMMIT" | grep -Eq '^[0-9a-f]{40}$' || die "invalid source_commit in MANIFEST.txt: '$BUNDLE_COMMIT'"
    if [ "$BUNDLE_DIRTY" != "false" ] && [ "$ALLOW_DIRTY_BUNDLE" != "1" ]; then
        die "bundle was built from a dirty git tree (pass --allow-dirty-bundle for local testing only)"
    fi
    [ "$(sha256_host "$BUNDLE_DIR/rootfs/opt/gabagool/rockbox.m6")" = "$PLAYER_SHA" ] || die "player_sha256 mismatch with MANIFEST.txt"
    [ "$(sha256_host "$BUNDLE_DIR/rootfs/m6-gaba-launch")" = "$LAUNCHER_SHA" ] || die "launcher_sha256 mismatch with MANIFEST.txt"
    prov_commit=$(sed -n 's/.*"source_commit"[[:space:]]*:[[:space:]]*"\([0-9a-f]\{40\}\)".*/\1/p' "$BUNDLE_DIR/PROVENANCE.json" | head -n 1)
    prov_player=$(sed -n 's/.*"rootfs\/opt\/gabagool\/rockbox\.m6"[[:space:]]*:[[:space:]]*"\([0-9a-f]\{64\}\)".*/\1/p' "$BUNDLE_DIR/PROVENANCE.json" | head -n 1)
    [ "$prov_commit" = "$BUNDLE_COMMIT" ] || die "PROVENANCE.json source_commit '$prov_commit' != MANIFEST.txt '$BUNDLE_COMMIT'"
    [ "$prov_player" = "$PLAYER_SHA" ] || die "PROVENANCE.json player sha256 '$prov_player' != MANIFEST.txt '$PLAYER_SHA'"
    if [ "$WITH_SSH" = "1" ] && [ "$BUNDLE_SSH" != "true" ]; then
        die "--with-ssh requested, but bundle does not include busybox/dropbear (ssh_included=$BUNDLE_SSH)"
    fi

    # Use uncompressed .tar for device staging: stock Android 7.0 toybox tar lacks gunzip.
    PAYLOAD_TAR="$WORK_TMP/payload.tar"
    tar -C "$BUNDLE_DIR" -cf "$PAYLOAD_TAR" rootfs gabagool adb MANIFEST.txt PROVENANCE.json SHA256SUMS
    PAYLOAD_KIB=$(( ($(wc -c < "$PAYLOAD_TAR") + 1023) / 1024 ))
    UNPACKED_KIB=$(du -sk "$BUNDLE_DIR/rootfs" "$BUNDLE_DIR/gabagool" "$BUNDLE_DIR/adb" | awk '{s+=$1} END {print s}')

    info "bundle=$BUNDLE_VER commit=$BUNDLE_COMMIT player=$PLAYER_SHA unpacked=${UNPACKED_KIB}KiB tar=${PAYLOAD_KIB}KiB ssh=$BUNDLE_SSH"
}

check_no_interrupted_tx() {
    tx=$(adb_su "cat $TX_FILE 2>/dev/null || true")
    if [ -n "$tx" ]; then
        st=$(printf '%s\n' "$tx" | sed -n 's/^state=//p' | head -n 1)
        case "$st" in
            COMMITTED|ROLLED_BACK) ;;
            *)
                die "interrupted transaction detected ($TX_FILE state='${st:-unknown}'); run --mode recover --apply or --mode rollback --apply first"
                ;;
        esac
    fi
}

do_status() {
    check_device_identity
    data_free=$(df_avail_kib /data)
    cache_free=$(df_avail_kib /cache)
    info "storage: /data avail=${data_free}KiB, /cache avail=${cache_free}KiB (hosted uses /data only)"
    adb_su_script <<EOF
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
echo "=== INSTALLED MANIFEST ==="
cat "$BASE_DIR/installed-manifest.txt" 2>/dev/null || echo "(none)"
echo "=== TX STATE ==="
cat "$TX_FILE" 2>/dev/null || echo "(none)"
echo "=== LOCK ==="
[ -d "$LOCK_DIR" ] && echo "LOCKED ($LOCK_DIR)" || echo "unlocked"
echo "=== ROOTFS & HOOKS ==="
ls -la "$BR_DIR/opt/gabagool/rockbox.m6" "$BR_DIR/m6-gaba-launch" \
    /data/adb/service.d/90-gabagool.sh /data/adb/post-fs-data.d/90-gabagool-boot.sh \
    /data/adb/post-fs-data.d/50-m6-wpa-reply.sh \
    /data/adb/service.d/40-m6-sshd.sh 2>&1 || true
echo "=== RUNNING ==="
echo "pids=\$(pidof m6-gaba-launch rockbox.m6 dropbear 2>/dev/null || true)"
echo "disabled=\$([ -f "$BASE_DIR/disabled" ] && echo yes || echo no)"
EOF
}

rollback_from_tx_id() {
    tx_id="$1"
    valid_tx_id "$tx_id" || die "refusing rollback: invalid tx_id '$tx_id'"
    bdir="$BASE_DIR/backups/$tx_id"
    adb_su_script <<EOF
set -u
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
rb_err=0

for p in \$(pidof m6-gaba-launch 2>/dev/null || true); do kill "\$p" 2>/dev/null || true; done
sleep 1
for p in \$(pidof m6-gaba-launch rockbox.m6 m6-bt-a2dp 2>/dev/null || true); do kill -9 "\$p" 2>/dev/null || true; done

hash_file() {
    if [ "$DEV_HASH_ALG" = "sha256" ]; then
        sha256sum "\$1" | cut -d' ' -f1
    else
        sha1sum "\$1" | cut -d' ' -f1
    fi
}

# 1. Restore every pre-existing file from backup and verify restored hash
if [ -f "$bdir/backed_up_files.hash" ]; then
    while IFS=' ' read -r want_h rel; do
        [ -n "\$rel" ] || continue
        orig="/\$rel"
        if [ -f "$bdir/\$rel" ]; then
            mkdir -p "\$(dirname "\$orig")" || { rb_err=1; continue; }
            cp -p "$bdir/\$rel" "\${orig}.rb" || { rb_err=1; continue; }
            sync
            mv -f "\${orig}.rb" "\$orig" || { rb_err=1; continue; }
            got_h=\$(hash_file "\$orig" 2>/dev/null || true)
            if [ -n "\$want_h" ] && [ "\$want_h" != "-" ] && [ "\$got_h" != "\$want_h" ]; then
                echo "ROLLBACK_HASH_MISMATCH \$orig got=\$got_h want=\$want_h" >&2
                rb_err=1
            fi
        else
            echo "ROLLBACK_MISSING_BACKUP $bdir/\$rel" >&2
            rb_err=1
        fi
    done < "$bdir/backed_up_files.hash"
fi

# 2. Remove every file newly created by the failed transaction
if [ -f "$bdir/created_files.rel" ]; then
    while IFS= read -r rel; do
        [ -n "\$rel" ] || continue
        rm -f "/\$rel" || rb_err=1
    done < "$bdir/created_files.rel"
fi

had=\$(cat "$bdir/had_existing" 2>/dev/null || echo yes)
had_dis=\$(cat "$bdir/had_disabled" 2>/dev/null || echo no)
if [ "\$had" = "no" ]; then
    rm -f /data/adb/service.d/90-gabagool.sh /data/adb/service.d/40-m6-sshd.sh \
        /data/adb/post-fs-data.d/50-m6-wpa-reply.sh /data/adb/post-fs-data.d/90-gabagool-boot.sh
    mkdir -p "$BASE_DIR"
    touch "$BASE_DIR/disabled"
elif [ "\$had_dis" = "no" ]; then
    rm -f "$BASE_DIR/disabled"
fi

rm -rf "$BASE_DIR"/.stage-* "$STAGE_TAR"
if [ "\$rb_err" != "0" ]; then
    printf 'state=ROLLBACK_FAILED\ntx_id=%s\n' "$tx_id" > "$TX_FILE"
    sync
    exit 1
fi
printf 'state=ROLLED_BACK\ntx_id=%s\n' "$tx_id" > "$TX_FILE"
sync
EOF
}

do_install_or_update() {
    check_device_identity
    check_battery_safe
    check_device_hash_tool
    prepare_and_verify_bundle
    check_no_interrupted_tx

    has_adb_dir=$(adb_su "[ -d /data/adb ] && echo yes || echo no")
    [ "$has_adb_dir" = "yes" ] || die "/data/adb missing — Magisk root is required for hosted boot hooks"

    has_br=$(adb_su "[ -f $BR_DIR/opt/gabagool/rockbox.m6 ] && echo yes || echo no")
    if [ "$MODE" = "update" ] && [ "$has_br" != "yes" ]; then
        die "--mode update requires an existing hosted install at $BR_DIR/opt/gabagool/rockbox.m6 (use --mode install for clean rooted stock M6)"
    fi

    # Separate destination storage check on /data ONLY (0 KiB on /cache); sum via host awk (no device awk!)
    data_avail=$(df_avail_kib /data)
    backup_kib=0
    if [ "$has_br" = "yes" ]; then
        du_out=$(adb_su "du -sk $BR_DIR/opt/gabagool $BR_DIR/m6-gaba-launch $BR_DIR/lib $BR_DIR/usr/sbin/m6-wpa-ctrl-scan $BR_DIR/usr/sbin/m6-seccomp-wrap $BASE_DIR 2>/dev/null || true")
        backup_kib=$(printf '%s\n' "$du_out" | awk '$1 ~ /^[0-9]+$/ {s+=$1} END {print s+0}')
    fi
    need_kib=$((UNPACKED_KIB + PAYLOAD_KIB + backup_kib + HEADROOM_KIB))
    info "storage check (/data only; /cache required=0KiB): avail=${data_avail}KiB need=${need_kib}KiB (unpacked=${UNPACKED_KIB} + stage=${PAYLOAD_KIB} + backup=${backup_kib} + headroom=${HEADROOM_KIB})"
    [ "$data_avail" -ge "$need_kib" ] || die "insufficient /data space: avail=${data_avail}KiB < need=${need_kib}KiB"

    if [ "$APPLY" != "1" ]; then
        info "DRY-RUN OK: mode=$MODE serial=$SERIAL bundle=$BUNDLE_VER player=$PLAYER_SHA data_avail=${data_avail}KiB need=${need_kib}KiB with_ssh=$WITH_SSH"
        info "Pass --apply to perform lock, backup, atomic staging, verification, and activation."
        exit 0
    fi

    acquire_device_lock

    TX_ID="tx-$(date -u +%Y%m%dT%H%M%SZ)"
    BACKUP_DIR="$BASE_DIR/backups/$TX_ID"
    STAGE_DIR="$BASE_DIR/.stage-$TX_ID"
    PAYLOAD_HASH=$(host_hash_for_device_alg "$PAYLOAD_TAR")

    info "pushing payload archive (${PAYLOAD_KIB}KiB) to $STAGE_TAR..."
    adb_cmd push "$PAYLOAD_TAR" "$STAGE_TAR" >/dev/null || die "adb push of payload archive failed"
    dev_tar_hash=$(device_hash_of "$STAGE_TAR" || true)
    if [ "$dev_tar_hash" != "$PAYLOAD_HASH" ]; then
        adb_su "rm -f $STAGE_TAR" >/dev/null 2>&1 || true
        die "pushed archive hash mismatch ($DEV_HASH_ALG: got='${dev_tar_hash:-none}' want='$PAYLOAD_HASH')"
    fi

    info "recording transaction ($TX_ID), disabling autostart during mutation, and journaling backups..."
    if ! adb_su_script <<EOF
set -eu
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
mkdir -p "$BASE_DIR/backups" "$BASE_DIR/logs" "$BASE_DIR/state" \
    "$BASE_DIR/wifi-ipc/req" "$BASE_DIR/wifi-ipc/res" "$BACKUP_DIR" "$STAGE_DIR"

# Record prior disabled state before touching safe boot fallback during mutation
[ -f "$BASE_DIR/disabled" ] && echo "yes" > "$BACKUP_DIR/had_disabled" || echo "no" > "$BACKUP_DIR/had_disabled"
touch "$BASE_DIR/disabled"

cat > "$TX_FILE" <<TXEOF
state=STAGING
mode=$MODE
tx_id=$TX_ID
had_existing=$has_br
bundle_version=$BUNDLE_VER
source_commit=$BUNDLE_COMMIT
player_sha256=$PLAYER_SHA
TXEOF
sync

# Stop running GabagoolOS player/broker cleanly BEFORE replacing binaries (no SIGBUS)
for p in \$(pidof m6-gaba-launch 2>/dev/null || true); do kill "\$p" 2>/dev/null || true; done
sleep 2
for p in \$(pidof m6-gaba-launch rockbox.m6 m6-bt-a2dp 2>/dev/null || true); do kill -9 "\$p" 2>/dev/null || true; done
if [ -f "$BASE_DIR/wifi-ipc/.broker.lock/pid" ]; then
    bpid=\$(cat "$BASE_DIR/wifi-ipc/.broker.lock/pid" 2>/dev/null || true)
    [ -n "\$bpid" ] && kill "\$bpid" 2>/dev/null || true
fi

hash_file() {
    if [ "$DEV_HASH_ALG" = "sha256" ]; then
        sha256sum "\$1" | cut -d' ' -f1
    else
        sha1sum "\$1" | cut -d' ' -f1
    fi
}

: > "$BACKUP_DIR/backed_up_files.hash"
: > "$BACKUP_DIR/created_files.rel"
echo "$has_br" > "$BACKUP_DIR/had_existing"

# Journal a target file before overwriting: back up + hash if present, or mark newly created
journal_target() {
    dst="\$1"
    rel="\${dst#\${M6_ROOT_PREFIX:-}}"
    rel="\${rel#/}"
    if [ -f "\$dst" ] && [ ! -L "\$dst" ]; then
        mkdir -p "$BACKUP_DIR/\$(dirname "\$rel")"
        cp -p "\$dst" "$BACKUP_DIR/\$rel"
        h=\$(hash_file "$BACKUP_DIR/\$rel" 2>/dev/null || echo "-")
        echo "\$h \$rel" >> "$BACKUP_DIR/backed_up_files.hash"
    elif [ ! -e "\$dst" ] && [ ! -L "\$dst" ]; then
        echo "\$rel" >> "$BACKUP_DIR/created_files.rel"
    fi
}

install_bin() {
    src="\$1"; dst="\$2"; perm="\$3"
    journal_target "\$dst"
    mkdir -p "\$(dirname "\$dst")"
    cp "\$src" "\${dst}.new"
    chown 0:0 "\${dst}.new"
    chmod "\$perm" "\${dst}.new"
    sync
    mv -f "\${dst}.new" "\$dst"
}

install_symlink() {
    target="\$1"; dst="\$2"
    rel="\${dst#\${M6_ROOT_PREFIX:-}}"
    rel="\${rel#/}"
    if [ ! -e "\$dst" ] && [ ! -L "\$dst" ]; then
        echo "\$rel" >> "$BACKUP_DIR/created_files.rel"
    fi
    ln -sf "\$target" "\$dst"
}

tar -xf "$STAGE_TAR" -C "$STAGE_DIR"
sed -i 's/^state=.*/state=APPLYING/' "$TX_FILE"
sync

mkdir -p \
    "$BR_DIR/bin" "$BR_DIR/dev" "$BR_DIR/etc/dropbear" "$BR_DIR/lib" \
    "$BR_DIR/mnt" "$BR_DIR/opt/gabagool/codecs" "$BR_DIR/proc" "$BR_DIR/root" \
    "$BR_DIR/run" "$BR_DIR/sbin" "$BR_DIR/sys" "$BR_DIR/tmp" \
    "$BR_DIR/usr/bin" "$BR_DIR/usr/data/tmp" "$BR_DIR/usr/data/m6-bt-req" \
    "$BR_DIR/usr/lib" "$BR_DIR/usr/sbin" "$BR_DIR/data/mnt/sd_0"

install_bin "$STAGE_DIR/rootfs/opt/gabagool/rockbox.m6" "$BR_DIR/opt/gabagool/rockbox.m6" 0755
install_bin "$STAGE_DIR/rootfs/m6-gaba-launch" "$BR_DIR/m6-gaba-launch" 0755
install_bin "$STAGE_DIR/rootfs/usr/sbin/m6-wpa-ctrl-scan" "$BR_DIR/usr/sbin/m6-wpa-ctrl-scan" 0755
install_bin "$STAGE_DIR/rootfs/usr/sbin/m6-seccomp-wrap" "$BR_DIR/usr/sbin/m6-seccomp-wrap" 0755
for helper in m6-wifi-broker m6-deploy-watch m6-dhcp-service m6-tailscale; do
    if [ -f "$STAGE_DIR/rootfs/usr/sbin/\$helper" ]; then
        install_bin "$STAGE_DIR/rootfs/usr/sbin/\$helper" "$BR_DIR/usr/sbin/\$helper" 0755
    fi
done
if [ -f "$STAGE_DIR/rootfs/usr/data/m6-bt-a2dp" ]; then
    install_bin "$STAGE_DIR/rootfs/usr/data/m6-bt-a2dp" "$BR_DIR/usr/data/m6-bt-a2dp" 0755
fi

for c in "$STAGE_DIR"/rootfs/opt/gabagool/codecs/*.codec; do
    [ -f "\$c" ] || continue
    install_bin "\$c" "$BR_DIR/opt/gabagool/codecs/\$(basename "\$c")" 0644
done

install_bin "$STAGE_DIR/rootfs/lib/libc.so" "$BR_DIR/lib/libc.so" 0755
install_symlink libc.so "$BR_DIR/lib/ld-musl-armhf.so.1"
for extra in libgcc_s.so.1 libatomic.so.1.2.0; do
    if [ -f "$STAGE_DIR/rootfs/lib/\$extra" ]; then
        install_bin "$STAGE_DIR/rootfs/lib/\$extra" "$BR_DIR/lib/\$extra" 0755
    fi
done
[ -f "$BR_DIR/lib/libatomic.so.1.2.0" ] && install_symlink libatomic.so.1.2.0 "$BR_DIR/lib/libatomic.so.1"
for ossl in libcrypto.so.3 libssl.so.3; do
    if [ -f "$STAGE_DIR/rootfs/usr/lib/\$ossl" ]; then
        install_bin "$STAGE_DIR/rootfs/usr/lib/\$ossl" "$BR_DIR/usr/lib/\$ossl" 0755
        install_symlink "\$ossl" "$BR_DIR/usr/lib/\${ossl%.3}"
    fi
done
install_symlink lib "$BR_DIR/lib32"
install_symlink data/mnt/sd_0/.gabagoolos-m6 "$BR_DIR/.gabagoolos-m6"

for ef in passwd group hosts shells resolv.conf; do
    if [ ! -f "$BR_DIR/etc/\$ef" ] && [ -f "$STAGE_DIR/rootfs/etc/\$ef" ]; then
        install_bin "$STAGE_DIR/rootfs/etc/\$ef" "$BR_DIR/etc/\$ef" 0644
    fi
done

if [ "$WITH_SSH" = "1" ] && [ -f "$STAGE_DIR/rootfs/usr/sbin/dropbear" ]; then
    install_bin "$STAGE_DIR/rootfs/bin/busybox" "$BR_DIR/bin/busybox" 0755
    install_bin "$STAGE_DIR/rootfs/usr/sbin/dropbear" "$BR_DIR/usr/sbin/dropbear" 0755
    install_symlink busybox "$BR_DIR/bin/sh"
    install_symlink busybox "$BR_DIR/bin/ash"
    install_symlink ../bin/busybox "$BR_DIR/usr/bin/sha256sum"
    for ap in cat chmod chown chroot cp cut date df dirname env find grep head id kill ln ls mkdir mv ps pwd readlink rm rmdir sed sh sleep sort sync tail tar tee top touch tr uname uniq wc which xargs; do
        [ -e "$BR_DIR/bin/\$ap" ] || install_symlink busybox "$BR_DIR/bin/\$ap"
    done
fi

for sc in autostart.sh start-player.sh m6-wifi-broker.sh power-profile.sh soak-monitor.sh start-sshd.sh; do
    install_bin "$STAGE_DIR/gabagool/\$sc" "$BASE_DIR/\$sc" 0755
done
chown 0:0 "$BASE_DIR/wifi-ipc"
chmod 0755 "$BASE_DIR/wifi-ipc"
chown 0:1023 "$BASE_DIR/wifi-ipc/req" "$BASE_DIR/wifi-ipc/res"
chmod 0770 "$BASE_DIR/wifi-ipc/req"
chmod 0750 "$BASE_DIR/wifi-ipc/res"

mkdir -p /data/adb/post-fs-data.d /data/adb/service.d
install_bin "$STAGE_DIR/adb/post-fs-data.d/50-m6-wpa-reply.sh" /data/adb/post-fs-data.d/50-m6-wpa-reply.sh 0755
install_bin "$STAGE_DIR/adb/post-fs-data.d/90-gabagool-boot.sh" /data/adb/post-fs-data.d/90-gabagool-boot.sh 0755
install_bin "$STAGE_DIR/adb/service.d/90-gabagool.sh" /data/adb/service.d/90-gabagool.sh 0755
if [ "$WITH_SSH" = "1" ]; then
    install_bin "$STAGE_DIR/adb/service.d/40-m6-sshd.sh" /data/adb/service.d/40-m6-sshd.sh 0755
fi

[ -x /system/bin/magiskpolicy ] && /system/bin/magiskpolicy --live "allow wpa magisk unix_dgram_socket { sendto }" >/dev/null 2>&1 || true

install_bin "$STAGE_DIR/MANIFEST.txt" "$BASE_DIR/installed-manifest.txt" 0644
install_bin "$STAGE_DIR/PROVENANCE.json" "$BASE_DIR/installed-provenance.json" 0644
sync
EOF
    then
        warn "apply step failed — triggering automatic rollback from $TX_ID"
        rollback_from_tx_id "$TX_ID" || true
        die "apply failed (rollback attempted from $TX_ID)"
    fi

    # Read-back verify all 4 core binaries + libc on device BEFORE committing
    info "verifying installed binary hashes on device ($DEV_HASH_ALG)..."
    verify_ok=1
    for pair in \
        "$BUNDLE_DIR/rootfs/opt/gabagool/rockbox.m6:$BR_DIR/opt/gabagool/rockbox.m6" \
        "$BUNDLE_DIR/rootfs/m6-gaba-launch:$BR_DIR/m6-gaba-launch" \
        "$BUNDLE_DIR/rootfs/usr/sbin/m6-wpa-ctrl-scan:$BR_DIR/usr/sbin/m6-wpa-ctrl-scan" \
        "$BUNDLE_DIR/rootfs/usr/sbin/m6-seccomp-wrap:$BR_DIR/usr/sbin/m6-seccomp-wrap" \
        "$BUNDLE_DIR/rootfs/lib/libc.so:$BR_DIR/lib/libc.so"; do
        lpath=${pair%%:*}
        rpath=${pair#*:}
        want=$(host_hash_for_device_alg "$lpath")
        got=$(device_hash_of "$rpath" || true)
        if [ "$got" != "$want" ]; then
            warn "read-back mismatch on $rpath: got='${got:-none}' want='$want'"
            verify_ok=0
        fi
    done
    if [ -f "$BUNDLE_DIR/rootfs/usr/data/m6-bt-a2dp" ]; then
        want=$(host_hash_for_device_alg "$BUNDLE_DIR/rootfs/usr/data/m6-bt-a2dp")
        got=$(device_hash_of "$BR_DIR/usr/data/m6-bt-a2dp" || true)
        if [ "$got" != "$want" ]; then
            warn "read-back mismatch on $BR_DIR/usr/data/m6-bt-a2dp: got='${got:-none}' want='$want'"
            verify_ok=0
        fi
    fi

    if [ "$verify_ok" != "1" ]; then
        warn "read-back verification failed — triggering automatic rollback"
        rollback_from_tx_id "$TX_ID" || true
        die "read-back verification failed; rolled back ($TX_ID)"
    fi

    info "running launcher sandbox self-test..."
    selftest=$(adb_su "$BR_DIR/m6-gaba-launch --self-test 2>&1" || true)
    case "$selftest" in
        *M6_SANDBOX_SELF_TEST_OK*) info "sandbox self-test OK" ;;
        *)
            warn "sandbox self-test failed: $selftest"
            rollback_from_tx_id "$TX_ID" || true
            die "sandbox self-test failed; rolled back ($TX_ID)"
            ;;
    esac

    # Live activation check BEFORE marking COMMITTED (clears stale player.log first!)
    if [ "$NO_START" != "1" ]; then
        info "starting hosted player and waiting for fresh M6_PRESENT frames=1..."
        start_out=$(adb_su_script <<EOF
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
rm -f "$BASE_DIR/disabled" "$BASE_DIR/logs/player.log"
setsid /system/bin/sh "$BASE_DIR/m6-wifi-broker.sh" >> "$BASE_DIR/logs/broker.log" 2>&1 </dev/null &
setsid /system/bin/sh "$BASE_DIR/start-player.sh" </dev/null >/dev/null 2>&1 &
i=0
while [ \$i -lt 30 ]; do
    if grep -q "M6_PRESENT frames=1\$" "$BASE_DIR/logs/player.log" 2>/dev/null; then
        echo "FIRST_BOOT_PRESENT_OK"
        exit 0
    fi
    i=\$((i + 1))
    sleep 1
done
echo "FIRST_BOOT_PRESENT_TIMEOUT"
EOF
        ) || start_out="FIRST_BOOT_PRESENT_ERROR"
        case "$start_out" in
            *FIRST_BOOT_PRESENT_OK*) info "first-boot validation OK (fresh M6_PRESENT frames=1)" ;;
            *)
                warn "player did not emit fresh M6_PRESENT frames=1 within 30s — rolling back"
                rollback_from_tx_id "$TX_ID" || true
                die "first-boot validation failed; rolled back ($TX_ID)"
                ;;
        esac
    else
        adb_su "rm -f $BASE_DIR/disabled" || true
    fi

    # Commit transaction ONLY AFTER every validation has passed
    adb_su_script <<EOF
set -eu
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
sed -i 's/^state=.*/state=COMMITTED/' "$TX_FILE"
rm -rf "$STAGE_DIR" "$STAGE_TAR"
sync
EOF

    info "INSTALL_OK mode=$MODE version=$BUNDLE_VER commit=$BUNDLE_COMMIT player=$PLAYER_SHA tx=$TX_ID"
}

do_rollback() {
    check_device_identity
    check_device_hash_tool
    latest_tx=$(adb_su "ls -1 $BASE_DIR/backups 2>/dev/null | grep ^tx- | sort | tail -n 1 || true")
    [ -n "$latest_tx" ] || die "no backup transaction found in $BASE_DIR/backups/tx-*"
    valid_tx_id "$latest_tx" || die "unexpected backup directory name: $latest_tx"
    if [ "$APPLY" != "1" ]; then
        info "DRY-RUN OK: would roll back from $latest_tx (with hash verification)"
        exit 0
    fi
    acquire_device_lock
    rollback_from_tx_id "$latest_tx" || die "rollback verification failed for $latest_tx"
    info "ROLLBACK_OK restored_from=$latest_tx"
}

do_recover() {
    check_device_identity
    check_device_hash_tool
    tx=$(adb_su "cat $TX_FILE 2>/dev/null || true")
    st=$(printf '%s\n' "$tx" | sed -n 's/^state=//p' | head -n 1)
    tx_id=$(printf '%s\n' "$tx" | sed -n 's/^tx_id=//p' | head -n 1)
    if [ "$APPLY" != "1" ]; then
        info "DRY-RUN OK: tx_state=${st:-none} tx_id=${tx_id:-none} (would clear stale lock/staging, rollback if incomplete, and set disabled fallback)"
        exit 0
    fi
    # Recover explicitly clears a stale installer lock left by an interrupted session
    adb_su "rm -rf $LOCK_DIR" >/dev/null 2>&1 || true
    acquire_device_lock
    if [ -n "$st" ] && [ "$st" != "COMMITTED" ] && [ -n "$tx_id" ]; then
        info "incomplete transaction ($st, $tx_id) found — restoring backup"
        rollback_from_tx_id "$tx_id" || die "recovery rollback failed for $tx_id"
    fi
    adb_su_script <<EOF
set -eu
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
rm -rf "$BASE_DIR"/.stage-* "$STAGE_TAR"
mkdir -p "$BASE_DIR"
touch "$BASE_DIR/disabled"
printf 'state=COMMITTED\nrecovered=yes\n' > "$TX_FILE"
sync
EOF
    info "RECOVER_OK staging cleaned, autostart safely disabled ($BASE_DIR/disabled)"
}

do_uninstall() {
    check_device_identity
    if [ "$PURGE_ROOTFS" = "1" ]; then
        warn "--purge-rootfs will delete $BR_DIR including Dropbear SSH host keys if no active mounts remain beneath $BR_DIR"
    fi
    if [ "$APPLY" != "1" ]; then
        info "DRY-RUN OK: would stop GabagoolOS/Dropbear, remove Magisk hooks + $BASE_DIR + session state (purge_rootfs=$PURGE_ROOTFS); SD card music untouched"
        exit 0
    fi
    adb_su_script <<EOF
set -u
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
for p in \$(pidof m6-gaba-launch 2>/dev/null || true); do kill "\$p" 2>/dev/null || true; done
sleep 1
for p in \$(pidof m6-gaba-launch rockbox.m6 m6-bt-a2dp dropbear 2>/dev/null || true); do kill -9 "\$p" 2>/dev/null || true; done
if [ -f "$BASE_DIR/wifi-ipc/.broker.lock/pid" ]; then
    bpid=\$(cat "$BASE_DIR/wifi-ipc/.broker.lock/pid" 2>/dev/null || true)
    [ -n "\$bpid" ] && kill "\$bpid" 2>/dev/null || true
fi
rm -f /data/adb/service.d/90-gabagool.sh /data/adb/service.d/40-m6-sshd.sh \
    /data/adb/post-fs-data.d/50-m6-wpa-reply.sh /data/adb/post-fs-data.d/90-gabagool-boot.sh

if [ "$PURGE_ROOTFS" = "1" ]; then
    mounts_file="\${M6_MOUNTS_FILE:-/proc/mounts}"
    # Unmount every descendant mountpoint under $BR_DIR deepest-first BEFORE removing
    # $BASE_DIR (otherwise a bind-mount of $BASE_DIR becomes "... (deleted)" in /proc/mounts).
    if [ -r "\$mounts_file" ]; then
        for mp in \$(sed -n 's|^[^ ]* \([^ ]*\) .*|\1|p' "\$mounts_file" | sed 's/\\\\040(deleted)\$//' | grep -E "^$BR_DIR(/|\$)" | sort -r); do
            umount "\$mp" 2>/dev/null || umount -l "\$mp" 2>/dev/null || true
        done
        # HARD SAFETY GATE: refuse recursive deletion if ANY mount remains under $BR_DIR
        rem=\$(sed -n 's|^[^ ]* \([^ ]*\) .*|\1|p' "\$mounts_file" | grep -E "^$BR_DIR(/|\$)" || true)
        if [ -n "\$rem" ]; then
            echo "PURGE_REFUSED_ACTIVE_MOUNTS: \$rem" >&2
            exit 1
        fi
    fi
    rm -rf "$BR_DIR"
fi

rm -rf "$BASE_DIR" /data/m6-candidate-data /data/m6-session-log /data/m6-session.lock /data/m6-candidate-session.log "$STAGE_TAR"
sync
EOF
    info "UNINSTALL_OK purge_rootfs=$PURGE_ROOTFS (stock FiiO firmware and SD music untouched)"
}

case "$MODE" in
    status)        do_status ;;
    install|update) do_install_or_update ;;
    rollback)      do_rollback ;;
    recover)       do_recover ;;
    uninstall)     do_uninstall ;;
esac
