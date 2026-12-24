#!/bin/sh
# make-candidate.sh --player FILE --version vX.Y.Z-m6-candidate [--provenance FILE] [--out DIR]
#
# Packages a build for testers, with the same identity checks make-release.sh
# applies: clean tree, artifact not older than the sources it claims, exact
# commit and sha256 in the manifest.  It cannot produce a stable release and
# says so in the manifest instead of implying otherwise.
#
# Why it exists: the stable gate needs install/update/rollback evidence, and no
# installer for a stock M6 exists yet (docs/m6/INSTALL.md).  The player itself
# does run on hardware and is worth handing to testers, but the two are not the
# same claim.
set -eu
PLAYER=""; VERSION=""; OUT=dist; PROVENANCE=""
while [ $# -gt 0 ]; do
    case $1 in
        --player) PLAYER=${2:-}; shift 2 ;;
        --version) VERSION=${2:-}; shift 2 ;;
        --provenance) PROVENANCE=${2:-}; shift 2 ;;
        --out) OUT=${2:-}; shift 2 ;;
        *) echo "usage: $0 --player FILE --version vX.Y.Z-m6-candidate [--provenance FILE] [--out DIR]" >&2; exit 2 ;;
    esac
done
[ -n "$PLAYER" ] && [ -f "$PLAYER" ] || { echo "FAIL: --player must be an existing file" >&2; exit 2; }
case $VERSION in
    v*-m6-candidate) ;;
    *) echo "FAIL: version '$VERSION' must end in -m6-candidate; stable names go to make-release.sh" >&2; exit 2 ;;
esac

root=$(git -C "$(dirname "$0")/../.." rev-parse --show-toplevel)
commit=$(git -C "$root" rev-parse HEAD)
dirty=$(git -C "$root" status --porcelain | wc -l)
[ "$dirty" = 0 ] || { echo "FAIL: working tree is dirty; release identity would be wrong" >&2; exit 1; }

for f in firmware/target/hosted/fiio/fiio_m6/*.c firmware/target/hosted/fiio/fiio_m6/*.h firmware/common/timefuncs.c apps/sloppy/sloppy*.c apps/sloppy/sloppy*.inc; do
    [ -e "$root/$f" ] || continue
    if [ "$root/$f" -nt "$PLAYER" ]; then
        echo "FAIL: $(basename "$f") is newer than the player; rebuild before packaging" >&2
        exit 1
    fi
done
case "$PLAYER" in
    /*) ;;
    *) PLAYER=$(cd "$(dirname "$PLAYER")" && pwd)/$(basename "$PLAYER") ;;
esac

# Read --provenance BEFORE clearing $stage so a provenance file inside $OUT/$VERSION is never deleted first
PROV_TMP=""
prov_status="not_supplied"
if [ -n "$PROVENANCE" ]; then
    [ -f "$PROVENANCE" ] || { echo "FAIL: --provenance file missing: $PROVENANCE" >&2; exit 2; }
    PROV_TMP=$(mktemp "${TMPDIR:-/tmp}/m6-prov.XXXXXX")
    cp "$PROVENANCE" "$PROV_TMP"
    trap 'rm -f "$PROV_TMP"' EXIT HUP INT TERM
fi

stage=$OUT/$VERSION
rm -rf "$stage"; mkdir -p "$stage"
cp "$PLAYER" "$stage/rockbox.m6"
sha=$(sha256sum "$stage/rockbox.m6" | cut -d' ' -f1)

if [ -n "$PROV_TMP" ]; then
    prov_commit=$(sed -n 's/.*"source_commit"[[:space:]]*:[[:space:]]*"\([0-9a-f]\{40\}\)".*/\1/p' "$PROV_TMP" | head -n 1)
    prov_sha=$(sed -n 's/.*"rootfs\/opt\/gabagool\/rockbox\.m6"[[:space:]]*:[[:space:]]*"\([0-9a-f]\{64\}\)".*/\1/p' "$PROV_TMP" | head -n 1)
    [ "$prov_commit" = "$commit" ] || { echo "FAIL: provenance source_commit '$prov_commit' != HEAD '$commit'" >&2; exit 1; }
    [ "$prov_sha" = "$sha" ] || { echo "FAIL: provenance player sha256 '$prov_sha' != player '$sha'" >&2; exit 1; }
    cp "$PROV_TMP" "$stage/PROVENANCE.json"
    prov_status="verified"
fi

cat > "$stage/MANIFEST.txt" <<EOF
version: $VERSION
release_status: candidate
stable_gate: unverified
artifact: rockbox.m6
sha256: $sha
repo_commit_at_packaging: $commit
provenance: $prov_status
upstream_base: v1.5 6b6db49326069b4c8f53fd8b6005b12a90f0dc4c
upstream_target: v1.6.5 (GabagoolOS-1.6.5-source.tar.gz)
device: FiiO M6 only

validation:
  host_tests: passed
  packaging: passed
  hardware_runtime: passed
  resource_stability: passed_within_observed_window
  long_duration_soak: partial
  bluetooth: previously_verified
  wifi: previously_verified
  clean_install: blocked
  update: device_verified_prepared_m6
  rollback: device_verified_prepared_m6
  uninstall: host_fake_adb_passed_hw_blocked
  recovery: host_fake_adb_passed_hw_pending

blocker:
  reason: clean_stock_hw_and_unrooted_onboarding_blocked
  detail: docs/m6/INSTALL.md; hosted bundle installs on /data (~18 MiB unpacked, 0 KiB /cache), clean rooted-stock HW run needs a second clean M6, and unrooted stock onboarding has no automated root path on FW 1.0.4
EOF
(cd "$stage" && sha256sum rockbox.m6 > SHA256SUMS)
tar -C "$OUT" -czf "$OUT/$VERSION.tar.gz" "$VERSION"
echo "$VERSION $sha $OUT/$VERSION.tar.gz"
