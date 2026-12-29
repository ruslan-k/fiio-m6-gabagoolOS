#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/m6-scrobble-test.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

if [ "$(uname)" = "Darwin" ]; then
    UNDEF="-Wl,-undefined,dynamic_lookup"
else
    UNDEF="-no-pie -fno-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy"
fi

"${CC:-cc}" -std=gnu99 -D_GNU_SOURCE -O1 -g -w -fsanitize=address,undefined \
    -DSLOPPY_NET_TEST \
    -I"$ROOT/apps/sloppy" -I"$ROOT/apps/sloppy/tests/stubs" \
    "$ROOT/apps/sloppy/tests/scrobble_test.c" \
    $UNDEF -lpthread -lm -ldl -o "$TMP/scrobble_test"

"$TMP/scrobble_test"

# Verify make-keys.py produces exact upstream GBK1 format from copy-paste, INI, 2-line, and CLI args
python3 - "$ROOT/utils/m6-hosted/make-keys.py" "$TMP" <<'PY'
import importlib.util, os, subprocess, sys

script, tmp = sys.argv[1], sys.argv[2]
spec = importlib.util.spec_from_file_location("make_keys", script)
mk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mk)

k = "0123456789abcdef0123456789abcdef"
s = "fedcba9876543210fedcba9876543210"
samples = [
    f"Application name\tgabagoolos\nAPI key\t{k}\nShared secret\t{s}\nRegistered to\tuser\n",
    f"\ufeff[lastfm]\r\napi_key = \"{k}\" # note\r\nshared_secret = '{s}'\r\n",
    f"# two-line\n{k}\n{s}\n",
]
for i, text in enumerate(samples):
    in_p = os.path.join(tmp, f"in{i}.key")
    out_p = os.path.join(tmp, f"keys{i}.bin")
    with open(in_p, "w", encoding="utf-8") as f:
        f.write(text)
    subprocess.run([sys.executable, script, "--input", in_p, "--out", out_p], check=True)
    subprocess.run([sys.executable, script, "--verify", out_p], check=True)
    blob = open(out_p, "rb").read()
    assert blob[:4] == b"GBK1" and k.encode() not in blob and s.encode() not in blob
    assert mk.decode_keys(blob) == (k, s)

out_cli = os.path.join(tmp, "keys_cli.bin")
subprocess.run([sys.executable, script, "--key", k, "--secret", s, "--out", out_cli], check=True)
assert open(out_cli, "rb").read() == open(os.path.join(tmp, "keys0.bin"), "rb").read()

# Placeholders and short tokens must be rejected
for bad in (
    "API key\tYOUR_API_KEY_HERE_1234\nShared secret\tYOUR_SECRET_HERE_5678\n",
    "API key\tshort\nShared secret\tshort\n",
):
    bad_p = os.path.join(tmp, "bad.key")
    open(bad_p, "w").write(bad)
    r = subprocess.run([sys.executable, script, "--input", bad_p, "--out", os.path.join(tmp, "bad.bin")], capture_output=True)
    assert r.returncode != 0

print("PASS: make-keys.py GBK1 encoder/verifier and input parsers")
PY
