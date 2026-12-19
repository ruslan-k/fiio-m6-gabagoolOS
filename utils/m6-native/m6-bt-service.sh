#!/bin/sh
# Only one fixed, bounded H4 inquiry may be requested from the writable SD card.
# The helper takes no arguments: it writes its own constant snapshot path.
# Requests are read from the writable strip; snapshots go next to them, so the
# nearly-full root filesystem is never written to by this service.
set -u
req=${M6_BT_REQ-/run/m6-sd/.gabagoolos-m6/gabagool/m6-bt-scan.req}
reqs=${M6_BT_SNAPSHOTS-/run/m6-sd/.gabagoolos-m6/bt}

scan() {
    [ -f "$req" ] || return 2
    rm -f "$req" || return 3
    mkdir -p "$reqs" && /usr/sbin/m6-bt-snapshot >"$reqs/latest.txt" 2>&1
}

if [ "${1:-}" = --once ]; then scan; exit $?; fi
[ "$#" -eq 0 ] || exit 2

# Idle cost is dominated by wakeups: each iteration forks `[` and `sleep`.
# 10 s idle polling keeps request latency well under the 30 s radio cooldown
# while cutting idle wakeups 10x; a request is still bounded by the cooldown.
IDLE=${M6_BT_POLL_IDLE-10}
COOLDOWN=${M6_BT_POLL_COOLDOWN-30}
while :; do
    if [ -f "$req" ]; then
        scan; sleep "$COOLDOWN"       # Untrusted SD writers cannot spin the radio.
    else
        sleep "$IDLE"
    fi
done
