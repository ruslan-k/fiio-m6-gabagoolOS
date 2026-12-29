#!/bin/bash
# Host end-to-end test for FiiO M6 Tailscale integration:
#   1. Syntax check utils/m6-native/{m6-tailscale.sh,m6-wifi-broker.sh,m6-dhcp-service.sh}
#   2. Unit-test m6-tailscale.sh with fake tailscaled + tailscale CLI
#   3. Unit-test m6-wifi-broker.c Tailscale allowlist verbs & keyfile wipe
#   4. End-to-end sloppy_net.c test through a real HTTP CONNECT proxy:
#      - direct *.ts.net routed via proxy
#      - direct 100.64.0.0/10 routed via proxy
#      - .local automatic fallback to matching peer *.ts.net with Host rewrite
#      - negative mDNS cache avoids re-waiting on subsequent .local requests
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
PIDS=()
cleanup() {
    for p in "${PIDS[@]:-}"; do
        [ -n "$p" ] && kill "$p" 2>/dev/null || true
    done
    rm -rf "$TMP"
}
trap cleanup EXIT

sh -n "$ROOT/utils/m6-native/m6-tailscale.sh"
sh -n "$ROOT/utils/m6-native/m6-wifi-broker.sh"
sh -n "$ROOT/utils/m6-native/m6-dhcp-service.sh"

# ---- 2. Unit-test m6-tailscale.sh with fake binaries ----
mkdir -p "$TMP/ts-bin" "$TMP/ts-state" "$TMP/ts-run" "$TMP/ts-res"
cat > "$TMP/ts-bin/tailscaled" <<'SH'
#!/bin/sh
sock=""
for a in "$@"; do
    case "$a" in --socket=*) sock="${a#--socket=}" ;; esac
done
python3 -c '
import os, signal, socket, sys, time
p = sys.argv[1]
if os.path.exists(p): os.unlink(p)
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.bind(p); s.listen(1)
stop = False
def h(_a, _b):
    global stop; stop = True
signal.signal(signal.SIGTERM, h)
while not stop:
    time.sleep(0.05)
s.close()
if os.path.exists(p): os.unlink(p)
' "$sock"
SH
cat > "$TMP/ts-bin/tailscale" <<'SH'
#!/bin/sh
# Remove --socket=...
shift
cmd="${1:-}"
shift || true
case "$cmd" in
    status)
        if [ -f "${FAKE_TS_LOGGED_IN:-}" ]; then
            cat <<'JSON'
{
  "BackendState": "Running",
  "AuthURL": "",
  "TailscaleIPs": ["100.64.0.9"],
  "Self": {
    "DNSName": "fiio-m6.tail1234.ts.net.",
    "Online": true
  },
  "Peer": {
    "nodekey:abc": {
      "HostName": "korraos",
      "DNSName": "korraos.tail1234.ts.net.",
      "TailscaleIPs": ["100.64.0.42", "fd7a:115c::42"],
      "Online": true
    }
  }
}
JSON
        else
            cat <<'JSON'
{
  "BackendState": "NeedsLogin",
  "AuthURL": "",
  "TailscaleIPs": null,
  "Self": {
    "DNSName": "",
    "Online": false
  },
  "Peer": null
}
JSON
        fi
        ;;
    up)
        has_key=0
        for a in "$@"; do
            case "$a" in
                --auth-key=file:*)
                    kf="${a#--auth-key=file:}"
                    [ -s "$kf" ] || exit 1
                    has_key=1
                    ;;
            esac
        done
        if [ "$has_key" = 1 ]; then
            touch "$FAKE_TS_LOGGED_IN"
            exit 0
        fi
        echo "To authenticate, visit:"
        echo "	https://login.tailscale.com/a/test1234"
        sleep 2
        ;;
    logout)
        rm -f "$FAKE_TS_LOGGED_IN"
        ;;
esac
SH
chmod 0755 "$TMP/ts-bin/tailscaled" "$TMP/ts-bin/tailscale"

export M6_TS_STATE_DIR="$TMP/ts-state"
export M6_TS_RUN_DIR="$TMP/ts-run"
export M6_TS_STATUS_FILE="$TMP/ts-res/ts-status"
export M6_TS_DAEMON="$TMP/ts-bin/tailscaled"
export M6_TS_CLI="$TMP/ts-bin/tailscale"
export M6_TS_PROXY="127.0.0.1:11055"
export M6_TS_SKIP_NET_CHECK=1
export FAKE_TS_LOGGED_IN="$TMP/ts-state/.fake_logged_in"

out="$("$ROOT/utils/m6-native/m6-tailscale.sh" status)"
printf '%s\n' "$out" | grep -qx 'installed=1'
printf '%s\n' "$out" | grep -qx 'enabled=0'
printf '%s\n' "$out" | grep -qx 'state=Stopped'

out="$("$ROOT/utils/m6-native/m6-tailscale.sh" login)"
printf '%s\n' "$out" | grep -qx 'enabled=1'
printf '%s\n' "$out" | grep -qx 'running=1'
printf '%s\n' "$out" | grep -qx 'auth_url=https://login.tailscale.com/a/test1234'
[ -f "$M6_TS_STATE_DIR/enabled" ]

printf 'tskey-auth-dummy-123\n' > "$TMP/test.key"
out="$("$ROOT/utils/m6-native/m6-tailscale.sh" authkey "$TMP/test.key")"
[ ! -e "$TMP/test.key" ]
printf '%s\n' "$out" | grep -qx 'state=Running'
printf '%s\n' "$out" | grep -qx 'dns=fiio-m6.tail1234.ts.net'
printf '%s\n' "$out" | grep -qx 'ip=100.64.0.9'
printf '%s\n' "$out" | grep -qx $'peer=korraos\tkorraos.tail1234.ts.net\t100.64.0.42\t1'

"$ROOT/utils/m6-native/m6-tailscale.sh" wifi-down
[ -f "$M6_TS_STATE_DIR/enabled" ]
grep -qx 'running=0' "$M6_TS_STATUS_FILE"
"$ROOT/utils/m6-native/m6-tailscale.sh" wifi-up
grep -qx 'running=1' "$M6_TS_STATUS_FILE"
grep -qx 'state=Running' "$M6_TS_STATUS_FILE"

mkdir -p "$TMP/bad-bin"
printf '#!/bin/sh\nexit 126\n' > "$TMP/bad-bin/timeout"
chmod 0755 "$TMP/bad-bin/timeout"
out="$(PATH="$TMP/bad-bin:$PATH" "$ROOT/utils/m6-native/m6-tailscale.sh" status)"
printf '%s\n' "$out" | grep -qx 'state=Running'
printf '%s\n' "$out" | grep -qx 'online=1'
printf '%s\n' "$out" | grep -qx 'dns=fiio-m6.tail1234.ts.net'

out="$("$ROOT/utils/m6-native/m6-tailscale.sh" disable)"
[ ! -e "$M6_TS_STATE_DIR/enabled" ]
printf '%s\n' "$out" | grep -qx 'enabled=0'
printf '%s\n' "$out" | grep -qx 'running=0'

# Orphan daemon recovery: stale PID file pointing at a dead PID while an orphan
# tailscaled holds the socket must be adopted/recovered cleanly on wifi-up/status.
"$ROOT/utils/m6-native/m6-tailscale.sh" enable >/dev/null
REAL_PID="$(cat "$M6_TS_RUN_DIR/tailscaled.pid")"
[ -n "$REAL_PID" ] && kill -0 "$REAL_PID"
echo 999999 > "$M6_TS_RUN_DIR/tailscaled.pid"
out="$("$ROOT/utils/m6-native/m6-tailscale.sh" status)"
printf '%s\n' "$out" | grep -qx 'running=1'
[ "$(cat "$M6_TS_RUN_DIR/tailscaled.pid")" = "$REAL_PID" ]
out="$("$ROOT/utils/m6-native/m6-tailscale.sh" disable)"
printf '%s\n' "$out" | grep -qx 'running=0'
! kill -0 "$REAL_PID" 2>/dev/null
echo "m6-tailscale.sh OK"

# ---- 3. Unit-test m6-wifi-broker.c Tailscale verbs ----
gcc -O2 -Wall -Wextra -Werror "$ROOT/utils/m6-native/m6-wifi-broker.c" -o "$TMP/m6-wifi-broker"
cat > "$TMP/ts-stub" <<'SH'
#!/bin/sh
cmd="$1"
arg="${2:-}"
echo "$cmd" >> "$TS_STUB_LOG"
if [ "$cmd" = "authkey" ]; then
    [ -s "$arg" ] && echo "KEY_OK" >> "$TS_STUB_LOG"
    echo "state=Running"
else
    echo "state=Stub:$cmd"
fi
SH
chmod 0755 "$TMP/ts-stub"
mkdir -p "$TMP/ipc/req" "$TMP/ipc/res"
: > "$TMP/ts-stub.log"
M6_WIFI_IPC_DIR="$TMP/ipc" M6_TS_MGR="$TMP/ts-stub" TS_STUB_LOG="$TMP/ts-stub.log" "$TMP/m6-wifi-broker" &
BPID=$!
PIDS+=("$BPID")
python3 - "$TMP/ipc" "$TMP/ts-stub.log" <<'PY'
import os, shutil, sys, time
ipc, log = sys.argv[1], sys.argv[2]
def req(rid, op, a4=None):
    td = os.path.join(ipc, "req", f".tmp.{rid}")
    dd = os.path.join(ipc, "req", f"{rid}.{op}")
    os.makedirs(td, exist_ok=True)
    if a4 is not None:
        with open(os.path.join(td, "a4"), "w") as f: f.write(a4)
    os.rename(td, dd)
    rp = os.path.join(ipc, "res", "reply")
    for _ in range(100):
        if os.path.exists(rp):
            txt = open(rp).read()
            if txt.startswith(f"id={rid}\n"):
                return txt.split("\n", 1)[1]
        time.sleep(0.02)
    raise AssertionError(f"timeout waiting for {rid}.{op}")

assert "state=Stub:status" in req(1, "ts_status")
assert "state=Stub:enable" in req(2, "ts_enable")
assert "state=Running" in req(3, "ts_authkey", "tskey-auth-test-999")
assert "state=Stub:disable" in req(4, "ts_disable")
assert req(5, "ts_authkey", "bad key with spaces").strip() == "FAIL"
logged = open(log).read().splitlines()
assert logged == ["status", "enable", "authkey", "KEY_OK", "disable"], logged
assert not any(n.startswith(".tskey.") for n in os.listdir(ipc))
print("m6-wifi-broker ts verbs OK")
PY
kill "$BPID" 2>/dev/null || true
wait "$BPID" 2>/dev/null || true

# ---- 4. End-to-end sloppy_net.c HTTP CONNECT proxy & .local fallback ----
mkdir -p "$TMP/inc" "$TMP/card/.rockbox/gabagool"
: > "$TMP/inc/config.h"
sed 's#"/data/mnt/sd_0"#getenv("SL_NET_ROOT")#' "$ROOT/apps/sloppy/sloppy_net.c" > "$TMP/sloppy_net.c"

cat > "$TMP/proxy_test.py" <<'PY'
import select, socket, sys, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ready = sys.argv[1]
seen = {"connects": [], "hosts": []}
lock = threading.Lock()

class Up(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        with lock:
            seen["hosts"].append(self.headers.get("Host", ""))
        body = b'{"ok":true,"via":"tailscale"}'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

up = ThreadingHTTPServer(("127.0.0.1", 0), Up)
up_port = up.server_address[1]
threading.Thread(target=up.serve_forever, daemon=True).start()

psock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
psock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
psock.bind(("127.0.0.1", 0))
psock.listen(16)
p_port = psock.getsockname()[1]

def handle_proxy(cli):
    try:
        buf = b""
        while b"\r\n\r\n" not in buf:
            d = cli.recv(4096)
            if not d: return
            buf += d
        line = buf.split(b"\r\n", 1)[0].decode()
        method, target, _ = line.split(" ", 2)
        if method == "CONNECT":
            with lock:
                seen["connects"].append(target)
            rem = socket.create_connection(("127.0.0.1", up_port), timeout=5)
            cli.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
            while True:
                r, _, _ = select.select([cli, rem], [], [], 5)
                if not r: break
                for s in r:
                    data = s.recv(4096)
                    if not data: return
                    (rem if s is cli else cli).sendall(data)
            rem.close()
    finally:
        cli.close()

def serve_proxy():
    while True:
        try:
            c, _ = psock.accept()
            threading.Thread(target=handle_proxy, args=(c,), daemon=True).start()
        except OSError:
            break

threading.Thread(target=serve_proxy, daemon=True).start()

# Control HTTP server to inspect captured CONNECTs/Hosts
class Ctl(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        import json
        with lock:
            raw = json.dumps(seen).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

ctl = ThreadingHTTPServer(("127.0.0.1", 0), Ctl)
c_port = ctl.server_address[1]
with open(ready, "w") as f:
    f.write(f"{p_port} {up_port} {c_port}\n")
ctl.serve_forever()
PY

cat > "$TMP/ts_net_test.c" <<'EOF'
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sloppy_net.h"

void sl_log(const char *fmt, ...) { (void)fmt; }

struct buf { char data[4096]; size_t n; };
static bool sink_buf(void *ctx, const char *d, size_t n)
{
    struct buf *b = (struct buf *)ctx;
    if (b->n + n >= sizeof b->data) return false;
    memcpy(b->data + b->n, d, n);
    b->n += n;
    b->data[b->n] = '\0';
    return true;
}
static long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    int up_port = atoi(argv[1]), ctl_port = atoi(argv[2]);
    char url[256];
    struct buf b;
    struct sl_net_req r;

    /* 1. Direct *.ts.net via proxy (requires explicit allow_tailscale) */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://demo-nas.tail1234.ts.net:%d/status", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 5000; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) == 200);
    assert(strstr(b.data, "tailscale") != NULL);

    /* 2. Direct 100.64.0.0/10 via proxy (requires explicit allow_tailscale) */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://100.64.0.42:%d/status", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 5000; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) == 200);

    /* 3. .local fallback to matching peer *.ts.net (first call populates miss cache) */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://demo-nas.local:%d/status", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 5000; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) == 200);
    assert(strstr(b.data, "tailscale") != NULL);

    /* 4. Second .local call must hit negative mDNS cache (<500 ms) */
    long t0 = mono_ms();
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    r.method = "GET"; r.url = url; r.timeout_ms = 5000; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) == 200);
    long dt = mono_ms() - t0;
    fprintf(stderr, "second .local fallback dt=%ld ms\n", dt);
    assert(dt < 500);

    /* 5. Security: public_only or allow_tailscale=false must NEVER route through Tailscale proxy */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://100.64.0.42:%d/forbidden-public", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 1500; r.sink = sink_buf; r.ctx = &b;
    r.public_only = true; r.allow_tailscale = true;
    assert(sl_net_http_req(&r) <= 0);

    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://demo-nas.tail1234.ts.net:%d/forbidden-no-optin", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 1500; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = false;
    assert(sl_net_http_req(&r) <= 0);

    /* Security: self Tailscale IP/DNS must NOT be routed via proxy */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://100.64.0.9:%d/self-ip", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 1500; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) <= 0);

    /* Security: fake 100.64.x.y.evil.example must NOT match CGNAT IPv4 */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://100.64.0.42.evil.invalid:%d/x", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 1500; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) <= 0);

    /* Security: URL containing space / control characters must be rejected before CONNECT */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://demo-nas.tail1234.ts.net:%d/bad url", up_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 1500; r.sink = sink_buf; r.ctx = &b;
    r.allow_tailscale = true;
    assert(sl_net_http_req(&r) <= 0);

    /* 6. Inspect proxy observations */
    memset(&b, 0, sizeof b); memset(&r, 0, sizeof r);
    snprintf(url, sizeof url, "http://127.0.0.1:%d/seen", ctl_port);
    r.method = "GET"; r.url = url; r.timeout_ms = 5000; r.sink = sink_buf; r.ctx = &b;
    assert(sl_net_http_req(&r) == 200);
    fprintf(stderr, "SEEN: %s\n", b.data);
    char expect[128];
    snprintf(expect, sizeof expect, "demo-nas.tail1234.ts.net:%d", up_port);
    assert(strstr(b.data, expect) != NULL);
    snprintf(expect, sizeof expect, "100.64.0.42:%d", up_port);
    assert(strstr(b.data, expect) != NULL);
    /* .local rewritten to demo-nas.tail1234.ts.net:<port>; forbidden targets never proxied */
    assert(strstr(b.data, "demo-nas.local") == NULL);
    assert(strstr(b.data, "100.64.0.9") == NULL);
    assert(strstr(b.data, "evil.invalid") == NULL);

    printf("tailscale proxy + .local fallback + SSRF guard test OK\n");
    return 0;
}
EOF

if [ "$(uname)" = "Darwin" ]; then
    UNDEF="-Wl,-undefined,dynamic_lookup"
else
    UNDEF="-no-pie -fno-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy"
fi
${CC:-cc} -std=gnu99 -g -O1 -w -fsanitize=address,undefined -DSLOPPY_NET_TEST \
    -I"$TMP/inc" -I"$ROOT/apps/sloppy" \
    "$TMP/ts_net_test.c" "$TMP/sloppy_net.c" \
    -o "$TMP/ts_net_test" $UNDEF -lpthread -lm -ldl

python3 "$TMP/proxy_test.py" "$TMP/proxy.ports" &
PPID_MOCK=$!
PIDS+=("$PPID_MOCK")
for _ in $(seq 1 100); do
    [ -s "$TMP/proxy.ports" ] && break
    sleep 0.05
done
read -r PPORT UPORT CPORT < "$TMP/proxy.ports"
cat > "$TMP/ts-status-live" <<EOF
installed=1
enabled=1
running=1
state=Running
online=1
proxy=127.0.0.1:${PPORT}
hostname=fiio-m6
dns=fiio-m6.tail1234.ts.net
ip=100.64.0.9
auth_url=
peer=demo-nas	demo-nas.tail1234.ts.net	100.64.0.42	1
EOF
SL_NET_ROOT="$TMP/card" SL_TS_STATUS_FILE="$TMP/ts-status-live" "$TMP/ts_net_test" "$UPORT" "$CPORT"
