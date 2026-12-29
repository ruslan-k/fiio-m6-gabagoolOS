#!/bin/sh
# The selector requires a fresh ready marker; no Android services are started.
set -eu
export PATH=/bin:/sbin:/usr/bin:/usr/sbin
[ "$(cat /etc/m6-bootstrap-verified 2>/dev/null)" = M6_BOOTSTRAP_VERIFIED_V1 ] || exit 1
BOOT=$(cat /proc/sys/kernel/random/boot_id)
LOG="/.m6-gabagool-native-$BOOT-$$.log"
READY=/.m6-gabagool-ready
POWER_LATCH=/run/m6-power-request
SMOKE_LATCH=/run/m6-smoke-request
SMOKE_HOLD=/.m6-gabagool-smoke-hold
DEPLOY_STOP=/run/m6-deploy-stop
exec >>"$LOG" 2>&1
# Permanent holds (power/smoke) never return; the deployment hold is reversible
# so a rollback can hand control back to BusyBox init instead of parking forever.
m6_hold() { while :; do sleep 60; done; }
m6_deploy_hold() {
    # Release the gate's inherited locks before parking: holding them here
    # would deadlock the deployment that asked the player to stop.
    exec 8>&- 2>/dev/null || :
    exec 9>&- 2>/dev/null || :
    echo GABA_NATIVE_DEPLOY_STOPPED
    while [ -e "$DEPLOY_STOP" ]; do sleep 1; done
    echo GABA_NATIVE_DEPLOY_RELEASED
    exit 0
}
# Player owns the launcher command string; STOP asks it to finish normally.
m6_player_pid() {
    for f in /proc/[0-9]*/cmdline; do
        c=$(tr '\0' ' ' < "$f" 2>/dev/null) || continue
        case $c in
            '/usr/sbin/m6-gaba-launch --keep-card '*) printf '%s\n' "${f#/proc/}"; return 0 ;;
        esac
    done
    return 1
}
m6_stop_player() {
    my=$(cat "/proc/$$/cmdline" 2>/dev/null | tr '\0' ' ') || return 0
    only=$(m6_player_pid) || return 1
    [ -n "$only" ] && [ "$only" != "${my% *}" ] || return 1
    echo "GABA_NATIVE_DEPLOY_STOP_PLAYER pid=$only"
    kill -TERM "$only" 2>/dev/null || return 0
    n=0
    while [ "$n" -lt 10 ] && [ -e "/proc/$only/cmdline" ]; do sleep 1; n=$((n + 1)); done
    if [ -e "/proc/$only/cmdline" ]; then kill -KILL "$only" 2>/dev/null || true; fi
    return 0
}
m6_restore_hw_power() {
    [ -w /sys/power/cpufreq_max_limit ] && echo -1 > /sys/power/cpufreq_max_limit 2>/dev/null || :
    [ -w /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq ] && echo 137000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq 2>/dev/null || :
    [ -w /sys/power/cpuhotplug/max_online_cpu ] && echo 2 > /sys/power/cpuhotplug/max_online_cpu 2>/dev/null || :
    [ -w /sys/class/power_supply/battery/siop_level ] && echo 100 > /sys/class/power_supply/battery/siop_level 2>/dev/null || :
    [ -w /sys/class/power_supply/battery/chg_on ] && echo 1 > /sys/class/power_supply/battery/chg_on 2>/dev/null || :
    [ -w /sys/class/rtc/rtc0/wakealarm ] && echo 0 > /sys/class/rtc/rtc0/wakealarm 2>/dev/null || :
}
# wait(1) cannot notice the deploy stop file.  Poll the launcher instead, and
# ask it to finish as soon as a deployment starts.  The caller still reaps it.
m6_wait_player() {
    pid=$1
    if [ -z "${M6_DEPLOY_TEST:-}" ] && [ -x /usr/sbin/m6-deploy-watch ]; then
        /usr/sbin/m6-deploy-watch "$pid" "$DEPLOY_STOP" &
        wpid=$!
        if wait "$pid"; then rc=0; else rc=$?; fi
        kill -TERM "$wpid" 2>/dev/null || :
        wait "$wpid" 2>/dev/null || :
        m6_restore_hw_power
        return "$rc"
    fi
    while kill -0 "$pid" 2>/dev/null; do
        if [ -e "$DEPLOY_STOP" ]; then
            echo "GABA_NATIVE_DEPLOY_STOP_PLAYER pid=$pid"
            kill -TERM "$pid" 2>/dev/null || :
            n=0
            while [ "$n" -lt 10 ] && kill -0 "$pid" 2>/dev/null; do sleep 1; n=$((n + 1)); done
            kill -KILL "$pid" 2>/dev/null || :
            break
        fi
        sleep 1
    done
    if wait "$pid"; then rc=0; else rc=$?; fi
    m6_restore_hw_power
    return "$rc"
}
# An armed power latch (exit 80/81) keeps respawn from restarting the player
# even while the smoke gate is still set.
if [ -e "$POWER_LATCH" ]; then echo GABA_NATIVE_POWER_LATCHED; m6_hold; fi
# The smoke hold only blocks restarts; it must exist before a power call can run.
if [ -e "$SMOKE_HOLD" ]; then echo GABA_NATIVE_SMOKE_LATCHED; m6_hold; fi
# A deployment rollback sets this so respawn cannot relaunch a mixed triple.
if [ -e "$DEPLOY_STOP" ]; then m6_stop_player; m6_deploy_hold; fi
m6_power_request()
{
    case "$1" in
        80|81)
            echo "GABA_NATIVE_POWER_REQUEST rc=$1"
            # A smoke-only session must never reach the power backend or umount.
            if [ -e "$SMOKE_LATCH" ]; then
                echo GABA_NATIVE_SMOKE_POWER_REFUSED
                m6_hold
            fi
            if ! (umask 077; : > "$POWER_LATCH"); then
                echo GABA_NATIVE_POWER_LATCH_FAILED
            elif sync && umount /run/m6-sd && sync; then
                # Keep this boot's ready markers for the 180/210-second guards.
                if [ "$1" -eq 80 ]; then action=poweroff; else action=reboot; fi
                echo "GABA_NATIVE_POWER_BACKEND_CALL action=$action"
                if /sbin/"$action"; then rc=0; else rc=$?; fi
                echo "GABA_NATIVE_POWER_BACKEND_RETURN action=$action rc=$rc"
            else
                echo GABA_NATIVE_POWER_GUARD_FAILED
            fi
            m6_hold
            ;;
    esac
}
rm -f "$READY" /run/m6-boot-accepted /etc/m6-boot-accepted
echo "GABA_NATIVE_BEGIN boot=$BOOT"

i=0
while [ "$i" -lt 600 ]; do
    if [ -r /sys/class/block/mmcblk1/device/type ] &&
       [ "$(cat /sys/class/block/mmcblk1/device/type)" = SD ] &&
       [ "$(cat /sys/class/block/mmcblk1p1/dev 2>/dev/null)" = 179:33 ]; then break; fi
    if command -v usleep >/dev/null 2>&1; then usleep 50000; i=$((i + 1))
    else sleep 1; i=$((i + 20)); fi
done
[ "$i" -lt 600 ] || { echo GABA_NATIVE_NO_SD; exit 1; }
[ -b /dev/m6-sd-partition ] || mknod -m 600 /dev/m6-sd-partition b 179 33
mkdir -p /run/m6-sd
if ! grep -qE ' /run/m6-sd (vfat|exfat|ext4) ' /proc/mounts; then
    mount -t ext4 -o rw,noatime,nosuid,nodev,noexec /dev/m6-sd-partition /run/m6-sd 2>/dev/null || \
    mount -t vfat -o rw,nosuid,nodev,noexec,utf8,uid=1023,gid=1023,fmask=0007,dmask=0007 /dev/m6-sd-partition /run/m6-sd 2>/dev/null || \
    mount -t exfat -o rw,nosuid,nodev,noexec,uid=1023,gid=1023,fmask=0007,dmask=0007 /dev/m6-sd-partition /run/m6-sd
fi
[ -d /run/m6-sd/.gabagoolos-m6 ] || {
    echo GABA_NATIVE_MEDIA_MISSING; exit 1;
}
mkdir -p /run/m6-sd/Music 2>/dev/null || true
echo GABA_NATIVE_SD_READY
/usr/sbin/m6-gaba-launch --self-test || { echo GABA_NATIVE_SANDBOX_FAIL; exit 1; }
echo GABA_NATIVE_SANDBOX_OK
if [ -e /.m6-gabagool-smoke-mode ]; then
    if ! (umask 077; : > /run/m6-smoke-request) 2>/dev/null; then
        echo GABA_NATIVE_SMOKE_ARM_FAILED; exit 1
    fi
    echo GABA_NATIVE_SMOKE_ARMED
fi
[ -e "$DEPLOY_STOP" ] && { m6_stop_player; m6_restore_hw_power; m6_deploy_hold; }
# Stop 115200-baud ttySAC2 UART spinlocks on unimplemented musl time64 probes
# (123 ms CPU stall per syscall 403) and periodic battery/Wi-Fi debug printks;
# all messages still stay in the kernel ring buffer (dmesg).
echo 0 > /proc/sys/debug/exception-trace 2>/dev/null || :
echo "1 4 1 7" > /proc/sys/kernel/printk 2>/dev/null || :
# Disable verbose kernel debug ring/codec tracing (SCSC Wi-Fi/BT logring and
# ES9018 debug level 3 burn CPU/memory traffic on every radio/audio event).
echo 0 > /sys/module/scsc_logring/parameters/enable 2>/dev/null || :
echo 0 > /sys/module/snd_soc_es9018q2c_m6/parameters/debug 2>/dev/null || :
# Cap VM dirty writeback (1 MiB background / 4 MiB max) so bulk Wi-Fi downloads
# never stall SD card reads/logs behind 48+ MiB writeback bursts.
[ -w /proc/sys/vm/dirty_background_bytes ] && echo 1048576 > /proc/sys/vm/dirty_background_bytes 2>/dev/null || :
[ -w /proc/sys/vm/dirty_bytes ] && echo 4194304 > /proc/sys/vm/dirty_bytes 2>/dev/null || :
m6_restore_hw_power
# Tune Exynos 7270 interactive cpufreq governor: keep dark-screen audio decode
# on 137-273 MHz instead of spiking to 1014 MHz on short bursts, while still
# ramping through 757 -> 1014 MHz within one frame on active UI touch/scroll.
GOV=/sys/devices/system/cpu/cpu0/cpufreq/interactive
if [ -d "$GOV" ]; then
    echo 757000 > "$GOV/hispeed_freq" 2>/dev/null || :
    echo 15000 > "$GOV/above_hispeed_delay" 2>/dev/null || :
    echo 90 > "$GOV/go_hispeed_load" 2>/dev/null || :
    echo 30000 > "$GOV/timer_rate" 2>/dev/null || :
    echo 30000 > "$GOV/min_sample_time" 2>/dev/null || :
    echo 120000 > "$GOV/boostpulse_duration" 2>/dev/null || :
fi
# Ensure ALSA card0 (ES9018 codec) finished probing before the player runs
# audiohw_postinit(); 0 ms when already probed.
if [ -d /sys/class/sound ]; then
    k=0
    while [ ! -e /sys/class/sound/controlC0 ] && [ "$k" -lt 80 ]; do
        if command -v usleep >/dev/null 2>&1; then usleep 50000; k=$((k + 1))
        else sleep 1; k=$((k + 20)); fi
    done
fi
# Hold full 1014 MHz through player cold start and drop back to 137 MHz as soon
# as frame 1 hits the LCD.
[ -w /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq ] && echo 1014000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq 2>/dev/null || :
[ -w "$GOV/boostpulse" ] && echo 1 > "$GOV/boostpulse" 2>/dev/null || :
/usr/sbin/m6-gaba-launch --keep-card &
pid=$!
i=0
while [ "$i" -le 60 ]; do
    if [ -e "$DEPLOY_STOP" ]; then
        echo GABA_NATIVE_DEPLOY_STOPPED
        kill -TERM "$pid" 2>/dev/null || true
        break
    fi
    if grep -q 'M6_PRESENT frames=1$' "$LOG" && kill -0 "$pid" 2>/dev/null; then
        # The guard lives outside this tmpfs, so it reads the persistent copy.
        printf 'M6_GABAGOOL_READY_V1\n' > /run/m6-boot-accepted
        printf 'M6_GABAGOOL_READY_V1\n' > /etc/m6-boot-accepted
        printf '%s\n' "$BOOT" > "$READY.new"
        chmod 0600 "$READY.new"
        mv -f "$READY.new" "$READY"
        sync
        echo "GABA_NATIVE_FIRST_FRAME launcher=$pid"
        [ -w /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq ] && echo 137000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq 2>/dev/null || :
        if m6_wait_player "$pid"; then rc=0; else rc=$?; fi
        if [ -e "$DEPLOY_STOP" ]; then
            rm -f /run/m6-boot-accepted /etc/m6-boot-accepted "$READY"
            sync
            echo "GABA_NATIVE_PLAYER_EXIT rc=$rc"
            m6_deploy_hold
        fi
        m6_power_request "$rc"
        rm -f /run/m6-boot-accepted /etc/m6-boot-accepted "$READY"
        sync
        echo "GABA_NATIVE_PLAYER_EXIT rc=$rc"
        exit "$rc"
    fi
    if ! kill -0 "$pid" 2>/dev/null; then break; fi
    [ "$i" -lt 60 ] || break
    sleep 1; i=$((i + 1))
done
if kill -0 "$pid" 2>/dev/null; then
    echo GABA_NATIVE_NO_FRAME
    kill -TERM "$pid" 2>/dev/null || true
    j=0
    while [ "$j" -lt 3 ] && kill -0 "$pid" 2>/dev/null; do
        sleep 1; j=$((j + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then kill -KILL "$pid" 2>/dev/null || true; fi
fi
if m6_wait_player "$pid"; then rc=0; else rc=$?; fi
# A requested deployment stop is not a playback exit and must not reach power.
if [ -e "$DEPLOY_STOP" ]; then
    rm -f /run/m6-boot-accepted /etc/m6-boot-accepted "$READY"
    sync
    echo "GABA_NATIVE_PLAYER_EXIT rc=$rc"
    m6_deploy_hold
fi
m6_power_request "$rc"
echo "GABA_NATIVE_LAUNCH_EXIT rc=$rc"
[ "$i" -lt 60 ] || m6_hold
exit 1
