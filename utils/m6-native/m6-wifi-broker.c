/* SPDX-License-Identifier: GPL-2.0-or-later
 * Event-driven native Wi-Fi broker for FiiO M6.
 *
 * Replaces the 1 Hz polling shell loop in m6-wifi-broker.sh on native Linux:
 *   - Watches <ipc_dir>/req with Linux inotify (0 forks/s, 0% idle CPU)
 *   - Speaks directly to wpa_supplicant over AF_UNIX SOCK_DGRAM (<2 ms RTT)
 *   - Enforces the exact same allowlist, directory lock, credential wipe, and
 *     atomic reply protocol as m6-wifi-broker.sh
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop;
static char g_lock_dir[PATH_MAX];
static bool g_have_lock;

static void on_sig(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void wipe_buf(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
}

static void rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {
        unlink(path);
        return;
    }
    DIR *d = opendir(path);
    if (d) {
        struct dirent *e;
        char child[PATH_MAX];
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if (snprintf(child, sizeof child, "%s/%s", path, e->d_name) < (int)sizeof child)
                rm_rf(child);
        }
        closedir(d);
    }
    rmdir(path);
}

static void release_lock(void)
{
    if (g_have_lock && g_lock_dir[0]) {
        rm_rf(g_lock_dir);
        g_have_lock = false;
    }
}

static bool write_pid_file(const char *lock_dir)
{
    char p[PATH_MAX];
    if (snprintf(p, sizeof p, "%s/pid", lock_dir) >= (int)sizeof p) return false;
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%ld\n", (long)getpid());
    bool ok = n > 0 && write(fd, buf, (size_t)n) == n;
    close(fd);
    return ok;
}

static bool take_lock(const char *base)
{
    if (snprintf(g_lock_dir, sizeof g_lock_dir, "%s/.broker.lock", base) >= (int)sizeof g_lock_dir)
        return false;
    if (mkdir(g_lock_dir, 0755) == 0) {
        g_have_lock = true;
        write_pid_file(g_lock_dir);
        return true;
    }
    char p[PATH_MAX];
    if (snprintf(p, sizeof p, "%s/pid", g_lock_dir) < (int)sizeof p) {
        int fd = open(p, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            char buf[32] = {0};
            ssize_t n = read(fd, buf, sizeof buf - 1);
            close(fd);
            if (n > 0) {
                long old = strtol(buf, NULL, 10);
                if (old > 0 && old != (long)getpid() && kill((pid_t)old, 0) == 0)
                    return false;
            }
        }
    }
    rm_rf(g_lock_dir);
    if (mkdir(g_lock_dir, 0755) == 0) {
        g_have_lock = true;
        write_pid_file(g_lock_dir);
        return true;
    }
    return false;
}

static bool is_digits(const char *s)
{
    if (!s || !*s) return false;
    for (; *s; s++)
        if (*s < '0' || *s > '9') return false;
    return true;
}

static bool read_arg_file_at(int dirfd, const char *name, char *out, size_t maxlen)
{
    out[0] = '\0';
    int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return false;
    }
    ssize_t n = read(fd, out, maxlen + 1);
    close(fd);
    if (n <= 0) { out[0] = '\0'; return true; }
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) n--;
    if ((size_t)n > maxlen) { wipe_buf(out, maxlen + 2); out[0] = '\0'; return false; }
    out[n] = '\0';
    if (strchr(out, '\n') || strchr(out, '\r')) { wipe_buf(out, maxlen + 2); out[0] = '\0'; return false; }
    return true;
}

static void wipe_file_fd(int fd)
{
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 65536) {
        unsigned char zeros[512];
        memset(zeros, 0, sizeof zeros);
        off_t rem = st.st_size;
        (void)lseek(fd, 0, SEEK_SET);
        while (rem > 0) {
            size_t chunk = (size_t)rem < sizeof zeros ? (size_t)rem : sizeof zeros;
            ssize_t w = write(fd, zeros, chunk);
            if (w <= 0) break;
            rem -= w;
        }
    }
    if (ftruncate(fd, 0) < 0) { /* best-effort wipe */ }
}

static void wipe_file_at(int dirfd, const char *name)
{
    int fd = openat(dirfd, name, O_WRONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0) {
        wipe_file_fd(fd);
        close(fd);
    }
}

static void wipe_file(const char *path)
{
    int fd = open(path, O_WRONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0) {
        wipe_file_fd(fd);
        close(fd);
    }
}

static void write_reply(const char *base, const char *id, const char *body)
{
    char tmp[PATH_MAX], dst[PATH_MAX];
    if (snprintf(tmp, sizeof tmp, "%s/res/.reply.tmp.%ld", base, (long)getpid()) >= (int)sizeof tmp) return;
    if (snprintf(dst, sizeof dst, "%s/res/reply", base) >= (int)sizeof dst) return;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0640);
    if (fd < 0) return;
    if (geteuid() == 0 && fchown(fd, 0, 1023) < 0) { /* best-effort */ }
    if (fchmod(fd, 0640) < 0) { /* best-effort */ }
    char hdr[64];
    int hn = snprintf(hdr, sizeof hdr, "id=%s\n", id);
    if (hn > 0) { ssize_t w = write(fd, hdr, (size_t)hn); (void)w; }
    if (body && body[0]) {
        size_t blen = strlen(body);
        ssize_t w = write(fd, body, blen);
        (void)w;
        if (body[blen - 1] != '\n') {
            w = write(fd, "\n", 1);
            (void)w;
        }
    }
    close(fd);
    rename(tmp, dst);
}

static int wpa_talk(const char *cmd, char *out, size_t cap)
{
    const char *override = getenv("M6_WPA_SOCK");
    const char *socks[5];
    int ns = 0;
    if (override && override[0]) socks[ns++] = override;
    socks[ns++] = "/run/ws/wlan0";
    socks[ns++] = "/run/wpa_supplicant/wlan0";
    socks[ns++] = "/data/misc/wifi/sockets/wlan0";
    socks[ns] = NULL;

    if (cap < 2) return -1;
    out[0] = '\0';
    int fd = -1;
    for (int i = 0; socks[i] && fd < 0; i++) {
        if (access(socks[i], F_OK) != 0) continue;
        int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (s < 0) return -1;
        /* Abstract autobind address so wpa_supplicant can reply without /tmp files */
        struct sockaddr_un local = { .sun_family = AF_UNIX };
        if (bind(s, (struct sockaddr *)&local, sizeof(sa_family_t)) < 0) {
            close(s);
            return -1;
        }
        struct sockaddr_un a;
        memset(&a, 0, sizeof a);
        a.sun_family = AF_UNIX;
        snprintf(a.sun_path, sizeof a.sun_path, "%s", socks[i]);
        if (connect(s, (struct sockaddr *)&a, sizeof a) == 0)
            fd = s;
        else
            close(s);
    }
    if (fd < 0) return -1;
    if (send(fd, cmd, strlen(cmd), 0) < 0) { close(fd); return -1; }
    struct pollfd p = { .fd = fd, .events = POLLIN };
    int pr;
    do { pr = poll(&p, 1, 2000); } while (pr < 0 && errno == EINTR && !g_stop);
    if (pr <= 0 || !(p.revents & POLLIN)) { close(fd); return -1; }
    ssize_t n = recv(fd, out, cap - 1, 0);
    close(fd);
    if (n < 0) return -1;
    out[n] = '\0';
    if (n > 3 && out[0] >= '0' && out[0] <= '9' && out[3] == ' ')
        memmove(out, out + 4, (size_t)n - 3);
    return 0;
}

static bool wlan_is_up(void)
{
    FILE *ff = fopen("/sys/class/net/wlan0/flags", "r");
    unsigned int fl = 0;
    bool up = ff && fscanf(ff, "%x", &fl) == 1 && (fl & 1u);
    if (ff) fclose(ff);
    return up;
}

static int run_sh_timeout(const char *cmd, int timeout_ms)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        (void)setpgid(0, 0);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); if (devnull > 2) close(devnull); }
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    (void)setpgid(pid, pid);
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    int st = 0;
    while (!g_stop) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (r < 0 && errno != EINTR) return -1;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed_ms = (now.tv_sec - start.tv_sec) * 1000L + (now.tv_nsec - start.tv_nsec) / 1000000L;
        if (elapsed_ms >= timeout_ms) {
            kill(-pid, SIGKILL);
            kill(pid, SIGKILL);
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
            return -1;
        }
        struct timespec ts = { 0, 25000000L };
        nanosleep(&ts, NULL);
    }
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return -1;
}

static bool wlan_link_set(bool up)
{
    /* Skip privileged netdev mutation when running under host mock socket tests */
    const char *mock = getenv("M6_WPA_SOCK");
    if ((mock && mock[0]) || access("/sys/class/net/wlan0", F_OK) != 0)
        return true;
    if (!up) {
        /* Terminate udhcpc first without racing its async `ifconfig wlan0 0.0.0.0`
         * deconfig script (BusyBox `ifconfig <if> 0.0.0.0` implicitly sets IFF_UP
         * and would re-power the SCSC Maxwell radio right after `link set down`). */
        (void)run_sh_timeout(
            "killall -KILL udhcpc 2>/dev/null || true; "
            "ip addr flush dev wlan0 2>/dev/null || true; "
            "ip link set wlan0 down 2>/dev/null || /sbin/ip link set wlan0 down 2>/dev/null || ifconfig wlan0 down 2>/dev/null || true",
            8000);
        return !wlan_is_up();
    }
    (void)run_sh_timeout(
        "ip link set wlan0 up 2>/dev/null || /sbin/ip link set wlan0 up 2>/dev/null || ifconfig wlan0 up 2>/dev/null || true",
        8000);
    for (int i = 0; i < 30; i++) {
        if (wlan_is_up()) return true;
        struct timespec ts = { 0, 50000000L };
        nanosleep(&ts, NULL);
    }
    return wlan_is_up();
}

static const char *ts_mgr_path(void)
{
    const char *env = getenv("M6_TS_MGR");
    if (env && env[0]) return env;
    return "/usr/sbin/m6-tailscale";
}

static bool valid_ts_key(const char *s)
{
    if (!s || !s[0]) return false;
    size_t len = strlen(s);
    if (len > 256) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 0x20 || c >= 0x7f) return false;
    }
    return true;
}

static int run_ts_cmd(const char *subcmd, const char *arg, char *out, size_t cap, int timeout_ms)
{
    const char *mgr = ts_mgr_path();
    if (out && cap > 0) out[0] = '\0';
    if (access(mgr, X_OK) != 0) return -1;

    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        int nfd = open("/dev/null", O_RDONLY);
        if (nfd >= 0) { dup2(nfd, 0); if (nfd > 2) close(nfd); }
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        close(pfd[0]);
        close(pfd[1]);
        if (arg) execl(mgr, mgr, subcmd, arg, (char *)NULL);
        else execl(mgr, mgr, subcmd, (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    size_t used = 0;
    bool timed_out = false;
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (!g_stop) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed_ms = (now.tv_sec - start.tv_sec) * 1000L + (now.tv_nsec - start.tv_nsec) / 1000000L;
        int left = timeout_ms - (int)elapsed_ms;
        if (left <= 0) { kill(pid, SIGKILL); timed_out = true; break; }
        struct pollfd p = { .fd = pfd[0], .events = POLLIN };
        int pr = poll(&p, 1, left > 250 ? 250 : left);
        if (pr < 0) { if (errno == EINTR) continue; break; }
        if (pr == 0) continue;
        char buf[512];
        ssize_t n = read(pfd[0], buf, sizeof buf);
        if (n <= 0) break;
        if (out && used + 1 < cap) {
            size_t take = (size_t)n < cap - 1 - used ? (size_t)n : cap - 1 - used;
            memcpy(out + used, buf, take);
            used += take;
            out[used] = '\0';
        }
    }
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (timed_out) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void spawn_ts_bg(const char *subcmd)
{
    const char *mgr = ts_mgr_path();
    if (access(mgr, X_OK) != 0) return;
    pid_t p1 = fork();
    if (p1 == 0) {
        pid_t p2 = fork();
        if (p2 == 0) {
            int nfd = open("/dev/null", O_RDWR);
            if (nfd >= 0) { dup2(nfd, 0); dup2(nfd, 1); dup2(nfd, 2); if (nfd > 2) close(nfd); }
            execl(mgr, mgr, subcmd, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    } else if (p1 > 0) {
        int st = 0;
        waitpid(p1, &st, 0);
    }
}

static void dhcp_kick(void)
{
    if (access("/data/misc/wifi/sockets/wlan0", F_OK) == 0 &&
        access("/run/ws/wlan0", F_OK) != 0)
        return;
    /* When the native netlink m6-dhcp-service owns wlan0, only nudge an already
     * running udhcpc instead of spawning a competing unmanaged udhcpc. */
    if (access("/run/m6-dhcp.log", F_OK) == 0) {
        (void)run_sh_timeout("killall -USR1 udhcpc 2>/dev/null || true", 3000);
        return;
    }
    (void)run_sh_timeout(
        "(killall -USR2 udhcpc 2>/dev/null && killall -USR1 udhcpc 2>/dev/null) || "
        "(udhcpc -i wlan0 -n -q >/dev/null 2>&1 &)",
        3000);
}

static void sweep_stale(const char *req_dir)
{
    time_t now = time(NULL);
    DIR *d = opendir(req_dir);
    if (!d) return;
    struct dirent *e;
    char p[PATH_MAX];
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (snprintf(p, sizeof p, "%s/%s", req_dir, e->d_name) >= (int)sizeof p) continue;
        struct stat st;
        if (lstat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (now - st.st_mtime > 60) rm_rf(p);
    }
    closedir(d);
}

static bool handle_one(const char *base, const char *req_dir, const char *name)
{
    if (name[0] == '.') return false;
    const char *dot = strchr(name, '.');
    if (!dot || dot == name || !dot[1]) return false;

    char id[32], op[64];
    size_t idlen = (size_t)(dot - name);
    if (idlen >= sizeof id) return false;
    memcpy(id, name, idlen);
    id[idlen] = '\0';
    if (!is_digits(id)) return false;
    snprintf(op, sizeof op, "%s", dot + 1);

    char src[PATH_MAX], claim[PATH_MAX];
    if (snprintf(src, sizeof src, "%s/%s", req_dir, name) >= (int)sizeof src) return false;
    struct stat st;
    if (lstat(src, &st) != 0 || !S_ISDIR(st.st_mode)) return false;
    if (snprintf(claim, sizeof claim, "%s/.claim.%s.%ld", base, id, (long)getpid()) >= (int)sizeof claim)
        return false;
    if (rename(src, claim) != 0) return false;

    char a2[164], a3[164], a4[516];
    a2[0] = a3[0] = a4[0] = '\0';
    bool ok2 = false, ok3 = false, ok4 = false;
    int claim_fd = open(claim, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (claim_fd >= 0) {
        ok2 = read_arg_file_at(claim_fd, "a2", a2, 160);
        ok3 = read_arg_file_at(claim_fd, "a3", a3, 160);
        ok4 = read_arg_file_at(claim_fd, "a4", a4, 512);
        wipe_file_at(claim_fd, "a4");
        close(claim_fd);
    }
    rm_rf(claim);

    char cmd[1024];
    cmd[0] = '\0';
    bool valid = ok2 && ok3 && ok4;
    bool is_dhcp = false, is_radio_off = false, is_radio_on = false;
    bool is_ts = false, is_ts_authkey = false;
    const char *ts_subcmd = NULL;
    int ts_timeout_ms = 15000;
    char ts_key[264];
    ts_key[0] = '\0';

    if (valid) {
        if (!strcmp(op, "dhcp")) {
            is_dhcp = true;
        } else if (!strcmp(op, "radio_off")) {
            is_radio_off = true;
        } else if (!strcmp(op, "radio_on")) {
            is_radio_on = true;
        } else if (!strcmp(op, "ts_status")) {
            is_ts = true; ts_subcmd = "status"; ts_timeout_ms = 10000;
        } else if (!strcmp(op, "ts_enable")) {
            is_ts = true; ts_subcmd = "enable"; ts_timeout_ms = 15000;
        } else if (!strcmp(op, "ts_disable")) {
            is_ts = true; ts_subcmd = "disable"; ts_timeout_ms = 15000;
        } else if (!strcmp(op, "ts_login")) {
            is_ts = true; ts_subcmd = "login"; ts_timeout_ms = 15000;
        } else if (!strcmp(op, "ts_logout")) {
            is_ts = true; ts_subcmd = "logout"; ts_timeout_ms = 15000;
        } else if (!strcmp(op, "ts_authkey")) {
            if (valid_ts_key(a4)) {
                is_ts = true;
                is_ts_authkey = true;
                ts_subcmd = "authkey";
                ts_timeout_ms = 20000;
                snprintf(ts_key, sizeof ts_key, "%s", a4);
            } else {
                valid = false;
            }
        } else if (!strcmp(op, "status") || !strcmp(op, "scan") || !strcmp(op, "scan_results") ||
                   !strcmp(op, "list_networks") || !strcmp(op, "disconnect") || !strcmp(op, "reconnect") ||
                   !strcmp(op, "save_config") || !strcmp(op, "add_network")) {
            snprintf(cmd, sizeof cmd, "%s", op);
        } else if (!strcmp(op, "select_network") || !strcmp(op, "remove_network")) {
            if (is_digits(a2)) snprintf(cmd, sizeof cmd, "%s %s", op, a2);
            else valid = false;
        } else if (!strcmp(op, "enable_network")) {
            if (!strcmp(a2, "all") || is_digits(a2)) snprintf(cmd, sizeof cmd, "%s %s", op, a2);
            else valid = false;
        } else if (!strcmp(op, "set")) {
            if (!strcmp(a2, "update_config") && !strcmp(a3, "1"))
                snprintf(cmd, sizeof cmd, "set update_config 1");
            else valid = false;
        } else if (!strcmp(op, "set_network")) {
            bool k_ok = !strcmp(a3, "ssid") || !strcmp(a3, "psk") ||
                        !strcmp(a3, "key_mgmt") || !strcmp(a3, "scan_ssid");
            bool v_ok = a4[0] != '\0';
            for (const char *p = a4; v_ok && *p; p++) {
                unsigned char c = (unsigned char)*p;
                if (c < 0x20 || c == 0x7f) v_ok = false;
            }
            if (v_ok && !strcmp(a3, "key_mgmt")) {
                v_ok = !strcmp(a4, "NONE") || !strcmp(a4, "WPA-PSK") ||
                       !strcmp(a4, "WPA-EAP") || !strcmp(a4, "SAE");
            } else if (v_ok && !strcmp(a3, "scan_ssid")) {
                v_ok = !strcmp(a4, "0") || !strcmp(a4, "1");
            }
            if (is_digits(a2) && k_ok && v_ok)
                snprintf(cmd, sizeof cmd, "set_network %s %s %s", a2, a3, a4);
            else valid = false;
        } else {
            valid = false;
        }
    }

    wipe_buf(a2, sizeof a2);
    wipe_buf(a3, sizeof a3);
    wipe_buf(a4, sizeof a4);

    if (!valid) {
        wipe_buf(ts_key, sizeof ts_key);
        write_reply(base, id, "FAIL\n");
        wipe_buf(cmd, sizeof cmd);
        return true;
    }

    if (is_ts) {
        char out[16384];
        int rc = -1;
        if (is_ts_authkey) {
            char keypath[PATH_MAX];
            if (snprintf(keypath, sizeof keypath, "%s/.tskey.%ld", base, (long)getpid()) < (int)sizeof keypath) {
                int kfd = open(keypath, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
                if (kfd >= 0) {
                    size_t kl = strlen(ts_key);
                    bool wok = (write(kfd, ts_key, kl) == (ssize_t)kl && write(kfd, "\n", 1) == 1);
                    close(kfd);
                    wipe_buf(ts_key, sizeof ts_key);
                    if (wok) rc = run_ts_cmd(ts_subcmd, keypath, out, sizeof out, ts_timeout_ms);
                    wipe_file(keypath);
                    unlink(keypath);
                } else {
                    wipe_buf(ts_key, sizeof ts_key);
                }
            } else {
                wipe_buf(ts_key, sizeof ts_key);
            }
        } else {
            rc = run_ts_cmd(ts_subcmd, NULL, out, sizeof out, ts_timeout_ms);
        }
        write_reply(base, id, (rc >= 0 && out[0]) ? out : (rc == 0 ? "OK\n" : "FAIL\n"));
        return true;
    }

    if (is_dhcp) {
        dhcp_kick();
        write_reply(base, id, "OK\n");
        return true;
    }

    if (is_radio_off) {
        char out[256];
        bool was_up = wlan_is_up();
        (void)wpa_talk("DISCONNECT", out, sizeof out);
        bool ok = wlan_link_set(false);
        /* On native Linux, m6-dhcp-service watches netlink and triggers a single
         * deduplicated wifi-down on link drop; only trigger directly here if
         * wlan0 was already down (no netlink transition) or m6-dhcp-service is absent. */
        if ((!was_up || access("/run/m6-dhcp.log", F_OK) != 0) &&
            access("/run/tailscale/tailscaled.pid", F_OK) == 0)
            spawn_ts_bg("wifi-down");
        write_reply(base, id, ok ? "OK\n" : "FAIL\n");
        return true;
    }

    if (is_radio_on) {
        char out[256];
        if (!wlan_link_set(true)) {
            write_reply(base, id, "FAIL\n");
            return true;
        }
        (void)wpa_talk("ENABLE_NETWORK all", out, sizeof out);
        int rc = wpa_talk("RECONNECT", out, sizeof out);
        if (rc != 0) rc = wpa_talk("PING", out, sizeof out);
        /* On native Linux, m6-dhcp-service brings up DHCP on carrier-up and
         * launches Tailscale once IPv4 is assigned; avoid racing before association. */
        if (rc == 0 && access("/run/m6-dhcp.log", F_OK) != 0) {
            dhcp_kick();
            if (access("/data/local/tailscale/enabled", F_OK) == 0)
                spawn_ts_bg("wifi-up");
        }
        write_reply(base, id, rc == 0 ? "OK\n" : "FAIL\n");
        return true;
    }

    /* Upper-case ONLY the leading verb token so SSID/PSK preserve case. */
    for (char *p = cmd; *p && *p != ' '; p++)
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');

    char out[16384];
    int rc = wpa_talk(cmd, out, sizeof out);
    wipe_buf(cmd, sizeof cmd);
    write_reply(base, id, rc == 0 ? out : "FAIL\n");
    return true;
}

static void drain_requests(const char *base, const char *req_dir)
{
    for (int pass = 0; pass < 8 && !g_stop; pass++) {
        DIR *d = opendir(req_dir);
        if (!d) return;
        bool any = false;
        struct dirent *e;
        while ((e = readdir(d)) != NULL && !g_stop) {
            if (handle_one(base, req_dir, e->d_name))
                any = true;
        }
        closedir(d);
        if (!any) break;
    }
}

int main(void)
{
    const char *base = getenv("M6_WIFI_IPC_DIR");
    if (!base || !base[0]) base = "/data/local/gabagool/wifi-ipc";

    umask(027);
    char req_dir[PATH_MAX], res_dir[PATH_MAX];
    if (snprintf(req_dir, sizeof req_dir, "%s/req", base) >= (int)sizeof req_dir ||
        snprintf(res_dir, sizeof res_dir, "%s/res", base) >= (int)sizeof res_dir)
        return 1;
    mkdir(base, 0755);
    mkdir(req_dir, 0770);
    mkdir(res_dir, 0750);
    if (geteuid() == 0) {
        if (chown(base, 0, 0) < 0) { /* best-effort */ }
        if (chmod(base, 0755) < 0) { /* best-effort */ }
        if (chown(req_dir, 0, 1023) < 0) { /* best-effort */ }
        if (chmod(req_dir, 0770) < 0) { /* best-effort */ }
        if (chown(res_dir, 0, 1023) < 0) { /* best-effort */ }
        if (chmod(res_dir, 0750) < 0) { /* best-effort */ }
    }

    if (!take_lock(base)) {
        fprintf(stderr, "m6-wifi-broker: another instance is running\n");
        return 0;
    }
    atexit(release_lock);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    int ifd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (ifd < 0) {
        perror("m6-wifi-broker: inotify_init1");
        return 1;
    }
    if (inotify_add_watch(ifd, req_dir, IN_MOVED_TO | IN_CREATE) < 0) {
        perror("m6-wifi-broker: inotify_add_watch");
        close(ifd);
        return 1;
    }

    sweep_stale(req_dir);
    drain_requests(base, req_dir);

    struct timespec last_sweep;
    clock_gettime(CLOCK_MONOTONIC, &last_sweep);
    char ibuf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));

    while (!g_stop) {
        struct pollfd pfd = { .fd = ifd, .events = POLLIN };
        int pr = poll(&pfd, 1, 60000);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            while (read(ifd, ibuf, sizeof ibuf) > 0) {}
            drain_requests(base, req_dir);
        }
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec - last_sweep.tv_sec >= 60) {
            sweep_stale(req_dir);
            last_sweep = now;
        }
    }

    close(ifd);
    release_lock();
    return 0;
}
