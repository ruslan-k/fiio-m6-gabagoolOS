#!/bin/sh
# Wi-Fi broker: the player runs in its own mount namespace, so a wpa_cli it
# started can never get its reply back (the supplicant cannot see the player's
# /tmp). The player drops a request dir "<id>.<op>" (with optional a2/a3/a4
# files holding the remaining wpa_cli argv words) into a shared rw bind and
# reads one ro reply file; this loop, outside the sandbox, is the only caller
# of wpa_cli. Allowlist of ops only, argv passed directly -- the player's
# words are never evaluated by a shell.
# The native root has the busybox tools under /usr/sbin; an Android-hosted boot
# has them under /system/bin and no /usr at all, so both must be on PATH.
# An Android-hosted session keeps the native tree under /data/local/br, which is
# where wpa_cli actually lives there; the dir is absent on a native boot.
PATH=/usr/sbin:/usr/bin:/sbin:/bin:/system/bin:/system/xbin:/data/local/br/usr/sbin:/data/local/br/bin
B=${M6_WIFI_IPC_DIR:-/data/local/gabagool/wifi-ipc}
# Prefer the native inotify C broker when available: 0 forks/s idle, 0% idle
# CPU, <2 ms IPC latency. On native Linux boot, this script starts before
# m6-wifi-service.sh creates /run/ws/wlan0; m6-wifi-broker opens the control
# socket lazily per request, so do not fall back to the 1 Hz shell loop just
# because the socket does not exist yet at t=0.
if [ -z "${M6_WIFI_BROKER_SHELL:-}" ] &&
   { [ -S /run/ws/wlan0 ] || [ -S /run/wpa_supplicant/wlan0 ] || [ ! -d /data/misc/wifi/sockets ]; }; then
    for _bin in /usr/sbin/m6-wifi-broker /data/local/br/usr/sbin/m6-wifi-broker; do
        if [ -x "$_bin" ]; then
            export M6_WIFI_IPC_DIR="$B"
            if [ -x /usr/sbin/m6-seccomp-wrap ]; then
                exec /usr/sbin/m6-seccomp-wrap "$_bin"
            fi
            exec "$_bin"
        fi
    done
fi
# The control socket differs by boot mode: the native root's supplicant writes
# /run/ws, Android's own writes /data/misc/wifi/sockets. Pick the one that is
# actually there rather than assuming a mode.
if [ -S /run/ws/wlan0 ]; then CTRL=/run/ws
elif [ -S /data/misc/wifi/sockets/wlan0 ]; then CTRL=/data/misc/wifi/sockets
else CTRL=/run/ws
fi
mkdir -p "$B/req" "$B/res" || exit 1
umask 022

# One broker, not a race.  Each instance writes its pid to resp/reply and they
# overwrite each other's answers; a second instance also makes every request a
# coin flip.  The lock is a directory (atomic on every filesystem here), taken
# before the loop and released by the exit trap, and a lock whose pid is gone
# is stolen so a killed broker never wedges the next boot.
LOCK=$B/.broker.lock
take_lock() {
    if mkdir "$LOCK" 2>/dev/null; then echo $$ > "$LOCK/pid"; return 0; fi
    old=$(cat "$LOCK/pid" 2>/dev/null)
    if [ -n "$old" ] && kill -0 "$old" 2>/dev/null && [ "$old" != "$$" ]; then
        return 1
    fi
    rm -rf "$LOCK" 2>/dev/null
    if mkdir "$LOCK" 2>/dev/null; then echo $$ > "$LOCK/pid"; return 0; fi
    return 1
}
take_lock || { echo "m6-wifi-broker: another instance is running" >&2; exit 0; }
trap 'rm -rf "$LOCK" 2>/dev/null' EXIT
trap 'rm -rf "$LOCK" 2>/dev/null; exit 0' INT TERM

arg() { # $1=file $2=maxlen -> prints single-line regular file content, empty on excess/symlink/newline
    [ -f "$1" ] && [ ! -L "$1" ] || return 0
    v=$(cat "$1" 2>/dev/null)
    [ "${#v}" -le "$2" ] || return 0
    case "$v" in
        *'
'*|*''*) return 0 ;;
    esac
    printf %s "$v"
}

# True only when wpa_cli can actually reach a supplicant.  The binary exists on
# an Android-hosted boot but cannot attach (it is a musl build from the native
# root, and reports ENOENT for a socket that is there), so existence is not the
# test -- a real round trip is.
# The supplicant client.  wpa_cli is not installed in the hosted root (the
# native tree ships m6-wpa-ctrl-scan instead), so both are tried and the first
# that answers PING is used.  m6-wpa-ctrl-scan takes the command as argv and
# prints "CMD=... RC=<n> LEN=<n>" then the reply body, so its second line is
# what wpa_cli would have printed.
WPA=""
HAVE_TIMEOUT=0
if timeout 1 true >/dev/null 2>&1; then
    HAVE_TIMEOUT=1
fi
run_t() {
    t="$1"; shift
    if [ "$HAVE_TIMEOUT" = 1 ]; then
        timeout "$t" "$@"
    else
        "$@"
    fi
}
wpa_cmd() {
    case "$WPA" in
        wpa_cli)
            # Send via stdin so credentials (set_network psk) never appear in /proc/PID/cmdline
            printf '%s\n' "$*" | run_t 5 wpa_cli -p "$CTRL" -i wlan0 2>/dev/null | sed -n '/^Selected interface/d; /^> /s/^> //p; /^[^<>]/p'
            ;;
        *)
            printf '%s\n' "$*" | run_t 5 m6-wpa-ctrl-scan - 2>/dev/null | sed '1d'
            ;;
    esac
}
supp_ok() {
    [ -n "$WPA" ] && return 0
    if command -v m6-wpa-ctrl-scan >/dev/null 2>&1; then
        case "$(printf 'PING\n' | run_t 2 m6-wpa-ctrl-scan - 2>/dev/null)" in
            *PONG*) WPA=m6-wpa-ctrl-scan; return 0 ;;
        esac
    fi
    if command -v wpa_cli >/dev/null 2>&1; then
        case "$(printf 'PING\n' | run_t 2 wpa_cli -p "$CTRL" -i wlan0 2>/dev/null)" in
            *PONG*) WPA=wpa_cli; return 0 ;;
        esac
    fi
    return 1
}

dhcp_kick() {
    # Android ConnectivityService runs DHCP automatically on wlan0; only native
    # Linux boots run udhcpc directly.
    if [ -S /data/misc/wifi/sockets/wlan0 ] && ! [ -S /run/ws/wlan0 ]; then
        printf 'OK\n'
        return 0
    fi
    if command -v udhcpc >/dev/null 2>&1; then
        ( killall -USR2 udhcpc 2>/dev/null && killall -USR1 udhcpc 2>/dev/null ) || \
            ( run_t 10 udhcpc -i wlan0 -n -q >/dev/null 2>&1 & )
    fi
    printf 'OK\n'
}

reply_write() {
    # $1=id, body on stdin
    umask 027
    {
        printf 'id=%s\n' "$1"
        cat
    } > "$B/res/.reply.tmp.$$"
    chmod 0640 "$B/res/.reply.tmp.$$" 2>/dev/null || true
    [ "$(id -u 2>/dev/null || echo 1)" = 0 ] && chown 0:1023 "$B/res/.reply.tmp.$$" 2>/dev/null || true
    mv -f "$B/res/.reply.tmp.$$" "$B/res/reply"
}

sleep_short() {
    if command -v usleep >/dev/null 2>&1; then usleep 200000
    else sleep 0.2 2>/dev/null || sleep 1; fi
}

# wpa_cli status in the shape the player already parses, read from the
# framework instead of the supplicant socket.  One dumpsys, no parsing of
# anything the player must trust for safety.
fw_state() {
    d=$(dumpsys connectivity 2>/dev/null | grep 'NetworkAgentInfo' | grep 'type: WIFI' | head -1)
    [ -n "$d" ] || { printf 'wpa_state=DISCONNECTED\n'; return; }
    case "$d" in *CONNECTED/CONNECTED*) st=COMPLETED ;; *) st=DISCONNECTED ;; esac
    printf 'wpa_state=%s\n' "$st"
    ssid=$(printf %s "$d" | sed -n 's/.*extra: "\([^"]*\)".*/\1/p')
    [ -n "$ssid" ] && printf 'ssid=%s\n' "$ssid"
    # Take the first IPv4 in the LinkAddresses list: strip everything after the
    # closing bracket, then drop the leading IPv6 entry if one is there.
    la=$(printf %s "$d" | sed -n 's#.*LinkAddresses: \[\([^]]*\)\].*#\1#p' | tr ',' '\n' | grep -v ':' | head -1)
    ip=${la%%/*}
    [ -n "$ip" ] && printf 'ip_address=%s\n' "$ip"
    case "$d" in *VALIDATED*) printf 'internet=1\n' ;; *) printf 'internet=0\n' ;; esac
    case "$d" in *SignalStrength:*) rssi=$(printf %s "$d" | sed -n 's/.*SignalStrength: \(-*[0-9]*\).*/\1/p'); printf 'rssi=%s\n' "$rssi" ;; esac
}

# Saved networks, in the shape of wpa_cli list_networks: one line per network,
# "<id>\t<ssid>\t<flags>".  Read from the supplicant's own config and never the
# psk; the id is the block's own position, since Android writes no id= line.
# Uses sed, not awk: toybox here has no awk.
fw_networks() {
    sed -n 's/^[ \t]*ssid="\(.*\)"$/\1/p' /data/misc/wifi/wpa_supplicant.conf 2>/dev/null > "$B/.nets.$$" || return 0
    # `i` and `n` are pollutable here (the caller's environ leaks into a plain
    # assignment), so the counter is derived from the line number instead.
    m6wt_n=0
    while IFS= read -r m6wt_ssid; do
        m6wt_n=$((m6wt_n + 1))
        # %s, not %d: toybox printf mangles a small integer here (it printed
        # 12884901988 for 1 on the M6).
        printf '%s\t%s\t[SAVED]\n' "$m6wt_n" "$m6wt_ssid"
    done < "$B/.nets.$$"
    rm -f "$B/.nets.$$"
}

# Adaptive polling: fast 200 ms response during startup and 5 s after any
# request, 1 s sleep + periodic sweep when idle (avoids 10 forks/s idle load).
burst=25
sweep_tick=30
while :; do
    sweep_tick=$((sweep_tick + 1))
    if [ "$sweep_tick" -ge 30 ]; then
        sweep_tick=0
        # Sweep abandoned request dirs and incomplete .tmp.* staging dirs older than 60 s.
        now=$(date +%s)
        for d in "$B"/req/* "$B"/req/.tmp.*; do
            [ -d "$d" ] || continue
            t=$(stat -c %Y "$d" 2>/dev/null) || continue
            [ $((now - t)) -gt 60 ] && rm -rf "$d"
        done
    fi
    handled=0
    for p in "$B"/req/*; do
        [ -d "$p" ] || continue
        name=${p##*/}
        case "$name" in .*) continue ;; esac
        id=${name%%.*}
        op=${name#*.}
        case "$id" in ''|*[!0-9]*) continue ;; esac
        claim="$B/.claim.$id.$$"
        mv "$p" "$claim" 2>/dev/null || continue
        handled=1
        burst=25
        a2=$(arg "$claim/a2" 160)
        a3=$(arg "$claim/a3" 160)
        a4=$(arg "$claim/a4" 512)
        # Immediately wipe and remove credential staging files from disk before running wpa_cmd
        [ -f "$claim/a4" ] && [ ! -L "$claim/a4" ] && { dd if=/dev/zero of="$claim/a4" bs=1 count=512 conv=notrunc 2>/dev/null || true; : > "$claim/a4" 2>/dev/null; }
        rm -rf "$claim"
        valid=1
        case "$op" in
            status|scan|scan_results|list_networks|disconnect|reconnect|save_config|add_network|dhcp|radio_off|radio_on|ts_status|ts_enable|ts_disable|ts_login|ts_logout)
                set -- "$op" ;;
            ts_authkey)
                case "$a4" in
                    ''|*' '*|*'	'*) valid=0 ;;
                    *) [ "${#a4}" -le 256 ] && set -- "$op" || valid=0 ;;
                esac ;;
            select_network|remove_network)
                case "$a2" in ''|*[!0-9]*) valid=0 ;; *) set -- "$op" "$a2" ;; esac ;;
            enable_network)
                case "$a2" in all) set -- "$op" "$a2" ;; ''|*[!0-9]*) valid=0 ;; *) set -- "$op" "$a2" ;; esac ;;
            set)
                if [ "$a2" = update_config ] && [ "$a3" = 1 ]; then set -- set "$a2" "$a3"
                else valid=0; fi ;;
            set_network)
                case "$a2" in ''|*[!0-9]*) valid=0 ;; esac
                case "$a3" in ssid|psk|key_mgmt|scan_ssid) ;; *) valid=0 ;; esac
                [ -n "$a4" ] || valid=0
                [ "$valid" = 1 ] && set -- set_network "$a2" "$a3" "$a4" ;;
            *) valid=0 ;;
        esac
        if [ "$valid" != 1 ]; then
            printf 'FAIL\n' | reply_write "$id"
            continue
        fi
        case "$op" in
            ts_status|ts_enable|ts_disable|ts_login|ts_logout)
                TS_MGR="${M6_TS_MGR:-/usr/sbin/m6-tailscale}"
                if [ -x "$TS_MGR" ]; then
                    run_t 15 "$TS_MGR" "${op#ts_}" | reply_write "$id"
                else
                    printf 'FAIL\n' | reply_write "$id"
                fi ;;
            ts_authkey)
                TS_MGR="${M6_TS_MGR:-/usr/sbin/m6-tailscale}"
                if [ -x "$TS_MGR" ]; then
                    kp="$B/.tskey.$$"
                    ( umask 077; printf '%s\n' "$a4" > "$kp" )
                    run_t 20 "$TS_MGR" authkey "$kp" | reply_write "$id"
                    [ -f "$kp" ] && [ ! -L "$kp" ] && { dd if=/dev/zero of="$kp" bs=1 count=256 conv=notrunc 2>/dev/null || true; : > "$kp" 2>/dev/null || true; }
                    rm -f "$kp" 2>/dev/null || true
                else
                    printf 'FAIL\n' | reply_write "$id"
                fi ;;
            dhcp)
                dhcp_kick | reply_write "$id" ;;
            radio_off)
                if supp_ok; then wpa_cmd disconnect >/dev/null 2>&1 || true; fi
                if [ -z "${TEST_LOG:-}" ] && [ -d /sys/class/net/wlan0 ]; then
                    killall -KILL udhcpc 2>/dev/null || true
                    ip addr flush dev wlan0 2>/dev/null || true
                    ip link set wlan0 down 2>/dev/null || /sbin/ip link set wlan0 down 2>/dev/null || ifconfig wlan0 down 2>/dev/null || true
                    if [ ! -e /run/m6-dhcp.log ] && [ -f /run/tailscale/tailscaled.pid ] && [ -x "${M6_TS_MGR:-/usr/sbin/m6-tailscale}" ]; then
                        ("${M6_TS_MGR:-/usr/sbin/m6-tailscale}" wifi-down </dev/null >/dev/null 2>&1 &)
                    fi
                fi
                printf 'OK\n' | reply_write "$id" ;;
            radio_on)
                if [ -z "${TEST_LOG:-}" ] && [ -d /sys/class/net/wlan0 ]; then
                    ip link set wlan0 up 2>/dev/null || /sbin/ip link set wlan0 up 2>/dev/null || ifconfig wlan0 up 2>/dev/null || true
                    sleep_short
                fi
                if supp_ok; then
                    wpa_cmd enable_network all >/dev/null 2>&1 || true
                    wpa_cmd reconnect >/dev/null 2>&1 || true
                    if [ ! -e /run/m6-dhcp.log ]; then
                        dhcp_kick >/dev/null 2>&1 || true
                        [ -f /data/local/tailscale/enabled ] && [ -x "${M6_TS_MGR:-/usr/sbin/m6-tailscale}" ] && ("${M6_TS_MGR:-/usr/sbin/m6-tailscale}" wifi-up </dev/null >/dev/null 2>&1 &)
                    fi
                    printf 'OK\n' | reply_write "$id"
                else
                    printf 'FAIL\n' | reply_write "$id"
                fi ;;
            status)
                if supp_ok; then wpa_cmd "$@" | reply_write "$id"
                else fw_state | reply_write "$id"; fi ;;
            scan_results)
                if supp_ok; then wpa_cmd "$@" | reply_write "$id"
                else printf 'FAIL\n' | reply_write "$id"; fi ;;
            list_networks)
                if supp_ok; then wpa_cmd "$@" | reply_write "$id"
                else
                    {
                        printf 'network id / ssid / bssid / flags\n'
                        fw_networks
                    } | reply_write "$id"
                fi ;;
            *)
                if supp_ok; then wpa_cmd "$@" | reply_write "$id"
                else printf 'FAIL\n' | reply_write "$id"; fi ;;
        esac
        a2=""; a3=""; a4=""
    done
    if [ "$handled" = 0 ]; then
        if [ "$burst" -gt 0 ]; then
            burst=$((burst - 1))
            sleep_short
        else
            sleep 1
        fi
    fi
done