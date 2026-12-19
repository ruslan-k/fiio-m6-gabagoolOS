#!/bin/sh
# The test channel must run every command a host writes, including a burst the
# player is still polling through.  A lost command is a wrong answer from the
# only way an agent can drive the M6, so this asserts each verb's effect, not
# just that the player is alive.
#
#   tests/run-device-transport-test.sh [serial]
# Requires: candidate deployed, a card mounted at $CARD that holds one track
# longer than this script runs (the 5 s synth image ends mid-checks).
# exit 77 = no device or no card.
set -u
serial=${1:-0000048df47627d4}
CARD=${CARD:-/data/local/tmp/long}
# The card must hold one track longer than this script runs; the 5 s synth
# image ends before the pause/seek checks can run.
TRACK=${TRACK:-t7-alac.flac}
PLAYIDX=${PLAYIDX:-0}   # the card's index of TRACK in the library
LOG=/data/m6-candidate-data/rb/gabagool/sloppy.log
CMD=/data/m6-candidate-data/rb/gabagool/cmd
ADB="adb -s $serial"

$ADB get-state >/dev/null 2>&1 || { echo "transport-test: no device $serial"; exit 77; }
$ADB shell "su -c 'grep -q \" $CARD \" /proc/mounts'" >/dev/null 2>&1 \
    || { echo "transport-test: $CARD is not mounted"; exit 77; }

# Only this port's player; the bracket keeps the pattern from matching itself.
for p in $($ADB shell "su -c \"pgrep -f 'opt/gabagool/rockbox[.]m6[.]candidate'\"" 2>/dev/null); do
    $ADB shell "su -c 'kill -9 $p'" >/dev/null 2>&1
done
sleep 1   # pgrep still lists the corpse until its parent reaps it
# A previous log makes the waits below lie and replays an old command, so both
# go before the player starts.
$ADB shell "su -c 'rm -f /data/m6-session.lock $LOG $CMD'" >/dev/null 2>&1

$ADB shell "su -c 'nohup /data/local/tmp/l6 --player=opt/gabagool/rockbox.m6.candidate --card=$CARD --timeout=150 >/dev/null 2>&1 &'"
i=0
while [ $i -lt 30 ]; do
    $ADB shell "su -c 'test -f $LOG'" >/dev/null 2>&1 && break
    i=$((i + 1)); sleep 1
done
$ADB shell "su -c 'test -f $LOG'" >/dev/null 2>&1 || { echo "transport-test: player never logged"; exit 1; }

# The library scan owns the main thread for ~20 s and swallows a play sent
# during it.  Waiting on a log line raced a previous session's file, so the
# scan is given its known budget instead.
sleep 22

send() { $ADB shell "su -c 'printf \"$1\n\" >> $CMD'" >/dev/null 2>&1; }
# The pipe must stay on this side: a pipe inside `su -c` is eaten by the
# outer shell and `tail -1` never runs (seen 2026-12-07).
last_status() { $ADB shell "su -c 'tail -n 40 $LOG'" | tr -d '\r' | grep 'status:' | tail -1; }
nstatus() { $ADB shell "su -c 'grep -ac \"status:\" $LOG'" | tr -d ' \r'; }

fail=no
check() { # <label> <pattern>
    line=$(last_status)
    case "$line" in
        *$2*) ;;
        *) echo "$1: got '$line'"; fail=yes ;;
    esac
}

send "play $PLAYIDX"; sleep 2; send "status"; sleep 2
check "play has no playing state" "flags=1"
check "play started the wrong track" "track=/Music/$TRACK"

send "pause"; sleep 1; send "status"; sleep 2
check "pause not reported" "flags=3"

send "resume"; sleep 1; send "status"; sleep 2
check "resume not reported" "flags=1"

send "seek 1000"; sleep 1; send "status"; sleep 2
check "seek did not reach the front" "pos=1"

before=$(nstatus)
j=0
while [ $j -lt 5 ]; do send "status"; j=$((j+1)); sleep 0.2; done
sleep 3
after=$(nstatus)
echo "burst: $before -> $after, 5 sent"
[ $((after - before)) -eq 5 ] || { echo "burst lost a command"; fail=yes; }

send "stop"; sleep 1; send "status"; sleep 2
check "stop not reported" "flags=0"

if [ "$fail" = no ]; then
    echo "transport-test: ok (play, pause, resume, seek, stop, burst of 5)"
    exit 0
fi
exit 1
