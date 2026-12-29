#!/bin/sh
# Host fake-ADB & fault-injection test suite for utils/m6-hosted/m6-hosted-install.sh
# and build-time provenance enforcement in make-release.sh / make-candidate.sh.
set -eu

REPO=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
INST="$REPO/utils/m6-hosted/m6-hosted-install.sh"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/m6-hosted-install-test.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

mkdir -p "$WORK/bin" "$WORK/devfs" "$WORK/bundle"

make_bundle() {
    bdir="$1"
    ver="$2"
    dirty="${3:-false}"
    rm -rf "$bdir"
    mkdir -p \
        "$bdir/rootfs/opt/gabagool/codecs" \
        "$bdir/rootfs/lib" \
        "$bdir/rootfs/usr/sbin" \
        "$bdir/rootfs/etc" \
        "$bdir/rootfs/bin" \
        "$bdir/gabagool" \
        "$bdir/adb/post-fs-data.d" \
        "$bdir/adb/service.d"

    printf 'NEW_PLAYER_BYTES_%s\n' "$ver" > "$bdir/rootfs/opt/gabagool/rockbox.m6"
    printf 'CODEC_MP3\n' > "$bdir/rootfs/opt/gabagool/codecs/mpa.codec"
    printf 'LIBC_BYTES\n' > "$bdir/rootfs/lib/libc.so"
    printf '#!/bin/sh\necho M6_SANDBOX_SELF_TEST_OK\n' > "$bdir/rootfs/m6-gaba-launch"
    printf 'WPA_CTRL\n' > "$bdir/rootfs/usr/sbin/m6-wpa-ctrl-scan"
    printf 'SECCOMP\n' > "$bdir/rootfs/usr/sbin/m6-seccomp-wrap"
    printf 'root:x:0:0:root:/root:/bin/sh\n' > "$bdir/rootfs/etc/passwd"
    printf 'root:x:0:\n' > "$bdir/rootfs/etc/group"
    printf '127.0.0.1 localhost\n' > "$bdir/rootfs/etc/hosts"
    printf '/bin/sh\n' > "$bdir/rootfs/etc/shells"
    printf 'options timeout:1 attempts:1\n' > "$bdir/rootfs/etc/resolv.conf"
    for sc in autostart.sh start-player.sh m6-wifi-broker.sh power-profile.sh soak-monitor.sh start-sshd.sh; do
        printf '#!/bin/sh\n# %s\n' "$sc" > "$bdir/gabagool/$sc"
    done
    printf '#!/bin/sh\nexit 0\n' > "$bdir/adb/post-fs-data.d/50-m6-wpa-reply.sh"
    printf '#!/bin/sh\nexit 0\n' > "$bdir/adb/post-fs-data.d/90-gabagool-boot.sh"
    printf '#!/bin/sh\nexit 0\n' > "$bdir/adb/service.d/90-gabagool.sh"
    printf '#!/bin/sh\nexit 0\n' > "$bdir/adb/service.d/40-m6-sshd.sh"
    chmod 0755 "$bdir/rootfs/opt/gabagool/rockbox.m6" "$bdir/rootfs/m6-gaba-launch" \
        "$bdir/rootfs/usr/sbin/m6-wpa-ctrl-scan" "$bdir/rootfs/usr/sbin/m6-seccomp-wrap" \
        "$bdir/gabagool/"*.sh "$bdir/adb/post-fs-data.d/"*.sh "$bdir/adb/service.d/"*.sh

    psha=$(sha256sum "$bdir/rootfs/opt/gabagool/rockbox.m6" | cut -d' ' -f1)
    lsha=$(sha256sum "$bdir/rootfs/m6-gaba-launch" | cut -d' ' -f1)
    wsha=$(sha256sum "$bdir/rootfs/usr/sbin/m6-wpa-ctrl-scan" | cut -d' ' -f1)
    ssha=$(sha256sum "$bdir/rootfs/usr/sbin/m6-seccomp-wrap" | cut -d' ' -f1)
    csha="1111111111111111111111111111111111111111"

    cat > "$bdir/PROVENANCE.json" <<EOF
{
  "schema": "m6-hosted-bundle-v1",
  "version": "$ver",
  "source_commit": "$csha",
  "git_dirty": $dirty,
  "artifacts_sha256": {
    "rootfs/opt/gabagool/rockbox.m6": "$psha",
    "rootfs/m6-gaba-launch": "$lsha"
  }
}
EOF
    cat > "$bdir/MANIFEST.txt" <<EOF
version: $ver
source_commit: $csha
git_dirty: $dirty
ssh_included: false
player_sha256: $psha
launcher_sha256: $lsha
wpa_ctrl_scan_sha256: $wsha
seccomp_wrap_sha256: $ssha
EOF
    (cd "$bdir" && find rootfs gabagool adb PROVENANCE.json MANIFEST.txt -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
}

cat > "$WORK/bin/adb" <<'ADBEOF'
#!/bin/sh
set -u
if [ "${1:-}" = "-s" ]; then
    SERIAL="$2"; shift 2
else
    echo "fake-adb: missing -s" >&2; exit 2
fi
ROOT="$FAKE_DEVFS"
mkdir -p "$ROOT/data/local/tmp" "$ROOT/data/adb/service.d" "$ROOT/data/adb/post-fs-data.d"

rewrite_script() {
    sed -E -e "s#(^|[^[:alnum:]_.-])/data/#\\1$ROOT/data/#g" \
        -e "s|\"/\\\$rel\"|\"$ROOT/\\\$rel\"|g" \
        -e "s|orig=\"/\\\$rel\"|orig=\"$ROOT/\\\$rel\"|g" \
        -e "s|export PATH=.*|export PATH=\"$PATH\"|g" \
        -e "s|chown |true |g" \
        -e "s|pidof |true |g" \
        -e "s|umount |true |g" \
        -e "s|setsid |true |g" \
        -e "s|/system/bin/magiskpolicy|/bin/true|g" \
        -e "s|sleep 2|true|g" \
        -e "s|sleep 1|true|g"
}

cmd="${1:-}"; shift || true
case "$cmd" in
    get-state)
        [ "${FAKE_STATE:-device}" = "device" ] && echo "device" || echo "${FAKE_STATE}"
        ;;
    push)
        src="$1"; dst="$2"
        mkdir -p "$ROOT$(dirname "$dst")"
        cp "$src" "$ROOT$dst"
        if [ "${FAKE_CORRUPT_PUSH:-0}" = "1" ] && [ "$dst" = "/data/local/tmp/m6-hosted-stage.tar" ]; then
            printf 'CORRUPT' >> "$ROOT$dst"
        fi
        ;;
    shell)
        if [ "$1" = "getprop" ]; then
            case "$2" in
                ro.product.model)    echo "${FAKE_MODEL:-FiiO M6}" ;;
                ro.product.device)   echo "${FAKE_BOARD:-smdk7270}" ;;
                ro.build.display.id) echo "${FAKE_FW:-1.0.4}" ;;
                *) echo "" ;;
            esac
            exit 0
        fi
        full="$*"
        case "$full" in
            "rm -f /data/local/tmp/m6-hosted-op.sh")
                rm -f "$ROOT/data/local/tmp/m6-hosted-op.sh"; exit 0 ;;
            "su -c 'sh /data/local/tmp/m6-hosted-op.sh'")
                [ "${FAKE_ROOT:-1}" = "1" ] || { echo "su: not found"; exit 1; }
                opfile="$ROOT/data/local/tmp/m6-hosted-op.sh"
                if grep -q "FIRST_BOOT_PRESENT_OK" "$opfile" 2>/dev/null; then
                    if [ "${FAKE_BOOT_TIMEOUT:-0}" = "1" ]; then
                        echo "FIRST_BOOT_PRESENT_TIMEOUT"; exit 0
                    fi
                    mkdir -p "$ROOT/data/local/gabagool/logs"
                    rm -f "$ROOT/data/local/gabagool/disabled"
                    echo "M6_PRESENT frames=1" > "$ROOT/data/local/gabagool/logs/player.log"
                    echo "FIRST_BOOT_PRESENT_OK"; exit 0
                fi
                rewrite_script < "$opfile" > "${opfile}.rewritten"
                M6_ROOT_PREFIX="$ROOT" M6_MOUNTS_FILE="${FAKE_MOUNTS_FILE:-/dev/null}" sh "${opfile}.rewritten"
                exit $?
                ;;
            "su -c '"*"'")
                [ "${FAKE_ROOT:-1}" = "1" ] || { echo "su: not found"; exit 1; }
                inner="${full#su -c \'}"
                inner="${inner%\'}"
                ;;
            *) inner="$full" ;;
        esac

        case "$inner" in
            "id -u")
                echo "${FAKE_UID:-0}"; exit 0 ;;
            *"dumpsys battery"*)
                echo "Current Battery Service state:"
                echo "  AC powered: ${FAKE_AC:-false}"
                echo "  USB powered: false"
                echo "  level: ${FAKE_BATT:-80}"
                exit 0 ;;
            "df -k /data"*)
                echo "Filesystem 1K-blocks Used Available Use% Mounted on"
                echo "/dev/block/data 2097152 1400000 ${FAKE_DATA_AVAIL:-640000} 67% /data"
                exit 0 ;;
            "df -k /cache"*)
                echo "Filesystem 1K-blocks Used Available Use% Mounted on"
                echo "/dev/block/cache 262144 232620 ${FAKE_CACHE_AVAIL:-29524} 89% /cache"
                exit 0 ;;
            *"--self-test"*)
                if [ "${FAKE_SELFTEST_FAIL:-0}" = "1" ]; then
                    echo "M6_SANDBOX_SELF_TEST_FAIL"; exit 1
                fi
                echo "M6_SANDBOX_SELF_TEST_OK pid=1 ppid=0 caps=0"; exit 0 ;;
        esac

        if [ "${FAKE_NO_SHA256:-0}" = "1" ]; then
            case "$inner" in
                *"sha256sum /dev/null"*) exit 1 ;;
            esac
        fi

        if [ "${FAKE_READBACK_MISMATCH:-0}" = "1" ]; then
            case "$inner" in
                *"sha256sum /data/local/br/opt/gabagool/rockbox.m6"*|*"sha1sum /data/local/br/opt/gabagool/rockbox.m6"*)
                    echo "deadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeefdeadbeef"
                    exit 0 ;;
            esac
        fi

        rewritten=$(printf '%s\n' "$inner" | rewrite_script)
        M6_ROOT_PREFIX="$ROOT" M6_MOUNTS_FILE="${FAKE_MOUNTS_FILE:-/dev/null}" sh -c "$rewritten"
        ;;
    *)
        echo "fake-adb: unsupported subcmd $cmd" >&2; exit 2 ;;
esac
ADBEOF
chmod +x "$WORK/bin/adb"

make_bundle "$WORK/bundle/v1.5.1-m6-candidate" "v1.5.1-m6-candidate" "false"
tar -C "$WORK/bundle" -czf "$WORK/v1.5.1-m6-candidate.tar.gz" "v1.5.1-m6-candidate"

run_inst() {
    PATH="$WORK/bin:$PATH" ADB=adb FAKE_DEVFS="$WORK/devfs" sh "$INST" "$@"
}

reset_devfs() {
    rm -rf "$WORK/devfs"
    mkdir -p "$WORK/devfs/data/adb/service.d" "$WORK/devfs/data/adb/post-fs-data.d" "$WORK/devfs/data/local/tmp"
    mkdir -p "$WORK/devfs/mnt/media_rw/external_sd/Music"
    printf 'USER_SONG\n' > "$WORK/devfs/mnt/media_rw/external_sd/Music/keep.mp3"
}

assert_fail() {
    label="$1"; shift
    if out=$("$@" 2>&1); then
        echo "FAIL ($label): expected failure, got success" >&2
        echo "$out" >&2
        exit 1
    fi
}

# 1. Missing --serial refused before ADB
assert_fail "missing-serial" run_inst --mode status

# 2. Wrong model, wrong board, wrong fw, no root refused
reset_devfs
FAKE_MODEL="HiBy R1" assert_fail "wrong-model" run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz"
FAKE_BOARD="rk3326"  assert_fail "wrong-board" run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz"
FAKE_FW="1.0.9"      assert_fail "wrong-fw"    run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz"
FAKE_ROOT=0          assert_fail "no-root"     run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz"

# 3. Low battery rejected when discharging, accepted when charging
FAKE_BATT=15 FAKE_AC=false assert_fail "low-batt" run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz"
FAKE_BATT=15 FAKE_AC=true  run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" >/dev/null

# 4. Separate /data vs /cache check: passes with 29 MiB /cache, fails with tiny /data
FAKE_CACHE_AVAIL=29524 FAKE_DATA_AVAIL=640000 run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" >/dev/null
FAKE_CACHE_AVAIL=500000 FAKE_DATA_AVAIL=1024  assert_fail "low-data" run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz"

# 5. Tampered bundle, dirty bundle, and prohibited BTstack binary refused
cp -a "$WORK/bundle/v1.5.1-m6-candidate" "$WORK/bad-tamper"
printf 'X' >> "$WORK/bad-tamper/rootfs/opt/gabagool/rockbox.m6"
assert_fail "tampered-bundle" run_inst --serial M6TEST --mode install --bundle "$WORK/bad-tamper"

make_bundle "$WORK/bad-dirty" "v1.5.1-m6-candidate" "true"
assert_fail "dirty-bundle" run_inst --serial M6TEST --mode install --bundle "$WORK/bad-dirty"

cp -a "$WORK/bundle/v1.5.1-m6-candidate" "$WORK/bad-bt"
printf 'BTSTACK' > "$WORK/bad-bt/rootfs/usr/sbin/btstack-helper"
assert_fail "prohibited-btstack" run_inst --serial M6TEST --mode install --bundle "$WORK/bad-bt"

cp -a "$WORK/bundle/v1.5.1-m6-candidate" "$WORK/bad-bt-renamed"
printf 'ELF...bluekitchen_btstack_run_loop...\n' > "$WORK/bad-bt-renamed/rootfs/usr/sbin/helper-renamed"
(cd "$WORK/bad-bt-renamed" && find rootfs gabagool adb PROVENANCE.json MANIFEST.txt -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
assert_fail "prohibited-btstack-symbol" run_inst --serial M6TEST --mode install --bundle "$WORK/bad-bt-renamed"

cp -a "$WORK/bundle/v1.5.1-m6-candidate" "$WORK/bad-bt-cleanname"
mkdir -p "$WORK/bad-bt-cleanname/rootfs/usr/data"
printf 'ELF...bluekitchen_btstack_run_loop...\n' > "$WORK/bad-bt-cleanname/rootfs/usr/data/m6-bt-a2dp"
(cd "$WORK/bad-bt-cleanname" && find rootfs gabagool adb PROVENANCE.json MANIFEST.txt -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
assert_fail "prohibited-btstack-in-m6-bt-a2dp" run_inst --serial M6TEST --mode install --bundle "$WORK/bad-bt-cleanname"

cp -a "$WORK/bundle/v1.5.1-m6-candidate" "$WORK/bad-prov-mismatch"
sed -i 's/1111111111111111111111111111111111111111/2222222222222222222222222222222222222222/' "$WORK/bad-prov-mismatch/PROVENANCE.json"
(cd "$WORK/bad-prov-mismatch" && find rootfs gabagool adb PROVENANCE.json MANIFEST.txt -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
assert_fail "provenance-manifest-mismatch" run_inst --serial M6TEST --mode install --bundle "$WORK/bad-prov-mismatch"

# 5b. Stock Android 7.0 fallback (no sha256sum on device -> uses sha1sum cleanly)
reset_devfs
FAKE_NO_SHA256=1 run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" --apply >/dev/null
[ -f "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" ] || { echo "FAIL: sha1sum fallback clean install failed"; exit 1; }

# 6. Dry-run mutates zero files
reset_devfs
run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" >/dev/null
[ ! -e "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" ] || { echo "FAIL: dry-run mutated device"; exit 1; }
[ ! -e "$WORK/devfs/data/adb/service.d/90-gabagool.sh" ] || { echo "FAIL: dry-run wrote hook"; exit 1; }
[ ! -e "$WORK/devfs/data/adb/post-fs-data.d/90-gabagool-boot.sh" ] || { echo "FAIL: dry-run wrote post-fs-data boot hook"; exit 1; }

# 7. Clean rooted stock M6 install (--mode install --apply)
reset_devfs
run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" --apply >/dev/null
[ -f "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" ] || { echo "FAIL: clean install missing rockbox.m6"; exit 1; }
[ -f "$WORK/devfs/data/local/br/opt/gabagool/codecs/mpa.codec" ] || { echo "FAIL: clean install missing codecs"; exit 1; }
[ -f "$WORK/devfs/data/local/br/lib/libc.so" ] || { echo "FAIL: clean install missing libc.so"; exit 1; }
[ -L "$WORK/devfs/data/local/br/.gabagoolos-m6" ] || { echo "FAIL: clean install missing .gabagoolos-m6 symlink"; exit 1; }
[ -f "$WORK/devfs/data/adb/service.d/90-gabagool.sh" ] || { echo "FAIL: clean install missing 90-gabagool.sh"; exit 1; }
[ -f "$WORK/devfs/data/adb/post-fs-data.d/90-gabagool-boot.sh" ] || { echo "FAIL: clean install missing 90-gabagool-boot.sh"; exit 1; }
[ -f "$WORK/devfs/data/adb/post-fs-data.d/50-m6-wpa-reply.sh" ] || { echo "FAIL: clean install missing 50-m6-wpa-reply.sh"; exit 1; }
grep -qx "state=COMMITTED" "$WORK/devfs/data/local/gabagool/.install-tx" || { echo "FAIL: tx not committed"; exit 1; }
[ ! -e "$WORK/devfs/data/local/tmp/m6-hosted-stage.tar" ] || { echo "FAIL: staging tar left behind"; exit 1; }

# 7b. Clean install boot-timeout rollback cleans created symlinks too
reset_devfs
FAKE_BOOT_TIMEOUT=1 assert_fail "clean-boot-timeout" run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" --apply
[ ! -L "$WORK/devfs/data/local/br/.gabagoolos-m6" ] || { echo "FAIL: clean rollback left .gabagoolos-m6 symlink"; exit 1; }
[ ! -L "$WORK/devfs/data/local/br/lib/ld-musl-armhf.so.1" ] || { echo "FAIL: clean rollback left ld-musl symlink"; exit 1; }
[ -f "$WORK/devfs/data/local/gabagool/disabled" ] || { echo "FAIL: clean rollback did not keep disabled flag"; exit 1; }

# 7c. Subsequent clean install succeeds cleanly directly after ROLLED_BACK (no manual .install-tx edit)
sleep 1
run_inst --serial M6TEST --mode install --bundle "$WORK/v1.5.1-m6-candidate.tar.gz" --apply >/dev/null
[ -f "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" ] || { echo "FAIL: install after ROLLED_BACK failed"; exit 1; }
[ ! -e "$WORK/devfs/data/local/gabagool/disabled" ] || { echo "FAIL: install left disabled flag"; exit 1; }

# 8. Update existing prepared M6 preserves local dropbear hostkey & optional local m6-bt-a2dp
mkdir -p "$WORK/devfs/data/local/br/etc/dropbear" "$WORK/devfs/data/local/br/usr/data"
printf 'HOSTKEY_KEEP\n' > "$WORK/devfs/data/local/br/etc/dropbear/dropbear_ed25519_host_key"
printf 'LOCAL_BT_KEEP\n' > "$WORK/devfs/data/local/br/usr/data/m6-bt-a2dp"
make_bundle "$WORK/bundle/v1.5.2-m6-candidate" "v1.5.2-m6-candidate" "false"
tar -C "$WORK/bundle" -czf "$WORK/v1.5.2-m6-candidate.tar.gz" "v1.5.2-m6-candidate"
sleep 1
run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply >/dev/null
grep -qx "NEW_PLAYER_BYTES_v1.5.2-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: update did not swap player"; exit 1; }
grep -qx "HOSTKEY_KEEP" "$WORK/devfs/data/local/br/etc/dropbear/dropbear_ed25519_host_key" || { echo "FAIL: update clobbered dropbear key"; exit 1; }
grep -qx "LOCAL_BT_KEEP" "$WORK/devfs/data/local/br/usr/data/m6-bt-a2dp" || { echo "FAIL: update clobbered local bt binary"; exit 1; }
! ls "$WORK/devfs/data/adb/service.d/"*.bak* >/dev/null 2>&1 || { echo "FAIL: backup left inside /data/adb/service.d"; exit 1; }

# 9. Explicit rollback restores v1.5.1 bytes and leaves state=ROLLED_BACK cleanly accepting next update
run_inst --serial M6TEST --mode rollback --apply >/dev/null
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: rollback did not restore v1.5.1"; exit 1; }
grep -qx "state=ROLLED_BACK" "$WORK/devfs/data/local/gabagool/.install-tx" || { echo "FAIL: rollback did not record ROLLED_BACK"; exit 1; }
[ ! -e "$WORK/devfs/data/local/gabagool/disabled" ] || { echo "FAIL: update rollback left disabled flag when previously enabled"; exit 1; }

# 9b. Update with bundled clean-room GPLv2+ m6-bt-a2dp installs, verifies, and rolls back cleanly
cp -a "$WORK/bundle/v1.5.2-m6-candidate" "$WORK/bundle/v1.5.3-m6-candidate"
mkdir -p "$WORK/bundle/v1.5.3-m6-candidate/rootfs/usr/data"
printf 'm6-bt: native GPLv2+ stack\n' > "$WORK/bundle/v1.5.3-m6-candidate/rootfs/usr/data/m6-bt-a2dp"
sed -i 's/v1.5.2-m6-candidate/v1.5.3-m6-candidate/g' "$WORK/bundle/v1.5.3-m6-candidate/MANIFEST.txt" "$WORK/bundle/v1.5.3-m6-candidate/PROVENANCE.json"
(cd "$WORK/bundle/v1.5.3-m6-candidate" && find rootfs gabagool adb PROVENANCE.json MANIFEST.txt -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
sleep 1
run_inst --serial M6TEST --mode update --bundle "$WORK/bundle/v1.5.3-m6-candidate" --apply >/dev/null
grep -qx "m6-bt: native GPLv2+ stack" "$WORK/devfs/data/local/br/usr/data/m6-bt-a2dp" || { echo "FAIL: update did not install bundled clean-room m6-bt-a2dp"; exit 1; }
run_inst --serial M6TEST --mode rollback --apply >/dev/null
grep -qx "LOCAL_BT_KEEP" "$WORK/devfs/data/local/br/usr/data/m6-bt-a2dp" || { echo "FAIL: rollback did not restore previous m6-bt-a2dp"; exit 1; }
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: rollback did not restore v1.5.1 after 9b"; exit 1; }

# 10. Fault injection: corrupted push aborts BEFORE mutating player (works directly after ROLLED_BACK)
sleep 1
FAKE_CORRUPT_PUSH=1 assert_fail "corrupt-push" run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: corrupt push touched player"; exit 1; }

# 11. Fault injection: read-back hash mismatch triggers automatic rollback & restores enabled state
sleep 1
FAKE_READBACK_MISMATCH=1 assert_fail "readback-mismatch" run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: read-back mismatch did not roll back"; exit 1; }
[ ! -e "$WORK/devfs/data/local/gabagool/disabled" ] || { echo "FAIL: readback rollback left disabled flag"; exit 1; }

# 12. Fault injection: sandbox self-test failure triggers automatic rollback
sleep 1
FAKE_SELFTEST_FAIL=1 assert_fail "selftest-fail" run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: selftest fail did not roll back"; exit 1; }

# 13. Fault injection: first-boot M6_PRESENT timeout triggers automatic rollback (and never leaves COMMITTED!)
sleep 1
FAKE_BOOT_TIMEOUT=1 assert_fail "boot-timeout" run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: boot timeout did not roll back"; exit 1; }
grep -qx "state=ROLLED_BACK" "$WORK/devfs/data/local/gabagool/.install-tx" || { echo "FAIL: boot timeout left wrong tx state"; exit 1; }
[ ! -e "$WORK/devfs/data/local/gabagool/disabled" ] || { echo "FAIL: boot timeout rollback left disabled flag"; exit 1; }

# 13b. Concurrent installer lock blocks second installer until cleared by recover
mkdir -p "$WORK/devfs/data/local/gabagool/.install.lock"
assert_fail "lock-held" run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply
rmdir "$WORK/devfs/data/local/gabagool/.install.lock"

# 14. Interrupted install handling: refuses new install until --mode recover --apply
LATEST_TX=$(ls -1 "$WORK/devfs/data/local/gabagool/backups" | grep '^tx-' | sort | tail -n 1)
printf 'state=APPLYING\ntx_id=%s\n' "$LATEST_TX" > "$WORK/devfs/data/local/gabagool/.install-tx"
printf 'PARTIAL_BROKEN\n' > "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6"
assert_fail "blocked-by-interrupted-tx" run_inst --serial M6TEST --mode update --bundle "$WORK/v1.5.2-m6-candidate.tar.gz" --apply
run_inst --serial M6TEST --mode recover --apply >/dev/null
grep -qx "NEW_PLAYER_BYTES_v1.5.1-m6-candidate" "$WORK/devfs/data/local/br/opt/gabagool/rockbox.m6" || { echo "FAIL: recover did not restore backup"; exit 1; }
[ -f "$WORK/devfs/data/local/gabagool/disabled" ] || { echo "FAIL: recover did not set disabled fallback"; exit 1; }

# 15a. P0 Safety Gate: --purge-rootfs MUST REFUSE deletion if ANY mount remains under /data/local/br!
printf '/dev/fuse %s/data/local/br/data/mnt/sd_0 vfat rw 0 0\n' "$WORK/devfs" > "$WORK/active-mounts"
FAKE_MOUNTS_FILE="$WORK/active-mounts" assert_fail "purge-active-mount-refused" run_inst --serial M6TEST --mode uninstall --purge-rootfs --apply
[ -d "$WORK/devfs/data/local/br" ] || { echo "FAIL: purge-rootfs deleted br despite active mount!"; exit 1; }
grep -qx "USER_SONG" "$WORK/devfs/mnt/media_rw/external_sd/Music/keep.mp3" || { echo "FAIL: SD music touched!"; exit 1; }

# 15b. Uninstall removes hooks & /data/local/gabagool (and --purge-rootfs removes /data/local/br when unmounted), preserving SD music
run_inst --serial M6TEST --mode uninstall --purge-rootfs --apply >/dev/null
[ ! -e "$WORK/devfs/data/adb/service.d/90-gabagool.sh" ] || { echo "FAIL: uninstall left hook"; exit 1; }
[ ! -e "$WORK/devfs/data/adb/post-fs-data.d/90-gabagool-boot.sh" ] || { echo "FAIL: uninstall left post-fs-data boot hook"; exit 1; }
[ ! -e "$WORK/devfs/data/local/gabagool" ] || { echo "FAIL: uninstall left gabagool dir"; exit 1; }
[ ! -e "$WORK/devfs/data/local/br" ] || { echo "FAIL: purge-rootfs left br dir"; exit 1; }
grep -qx "USER_SONG" "$WORK/devfs/mnt/media_rw/external_sd/Music/keep.mp3" || { echo "FAIL: uninstall touched SD music!"; exit 1; }

# 16. Build provenance mismatch rejection in make-release.sh & make-candidate.sh
mkdir -p "$WORK/provrepo/utils/m6-native"
cp "$REPO/utils/m6-native/make-release.sh" "$REPO/utils/m6-native/make-candidate.sh" "$WORK/provrepo/utils/m6-native/"
printf 'fake_bin\n' > "$WORK/provrepo/player"
printf 'dist*\n' > "$WORK/provrepo/.gitignore"
(
    cd "$WORK/provrepo"
    git init -q && git config user.email t@e.invalid && git config user.name t
    git add . && git commit -qm init
    c=$(git rev-parse HEAD)
    s=$(sha256sum player | cut -d' ' -f1)
    printf '{"source_commit":"%s","artifacts_sha256":{"rootfs/opt/gabagool/rockbox.m6":"%s"}}\n' "$c" "$s" > "$WORK/good-prov.json"
    printf '{"source_commit":"0000000000000000000000000000000000000000","artifacts_sha256":{"rootfs/opt/gabagool/rockbox.m6":"%s"}}\n' "$s" > "$WORK/bad-commit-prov.json"
    printf '{"source_commit":"%s","artifacts_sha256":{"rootfs/opt/gabagool/rockbox.m6":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}}\n' "$c" > "$WORK/bad-sha-prov.json"
    utils/m6-native/make-candidate.sh --player player --provenance "$WORK/good-prov.json" --version v1.5.1-m6-candidate --out dist >/dev/null
    grep -qx "provenance: verified" dist/v1.5.1-m6-candidate/MANIFEST.txt
    if utils/m6-native/make-candidate.sh --player player --provenance "$WORK/bad-commit-prov.json" --version v1.5.1-m6-candidate --out dist2 >/dev/null 2>&1; then
        echo "FAIL: accepted mismatched provenance commit" >&2; exit 1
    fi
    if M6_STABLE_GATE=verified utils/m6-native/make-release.sh --player player --provenance "$WORK/bad-sha-prov.json" --version v1.5.1-m6 --out dist3 >/dev/null 2>&1; then
        echo "FAIL: accepted mismatched provenance sha256" >&2; exit 1
    fi
)

# 17. Hosted boot hooks & shutdown script syntax, detachment, and per-boot lock checks
sh -n "$REPO/utils/m6-hosted/hooks/90-gabagool-boot.sh"
sh -n "$REPO/utils/m6-hosted/hooks/90-gabagool.sh"
sh -n "$REPO/utils/m6-hosted/hooks/40-m6-sshd.sh"
sh -n "$REPO/utils/m6-native/40-m6-sshd.service.sh"
sh -n "$REPO/utils/m6-native/hosted-autostart.sh"
sh -n "$REPO/utils/m6-hosted/start-player.sh"
grep -q 'setsid .*autostart\.sh' "$REPO/utils/m6-hosted/hooks/90-gabagool-boot.sh" || { echo "FAIL: 90-gabagool-boot.sh missing setsid detach"; exit 1; }
grep -q 'BOOT_CLAIM=' "$REPO/utils/m6-native/hosted-autostart.sh" || { echo "FAIL: hosted-autostart.sh missing atomic per-boot lock"; exit 1; }
grep -q 'sshd-\$BOOT\.lock' "$REPO/utils/m6-hosted/hooks/40-m6-sshd.sh" || { echo "FAIL: 40-m6-sshd.sh missing per-boot lock"; exit 1; }
grep -q 'sleep 10' "$REPO/utils/m6-hosted/start-player.sh" || { echo "FAIL: start-player.sh missing 10s shutdown/reboot grace delay"; exit 1; }

echo "hosted-install-test: ok (17 scenarios: identity, battery, /data vs /cache, license, dry-run, clean install, update, rollback, 4 fault injections, interrupted recovery, uninstall, provenance, boot hooks)"
