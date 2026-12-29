#!/system/bin/sh
# Start and supervise the hosted player. Runs in its own session (via setsid
# from autostart.sh or m6-hosted-install.sh), waits for m6-gaba-launch to exit,
# and honors player power-off (rc=80) and reboot (rc=81) requests on the host.
export PATH=/system/bin:/system/xbin:/sbin:/bin:/usr/bin
BASE=/data/local/gabagool
STATE="$BASE/state"
PLAYER_BIN=/data/local/br/opt/gabagool/rockbox.m6
LAUNCH=/data/local/br/m6-gaba-launch
LOG="$BASE/logs/player.log"

mkdir -p "$STATE" "$BASE/logs"
[ ! -f "$LOG" ] || mv "$LOG" "$LOG.previous"
echo "start $(date)" >> "$LOG"
[ -x "$LAUNCH" ] || { echo "launcher missing" >> "$LOG"; exit 1; }
[ -f "$PLAYER_BIN" ] || { echo "player missing" >> "$LOG"; exit 1; }

# Exclusive display ownership: stop Android surfaceflinger if still running.
if [ "$(getprop init.svc.surfaceflinger 2>/dev/null)" = "running" ]; then
    stop surfaceflinger >> "$LOG" 2>&1 || true
    sf_i=0
    while [ "$(getprop init.svc.surfaceflinger 2>/dev/null)" = "running" ] && [ "$sf_i" -lt 15 ]; do
        sleep 1; sf_i=$((sf_i + 1))
    done
    echo "surfaceflinger=$(getprop init.svc.surfaceflinger 2>/dev/null)" >> "$LOG"
fi

# The player must own the display: stop the Android Home so two surfaces do not fight.
if [ -f "$BASE/stop-home" ]; then
    am force-stop com.android.launcher3 >> "$LOG" 2>&1
    echo "home stopped" >> "$LOG"
fi

# bootanimation draws into the same /dev/graphics/fb0 and repaints every few
# seconds, so the FiiO logo flickers over the player one frame at a time
# (measured 10 flashes in 25 s on the camera; gone once this is set).
# "stop bootanim" is the wrong tool: it blanks the panel as well.
setprop service.bootanim.exit 1
i=0
while [ "$(getprop init.svc.bootanim)" = "running" ] && [ $i -lt 20 ]; do
    sleep 0.5; i=$((i + 1))
done
echo "bootanim=$(getprop init.svc.bootanim)" >> "$LOG"

# Disable verbose kernel debug ring/codec tracing to cut background wake/CPU cost.
echo 0 > /sys/module/scsc_logring/parameters/enable 2>/dev/null || true
echo 0 > /sys/module/snd_soc_es9018q2c_m6/parameters/debug 2>/dev/null || true
# Cap VM dirty writeback (1 MiB background / 4 MiB max) so bulk Wi-Fi downloads
# never stall SD card reads/logs behind 48+ MiB writeback bursts.
[ -w /proc/sys/vm/dirty_background_bytes ] && echo 1048576 > /proc/sys/vm/dirty_background_bytes 2>/dev/null || true
[ -w /proc/sys/vm/dirty_bytes ] && echo 4194304 > /proc/sys/vm/dirty_bytes 2>/dev/null || true
# Tune Exynos 7270 interactive cpufreq governor: keep dark-screen audio decode
# on 137-273 MHz instead of spiking to 1014 MHz on short bursts, while still
# ramping through 757 -> 1014 MHz within one frame on active UI touch/scroll.
GOV=/sys/devices/system/cpu/cpu0/cpufreq/interactive
if [ -d "$GOV" ]; then
    echo 757000 > "$GOV/hispeed_freq" 2>/dev/null || true
    echo 15000 > "$GOV/above_hispeed_delay" 2>/dev/null || true
    echo 90 > "$GOV/go_hispeed_load" 2>/dev/null || true
    echo 30000 > "$GOV/timer_rate" 2>/dev/null || true
    echo 30000 > "$GOV/min_sample_time" 2>/dev/null || true
    echo 350000 > "$GOV/boostpulse_duration" 2>/dev/null || true
fi

"$LAUNCH" --keep-card >> "$LOG" 2>&1 &
PID=$!
echo "launcher pid=$PID" >> "$LOG"

# Ready = the sandbox reported its child, i.e. the player is actually running.
i=0
while [ $i -lt 40 ]; do
    if grep -q "M6_SANDBOX_CHILD=" "$LOG" 2>/dev/null && kill -0 "$PID" 2>/dev/null; then
        echo "$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)" > "$STATE/ready"
        echo "ready pid=$PID" >> "$LOG"
        break
    fi
    kill -0 "$PID" 2>/dev/null || { echo "launcher died before ready" >> "$LOG"; exit 1; }
    sleep 1
    i=$((i + 1))
done

wait "$PID"
RC=$?
echo "player exited rc=$RC $(date)" >> "$LOG"
echo -1 > /sys/power/cpufreq_max_limit 2>/dev/null || true
echo 2 > /sys/power/cpuhotplug/max_online_cpu 2>/dev/null || true
echo 100 > /sys/class/power_supply/battery/siop_level 2>/dev/null || true
echo 1 > /sys/class/power_supply/battery/chg_on 2>/dev/null || true

hosted_handle_exit() {
    rc="$1"
    case "$rc" in
        80)
            echo "poweroff requested (rc=80): syncing and powering off" >> "$LOG"
            sync
            setprop sys.powerctl shutdown 2>/dev/null || true
            # Give Android init/vold enough time to cleanly unmount SD card & /data
            # before falling back to raw reboot -p.
            sleep 10
            sync
            /system/bin/reboot -p 2>/dev/null || reboot -p 2>/dev/null || true
            ;;
        81)
            echo "reboot requested (rc=81): syncing and rebooting" >> "$LOG"
            sync
            setprop sys.powerctl reboot 2>/dev/null || true
            sleep 10
            sync
            /system/bin/reboot 2>/dev/null || reboot 2>/dev/null || true
            ;;
        *)
            # Unexpected exit: restore Android compositor so the user is never
            # left on a dead black screen (skip while installer holds lock).
            if [ ! -d "$BASE/.install.lock" ] && [ -z "$(pidof m6-gaba-launch 2>/dev/null || true)" ]; then
                if [ "$(getprop init.svc.surfaceflinger 2>/dev/null)" = "stopped" ]; then
                    echo "unexpected exit rc=$rc: restoring surfaceflinger" >> "$LOG"
                    start surfaceflinger >> "$LOG" 2>&1 || true
                fi
            fi
            ;;
    esac
}

hosted_handle_exit "$RC"
exit "$RC"
