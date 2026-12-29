#!/bin/sh
# Optional Wi-Fi service; init respawns us if the foreground supplicant exits.
set -u
existing_supplicant() {
    for proc in /proc/[0-9]*; do
        case "$(readlink "$proc/exe" 2>/dev/null)" in
            /run/m6-wpa_supplicant|/usr/sbin/m6-wpa_supplicant)
                echo "${proc##*/}"; return 0 ;;
        esac
    done
    return 1
}
if [ "${1:-}" = --check-only ]; then
    if pid=$(existing_supplicant); then
        echo "WIFI_ALREADY_RUNNING pid=$pid"
    else
        echo WIFI_NOT_RUNNING
    fi
    exit 0
fi
[ "$#" -eq 0 ] || exit 2
# Skip the 2 s respawn throttle on cold boot so Wi-Fi connects in parallel with
# the player immediately; still rate-limit respawns if the supplicant crashes.
if [ -e /run/m6-wifi-svc.seen ]; then
    sleep 2
else
    : > /run/m6-wifi-svc.seen 2>/dev/null || :
fi
while :; do
    if existing_supplicant >/dev/null || [ ! -d /sys/class/net/wlan0 ]; then
        sleep 10; continue
    fi
    # Only root-side m6-wifi-broker talks to /run/ws (the player sandbox never
    # mounts it). Keep both the control dir and wpa_supplicant.conf root-only
    # so unprivileged users (e.g. adb shell uid=2000) cannot read Wi-Fi PSKs.
    umask 077
    mkdir -p /run/ws || { sleep 10; continue; }
    chown 0:0 /run/ws && chmod 0700 /run/ws || { sleep 10; continue; }
    if [ -f /etc/m6-wpa_supplicant.conf ]; then
        chown 0:0 /etc/m6-wpa_supplicant.conf 2>/dev/null || :
        chmod 0600 /etc/m6-wpa_supplicant.conf 2>/dev/null || :
    fi
    /sbin/ip link set wlan0 up || { sleep 10; continue; }
    if [ -x /usr/sbin/m6-seccomp-wrap ]; then
        exec /usr/sbin/m6-seccomp-wrap /usr/sbin/m6-wpa_supplicant -Dnl80211 -iwlan0 \
            -c/etc/m6-wpa_supplicant.conf >/run/m6-wpa-native.log 2>&1
    fi
    exec /usr/sbin/m6-wpa_supplicant -Dnl80211 -iwlan0 \
        -c/etc/m6-wpa_supplicant.conf >/run/m6-wpa-native.log 2>&1
done
