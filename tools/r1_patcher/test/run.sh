#!/bin/bash
# The start picture against every way a start can go wrong, on a pretend flash (nandsim) with the real UBI,
# the real UBIFS and HiBy's own mount_ubifs.sh. As root, in Linux:
#   run.sh <HiBy's mount_ubifs.sh> <their S11jpeg_display_shell> <their S21mount_ubifs> [a GIF ...]
# HiBy's scripts are read off a player (adb shell cat); they are not ours to keep here.
# After every start: each file of the storage is there as it was, and nothing asked for the flash to be erased.
set -u
here=$(cd "$(dirname "$0")" && pwd)
if [ "${1:-}" != --inside ]; then exec unshare -m --propagation private bash "$here/run.sh" --inside "$@"; fi
shift
hiby=$(realpath "$1") s11=$(realpath "$2") s21=$(realpath "$3"); shift 3
gifs=(); for g in "$@"; do gifs+=("$(realpath "$g")"); done
W=$(mktemp -d /var/tmp/start-picture.XXXX)
export ERASE_LOG=$W/erased SP_TEST_FB=$W/fb SP_TEST_PAN=$W/pan SP_TEST_CUT="$W/bin/flash dump mtd0 $W/cut"
PART="NAND simulator partition 0"
D=/usr/data made=0
[ -d $D ] || { mkdir -p $D; made=1; }
mkdir $W/bin
c() { cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function "$@" || exit 1; }
F=$here/../../../firmware/target/hosted/hiby
c $here/flash.c -o $W/bin/flash
for t in ubiattach ubidetach ubimkvol flash_erase; do cp $W/bin/flash $W/bin/$t; done
c -I$F -I$here/../../../apps/sloppy $here/tool.c -o $W/bin/tool
c -DSP_KEEP_KB=6144 -I$F $here/write.c -o $W/bin/write
cp "$hiby" $W/bin/mount_ubifs.sh; chmod +x $W/bin/*
export PATH=$W/bin:$PATH
sh=$(command -v busybox) && sh="$sh sh" || sh=bash
sed -i "1s|.*|#!${sh}|" $W/bin/mount_ubifs.sh
# Its copy here, for this Linux: newer ones list an attached storage under its flash part and not in
# /sys/devices/virtual/ubi, where the player's 4.4 has it and HiBy's script looks (unseen, it attaches again and erases);
# and the name of nandsim's part has spaces, which the script's second try leaves unquoted ("userdata" has none).
sed -i -e 's|if \[ -e /sys/devices/virtual/ubi/ \]|if [ -e /sys/class/ubi/ ]|' \
    -e "s|ls /sys/devices/virtual/ubi/|ls /sys/class/ubi/ \| grep -x 'ubi[0-9]*'|" \
    -e 's|cat /sys/devices/virtual/ubi/|cat /sys/class/ubi/|' \
    -e 's|^\(\t\$prg_name\) \$partition_name |\1 "$partition_name" |' $W/bin/mount_ubifs.sh
[ "$(diff "$hiby" $W/bin/mount_ubifs.sh | grep -c '^>')" -le 5 ] && ! grep -q 'virtual/ubi' $W/bin/mount_ubifs.sh && grep -q 'prg_name "' $W/bin/mount_ubifs.sh || { echo "HiBy's script is not as we know it"; exit 2; }
mount -t tmpfs tmpfs /tmp; touch /usr/bin/start_picture 2>/dev/null; mount --bind $W/bin/tool /usr/bin/start_picture
modprobe -r nandsim 2>/dev/null
# 64 MiB, blocks of 128 KiB, pages of 2 KiB: the player's own kind
modprobe nandsim first_id_byte=0x20 second_id_byte=0xa2 third_id_byte=0x00 fourth_id_byte=0x15 || { echo "no nandsim in this kernel"; exit 2; }
for m in ubi ubifs; do modprobe $m 2>/dev/null; done
udevadm settle 2>/dev/null
bad=0 good=0
ok() { good=$((good + 1)); }
no() { bad=$((bad + 1)); echo "FAIL: $*"; }
off() {   # the player off: nothing mounted, nothing attached, /tmp empty
    pkill -9 -f '^/usr/bin/start_picture' 2>/dev/null
    umount $D 2>/dev/null; umount /tmp/.start/storage 2>/dev/null; ubidetach -m 0 2>/dev/null; rm -rf /tmp/.start; echo 0 > $W/pan
}
sum() { (cd $D && find . -type f ! -path './gabagool/start.*' -print0 | sort -z | xargs -0 -r md5sum) ; }
moon() { head -c 1536000 /dev/zero | tr '\0' 'M' > $W/fb; }
load() { timeout 30 /usr/bin/start_picture load; }
rest() {  # HiBy's part of a start, after ours
    moon; /usr/bin/start_picture show; shown=$?
    /usr/bin/start_picture settle; local r=$?
    [ $r = 7 ] && { settled=7; return 1; }
    settled=$r
    timeout 60 mount_ubifs.sh "$PART" $D/ > $W/hiby.out 2>&1
    grep -q " $D ubifs rw" /proc/mounts
}
start() { off; : > $ERASE_LOG; load; loaded=$?; rest; }
same() {  # $1: what this was
    grep -q " $D ubifs rw" /proc/mounts || { no "$1: the storage is not mounted: $(cat $W/hiby.out | tail -n 2)"; return; }
    sum > $W/now; cmp -s $W/was $W/now || { no "$1: files changed: $(diff $W/was $W/now | head -n 3)"; return; }
    [ -s $ERASE_LOG ] && { no "$1: ERASED"; return; }
    ok
}
pic() { [ $shown = 0 ] && [ "$(head -c 768000 $W/fb | md5sum)" = "$(tail -c +65 $D/gabagool/start.pic | md5sum)" ]; }
ismoon() { [ "$(tr -d M < $W/fb | wc -c)" = 0 ]; }
say() { echo "$1 ($good checks so far, $bad failed)"; }

# ---- a player's storage, made by HiBy's script on an empty flash, as at the factory ----
off; : > $ERASE_LOG
load; rest || { echo "HiBy's script could not make a storage here:"; cat $W/hiby.out; exit 2; }
[ -s $ERASE_LOG ] && no "an empty flash: erased, though HiBy's script alone formats it without"
ismoon && ok || no "an empty flash: a picture from nowhere"
mkdir -p $D/gabagool $D/db/a/b; for i in $(seq 1 60); do head -c $((RANDOM * 5 + 1)) /dev/urandom > $D/db/a/f$i; done
head -c 9000000 /dev/urandom > $D/gabagool/rockbox.r1; echo hello > $D/db/a/b/settings; sync
sum > $W/was; off; flash dump mtd0 $W/clean
start; same "no copy kept"; ismoon && ok || no "no copy kept: the moon should stand"
say "PASS so far: a storage as from the factory, and none kept"

write pic $D/gabagool 1 >/dev/null; write light $D/gabagool 37 >/dev/null; sync; off; flash dump mtd0 $W/kept
for i in $(seq 1 25); do start; same "a start with a copy, $i"; pic && ok || no "the picture is not on the screen"; [ "$(cat /tmp/.start/light)" = 37 ] && ok || no "the light's level"; done
t0=$(date +%s%N); for i in 1 2 3 4 5 6 7 8 9 10; do off; load; done; t1=$(date +%s%N)
say "PASS so far: 25 starts with a copy; load took $(((t1 - t0) / 10000000)) ms here"

start; same "before the changes"
for i in $(seq 1 ${CHANGES:-300}); do r=$(write pic $D/gabagool $((i + 100))); [ "$r" = 0 ] || no "change $i in a row: said $r"; [ $((i % 7)) = 0 ] && write remove $D/gabagool x > /dev/null; [ $((i % 30)) = 0 ] && { sync; start; same "after $i changes in a row"; pic || [ $((i % 7)) = 0 ] && ok || no "after $i changes: no picture"; }; done
say "PASS so far: ${CHANGES:-300} changes of the picture in a row"

# ---- it crashes, it hangs, the power goes: at every step ----
for at in found attached mounted half taken "let go"; do
    for how in crash hang; do
        flash_was=$W/kept; off; flash put mtd0 $flash_was
        export SP_TEST_AT="$how:$at"; start; unset SP_TEST_AT; same "$how at '$at'"
        start; same "the start after $how at '$at'"; pic && ok || no "after $how at '$at': no picture"
    done
    off; flash put mtd0 $W/kept; rm -f $W/cut
    export SP_TEST_AT="cut:$at"; off; : > $ERASE_LOG; load; unset SP_TEST_AT
    [ -s $W/cut ] || no "power lost at '$at': not reached"
    off; flash put mtd0 $W/cut; start; same "power lost at '$at'"; pic && ok || no "power lost at '$at': no picture after"
done
export SP_TEST_AT=crash:rendered; start; unset SP_TEST_AT; same "crash while drawing"; ismoon && ok || no "crash while drawing: the moon should stand"
say "PASS so far: crashes, hangs and power cuts at each step of a start"
hits=0
for i in $(seq 1 150); do
    off; : > $ERASE_LOG; /usr/bin/start_picture load & p=$!; sleep 0.$(printf %03d $((RANDOM % 12)))
    pkill -9 -f '^/usr/bin/start_picture'; wait $p 2>/dev/null; [ $? = 137 ] && hits=$((hits + 1)); rest; same "killed at a moment of its own, $i"
done
[ $hits -ge 20 ] && ok || no "only $hits of 150 kills came while it ran"
say "PASS so far: killed at random moments, $hits of 150 while it ran"
begin_bad() { off; flash put mtd0 $W/kept; start; mv $D/gabagool/start.pic $W/pick; ln -s nowhere $D/gabagool/start.pic; sync; start; }
begin_bad; [ -e /tmp/.start/bad ] && ismoon && ok || no "a copy that can't be read is not marked"
rm -f $D/gabagool/start.pic; sync; start; [ ! -e /tmp/.start/bad ] && ok || no "none kept, and marked as bad"

# ---- the storage was in use when the power went (a journal to replay) ----
# Linux's own pretend power cuts: from a moment on nothing more reaches the flash, and it stays as it was then.
# UBI's comes at the n-th block it takes, UBIFS's in the middle of a write, the rest of it lost or junk.
# (A copy of the flash taken while it is being written is no power cut: its parts are from different moments.)
mount -t debugfs none /sys/kernel/debug 2>/dev/null
churn() {  # writes, renames, removes and changes the picture, until the power is gone
    local k=0 t=$(($(date +%s) + 75))
    while [ $(date +%s) -lt $t ]; do
        k=$((k + 1)); { head -c $((RANDOM * 2 + 1)) /dev/urandom > $D/churn$((k % 7)) && mv $D/churn$((k % 7)) $D/churn$((k % 5 + 10)); } 2>/dev/null || return 0
        [ $((k % 9)) = 0 ] && { rm -f $D/churn$((k % 5 + 10)); write pic $D/gabagool $k; write light $D/gabagool $((k % 100 + 1)); } > /dev/null 2>&1
    done; return 1
}
cuts=0
for i in $(seq 1 ${CUTS:-60}); do
    off; flash put mtd0 $W/kept; start
    if [ $((i % 10)) = 0 ]; then how=ubifs; echo 1 > /sys/kernel/debug/ubifs/ubi1_0/tst_recovery
    else how=ubi; U=/sys/kernel/debug/ubi/ubi1; echo $((i / 2 + 1)) > $U/tst_emulate_power_cut_min; echo $((i * 2 + 2)) > $U/tst_emulate_power_cut_max; echo $((i % 3 + 1)) > $U/tst_emulate_power_cut; fi || { no "no pretend power cuts in this kernel"; break; }
    churn && cuts=$((cuts + 1)) || { no "power cut $i ($how): it never came"; continue; }
    flash dump mtd0 $W/dirty; off
    # the same flash without us first: what HiBy's script makes of it
    flash put mtd0 $W/dirty; : > $ERASE_LOG; /usr/bin/start_picture settle; mount_ubifs.sh "$PART" $D/ > $W/hiby.out 2>&1; alone=$(sum | grep -v churn | md5sum); ea=$(wc -l < $ERASE_LOG)
    off; flash put mtd0 $W/dirty; start; sum | grep -v churn > $W/now; with=$(md5sum < $W/now); ew=$(wc -l < $ERASE_LOG)
    [ "$alone" = "$with" ] && [ $ea = $ew ] && [ $ew = 0 ] && cmp -s $W/was $W/now && ok || no "power lost while written to, $i ($how): alone erased $ea, with us $ew; $(diff $W/was $W/now | head -n 3)"
    pic || ismoon && ok || no "power lost while written to, $i ($how): neither its picture nor the moon"
done
say "PASS so far: $cuts starts from a storage whose power went while it was in use"

# ---- writing the copy: the power goes at every step ----
for what in "pic $D/gabagool 2" "light $D/gabagool 61"; do
    k=1
    while :; do
        off; flash put mtd0 $W/kept; start; rm -f $W/cut
        CUT_AT=$k write $what > /dev/null; r=$?
        [ $r = 9 ] || break
        off; flash put mtd0 $W/cut; start; same "power lost writing ${what%% *}, step $k"
        l=$(cat /tmp/.start/light 2>/dev/null); { [ "$l" = 37 ] || [ "$l" = 61 ]; } && ok || no "power lost writing, step $k: light '$l'"
        pic && ok || no "power lost writing ${what%% *}, step $k: no picture, old or new"
        write $what > /dev/null || no "the next try after a cut at step $k"
        k=$((k + 1))
    done
    say "PASS so far: power lost at each of $((k - 1)) steps of writing: ${what%% *}"
done

# ---- a copy that is not right ----
off; flash put mtd0 $W/kept; start; P=$D/gabagool/start.pic; cp $P $W/pic
wrong() { sync; start; same "$1"; ismoon && ok || no "$1: the moon should stand"; [ -z "${2:-}" ] || { [ -e /tmp/.start/bad ] && ok || no "$1: GabagoolOS is not told"; }; }
head -c 300000 $W/pic > $P; wrong "cut short" bad
: > $P; wrong "empty" bad
(cat $W/pic; echo more) > $P; wrong "too long" bad
cp $W/pic $P; printf 'x' | dd of=$P bs=1 seek=400000 conv=notrunc 2>/dev/null; wrong "a byte changed" bad
head -c 768064 /dev/urandom > $P; wrong "junk" bad
rm $P; ln -s /etc/passwd $P; wrong "a link to something else"
rm $P; mkdir $P; wrong "a folder"; rmdir $P
rm -f $P; mkfifo $P; wrong "a pipe"; rm $P
cp $W/pic $P; printf 'SLBL' | dd of=$P bs=1 conv=notrunc 2>/dev/null; wrong "another kind of file" bad
cp $W/pic $P
for l in "" 0 101 -5 9999999999 "50 rm" '$(reboot)'; do printf '%s\n' "$l" > $D/gabagool/start.light; sync; start; same "light '$l'"; [ -e /tmp/.start/light ] && no "light '$l' was taken" || ok; done
rm -f $D/gabagool/start.light; mv $D/gabagool $D/g; start; same_skip=1; ismoon && ok || no "no folder"; mv $D/g $D/gabagool; sync
say "PASS so far: copies that are not right"
: > $W/fb; off; load; SP_TEST_BPP=1 /usr/bin/start_picture show && no "a screen of another kind drawn on" || ok
off; load; SP_TEST_FB=/nowhere /usr/bin/start_picture show && no "no screen" || ok

# ---- the storage full ----
off; flash put mtd0 $W/kept; start
dd if=/dev/urandom of=$D/fill bs=64k 2>/dev/null; sum > $W/was2; cp $W/was $W/was1; cp $W/was2 $W/was
r=$(write pic $D/gabagool 5); [ "$r" = -1 ] && ok || no "full: said $r"
[ -e $D/gabagool/start.pic ] && no "full: another picture's copy left" || ok
[ -e $D/gabagool/start.pic.new ] && no "full: a part left behind" || ok
start; same "full"; start; same "full, again"
rm $D/fill; cp $W/was1 $W/was; write pic $D/gabagool 5 > /dev/null; sync; start; same "room again"; pic && ok || no "room again: no picture"
# just under what must stay free
# (what the storage says is free is a low guess: filled until it says so itself)
free() { df -k $D | awk 'NR==2 { print $4 }'; }
need=$((6144 + 768064 / 1024 + 1))
dd if=/dev/urandom of=$D/fill bs=1k count=$(($(free) - 7600)) 2>/dev/null; sync; [ $(free) -gt $need ] || no "nearly full: filled too far to ask"
r=$(write pic $D/gabagool 6); [ "$r" = 0 ] && ok || no "room enough: said $r"
k=0; while [ $(free) -ge $((need - 60)) ] && [ $k -lt 200 ]; do k=$((k + 1)); head -c 65536 /dev/urandom > $D/fill$k; sync; done; sum > $W/was
at=$(free); r=$(write pic $D/gabagool 7); [ "$r" = -1 ] && [ $at -gt 5000 ] && ok || no "6 MB must stay free: said $r with $at KB"; start; same "nearly full"
cp $W/was1 $W/was
say "PASS so far: full, and nearly full"

# ---- a flash that is damaged, or something else: what HiBy's script does alone is what it does with us ----
both() {
    off; flash put mtd0 $W/try; : > $ERASE_LOG; mount_ubifs.sh "$PART" $D/ > $W/hiby.out 2>&1; a="$(grep -c " $D ubifs" /proc/mounts) $(wc -l < $ERASE_LOG) $(sum | md5sum)"
    off; flash put mtd0 $W/try; start; b="$(grep -c " $D ubifs" /proc/mounts) $(wc -l < $ERASE_LOG) $(sum | md5sum)"
    [ "$a" = "$b" ] && ok || no "$1: alone [$a], with us [$b]"
}
off; flash fill mtd0; flash dump mtd0 $W/try; both "a flash full of something else"
head -c 67108864 /dev/zero | tr '\0' '\377' > $W/try; both "an empty flash"
for s in $(seq 1 14); do off; flash put mtd0 $W/kept; flash hurt mtd0 $((s * s / 6 + 1)) $s; flash dump mtd0 $W/try; both "$((s * s / 6 + 1)) damaged blocks, $s"; done
# attached with nothing on it (made, never mounted)
off; head -c 67108864 /dev/zero | tr '\0' '\377' > $W/try; flash put mtd0 $W/try; ubiattach -m 0 -d 1; ubidetach -m 0; flash dump mtd0 $W/try; both "a storage without its volume"
say "PASS so far: damaged and foreign flashes: the same with us as without"

# ---- the flash hangs under it and it can't be stopped: HiBy's script is kept off ----
off; flash put mtd0 $W/kept; mkdir -p /tmp/.start; sleep 100 & h=$!; echo $h > /tmp/.start/pid; : > $ERASE_LOG
t0=$(date +%s); /usr/bin/start_picture settle; r=$?; t1=$(date +%s); kill $h
[ $r = 7 ] && [ $((t1 - t0)) -le 11 ] && [ ! -s $ERASE_LOG ] && ok || no "a hanging flash: settle said $r after $((t1 - t0)) s"
# the lines in HiBy's own scripts
mkdir -p $W/root/etc/init.d $W/root/usr/bin; cp "$s11" $W/root/etc/init.d/S11jpeg_display_shell; cp "$s21" $W/root/etc/init.d/S21mount_ubifs
bash $here/../start_picture_inject.sh $W/bin/tool $W/root && ok || no "HiBy's scripts are not as we know them"
sed -i "s|userdata|\"$PART\"|" $W/root/etc/init.d/S21mount_ubifs
off; load; $sh $W/root/etc/init.d/S21mount_ubifs start > $W/hiby.out 2>&1; same "through HiBy's S21 with our lines"
off; mkdir -p /tmp/.start; sleep 100 & h=$!; echo $h > /tmp/.start/pid; $sh $W/root/etc/init.d/S21mount_ubifs start > /dev/null 2>&1
grep -q " $D ubifs" /proc/mounts && no "S21 went on under a hanging flash" || ok; kill $h
off; umount /usr/bin/start_picture; rm -f /usr/bin/start_picture; $sh $W/root/etc/init.d/S21mount_ubifs start > $W/hiby.out 2>&1; same "S21 with our program gone"
touch /usr/bin/start_picture; mount --bind $W/bin/tool /usr/bin/start_picture
cp "$s11" $W/other; sed -i 's/echo 60/echo 61/' $W/other; mkdir -p $W/root2/etc/init.d $W/root2/usr/bin; cp $W/other $W/root2/etc/init.d/S11jpeg_display_shell; cp "$s21" $W/root2/etc/init.d/S21mount_ubifs
bash $here/../start_picture_inject.sh $W/bin/tool $W/root2 2>/dev/null && no "an unknown script was changed" || { cmp -s $W/other $W/root2/etc/init.d/S11jpeg_display_shell && [ ! -e $W/root2/usr/bin/start_picture ] && ok || no "an unknown script was half changed"; }
say "PASS so far: a hanging flash, and the lines in HiBy's scripts"

# ---- GIFs ----
player() { cat /tmp/.start/player 2>/dev/null; }
begin() { start; [ $shown = 0 ] || no "$1: its first frame is not up"; first=$(head -c 768000 $W/fb | md5sum); setsid /usr/bin/start_picture play < /dev/null > /dev/null 2>&1 & sleep 0.3; }
gone() { for _ in $(seq 1 60); do pgrep -f '^/usr/bin/start_picture play' > /dev/null || return 0; sleep 0.05; done; return 1; }
for g in "${gifs[@]}"; do
    n=$(basename "$g"); off; flash put mtd0 $W/clean; start; r=$(write firstgif $D/gabagool "$g" 7); sync
    [ "$r" = 0 ] || { echo "$n: not kept ($r): stands on its first frame"; start; same "$n not kept"; continue; }
    begin "$n"; frames=0; last=$first; whole=$first
    for _ in $(seq 1 40); do s=$(head -c 768000 $W/fb | md5sum); [ "$s" = "$last" ] || frames=$((frames + 1)); last=$s; sleep 0.03; done
    [ $frames -gt 3 ] && ok || no "$n does not move ($frames)"
    cp /dev/null $W/k; pkill -USR1 -f '^/usr/bin/start_picture play'; gone && ok || no "$n: does not finish"
    [ -s /tmp/.start/last ] && [ ! -e /tmp/.start/player ] && ok || no "$n: its last frame is not kept"
    same "$n played"; echo "  $n: $(dmesg | grep 'start picture: played' | tail -n 1 | sed 's/.*picture: //')"
    begin "$n, stopped"; pkill -TERM -f '^/usr/bin/start_picture play'; gone && [ -s /tmp/.start/last ] && ok || no "$n: told to stop"
    begin "$n, the boot menu finds it chosen"; [ "$(write keep $D/gabagool 7 1)" = 1 ] && pgrep -f '^/usr/bin/start_picture play' > /dev/null && [ -s $D/gabagool/start.gif ] && ok || no "$n: chosen, and not left playing"
    pkill -TERM -f '^/usr/bin/start_picture play'; gone
    for other in "8 1" "7 0"; do cp $D/gabagool/start.gif $W/gifk; cp $D/gabagool/start.pic $W/pick
        begin "$n, the boot menu finds another chosen ($other)"; [ "$(write keep $D/gabagool $other)" = 0 ] && ! pgrep -f '^/usr/bin/start_picture play' > /dev/null && [ ! -e $D/gabagool/start.gif ] && [ ! -e $D/gabagool/start.pic ] && [ ! -e /tmp/.start/last ] && ok || no "$n: another chosen ($other), and this one is still there"
        a=$(md5sum < $W/fb); sleep 0.4; [ "$a" = "$(md5sum < $W/fb)" ] && ok || no "$n: it draws after it was stopped"
        cp $W/gifk $D/gabagool/start.gif; cp $W/pick $D/gabagool/start.pic; sync; done
    begin "$n, somebody draws"; tr '\0' 'Z' < /dev/zero | head -c 1536000 | dd of=$W/fb conv=notrunc 2>/dev/null; gone && ok || no "$n: draws on over somebody else"
    [ "$(tr -d Z < $W/fb | wc -c)" = 0 ] && [ ! -e /tmp/.start/last ] && ok || no "$n: $(tr -d Z < $W/fb | wc -c) bytes over somebody else's picture"
    start; tr '\0' 'Z' < /dev/zero | head -c 1536000 | dd of=$W/fb conv=notrunc 2>/dev/null; timeout 8 /usr/bin/start_picture play < /dev/null
    [ "$(tr -d Z < $W/fb | wc -c)" = 0 ] && ok || no "$n: started after the boot menu drew, and draws over it"
    begin "$n, the screen turned to its other page"; echo 800 > $W/pan; gone && ok || no "$n: draws on a page nobody sees"
    begin "$n, killed"; pkill -9 -f '^/usr/bin/start_picture play'; gone; same "$n killed"
    export SP_TEST_AT=hang:playing; begin "$n, hangs"; unset SP_TEST_AT; sleep 6.5; gone && ok || no "$n: a hanging one is still there after its time"
    G=$D/gabagool/start.gif; cp $G $W/gif
    head -c 5000 $W/gif > $G; sync; begin "$n cut"; gone; [ "$(head -c 768000 $W/fb | md5sum)" = "$first" ] && [ -e /tmp/.start/bad ] && ok || no "$n cut short: not its first frame"
    size=$(stat -c %s $W/gif)
    for s in $(seq 1 30); do cp $W/gif $G; for _ in 1 2 3; do head -c $((RANDOM % 40 + 1)) /dev/urandom | dd of=$G bs=1 seek=$((64 + (RANDOM * 32768 + RANDOM) % (size - 64))) conv=notrunc 2>/dev/null; done; sync
        begin "$n damaged $s"; sleep 0.2; dmesg | tail -n 3 | grep -q segfault && no "$n damaged $s: crashed"; pkill -TERM -f '^/usr/bin/start_picture play'; gone || no "$n damaged $s: does not stop"; done; same "$n damaged"
    cp $W/gif $G; k=1
    while :; do off; flash put mtd0 $W/clean; start; rm -f $W/cut; CUT_AT=$k write firstgif $D/gabagool "$g" 7 > /dev/null; [ $? = 9 ] || break
        off; flash put mtd0 $W/cut; start; same "$n: power lost writing it, step $k"; { pic || ismoon || [ "$(head -c 768000 $W/fb | md5sum)" = "$whole" ]; } && ok || no "$n: power lost writing it, step $k: neither the old, the new nor the logo"; k=$((k + 5)); done
    say "PASS so far: $n, and power lost at $((k / 5)) of the steps of writing it"
done
off; umount /usr/bin/start_picture; rm -f /usr/bin/start_picture; modprobe -r nandsim; [ $made = 1 ] && rmdir $D
rm -rf "$W"
echo "== $good checks passed, $bad failed"
[ $bad = 0 ]
