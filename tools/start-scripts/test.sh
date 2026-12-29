#!/bin/sh
# What whole-image/start.sh chooses to start. The real script runs against
# pretend systems in a temporary folder: its fixed paths are moved there, and
# mount, umount and chroot are stand-ins that open the system and note the line.
#   sh tools/start-scripts/test.sh        (SH=dash picks the shell)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/start-scripts.XXXXXX")
trap 'rm -rf "$T"' EXIT
sh=${SH:-sh}
mkdir -p "$T/bin" "$T/usr/data" "$T/card"
echo a > "$T/usr/data/macaddr.txt"; echo b > "$T/usr/data/bt_macaddr.txt"
sed -e "s#^root=/tmp/other-root#root=$T/root#" -e "s#\"/usr/data/other-os#\"$T/usr/data/other-os#" \
    -e "s#cp /usr/data/macaddr.txt /usr/data/bt_macaddr.txt#cp $T/usr/data/macaddr.txt $T/usr/data/bt_macaddr.txt#" \
    "$here/whole-image/start.sh" > "$T/start.sh"
grep -q "^root=$T/root" "$T/start.sh" && grep -q "$T/usr/data/other-os" "$T/start.sh" || { echo "the script's paths have changed: mend this test"; exit 1; }
cat > "$T/bin/mount" <<END
#!/bin/sh
case "\$*" in *"-t squashfs"*) cp -R "$T/system/." "$T/root/" ;; esac
END
printf '#!/bin/sh\nexit 0\n' > "$T/bin/umount"
printf '#!/bin/sh\nprintf "%%s\\n" "$4" > "%s/ran"\n' "$T" > "$T/bin/chroot"
chmod +x "$T/bin/"*
bad=0 n=0
new() { rm -rf "$T/system" "$T/root" "$T/card/os" "$T/ran" "$T/usr/data/other-os"; mkdir -p "$T/system/usr/bin" "$T/system/etc/init.d" "$T/system/usr/oasis" "$T/card/os"; echo image > "$T/card/os/rootfs.squashfs"; }
put() { for f in "$@"; do echo x > "$T/system$f"; done; }
own() { printf '#!/bin/sh\nPL01=%s\n' "$1" > "$T/system/etc/init.d/S92_03_start_music_player"; }
want() {   # name, the line that should run, words the log should or (with !) should not hold
    n=$((n + 1))
    (cd "$T/card/os" && PATH="$T/bin:$PATH" "$sh" "$T/start.sh") > "$T/log" 2>&1 || true
    got=$(cat "$T/ran" 2>/dev/null || echo "(nothing)")
    ok=1; [ "$got" = "$2" ] || ok=0
    case "$3" in !*) grep -qF "${3#!}" "$T/log" && ok=0 ;; *) grep -qF "$3" "$T/log" || ok=0 ;; esac
    if [ $ok = 1 ]; then echo "ok    $1"; else bad=$((bad + 1)); echo "BAD   $1: ran '$got', wanted '$2'"; cat "$T/log"; fi
}
known="no run.txt: found a player"
one="ulimit -s 1024; MALLOC_ARENA_MAX=1 exec /usr/bin/some_player"
new; put /usr/oasis/alone.sh; own /usr/bin/some_player.sh;          want "Oasis" /usr/oasis/alone.sh "$known"
new; put /usr/bin/compas_player; own /usr/bin/hiby_player.sh;       want "Compas" /usr/bin/compas_player "$known"
new; put /usr/bin/some_player /usr/bin/some_player.sh; own /usr/bin/some_player.sh
                                                                    want "one player nobody named" "$one" "$known"
new; put /usr/bin/some_player /usr/bin/hiby_player; own /usr/bin/hiby_player.sh
                                                                    want "one player beside HiBy's" "$one" "$known"
new; put /usr/oasis/alone.sh /usr/bin/some_player; own /usr/bin/some_player.sh
                                                                    want "Oasis and another player: Oasis" /usr/oasis/alone.sh "$known"
new; put /usr/bin/compas_player /usr/bin/some_player;               want "Compas and another player: Compas" /usr/bin/compas_player "$known"
new; put /usr/bin/some_player /usr/bin/else_player; own /usr/bin/x.sh
                                                                    want "two unnamed players: its own start script" /usr/bin/x.sh "!$known"
new; put /usr/bin/hiby_player; own /usr/bin/hiby_player.sh;         want "only HiBy's player: its own start script" /usr/bin/hiby_player.sh "!$known"
new; put /usr/bin/other; own /usr/bin/other.sh;                     want "an unknown OS: its own start script" /usr/bin/other.sh "!$known"
new;                                                                want "no player and no start script: says so" /bin/false "can't tell what to run"
new; put /usr/oasis/alone.sh; echo "/usr/bin/mine --now" > "$T/card/os/run.txt"
                                                                    want "run.txt wins over Oasis" "/usr/bin/mine --now" "!$known"
new; put /usr/bin/some_player; echo /usr/bin/mine > "$T/card/os/run.txt"
                                                                    want "run.txt wins over the one player" /usr/bin/mine "!$known"
new; put /usr/bin/some_player; : > "$T/card/os/run.txt";            want "an empty run.txt counts as none" "$one" "$known"
new; ln -s /somewhere/player "$T/system/usr/bin/some_player";       want "a player that is a link" "$one" "$known"
new; mkdir "$T/system/usr/bin/some_player"; own /usr/bin/x.sh;      want "a folder by a player's name is not a player" /usr/bin/x.sh "!$known"
new; put "/usr/bin/a;b_player"; own /usr/bin/x.sh;                  want "a name a shell would misread is left alone" /usr/bin/x.sh "!$known"
echo "$n cases, $bad bad"
[ $bad = 0 ]
