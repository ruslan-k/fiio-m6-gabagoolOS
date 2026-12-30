#!/bin/sh
# m6-tailscale — Tailscale userspace-networking client manager for FiiO M6.
# Exposes a localhost HTTP CONNECT proxy (default 127.0.0.1:1055) reachable from
# the sandboxed player and publishes non-secret status + peer table atomically
# to /data/local/gabagool/wifi-ipc/res/ts-status (/run/wifi/res/ts-status inside
# the player sandbox).
set -eu

STATE_DIR="${M6_TS_STATE_DIR:-/data/local/tailscale}"
CONF="${STATE_DIR}/tailscale.conf"
ENABLED_MARK="${STATE_DIR}/enabled"
RUN_DIR="${M6_TS_RUN_DIR:-/run/tailscale}"
SOCK="${RUN_DIR}/tailscaled.sock"
PIDFILE="${RUN_DIR}/tailscaled.pid"
LOGFILE="${RUN_DIR}/tailscaled.log"
AUTHURL_FILE="${RUN_DIR}/auth-url"
UP_PIDFILE="${RUN_DIR}/up.pid"
UP_LOG="${RUN_DIR}/up.log"
STATUS_FILE="${M6_TS_STATUS_FILE:-/data/local/gabagool/wifi-ipc/res/ts-status}"
DAEMON="${M6_TS_DAEMON:-/usr/sbin/tailscaled}"
CLI="${M6_TS_CLI:-/usr/bin/tailscale}"
PROXY="${M6_TS_PROXY:-127.0.0.1:1055}"
IFACE="${M6_TS_IFACE:-wlan0}"
SELF_SCRIPT="$0"

ENABLED=0
HOSTNAME="fiio-m6"
MEM_LIMIT_MIB=28

valid_hostname() {
    h="$1"
    [ -n "$h" ] || return 1
    [ "${#h}" -le 63 ] || return 1
    case "$h" in
        -*|*-|*[!a-zA-Z0-9-]*) return 1 ;;
    esac
    return 0
}

load_cfg() {
    ENABLED=0
    HOSTNAME="fiio-m6"
    MEM_LIMIT_MIB=28
    if [ -f "$CONF" ] && [ ! -L "$CONF" ]; then
        while IFS='=' read -r k v || [ -n "$k" ]; do
            v="$(printf '%s' "$v" | tr -d '\r')"
            case "$k" in
                ENABLED)       ENABLED="$v" ;;
                HOSTNAME)      HOSTNAME="$v" ;;
                MEM_LIMIT_MIB) MEM_LIMIT_MIB="$v" ;;
            esac
        done < "$CONF"
    fi
    [ "$ENABLED" = "1" ] || ENABLED=0
    case "$MEM_LIMIT_MIB" in ''|*[!0-9]*) MEM_LIMIT_MIB=28 ;; esac
    [ "$MEM_LIMIT_MIB" -lt 20 ] && MEM_LIMIT_MIB=20
    [ "$MEM_LIMIT_MIB" -gt 64 ] && MEM_LIMIT_MIB=64
    valid_hostname "$HOSTNAME" || HOSTNAME="fiio-m6"
    return 0
}

save_cfg() {
    mkdir -p "$STATE_DIR"
    chmod 0700 "$STATE_DIR"
    umask 077
    cat > "${CONF}.tmp" <<EOF
ENABLED=${ENABLED}
HOSTNAME=${HOSTNAME}
MEM_LIMIT_MIB=${MEM_LIMIT_MIB}
EOF
    chmod 0600 "${CONF}.tmp"
    mv -f "${CONF}.tmp" "$CONF"
    if [ "$ENABLED" = "1" ]; then
        : > "$ENABLED_MARK"
        chmod 0644 "$ENABLED_MARK" 2>/dev/null || true
    else
        rm -f "$ENABLED_MARK" 2>/dev/null || true
    fi
    sync 2>/dev/null || true
}

is_installed() {
    [ -x "$DAEMON" ] && [ -x "$CLI" ]
}

is_running() {
    if [ -f "$PIDFILE" ]; then
        p="$(cat "$PIDFILE" 2>/dev/null || true)"
        case "$p" in
            ''|*[!0-9]*) ;;
            *)
                if kill -0 "$p" 2>/dev/null; then
                    return 0
                fi ;;
        esac
    fi
    # Recover pidfile if an orphan tailscaled for this statedir/socket is alive.
    op="$(find_orphan_daemons | head -n 1 || true)"
    if [ -n "$op" ] && kill -0 "$op" 2>/dev/null; then
        printf '%s\n' "$op" > "$PIDFILE" 2>/dev/null || true
        return 0
    fi
    return 1
}

net_is_up() {
    if [ "${M6_TS_SKIP_NET_CHECK:-0}" = "1" ]; then
        return 0
    fi
    if [ -r "/sys/class/net/${IFACE}/carrier" ]; then
        c=""
        read -r c < "/sys/class/net/${IFACE}/carrier" 2>/dev/null || c="0"
        [ "$c" = "1" ] || return 1
    fi
    ip -4 addr show dev "$IFACE" 2>/dev/null | grep -q 'inet ' || return 1
    return 0
}

pick_ca_file() {
    if [ -n "${M6_TS_CA_FILE:-}" ] && [ -r "$M6_TS_CA_FILE" ]; then
        printf '%s' "$M6_TS_CA_FILE"
        return 0
    fi
    if [ -r /etc/ssl/certs/ca-certificates.crt ]; then
        printf '%s' "/etc/ssl/certs/ca-certificates.crt"
        return 0
    fi
    printf ''
}

LOCK_DIR="${RUN_DIR}/.m6-tailscale.lock"
HAVE_LOCK=0

release_op_lock() {
    if [ "$HAVE_LOCK" = "1" ]; then
        rm -rf "$LOCK_DIR" 2>/dev/null || true
        HAVE_LOCK=0
    fi
}

take_op_lock() {
    mkdir -p "$RUN_DIR"
    chmod 0700 "$RUN_DIR" 2>/dev/null || true
    i=0
    while [ "$i" -lt 80 ]; do
        if mkdir "$LOCK_DIR" 2>/dev/null; then
            printf '%s\n' "$$" > "${LOCK_DIR}/pid" 2>/dev/null || true
            HAVE_LOCK=1
            trap 'release_op_lock' EXIT INT TERM
            return 0
        fi
        old=""
        read -r old < "${LOCK_DIR}/pid" 2>/dev/null || old=""
        case "$old" in
            ''|*[!0-9]*)
                if [ "$i" -ge 10 ]; then rm -rf "$LOCK_DIR" 2>/dev/null || true; fi ;;
            *)
                if ! kill -0 "$old" 2>/dev/null; then
                    rm -rf "$LOCK_DIR" 2>/dev/null || true
                fi ;;
        esac
        usleep 100000 2>/dev/null || sleep 1
        i=$((i + 1))
    done
    return 1
}

find_orphan_daemons() {
    # Filter by /proc/<pid>/comm via shell builtin `read` (0 forks per PID) so
    # scanning /proc never turns into an O(N) `tr` fork storm under load.
    dname="${DAEMON##*/}"
    if [ "${#dname}" -gt 15 ]; then
        d15="$(printf '%.15s' "$dname")"
    else
        d15="$dname"
    fi
    for p in /proc/[0-9]*; do
        pid="${p#/proc/}"
        [ "$pid" = "$$" ] && continue
        [ -r "$p/comm" ] || continue
        comm=""
        read -r comm < "$p/comm" 2>/dev/null || continue
        [ "$comm" = "$d15" ] || continue
        [ -r "$p/cmdline" ] || continue
        cmd="$({ tr '\0' ' ' < "$p/cmdline"; } 2>/dev/null || true)"
        case "$cmd" in
            *"--statedir=${STATE_DIR}"*"--socket=${SOCK}"*|*"--socket=${SOCK}"*"--statedir=${STATE_DIR}"*)
                printf '%s\n' "$pid" ;;
        esac
    done
}

kill_orphan_daemons() {
    orphans="$(find_orphan_daemons || true)"
    [ -n "$orphans" ] || return 0
    for op in $orphans; do
        kill "$op" 2>/dev/null || true
    done
    i=0
    while [ "$i" -lt 25 ]; do
        alive=0
        for op in $orphans; do
            kill -0 "$op" 2>/dev/null && alive=1
        done
        [ "$alive" = "0" ] && break
        usleep 100000 2>/dev/null || sleep 1
        i=$((i + 1))
    done
    for op in $orphans; do
        kill -9 "$op" 2>/dev/null || true
    done
}

HAVE_TIMEOUT=0
if timeout 1 true >/dev/null 2>&1; then
    HAVE_TIMEOUT=1
fi

run_with_timeout() {
    tmo="$1"
    shift
    if [ "$HAVE_TIMEOUT" = "1" ]; then
        timeout "$tmo" "$@"
        return $?
    fi
    "$@" &
    cmd_pid=$!
    (
        trap 'kill "$sp" 2>/dev/null || true; exit 0' TERM INT
        sleep "$tmo" &
        sp=$!
        wait "$sp" 2>/dev/null || exit 0
        kill "$cmd_pid" 2>/dev/null || true
        sleep 1
        kill -9 "$cmd_pid" 2>/dev/null || true
    ) </dev/null >/dev/null 2>&1 &
    killer_pid=$!
    rc=0
    wait "$cmd_pid" 2>/dev/null || rc=$?
    kill "$killer_pid" 2>/dev/null || true
    wait "$killer_pid" 2>/dev/null || true
    return "$rc"
}

run_ts() {
    run_with_timeout 6 "$CLI" --socket="$SOCK" "$@" 2>/dev/null
}

stop_up_helper() {
    if [ -f "$UP_PIDFILE" ]; then
        up="$(cat "$UP_PIDFILE" 2>/dev/null || true)"
        case "$up" in
            ''|*[!0-9]*) ;;
            *) kill "$up" 2>/dev/null || true ;;
        esac
        rm -f "$UP_PIDFILE" "$UP_LOG" 2>/dev/null || true
    fi
}

stop_daemon() {
    stop_up_helper
    if [ -f "$PIDFILE" ]; then
        p="$(cat "$PIDFILE" 2>/dev/null || true)"
        case "$p" in
            ''|*[!0-9]*) ;;
            *)
                if kill -0 "$p" 2>/dev/null; then
                    kill "$p" 2>/dev/null || true
                    i=0
                    while [ "$i" -lt 30 ] && kill -0 "$p" 2>/dev/null; do
                        usleep 100000 2>/dev/null || sleep 1
                        i=$((i + 1))
                    done
                    kill -9 "$p" 2>/dev/null || true
                fi ;;
        esac
    fi
    kill_orphan_daemons
    rm -f "$PIDFILE" "$SOCK" "$AUTHURL_FILE" 2>/dev/null || true
}

start_daemon() {
    load_cfg
    is_installed || return 1
    [ "$ENABLED" = "1" ] || return 1
    is_running && [ -S "$SOCK" ] && return 0
    if is_running; then
        stop_daemon
    fi
    if ! net_is_up; then
        return 1
    fi

    mkdir -p "$STATE_DIR" "$RUN_DIR"
    chmod 0700 "$STATE_DIR" "$RUN_DIR"
    rm -f "$SOCK" "$LOGFILE" 2>/dev/null || true

    ca="$(pick_ca_file)"
    HOME="$STATE_DIR" \
    SSL_CERT_FILE="$ca" \
    TS_NO_LOGS_NO_SUPPORT=true \
    GOMEMLIMIT="${MEM_LIMIT_MIB}MiB" \
    GOGC=50 \
    GOMAXPROCS=1 \
    "$DAEMON" \
        --tun=userspace-networking \
        --statedir="$STATE_DIR" \
        --socket="$SOCK" \
        --no-logs-no-support \
        --port=0 \
        --outbound-http-proxy-listen="$PROXY" \
        </dev/null >"$LOGFILE" 2>&1 &
    echo $! > "$PIDFILE"

    i=0
    while [ "$i" -lt 40 ] && [ ! -S "$SOCK" ]; do
        if ! is_running; then
            rm -f "$PIDFILE" 2>/dev/null || true
            return 1
        fi
        usleep 200000 2>/dev/null || sleep 1
        i=$((i + 1))
    done
    [ -S "$SOCK" ]
}

parse_ts_status() {
    awk '
    BEGIN {
        in_self=0; in_peers=0; in_tsips=0; self_depth=0; peers_depth=0; peer_in_ips=0;
        backend=""; auth_url=""; dns=""; ipv4=""; online="0";
        p_host=""; p_dns=""; p_ip=""; p_on="0";
    }
    function clean(s) {
        gsub(/[\t\r\n]/, " ", s);
        return s;
    }
    function strval(line,    s) {
        s = line;
        sub(/^[^:]*:[ \t]*"/, "", s);
        sub(/",?[ \t]*$/, "", s);
        return clean(s);
    }
    function flush_peer() {
        if (p_host != "" || p_dns != "" || p_ip != "") {
            if (p_host == "" && p_dns != "") {
                p_host = p_dns;
                sub(/\..*$/, "", p_host);
            }
            printf "PEER=%s\t%s\t%s\t%s\n", p_host, p_dns, p_ip, p_on;
        }
        p_host=""; p_dns=""; p_ip=""; p_on="0"; peer_in_ips=0;
    }
    function first_ipv4(line,    t) {
        if (match(line, /[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+/)) return substr(line, RSTART, RLENGTH);
        return "";
    }
    {
        line=$0;
        if (in_self == 0 && in_peers == 0) {
            if (line ~ /"BackendState"[ \t]*:/) backend = strval(line);
            else if (line ~ /"AuthURL"[ \t]*:/) auth_url = strval(line);
            else if (line ~ /"TailscaleIPs"[ \t]*:[ \t]*\[/) {
                if (ipv4 == "") ipv4 = first_ipv4(line);
                if (line !~ /\]/) in_tsips = 1;
                next;
            }
            else if (in_tsips) {
                if (ipv4 == "") ipv4 = first_ipv4(line);
                if (line ~ /\]/) in_tsips = 0;
                next;
            }
            else if (line ~ /"Self"[ \t]*:[ \t]*\{/) { in_self = 1; self_depth = 1; next; }
            else if (line ~ /"Peer"[ \t]*:[ \t]*\{/) { in_peers = 1; peers_depth = 1; next; }
        } else if (in_self) {
            o = gsub(/\{/, "{", line); c = gsub(/\}/, "}", line);
            if (self_depth == 1) {
                if ($0 ~ /"DNSName"[ \t]*:/) { dns = strval($0); sub(/\.$/, "", dns); }
                else if ($0 ~ /"Online"[ \t]*:[ \t]*true/) online = "1";
            }
            self_depth += o - c;
            if (self_depth <= 0) in_self = 0;
        } else if (in_peers) {
            tmp = $0;
            o = gsub(/\{/, "{", tmp); c = gsub(/\}/, "}", tmp);
            if (peers_depth == 2) {
                if ($0 ~ /"HostName"[ \t]*:/) p_host = strval($0);
                else if ($0 ~ /"DNSName"[ \t]*:/) { p_dns = strval($0); sub(/\.$/, "", p_dns); }
                else if ($0 ~ /"Online"[ \t]*:[ \t]*true/) p_on = "1";
                else if ($0 ~ /"TailscaleIPs"[ \t]*:[ \t]*\[/) {
                    if (p_ip == "") p_ip = first_ipv4($0);
                    if ($0 !~ /\]/) peer_in_ips = 1;
                }
                else if (peer_in_ips) {
                    if (p_ip == "") p_ip = first_ipv4($0);
                    if ($0 ~ /\]/) peer_in_ips = 0;
                }
            }
            peers_depth += o - c;
            if (peers_depth == 1 && c > 0) flush_peer();
            if (peers_depth <= 0) { flush_peer(); in_peers = 0; }
        }
    }
    END {
        printf "TS_BACKEND=%s\n", backend;
        printf "TS_AUTH_URL=%s\n", auth_url;
        printf "TS_DNS=%s\n", dns;
        printf "TS_IPV4=%s\n", ipv4;
        printf "TS_ONLINE=%s\n", online;
    }'
}

write_status() {
    load_cfg
    inst=0; is_installed && inst=1
    run=0; is_running && run=1
    ts_state="Stopped"
    ts_online=0
    ts_dns=""
    ts_ip=""
    ts_auth=""
    peers_tmp="${RUN_DIR}/.peers.$$"
    mkdir -p "$RUN_DIR"
    : > "$peers_tmp"

    if [ "$inst" = "1" ] && [ "$run" = "1" ] && [ -S "$SOCK" ]; then
        st_json="$(run_ts status --json || true)"
        if [ -n "$st_json" ]; then
            while IFS='=' read -r k v; do
                case "$k" in
                    TS_BACKEND)  [ -n "$v" ] && ts_state="$v" ;;
                    TS_AUTH_URL) ts_auth="$v" ;;
                    TS_DNS)      ts_dns="$v" ;;
                    TS_IPV4)     ts_ip="$v" ;;
                    TS_ONLINE)   ts_online="$v" ;;
                    PEER)        printf 'peer=%s\n' "$v" >> "$peers_tmp" ;;
                esac
            done <<EOF
$(printf '%s\n' "$st_json" | parse_ts_status)
EOF
        else
            ts_state="Starting"
        fi
        if [ "$ts_state" = "Running" ]; then
            rm -f "$AUTHURL_FILE" 2>/dev/null || true
            ts_auth=""
        elif [ -z "$ts_auth" ] && [ -f "$AUTHURL_FILE" ]; then
            ts_auth="$(cat "$AUTHURL_FILE" 2>/dev/null || true)"
        fi
    elif [ "$inst" = "1" ] && [ "$ENABLED" = "1" ]; then
        ts_state="Waiting"
    fi

    sdir="$(dirname "$STATUS_FILE")"
    mkdir -p "$sdir"
    umask 027
    st_tmp="${STATUS_FILE}.tmp.$$"
    {
        printf 'installed=%s\n' "$inst"
        printf 'enabled=%s\n' "$ENABLED"
        printf 'running=%s\n' "$run"
        printf 'state=%s\n' "$ts_state"
        printf 'online=%s\n' "$ts_online"
        printf 'proxy=%s\n' "$PROXY"
        printf 'hostname=%s\n' "$HOSTNAME"
        printf 'dns=%s\n' "$ts_dns"
        printf 'ip=%s\n' "$ts_ip"
        printf 'auth_url=%s\n' "$ts_auth"
        cat "$peers_tmp"
    } > "$st_tmp"
    rm -f "$peers_tmp"
    chmod 0640 "$st_tmp"
    [ "$(id -u 2>/dev/null || echo 1)" = "0" ] && chown 0:1023 "$st_tmp" 2>/dev/null || true
    mv -f "$st_tmp" "$STATUS_FILE"
    cat "$STATUS_FILE"
}

cmd_enable() {
    load_cfg
    if ! is_installed; then
        write_status
        return 0
    fi
    ENABLED=1
    save_cfg
    start_daemon || true
    write_status
}

cmd_disable() {
    load_cfg
    ENABLED=0
    save_cfg
    stop_daemon
    write_status
}

cmd_login() {
    load_cfg
    if ! is_installed; then
        write_status
        return 0
    fi
    ENABLED=1
    save_cfg
    if ! start_daemon; then
        write_status
        return 0
    fi
    stop_up_helper
    rm -f "$AUTHURL_FILE" "$UP_LOG" 2>/dev/null || true
    (
        run_with_timeout 180 "$CLI" --socket="$SOCK" up --hostname="$HOSTNAME" --accept-dns=false --reset >"$UP_LOG" 2>&1 || true
        "$SELF_SCRIPT" status >/dev/null 2>&1 || true
        rm -f "$UP_PIDFILE" "$UP_LOG" 2>/dev/null || true
    ) </dev/null >/dev/null 2>&1 &
    echo $! > "$UP_PIDFILE"

    i=0
    while [ "$i" -lt 15 ]; do
        usleep 400000 2>/dev/null || sleep 1
        if [ -f "$UP_LOG" ]; then
            u="$(grep -oE 'https://login\.tailscale\.com/[^[:space:]]+' "$UP_LOG" 2>/dev/null | head -n 1 || true)"
            if [ -n "$u" ]; then
                umask 077
                printf '%s' "$u" > "$AUTHURL_FILE"
                break
            fi
        fi
        st="$(run_ts status --json || true)"
        if printf '%s' "$st" | grep -q '"BackendState"[[:space:]]*:[[:space:]]*"Running"'; then
            break
        fi
        i=$((i + 1))
    done
    write_status
}

cmd_authkey() {
    keyfile="${1:-}"
    if [ -z "$keyfile" ] || [ ! -f "$keyfile" ]; then
        write_status
        return 1
    fi
    key="$(tr -d '\r\n ' < "$keyfile" 2>/dev/null || true)"
    if [ -z "$key" ] || [ "${#key}" -gt 256 ]; then
        : > "$keyfile" 2>/dev/null || true
        rm -f "$keyfile" 2>/dev/null || true
        write_status
        return 1
    fi
    load_cfg
    if ! is_installed; then
        : > "$keyfile" 2>/dev/null || true
        rm -f "$keyfile" 2>/dev/null || true
        write_status
        return 1
    fi
    ENABLED=1
    save_cfg
    if ! start_daemon; then
        : > "$keyfile" 2>/dev/null || true
        rm -f "$keyfile" 2>/dev/null || true
        write_status
        return 1
    fi
    stop_up_helper
    rm -f "$AUTHURL_FILE" 2>/dev/null || true
    rc=0
    run_with_timeout 18 "$CLI" --socket="$SOCK" up --hostname="$HOSTNAME" --auth-key="file:${keyfile}" --accept-dns=false --reset >/dev/null 2>&1 || rc=$?
    : > "$keyfile" 2>/dev/null || true
    rm -f "$keyfile" 2>/dev/null || true
    write_status
    return "$rc"
}

cmd_logout() {
    load_cfg
    stop_up_helper
    if is_installed && is_running && [ -S "$SOCK" ]; then
        run_ts logout >/dev/null 2>&1 || true
    fi
    ENABLED=0
    save_cfg
    stop_daemon
    rm -f "${STATE_DIR}/tailscaled.state" 2>/dev/null || true
    write_status
}

cmd_wifi_up() {
    load_cfg
    [ "$ENABLED" = "1" ] || exit 0
    is_installed || exit 0
    start_daemon || true
    write_status >/dev/null 2>&1 || true
}

cmd_wifi_down() {
    stop_daemon
    write_status >/dev/null 2>&1 || true
}

case "${1:-status}" in
    status)    write_status ;;
    enable)    take_op_lock && cmd_enable ;;
    disable)   take_op_lock && cmd_disable ;;
    login)     take_op_lock && cmd_login ;;
    authkey)   shift; take_op_lock && cmd_authkey "${1:-}" ;;
    logout)    take_op_lock && cmd_logout ;;
    wifi-up)   take_op_lock && cmd_wifi_up ;;
    wifi-down) take_op_lock && cmd_wifi_down ;;
    *)         echo "Usage: $0 {status|enable|disable|login|authkey <file>|logout|wifi-up|wifi-down}" >&2; exit 2 ;;
esac
