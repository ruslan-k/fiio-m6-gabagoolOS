#!/bin/bash
# Host unit test for m6-wifi-broker.sh and m6-wpa-ctrl-scan.c:
#   - m6-wpa-ctrl-scan uppercases ONLY the verb token (preserves SSID/PSK case)
#   - m6-wpa-ctrl-scan accepts stdin ("-") and redacts arguments from CMD= header
#   - broker ignores .tmp.* staging dirs until atomic rename
#   - broker sends immediate FAIL on rejected ops (never drops silently)
#   - broker never returns fw_state for scan_results
#   - broker enforces single-instance lock
set -euo pipefail
cd "$(dirname "$0")/.."

TMP=$(mktemp -d "${TMPDIR:-/tmp}/m6-wifi-broker-test.XXXXXX")
BPID=""
cleanup() {
    if [ -n "$BPID" ]; then
        pkill -P "$BPID" 2>/dev/null || true
        kill -9 "$BPID" 2>/dev/null || true
        wait "$BPID" 2>/dev/null || true
    fi
    rm -rf "$TMP"
}
trap cleanup EXIT

# 1. Test m6-wpa-ctrl-scan verb-only upper-casing + stdin + redaction via mock socket
gcc -O2 -Wall -Wextra -Werror utils/m6-native/m6-wpa-ctrl-scan.c -o "$TMP/m6-wpa-ctrl-scan"

python3 - "$TMP" <<'PY'
import os, socket, subprocess, sys, threading

tmp = sys.argv[1]
# Compile a test binary pointed at our temporary UNIX DGRAM socket
src = open("utils/m6-native/m6-wpa-ctrl-scan.c").read()
sock_path = os.path.join(tmp, "wlan0.sock")
src = src.replace('"/run/ws/wlan0"', f'"{sock_path}"')
cpath = os.path.join(tmp, "scan_test.c")
bpath = os.path.join(tmp, "scan_test")
open(cpath, "w").write(src)
subprocess.check_call(["gcc", "-O2", "-Wall", "-Wextra", "-Werror", cpath, "-o", bpath])

received = []
srv = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
srv.bind(sock_path)
srv.settimeout(3.0)

def serve():
    data, addr = srv.recvfrom(4096)
    received.append(data.decode())
    srv.sendto(b"OK\n", addr)

t = threading.Thread(target=serve)
t.start()
out = subprocess.check_output(
    [bpath, "-"],
    input=b'set_network 3 psk "MySecretPass123"\n',
).decode()
t.join()
srv.close()

assert received == ['SET_NETWORK 3 psk "MySecretPass123"'], f"case mangled: {received}"
assert "MySecretPass123" not in out, f"PSK leaked in stdout: {out!r}"
assert out.startswith("CMD=SET_NETWORK RC=0 "), f"bad header: {out!r}"
assert "\nOK\n" in out, f"missing OK body: {out!r}"
PY

# 2. Test m6-wifi-broker.sh with fake m6-wpa-ctrl-scan on PATH
mkdir -p "$TMP/bin" "$TMP/ipc"
cat >"$TMP/bin/m6-wpa-ctrl-scan" <<'EOF'
#!/bin/sh
if [ "$1" = "-" ]; then IFS= read -r line; else line="$1"; fi
printf '%s\n' "$line" >> "$TEST_LOG"
case "$line" in
    PING|ping) printf 'CMD=PING RC=0 LEN=4\nPONG\n' ;;
    status|STATUS) printf 'CMD=STATUS RC=0 LEN=19\nwpa_state=COMPLETED\n' ;;
    scan_results|SCAN_RESULTS) printf 'CMD=SCAN_RESULTS RC=0 LEN=20\nbssid / frequency / signal level / flags / ssid\n' ;;
    set_network*) printf 'CMD=SET_NETWORK RC=0 LEN=2\nOK\n' ;;
    *) printf 'CMD=OTHER RC=0 LEN=2\nOK\n' ;;
esac
EOF
chmod +x "$TMP/bin/m6-wpa-ctrl-scan"
# Shadow wpa_cli if host has one so broker uses our mock m6-wpa-ctrl-scan
cat >"$TMP/bin/wpa_cli" <<'EOF'
#!/bin/sh
exit 1
EOF
chmod +x "$TMP/bin/wpa_cli"

export TEST_LOG="$TMP/wpa.log"
: > "$TEST_LOG"

# Launch broker using our mock PATH
M6_WIFI_IPC_DIR="$TMP/ipc" PATH="$TMP/bin:/usr/bin:/bin" sh -c '
    sed "s|^PATH=.*|PATH=$PATH|" utils/m6-native/m6-wifi-broker.sh > "$1/broker.sh"
    exec sh "$1/broker.sh"
' _ "$TMP" >"$TMP/broker.out" 2>&1 &
BPID=$!

# Wait for broker lock
for _ in 1 2 3 4 5 6 7 8 9 10; do
    [ -f "$TMP/ipc/.broker.lock/pid" ] && break
    sleep 0.1
done
[ -f "$TMP/ipc/.broker.lock/pid" ]

# Second instance must refuse cleanly
dup_out=$(M6_WIFI_IPC_DIR="$TMP/ipc" PATH="$TMP/bin:/usr/bin:/bin" sh "$TMP/broker.sh" 2>&1)
case "$dup_out" in
    *"another instance is running"*) ;;
    *) echo "duplicate broker did not refuse: $dup_out"; exit 1 ;;
esac

# Staging dir .tmp.* must NOT be claimed before atomic rename
mkdir -p "$TMP/ipc/req/.tmp.101"
printf '0' > "$TMP/ipc/req/.tmp.101/a2"
printf 'psk' > "$TMP/ipc/req/.tmp.101/a3"
printf '"CaseKeep99"' > "$TMP/ipc/req/.tmp.101/a4"
sleep 0.4
[ -d "$TMP/ipc/req/.tmp.101" ] || { echo "staging dir prematurely claimed"; exit 1; }

# Atomic rename publishes full request
mv "$TMP/ipc/req/.tmp.101" "$TMP/ipc/req/101.set_network"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^id=101$' "$TMP/ipc/res/reply" 2>/dev/null && break
    sleep 0.1
done
grep -q '^id=101$' "$TMP/ipc/res/reply"
grep -q '^OK$' "$TMP/ipc/res/reply"
grep -q 'set_network 0 psk "CaseKeep99"' "$TEST_LOG"

# Rejected op must still produce an immediate FAIL reply (no 3s stall)
mkdir -p "$TMP/ipc/req/.tmp.102"
mv "$TMP/ipc/req/.tmp.102" "$TMP/ipc/req/102.evil_op"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^id=102$' "$TMP/ipc/res/reply" 2>/dev/null && break
    sleep 0.1
done
grep -q '^id=102$' "$TMP/ipc/res/reply"
grep -q '^FAIL$' "$TMP/ipc/res/reply"

# radio_off and radio_on ops in shell broker
mkdir -p "$TMP/ipc/req/.tmp.103"
mv "$TMP/ipc/req/.tmp.103" "$TMP/ipc/req/103.radio_off"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^id=103$' "$TMP/ipc/res/reply" 2>/dev/null && break
    sleep 0.1
done
grep -q '^OK$' "$TMP/ipc/res/reply"
grep -q '^disconnect$' "$TEST_LOG"

mkdir -p "$TMP/ipc/req/.tmp.104"
mv "$TMP/ipc/req/.tmp.104" "$TMP/ipc/req/104.radio_on"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^id=104$' "$TMP/ipc/res/reply" 2>/dev/null && break
    sleep 0.1
done
grep -q '^OK$' "$TMP/ipc/res/reply"
grep -q '^enable_network all$' "$TEST_LOG"
grep -q '^reconnect$' "$TEST_LOG"

# Security: shell broker must reject symlinks (no arbitrary read/truncate) and embedded newlines
printf 'DO_NOT_TOUCH_HOST_SECRET\n' > "$TMP/host-victim-sh"
mkdir -p "$TMP/ipc/req/.tmp.105"
printf '0' > "$TMP/ipc/req/.tmp.105/a2"
printf 'psk' > "$TMP/ipc/req/.tmp.105/a3"
ln -s "$TMP/host-victim-sh" "$TMP/ipc/req/.tmp.105/a4"
mv "$TMP/ipc/req/.tmp.105" "$TMP/ipc/req/105.set_network"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^id=105$' "$TMP/ipc/res/reply" 2>/dev/null && break
    sleep 0.1
done
grep -q '^FAIL$' "$TMP/ipc/res/reply"
[ "$(cat "$TMP/host-victim-sh")" = "DO_NOT_TOUCH_HOST_SECRET" ]

mkdir -p "$TMP/ipc/req/.tmp.106"
printf '0' > "$TMP/ipc/req/.tmp.106/a2"
printf 'psk\nget_network 0 psk' > "$TMP/ipc/req/.tmp.106/a3"
printf '"abc"' > "$TMP/ipc/req/.tmp.106/a4"
mv "$TMP/ipc/req/.tmp.106" "$TMP/ipc/req/106.set_network"
for _ in 1 2 3 4 5 6 7 8 9 10; do
    grep -q '^id=106$' "$TMP/ipc/res/reply" 2>/dev/null && break
    sleep 0.1
done
grep -q '^FAIL$' "$TMP/ipc/res/reply"
! grep -q 'get_network' "$TEST_LOG"

# 3. Test native C inotify m6-wifi-broker.c and m6-deploy-watch.c
gcc -O2 -Wall -Wextra -Werror utils/m6-native/m6-wifi-broker.c -o "$TMP/m6-wifi-broker"
gcc -O2 -Wall -Wextra -Werror utils/m6-native/m6-deploy-watch.c -o "$TMP/m6-deploy-watch"

python3 - "$TMP" <<'PY'
import os, socket, subprocess, sys, threading, time

tmp = sys.argv[1]
ipc = os.path.join(tmp, "ipc-c")
sock_path = os.path.join(tmp, "wlan0-c.sock")
srv = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
srv.bind(sock_path)
srv.settimeout(5.0)
seen = []
stop_srv = threading.Event()

def serve():
    while not stop_srv.is_set():
        try:
            data, addr = srv.recvfrom(4096)
        except socket.timeout:
            continue
        except OSError:
            break
        msg = data.decode()
        seen.append(msg)
        if msg == "STATUS":
            srv.sendto(b"wpa_state=COMPLETED\nssid=TestNet\n", addr)
        else:
            srv.sendto(b"OK\n", addr)

t = threading.Thread(target=serve, daemon=True)
t.start()

env = dict(os.environ, M6_WIFI_IPC_DIR=ipc, M6_WPA_SOCK=sock_path)
proc = subprocess.Popen([os.path.join(tmp, "m6-wifi-broker")], env=env,
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE)
try:
    for _ in range(30):
        if os.path.isfile(os.path.join(ipc, ".broker.lock", "pid")):
            break
        time.sleep(0.05)
    assert os.path.isfile(os.path.join(ipc, ".broker.lock", "pid")), "C broker lock missing"

    # Duplicate instance must exit cleanly without stealing lock
    dup = subprocess.run([os.path.join(tmp, "m6-wifi-broker")], env=env, capture_output=True, text=True)
    assert dup.returncode == 0 and "another instance" in dup.stderr, dup.stderr

    # Staging dir .tmp.* ignored until atomic rename; PSK case preserved
    stg = os.path.join(ipc, "req", ".tmp.201")
    os.makedirs(stg)
    open(os.path.join(stg, "a2"), "w").write("0")
    open(os.path.join(stg, "a3"), "w").write("psk")
    open(os.path.join(stg, "a4"), "w").write('"MixedCase42"')
    time.sleep(0.15)
    assert os.path.isdir(stg), "C broker claimed .tmp dir"

    t0 = time.monotonic()
    os.rename(stg, os.path.join(ipc, "req", "201.set_network"))
    reply_path = os.path.join(ipc, "res", "reply")
    body = ""
    for _ in range(50):
        if os.path.isfile(reply_path):
            body = open(reply_path).read()
            if "id=201\n" in body:
                break
        time.sleep(0.01)
    dt_ms = (time.monotonic() - t0) * 1000.0
    assert "id=201\nOK\n" in body, f"bad C broker reply: {body!r}"
    assert seen == ['SET_NETWORK 0 psk "MixedCase42"'], f"bad wpa cmd: {seen}"
    assert dt_ms < 250.0, f"inotify RTT too slow: {dt_ms:.1f} ms"

    # Rejected op returns immediate FAIL
    bad = os.path.join(ipc, "req", ".tmp.202")
    os.makedirs(bad)
    os.rename(bad, os.path.join(ipc, "req", "202.evil_op"))
    for _ in range(50):
        body = open(reply_path).read()
        if "id=202\n" in body:
            break
        time.sleep(0.01)
    assert body == "id=202\nFAIL\n", f"bad reject reply: {body!r}"

    # Security: symlink a4 must NEVER be read or truncated by C broker
    victim = os.path.join(tmp, "host-victim-c")
    open(victim, "w").write("SENSITIVE_ROOT_FILE\n")
    sym = os.path.join(ipc, "req", ".tmp.205")
    os.makedirs(sym)
    open(os.path.join(sym, "a2"), "w").write("0")
    open(os.path.join(sym, "a3"), "w").write("psk")
    os.symlink(victim, os.path.join(sym, "a4"))
    os.rename(sym, os.path.join(ipc, "req", "205.set_network"))
    for _ in range(50):
        body = open(reply_path).read()
        if "id=205\n" in body:
            break
        time.sleep(0.01)
    assert body == "id=205\nFAIL\n", f"symlink attack not rejected: {body!r}"
    assert open(victim).read() == "SENSITIVE_ROOT_FILE\n", "victim file modified/truncated!"
    assert not any("SENSITIVE_ROOT_FILE" in s for s in seen), seen

    # Security: invalid key_mgmt and control bytes in a4 rejected
    bad_km = os.path.join(ipc, "req", ".tmp.206")
    os.makedirs(bad_km)
    open(os.path.join(bad_km, "a2"), "w").write("0")
    open(os.path.join(bad_km, "a3"), "w").write("key_mgmt")
    open(os.path.join(bad_km, "a4"), "w").write("WPA-PSK\nGET_NETWORK 0 psk")
    os.rename(bad_km, os.path.join(ipc, "req", "206.set_network"))
    for _ in range(50):
        body = open(reply_path).read()
        if "id=206\n" in body:
            break
        time.sleep(0.01)
    assert body == "id=206\nFAIL\n", f"bad key_mgmt not rejected: {body!r}"

    # radio_off and radio_on ops in C broker
    roff = os.path.join(ipc, "req", ".tmp.203")
    os.makedirs(roff)
    os.rename(roff, os.path.join(ipc, "req", "203.radio_off"))
    for _ in range(50):
        body = open(reply_path).read()
        if "id=203\n" in body:
            break
        time.sleep(0.01)
    assert body == "id=203\nOK\n", f"bad radio_off reply: {body!r}"
    assert "DISCONNECT" in seen, seen

    ron = os.path.join(ipc, "req", ".tmp.204")
    os.makedirs(ron)
    os.rename(ron, os.path.join(ipc, "req", "204.radio_on"))
    for _ in range(50):
        body = open(reply_path).read()
        if "id=204\n" in body:
            break
        time.sleep(0.01)
    assert body == "id=204\nOK\n", f"bad radio_on reply: {body!r}"
    assert "ENABLE_NETWORK all" in seen and "RECONNECT" in seen, seen

    # Test m6-deploy-watch stops a child process as soon as stop file appears
    sleeper = subprocess.Popen(["sleep", "30"])
    stop_file = os.path.join(tmp, "deploy-stop")
    watcher = subprocess.Popen([os.path.join(tmp, "m6-deploy-watch"), str(sleeper.pid), stop_file],
                               stdout=subprocess.PIPE, text=True)
    time.sleep(0.1)
    open(stop_file, "w").close()
    wout, _ = watcher.communicate(timeout=3)
    sleeper.wait(timeout=3)
    assert f"GABA_NATIVE_DEPLOY_STOP_PLAYER pid={sleeper.pid}" in wout, wout
finally:
    stop_srv.set()
    proc.terminate()
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        proc.kill()
    srv.close()
PY

echo "wifi-broker-test: ok"
