#!/bin/sh
# Root-side DHCP for the player's Wi-Fi: it cannot spawn udhcpc inside its sandbox.
# Prefer the event-driven native C netlink daemon (0 forks, 0% idle CPU, instant
# DHCP on carrier-up) and keep the shell loop below only as a fallback.
if [ -z "${M6_DHCP_FORCE_SH:-}" ] && [ -x /usr/sbin/m6-dhcp-service ]; then
    exec /usr/sbin/m6-dhcp-service "$@"
fi
# The supplicant lives in this namespace, so the lease is asked for here, only while
# wlan0 has carrier and no address. Log: /run/m6-dhcp.log
#
# Carrier, not wpa_state: on this board a supplicant can report COMPLETED while the
# link carries nothing, and a scan can answer OK while transmitting nothing.
LOG=/run/m6-dhcp.log
echo "$(date) watcher started, carrier=$(cat /sys/class/net/wlan0/carrier 2>/dev/null || echo absent)" >> "$LOG"
sync_resolv() {
    [ -r /etc/resolv.conf ] || return 0
    [ -d /data/local/br/etc ] || return 0
    [ -L /data/local/br/etc/resolv.conf ] && rm -f /data/local/br/etc/resolv.conf
    {
        printf 'options timeout:1 attempts:1\n'
        sed -n 's/^nameserver[[:space:]]*\([0-9.]*\).*/nameserver \1/p' /etc/resolv.conf 2>/dev/null || true
    } > /data/local/br/etc/resolv.conf.tmp && \
        mv -f /data/local/br/etc/resolv.conf.tmp /data/local/br/etc/resolv.conf
}

ts_down_sent=0
while :; do
    # Fast zero-fork path: when wlan0 has no carrier (Wi-Fi off or resting),
    # sleep cleanly without forking ip/sed/pgrep; when carrier is up and the
    # lease + resolv.conf are already recorded, stay on the 60 s cadence.
    if [ -e /sys/class/net/wlan0/carrier ]; then
        carrier=""
        read -r carrier < /sys/class/net/wlan0/carrier 2>/dev/null || carrier="down"
        if [ "$carrier" = 0 ] || [ "$carrier" = down ]; then
            [ -e /run/m6-dhcp.had ] && rm -f /run/m6-dhcp.had
            if [ "$ts_down_sent" = 0 ] && [ -f /run/tailscale/tailscaled.pid ] && [ -x /usr/sbin/m6-tailscale ]; then
                ts_down_sent=1
                (/usr/sbin/m6-tailscale wifi-down </dev/null >/dev/null 2>&1 &)
            fi
            sleep 10
            continue
        fi
        if [ "$carrier" = 1 ] && [ -s /run/m6-dhcp.had ] && [ -s /data/local/br/etc/resolv.conf ]; then
            ts_down_sent=0
            sleep 60
            continue
        fi
    fi
    ip=$(ip -4 addr show wlan0 2>/dev/null | sed -n 's/.*inet \([0-9.]*\).*/\1/p')
    if [ -n "$ip" ]; then
        ts_down_sent=0
        if [ ! -f /run/m6-dhcp.had ] || [ "$(cat /run/m6-dhcp.had 2>/dev/null)" != "$ip" ]; then
            echo "$(date) address $ip" >> "$LOG"
            echo "$ip" > /run/m6-dhcp.had
            sync_resolv
            [ -f /data/local/tailscale/enabled ] && [ -x /usr/sbin/m6-tailscale ] && (/usr/sbin/m6-tailscale wifi-up </dev/null >/dev/null 2>&1 &)
        elif [ ! -s /data/local/br/etc/resolv.conf ]; then
            sync_resolv
        fi
        sleep 60
        continue
    fi
    rm -f /run/m6-dhcp.had
    run=no
    for p in $(pgrep -f 'udhcpc -i wlan0' 2>/dev/null); do run=yes; break; done
    if [ "$run" = no ] && /usr/sbin/m6-link-up wlan0; then
        echo "$(date) carrier, no address: udhcpc" >> "$LOG"
        udhcpc -i wlan0 -b -t 4 -T 3 -A 8 -s /usr/share/udhcpc/default.script >> "$LOG" 2>&1 &
    fi
    sleep 3
done
