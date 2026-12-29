#!/bin/sh
# start.sh for a firmware that comes as one .upt update file (a whole system
# image). Put the .upt in this folder, next to this script.
#
# The first start unpacks the image's system onto the card (about a minute,
# and about 50 MB of free space); later starts skip that. Nothing on the
# player itself is changed: the system is read from the card and its player
# program is run on top of what the R1 already has running.
here=$(pwd)
root=/tmp/other-root
img="$here/rootfs.squashfs"
upt=$(ls "$here"/*.upt 2>/dev/null | head -n 1)

if [ -n "$upt" ] && { [ ! -s "$img" ] || [ "$upt" -nt "$img" ]; }; then
    echo "unpacking $upt"
    mkdir -p /tmp/other-upt
    mount -o loop,ro -t iso9660 "$upt" /tmp/other-upt || { echo "can't open the .upt"; exit 1; }
    if ls /tmp/other-upt/ota_v0/rootfs.squashfs.* >/dev/null 2>&1; then
        cat /tmp/other-upt/ota_v0/rootfs.squashfs.* > "$img.part" && mv "$img.part" "$img"
    else
        echo "no ota_v0/rootfs.squashfs.* inside the .upt:"; ls /tmp/other-upt /tmp/other-upt/* 2>&1 | head -n 20
    fi
    umount /tmp/other-upt
    sync
fi
[ -s "$img" ] || { echo "nothing to start: no rootfs.squashfs and no usable .upt in $here"; exit 1; }

mkdir -p $root
mount -o loop,ro -t squashfs "$img" $root || { echo "can't mount rootfs.squashfs"; exit 1; }
# what a running system needs, shared with the one underneath
for d in dev proc sys tmp run; do
    mount -o rbind /$d $root/$d || echo "can't share /$d"
done
# Its settings go in a folder of its own on the player, not the player's:
# a firmware can clear what it finds there the first time it starts. Only
# the two network addresses are copied in. The card sits where it always does.
mine="/usr/data/other-os/${here##*/}"
if [ ! -d "$mine" ]; then
    mkdir -p "$mine"
    cp /usr/data/macaddr.txt /usr/data/bt_macaddr.txt "$mine/" 2>/dev/null
fi
mkdir -p "$mine/mnt/sd_0"
mount -o bind "$mine" $root/usr/data || { echo "can't give it its own data folder; not started"; umount -l $root; exit 1; }
mount -o bind /data/mnt/sd_0 $root/usr/data/mnt/sd_0 || echo "can't show it the card"
# Its own updater must not flash the player: that would replace everything,
# the boot menu too. The flash can't be reached from in here, so its update
# fails to arm; the update file it downloads is put in this folder by the
# boot menu, and the next start below unpacks it.
for n in $root/dev/mtd* $root/proc/jz/reset/reset; do
    [ -e "$n" ] && { mount -o bind /dev/null "$n" || echo "can't shut off $n"; }
done

# the card is at /usr/data/mnt/sd_0 in there. card.txt in this folder can
# name one more place a player looks for it, such as /mnt/sd_0
card=$(head -n 1 "$here/card.txt" 2>/dev/null)
[ -n "$card" ] && [ -d "$root$card" ] && mount -o bind /data/mnt/sd_0 "$root$card"

# What to start. run.txt in this folder always wins: one line, as it would be
# typed in a shell. Without it, a player is looked for in the system just
# opened: Oasis, Compas, or the one program in /usr/bin called something_player
# that isn't HiBy's. With none, or more than one, it is what the system itself
# would start.
run=$(head -n 1 "$here/run.txt" 2>/dev/null)
has() { [ -f "$root$1" ] || [ -L "$root$1" ]; }
if [ -z "$run" ]; then
    if has /usr/oasis/alone.sh; then
        run=/usr/oasis/alone.sh
    elif has /usr/bin/compas_player; then
        run=/usr/bin/compas_player
    else
        found="" count=0
        for f in "$root"/usr/bin/*_player; do
            name=${f##*/}
            case "$name" in hiby_player | *[!A-Za-z0-9_.-]*) continue ;; esac
            has "/usr/bin/$name" || continue
            found=$name count=$((count + 1))
        done
        [ "$count" = 1 ] && run="ulimit -s 1024; MALLOC_ARENA_MAX=1 exec /usr/bin/$found"
    fi
    [ -n "$run" ] && echo "no run.txt: found a player in there"
fi
[ -n "$run" ] || run=$(sed -n 's/^PL01=//p' $root/etc/init.d/S92_03_start_music_player 2>/dev/null | head -n 1)
[ -n "$run" ] || { echo "can't tell what to run: put its path in run.txt"; run=/bin/false; }
echo "running $run"
chroot $root /bin/sh -c "$run"
code=$?
echo "it ended with $code"

[ -n "$card" ] && umount -l "$root$card" 2>/dev/null
umount -l $root/usr/data/mnt/sd_0 2>/dev/null
for d in usr/data run tmp sys proc dev; do umount -l $root/$d 2>/dev/null; done
umount -l $root 2>/dev/null
exit $code
