#!/bin/bash
# The start picture's program and its three calls, into an unpacked R1 system:
#   start_picture_inject.sh <start_picture> <the system's folder>
# HiBy's two scripts keep every line of theirs. A script that is not as we know
# it stops the whole thing: nothing is guessed about a player's start.
set -euo pipefail
tool=$1 root=$2
logo=$root/etc/init.d/S11jpeg_display_shell storage=$root/etc/init.d/S21mount_ubifs
once() { [ "$(grep -cxF -- "$2" "$1")" = 1 ] || { echo "start_picture_inject: $(basename "$1") is not HiBy's as we know it: $2" >&2; exit 1; }; }
T=$'\t'
once "$logo" '    sleep 0.1'
once "$logo" '    echo 60 > /sys/class/backlight/backlight_pwm0/brightness'
once "$logo" '        jpeg_display &'
once "$storage" "${T}mount_ubifs.sh userdata /usr/data/"
grep -q start_picture "$logo" "$storage" && { echo "start_picture_inject: done already" >&2; exit 1; }
edit() { # file awk-program: written beside it, checked, moved over it
    awk "$2" "$1" > "$1.new"
    sh -n "$1.new"
    chmod --reference="$1" "$1.new" 2>/dev/null || chmod 0755 "$1.new"
    mv "$1.new" "$1"
}
edit "$logo" '
$0 == "    sleep 0.1" { print "    [ -x /usr/bin/start_picture ] && /usr/bin/start_picture show"; print; next }
$0 == "    echo 60 > /sys/class/backlight/backlight_pwm0/brightness" {
    print "    light=60"
    print "    [ -s /tmp/.start/light ] && light=$(cat /tmp/.start/light)"
    print "    echo $light > /sys/class/backlight/backlight_pwm0/brightness"
    print "    [ -s /tmp/.start/gif ] && /usr/bin/start_picture play </dev/null >/dev/null 2>&1 &"; next }
$0 == "        jpeg_display &" { print "        [ -x /usr/bin/start_picture ] && /usr/bin/start_picture load"; print; next }
{ print }'
edit "$storage" '
$0 == "\tmount_ubifs.sh userdata /usr/data/" {
    print "\t[ -x /usr/bin/start_picture ] && /usr/bin/start_picture settle"
    print "\t[ $? = 7 ] && exit 1"
    print; next }
{ print }'
cp "$tool" "$root/usr/bin/start_picture"
chmod 0755 "$root/usr/bin/start_picture"
