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
    # The player's sandbox bind-mounts this same directory and runs as gid 1023, so
    # it must be searchable by that group whatever umask the supplicant creates it with.
    mkdir -p /run/ws || { sleep 10; continue; }
    chown 0:1023 /run/ws && chmod 0775 /run/ws || { sleep 10; continue; }
    /sbin/ip link set wlan0 up || { sleep 10; continue; }
    if [ -x /usr/sbin/m6-seccomp-wrap ]; then
        exec /usr/sbin/m6-seccomp-wrap /usr/sbin/m6-wpa_supplicant -Dnl80211 -iwlan0 \
            -c/etc/m6-wpa_supplicant.conf >/run/m6-wpa-native.log 2>&1
    fi
    exec /usr/sbin/m6-wpa_supplicant -Dnl80211 -iwlan0 \
        -c/etc/m6-wpa_supplicant.conf >/run/m6-wpa-native.log 2>&1
done
