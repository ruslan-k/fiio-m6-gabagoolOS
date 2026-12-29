#!/usr/bin/env python3
"""Generate an upstream-compatible GabagoolOS Last.fm keys.bin (GBK1 format).

Format read by apps/sloppy/sloppy_net.c (lfm_keys_load):
  - 4-byte magic: b"GBK1"
  - payload b"lastfm\\t<api_key>\\t<shared_secret>\\n" XOR-scrambled with
    xorshift32(seed=0x9e3779b9) (one step per byte, low 8 bits).

Examples:
  # From a text file copy-pasted from https://www.last.fm/api/accounts
  python3 utils/m6-hosted/make-keys.py --input last.fm.key --out keys.bin

  # From explicit credentials (avoid shell history by using --input or interactive mode)
  python3 utils/m6-hosted/make-keys.py --key <API_KEY> --secret <SHARED_SECRET> --out keys.bin

  # Interactive prompt (secret input hidden)
  python3 utils/m6-hosted/make-keys.py --out keys.bin

  # Verify an existing keys.bin without printing credentials
  python3 utils/m6-hosted/make-keys.py --verify keys.bin
"""
import argparse
import getpass
import os
import re
import sys

MAGIC = b"GBK1"
SEED = 0x9E3779B9
MAX_PART = 63
PLACEHOLDER_SUBS = ("your_", "paste_", "replace_", "placeholder", "changeme")


def xorshift_scramble(data: bytes) -> bytes:
    x = SEED
    out = bytearray(len(data))
    for i, b in enumerate(data):
        x = (x ^ ((x << 13) & 0xFFFFFFFF)) & 0xFFFFFFFF
        x = (x ^ (x >> 17)) & 0xFFFFFFFF
        x = (x ^ ((x << 5) & 0xFFFFFFFF)) & 0xFFFFFFFF
        out[i] = b ^ (x & 0xFF)
    return bytes(out)


def encode_keys(api_key: str, shared_secret: str) -> bytes:
    validate_token("API key", api_key)
    validate_token("Shared secret", shared_secret)
    payload = f"lastfm\t{api_key}\t{shared_secret}\n".encode("ascii")
    if len(MAGIC) + len(payload) > 199:
        raise ValueError("Combined key and secret exceed keys.bin buffer limit")
    return MAGIC + xorshift_scramble(payload)


def decode_keys(blob: bytes) -> tuple[str, str]:
    if len(blob) < 8 or blob[:4] != MAGIC:
        raise ValueError("Not a valid GBK1 keys.bin file")
    plain = xorshift_scramble(blob[4:]).decode("ascii", errors="strict")
    line = plain.splitlines()[0] if plain else ""
    parts = line.split("\t")
    if len(parts) != 3 or parts[0] != "lastfm":
        raise ValueError("GBK1 payload does not contain a valid Last.fm entry")
    validate_token("API key", parts[1])
    validate_token("Shared secret", parts[2])
    return parts[1], parts[2]


def validate_token(name: str, val: str) -> None:
    if len(val) < 16 or len(val) > MAX_PART:
        raise ValueError(f"{name} must be between 16 and {MAX_PART} characters")
    if not re.fullmatch(r"[0-9A-Za-z_-]+", val):
        raise ValueError(f"{name} contains invalid characters")
    low = val.lower()
    if any(p in low for p in PLACEHOLDER_SUBS):
        raise ValueError(f"{name} looks like a placeholder value")


def _clean_val(raw: str) -> str:
    val = raw.strip()
    for ch in ("#", ";"):
        if ch in val:
            val = val.split(ch, 1)[0].strip()
    if len(val) >= 2 and val[0] == val[-1] and val[0] in ("'", '"'):
        val = val[1:-1].strip()
    return val


def _norm_label(raw: str) -> str:
    return re.sub(r"[^a-z0-9]", "", raw.lower())


KEY_LABELS = {"apikey", "key", "lastfmapikey", "lastfmkey"}
SECRET_LABELS = {
    "sharedsecret", "apisecret", "secret",
    "lastfmsharedsecret", "lastfmapisecret", "lastfmsecret",
}
IGNORE_LABELS = {
    "applicationname", "appname", "registeredto",
    "account", "user", "username", "callbackurl", "homepage",
}


def parse_text_keyfile(text: str) -> tuple[str, str]:
    if text.startswith("\ufeff"):
        text = text[1:]
    api_key = ""
    shared_secret = ""
    bare: list[str] = []
    saw_label = False
    bare_overflow = False

    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line.startswith(("#", ";", "[")):
            continue
        sep_match = re.search(r"[=:\t]", line)
        label = ""
        val = ""
        if sep_match:
            idx = sep_match.start()
            label = _norm_label(line[:idx])
            val = line[idx + 1:]
        else:
            m = re.match(r"^(.*?)\s+(\S+)$", line)
            if m:
                cand = _norm_label(m.group(1))
                if cand in KEY_LABELS or cand in SECRET_LABELS or cand in IGNORE_LABELS:
                    label = cand
                    val = m.group(2)

        if label in KEY_LABELS:
            saw_label = True
            api_key = _clean_val(val)
        elif label in SECRET_LABELS:
            saw_label = True
            shared_secret = _clean_val(val)
        elif label in IGNORE_LABELS:
            saw_label = True
        elif not saw_label:
            v = _clean_val(line)
            if len(bare) < 2 and re.fullmatch(r"[0-9A-Za-z_-]{16,63}", v):
                bare.append(v)
            else:
                bare_overflow = True

    if api_key and shared_secret:
        validate_token("API key", api_key)
        validate_token("Shared secret", shared_secret)
        return api_key, shared_secret
    if not saw_label and not bare_overflow and len(bare) == 2:
        validate_token("API key", bare[0])
        validate_token("Shared secret", bare[1])
        return bare[0], bare[1]
    raise ValueError("Could not find both API key and Shared secret in input file")


def write_atomic(path: str, blob: bytes) -> None:
    parent = os.path.dirname(os.path.abspath(path))
    if parent:
        os.makedirs(parent, exist_ok=True)
    tmp = f"{path}.tmp.{os.getpid()}"
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(blob)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    except Exception:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Build or verify an upstream-compatible GabagoolOS Last.fm keys.bin (GBK1)."
    )
    ap.add_argument("--input", "-i", help="Plain-text file with API key & Shared secret (e.g. last.fm/api/accounts copy-paste, INI, or 2-line)")
    ap.add_argument("--key", "-k", help="Last.fm API key")
    ap.add_argument("--secret", "-s", help="Last.fm Shared secret")
    ap.add_argument("--out", "-o", default="keys.bin", help="Output keys.bin path (default: ./keys.bin)")
    ap.add_argument("--verify", help="Verify an existing keys.bin file without printing secrets")
    args = ap.parse_args()

    if args.verify:
        with open(args.verify, "rb") as f:
            blob = f.read()
        k, s = decode_keys(blob)
        print(f"OK: valid GBK1 keys.bin ({len(blob)} bytes, api_key={len(k)} chars, shared_secret={len(s)} chars)")
        return 0

    if args.input:
        with open(args.input, "r", encoding="utf-8") as f:
            api_key, shared_secret = parse_text_keyfile(f.read())
    elif args.key or args.secret:
        if not (args.key and args.secret):
            ap.error("--key and --secret must be provided together")
        api_key = args.key.strip()
        shared_secret = args.secret.strip()
    else:
        api_key = input("Last.fm API key: ").strip()
        shared_secret = getpass.getpass("Last.fm Shared secret: ").strip()

    blob = encode_keys(api_key, shared_secret)
    write_atomic(args.out, blob)
    print(f"Wrote {args.out} ({len(blob)} bytes, GBK1). Copy to /.gabagoolos-m6/gabagool/keys.bin on your FiiO M6 SD card.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
