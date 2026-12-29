#!/system/bin/sh
# Start dropbear inside a chroot of the hosted root, on Wi-Fi, port 2222.
# Idempotent: kills only a previous *server*, never the caller.
set -u
BR=/data/local/br
DK=$BR/etc/dropbear

mkdir -p "$DK" && chmod 700 "$DK"

# The chroot needs proc and sys or dropbear has no /proc and the player no
# battery: after a restart both were gone and every reader inside the chroot
# failed with ENOENT while the host still looked healthy.
#
# Never bind /data onto $BR/data (BR is inside /data, so binding an ancestor
# under shared mount propagation creates an exponential recursive mount bomb
# at $BR/data/local/br/data/local/br/...).  Bind only the sibling log/state
# directory /data/local/gabagool.  Never bind /dev onto $BR/dev either:
# m6-gaba-launch mounts its own non-nodev tmpfs at /dev inside its private
# mount namespace.
mountpoint -q "$BR/proc" || mount -t proc proc "$BR/proc"
mountpoint -q "$BR/sys"  || mount -t sysfs sysfs "$BR/sys"
# /data is mounted nodev, so static nodes under $BR/dev return EACCES and
# dropbear stalls on /dev/urandom during key exchange.  Mount a tiny private
# tmpfs with only the devices dropbear needs (never bind host /dev).
if ! mountpoint -q "$BR/dev"; then
    mount -t tmpfs -o nosuid,size=1m,mode=755 tmpfs "$BR/dev"
    mknod -m 666 "$BR/dev/null"    c 1 3
    mknod -m 666 "$BR/dev/zero"    c 1 5
    mknod -m 666 "$BR/dev/random"  c 1 8
    mknod -m 666 "$BR/dev/urandom" c 1 9
    mknod -m 666 "$BR/dev/tty"     c 5 0
    mknod -m 666 "$BR/dev/ptmx"    c 5 2
    mkdir -p "$BR/dev/pts"
    mount -t devpts devpts "$BR/dev/pts"
fi
mkdir -p "$BR/data/local/gabagool" "$BR/data/local/tmp"
mountpoint -q "$BR/data/local/gabagool" || mount --bind /data/local/gabagool "$BR/data/local/gabagool"

# Avoid 5-second reverse-DNS stalls on dropbear banner exchange when no LAN
# PTR record exists for the SSH client.
[ -f "$BR/etc/resolv.conf" ] || printf 'options timeout:1 attempts:1\n' > "$BR/etc/resolv.conf"

# kill a previous server by its exact pidfile, never by name matching: this
# script's own shell matches "*dropbear*" and killing it aborts the start.
if [ -f /data/local/gabagool/dropbear.pid ]; then
    old=$(cat /data/local/gabagool/dropbear.pid 2>/dev/null)
    [ -n "${old:-}" ] && kill "$old" 2>/dev/null
    sleep 1
fi

# A server orphaned by an earlier launch keeps port 2222 and, more damaging,
# keeps its own broken mount namespace: new connections reached it instead of
# the fresh server. Match only the real binary, never the command line.
for p in /proc/[0-9]*; do
    e=$(readlink "$p/exe" 2>/dev/null)
    case "$e" in
        *dropbear*) kill -9 "${p#/proc/}" 2>/dev/null ;;
    esac
done
sleep 1

# Bind loopback-only by default (reachable over ADB-authenticated USB forward);
# opt in to Wi-Fi SSH only if /data/local/gabagool/ssh-wifi exists.
if [ -f /data/local/gabagool/ssh-wifi ]; then
    IP=$(ifconfig wlan0 2>/dev/null | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
    [ -n "$IP" ] || IP=127.0.0.1
else
    IP=127.0.0.1
fi

# Require key-only auth: refuse to start without authorized_keys.
mkdir -p "$BR/root/.ssh" && chmod 700 "$BR/root/.ssh"
if [ ! -s "$BR/root/.ssh/authorized_keys" ]; then
    echo "m6-sshd: missing $BR/root/.ssh/authorized_keys; refusing to start" >&2
    exit 1
fi
chmod 600 "$BR/root/.ssh/authorized_keys"

# -R writes the missing hostkey into $DK, which is inside the chroot.
# -s disables password logins; -j -k disable local/remote TCP port forwarding
# so SSH cannot be pivoted into localhost proxies (e.g. Tailscale 127.0.0.1:1055).
# setsid detaches from any calling adb shell so SIGHUP cannot kill dropbear.
# Wrap dropbear with m6-seccomp-wrap when installed so musl 1.2 clock_gettime64
# / statx probes return ENOSYS instead of stalling >5 s in compat_ni_syscall.
if [ -x "$BR/usr/sbin/m6-seccomp-wrap" ]; then
    setsid chroot "$BR" /usr/sbin/m6-seccomp-wrap /usr/sbin/dropbear -F -E -R -s -j -k -p "$IP:2222" \
        </dev/null >/data/local/gabagool/logs/dropbear.log 2>&1 &
else
    setsid chroot "$BR" /usr/sbin/dropbear -F -E -R -s -j -k -p "$IP:2222" \
        </dev/null >/data/local/gabagool/logs/dropbear.log 2>&1 &
fi
echo $! > /data/local/gabagool/dropbear.pid
sleep 4

echo "pid=$(cat /data/local/gabagool/dropbear.pid) ip=$IP listen=$(netstat -ln 2>/dev/null | grep -c 2222)"
tail -2 /data/local/gabagool/logs/dropbear.log
