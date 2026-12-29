#!/bin/sh
# start.sh for a firmware that is one player program with its files beside it.
# Put the program in this folder and its name in run.txt (one line), or call
# it "player". It is copied off the card before it runs, as GabagoolOS is.
here=$(pwd)
name=$(head -n 1 "$here/run.txt" 2>/dev/null)
[ -n "$name" ] || name=player
[ -s "$here/$name" ] || { echo "no $name in $here"; exit 1; }
cp "$here/$name" /tmp/other-player || { echo "can't copy $name"; exit 1; }
chmod +x /tmp/other-player

# It runs on the player's own system, seen through a copy of it in which the
# flash can't be reached: its own updater must not flash the player, which
# would replace everything, the boot menu too.
view=/tmp/other-view
mkdir -p $view
mine="/usr/data/other-os/${here##*/}"
if [ ! -d "$mine" ]; then
    mkdir -p "$mine"
    cp /usr/data/macaddr.txt /usr/data/bt_macaddr.txt "$mine/" 2>/dev/null
fi
mkdir -p "$mine/mnt/sd_0"
# its settings go in a folder of its own on the player, not the player's
if mount -o rbind / $view && mount -o bind "$mine" $view/usr/data &&
   mount -o bind /data/mnt/sd_0 $view/usr/data/mnt/sd_0; then
    for n in $view/dev/mtd* $view/proc/jz/reset/reset; do
        [ -e "$n" ] && { mount -o bind /dev/null "$n" || echo "can't shut off $n"; }
    done
    echo "running $name"
    chroot $view /tmp/other-player
    code=$?
    umount -l $view 2>/dev/null
else
    echo "can't make the copy to run it in; not started"
    code=1
fi
echo "it ended with $code"
rm -f /tmp/other-player
exit $code
