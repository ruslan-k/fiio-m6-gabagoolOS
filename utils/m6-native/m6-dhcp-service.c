/* SPDX-License-Identifier: GPL-2.0-or-later
 * Event-driven native DHCP watcher for FiiO M6 (wlan0).
 *
 * Replaces the polling BusyBox shell + sleep loop in m6-dhcp-service.sh:
 *   - Listens on Linux AF_NETLINK (RTMGRP_LINK | RTMGRP_IPV4_IFADDR)
 *   - Watches /etc/resolv.conf target directory (/tmp or /etc) with inotify so
 *     nameservers written by udhcpc's default.script sync immediately even when
 *     RTM_NEWADDR fires milliseconds before default.script finishes
 *   - Zero periodic wakeups and 0% CPU when Wi-Fi is off/resting or leased
 *   - Debounces carrier-up/no-IP by 150 ms before spawning udhcpc so broker
 *     radio_off (ip addr flush -> ip link set down) can never trigger a race
 *   - Runs udhcpc in its own process group and SIGKILLs the group on carrier
 *     drop so default.script deconfig can never re-assert IFF_UP
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define IFACE_NAME       "wlan0"
#define LOG_PATH         "/run/m6-dhcp.log"
#define HAD_PATH         "/run/m6-dhcp.had"
#define SRC_RESOLV       "/etc/resolv.conf"
#define DST_RESOLV_DIR   "/data/local/br/etc"
#define DST_RESOLV       "/data/local/br/etc/resolv.conf"
#define UDHCPC_SCRIPT    "/usr/share/udhcpc/default.script"

#define DHCP_DEBOUNCE_MS      150
#define RESOLV_RETRY_MS       5000
#define TS_RETRY_COOLDOWN_MS  15000ULL

static int g_sig_pipe[2] = { -1, -1 };
static volatile sig_atomic_t g_stop;
static volatile sig_atomic_t g_chld;
static pid_t g_udhcpc_pid = -1;
static pid_t g_ts_pid = -1;
static int g_ts_running_dir;   /* -1 = wifi-down, +1 = wifi-up, 0 = idle */
static int g_ts_pending_dir;   /* coalesced opposite direction to run on exit */
static int g_ts_last_dir;      /* last direction started (-1, 0, +1) */
static uint64_t g_ts_last_ms;
static char g_last_ip[32];
static uint64_t g_dhcp_arm_ms;
static uint64_t g_resolv_wait_until_ms;
static bool g_resolv_synced_ns;

static const char *cfg_path(const char *env, const char *def)
{
    const char *v = getenv(env);
    return (v && v[0]) ? v : def;
}

static const char *iface_name(void)    { return cfg_path("M6_DHCP_IFACE", IFACE_NAME); }
static const char *log_path(void)      { return cfg_path("M6_DHCP_LOG", LOG_PATH); }
static const char *had_path(void)      { return cfg_path("M6_DHCP_HAD", HAD_PATH); }
static const char *ts_mgr_path(void)   { return cfg_path("M6_TS_MGR", "/usr/sbin/m6-tailscale"); }
static const char *ts_pid_path(void)   { return cfg_path("M6_TS_PIDFILE", "/run/tailscale/tailscaled.pid"); }
static const char *ts_en_path(void)    { return cfg_path("M6_TS_ENABLED", "/data/local/tailscale/enabled"); }

static uint64_t mono_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static void on_sig(int sig)
{
    int saved = errno;
    if (sig == SIGCHLD)
        g_chld = 1;
    else
        g_stop = 1;
    if (g_sig_pipe[1] >= 0) {
        uint8_t b = (uint8_t)sig;
        ssize_t r = write(g_sig_pipe[1], &b, 1);
        (void)r;
    }
    errno = saved;
}

static void dhcp_log(const char *fmt, ...)
{
    int fd = open(log_path(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    time_t now = time(NULL);
    struct tm tm;
    char hdr[48];
    if (localtime_r(&now, &tm))
        strftime(hdr, sizeof hdr, "%Y-%m-%d %H:%M:%S ", &tm);
    else
        snprintf(hdr, sizeof hdr, "%ld ", (long)now);

    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    ssize_t w1 = write(fd, hdr, strlen(hdr));
    if (n > 0) {
        size_t len = (size_t)n < sizeof msg ? (size_t)n : sizeof(msg) - 1;
        ssize_t w2 = write(fd, msg, len);
        (void)w2;
    }
    ssize_t w3 = write(fd, "\n", 1);
    (void)w1;
    (void)w3;
    close(fd);
}

static bool iface_carrier_up(const char *iface)
{
    char path[96];
    snprintf(path, sizeof path, "/sys/class/net/%s/carrier", iface);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    char buf[8] = { 0 };
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0 || buf[0] != '1')
        return false;

    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0)
        return true;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", iface);
    bool up = (ioctl(s, SIOCGIFFLAGS, &ifr) == 0) &&
              ((ifr.ifr_flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING));
    close(s);
    return up;
}

static bool iface_ipv4(const char *iface, char out[32])
{
    out[0] = '\0';
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0)
        return false;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", iface);
    bool ok = false;
    if (ioctl(s, SIOCGIFADDR, &ifr) == 0 && ifr.ifr_addr.sa_family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        if (sin->sin_addr.s_addr != 0 &&
            inet_ntop(AF_INET, &sin->sin_addr, out, 32) != NULL)
            ok = true;
    }
    close(s);
    return ok;
}

static bool file_has_nameserver(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[256];
    bool found = false;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "nameserver ", 11) == 0) {
            found = true;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Copy valid IPv4 nameserver entries from src to dst atomically, prepending
 * fast timeout options. Returns number of nameserver entries written, or -1
 * on error. */
static int sync_resolv_paths(const char *src_path, const char *dst_path)
{
    char dst_copy[PATH_MAX];
    if (snprintf(dst_copy, sizeof dst_copy, "%s", dst_path) >= (int)sizeof dst_copy)
        return -1;
    char *dir = dirname(dst_copy);
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
        return -1;

    FILE *in = fopen(src_path, "r");
    if (!in)
        return -1;

    /* Replace any stale symlink in the Buildroot chroot with a regular file. */
    if (lstat(dst_path, &st) == 0 && S_ISLNK(st.st_mode))
        unlink(dst_path);

    char tmp_path[PATH_MAX];
    if (snprintf(tmp_path, sizeof tmp_path, "%s.tmp.%ld", dst_path, (long)getpid()) >= (int)sizeof tmp_path) {
        fclose(in);
        return -1;
    }

    FILE *out = fopen(tmp_path, "w");
    if (!out) {
        fclose(in);
        return -1;
    }

    int ns_count = 0;
    fputs("options timeout:1 attempts:1\n", out);
    char line[256];
    while (fgets(line, sizeof line, in)) {
        const char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "nameserver", 10) != 0)
            continue;
        p += 10;
        if (*p != ' ' && *p != '\t')
            continue;
        while (*p == ' ' || *p == '\t') p++;
        char ip[32];
        size_t i = 0;
        while (i + 1 < sizeof ip && ((p[i] >= '0' && p[i] <= '9') || p[i] == '.')) {
            ip[i] = p[i];
            i++;
        }
        ip[i] = '\0';
        struct in_addr tmp_addr;
        if (i >= 7 && inet_pton(AF_INET, ip, &tmp_addr) == 1) {
            fprintf(out, "nameserver %s\n", ip);
            ns_count++;
        }
    }
    fclose(in);
    if (fflush(out) != 0 || fclose(out) != 0) {
        unlink(tmp_path);
        return -1;
    }
    if (rename(tmp_path, dst_path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return ns_count;
}

static int sync_resolv(void)
{
    int n = sync_resolv_paths(SRC_RESOLV, DST_RESOLV);
    if (n > 0)
        g_resolv_synced_ns = true;
    return n;
}

static void write_had(const char *ip)
{
    int fd = open(had_path(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    ssize_t w1 = write(fd, ip, strlen(ip));
    ssize_t w2 = write(fd, "\n", 1);
    (void)w1;
    (void)w2;
    close(fd);
}

static void reap_children(void)
{
    int st = 0;
    pid_t r;
    while ((r = waitpid(-1, &st, WNOHANG)) > 0) {
        if (r == g_udhcpc_pid)
            g_udhcpc_pid = -1;
        else if (r == g_ts_pid) {
            g_ts_pid = -1;
            g_ts_running_dir = 0;
        }
    }
}

static void stop_udhcpc(bool immediate)
{
    reap_children();
    if (g_udhcpc_pid <= 0)
        return;
    if (immediate) {
        /* Link is already down: kill the whole udhcpc process group immediately
         * so default.script deconfig can never run `ifconfig wlan0 up`. */
        kill(-g_udhcpc_pid, SIGKILL);
        kill(g_udhcpc_pid, SIGKILL);
        int st = 0;
        while (waitpid(g_udhcpc_pid, &st, 0) < 0 && errno == EINTR) {}
        g_udhcpc_pid = -1;
        return;
    }
    kill(-g_udhcpc_pid, SIGTERM);
    for (int i = 0; i < 20; i++) {
        reap_children();
        if (g_udhcpc_pid <= 0)
            return;
        usleep(25000);
    }
    if (g_udhcpc_pid > 0) {
        kill(-g_udhcpc_pid, SIGKILL);
        kill(g_udhcpc_pid, SIGKILL);
        int st = 0;
        while (waitpid(g_udhcpc_pid, &st, 0) < 0 && errno == EINTR) {}
        g_udhcpc_pid = -1;
    }
}

static void stop_ts(void)
{
    reap_children();
    if (g_ts_pid <= 0)
        return;
    kill(-g_ts_pid, SIGTERM);
    for (int i = 0; i < 20; i++) {
        reap_children();
        if (g_ts_pid <= 0)
            return;
        usleep(25000);
    }
    if (g_ts_pid > 0) {
        kill(-g_ts_pid, SIGKILL);
        kill(g_ts_pid, SIGKILL);
        int st = 0;
        while (waitpid(g_ts_pid, &st, 0) < 0 && errno == EINTR) {}
        g_ts_pid = -1;
        g_ts_running_dir = 0;
    }
}

static void start_udhcpc(void)
{
    reap_children();
    if (g_udhcpc_pid > 0)
        return;
    dhcp_log("carrier, no address: udhcpc");
    const char *iface = iface_name();
    const char *lpath = log_path();
    pid_t pid = fork();
    if (pid < 0)
        return;
    if (pid == 0) {
        (void)setpgid(0, 0);
        int lfd = open(lpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (lfd >= 0) {
            dup2(lfd, 1);
            dup2(lfd, 2);
            if (lfd > 2) close(lfd);
        }
        int nfd = open("/dev/null", O_RDONLY);
        if (nfd >= 0) {
            dup2(nfd, 0);
            if (nfd > 2) close(nfd);
        }
        char *argv[] = {
            (char *)"udhcpc",
            (char *)"-i", (char *)iface,
            (char *)"-f",
            (char *)"-t", (char *)"4",
            (char *)"-T", (char *)"3",
            (char *)"-A", (char *)"8",
            (char *)"-s", (char *)UDHCPC_SCRIPT,
            NULL
        };
        execv("/sbin/udhcpc", argv);
        execvp("udhcpc", argv);
        _exit(127);
    }
    (void)setpgid(pid, pid);
    g_udhcpc_pid = pid;
}

/* Single-flight, transition-latched Tailscale wifi-up / wifi-down notifier.
 * Never double-forks unmanaged children (which previously fed SIGCHLD back into
 * g_sig_pipe and triggered an infinite 0-ms fork storm while tailscaled.pid
 * existed during link-down!). */
static void ts_request(int dir, uint64_t now)
{
    const char *mgr = ts_mgr_path();
    if (access(mgr, X_OK) != 0)
        return;
    reap_children();
    if (g_ts_pid > 0) {
        if (g_ts_running_dir != dir)
            g_ts_pending_dir = dir;
        return;
    }
    if (g_ts_last_dir == dir && now < g_ts_last_ms + TS_RETRY_COOLDOWN_MS)
        return;

    const char *arg = (dir < 0) ? "wifi-down" : "wifi-up";
    pid_t pid = fork();
    if (pid < 0)
        return;
    if (pid == 0) {
        (void)setpgid(0, 0);
        int nfd = open("/dev/null", O_RDWR);
        if (nfd >= 0) {
            dup2(nfd, 0);
            dup2(nfd, 1);
            dup2(nfd, 2);
            if (nfd > 2) close(nfd);
        }
        execl(mgr, "m6-tailscale", arg, (char *)NULL);
        _exit(127);
    }
    (void)setpgid(pid, pid);
    g_ts_pid = pid;
    g_ts_running_dir = dir;
    g_ts_last_dir = dir;
    g_ts_last_ms = now;
    g_ts_pending_dir = 0;
}

/* Reconcile wlan0 carrier + IPv4 + udhcpc + resolv.conf.
 * Returns desired poll() timeout in ms (-1 = sleep infinitely until event). */
static int reconcile(bool resolv_event)
{
    reap_children();
    uint64_t now = mono_ms();
    const char *iface = iface_name();
    const char *had = had_path();
    bool carrier = iface_carrier_up(iface);
    if (!carrier) {
        g_dhcp_arm_ms = 0;
        g_resolv_wait_until_ms = 0;
        g_resolv_synced_ns = false;
        if (g_last_ip[0] || access(had, F_OK) == 0) {
            g_last_ip[0] = '\0';
            unlink(had);
        }
        if (g_ts_pid > 0 && g_ts_running_dir == 1) {
            /* Link dropped while wifi-up is still running: queue wifi-down. */
            g_ts_pending_dir = -1;
        } else if (g_ts_pending_dir == -1 && g_ts_pid <= 0) {
            g_ts_pending_dir = 0;
            if (access(ts_pid_path(), F_OK) == 0)
                ts_request(-1, now);
        } else if (g_ts_last_dir != -1 && access(ts_pid_path(), F_OK) == 0) {
            /* Fire at most once per link-down transition; stay latched at -1
             * until carrier + IPv4 return so SIGCHLD/netlink/inotify can never
             * re-spawn wifi-down in a loop. */
            ts_request(-1, now);
        }
        if (g_udhcpc_pid > 0)
            stop_udhcpc(true);
        return -1;
    }

    char ip[32];
    if (iface_ipv4(iface, ip)) {
        g_dhcp_arm_ms = 0;
        bool ip_changed = (strcmp(g_last_ip, ip) != 0);
        if (ip_changed) {
            snprintf(g_last_ip, sizeof g_last_ip, "%s", ip);
            g_resolv_synced_ns = false;
            g_resolv_wait_until_ms = now + RESOLV_RETRY_MS;
            if (g_ts_last_dir == -1)
                g_ts_last_dir = 0;
            dhcp_log("address %s", ip);
            write_had(ip);
            sync_resolv();
            if (access(ts_en_path(), F_OK) == 0)
                ts_request(1, now);
        } else {
            if (g_ts_pending_dir == 1 && g_ts_pid <= 0) {
                g_ts_pending_dir = 0;
                if (access(ts_en_path(), F_OK) == 0)
                    ts_request(1, now);
            }
            if (resolv_event || !g_resolv_synced_ns || !file_has_nameserver(DST_RESOLV))
                sync_resolv();
        }
        if (!g_resolv_synced_ns && g_resolv_wait_until_ms > now)
            return 200;
        return -1;
    }

    /* Carrier is UP, no IPv4 yet. Debounce 150 ms before spawning udhcpc so
     * m6-wifi-broker radio_off (ip addr flush -> ip link set down) completes
     * without triggering a spurious udhcpc launch. */
    g_last_ip[0] = '\0';
    g_resolv_synced_ns = false;
    g_resolv_wait_until_ms = 0;
    unlink(had);

    if (g_udhcpc_pid > 0)
        return 3000;
    if (g_dhcp_arm_ms == 0) {
        g_dhcp_arm_ms = now;
        return DHCP_DEBOUNCE_MS;
    }
    if (now < g_dhcp_arm_ms + DHCP_DEBOUNCE_MS) {
        int rem = (int)((g_dhcp_arm_ms + DHCP_DEBOUNCE_MS) - now);
        return rem > 0 ? rem : 10;
    }
    g_dhcp_arm_ms = 0;
    start_udhcpc();
    return 3000;
}

static int open_netlink(void)
{
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0)
        return -1;
    struct sockaddr_nl sa;
    memset(&sa, 0, sizeof sa);
    sa.nl_family = AF_NETLINK;
    sa.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR;
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void drain_netlink(int fd)
{
    uint8_t buf[4096];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0)
            break;
    }
}

/* Watch both /etc and the resolved target directory of /etc/resolv.conf
 * (on FiiO M6 /etc/resolv.conf is a symlink to ../tmp/resolv.conf). */
static int open_resolv_inotify(char target_name[NAME_MAX + 1])
{
    snprintf(target_name, NAME_MAX + 1, "resolv.conf");
    int ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ifd < 0)
        return -1;
    uint32_t mask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE;
    (void)inotify_add_watch(ifd, "/etc", mask);
    (void)inotify_add_watch(ifd, "/tmp", mask);

    char resolved[PATH_MAX];
    if (realpath(SRC_RESOLV, resolved) != NULL) {
        char copy_dir[PATH_MAX], copy_base[PATH_MAX];
        snprintf(copy_dir, sizeof copy_dir, "%s", resolved);
        snprintf(copy_base, sizeof copy_base, "%s", resolved);
        const char *d = dirname(copy_dir);
        const char *b = basename(copy_base);
        if (b && b[0])
            snprintf(target_name, NAME_MAX + 1, "%s", b);
        if (d && strcmp(d, "/etc") != 0 && strcmp(d, "/tmp") != 0)
            (void)inotify_add_watch(ifd, d, mask);
    }
    return ifd;
}

static bool drain_resolv_inotify(int ifd, const char *target_name)
{
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    bool matched = false;
    for (;;) {
        ssize_t n = read(ifd, buf, sizeof buf);
        if (n <= 0)
            break;
        ssize_t off = 0;
        while (off < n) {
            const struct inotify_event *ev = (const struct inotify_event *)(buf + off);
            if (ev->len > 0 &&
                (strcmp(ev->name, "resolv.conf") == 0 || strcmp(ev->name, target_name) == 0))
                matched = true;
            off += (ssize_t)sizeof(struct inotify_event) + (ssize_t)ev->len;
        }
    }
    return matched;
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "--sync-resolv") == 0) {
        int n = sync_resolv_paths(argv[2], argv[3]);
        return n >= 0 ? 0 : 1;
    }

    if (pipe2(g_sig_pipe, O_NONBLOCK | O_CLOEXEC) != 0)
        g_sig_pipe[0] = g_sig_pipe[1] = -1;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGCHLD, &sa, NULL);

    int nl_fd = open_netlink();
    char resolv_target[NAME_MAX + 1];
    int in_fd = open_resolv_inotify(resolv_target);
    dhcp_log("native netlink watcher started, carrier=%d", iface_carrier_up(iface_name()) ? 1 : 0);

    int next_tmo = reconcile(false);

    while (!g_stop) {
        struct pollfd pfds[3];
        int nfds = 0;
        int idx_nl = -1, idx_sig = -1, idx_in = -1;
        if (nl_fd >= 0) {
            idx_nl = nfds;
            pfds[nfds].fd = nl_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (g_sig_pipe[0] >= 0) {
            idx_sig = nfds;
            pfds[nfds].fd = g_sig_pipe[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (in_fd >= 0) {
            idx_in = nfds;
            pfds[nfds].fd = in_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }

        int tmo = (nl_fd < 0 && next_tmo < 0) ? 3000 : next_tmo;
        int rc = poll(pfds, (nfds_t)nfds, tmo);
        if (rc < 0 && errno == EINTR)
            continue;

        bool need_reconcile = (rc == 0);
        bool resolv_ev = false;
        if (idx_sig >= 0 && (pfds[idx_sig].revents & POLLIN)) {
            uint8_t drain[32];
            while (read(g_sig_pipe[0], drain, sizeof drain) > 0) {}
            need_reconcile = true;
        }
        if (idx_nl >= 0 && (pfds[idx_nl].revents & POLLIN)) {
            drain_netlink(nl_fd);
            need_reconcile = true;
        }
        if (idx_in >= 0 && (pfds[idx_in].revents & POLLIN)) {
            resolv_ev = drain_resolv_inotify(in_fd, resolv_target);
            if (resolv_ev)
                need_reconcile = true;
        }
        if (g_chld) {
            g_chld = 0;
            reap_children();
            need_reconcile = true;
        }
        if (need_reconcile)
            next_tmo = reconcile(resolv_ev);
    }

    stop_udhcpc(false);
    stop_ts();
    if (nl_fd >= 0) close(nl_fd);
    if (in_fd >= 0) close(in_fd);
    if (g_sig_pipe[0] >= 0) close(g_sig_pipe[0]);
    if (g_sig_pipe[1] >= 0) close(g_sig_pipe[1]);
    return 0;
}
