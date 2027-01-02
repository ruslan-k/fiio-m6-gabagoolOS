/* GabagoolOS networking. Plain POSIX on purpose: no Rockbox headers, so
 * open/read/write are the C library's, not Rockbox's path-rewriting wrappers.
 * Wi-Fi uses HiBy's own tools (wpa_cli, udhcpc, ntpdate, thttpd, shairport). */
#define _GNU_SOURCE 1                   /* strcasestr */
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include "config.h"
#ifdef FIIO_M6_LINUX
#include "m6-card.h"
#endif
#include <unistd.h>
#include "sloppy_net.h"
#include "sloppy_keyfiles.h"
#include "sloppy_ota.h"
#include "sloppy_png.h"
#include "sloppy_stream.h"

#ifndef SL_RB_DIR
#ifdef ROCKBOX_DIR
#define SL_RB_DIR ROCKBOX_DIR
#else
#define SL_RB_DIR "/.rockbox"
#endif
#endif

/* sloppy.c's log (sloppy.h, which this plain-POSIX file doesn't include):
 * the radio's HTTPS setup says there what it found */
void sl_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
#define NET_DEMO 1                       /* no radio: a pretend one */
#endif
#ifdef __APPLE__
/* older macOS has no pipe2() (newer SDKs declare one): the simulator and
 * the UI tests build here, so use our own either way */
#define pipe2 sl_pipe2
static int pipe2(int fd[2], int flags)
{
    if (pipe(fd)) return -1;
    if (flags & O_CLOEXEC) { fcntl(fd[0], F_SETFD, FD_CLOEXEC); fcntl(fd[1], F_SETFD, FD_CLOEXEC); }
    return 0;
}
#endif

static uint32_t net_ms(void)
{
    static uint64_t t0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ms = (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    uint64_t base = __atomic_load_n(&t0, __ATOMIC_RELAXED);
    if (!base)
    {
        base = ms ? ms : 1;
        uint64_t zero = 0;
        if (!__atomic_compare_exchange_n(&t0, &zero, base, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            base = zero;
    }
    return (uint32_t)(ms - base + 1u);
}

static void net_sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) && errno == EINTR) {}
}

/* On-demand RFC 6762 mDNS (.local) IPv4 A-record resolver: zero daemon, zero idle battery.
 * Sends a QU (unicast-response) A query to 224.0.0.251:5353 and also listens briefly on
 * multicast 5353 so both unicast- and multicast-replying responders work on any LAN or AP. */
#define MDNS_CACHE_N 8
#define MDNS_TTL_MS  1800000u
#define MDNS_MISS_TTL_MS 30000u
static pthread_mutex_t mdns_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { char host[256], ip[20]; uint32_t at_ms; bool miss; } mdns_cache[MDNS_CACHE_N];

static bool mdns_is_local(const char *host)
{
    if (!host || !host[0]) return false;
    size_t n = strlen(host);
    while (n > 0 && host[n - 1] == '.') n--;
    if (n < 7 || n > 253) return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)host[i] <= 0x20 || host[i] == 0x7f) return false;
    return !strncasecmp(host + n - 6, ".local", 6) && host[n - 7] != '.';
}
static void mdns_norm_host(const char *in, char *out, size_t cap)
{
    size_t n = in ? strlen(in) : 0;
    while (n > 0 && in[n - 1] == '.') n--;
    if (n >= cap) n = cap - 1;
    for (size_t i = 0; i < n; i++) out[i] = (char)tolower((unsigned char)in[i]);
    out[n] = '\0';
}
static void mdns_cache_drop(const char *host)
{
    char norm[256];
    mdns_norm_host(host, norm, sizeof norm);
    pthread_mutex_lock(&mdns_lock);
    for (int i = 0; i < MDNS_CACHE_N; i++)
        if (mdns_cache[i].host[0] && !strcmp(mdns_cache[i].host, norm)) mdns_cache[i].host[0] = '\0';
    pthread_mutex_unlock(&mdns_lock);
}
static void mdns_cache_set_miss(const char *host)
{
    char norm[256];
    mdns_norm_host(host, norm, sizeof norm);
    uint32_t ts = net_ms();
    pthread_mutex_lock(&mdns_lock);
    int slot = 0;
    uint32_t oldest = 0;
    for (int i = 0; i < MDNS_CACHE_N; i++)
    {
        if (!mdns_cache[i].host[0] || !strcmp(mdns_cache[i].host, norm)) { slot = i; break; }
        uint32_t age = ts - mdns_cache[i].at_ms;
        if (age >= oldest) { oldest = age; slot = i; }
    }
    snprintf(mdns_cache[slot].host, sizeof mdns_cache[slot].host, "%s", norm);
    mdns_cache[slot].ip[0] = '\0';
    mdns_cache[slot].at_ms = ts;
    mdns_cache[slot].miss = true;
    pthread_mutex_unlock(&mdns_lock);
}
static bool mdns_cache_is_miss(const char *host)
{
    if (!mdns_is_local(host)) return false;
    char norm[256];
    mdns_norm_host(host, norm, sizeof norm);
    uint32_t now = net_ms();
    bool miss = false;
    pthread_mutex_lock(&mdns_lock);
    for (int i = 0; i < MDNS_CACHE_N; i++)
    {
        if (mdns_cache[i].host[0] && !strcmp(mdns_cache[i].host, norm) && mdns_cache[i].miss &&
            (uint32_t)(now - mdns_cache[i].at_ms) < MDNS_MISS_TTL_MS)
        {
            miss = true;
            break;
        }
    }
    pthread_mutex_unlock(&mdns_lock);
    return miss;
}
void sl_net_mdns_reset(void)
{
    pthread_mutex_lock(&mdns_lock);
    memset(mdns_cache, 0, sizeof mdns_cache);
    pthread_mutex_unlock(&mdns_lock);
}
static int mdns_encode_qname(const char *host, uint8_t *out, size_t cap)
{
    size_t w = 0;
    const char *p = host;
    while (*p)
    {
        if (*p == '.') { p++; if (!*p) break; return -1; }
        const char *dot = strchr(p, '.');
        size_t l = dot ? (size_t)(dot - p) : strlen(p);
        if (l == 0 || l > 63 || w + 1 + l + 1 > cap) return -1;
        out[w++] = (uint8_t)l;
        memcpy(out + w, p, l);
        w += l;
        if (!dot) break;
        p = dot + 1;
    }
    if (w == 0 || w + 1 > cap) return -1;
    out[w++] = 0;
    return (int)w;
}
static int mdns_decode_name(const uint8_t *buf, size_t len, size_t off, char *out, size_t cap)
{
    size_t p = off, end_off = 0, w = 0;
    bool jumped = false;
    int jumps = 0;
    if (cap) out[0] = '\0';
    while (p < len)
    {
        uint8_t lab = buf[p];
        if (lab == 0)
        {
            if (cap) out[w] = '\0';
            return (int)(jumped ? end_off : p + 1);
        }
        if ((lab & 0xC0) == 0xC0)
        {
            if (p + 1 >= len || ++jumps > 16) return -1;
            size_t ptr = ((size_t)(lab & 0x3F) << 8) | (size_t)buf[p + 1];
            if (ptr >= len) return -1;
            if (!jumped) { end_off = p + 2; jumped = true; }
            p = ptr;
            continue;
        }
        if (lab & 0xC0) return -1;
        if (p + 1 + lab > len) return -1;
        if (w > 0)
        {
            if (w + 1 >= cap) return -1;
            out[w++] = '.';
        }
        if (w + lab >= cap) return -1;
        for (size_t i = 0; i < lab; i++)
            out[w++] = (char)tolower((unsigned char)buf[p + 1 + i]);
        p += 1 + lab;
    }
    return -1;
}
static bool mdns_parse_reply(const uint8_t *buf, size_t len, const char *want_norm, char *ip_out, size_t ip_cap)
{
    if (len < 12) return false;
    uint16_t flags = (uint16_t)((buf[2] << 8) | buf[3]);
    if (!(flags & 0x8000)) return false; /* must be a response (QR=1) */
    uint16_t qd = (uint16_t)((buf[4] << 8) | buf[5]);
    uint16_t an = (uint16_t)((buf[6] << 8) | buf[7]);
    uint16_t ns = (uint16_t)((buf[8] << 8) | buf[9]);
    uint16_t ar = (uint16_t)((buf[10] << 8) | buf[11]);
    size_t off = 12;
    char nm[256];
    for (uint16_t i = 0; i < qd; i++)
    {
        int nx = mdns_decode_name(buf, len, off, nm, sizeof nm);
        if (nx < 0 || (size_t)nx + 4 > len) return false;
        off = (size_t)nx + 4;
    }
    uint32_t total_rr = (uint32_t)an + (uint32_t)ns + (uint32_t)ar;
    if (total_rr > 64) total_rr = 64;
    for (uint32_t i = 0; i < total_rr && off < len; i++)
    {
        int nx = mdns_decode_name(buf, len, off, nm, sizeof nm);
        if (nx < 0 || (size_t)nx + 10 > len) return false;
        off = (size_t)nx;
        uint16_t rtype = (uint16_t)((buf[off] << 8) | buf[off + 1]);
        uint16_t rclass = (uint16_t)(((buf[off + 2] << 8) | buf[off + 3]) & 0x7FFF);
        uint32_t ttl = ((uint32_t)buf[off + 4] << 24) | ((uint32_t)buf[off + 5] << 16) |
                       ((uint32_t)buf[off + 6] << 8) | (uint32_t)buf[off + 7];
        uint16_t rdlen = (uint16_t)((buf[off + 8] << 8) | buf[off + 9]);
        off += 10;
        if (off + rdlen > len) return false;
        if (rtype == 1 && rclass == 1 && rdlen == 4 && ttl > 0 && !strcmp(nm, want_norm))
        {
            uint8_t a = buf[off], b = buf[off + 1], c = buf[off + 2], d = buf[off + 3];
            if (a != 0 && a != 127 && a < 224)
            {
                snprintf(ip_out, ip_cap, "%u.%u.%u.%u", (unsigned)a, (unsigned)b, (unsigned)c, (unsigned)d);
                return true;
            }
        }
        off += rdlen;
    }
    return false;
}
static bool mdns_pick_iface_ip(struct in_addr *out)
{
    /* Ask the kernel's route table first (no packet sent for UDP connect). */
    int rfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (rfd >= 0)
    {
        struct sockaddr_in dst, src;
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(5353);
        dst.sin_addr.s_addr = inet_addr("224.0.0.251");
        socklen_t slen = sizeof src;
        if (connect(rfd, (struct sockaddr *)&dst, sizeof dst) == 0 &&
            getsockname(rfd, (struct sockaddr *)&src, &slen) == 0 &&
            src.sin_addr.s_addr != 0 && (ntohl(src.sin_addr.s_addr) >> 24) != 127)
        {
            *out = src.sin_addr;
            close(rfd);
            return true;
        }
        close(rfd);
    }
    struct ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa) != 0) return false;
    int best_score = 0;
    for (struct ifaddrs *p = ifa; p; p = p->ifa_next)
    {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
        if (!(p->ifa_flags & IFF_UP) || (p->ifa_flags & IFF_LOOPBACK)) continue;
        if (!(p->ifa_flags & IFF_MULTICAST)) continue;
        struct in_addr ip = ((struct sockaddr_in *)p->ifa_addr)->sin_addr;
        uint32_t h = ntohl(ip.s_addr);
        int score = 1;
        if (p->ifa_flags & IFF_RUNNING) score += 4;
        if ((h >> 16) != 0xA9FEu) score += 2; /* prefer non-APIPA */
        if (p->ifa_name)
        {
            if (!strncmp(p->ifa_name, "wlan", 4) || !strncmp(p->ifa_name, "wl", 2)) score += 16;
            else if (!strncmp(p->ifa_name, "eth", 3) || !strncmp(p->ifa_name, "en", 2)) score += 12;
            else if (!strncmp(p->ifa_name, "docker", 6) || !strncmp(p->ifa_name, "br-", 3) ||
                     !strncmp(p->ifa_name, "veth", 4) || !strncmp(p->ifa_name, "virbr", 5)) score = 1;
        }
        if (score > best_score) { best_score = score; *out = ip; }
    }
    freeifaddrs(ifa);
    return best_score > 0;
}
static bool sl_mdns_resolve(const char *host, char *ip_out, size_t ip_cap, const volatile bool *stop, bool *from_cache)
{
    if (from_cache) *from_cache = false;
    if (!mdns_is_local(host)) return false;
    char norm[256];
    mdns_norm_host(host, norm, sizeof norm);
    uint32_t now = net_ms();
    pthread_mutex_lock(&mdns_lock);
    for (int i = 0; i < MDNS_CACHE_N; i++)
    {
        if (mdns_cache[i].host[0] && !strcmp(mdns_cache[i].host, norm))
        {
            if (mdns_cache[i].miss)
            {
                if ((uint32_t)(now - mdns_cache[i].at_ms) < MDNS_MISS_TTL_MS)
                {
                    pthread_mutex_unlock(&mdns_lock);
                    return false;
                }
                mdns_cache[i].host[0] = '\0';
                continue;
            }
            if ((uint32_t)(now - mdns_cache[i].at_ms) < MDNS_TTL_MS)
            {
                snprintf(ip_out, ip_cap, "%s", mdns_cache[i].ip);
                pthread_mutex_unlock(&mdns_lock);
                if (from_cache) *from_cache = true;
                return true;
            }
        }
    }
    pthread_mutex_unlock(&mdns_lock);

    uint8_t pkt[300];
    memset(pkt, 0, 12);
    uint16_t txid = (uint16_t)((now ^ (uint32_t)getpid() ^ 0x5A3Cu) & 0xFFFFu);
    if (!txid) txid = 1;
    pkt[0] = (uint8_t)(txid >> 8);
    pkt[1] = (uint8_t)(txid & 0xFF);
    pkt[5] = 1; /* QDCOUNT = 1 */
    int qlen = mdns_encode_qname(norm, pkt + 12, sizeof pkt - 16);
    if (qlen < 0) return false;
    size_t plen = 12u + (size_t)qlen;
    pkt[plen++] = 0; pkt[plen++] = 1;    /* QTYPE = A */
    pkt[plen++] = 0x80; pkt[plen++] = 1; /* QCLASS = IN | QU (unicast response) */

    int ufd = socket(AF_INET, SOCK_DGRAM, 0);
    if (ufd < 0) return false;
    fcntl(ufd, F_SETFD, FD_CLOEXEC);
    fcntl(ufd, F_SETFL, O_NONBLOCK);
    unsigned char ttl = 255;
    (void)setsockopt(ufd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct in_addr if_ip;
    bool have_if = mdns_pick_iface_ip(&if_ip);
    if (have_if) (void)setsockopt(ufd, IPPROTO_IP, IP_MULTICAST_IF, &if_ip, sizeof if_ip);

    /* Optional multicast receiver on :5353 in case a LAN responder ignores the QU bit */
    int mfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (mfd >= 0)
    {
        fcntl(mfd, F_SETFD, FD_CLOEXEC);
        fcntl(mfd, F_SETFL, O_NONBLOCK);
        int one = 1;
        (void)setsockopt(mfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
        (void)setsockopt(mfd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
        struct sockaddr_in baddr;
        memset(&baddr, 0, sizeof baddr);
        baddr.sin_family = AF_INET;
        baddr.sin_port = htons(5353);
        baddr.sin_addr.s_addr = htonl(INADDR_ANY);
        struct ip_mreq mreq;
        memset(&mreq, 0, sizeof mreq);
        mreq.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
        mreq.imr_interface.s_addr = have_if ? if_ip.s_addr : htonl(INADDR_ANY);
        if (bind(mfd, (struct sockaddr *)&baddr, sizeof baddr) != 0 ||
            setsockopt(mfd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof mreq) != 0)
        {
            close(mfd);
            mfd = -1;
        }
    }

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(5353);
    dst.sin_addr.s_addr = inet_addr("224.0.0.251");

    bool ok = false;
    uint32_t start = net_ms();
    int sent = 0;
    uint8_t rbuf[1536];
    while (!ok && !(stop && *stop))
    {
        uint32_t elapsed = net_ms() - start;
        if (sent == 0 || (sent == 1 && elapsed >= 350u))
        {
            (void)sendto(ufd, pkt, plen, 0, (struct sockaddr *)&dst, sizeof dst);
            sent++;
        }
        if (elapsed >= 950u) break;
        struct pollfd pfds[2];
        int nfds = 0;
        pfds[nfds].fd = ufd; pfds[nfds].events = POLLIN; pfds[nfds].revents = 0; nfds++;
        if (mfd >= 0) { pfds[nfds].fd = mfd; pfds[nfds].events = POLLIN; pfds[nfds].revents = 0; nfds++; }
        int rc = poll(pfds, (nfds_t)nfds, 100);
        if (rc <= 0) continue;
        for (int k = 0; k < nfds && !ok; k++)
        {
            if (!(pfds[k].revents & POLLIN)) continue;
            for (int r = 0; r < 8 && !ok; r++)
            {
                ssize_t n = recv(pfds[k].fd, rbuf, sizeof rbuf, 0);
                if (n <= 0) break;
                if (mdns_parse_reply(rbuf, (size_t)n, norm, ip_out, ip_cap)) ok = true;
            }
        }
    }
    close(ufd);
    if (mfd >= 0) close(mfd);

    if (ok)
    {
        uint32_t ts = net_ms();
        bool ip_changed = true;
        pthread_mutex_lock(&mdns_lock);
        int slot = 0;
        uint32_t oldest = 0;
        for (int i = 0; i < MDNS_CACHE_N; i++)
        {
            if (!mdns_cache[i].host[0] || !strcmp(mdns_cache[i].host, norm)) { slot = i; break; }
            uint32_t age = ts - mdns_cache[i].at_ms;
            if (age >= oldest) { oldest = age; slot = i; }
        }
        if (!strcmp(mdns_cache[slot].host, norm) && !mdns_cache[slot].miss &&
            !strcmp(mdns_cache[slot].ip, ip_out))
            ip_changed = false;
        snprintf(mdns_cache[slot].host, sizeof mdns_cache[slot].host, "%s", norm);
        snprintf(mdns_cache[slot].ip, sizeof mdns_cache[slot].ip, "%s", ip_out);
        mdns_cache[slot].at_ms = ts;
        mdns_cache[slot].miss = false;
        pthread_mutex_unlock(&mdns_lock);
        if (ip_changed) sl_log("mdns: %s -> %s", norm, ip_out);
    }
    return ok;
}
static int sl_net_resolve(const char *host, const char *port, const struct addrinfo *hints,
                          struct addrinfo **out, const volatile bool *stop, bool *from_cache)
{
    if (from_cache) *from_cache = false;
    char ip[24];
    bool cached = false;
    if (sl_mdns_resolve(host, ip, sizeof ip, stop, &cached))
    {
        struct addrinfo nh = *hints;
        nh.ai_family = AF_INET;
        nh.ai_flags |= AI_NUMERICHOST;
        int r = getaddrinfo(ip, port, &nh, out);
        if (r == 0 && *out)
        {
            if (from_cache) *from_cache = cached;
            return 0;
        }
    }
    return getaddrinfo(host, port, hints, out);
}

/* the card root as the C library sees it (Rockbox's "/"). In USB mode there is
 * none: a root nothing can be made under, so nothing writes to the empty mount point. */
#define NET_NO_CARD "/dev/null/card-away"
static const char *net_root(void)
{
#if defined(SLOPPY_NET_TEST)
    return getenv("SL_NET_ROOT");
#elif defined(SIMULATOR)
    extern const char *sim_root_dir;
    extern volatile bool sim_card_away;
    return sim_card_away ? NET_NO_CARD : sim_root_dir;
#elif defined(FIIO_M6_LINUX)
    return m6_card_ready() ? PIVOT_ROOT : NET_NO_CARD;
#else
    extern bool usb_card_away(void);      /* usb-hiby-gadget.c */
    return usb_card_away() ? NET_NO_CARD : "/data/mnt/sd_0";
#endif
}

/* the card root, for the other plain-POSIX files (sloppy_png.c) */
const char *sl_net_card_root(void) { return net_root(); }

/* The program's full path, found before fork(): the child of a threaded
 * process may only make async-signal-safe calls, and execvp's PATH search
 * can allocate, which deadlocks if another thread held the heap lock. */
static bool net_path(const char *name, char *path, size_t n)
{
    static const char *const dirs[] = { "/usr/sbin/", "/usr/bin/", "/sbin/", "/bin/" };
    if (strchr(name, '/')) { snprintf(path, n, "%s", name); return true; }
    for (unsigned i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
    {
        snprintf(path, n, "%s%s", dirs[i], name);
        if (!access(path, X_OK)) return true;
    }
    return false;
}

/* The host in an address, an IPv6 one's brackets off. */
static const char *url_host(const char *url, size_t *n)
{
    const char *s = strstr(url, "://");
    s = s ? s + 3 : url;
    bool v6 = *s == '[';
    s += v6;
    *n = strcspn(s, v6 ? "]" : ":/?#");
    return s;
}
bool sl_net_same_host(const char *a, const char *b)
{
    size_t n, m;
    a = url_host(a, &n);
    b = url_host(b, &m);
    return n && n == m && !strncasecmp(a, b, n);
}

/* Why the last program could not start, for the Wi-Fi error in the log. */
static char net_start_error[64];
static void net_start_failed(const char *name)
{
    snprintf(net_start_error, sizeof net_start_error, "%s: %s", name, strerror(errno));
}

/* Programs start with vfork(): fork() reserves a copy of the whole process and
 * fails with ENOMEM on the R1 once playback buffers and the library are loaded.
 * The children only make system calls before execv(), as vfork needs. */

/* Run a program, keep up to cap-1 bytes of what it prints. Returns its exit
 * status, or -1 when it could not run or took longer than timeout_ms. */
static int net_run(char *out, size_t cap, int timeout_ms, const char *const argv[])
{
    int fd[2];
    char path[128];
    if (out && cap) out[0] = '\0';
    if (!net_path(argv[0], path, sizeof path)) return -1;
    if (pipe2(fd, O_CLOEXEC)) { net_start_failed(argv[0]); return -1; }   /* no other child keeps it */
    pid_t pid = vfork();
    if (pid < 0) { net_start_failed(argv[0]); close(fd[0]); close(fd[1]); return -1; }
    if (pid == 0)
    {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(fd[1], 1);
        dup2(null, 2);
        for (int i = 3; i < 256; i++) close(i);
        execv(path, (char *const *)argv);
        _exit(127);
    }
    close(fd[1]);
    size_t n = 0;
    bool timed_out = false;
    uint32_t until = net_ms() + (uint32_t)timeout_ms;
    for (;;)
    {
        int left = (int)(until - net_ms());
        if (left <= 0) { kill(pid, SIGKILL); timed_out = true; break; }
        struct pollfd p = { fd[0], POLLIN, 0 };
        if (poll(&p, 1, left) <= 0) continue;
        char buf[512];
        ssize_t r = read(fd[0], buf, sizeof buf);
        if (r <= 0) break;
        if (out && n + 1 < cap)
        {
            size_t take = (size_t)r < cap - 1 - n ? (size_t)r : cap - 1 - n;
            memcpy(out + n, buf, take);
            n += take;
            out[n] = '\0';
        }
    }
    close(fd[0]);
    int status;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (timed_out) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static __attribute__((unused)) int net_sh(char *out, size_t cap, int timeout_ms, const char *cmd)
{
    const char *argv[] = { "/bin/sh", "-c", cmd, NULL };
    return net_run(out, cap, timeout_ms, argv);
}

/* a program that keeps running on its own; returns its pid */
static __attribute__((unused)) pid_t net_spawn(const char *const argv[])
{
    char path[128];
    if (!net_path(argv[0], path, sizeof path)) return -1;
    pid_t pid = vfork();
    if (pid < 0) net_start_failed(argv[0]);
    if (pid == 0)
    {
        setsid();
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0); dup2(null, 1); dup2(null, 2);
        for (int i = 3; i < 256; i++) close(i);
        execv(path, (char *const *)argv);
        _exit(127);
    }
    return pid;
}

static void net_reap(pid_t *pid)
{
    if (*pid <= 0) return;
    kill(*pid, SIGTERM);
    for (int i = 0; i < 20 && waitpid(*pid, NULL, WNOHANG) == 0; i++) net_sleep_ms(50);
    if (waitpid(*pid, NULL, WNOHANG) == 0) { kill(*pid, SIGKILL); waitpid(*pid, NULL, 0); }
    *pid = 0;
}

/* The first address that is not loopback, as text; empty when none. */
static void net_local_ip(char *ip, size_t n)
{
    ip[0] = '\0';
    struct ifaddrs *list, *a;
    if (getifaddrs(&list)) return;
    for (a = list; a; a = a->ifa_next)
    {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if ((a->ifa_flags & IFF_LOOPBACK) || !(a->ifa_flags & IFF_UP)) continue;
        inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, ip, n);
        if (!strcmp(a->ifa_name, "wlan0")) break;          /* the radio wins */
    }
    freeifaddrs(list);
}

/* the wireless chip */
/* The PMIC's SoC id picks the Wi-Fi chip: X1600E has the Broadcom, X1600EN and
 * X1600HN an AIC8800D40. The 1.6 PMIC driver writes no id. The file is read as
 * hex whichever way it is written ("0x4a00", "4a00" or decimal 18944). */
int sl_net_soc_fake = -1;
int sl_net_soc_parse(const char *b)
{
    while (*b == ' ' || *b == '\t') b++;
    if (!*b || *b == '\n') return -1;
    char *end;
    if (b[0] == '0' && (b[1] == 'x' || b[1] == 'X')) return (int)strtol(b + 2, NULL, 16);
    long d = strtol(b, &end, 10);
    if (end != b && (*end == '\0' || *end == '\n' || *end == ' ') && (d == 0x0a00 || d == 0x4a00 || d == 0x4900)) return (int)d;
    return (int)strtol(b, NULL, 16);
}
int sl_net_soc_id(void)
{
    static int id = -2;
    if (sl_net_soc_fake >= 0) return sl_net_soc_fake;
    if (id != -2) return id;
    id = -1;
#ifndef NET_DEMO
    FILE *f = fopen("/sys/module/axp2101/parameters/detected_soc_id", "r");
    if (f)
    {
        char b[32];
        if (fgets(b, sizeof b, f)) id = sl_net_soc_parse(b);
        fclose(f);
    }
#endif
    return id;
}
const char *sl_net_soc_name(int id)
{
    return id == 0x0a00 ? "X1600E" : id == 0x4a00 ? "X1600EN" : id == 0x4900 ? "X1600HN" : "unknown";
}
int sl_net_aic_fake = -2;
bool sl_net_wireless_aic(void)
{
    int id = sl_net_soc_id();
    if (id == 0x4a00 || id == 0x4900) return true;
    if (id >= 0 || sl_net_soc_fake >= 0) return false;
#ifndef NET_DEMO
    /* no id (the 1.6 PMIC driver): an AIC chip on the SDIO bus says so too */
    static int sdio = -1;
    if (sdio < 0)
    {
        sdio = 0;
        FILE *f = popen("cat /sys/bus/sdio/devices/*/vendor 2>/dev/null", "r");
        if (f)
        {
            char b[16];
            while (fgets(b, sizeof b, f)) if (strtol(b, NULL, 16) == 0xc8a1) sdio = 1;
            pclose(f);
        }
    }
    return sdio == 1;
#else
    return false;
#endif
}
/* HiBy 2.0's AIC power gate is on this system and its base driver loaded:
 * 1 yes, 0 the scripts are missing (a boot menu built on 1.6), -1 they are
 * here but aic8800_bsp failed to load at boot. */
int sl_net_aic_state(void)
{
    if (sl_net_aic_fake != -2) return sl_net_aic_fake;
#ifdef NET_DEMO
    return 0;
#else
    if (access("/usr/bin/aic_radio.sh", R_OK) || access("/usr/bin/bt_enable_aic.sh", R_OK) ||
        access("/module_driver/aic8800_fdrv.load", R_OK)) return 0;
    char b[16] = "";
    FILE *f = fopen("/run/r1_wireless_loaded", "r");   /* written by aic8800_bsp.r1 when it is done */
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = '\0'; fclose(f); }
    return strncmp(b, "fail", 4) ? 1 : -1;
#endif
}
#ifdef FIIO_M6_LINUX
bool sl_net_wifi_up(void);
#endif
bool sl_net_wireless_unsupported(void)
{
#ifdef FIIO_M6_LINUX
    /* Never block the UI thread on broker IPC here; wlan0 presence is O(1) and
     * actual supplicant state is fetched asynchronously on wf_worker. */
    return access("/sys/class/net/wlan0", F_OK) != 0;
#else
    return sl_net_wireless_aic() && sl_net_aic_state() != 1;
#endif
}
void sl_net_wireless_probe(char *out, size_t n)
{
#ifdef FIIO_M6_LINUX
    snprintf(out, n, "M6 SCSC wireless: broker IPC (%s)",
             access("/sys/class/net/wlan0", F_OK) == 0 ? "wlan0 present" : "wlan0 absent");
    return;
#endif
    int id = sl_net_soc_id();
    char drivers[160] = "";
#ifndef NET_DEMO
    size_t used = 0;
    static const char *const mods[] = { "cywdhd", "bcmdhd", "aic8800_bsp", "aic8800_fdrv", "aic8800_btlpm" };
    for (unsigned i = 0; i < sizeof mods / sizeof mods[0]; i++)
    {
        char p[64];
        snprintf(p, sizeof p, "/sys/module/%s", mods[i]);
        if (!access(p, F_OK) && used + strlen(mods[i]) + 2 < sizeof drivers)
            used += (size_t)snprintf(drivers + used, sizeof drivers - used, "%s%s", used ? " " : "", mods[i]);
    }
#endif
    char sid[16] = "not reported";
    if (id >= 0) snprintf(sid, sizeof sid, "0x%04x", id);
    snprintf(out, n, "soc id %s (%s), %s chip; driver modules: %s", sid, sl_net_soc_name(id),
             !sl_net_wireless_aic() ? (id < 0 ? "an unknown" : "the Broadcom") :
             sl_net_aic_state() == 1 ? "an AIC8800D40 (HiBy 2.0 drivers)" :
             sl_net_aic_state() == 0 ? "an AIC8800D40 (no driver: needs the 2.0 boot menu)" :
             "an AIC8800D40 (its driver failed to load)",
             drivers[0] ? drivers : "none loaded");
}

/* Wi-Fi */
static const char *wifi_last_error;
const char *sl_net_wifi_last_error(void)
{
    static char both[128];
    if (!net_start_error[0]) return wifi_last_error ? wifi_last_error : "";
    snprintf(both, sizeof both, "%s (%s)", wifi_last_error ? wifi_last_error : "failed",
             net_start_error);
    return both;
}
/* What the kernel said when the radio would not attach: the bind error,
 * which driver holds the chip, the rfkill switches and the driver's last
 * kernel lines. Read on the UI side once the job is done. */
static char wifi_detail[320];
const char *sl_net_wifi_detail(void) { return wifi_detail; }
#ifdef NET_DEMO
static bool demo_on, demo_connected = true;   /* joins "Home network" when on */
static char demo_ssid[33] = "Home network";
static const struct sl_wifi_ap demo_aps[] = {
    { "Home network", -48, true, true }, { "Coffee shop", -67, false, false },
    { "Neighbours 5G", -79, true, false },
};
bool sl_net_wifi_power(bool on)
{
    if (on && sl_net_wireless_unsupported()) { wifi_last_error = "this R1's AIC8800 wireless chip is not supported yet"; return false; }
    demo_on = on; if (!on) demo_connected = false; return true;
}
bool sl_net_wifi_radio_missing(void) { return false; }
bool sl_net_ssh_active(void) { return false; }
void sl_net_wifi_status(struct sl_wifi_status *s)
{
    memset(s, 0, sizeof *s);
    s->on = demo_on;
    s->connected = demo_on && demo_connected;
    if (s->connected)
    {
        strncpy(s->ssid, demo_ssid, sizeof s->ssid - 1);
        net_local_ip(s->ip, sizeof s->ip);
        if (!s->ip[0]) strcpy(s->ip, "192.168.1.42");
    }
}
int sl_net_wifi_scan(struct sl_wifi_ap *aps, int max)
{
    int n = 0;
    if (!demo_on) return 0;
    for (; n < max && n < (int)(sizeof demo_aps / sizeof demo_aps[0]); n++) aps[n] = demo_aps[n];
    return n;
}
void sl_net_wifi_cancel_scan(void) {}
bool sl_net_wifi_connect(const char *ssid, const char *psk) { return sl_net_wifi_connect_ex(ssid, psk, false); }
bool sl_net_wifi_connect_ex(const char *ssid, const char *psk, bool hidden)
{
    (void)psk; (void)hidden;
    if (!demo_on) return false;
    strncpy(demo_ssid, ssid, sizeof demo_ssid - 1);
    demo_connected = true;
    return true;
}
bool sl_net_wifi_forget(const char *ssid)
{
    if (!strcmp(ssid, demo_ssid)) demo_connected = false;
    return true;
}
bool sl_net_ntp(void) { return false; }
long sl_net_clock_shifted;               /* the simulator's: what the clock was last moved by */
bool sl_net_clock_shift(long secs) { sl_net_clock_shifted = secs; return true; }
/* the pretend internet: an AutoEq index with one pair of headphones, and their profile */
char sl_net_demo_url[512];                /* the last address asked for, for the tests */
const char *sl_net_demo_fail;            /* an address with this in it does not answer */
int sl_net_get(const char *url, char *out, size_t cap)
{
    snprintf(sl_net_demo_url, sizeof sl_net_demo_url, "%s", url);
    if (sl_net_demo_fail && strstr(url, sl_net_demo_fail)) return -1;
    const char *body = strstr(url, "ip-api.com") ? "gb\n" : strstr(url, "name=nothing") ? "[]" : strstr(url, "lrclib.net/api/search") ?
        "[{\"id\":1,\"trackName\":\"Night Drive\",\"artistName\":\"Mira Sol\",\"albumName\":\"Blue Hours\",\"duration\":240.0,"
        "\"instrumental\":false,\"plainLyrics\":\"Streetlights hum\\nThe harbor holds its breath\",\"syncedLyrics\":\"[00:01.00]Streetlights hum\\n[00:05.00]The harbor holds its breath\"},"
        "{\"id\":2,\"trackName\":\"Night Drive (Live)\",\"artistName\":\"Mira Sol\",\"albumName\":\"Live at the Harbor\",\"duration\":262.0,"
        "\"instrumental\":false,\"plainLyrics\":\"Streetlights hum\",\"syncedLyrics\":\"[00:02.00]Streetlights hum\"},"
        "{\"id\":3,\"trackName\":\"Night Drive\",\"artistName\":\"Mira Sol\",\"albumName\":null,\"duration\":241.0,"
        "\"instrumental\":false,\"plainLyrics\":\"Streetlights hum, the words alone\",\"syncedLyrics\":null}]" :
        strstr(url, "INDEX.md") ?
        "# Index\n\n- [Other Phones](./src/over-ear/Other%20Phones) by src\n"
        "- [Test Phones](./oratory1990/over-ear/Test%20Phones) by oratory1990\n" :
        strstr(url, "radio-browser") ?
        "[{\"changeuuid\":\"a\",\"name\":\"Test FM\",\"url\":\"x\",\"url_resolved\":\"/tmp/sloppy-radio-test.mp2\","
        "\"tags\":\"jazz,soul\",\"countrycode\":\"GB\",\"bitrate\":32},"
        "{\"changeuuid\":\"b\",\"name\":\"Caf\\u00e9 \\\"Noir\\\"\",\"url_resolved\":\"nowhere\",\"tags\":\"\",\"countrycode\":\"FR\",\"bitrate\":0},"
        "{\"changeuuid\":\"c\",\"name\":\"Backup FM\",\"url\":\"/tmp/sloppy-radio-test.mp2\",\"url_resolved\":\"https://nowhere\",\"bitrate\":64},"
        "{\"changeuuid\":\"d\",\"name\":\"AAC FM\",\"url_resolved\":\"/tmp/sloppy-radio-test.aac\",\"codec\":\"AAC\",\"bitrate\":64}]" :
        strstr(url, "Test%20Phones%20ParametricEQ.txt") ?
        "Preamp: -3.0 dB\nFilter 1: ON LSC Fc 105 Hz Gain 3.0 dB Q 0.70\nFilter 2: ON PK Fc 2000 Hz Gain -2.0 dB Q 1.00\n" : NULL;
    if (!body) return -1;
    snprintf(out, cap, "%s", body);
    return (int)strlen(out);
}
void sl_net_share_stop(void) {}
#else
#ifdef FIIO_M6_LINUX
/* The player only ever has the two bind-mounted directories below; it cannot
 * run wpa_cli itself, because its client socket would land in the player's own
 * /tmp where the supplicant (another mount namespace) can never answer. The
 * broker outside the sandbox is the only wpa_cli caller; see
 * utils/m6-native/m6-wifi-broker.sh. Args travel as files a2/a3/a4 inside the
 * request dir, so quoted SSIDs/PSKs need no dir-name encoding. One request at
 * a time: a single shared reply file cannot serve two callers. */
#define WIFI_REQ "/run/wifi/req"
#define WIFI_RES "/run/wifi/res/reply"

static int wpa(char *out, size_t cap, const char *a1, const char *a2, const char *a3, const char *a4)
{
    static unsigned seq;
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    char tmpdir[64], dir[64], path[96], reply[8192];
    unsigned id;
    FILE *f;
    int i, rc = -1;
    const char *args[3] = { a2, a3, a4 };

    if (!a1 || !out || !cap) return -1;
    pthread_mutex_lock(&lock);
    id = ((unsigned)getpid() << 16) ^ (++seq * 2654435761u >> 8);
    if (!id) id = ++seq;
    snprintf(tmpdir, sizeof tmpdir, WIFI_REQ "/.tmp.%u", id);
    snprintf(dir, sizeof dir, WIFI_REQ "/%u.%s", id, a1);
    if (mkdir(tmpdir, 0700) == 0)
    {
        bool wrote_ok = true;
        for (i = 0; i < 3; i++)
        {
            if (!args[i]) continue;
            snprintf(path, sizeof path, "%s/a%d", tmpdir, i + 2);
            int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
            if (fd < 0) { wrote_ok = false; break; }
            size_t len = strlen(args[i]);
            ssize_t wr = write(fd, args[i], len);
            close(fd);
            if (wr != (ssize_t)len) { wrote_ok = false; break; }
        }
        if (wrote_ok && rename(tmpdir, dir) == 0)
        {
            /* Native inotify broker typically replies in <2 ms; poll fast first,
             * then back off to 50 ms up to 4 s (10 s for radio_off/radio_on,
             * 20 s for ts_* tailscale commands). */
            static const useconds_t waits[] = { 2000, 5000, 10000, 20000, 40000, 50000 };
            unsigned max_us = !strncmp(a1, "ts_", 3) ? 20000000u :
                              (!strcmp(a1, "radio_off") || !strcmp(a1, "radio_on")) ? 10000000u :
                              4000000u;
            unsigned elapsed_us = 0;
            for (i = 0; rc != 0; i++)
            {
                size_t n = 0;
                if ((f = fopen(WIFI_RES, "r")))
                {
                    n = fread(reply, 1, sizeof reply - 1, f);
                    fclose(f);
                }
                reply[n] = '\0';
                if (n && !strncmp(reply, "id=", 3) && (unsigned)strtoul(reply + 3, NULL, 10) == id)
                {
                    const char *body = strchr(reply, '\n');
                    if (body)
                    {
                        snprintf(out, cap, "%s", body + 1);
                        rc = 0;
                    }
                }
                if (!rc || elapsed_us >= max_us) break;
                useconds_t w = waits[i < (int)(sizeof waits / sizeof waits[0]) ? i : (int)(sizeof waits / sizeof waits[0]) - 1];
                usleep(w);
                elapsed_us += (unsigned)w;
            }
            /* Best-effort cleanup if the broker never claimed the request. */
            for (i = 0; i < 3; i++)
            {
                if (!args[i]) continue;
                snprintf(path, sizeof path, "%s/a%d", dir, i + 2);
                unlink(path);
            }
            rmdir(dir);
        }
        else
        {
            for (i = 0; i < 3; i++)
            {
                if (!args[i]) continue;
                snprintf(path, sizeof path, "%s/a%d", tmpdir, i + 2);
                unlink(path);
            }
            rmdir(tmpdir);
        }
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

static bool wpa_ready(void)
{
    char out[256];
    return wpa(out, sizeof out, "status", NULL, NULL, NULL) == 0 &&
           strstr(out, "wpa_state=") != NULL;
}
#else
static int wpa(char *out, size_t cap, const char *a1, const char *a2, const char *a3, const char *a4)
{
    const char *argv[] = { "wpa_cli", "-i", "wlan0", a1, a2, a3, a4, NULL };
    return net_run(out, cap, 8000, argv);
}

static bool wpa_ready(void)
{
    char out[32];
    const char *argv[] = { "wpa_cli", "-i", "wlan0", "ping", NULL };
    return net_run(out, sizeof out, 1500, argv) == 0 && !strncmp(out, "PONG", 4);
}
#endif

#ifndef SIMULATOR
/* The M6 page drives the Linux supplicant directly; uisimulator has its own. */
bool sl_net_wifi_up(void) { return wpa_ready(); }
#endif

static bool wpa_ok(const char *a1, const char *a2, const char *a3, const char *a4)
{
    char out[256];
    return wpa(out, sizeof out, a1, a2, a3, a4) == 0 && !strncmp(out, "OK", 2);
}

/* wpa_cli expects a quoted string, with embedded quotes and backslashes
 * escaped. SSIDs and passwords are user input, so do not build a shell line. */
static bool wpa_quote(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    if (cap < 3) return false;
    dst[n++] = '"';
    for (; *src; src++)
    {
        if (n + 3 >= cap) return false;
        if (*src == '"' || *src == '\\') dst[n++] = '\\';
        dst[n++] = *src;
    }
    dst[n++] = '"';
    dst[n] = '\0';
    return true;
}

/* wpa_cli prints SSIDs with \xNN, \\ and \" escapes */
static void wpa_unescape(char *dst, size_t n, const char *src, size_t len)
{
    size_t o = 0;
    for (size_t i = 0; i < len && o + 1 < n; i++)
    {
        if (src[i] == '\\' && i + 1 < len)
        {
            if (src[i + 1] == 'x' && i + 3 < len)
            {
                char hex[3] = { src[i + 2], src[i + 3], 0 };
                dst[o++] = (char)strtol(hex, NULL, 16);
                i += 3;
                continue;
            }
            i++;
        }
        dst[o++] = src[i];
    }
    dst[o] = '\0';
}

/* look up ssid in an already-fetched list_networks output: its id, or -1 */
static int wpa_saved_id_in(const char *list, const char *ssid)
{
    const char *line = strchr(list, '\n');           /* skip the header */
    while (line && *++line)
    {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        const char *tab = memchr(line, '\t', len);
        if (tab)
        {
            const char *tab2 = memchr(tab + 1, '\t', len - (size_t)(tab + 1 - line));
            char name[33];
            wpa_unescape(name, sizeof name, tab + 1, tab2 ? (size_t)(tab2 - tab - 1) : len - (size_t)(tab + 1 - line));
            if (!strcmp(name, ssid)) return atoi(line);
        }
        line = end;
    }
    return -1;
}

/* the saved network with this name: its id, or -1 */
static int wpa_saved_id(const char *ssid)
{
    char out[4096];
    if (wpa(out, sizeof out, "list_networks", NULL, NULL, NULL)) return -1;
    return wpa_saved_id_in(out, ssid);
}

/* An AIC8800 unit on the 2.0 system: HiBy's power gate. wifi_on.sh loads the
 * driver and starts the supplicant and DHCP; wifi_off.sh unloads it. No SDIO bind. */
static bool aic_wifi_power(bool on)
{
    if (on)
    {
        /* wifi_on.sh copies /etc/wpa_supplicant_default.conf, which 2.0
         * does not ship, when the saved one is missing; write the file
         * HiBy's S52wifi_aic_init_config would */
        net_sh(NULL, 0, 3000,
               "[ -s /usr/data/wpa_supplicant.conf ] || printf 'ctrl_interface=/var/run/wpa_supplicant\\n"
               "update_config=1\\ncountry=GB\\n' > /usr/data/wpa_supplicant.conf");
        /* it waits up to 10 s for the boot-time driver, 5 s for wlan0 and
         * 5 s for the supplicant; DHCP goes on in the background */
        if (net_sh(NULL, 0, 30000, "/usr/bin/wifi_on.sh >/dev/null 2>&1"))
        {
            wifi_last_error = "stock wifi_on.sh failed (AIC8800)";
            net_sh(wifi_detail, sizeof wifi_detail, 3000,
                   "echo \"base $(cat /run/r1_wireless_loaded 2>/dev/null); gate $(ls /run 2>/dev/null | grep aic_ | tr '\\n' ' ')\";"
                   "dmesg 2>/dev/null | grep -i -E 'aic|wlan|sdio' | tail -n 3");
            return false;
        }
        for (int i = 0; i < 20; i++)
        {
            if (wpa_ready()) return true;
            net_sleep_ms(500);
        }
        wifi_last_error = "wpa_supplicant did not answer";
        return false;
    }
    const char *off[] = { "/usr/bin/wifi_off.sh", NULL };
    int rc = net_run(NULL, 0, 15000, off);
    if (rc || wpa_ready()) {
        wifi_last_error = "stock wifi_off.sh failed or service stayed up";
        return false;
    }
    return true;
}

static void wifi_status(struct sl_wifi_status *s, char *state, size_t n);
/* wifi_up.sh's udhcpc asks before the link is up, then waits 3 s between asks
 * and 20 s after three: once the supplicant has joined, make it ask at once. */
static void wifi_dhcp_nudge(void)
{
    struct sl_wifi_status st;
    char state[24];
    for (int i = 0; i < 16; i++)          /* up to 8 s: a saved network joins in about 4 */
    {
        net_sleep_ms(500);
        wifi_status(&st, state, sizeof state);
        if (st.connected) return;
        if (!strcmp(state, "COMPLETED"))
        {
            net_sh(NULL, 0, 3000, "killall -USR1 udhcpc");
            return;
        }
    }
}

#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
/* Publish active 2.4 GHz Wi-Fi frequency (MHz, or 0 when off/disconnected) to
 * m6-bt-a2dp so Bluetooth AFH avoids overlapping the live Wi-Fi channel. */
static void m6_publish_wifi_freq(unsigned freq_mhz)
{
    static int last_freq = -1;
    int val = (freq_mhz >= 2412u && freq_mhz <= 2484u) ? (int)freq_mhz : 0;
    if (val == last_freq)
        return;
    if (access("/usr/data", W_OK) != 0)
        return;
    int fd = open("/usr/data/m6-wifi-freq.tmp",
                  O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0640);
    if (fd < 0)
        return;
    char buf[16];
    int n = snprintf(buf, sizeof buf, "%d\n", val);
    bool ok = (n > 0 && write(fd, buf, (size_t)n) == n);
    close(fd);
    if (ok && rename("/usr/data/m6-wifi-freq.tmp", "/usr/data/m6-wifi-freq") == 0)
        last_freq = val;
    else
        unlink("/usr/data/m6-wifi-freq.tmp");
}
#else
static void m6_publish_wifi_freq(unsigned freq_mhz) { (void)freq_mhz; }
#endif

bool sl_net_wifi_power(bool on)
{
#ifdef FIIO_M6_LINUX
    wifi_last_error = NULL;
    if (!on) {
        m6_publish_wifi_freq(0);
        if (!wpa_ok("radio_off", NULL, NULL, NULL) &&
            !wpa_ok("disconnect", NULL, NULL, NULL)) {
            wifi_last_error = "Wi-Fi radio off failed";
            return false;
        }
        return true;
    }
    /* Power wlan0 back up via the root broker, re-enable saved networks, and
     * ask supplicant to reconnect if any exist; succeed whenever the supplicant
     * answers so scan works even with 0 saved APs. */
    if (!wpa_ok("radio_on", NULL, NULL, NULL)) {
        (void)wpa_ok("enable_network", "all", NULL, NULL);
        (void)wpa_ok("reconnect", NULL, NULL, NULL);
        if (!wpa_ready()) {
            wifi_last_error = "wpa_supplicant did not answer";
            return false;
        }
    }
    return true;
#endif
    wifi_last_error = NULL;
    net_start_error[0] = '\0';
    wifi_detail[0] = '\0';
    /* an AIC8800 unit without HiBy 2.0's driver: bind nothing */
    if (on && sl_net_wireless_unsupported()) { wifi_last_error = "this R1's AIC8800 wireless chip is not supported yet"; return false; }
    if (sl_net_wireless_aic()) return aic_wifi_power(on);
    if (on)
    {
        /* Shut down a supplicant left by HiBy or an earlier Rockbox run
         * before binding the radio. wifi_down.sh may itself unbind SDIO;
         * doing this after the bind can remove wlan0 again. */
        const char *down[] = { "wifi_down.sh", NULL };
        net_run(NULL, 0, 5000, down);

        /* Older boot menus unbind SDIO; the bind below is the only, unreliable, way back.
         * Run the stock init step first: on some boots the bind node needs it. */
        const char *init[] = { "/etc/init.d/S43wifi_bcm_init_config", "start", NULL };
        net_run(NULL, 0, 5000, init);
        /* wifi_down.sh (the bootloader runs it too) ends with "rfkill block wifi" and
         * only wifi_up.sh, after the bind, unblocks: unblock first, wait for the SDIO bus. */
        net_sh(NULL, 0, 3000, "rfkill unblock wifi");
        for (int i = 0; i < 30 && access("/sys/bus/sdio/devices/mmc0:0001:2", F_OK); i++)
            net_sleep_ms(100);
        if (access("/sys/class/net/wlan0", F_OK))
        {
            if (access("/sys/bus/sdio/drivers/bcmsdh_sdmmc/bind", W_OK)) {
                wifi_last_error = "Wi-Fi driver bind node missing";
                return false;
            }
            if (net_sh(NULL, 0, 3000,
                       "echo mmc0:0001:2 > /sys/bus/sdio/drivers/bcmsdh_sdmmc/bind")) {
                wifi_last_error = access("/sys/bus/sdio/devices/mmc0:0001:2", F_OK) ?
                                  "SDIO radio bind failed: radio not on the bus" :
                                  "SDIO radio bind failed";
                net_sh(wifi_detail, sizeof wifi_detail, 3000,
                       "{ echo mmc0:0001:2 > /sys/bus/sdio/drivers/bcmsdh_sdmmc/bind; } 2>&1 | tail -n 1;"
                       "d=$(readlink /sys/bus/sdio/devices/mmc0:0001:2/driver 2>/dev/null);"
                       "echo \"driver ${d##*/}; rfkill $(cat /sys/class/rfkill/*/state 2>/dev/null | tr '\\n' ' ')\";"
                       "dmesg 2>/dev/null | grep -i -E 'dhd|bcm|sdio|wlan|wifi' | tail -n 3");
                return false;
            }
        }
        for (int i = 0; i < 40 && access("/sys/class/net/wlan0", F_OK); i++) net_sleep_ms(250);
        if (access("/sys/class/net/wlan0", F_OK)) {
            wifi_last_error = "radio missing after SDIO bind";
            return false;
        }

        /* Assign the hardware MAC after the rebind. The stock R1 1.6 image
         * uses wifi_up.sh with /usr/data/wpa_supplicant.conf; wifi_on.sh
         * references a nonexistent default config. */
        net_run(NULL, 0, 5000, init);
        /* The stock script backgrounds DHCP. Redirect its output before
         * launching it, so the background child cannot hold net_run's pipe
         * open and make a successful start look like a timeout. */
        if (net_sh(NULL, 0, 5000,
                   "/usr/bin/wifi_up.sh /usr/data/wpa_supplicant.conf >/dev/null 2>&1")) {
            wifi_last_error = "stock wifi_up.sh failed";
            return false;
        }
        for (int i = 0; i < 20; i++)
        {
            if (wpa_ready()) { wifi_dhcp_nudge(); return true; }
            net_sleep_ms(500);
        }
        wifi_last_error = "wpa_supplicant did not answer";
        return false;
    }
    /* Off is HiBy's own off: no supplicant, interface down, radio blocked.
     * The radio stays bound to its driver. A bind after an unbind fails
     * on the R1 every time, so unbinding here lost Wi-Fi until a reboot. */
    const char *down[] = { "wifi_down.sh", NULL };
    int rc = net_run(NULL, 0, 5000, down);
    if (rc || wpa_ready()) {
        wifi_last_error = "stock wifi_down.sh failed or service stayed up";
        return false;
    }
    return true;
}

bool sl_net_wifi_radio_missing(void)
{
    /* AIC: wlan0 exists only while Wi-Fi is on (the driver loads on demand) */
    if (sl_net_wireless_aic()) return false;
    return access("/sys/class/net/wlan0", F_OK) != 0;
}

#ifdef FIIO_M6_LINUX
static bool proc_tcp_has_ssh(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[256];
    if (!fgets(line, sizeof line, f)) { fclose(f); return false; }
    while (fgets(line, sizeof line, f))
    {
        unsigned int port = 0, st = 0;
        const char *c1 = strchr(line, ':');
        if (!c1) continue;
        const char *c2 = strchr(c1 + 1, ':');
        if (!c2) continue;
        if (sscanf(c2 + 1, "%x %*s %x", &port, &st) == 2 &&
            st == 1u && (port == 22u || port == 2222u))
        {
            fclose(f);
            return true;
        }
    }
    fclose(f);
    return false;
}
#endif

bool sl_net_ssh_active(void)
{
#ifdef FIIO_M6_LINUX
    return proc_tcp_has_ssh("/proc/net/tcp") || proc_tcp_has_ssh("/proc/net/tcp6");
#else
    return false;
#endif
}

/* The status, and the supplicant's wpa_state (COMPLETED, SCANNING, ...)
 * into state when it is not NULL; empty when the supplicant is not up. */
static void wifi_status(struct sl_wifi_status *s, char *state, size_t n)
{
    static char out[2048];
    memset(s, 0, sizeof *s);
    if (state) state[0] = '\0';
#if defined(FIIO_M6_LINUX)
    /* One line saying which early exit fired: "unavailable" on the page cannot
     * tell a missing interface from a supplicant that never answered.
     * Check IFF_UP (bit 0 of /sys/class/net/wlan0/flags) first so a resting or
     * switched-off radio reports s->on=false without waking wpa_supplicant. */
    {
        int have_net = access("/sys/class/net/wlan0", F_OK) == 0;
        if (have_net)
        {
            FILE *ff = fopen("/sys/class/net/wlan0/flags", "r");
            if (ff)
            {
                unsigned int fl = 1;
                if (fscanf(ff, "%x", &fl) == 1 && !(fl & 1u))
                {
                    fclose(ff);
                    m6_publish_wifi_freq(0);
                    return;
                }
                fclose(ff);
            }
        }
        int rc = have_net ? wpa(out, sizeof out, "status", NULL, NULL, NULL) : -1;
        sl_log("wifi status: netsys=%d rc=%d state=%d", have_net, rc,
               strstr(out, "wpa_state=") != NULL);
        if (!have_net) { m6_publish_wifi_freq(0); return; }
        if (rc) { m6_publish_wifi_freq(0); return; }
        if (!strstr(out, "wpa_state=")) { m6_publish_wifi_freq(0); return; }
    }
#else
    if (access("/sys/class/net/wlan0", F_OK)) return;
    if (wpa(out, sizeof out, "status", NULL, NULL, NULL)) return;
    if (!strstr(out, "wpa_state=")) return;
#endif
    s->on = true;
    bool complete = false;
    unsigned freq_mhz = 0;
    for (char *line = out; line && *line; )
    {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (!strncmp(line, "wpa_state=", 10))
        {
            complete = len == 19 && !strncmp(line + 10, "COMPLETED", 9);
            if (state) snprintf(state, n, "%.*s", (int)(len - 10), line + 10);
        }
        else if (!strncmp(line, "freq=", 5)) freq_mhz = (unsigned)atoi(line + 5);
        else if (!strncmp(line, "ssid=", 5)) wpa_unescape(s->ssid, sizeof s->ssid, line + 5, len - 5);
        else if (!strncmp(line, "ip_address=", 11) && len - 11 < sizeof s->ip)
        { memcpy(s->ip, line + 11, len - 11); s->ip[len - 11] = '\0'; }
        line = end ? end + 1 : NULL;
    }
    m6_publish_wifi_freq(complete ? freq_mhz : 0);
    if (complete && !s->ip[0])
    {
        struct ifaddrs *list, *a;
        if (!getifaddrs(&list))
        {
            for (a = list; a; a = a->ifa_next)
                if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET &&
                    !strcmp(a->ifa_name, "wlan0"))
                    inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr,
                              s->ip, sizeof s->ip);
            freeifaddrs(list);
        }
        if (!strcmp(s->ip, "0.0.0.0")) s->ip[0] = '\0';
    }
    s->connected = complete && s->ip[0];
}

void sl_net_wifi_status(struct sl_wifi_status *s) { wifi_status(s, NULL, 0); }

static int ap_cmp(const void *a, const void *b)
{
    return ((const struct sl_wifi_ap *)b)->signal - ((const struct sl_wifi_ap *)a)->signal;
}

static volatile sig_atomic_t wifi_scan_cancel;
void sl_net_wifi_cancel_scan(void) { wifi_scan_cancel = 1; }

int sl_net_wifi_scan(struct sl_wifi_ap *aps, int max)
{
    static char out[8192];
    wifi_scan_cancel = 0;
    wifi_last_error = NULL;
    net_start_error[0] = '\0';
    /* FAIL-BUSY: the supplicant is already scanning (it does right after
     * it starts) or joining; its results are as good as ours */
    if (wpa(out, sizeof out, "scan", NULL, NULL, NULL) ||
        (strncmp(out, "OK", 2) && strncmp(out, "FAIL-BUSY", 9))) {
        wifi_last_error = "wpa_cli scan failed";
        return -1;
    }
    for (int tries = 0; ; tries++)
    {
        for (int ms = 0; ms < 3500; ms += 50)
        {
            if (wifi_scan_cancel) return -2;
            net_sleep_ms(50);
        }
        if (wifi_scan_cancel) return -2;
        if (wpa(out, sizeof out, "scan_results", NULL, NULL, NULL) ||
            strncmp(out, "bssid", 5)) {
            wifi_last_error = "wpa_cli scan_results failed";
            return -1;
        }
        if (wifi_scan_cancel) return -2;
        char *first = strchr(out, '\n');
        if (tries || (first && first[1])) break;    /* none yet: the scan may still run */
    }
    int n = 0;
    char *line = strchr(out, '\n');           /* bssid / frequency / signal / flags / ssid */
    while (line && *++line)
    {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        char *f[5]; int k = 0;
        f[k++] = line;
        for (size_t i = 0; i < len && k < 5; i++) if (line[i] == '\t') f[k++] = line + i + 1;
        if (k == 5)
        {
            struct sl_wifi_ap ap;
            memset(&ap, 0, sizeof ap);
            wpa_unescape(ap.ssid, sizeof ap.ssid, f[4], len - (size_t)(f[4] - line));
            ap.signal = atoi(f[2]);
            char flags[160];
            size_t fl = (size_t)(f[4] - f[3]) < sizeof flags ? (size_t)(f[4] - f[3]) : sizeof flags - 1;
            memcpy(flags, f[3], fl);
            flags[fl] = '\0';
            ap.secure = strstr(flags, "WPA") || strstr(flags, "WEP") || strstr(flags, "RSN") || strstr(flags, "SAE");
            int dup = -1;
            for (int i = 0; i < n; i++) if (!strcmp(aps[i].ssid, ap.ssid)) dup = i;
            if (ap.ssid[0] && dup < 0 && n < max) aps[n++] = ap;
            else if (dup >= 0 && ap.signal > aps[dup].signal) aps[dup].signal = ap.signal;
        }
        line = end;
    }
    {
        char saved_list[4096];
        bool have_saved = wpa(saved_list, sizeof saved_list, "list_networks", NULL, NULL, NULL) == 0;
        for (int i = 0; i < n; i++)
            aps[i].saved = have_saved && wpa_saved_id_in(saved_list, aps[i].ssid) >= 0;
    }
    qsort(aps, (size_t)n, sizeof *aps, ap_cmp);
    return n;
}

/* true once the supplicant has set this network aside after failed
 * attempts, which after a handshake is nearly always the password */
static bool wpa_temp_disabled(const char *id)
{
    static char out[4096];
    size_t n = strlen(id);
    if (wpa(out, sizeof out, "list_networks", NULL, NULL, NULL)) return false;
    for (char *line = out; line; line = strchr(line, '\n'), line = line ? line + 1 : NULL)
    {
        if (strncmp(line, id, n) || line[n] != '\t') continue;
        char *end = strchr(line, '\n');
        if (end) *end = '\0';
        return strstr(line, "[TEMP-DISABLED]") != NULL;
    }
    return false;
}

bool sl_net_wifi_connect(const char *ssid, const char *psk) { return sl_net_wifi_connect_ex(ssid, psk, false); }
bool sl_net_wifi_connect_ex(const char *ssid, const char *psk, bool hidden)
{
    char out[256], id[16], quoted[140];
    wifi_last_error = "Could not join the network";
    net_start_error[0] = '\0';
    int saved = wpa_saved_id(ssid), nid = saved;
    bool added = false;
    if (saved < 0 || psk || hidden)
    {
        if (wpa(out, sizeof out, "add_network", NULL, NULL, NULL)) return false;
        char *end;
        long parsed = strtol(out, &end, 10);
        if (end == out || (*end != '\n' && *end != '\0') || parsed < 0 || parsed > 99999) return false;
        nid = (int)parsed;
        added = true;
        snprintf(id, sizeof id, "%d", nid);
        if (!wpa_quote(quoted, sizeof quoted, ssid) ||
            !wpa_ok("set_network", id, "ssid", quoted)) goto failed;
        if (hidden && !wpa_ok("set_network", id, "scan_ssid", "1")) goto failed;   /* ask for it by name */
        if (psk && *psk)
        {
            if (!wpa_quote(quoted, sizeof quoted, psk) ||
                !wpa_ok("set_network", id, "psk", quoted)) goto failed;
        }
        else if (!wpa_ok("set_network", id, "key_mgmt", "NONE")) goto failed;
    }
    snprintf(id, sizeof id, "%d", nid);
    if (!wpa_ok("select_network", id, NULL, NULL)) goto failed;
    /* What the supplicant got to says why a join failed. udhcpc may rest 20 s
     * or hold the last network's lease: once the link is up, USR2 drops it, USR1 asks. */
    struct sl_wifi_status st;
    char state[24];
    bool dhcp_asked = false;
    wifi_last_error = "Network not found";
    for (int i = 0; i < 60; i++)              /* up to 30 s for the password and an address */
    {
        net_sleep_ms(500);
        wifi_status(&st, state, sizeof state);
        if (!strcmp(state, "COMPLETED") && !strcmp(st.ssid, ssid))
        {
            if (!dhcp_asked)
            {
#ifdef FIIO_M6_LINUX
                (void)wpa_ok("dhcp", NULL, NULL, NULL);
#else
                net_sh(NULL, 0, 3000, "killall -USR2 udhcpc && killall -USR1 udhcpc ||"
                       " { udhcpc -i wlan0 >/dev/null 2>&1 & }");
#endif
                dhcp_asked = true;
                wifi_last_error = "Joined, but the network gave no address";
                continue;
            }
            if (st.connected) break;
        }
        else if (!dhcp_asked)
        {
            /* a handshake only happens with a password, and only fails on it */
            if (!strcmp(state, "4WAY_HANDSHAKE") || !strcmp(state, "GROUP_HANDSHAKE"))
                wifi_last_error = "Wrong password";
            else if (!strcmp(wifi_last_error, "Network not found") &&
                     (!strcmp(state, "ASSOCIATING") || !strcmp(state, "ASSOCIATED") ||
                      !strcmp(state, "AUTHENTICATING")))
                wifi_last_error = "Could not join the network";
            if ((i & 3) == 3 && wpa_temp_disabled(id))   /* it gave up: no use waiting */
            {
                if (!strcmp(wifi_last_error, "Network not found"))
                    wifi_last_error = "Could not join the network";
                break;
            }
        }
    }
    bool ok = st.connected && !strcmp(st.ssid, ssid);
    if (!ok) goto failed;
    wifi_last_error = NULL;
    if (added && saved >= 0)
    {
        char old_id[16];
        snprintf(old_id, sizeof old_id, "%d", saved);
        wpa_ok("remove_network", old_id, NULL, NULL);
    }
    wpa_ok("enable_network", "all", NULL, NULL);
    wpa_ok("set", "update_config", "1", NULL);
    wpa_ok("save_config", NULL, NULL, NULL);
    memset(quoted, 0, sizeof quoted);
    return true;
failed:
    if (added) wpa_ok("remove_network", id, NULL, NULL);
    wpa_ok("enable_network", "all", NULL, NULL);
    memset(quoted, 0, sizeof quoted);
    return false;
}

bool sl_net_wifi_forget(const char *ssid)
{
    char id[16];
    int saved = wpa_saved_id(ssid);
    if (saved < 0) return false;
    snprintf(id, sizeof id, "%d", saved);
    if (!wpa_ok("remove_network", id, NULL, NULL)) return false;
    wpa_ok("set", "update_config", "1", NULL);
    return wpa_ok("save_config", NULL, NULL, NULL);
}

/* The system clock moved by secs, and the hardware clock with it. For a
 * clock that was keeping local time when a time zone is first picked. */
bool sl_net_clock_shift(long secs)
{
    struct timeval tv;
    if (gettimeofday(&tv, NULL)) return false;
    tv.tv_sec += secs;
    if (settimeofday(&tv, NULL)) return false;
    net_sh(NULL, 0, 5000, "hwclock -w --utc >/dev/null 2>&1");
    return true;
}

static volatile bool net_clock_heard;    /* the clock was set from the network since the start */
bool sl_net_ntp(void)
{
    /* what HiBy's player runs, then keep the hardware clock in step */
    bool ok = net_sh(NULL, 0, 30000, "ntpdate 0.pool.ntp.org time.windows.com >/dev/null 2>&1 &&"
                  " hwclock -w --utc >/dev/null 2>&1") == 0;
    if (ok) net_clock_heard = true;
    return ok;
}

/* the stock transfer page, which 1.6.5 and older started when ours could not: no code, and as root */
void sl_net_share_stop(void)
{
    net_sh(NULL, 0, 3000, "kill $(cat /tmp/sloppy-thttpd.pid 2>/dev/null) 2>/dev/null;"
           " rm -f /tmp/sloppy-thttpd.pid");
}
#endif /* NET_DEMO */

/* AirPlay */
/* shairport writes raw PCM into a FIFO; a reader thread moves it into a
 * ring the mixer drains. One writer, one reader: the indices are enough. */
#define AP_FIFO "/tmp/sloppy-airplay"
#define AP_RING (1 << 15)                /* frames, about 0.74 s */
static int16_t ap_ring[AP_RING * 2];
static volatile uint32_t ap_head, ap_tail;   /* written by the thread / the mixer */
static volatile uint32_t ap_last_ms;
static volatile bool ap_run;
static pid_t ap_pid;
static pthread_t ap_thread;
static bool ap_thread_up;

static void *ap_reader(void *unused)
{
    (void)unused;
    static uint8_t buf[4096];
    size_t have = 0;
    while (ap_run)
    {
        int fd = open(AP_FIFO, O_RDONLY);    /* waits for shairport */
        if (fd < 0) { net_sleep_ms(200); continue; }
        for (;;)
        {
            ssize_t r = read(fd, buf + have, sizeof buf - have);
            if (r <= 0 || !ap_run) break;
            have += (size_t)r;
            size_t frames = have / 4;
            for (size_t i = 0; i < frames && ap_run; )
            {
                uint32_t space = AP_RING - (ap_head - ap_tail);
                if (!space) { net_sleep_ms(5); continue; }   /* playing at its own pace */
                uint32_t n = (uint32_t)(frames - i) < space ? (uint32_t)(frames - i) : space;
                for (uint32_t k = 0; k < n; k++, i++)
                {
                    uint32_t at = (ap_head + k) & (AP_RING - 1);
                    memcpy(&ap_ring[at * 2], buf + i * 4, 4);
                }
                __sync_synchronize();
                ap_head += n;
            }
            memmove(buf, buf + frames * 4, have - frames * 4);
            have -= frames * 4;
            ap_last_ms = net_ms();
        }
        close(fd);
        have = 0;
    }
    return NULL;
}

/* What plays, as far as the phone says: shairport writes a song's words, six lines and an empty one,
 * into a pipe in this folder, and its cover beside it as cover-<sum>.jpg. It empties the folder of
 * every .jpg when a cover comes, so nothing else may live here. */
#define AP_META "/tmp/sloppy-airplay.d"
static int ap_meta = -1;
static char ap_said[2048];
static size_t ap_said_n;
static struct sl_airplay_song ap_song;
static struct { char name[64]; time_t made; off_t size; bool told; } ap_pic;
static uint32_t ap_pic_ms;

static void ap_meta_clean(void)
{
    DIR *d = opendir(AP_META);
    for (struct dirent *e; d && (e = readdir(d)); )
        if (!strcmp(e->d_name, "now_playing") || !strncmp(e->d_name, "cover-", 6))
        {
            char p[400];
            snprintf(p, sizeof p, AP_META "/%s", e->d_name);
            unlink(p);
        }
    if (d) closedir(d);
}
/* the value after "\nkey=", up to the next line's name: a line break of its own becomes a space */
static void ap_word(const char *said, const char *key, const char *next, char *out, size_t n)
{
    const char *a = strstr(said, key), *b = a ? strstr(a += strlen(key), next) : NULL;
    size_t k = b ? (size_t)(b - a) : 0;
    if (k >= n) for (k = n - 1; k && ((unsigned char)a[k] & 0xc0) == 0x80; k--) ;
    for (size_t i = 0; i < k; i++) out[i] = (unsigned char)a[i] < ' ' ? ' ' : a[i];
    out[k] = '\0';
}
static bool ap_words(void)
{
    bool news = false;
    ssize_t r;
    while (ap_meta >= 0 && (r = read(ap_meta, ap_said + ap_said_n, sizeof ap_said - 1 - ap_said_n)) > 0)
    {
        char *c, *e;
        ap_said[ap_said_n += (size_t)r] = '\0';
        while ((c = strstr(ap_said, "\ncomment=")) && (e = strstr(c + 1, "\n\n")))
        {
            struct sl_airplay_song s = ap_song;
            if (!strncmp(ap_said, "artist=", 7))
            {
                ap_word(ap_said, "artist=", "\ntitle=", s.artist, sizeof s.artist);
                ap_word(ap_said, "\ntitle=", "\nalbum=", s.title, sizeof s.title);
                ap_word(ap_said, "\nalbum=", "\nartwork=", s.album, sizeof s.album);
            }
            /* another album: its cover comes after the words, or came just before them */
            if ((strcmp(s.album, ap_song.album) || strcmp(s.artist, ap_song.artist) ||
                 (!s.album[0] && strcmp(s.title, ap_song.title))) && time(NULL) - ap_pic.made > 2) s.cover[0] = '\0';
            news = news || memcmp(&s, &ap_song, sizeof s);
            ap_song = s;
            ap_said_n -= (size_t)(e + 2 - ap_said);
            memmove(ap_said, e + 2, ap_said_n + 1);
        }
        if (ap_said_n == sizeof ap_said - 1) ap_said_n = 0;   /* words without an end */
    }
    return news;
}
/* a cover is told once it has stood still for a look: shairport writes it in place */
static bool ap_cover(void)
{
    if (net_ms() - ap_pic_ms < 500) return false;
    ap_pic_ms = net_ms();
    DIR *d = opendir(AP_META);
    bool news = false;
    for (struct dirent *e; d && (e = readdir(d)); )
    {
        char p[sizeof ap_song.cover];
        struct stat st;
        size_t n = strlen(e->d_name);
        if (strncmp(e->d_name, "cover-", 6) || n < 4 || strcmp(e->d_name + n - 4, ".jpg") || n >= sizeof ap_pic.name ||
            snprintf(p, sizeof p, AP_META "/%s", e->d_name) >= (int)sizeof p || stat(p, &st)) continue;
        if (strcmp(ap_pic.name, e->d_name) || ap_pic.made != st.st_mtime || ap_pic.size != st.st_size)
        {
            strcpy(ap_pic.name, e->d_name);
            ap_pic.made = st.st_mtime;
            ap_pic.size = st.st_size;
            ap_pic.told = false;
        }
        else if (!ap_pic.told && st.st_size > 0)
        {
            ap_pic.told = true;
            news = strcmp(ap_song.cover, p) != 0;
            strcpy(ap_song.cover, p);
        }
        break;
    }
    if (d) closedir(d);
    return news;
}
/* the cover's file whole, the caller's to free; it is not on the card, so Rockbox's own open can't see it */
unsigned char *sl_net_airplay_cover(const char *path, int *n)
{
    struct stat st;
    int fd = path[0] ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    unsigned char *b = fd >= 0 && !fstat(fd, &st) && st.st_size > 0 && st.st_size <= 3 << 20 ? malloc((size_t)st.st_size) : NULL;
    if (b && read(fd, b, (size_t)st.st_size) != st.st_size) { free(b); b = NULL; }
    if (fd >= 0) close(fd);
    *n = b ? (int)st.st_size : 0;
    return b;
}
bool sl_net_airplay_song(struct sl_airplay_song *s)
{
    bool news = ap_words();
    news = ap_cover() || news;
    *s = ap_song;
    return news;
}

bool sl_net_airplay_start(const char *name)
{
    if (ap_run) return true;
    mkdir(AP_META, 0700);
    ap_meta_clean();
    /* ours to read before shairport looks for a reader; without it there are only no words */
    ap_meta = mkfifo(AP_META "/now_playing", 0600) ? -1 : open(AP_META "/now_playing", O_RDONLY | O_NONBLOCK);
    ap_said_n = 0;
    memset(&ap_song, 0, sizeof ap_song);
    memset(&ap_pic, 0, sizeof ap_pic);
    unlink(AP_FIFO);
    if (mkfifo(AP_FIFO, 0600)) return false;
    ap_head = ap_tail = 0;
    ap_last_ms = net_ms() - 60000;
    ap_run = true;
    ap_thread_up = pthread_create(&ap_thread, NULL, ap_reader, NULL) == 0;
    if (!ap_thread_up) { ap_run = false; return false; }
#ifdef NET_DEMO
    (void)name;                           /* write to the FIFO yourself to test */
    return true;
#else
    const char *argv[] = { "shairport", "-a", name, "-M", AP_META, "-o", "pipe", "--", AP_FIFO, NULL };
    ap_pid = net_spawn(argv);
    net_sleep_ms(300);
    if (ap_pid > 0 && waitpid(ap_pid, NULL, WNOHANG) == 0) return true;
    ap_pid = 0;
    sl_net_airplay_stop();
    return false;
#endif
}

void sl_net_airplay_stop(void)
{
    if (!ap_thread_up) return;
    ap_run = false;
    net_reap(&ap_pid);
    int fd = open(AP_FIFO, O_WRONLY | O_NONBLOCK);   /* wakes a reader waiting in open() */
    if (fd >= 0) close(fd);
    pthread_join(ap_thread, NULL);
    ap_thread_up = false;
    unlink(AP_FIFO);
    if (ap_meta >= 0) close(ap_meta);
    ap_meta = -1;
    ap_meta_clean();
}

size_t sl_net_airplay_read(int16_t *dst, size_t frames)
{
    uint32_t have = ap_head - ap_tail;
    if (frames > have) frames = have;
    for (size_t k = 0; k < frames; k++)
    {
        uint32_t at = (ap_tail + (uint32_t)k) & (AP_RING - 1);
        dst[k * 2] = ap_ring[at * 2];
        dst[k * 2 + 1] = ap_ring[at * 2 + 1];
    }
    __sync_synchronize();
    ap_tail += (uint32_t)frames;
    return frames;
}

uint32_t sl_net_airplay_idle_ms(void) { return net_ms() - ap_last_ms; }

/* DLNA */
/* A small UPnP MediaRenderer: SSDP discovery, a device description and the
 * three services, SOAP control, events. What a phone sends comes down to the
 * card and plays as soon as enough of it is here (sloppy_stream.h); the song
 * after it comes next, and joins the list before this one ends. */
#ifndef DLNA_PORT
#define DLNA_PORT 49494
#endif
#define DLNA_QUEUE 8
#define DL_ENDLESS (700LL << 20)            /* of something with no length: a radio station, a server that will not say */
#define DL_COVER_MAX (3 << 20)

/* one thing a phone sent */
struct dl_item {
    unsigned no;                            /* its files' number; 0: there is none */
    char uri[2048], meta[4096];             /* as sent; meta "" when it is longer than this */
    char title[96], artist[96], album[96], art[1024];
    char file[64];                          /* its name for Rockbox, once its kind is known */
    const char *hint;                       /* its kind by its address and what the phone says */
    long ms;
    long long size;
    struct sl_net_dl dl, cover;
    int stream;
    bool dl_on, cover_on, whole, failed, told;   /* told: handed to the Rockbox thread */
    uint32_t from;
};

static pthread_mutex_t dl_lock = PTHREAD_MUTEX_INITIALIZER;    /* the queue, dl_state */
static pthread_mutex_t dl_files = PTHREAD_MUTEX_INITIALIZER;   /* the two items and their files; taken before dl_lock */
static struct sl_dlna_cmd dl_queue[DLNA_QUEUE];
static int dl_qhead, dl_qtail;
static struct sl_dlna_state dl_state;       /* from the Rockbox thread */
static struct dl_item dl_cur, dl_next;
static unsigned dl_count, dl_before;        /* the last number given; the song before this one's */
static bool dl_want, dl_heard;              /* the phone wants it to play; the player plays it */
static long dl_seek_ms, dl_at_ms, dl_len_ms;   /* where to start; the last heard of it */
static uint32_t dl_quiet, dl_load_at;
static bool dl_muted;
static int dl_loud;                         /* the volume before mute */
static volatile bool net_card_held;         /* USB mode: no file on the card (sl_net_scrobble_hold) */
static volatile bool dl_run;
static pthread_t dl_thread;
static bool dl_thread_up;
static char dl_name[64], dl_uuid[48];
static int dl_http = -1, dl_ssdp = -1;
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
int sl_net_dlna_test_port;                  /* the tests': on this computer alone, nothing announced */
bool sl_net_test_full;                      /* no room for a song on the card */
#else
#define sl_net_dlna_test_port 0
#define sl_net_test_full false
#endif

static void dl_push(int type, long value, const char *path, const char *title)
{
    pthread_mutex_lock(&dl_lock);
    if ((dl_qtail + 1) % DLNA_QUEUE != dl_qhead)
    {
        struct sl_dlna_cmd *c = &dl_queue[dl_qtail];
        memset(c, 0, sizeof *c);
        c->type = type;
        c->value = value;
        if (path) strncpy(c->path, path, sizeof c->path - 1);
        if (title) strncpy(c->title, title, sizeof c->title - 1);
        dl_qtail = (dl_qtail + 1) % DLNA_QUEUE;
        /* a phone asks right after it told: what will be, until the Rockbox thread has done it */
        if (type == SL_DLNA_STOP || type == SL_DLNA_LOAD) dl_state.playing = 0;
        else if (type == SL_DLNA_PLAY) dl_state.playing = 1;
        else if (type == SL_DLNA_PAUSE) dl_state.playing = 2;
        else if (type == SL_DLNA_SEEK) dl_state.elapsed_ms = value;
        else if (type == SL_DLNA_VOLUME) dl_state.volume = (int)value;
    }
    pthread_mutex_unlock(&dl_lock);
}

bool sl_net_dlna_poll(struct sl_dlna_cmd *cmd)
{
    bool got = false;
    pthread_mutex_lock(&dl_lock);
    if (dl_qhead != dl_qtail)
    {
        *cmd = dl_queue[dl_qhead];
        dl_qhead = (dl_qhead + 1) % DLNA_QUEUE;
        got = true;
    }
    pthread_mutex_unlock(&dl_lock);
    return got;
}

void sl_net_dlna_report(const struct sl_dlna_state *st)
{
    pthread_mutex_lock(&dl_lock);
    if (dl_qhead == dl_qtail) dl_state = *st;   /* else it is from before what is asked for now */
    pthread_mutex_unlock(&dl_lock);
}

bool sl_net_dlna_busy(void) { return dl_cur.dl_on || dl_next.dl_on || (dl_want && !dl_heard); }

/* the start tag of the first element of that name (no namespace), *end after its '>' */
static const char *xml_find(const char *xml, const char *tag, const char **end)
{
    size_t tl = strlen(tag);
    for (const char *p = xml; (p = strchr(p, '<')); p++)
    {
        const char *name = p + 1, *e = name + strcspn(name, " \t\r\n/>");
        const char *colon = memchr(name, ':', (size_t)(e - name));
        if (colon) name = colon + 1;
        if (p[1] == '/' || (size_t)(e - name) != tl || strncmp(name, tag, tl)) continue;
        char q = 0;
        for (; *e && (q || *e != '>'); e++)
            if (q ? *e == q : *e == '"' || *e == '\'') q = q ? 0 : *e;
        if (!*e) return NULL;
        *end = e + 1;
        return p;
    }
    return NULL;
}

/* text between <tag ...> and </tag>, tag given without a namespace */
static bool xml_arg(const char *xml, const char *tag, char *out, size_t n)
{
    const char *start, *end;
    out[0] = '\0';
    if (!xml_find(xml, tag, &start)) return false;
    if (start[-2] == '/') return true;     /* <tag/> */
    for (end = strstr(start, "</"); end; end = strstr(end + 2, "</"))
    {
        const char *name = end + 2, *e = name + strcspn(name, " >"), *colon = memchr(name, ':', (size_t)(e - name));
        if (colon) name = colon + 1;
        if ((size_t)(e - name) == strlen(tag) && !strncmp(name, tag, strlen(tag))) break;
    }
    if (!end) return false;
    size_t len = (size_t)(end - start) < n - 1 ? (size_t)(end - start) : n - 1;
    memcpy(out, start, len);
    out[len] = '\0';
    return len == (size_t)(end - start);   /* false: cut short */
}

/* name="..." in the first <tag ...> */
static bool xml_attr(const char *xml, const char *tag, const char *name, char *out, size_t n)
{
    const char *end, *p = xml_find(xml, tag, &end);
    size_t nl = strlen(name);
    out[0] = '\0';
    for (; p && (p = strstr(p, name)) && p < end; p += nl)
    {
        if (!strchr(" \t\r\n:", p[-1]) || p[nl] != '=' || (p[nl + 1] != '"' && p[nl + 1] != '\'')) continue;
        const char *v = p + nl + 2, *e = strchr(v, p[nl + 1]);
        if (!e || e > end) return false;
        snprintf(out, n, "%.*s", (int)(e - v), v);
        return true;
    }
    return false;
}

static void xml_unescape(char *s)
{
    static const struct { const char *e; char c; } map[] = {
        { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' }, { "&amp;", '&' } };
    char *o = s;
    for (char *i = s; *i; )
    {
        bool done = false;
        if (*i == '&' && i[1] == '#')
        {
            char *e;
            unsigned long c = i[2] == 'x' || i[2] == 'X' ? strtoul(i + 3, &e, 16) : strtoul(i + 2, &e, 10);
            if (*e == ';' && c >= 0x20 && c < 0x110000 && (c < 0xd800 || c > 0xdfff))
            {
                /* never longer than what it was written as */
                if (c < 0x80) *o++ = (char)c;
                else
                {
                    int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
                    *o++ = (char)((more == 1 ? 0xc0 : more == 2 ? 0xe0 : 0xf0) | c >> 6 * more);
                    while (more--) *o++ = (char)(0x80 | (c >> 6 * more & 0x3f));
                }
                i = e + 1;
                continue;
            }
        }
        if (*i == '&')
            for (unsigned k = 0; k < sizeof map / sizeof map[0]; k++)
                if (!strncmp(i, map[k].e, strlen(map[k].e))) { *o++ = map[k].c; i += strlen(map[k].e); done = true; break; }
        if (!done) *o++ = *i++;
    }
    *o = '\0';
}

/* escaped, whole or not at all */
static size_t xml_escape(char *out, size_t n, const char *s)
{
    size_t o = 0;
    for (; s && *s; s++)
    {
        const char *r = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : NULL;
        if ((unsigned char)*s < 0x20 && !strchr("\t\r\n", *s)) continue;   /* no XML may hold these */
        if (o + 7 >= n) { o = 0; break; }
        if (r) { size_t l = strlen(r); memcpy(out + o, r, l); o += l; }
        else out[o++] = *s;
    }
    out[o] = '\0';
    return o;
}

static void hms(char *b, size_t n, long ms)
{
    long s = ms < 0 ? 0 : ms / 1000;
    snprintf(b, n, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
}

static long parse_hms(const char *t)
{
    long h = 0, m = 0; double s = 0;
    if (sscanf(t, "%ld:%ld:%lf", &h, &m, &s) == 3 && h >= 0 && h < 1000 && m >= 0 && s >= 0) return (long)((h * 3600 + m * 60 + s) * 1000);
    return -1;
}

/* ---- what kind of file it is: by its first bytes, else by its address and by what the phone or the server says */
static const char *const dl_exts[] = { ".mp3", ".flac", ".ogg", ".opus", ".wav", ".m4a", ".aac", ".wma",
                                       ".ape", ".aiff", ".aif", ".dsf", ".dff", ".mpc", ".wv", ".tta", NULL };
static const char *dl_ext_for(const char *url, const char *ctype)
{
    size_t n = strcspn(url, "?#");
    for (int i = 0; dl_exts[i]; i++)
    {
        size_t e = strlen(dl_exts[i]);
        if (n > e && !strncasecmp(url + n - e, dl_exts[i], e)) return dl_exts[i];
    }
    static const struct { const char *type, *ext; } types[] = {
        { "flac", ".flac" }, { "wav", ".wav" }, { "mp4", ".m4a" }, { "m4a", ".m4a" }, { "aac", ".aac" }, { "adts", ".aac" },
        { "opus", ".opus" }, { "ogg", ".ogg" }, { "wma", ".wma" }, { "aiff", ".aiff" }, { "ape", ".ape" },
        { "dsf", ".dsf" }, { "dff", ".dff" } };
    for (unsigned i = 0; ctype && i < sizeof types / sizeof types[0]; i++)
        if (strcasestr(ctype, types[i].type)) return types[i].ext;
    return ".mp3";
}
static const char *dl_ext_of(const unsigned char *b, size_t n, const char *hint)
{
    static const struct { const char *is; int at; const char *ext; } heads[] = {
        { "fLaC", 0, ".flac" }, { "OpusHead", 28, ".opus" }, { "OggS", 0, ".ogg" }, { "RIFF", 0, ".wav" }, { "FORM", 0, ".aiff" },
        { "ftyp", 4, ".m4a" }, { "\x30\x26\xb2\x75", 0, ".wma" }, { "DSD ", 0, ".dsf" }, { "FRM8", 0, ".dff" },
        { "MAC ", 0, ".ape" }, { "wvpk", 0, ".wv" }, { "MPCK", 0, ".mpc" }, { "MP+", 0, ".mpc" }, { "TTA1", 0, ".tta" } };
    for (unsigned i = 0; i < sizeof heads / sizeof heads[0]; i++)
    {
        size_t l = strlen(heads[i].is);
        if ((size_t)heads[i].at + l <= n && !memcmp(b + heads[i].at, heads[i].is, l)) return heads[i].ext;
    }
    if (n >= 3 && !memcmp(b, "ID3", 3)) return !strcmp(hint, ".flac") || !strcmp(hint, ".aac") || !strcmp(hint, ".tta") ? hint : ".mp3";
    if (n >= 2 && b[0] == 0xff && (b[1] & 0xf6) == 0xf0) return ".aac";
    if (n >= 2 && b[0] == 0xff && (b[1] & 0xe0) == 0xe0) return ".mp3";
    if (!n || *b == '<' || *b == '#' || *b == '{') return NULL;   /* a page, a playlist, an error's words */
    return hint;
}

/* ---- the two items: the server's thread, under dl_files */
static bool dl_real(char *out, size_t n, unsigned no, const char *ext)
{
    const char *root = net_root();
    return root && snprintf(out, n, "%s" SL_CAST_DIR "/cast-%u%s", root, no, ext) < (int)n;
}

/* the files of songs that are over: not this one's, the next one's, the one before (the player can go back to it) */
static void dl_sweep(void)
{
    char dir[400], path[700];
    if (net_card_held || !net_root()) return;
    snprintf(dir, sizeof dir, "%s" SL_CAST_DIR, net_root());
    pthread_mutex_lock(&dl_lock);
    unsigned plays = dl_state.no;
    pthread_mutex_unlock(&dl_lock);
    DIR *d = opendir(dir);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)); )
    {
        if (strncmp(e->d_name, "cast-", 5)) continue;
        unsigned no = (unsigned)strtoul(e->d_name + 5, NULL, 10);
        if (no && (no == dl_cur.no || no == dl_next.no || no == dl_before || no == plays)) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        unlink(path);
    }
    closedir(d);
}

static void dl_drop(struct dl_item *it)
{
    if (it->dl_on) { sl_net_dl_stop(&it->dl); sl_stream_let_go(it->stream); }   /* what is here still plays */
    if (it->cover_on) sl_net_dl_stop(&it->cover);
    memset(it, 0, sizeof *it);
}

/* no second line in our request */
static bool dl_one_line(const char *u)
{
    for (; *u; u++) if ((unsigned char)*u <= 0x20 || *u == 0x7f) return false;
    return true;
}
static void dl_set(struct dl_item *it, const char *uri, char *meta)
{
    char v[64], kind[160];
    dl_drop(it);
    it->no = ++dl_count;
    snprintf(it->uri, sizeof it->uri, "%s", uri);
    if (strlen(meta) < sizeof it->meta) strcpy(it->meta, meta);
    xml_arg(meta, "title", it->title, sizeof it->title);
    if (!xml_arg(meta, "artist", it->artist, sizeof it->artist) && !it->artist[0]) xml_arg(meta, "creator", it->artist, sizeof it->artist);
    xml_arg(meta, "album", it->album, sizeof it->album);
    if (!xml_arg(meta, "albumArtURI", it->art, sizeof it->art)) it->art[0] = '\0';
    xml_unescape(it->title); xml_unescape(it->artist); xml_unescape(it->album); xml_unescape(it->art);
    if (!dl_one_line(it->art)) it->art[0] = '\0';
    if (xml_attr(meta, "res", "duration", v, sizeof v) && parse_hms(v) > 0) it->ms = parse_hms(v);
    if (xml_attr(meta, "res", "size", v, sizeof v)) it->size = atoll(v);
    xml_attr(meta, "res", "protocolInfo", kind, sizeof kind);
    it->hint = dl_ext_for(uri, kind);
}

/* the next one is the one now */
static void dl_turn(void)
{
    dl_before = dl_cur.no;
    dl_drop(&dl_cur);
    dl_cur = dl_next;
    memset(&dl_next, 0, sizeof dl_next);
    dl_seek_ms = dl_at_ms = dl_len_ms = 0;
    dl_quiet = 0;
    dl_sweep();
}

static void dl_fail(struct dl_item *it, const char *why)
{
    char real[512];
    sl_log("dlna: song %u did not come: %s", it->no, why);
    sl_stream_end(it->stream, false);
    if (!net_card_held && dl_real(real, sizeof real, it->no, ".part")) unlink(real);
    it->dl_on = false;
    it->failed = true;
}

static bool dl_named(struct dl_item *it, const char *part, bool all)
{
    unsigned char b[64];
    int fd = open(part, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? pread(fd, b, sizeof b, 0) : -1;
    if (fd >= 0) close(fd);
    if (n < 0 || (!all && n < (ssize_t)sizeof b)) return true;   /* not yet */
    const char *ext = dl_ext_of(b, (size_t)n, it->hint);
    if (!ext) return false;
    snprintf(it->file, sizeof it->file, SL_CAST_DIR "/cast-%u%s", it->no, ext);
    sl_stream_name(it->stream, it->file);
    return true;
}

/* one step of its way here. Never waits */
static void dl_pull(struct dl_item *it)
{
    char part[512], real[512];
    struct stat st;
    if (!it->no || it->failed || net_card_held || !dl_real(part, sizeof part, it->no, ".part")) return;
    if (!it->dl_on && !it->whole)
    {
        char song[64];
        struct sl_stream_words w = { it->title, it->artist, it->album };
        struct sl_net_song how = { .least = it->size > 0 ? it->size / 10 * 9 : 0, .any_host = true, .not_self = !sl_net_dlna_test_port };
        dl_sweep();
        snprintf(song, sizeof song, SL_CAST_DIR "/cast-%u%s", it->no, it->hint);
        snprintf(real, sizeof real, SL_CAST_DIR "/cast-%u.part", it->no);
        it->file[0] = '\0';
        it->from = net_ms();
        it->stream = how.id = sl_stream_begin(song, part, real, -1, it->size, (uint32_t)it->ms, &w);
        it->dl_on = it->stream && sl_net_dl_start_song(&it->dl, it->uri, NULL, part, &how);
        if (!it->dl_on) { dl_fail(it, "it could not start"); return; }
        how.id = 0;
        if (!it->cover_on && it->art[0] && dl_real(real, sizeof real, it->no, ".pic"))
            it->cover_on = sl_net_dl_start_song(&it->cover, it->art, NULL, real, &how);
        return;
    }
    if (it->cover_on && dl_real(real, sizeof real, it->no, ".pic"))
    {
        int r = sl_net_dl_poll(&it->cover);
        if (!r && (net_ms() - it->from > 20000 || (!stat(real, &st) && st.st_size > DL_COVER_MAX))) { sl_net_dl_stop(&it->cover); r = -1; }
        if (r)
        {
            unsigned char b[3] = { 0, 0, 0 };
            char pic[512];
            int fd = open(real, O_RDONLY | O_CLOEXEC);
            bool jpg = fd >= 0 && pread(fd, b, 3, 0) == 3 && !memcmp(b, "\xff\xd8\xff", 3);
            if (fd >= 0) close(fd);
            it->cover_on = false;
            if (r != 200 || !jpg || !dl_real(pic, sizeof pic, it->no, ".jpg") || rename(real, pic)) unlink(real);
        }
    }
    if (!it->dl_on) return;
    int r = sl_net_dl_poll(&it->dl);
    if (!r && sl_stream_known(it->stream) < 0 && !stat(part, &st) && st.st_size > DL_ENDLESS) { sl_net_dl_stop(&it->dl); r = 200; }
    bool ok = r == 0 || r == 200 || r == 206;
    if (ok && !it->file[0] && !dl_named(it, part, r != 0)) { sl_net_dl_stop(&it->dl); dl_fail(it, "it is no song"); return; }
    if (!r) return;
    if (!ok)
    {
        char b[32];
        snprintf(b, sizeof b, "answer %d", r);   /* not from whom: logs go in reports */
        dl_fail(it, it->dl.full ? "the card is full" : b);
        return;
    }
    if (!it->file[0]) { dl_fail(it, "nothing came"); return; }
    sl_stream_end(it->stream, true);        /* before its file takes its own name */
    snprintf(real, sizeof real, "%s%s", net_root(), it->file);
    if (rename(part, real)) { dl_fail(it, "the card could not be written"); return; }
    it->dl_on = false;
    it->whole = true;
}

static bool dl_ready(const struct dl_item *it)
{
    return it->no && !it->failed && it->file[0] && (it->whole || sl_stream_ready(it->stream)) &&
           (!it->cover_on || net_ms() - it->from > 1500);   /* Now Playing looks for the cover as the song starts */
}

/* what the player does, what comes, and what is to play now */
static void dl_step(void)
{
    uint32_t now = net_ms();
    pthread_mutex_lock(&dl_lock);
    struct sl_dlna_state st = dl_state;
    bool asked = dl_qhead != dl_qtail;      /* the Rockbox thread has not done it all yet */
    pthread_mutex_unlock(&dl_lock);
    if (st.playing && dl_next.no && dl_next.told && st.no == dl_next.no)
    {
        dl_turn();                          /* one ran into the next */
        dl_heard = dl_want = true;
    }
    if (st.playing && dl_cur.no && dl_cur.told && st.no == dl_cur.no)
    {
        dl_heard = true;
        dl_quiet = 0;
        dl_at_ms = st.elapsed_ms;
        dl_len_ms = st.length_ms;
    }
    else if (dl_heard && !asked)
    {
        if (st.other) dl_heard = dl_want = dl_cur.told = dl_next.told = false;   /* the player's own music now */
        else if (!dl_quiet) dl_quiet = now | 1;
        else if (now - dl_quiet >= 600)
        {
            bool end = dl_len_ms <= 0 || dl_at_ms + 6000 >= dl_len_ms || dl_cur.failed;   /* else it was stopped on the player */
            dl_heard = dl_cur.told = false;
            dl_quiet = 0;
            if (end && dl_want && dl_next.no && !dl_next.failed) { dl_turn(); dl_cur.told = false; }   /* it plays once it is here */
            else { dl_want = false; dl_at_ms = 0; }
        }
    }
    if (dl_muted && !asked && st.volume > 0) dl_muted = false;   /* turned up on the player */
    dl_pull(&dl_cur);
    if (dl_cur.whole || dl_cur.failed) dl_pull(&dl_next);
    if (dl_want && !dl_heard && dl_cur.no)
    {
        if (!dl_cur.failed && dl_cur.told && now - dl_load_at > 10000) { dl_cur.failed = true; dl_cur.told = false; }   /* the player cannot play it */
        if (dl_cur.failed)
        {
            dl_want = false;
            dl_push(SL_DLNA_LOAD, dl_cur.dl.full, NULL, NULL);
        }
        else if (!dl_cur.told && dl_ready(&dl_cur))
        {
            dl_push(SL_DLNA_LOAD, dl_seek_ms, dl_cur.file, dl_cur.title);
            dl_cur.told = true;
            dl_load_at = now;
            dl_at_ms = dl_seek_ms;
            dl_seek_ms = 0;
        }
    }
    if (dl_heard && !dl_quiet && !dl_next.told && dl_ready(&dl_next))
    {
        dl_push(SL_DLNA_NEXT, 0, dl_next.file, dl_next.title);
        dl_next.told = true;
    }
}

/* ---- descriptions */
#define AVT "urn:schemas-upnp-org:service:AVTransport:1"
#define RCS "urn:schemas-upnp-org:service:RenderingControl:1"
#define CMS "urn:schemas-upnp-org:service:ConnectionManager:1"
#define RENDERER "urn:schemas-upnp-org:device:MediaRenderer:1"
#define SINK "http-get:*:audio/mpeg:*,http-get:*:audio/mp3:*,http-get:*:audio/x-mp3:*,http-get:*:audio/flac:*,http-get:*:audio/x-flac:*," \
             "http-get:*:application/flac:*,http-get:*:audio/wav:*,http-get:*:audio/x-wav:*,http-get:*:audio/wave:*," \
             "http-get:*:audio/mp4:*,http-get:*:audio/x-m4a:*,http-get:*:audio/m4a:*,http-get:*:audio/aac:*,http-get:*:audio/x-aac:*," \
             "http-get:*:audio/aacp:*,http-get:*:audio/vnd.dlna.adts:*,http-get:*:audio/ogg:*,http-get:*:application/ogg:*," \
             "http-get:*:audio/x-ogg:*,http-get:*:audio/opus:*,http-get:*:audio/x-ms-wma:*,http-get:*:audio/aiff:*," \
             "http-get:*:audio/x-aiff:*,http-get:*:audio/ape:*,http-get:*:audio/x-ape:*,http-get:*:audio/x-monkeys-audio:*," \
             "http-get:*:audio/x-wavpack:*,http-get:*:audio/x-musepack:*,http-get:*:audio/dsf:*,http-get:*:audio/x-dsf:*," \
             "http-get:*:audio/dff:*,http-get:*:audio/x-dff:*,http-get:*:audio/dsd:*,http-get:*:audio/x-dsd:*"

/* Actions as "Name:in Arg Var,out Arg Var;..." and variables as "Var:type,..." */
static const char avt_actions[] =
    "SetAVTransportURI:in InstanceID A_ARG_TYPE_InstanceID,in CurrentURI AVTransportURI,in CurrentURIMetaData AVTransportURIMetaData;"
    "SetNextAVTransportURI:in InstanceID A_ARG_TYPE_InstanceID,in NextURI NextAVTransportURI,in NextURIMetaData NextAVTransportURIMetaData;"
    "GetMediaInfo:in InstanceID A_ARG_TYPE_InstanceID,out NrTracks NumberOfTracks,out MediaDuration CurrentMediaDuration,"
    "out CurrentURI AVTransportURI,out CurrentURIMetaData AVTransportURIMetaData,out NextURI NextAVTransportURI,"
    "out NextURIMetaData NextAVTransportURIMetaData,out PlayMedium PlaybackStorageMedium,out RecordMedium RecordStorageMedium,"
    "out WriteStatus RecordMediumWriteStatus;"
    "GetTransportInfo:in InstanceID A_ARG_TYPE_InstanceID,out CurrentTransportState TransportState,"
    "out CurrentTransportStatus TransportStatus,out CurrentSpeed TransportPlaySpeed;"
    "GetPositionInfo:in InstanceID A_ARG_TYPE_InstanceID,out Track CurrentTrack,out TrackDuration CurrentTrackDuration,"
    "out TrackMetaData CurrentTrackMetaData,out TrackURI CurrentTrackURI,out RelTime RelativeTimePosition,"
    "out AbsTime AbsoluteTimePosition,out RelCount RelativeCounterPosition,out AbsCount AbsoluteCounterPosition;"
    "GetDeviceCapabilities:in InstanceID A_ARG_TYPE_InstanceID,out PlayMedia PossiblePlaybackStorageMedia,"
    "out RecMedia PossibleRecordStorageMedia,out RecQualityModes PossibleRecordQualityModes;"
    "GetTransportSettings:in InstanceID A_ARG_TYPE_InstanceID,out PlayMode CurrentPlayMode,out RecQualityMode CurrentRecordQualityMode;"
    "Stop:in InstanceID A_ARG_TYPE_InstanceID;"
    "Play:in InstanceID A_ARG_TYPE_InstanceID,in Speed TransportPlaySpeed;"
    "Pause:in InstanceID A_ARG_TYPE_InstanceID;"
    "Seek:in InstanceID A_ARG_TYPE_InstanceID,in Unit A_ARG_TYPE_SeekMode,in Target A_ARG_TYPE_SeekTarget;"
    "Next:in InstanceID A_ARG_TYPE_InstanceID;"
    "Previous:in InstanceID A_ARG_TYPE_InstanceID;"
    "GetCurrentTransportActions:in InstanceID A_ARG_TYPE_InstanceID,out Actions CurrentTransportActions";
static const char avt_vars[] =
    "TransportState:string,TransportStatus:string,PlaybackStorageMedium:string,RecordStorageMedium:string,"
    "PossiblePlaybackStorageMedia:string,PossibleRecordStorageMedia:string,CurrentPlayMode:string,"
    "TransportPlaySpeed:string,RecordMediumWriteStatus:string,CurrentRecordQualityMode:string,"
    "PossibleRecordQualityModes:string,NumberOfTracks:ui4,CurrentTrack:ui4,CurrentTrackDuration:string,"
    "CurrentMediaDuration:string,CurrentTrackMetaData:string,CurrentTrackURI:string,AVTransportURI:string,"
    "AVTransportURIMetaData:string,NextAVTransportURI:string,NextAVTransportURIMetaData:string,"
    "RelativeTimePosition:string,AbsoluteTimePosition:string,RelativeCounterPosition:i4,AbsoluteCounterPosition:i4,"
    "CurrentTransportActions:string,LastChange:string,A_ARG_TYPE_SeekMode:string,A_ARG_TYPE_SeekTarget:string,"
    "A_ARG_TYPE_InstanceID:ui4";
static const char rcs_actions[] =
    "GetVolume:in InstanceID A_ARG_TYPE_InstanceID,in Channel A_ARG_TYPE_Channel,out CurrentVolume Volume;"
    "SetVolume:in InstanceID A_ARG_TYPE_InstanceID,in Channel A_ARG_TYPE_Channel,in DesiredVolume Volume;"
    "GetMute:in InstanceID A_ARG_TYPE_InstanceID,in Channel A_ARG_TYPE_Channel,out CurrentMute Mute;"
    "SetMute:in InstanceID A_ARG_TYPE_InstanceID,in Channel A_ARG_TYPE_Channel,in DesiredMute Mute;"
    "ListPresets:in InstanceID A_ARG_TYPE_InstanceID,out CurrentPresetNameList PresetNameList;"
    "SelectPreset:in InstanceID A_ARG_TYPE_InstanceID,in PresetName A_ARG_TYPE_PresetName";
static const char rcs_vars[] =
    "Volume:ui2,Mute:boolean,PresetNameList:string,LastChange:string,A_ARG_TYPE_Channel:string,"
    "A_ARG_TYPE_InstanceID:ui4,A_ARG_TYPE_PresetName:string";
static const char cms_actions[] =
    "GetProtocolInfo:out Source SourceProtocolInfo,out Sink SinkProtocolInfo;"
    "GetCurrentConnectionIDs:out ConnectionIDs CurrentConnectionIDs;"
    "GetCurrentConnectionInfo:in ConnectionID A_ARG_TYPE_ConnectionID,out RcsID A_ARG_TYPE_RcsID,"
    "out AVTransportID A_ARG_TYPE_AVTransportID,out ProtocolInfo A_ARG_TYPE_ProtocolInfo,"
    "out PeerConnectionManager A_ARG_TYPE_ConnectionManager,out PeerConnectionID A_ARG_TYPE_ConnectionID,"
    "out Direction A_ARG_TYPE_Direction,out Status A_ARG_TYPE_ConnectionStatus";
static const char cms_vars[] =
    "SourceProtocolInfo:string,SinkProtocolInfo:string,CurrentConnectionIDs:string,A_ARG_TYPE_ConnectionStatus:string,"
    "A_ARG_TYPE_ConnectionManager:string,A_ARG_TYPE_Direction:string,A_ARG_TYPE_ProtocolInfo:string,"
    "A_ARG_TYPE_ConnectionID:i4,A_ARG_TYPE_AVTransportID:i4,A_ARG_TYPE_RcsID:i4";

static size_t scpd(char *o, size_t n, const char *actions, const char *vars)
{
    size_t k = (size_t)snprintf(o, n, "<?xml version=\"1.0\"?><scpd xmlns=\"urn:schemas-upnp-org:service-1-0\">"
                                "<specVersion><major>1</major><minor>0</minor></specVersion><actionList>");
    char tmp[4096];
    strncpy(tmp, actions, sizeof tmp - 1);
    tmp[sizeof tmp - 1] = '\0';
    for (char *act = strtok(tmp, ";"); act && k < n; act = strtok(NULL, ";"))
    {
        char *colon = strchr(act, ':');
        if (colon) *colon = '\0';
        k += (size_t)snprintf(o + k, n - k, "<action><name>%s</name>", act);
        if (colon && colon[1])
        {
            k += (size_t)snprintf(o + k, n - k, "<argumentList>");
            for (char *arg = colon + 1; arg && *arg && k < n; )
            {
                char *next = strchr(arg, ',');
                if (next) *next = '\0';
                char dir[4], name[64], var[64];
                if (sscanf(arg, "%3s %63s %63s", dir, name, var) == 3)
                    k += (size_t)snprintf(o + k, n - k, "<argument><name>%s</name><direction>%s</direction>"
                                          "<relatedStateVariable>%s</relatedStateVariable></argument>",
                                          name, strcmp(dir, "in") ? "out" : "in", var);
                arg = next ? next + 1 : NULL;
            }
            k += (size_t)snprintf(o + k, n - k, "</argumentList>");
        }
        k += (size_t)snprintf(o + k, n - k, "</action>");
    }
    k += (size_t)snprintf(o + k, n - k, "</actionList><serviceStateTable>");
    strncpy(tmp, vars, sizeof tmp - 1);
    for (char *v = strtok(tmp, ","); v && k < n; v = strtok(NULL, ","))
    {
        char *colon = strchr(v, ':');
        if (!colon) continue;
        *colon = '\0';
        bool evented = !strcmp(v, "LastChange");
        k += (size_t)snprintf(o + k, n - k, "<stateVariable sendEvents=\"%s\"><name>%s</name><dataType>%s</dataType>"
                              "</stateVariable>", evented ? "yes" : "no", v, colon + 1);
    }
    k += (size_t)snprintf(o + k, n - k, "</serviceStateTable></scpd>");
    return k < n ? k : n - 1;
}

static size_t device_xml(char *o, size_t n)
{
    char name[128];
    xml_escape(name, sizeof name, dl_name);
    return (size_t)snprintf(o, n,
        "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\" xmlns:dlna=\"urn:schemas-dlna-org:device-1-0\">"
        "<specVersion><major>1</major><minor>0</minor></specVersion><device>"
        "<deviceType>" RENDERER "</deviceType><friendlyName>%s</friendlyName>"
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
        "<manufacturer>GabagoolOS</manufacturer><modelName>FiiO M6</modelName><modelNumber>1</modelNumber>"
#else
        "<manufacturer>GabagoolOS</manufacturer><modelName>HiBy R1</modelName><modelNumber>1</modelNumber>"
#endif
        "<dlna:X_DLNADOC>DMR-1.50</dlna:X_DLNADOC><UDN>%s</UDN><serviceList>"
        "<service><serviceType>" AVT "</serviceType><serviceId>urn:upnp-org:serviceId:AVTransport</serviceId>"
        "<SCPDURL>/avt.xml</SCPDURL><controlURL>/ctl/avt</controlURL><eventSubURL>/evt/avt</eventSubURL></service>"
        "<service><serviceType>" RCS "</serviceType><serviceId>urn:upnp-org:serviceId:RenderingControl</serviceId>"
        "<SCPDURL>/rcs.xml</SCPDURL><controlURL>/ctl/rcs</controlURL><eventSubURL>/evt/rcs</eventSubURL></service>"
        "<service><serviceType>" CMS "</serviceType><serviceId>urn:upnp-org:serviceId:ConnectionManager</serviceId>"
        "<SCPDURL>/cms.xml</SCPDURL><controlURL>/ctl/cms</controlURL><eventSubURL>/evt/cms</eventSubURL></service>"
        "</serviceList></device></root>", name, dl_uuid);
}

/* ---- SOAP */
static const char *transport_state(const struct sl_dlna_state *st)
{
    if (!dl_cur.no) return "NO_MEDIA_PRESENT";
    if (!dl_heard) return dl_want ? "TRANSITIONING" : "STOPPED";
    return st->playing == 2 ? "PAUSED_PLAYBACK" : sl_stream_waits() ? "TRANSITIONING" : "PLAYING";
}
static const char *transport_status(void) { return dl_cur.failed && !dl_heard ? "ERROR_OCCURRED" : "OK"; }
static long dl_length(const struct sl_dlna_state *st) { return dl_heard && st->length_ms > 0 ? st->length_ms : dl_cur.ms; }

/* an address and what the phone says of it, from an action's arguments */
static bool dl_sent(const char *body, const char *uri_arg, const char *meta_arg, char *uri, size_t un, char *meta, size_t mn)
{
    if (!xml_arg(body, uri_arg, uri, un) && uri[0]) return false;      /* longer than any we could ask for */
    if (!xml_arg(body, meta_arg, meta, mn)) meta[0] = '\0';
    xml_unescape(uri);
    xml_unescape(meta);
    if (!dl_one_line(uri)) return false;
    return !uri[0] || !strncasecmp(uri, "http://", 7) || !strncasecmp(uri, "https://", 8);
}
static bool dl_same(const struct dl_item *it, const char *uri, const char *meta)
{
    return it->no && !it->failed && !strcmp(it->uri, uri) && (!strcmp(it->meta, meta) || strlen(meta) >= sizeof it->meta);
}

/* Handle one action; the reply's arguments go into args. 0, or UPnP's number for what is wrong. */
static int soap_action(const char *service, const char *action, const char *body, char *args, size_t n)
{
    static char uri[2048], meta[16384], e1[4200], e2[6144], e3[4200], e4[6144];
    char v[64], t1[16], t2[16];
    args[0] = '\0';
    pthread_mutex_lock(&dl_lock);
    struct sl_dlna_state st = dl_state;
    pthread_mutex_unlock(&dl_lock);
    if (!strcmp(service, AVT))
    {
        if (!strcmp(action, "SetAVTransportURI"))
        {
            if (!dl_sent(body, "CurrentURI", "CurrentURIMetaData", uri, sizeof uri, meta, sizeof meta)) return 716;
            dl_want = dl_heard && st.playing == 1;    /* the state stays as it is: it was playing, so this one will */
            if (dl_heard) dl_push(SL_DLNA_STOP, 0, NULL, NULL);
            if (!uri[0]) { dl_before = dl_cur.no; dl_drop(&dl_cur); }
            else if (dl_same(&dl_next, uri, meta)) dl_turn();          /* on its way here already */
            else if (!dl_same(&dl_cur, uri, meta)) { dl_before = dl_cur.no; dl_set(&dl_cur, uri, meta); }
            if (dl_next.no) dl_drop(&dl_next);
            dl_heard = dl_cur.told = false;
            dl_seek_ms = dl_at_ms = dl_len_ms = 0;
            dl_quiet = 0;
        }
        else if (!strcmp(action, "SetNextAVTransportURI"))
        {
            if (!dl_sent(body, "NextURI", "NextURIMetaData", uri, sizeof uri, meta, sizeof meta)) return 716;
            if (dl_next.no && dl_same(&dl_next, uri, meta)) return 0;
            if (dl_next.told) dl_push(SL_DLNA_NEXT, 0, NULL, NULL);    /* out of the list again */
            if (uri[0]) dl_set(&dl_next, uri, meta);
            else dl_drop(&dl_next);
        }
        else if (!strcmp(action, "Play"))
        {
            if (!dl_cur.no) return 701;
            if (dl_cur.failed && !dl_heard) { dl_cur.failed = dl_cur.whole = false; dl_cur.told = false; }   /* once more */
            if (dl_heard && st.playing == 2) dl_push(SL_DLNA_PLAY, 0, NULL, NULL);
            dl_want = true;
        }
        else if (!strcmp(action, "Pause"))
        {
            if (!dl_cur.no) return 701;
            if (dl_heard) dl_push(SL_DLNA_PAUSE, 0, NULL, NULL);
            else if (!dl_cur.told) dl_want = false;
        }
        else if (!strcmp(action, "Stop"))
        {
            dl_want = dl_heard = dl_cur.told = dl_next.told = false;
            dl_seek_ms = dl_at_ms = 0;
            dl_quiet = 0;
            dl_push(SL_DLNA_STOP, 0, NULL, NULL);
        }
        else if (!strcmp(action, "Seek"))
        {
            xml_arg(body, "Unit", v, sizeof v);
            bool time = !strcmp(v, "REL_TIME") || !strcmp(v, "ABS_TIME");
            if (!time && strcmp(v, "TRACK_NR")) return 710;
            if (!dl_cur.no) return 701;
            xml_arg(body, "Target", v, sizeof v);
            long ms = time ? parse_hms(v) : atoi(v) == 1 ? 0 : -1, len = dl_length(&st);
            if (ms < 0 || (len > 0 && ms > len)) return 711;
            if (dl_heard) dl_push(SL_DLNA_SEEK, ms, NULL, NULL);
            else dl_seek_ms = ms;                                      /* it starts there */
        }
        else if (!strcmp(action, "Next"))
        {
            if (!dl_next.no) return 711;
            dl_turn();
            dl_heard = dl_cur.told = false;
            dl_want = true;
        }
        else if (!strcmp(action, "Previous"))
        {
            if (!dl_cur.no) return 701;
            if (dl_heard) dl_push(SL_DLNA_SEEK, 0, NULL, NULL);
            else dl_seek_ms = 0;
        }
        else if (!strcmp(action, "GetTransportInfo"))
            snprintf(args, n, "<CurrentTransportState>%s</CurrentTransportState>"
                     "<CurrentTransportStatus>%s</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>", transport_state(&st), transport_status());
        else if (!strcmp(action, "GetPositionInfo") || !strcmp(action, "GetMediaInfo"))
        {
            hms(t1, sizeof t1, dl_length(&st));
            hms(t2, sizeof t2, dl_heard ? (st.playing ? st.elapsed_ms : dl_at_ms) : dl_want && dl_cur.told ? dl_at_ms : dl_seek_ms);
            xml_escape(e1, sizeof e1, dl_cur.uri);
            xml_escape(e2, sizeof e2, dl_cur.meta);
            if (!strcmp(action, "GetPositionInfo"))
                snprintf(args, n, "<Track>%d</Track><TrackDuration>%s</TrackDuration><TrackMetaData>%s</TrackMetaData>"
                         "<TrackURI>%s</TrackURI><RelTime>%s</RelTime><AbsTime>%s</AbsTime>"
                         "<RelCount>2147483647</RelCount><AbsCount>2147483647</AbsCount>",
                         dl_cur.no ? 1 : 0, t1, e2, e1, t2, t2);
            else
            {
                xml_escape(e3, sizeof e3, dl_next.uri);
                xml_escape(e4, sizeof e4, dl_next.meta);
                snprintf(args, n, "<NrTracks>%d</NrTracks><MediaDuration>%s</MediaDuration><CurrentURI>%s</CurrentURI>"
                         "<CurrentURIMetaData>%s</CurrentURIMetaData><NextURI>%s</NextURI><NextURIMetaData>%s</NextURIMetaData>"
                         "<PlayMedium>NETWORK</PlayMedium><RecordMedium>NOT_IMPLEMENTED</RecordMedium>"
                         "<WriteStatus>NOT_IMPLEMENTED</WriteStatus>", dl_cur.no ? 1 : 0, t1, e1, e2, e3, e4);
            }
        }
        else if (!strcmp(action, "GetDeviceCapabilities"))
            snprintf(args, n, "<PlayMedia>NETWORK</PlayMedia><RecMedia>NOT_IMPLEMENTED</RecMedia>"
                     "<RecQualityModes>NOT_IMPLEMENTED</RecQualityModes>");
        else if (!strcmp(action, "GetTransportSettings"))
            snprintf(args, n, "<PlayMode>NORMAL</PlayMode><RecQualityMode>NOT_IMPLEMENTED</RecQualityMode>");
        else if (!strcmp(action, "GetCurrentTransportActions"))
            snprintf(args, n, "<Actions>%s%s</Actions>", dl_cur.no ? "Play,Pause,Stop,Seek" : "", dl_next.no ? ",Next" : "");
        else return 401;
        return 0;
    }
    if (!strcmp(service, RCS))
    {
        if (!strcmp(action, "GetVolume")) snprintf(args, n, "<CurrentVolume>%d</CurrentVolume>", dl_muted ? dl_loud : st.volume);
        else if (!strcmp(action, "SetVolume"))
        {
            xml_arg(body, "DesiredVolume", v, sizeof v);
            int vol = atoi(v);
            dl_muted = false;
            dl_push(SL_DLNA_VOLUME, vol < 0 ? 0 : vol > 100 ? 100 : vol, NULL, NULL);
        }
        else if (!strcmp(action, "GetMute")) snprintf(args, n, "<CurrentMute>%d</CurrentMute>", dl_muted);
        else if (!strcmp(action, "SetMute"))
        {
            xml_arg(body, "DesiredMute", v, sizeof v);
            bool on = v[0] == '1' || !strcasecmp(v, "true") || !strcasecmp(v, "yes");
            if (on == dl_muted || !dl_heard) return 0;                 /* a phone turns down its own song only */
            if (on) dl_loud = st.volume;
            dl_muted = on;
            dl_push(SL_DLNA_VOLUME, on ? 0 : dl_loud, NULL, NULL);
        }
        else if (!strcmp(action, "ListPresets")) snprintf(args, n, "<CurrentPresetNameList>FactoryDefaults</CurrentPresetNameList>");
        else if (!strcmp(action, "SelectPreset")) {}
        else return 401;
        return 0;
    }
    if (!strcmp(service, CMS))
    {
        if (!strcmp(action, "GetProtocolInfo")) snprintf(args, n, "<Source></Source><Sink>" SINK "</Sink>");
        else if (!strcmp(action, "GetCurrentConnectionIDs")) snprintf(args, n, "<ConnectionIDs>0</ConnectionIDs>");
        else if (!strcmp(action, "GetCurrentConnectionInfo"))
            snprintf(args, n, "<RcsID>0</RcsID><AVTransportID>0</AVTransportID><ProtocolInfo></ProtocolInfo>"
                     "<PeerConnectionManager></PeerConnectionManager><PeerConnectionID>-1</PeerConnectionID>"
                     "<Direction>Input</Direction><Status>OK</Status>");
        else return 401;
        return 0;
    }
    return 401;
}

static void http_send(int c, const char *status, const char *ctype, const char *body, size_t len, const char *extra)
{
    char head[512];
    int hl = snprintf(head, sizeof head, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                      "Server: Linux/1.0 UPnP/1.0 GabagoolOS/1.0\r\nConnection: close\r\n%s\r\n",
                      status, ctype, len, extra ? extra : "");
    if (send(c, head, (size_t)hl, MSG_NOSIGNAL) == hl && len) send(c, body, len, MSG_NOSIGNAL);
}

/* one header's value, "" when it is not there */
static void http_header(const char *req, const char *body, const char *name, char *out, size_t n)
{
    size_t nl = strlen(name);
    out[0] = '\0';
    for (const char *l = strstr(req, "\r\n"); l && l + 2 < body; l = strstr(l + 2, "\r\n"))
    {
        if (strncasecmp(l + 2, name, nl) || l[2 + nl] != ':') continue;
        const char *v = l + 3 + nl;
        while (*v == ' ' || *v == '\t') v++;
        snprintf(out, n, "%.*s", (int)strcspn(v, "\r\n"), v);
        return;
    }
}

/* ---- events: who wants to hear, and what changed */
#define DL_SUBS 8
static struct dl_sub {
    char what;                              /* 'a' AVTransport, 'r' RenderingControl, 'c' ConnectionManager; 0 free */
    bool fresh;                             /* it has not heard how things are now */
    unsigned id;
    struct sockaddr_in to;
    char path[256];
    uint32_t seq, until, again;             /* again: a call it missed is made anew then */
    int missed;
} dl_subs[DL_SUBS];
static unsigned dl_sub_ids;
static char dl_args[16384], dl_out[24576];   /* the server's thread */

static void dl_subscribe(int c, const char *req, const char *body, const char *path, const struct sockaddr_in *from, bool on)
{
    char v[400], extra[160];
    struct dl_sub *s = NULL;
    http_header(req, body, "SID", v, sizeof v);
    const char *id = strrchr(v, '-');
    for (int i = 0; id && i < DL_SUBS; i++) if (dl_subs[i].what && dl_subs[i].id == strtoul(id + 1, NULL, 16)) s = &dl_subs[i];
    if (v[0] && !s) { http_send(c, "412 Precondition Failed", "text/plain", "", 0, NULL); return; }
    if (!on)
    {
        if (s) s->what = 0;
        http_send(c, s ? "200 OK" : "412 Precondition Failed", "text/plain", "", 0, NULL);
        return;
    }
    if (!s)
    {
        /* <http://address:port/path>, and only to who asks: the player calls nobody on another's behalf */
        char ip[16] = "", at[256] = "/", peer[16];
        int port = 80;
        http_header(req, body, "CALLBACK", v, sizeof v);
        const char *u = strstr(v, "http://");
        size_t k = u ? strspn(u + 7, "0123456789.") : 0;
        if (k && k < sizeof ip)
        {
            memcpy(ip, u + 7, k);
            u += 7 + k;
            if (*u == ':') port = (int)strtol(u + 1, (char **)&u, 10);
            if (*u == '/') snprintf(at, sizeof at, "%.*s", (int)strcspn(u, "> "), u);
            else if (*u != '>') port = 0;
        }
        inet_ntop(AF_INET, &from->sin_addr, peer, sizeof peer);
        if (strcmp(ip, peer) || port <= 0 || port > 65535) { http_send(c, "412 Precondition Failed", "text/plain", "", 0, NULL); return; }
        for (int i = 0; i < DL_SUBS && !s; i++) if (!dl_subs[i].what) s = &dl_subs[i];
        for (int i = 0; i < DL_SUBS && !s; i++) if (dl_subs[i].missed) s = &dl_subs[i];
        if (!s) { http_send(c, "503 Service Unavailable", "text/plain", "", 0, NULL); return; }
        memset(s, 0, sizeof *s);
        s->what = strstr(path, "avt") ? 'a' : strstr(path, "rcs") ? 'r' : 'c';
        s->fresh = true;
        s->id = ++dl_sub_ids;
        s->to = *from;
        s->to.sin_port = htons((uint16_t)port);
        snprintf(s->path, sizeof s->path, "%s", at);
    }
    http_header(req, body, "TIMEOUT", v, sizeof v);
    int secs = !strncasecmp(v, "Second-", 7) ? atoi(v + 7) : 1800;
    if (secs < 60 || secs > 1800) secs = secs < 60 && secs > 0 ? 60 : 1800;
    s->until = net_ms() + (uint32_t)secs * 1000 + 5000;
    snprintf(extra, sizeof extra, "SID: uuid:5c0995d1-5100-4000-9000-%012x\r\nTIMEOUT: Second-%d\r\n", s->id, secs);
    http_send(c, "200 OK", "text/plain", "", 0, extra);
}

static bool dl_notify(struct dl_sub *s, const char *msg, size_t len)
{
    char head[640], peer[16], b[256];
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    int r = connect(fd, (struct sockaddr *)&s->to, sizeof s->to), err = 0;
    socklen_t el = sizeof err;
    struct pollfd pw = { fd, POLLOUT, 0 };
    if (r < 0 && errno == EINPROGRESS && poll(&pw, 1, 1000) == 1 && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) && !err) r = 0;
    fcntl(fd, F_SETFL, 0);
    struct timeval tv = { 1, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    inet_ntop(AF_INET, &s->to.sin_addr, peer, sizeof peer);
    int hl = snprintf(head, sizeof head, "NOTIFY %s HTTP/1.1\r\nHOST: %s:%d\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n"
                      "CONTENT-LENGTH: %zu\r\nNT: upnp:event\r\nNTS: upnp:propchange\r\nSID: uuid:5c0995d1-5100-4000-9000-%012x\r\n"
                      "SEQ: %u\r\nConnection: close\r\n\r\n", s->path, peer, ntohs(s->to.sin_port), len, s->id, (unsigned)s->seq);
    bool ok = !r && hl < (int)sizeof head && send(fd, head, (size_t)hl, MSG_NOSIGNAL) == hl && send(fd, msg, len, MSG_NOSIGNAL) == (ssize_t)len;
    ssize_t got = ok ? recv(fd, b, sizeof b - 1, 0) : 0;
    close(fd);
    if (ok && ++s->seq == 0) s->seq = 1;   /* a number it never saw would tell it that it missed something */
    if (got > 12) { b[got] = '\0'; if (!strncmp(b, "HTTP/1.", 7) && atoi(b + 9) == 412) s->what = 0; }   /* it does not know us any more */
    return ok;
}

/* a service's news into out */
static size_t dl_news(char what, const struct sl_dlna_state *st, bool brief, char *out, size_t n)
{
    static char e1[4200], e2[6144], e3[4200], in[12288];
    char t[16];
    size_t k = (size_t)snprintf(out, n, "<?xml version=\"1.0\"?><e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\">");
    if (what == 'c')
        return k + (size_t)snprintf(out + k, n - k, "<e:property><SourceProtocolInfo></SourceProtocolInfo></e:property><e:property>"
                                    "<SinkProtocolInfo>" SINK "</SinkProtocolInfo></e:property><e:property><CurrentConnectionIDs>0"
                                    "</CurrentConnectionIDs></e:property></e:propertyset>");
    if (what == 'r')
        snprintf(in, sizeof in, "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/RCS/\"><InstanceID val=\"0\">"
                 "<Volume channel=\"Master\" val=\"%d\"/><Mute channel=\"Master\" val=\"%d\"/></InstanceID></Event>",
                 dl_muted ? dl_loud : st->volume, dl_muted);
    else
    {
        hms(t, sizeof t, dl_length(st));
        xml_escape(e1, sizeof e1, dl_cur.uri);
        xml_escape(e2, sizeof e2, brief ? "" : dl_cur.meta);
        xml_escape(e3, sizeof e3, dl_next.uri);
        int l = snprintf(in, sizeof in, "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/AVT/\"><InstanceID val=\"0\">"
                         "<TransportState val=\"%s\"/><TransportStatus val=\"%s\"/><TransportPlaySpeed val=\"1\"/><CurrentPlayMode val=\"NORMAL\"/>"
                         "<NumberOfTracks val=\"%d\"/><CurrentTrack val=\"%d\"/><CurrentTrackDuration val=\"%s\"/><CurrentMediaDuration val=\"%s\"/>"
                         "<CurrentTrackURI val=\"%s\"/><AVTransportURI val=\"%s\"/><NextAVTransportURI val=\"%s\"/>"
                         "<CurrentTransportActions val=\"%s%s\"/>", transport_state(st), transport_status(), dl_cur.no ? 1 : 0, dl_cur.no ? 1 : 0,
                         t, t, e1, e1, e3, dl_cur.no ? "Play,Pause,Stop,Seek" : "", dl_next.no ? ",Next" : "");
        if (l < 0 || l >= (int)sizeof in) return 0;
        l += snprintf(in + l, sizeof in - (size_t)l, "%s%s%s</InstanceID></Event>", e2[0] ? "<CurrentTrackMetaData val=\"" : "", e2, e2[0] ? "\"/>" : "");
        if (l >= (int)sizeof in) return 0;
    }
    k += (size_t)snprintf(out + k, n - k, "<e:property><LastChange>");
    size_t w = xml_escape(out + k, n - k - 64, in);
    if (!w) return 0;
    k += w;
    return k + (size_t)snprintf(out + k, n - k, "</LastChange></e:property></e:propertyset>");
}

/* tells who asked, at most five times a second. The phones are called with nothing
 * locked; after one that is slow or gone the others wait for the next round, so
 * that songs go on coming and DLNA can be turned off */
static void dl_tell(void)
{
    static unsigned was_a, was_r;
    static uint32_t last;
    static bool due_a, due_r;
    static int first;
    uint32_t now = net_ms();
    bool any = false;
    for (int i = 0; i < DL_SUBS; i++)
    {
        struct dl_sub *s = &dl_subs[i];
        if (s->what && ((int32_t)(now - s->until) >= 0 || s->missed >= 8)) s->what = 0;   /* half a minute */
        any = any || s->what;
    }
    if (!any) return;
    pthread_mutex_lock(&dl_files);
    pthread_mutex_lock(&dl_lock);
    struct sl_dlna_state st = dl_state;
    pthread_mutex_unlock(&dl_lock);
    char sig[160];
    unsigned a = 2166136261u, r = (unsigned)(dl_muted ? dl_loud * 2 + 1 : st.volume * 2);
    snprintf(sig, sizeof sig, "%s %s %u %u %ld", transport_state(&st), transport_status(), dl_cur.no, dl_next.no, dl_length(&st) / 1000);
    for (const char *p = sig; *p; p++) a = (a ^ (uint8_t)*p) * 16777619u;
    if (a != was_a) { was_a = a; due_a = true; }
    if (r != was_r) { was_r = r; due_r = true; }
    if ((due_a || due_r) && now - last >= 200)
    {
        for (int i = 0; i < DL_SUBS; i++)
            if ((dl_subs[i].what == 'a' && due_a) || (dl_subs[i].what == 'r' && due_r)) dl_subs[i].fresh = true;
        due_a = due_r = false;
        last = now;
    }
    for (int i = 0, from = first; i < DL_SUBS && dl_run; i++)
    {
        struct dl_sub *s = &dl_subs[(from + i) % DL_SUBS];
        if (!s->what || !s->fresh || (s->missed && (int32_t)(now - s->again) < 0)) continue;
        size_t len = dl_news(s->what, &st, false, dl_out, sizeof dl_out);
        if (!len) len = dl_news(s->what, &st, true, dl_out, sizeof dl_out);
        pthread_mutex_unlock(&dl_files);
        now = net_ms();
        s->missed = !len || dl_notify(s, dl_out, len) ? 0 : s->missed + 1;
        s->fresh = s->missed > 0;               /* it hears how things are the next time round */
        s->again = net_ms() + (uint32_t)s->missed * 1000;
        bool slow = s->missed || net_ms() - now > 300;
        pthread_mutex_lock(&dl_files);
        if (slow) { first = (from + i + 1) % DL_SUBS; break; }
    }
    pthread_mutex_unlock(&dl_files);
}

/* Strict Host header check for local servers: numeric IPv4, bracketed IPv6 literal, or "localhost". */
static bool net_host_is_local_literal(const char *host)
{
    if (!host || !host[0]) return false;
    if (host[0] == '[')
    {
        const char *rb = strchr(host + 1, ']');
        if (!rb || rb == host + 1) return false;
        for (const char *p = host + 1; p < rb; p++)
            if (!isxdigit((unsigned char)*p) && *p != ':' && *p != '.') return false;
        if (rb[1] == '\0') return true;
        if (rb[1] != ':' || !rb[2]) return false;
        for (const char *p = rb + 2; *p; p++)
            if (!isdigit((unsigned char)*p)) return false;
        return true;
    }
    const char *colon = strchr(host, ':');
    size_t hl = colon ? (size_t)(colon - host) : strlen(host);
    if (!hl) return false;
    if (colon)
    {
        if (!colon[1]) return false;
        for (const char *p = colon + 1; *p; p++)
            if (!isdigit((unsigned char)*p)) return false;
    }
    if (hl == 9 && !strncasecmp(host, "localhost", 9)) return true;
    if (hl >= 64) return false;
    char ip[64];
    memcpy(ip, host, hl);
    ip[hl] = '\0';
    struct in_addr a;
    return inet_pton(AF_INET, ip, &a) == 1;
}

/* Control points (phone apps, other players) name us by our address and
 * send no Origin. A web page does: through a name that is really ours
 * (DNS rebinding) or from another site, it must not drive the player. */
static bool dl_trusted(const char *req, const char *body)
{
    bool has_host = false;
    for (const char *l = strstr(req, "\r\n"); l && l + 2 < body; l = strstr(l + 2, "\r\n"))
    {
        const char *v = l + 2;
        if (!strncasecmp(v, "Origin:", 7)) return false;
        if (!strncasecmp(v, "Host:", 5))
        {
            v += 5;
            while (*v == ' ' || *v == '\t') v++;
            char host[200];
            size_t hl = strcspn(v, "\r\n");
            while (hl && (v[hl - 1] == ' ' || v[hl - 1] == '\t')) hl--;
            if (hl >= sizeof host) return false;
            memcpy(host, v, hl);
            host[hl] = '\0';
            if (!net_host_is_local_literal(host)) return false;
            has_host = true;
        }
    }
    return has_host;
}
static void http_client(int c, const struct sockaddr_in *from)
{
    static char req[32768];
    char *const out = dl_out, *const args = dl_args;
    size_t n = 0;
    struct timeval tv = { 3, 0 };
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    char *body = NULL;
    size_t want = 0;
    bool bad_cl = false;
    /* the whole request within 5 s: one slow sender held this thread, and
     * with it discovery and turning DLNA off, for as long as it liked */
    uint32_t until = net_ms() + 5000;
    while (n < sizeof req - 1 && dl_run && (int32_t)(until - net_ms()) > 0)
    {
        ssize_t r = recv(c, req + n, sizeof req - 1 - n, 0);
        if (r <= 0) break;
        n += (size_t)r;
        req[n] = '\0';
        if (!body && (body = strstr(req, "\r\n\r\n")))
        {
            body += 4;
            char *cl = strcasestr(req, "\r\nContent-Length:");
            if (cl && cl < body)
            {
                const char *p = cl + 17;
                while (*p == ' ' || *p == '\t') p++;
                char *endp = NULL;
                long long clv = isdigit((unsigned char)*p) ? strtoll(p, &endp, 10) : -1;
                if (clv < 0 || !endp || (*endp != '\r' && *endp != '\n' && *endp != ' ' && *endp != '\t') ||
                    (size_t)clv > sizeof req - 1 - (size_t)(body - req))
                { bad_cl = true; break; }
                want = (size_t)(body - req) + (size_t)clv;
            }
            else want = (size_t)(body - req);
        }
        if (body && n >= want) break;
    }
    if (!body || bad_cl) { if (bad_cl) http_send(c, "400 Bad Request", "text/plain", "", 0, NULL); return; }
    char method[16], path[256];
    if (sscanf(req, "%15s %255s", method, path) != 2) return;
    if (!dl_trusted(req, body)) { http_send(c, "403 Forbidden", "text/plain", "", 0, NULL); return; }
    if (!strcmp(method, "GET") || !strcmp(method, "HEAD"))
    {
        size_t len;
        if (!strcmp(path, "/desc.xml")) len = device_xml(out, sizeof dl_out);
        else if (!strcmp(path, "/avt.xml")) len = scpd(out, sizeof dl_out, avt_actions, avt_vars);
        else if (!strcmp(path, "/rcs.xml")) len = scpd(out, sizeof dl_out, rcs_actions, rcs_vars);
        else if (!strcmp(path, "/cms.xml")) len = scpd(out, sizeof dl_out, cms_actions, cms_vars);
        else { http_send(c, "404 Not Found", "text/plain", "", 0, NULL); return; }
        http_send(c, "200 OK", "text/xml; charset=\"utf-8\"", out, strcmp(method, "HEAD") ? len : 0, NULL);
        return;
    }
    if (!strcmp(method, "SUBSCRIBE") || !strcmp(method, "UNSUBSCRIBE")) { dl_subscribe(c, req, body, path, from, method[0] == 'S'); return; }
    if (strcmp(method, "POST")) { http_send(c, "405 Method Not Allowed", "text/plain", "", 0, NULL); return; }
    /* SOAPACTION: "urn:...:service:X:1#Action" */
    char *sa = strcasestr(req, "\r\nSOAPACTION:");
    if (!sa || sa > body) { http_send(c, "400 Bad Request", "text/plain", "", 0, NULL); return; }
    sa += 13;
    while (*sa == ' ' || *sa == '"') sa++;
    char service[128] = "", action[64] = "";
    char *hash = strchr(sa, '#');
    if (hash && (size_t)(hash - sa) < sizeof service)
    {
        memcpy(service, sa, (size_t)(hash - sa));
        service[hash - sa] = '\0';
        sscanf(hash + 1, "%63[A-Za-z]", action);
    }
    const char *svc = strstr(path, "avt") ? AVT : strstr(path, "rcs") ? RCS : CMS;
    if (!strstr(service, "AVTransport") && !strstr(service, "RenderingControl") && !strstr(service, "ConnectionManager"))
        strcpy(service, svc);
    else strcpy(service, strstr(service, "AVTransport") ? AVT : strstr(service, "RenderingControl") ? RCS : CMS);
    size_t len;
    pthread_mutex_lock(&dl_files);
    int wrong = soap_action(service, action, body, args, sizeof dl_args);
    pthread_mutex_unlock(&dl_files);
    if (!wrong)
    {
        len = (size_t)snprintf(out, sizeof dl_out,
            "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%sResponse xmlns:u=\"%s\">%s"
            "</u:%sResponse></s:Body></s:Envelope>", action, service, args, action);
        http_send(c, "200 OK", "text/xml; charset=\"utf-8\"", out, len < sizeof dl_out ? len : sizeof dl_out - 1, "EXT:\r\n");
    }
    else
    {
        len = (size_t)snprintf(out, sizeof dl_out,
            "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><s:Fault><faultcode>s:Client</faultcode>"
            "<faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\">"
            "<errorCode>%d</errorCode><errorDescription>%s</errorDescription></UPnPError></detail>"
            "</s:Fault></s:Body></s:Envelope>", wrong, wrong == 401 ? "Invalid Action" : wrong == 701 ? "Transition not available" :
            wrong == 710 ? "Seek mode not supported" : wrong == 711 ? "Illegal seek target" : "Resource not found");
        http_send(c, "500 Internal Server Error", "text/xml; charset=\"utf-8\"", out, len, NULL);
    }
}

/* ---- SSDP */
static const char *const ssdp_types[] = { "upnp:rootdevice", "", RENDERER, AVT, RCS, CMS };

static void ssdp_usn(char *usn, size_t n, const char *type)
{
    if (!type[0]) snprintf(usn, n, "%s", dl_uuid);
    else snprintf(usn, n, "%s::%s", dl_uuid, type);
}

static void ssdp_notify(const char *nts)
{
    char ip[16], msg[768], usn[256];
    net_local_ip(ip, sizeof ip);
    if (!ip[0] || sl_net_dlna_test_port) return;
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(1900);
    to.sin_addr.s_addr = inet_addr("239.255.255.250");
    for (unsigned i = 0; i < sizeof ssdp_types / sizeof ssdp_types[0]; i++)
    {
        const char *nt = ssdp_types[i][0] ? ssdp_types[i] : dl_uuid;
        ssdp_usn(usn, sizeof usn, ssdp_types[i]);
        int len = snprintf(msg, sizeof msg, "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
                           "CACHE-CONTROL: max-age=1800\r\nLOCATION: http://%s:%d/desc.xml\r\nNT: %s\r\nNTS: %s\r\n"
                           "SERVER: Linux/1.0 UPnP/1.0 GabagoolOS/1.0\r\nUSN: %s\r\n\r\n", ip, DLNA_PORT, nt, nts, usn);
        sendto(dl_ssdp, msg, (size_t)len, 0, (struct sockaddr *)&to, sizeof to);
    }
}

static void ssdp_answer(const char *req, const struct sockaddr_in *from)
{
    if (strncmp(req, "M-SEARCH", 8)) return;
    const char *st = strcasestr(req, "\r\nST:");
    if (!st) return;
    st += 5;
    while (*st == ' ') st++;
    char want[160];
    size_t l = strcspn(st, "\r\n");
    if (l >= sizeof want) return;
    memcpy(want, st, l);
    want[l] = '\0';
    char ip[16], msg[768], usn[256];
    net_local_ip(ip, sizeof ip);
    if (!ip[0]) return;
    for (unsigned i = 0; i < sizeof ssdp_types / sizeof ssdp_types[0]; i++)
    {
        const char *type = ssdp_types[i][0] ? ssdp_types[i] : dl_uuid;
        if (strcmp(want, "ssdp:all") && strcmp(want, type)) continue;
        ssdp_usn(usn, sizeof usn, ssdp_types[i]);
        int len = snprintf(msg, sizeof msg, "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\n"
                           "LOCATION: http://%s:%d/desc.xml\r\nSERVER: Linux/1.0 UPnP/1.0 GabagoolOS/1.0\r\n"
                           "ST: %s\r\nUSN: %s\r\n\r\n", ip, DLNA_PORT, type, usn);
        sendto(dl_ssdp, msg, (size_t)len, 0, (const struct sockaddr *)from, sizeof *from);
    }
}

static void *dl_server(void *unused)
{
    (void)unused;
    uint32_t next_notify = 0;
    while (dl_run)
    {
        if ((int32_t)(net_ms() - next_notify) >= 0)
        {
            ssdp_notify("ssdp:alive");
            next_notify = net_ms() + 30000;
        }
        fd_set rd;
        pthread_mutex_lock(&dl_files);
        dl_step();
        int nap = sl_net_dlna_busy() ? 100 : dl_heard ? 250 : 1000;
        pthread_mutex_unlock(&dl_files);
        dl_tell();
        FD_ZERO(&rd);
        FD_SET(dl_http, &rd);
        FD_SET(dl_ssdp, &rd);
        struct timeval tv = { nap / 1000, nap % 1000 * 1000 };
        int top = dl_http > dl_ssdp ? dl_http : dl_ssdp;
        if (select(top + 1, &rd, NULL, NULL, &tv) <= 0) continue;
        if (FD_ISSET(dl_ssdp, &rd))
        {
            char buf[1500];
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            ssize_t r = recvfrom(dl_ssdp, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
            if (r > 0) { buf[r] = '\0'; ssdp_answer(buf, &from); }
        }
        if (FD_ISSET(dl_http, &rd))
        {
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            int c = accept(dl_http, (struct sockaddr *)&from, &fl);
            if (c >= 0) { http_client(c, &from); close(c); }
        }
    }
    ssdp_notify("ssdp:byebye");
    return NULL;
}

/* nothing more comes to the card; what is here still plays */
static void dl_let_go(void)
{
    pthread_mutex_lock(&dl_files);
    dl_drop(&dl_cur);
    dl_drop(&dl_next);
    dl_want = dl_heard = false;
    pthread_mutex_unlock(&dl_files);
}

bool sl_net_dlna_start(const char *name)
{
    if (dl_thread_up) return true;
    strncpy(dl_name, name, sizeof dl_name - 1);
    char host[64] = "gabagoolos";
    gethostname(host, sizeof host - 1);
    uint32_t h = 2166136261u;
    for (const char *p = host; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    snprintf(dl_uuid, sizeof dl_uuid, "uuid:5c0995d1-5100-4000-8000-%012x", h);
    int one = 1;
    dl_http = socket(AF_INET, SOCK_STREAM, 0);
    dl_ssdp = socket(AF_INET, SOCK_DGRAM, 0);
    if (dl_http < 0 || dl_ssdp < 0) goto fail;
    setsockopt(dl_http, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(dl_ssdp, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(dl_ssdp, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(DLNA_PORT);
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
    if (sl_net_dlna_test_port) { a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((uint16_t)sl_net_dlna_test_port); }
#endif
    if (bind(dl_http, (struct sockaddr *)&a, sizeof a) || listen(dl_http, 4)) goto fail;
    a.sin_port = htons(sl_net_dlna_test_port ? 0 : 1900);
    if (bind(dl_ssdp, (struct sockaddr *)&a, sizeof a)) goto fail;
    struct ip_mreq m;
    m.imr_multiaddr.s_addr = inet_addr("239.255.255.250");
    m.imr_interface.s_addr = htonl(INADDR_ANY);
    if (!sl_net_dlna_test_port) setsockopt(dl_ssdp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);
    if (!dl_count) dl_count = (unsigned)time(NULL) % 1000000u;   /* a name of its own for each song, over a restart too */
    memset(dl_subs, 0, sizeof dl_subs);
    dl_sub_ids += net_ms() & 0xffff;
    dl_want = dl_heard = dl_muted = false;
    pthread_mutex_lock(&dl_lock);
    dl_qhead = dl_qtail = 0;
    memset(&dl_state, 0, sizeof dl_state);
    pthread_mutex_unlock(&dl_lock);
    dl_run = true;
    dl_thread_up = pthread_create(&dl_thread, NULL, dl_server, NULL) == 0;
    if (dl_thread_up) return true;
fail:
    dl_run = false;
    if (dl_http >= 0) close(dl_http);
    if (dl_ssdp >= 0) close(dl_ssdp);
    dl_http = dl_ssdp = -1;
    return false;
}

void sl_net_dlna_stop(void)
{
    if (!dl_thread_up) return;
    dl_run = false;
    pthread_join(dl_thread, NULL);
    dl_thread_up = false;
    close(dl_http);
    close(dl_ssdp);
    dl_http = dl_ssdp = -1;
    dl_let_go();
}

/* internet radio */
/* wget writes the stream to a pipe; this thread decodes it into a ring the mixer
 * drains. A full ring blocks the thread, so TCP slows the station: nothing drops. */
#include "mad/global.h"
#include "mad/stream.h"
#include "mad/frame.h"
#include "mad/synth.h"
#include "faad/common.h"                 /* AAC-LC, the in-tree libfaad copy */
#include "faad/structs.h"
#include "faad/decoder.h"
#include "flac/decoder.h"
#define RD_RING (1 << 16)                 /* frames, about 1.5 s */
#define RD_IN   16384
static int16_t rd_ring[RD_RING * 2];
static volatile uint32_t rd_head, rd_tail;
static volatile int rd_state = SL_RADIO_OFF;
static volatile unsigned rd_rate, rd_kib, rd_frames, rd_junk;
static size_t bytes_in;                  /* what came, for the log */
static volatile bool rd_run;
static pthread_t rd_thread;
static bool rd_up;
#ifndef NET_DEMO
static pid_t rd_pid;                     /* the stream's wget, reaped at stop */
#endif
static volatile int rd_fd = -1;
static char rd_url[512];                 /* plain HTTP: connected on the radio's own thread */
static struct mad_stream rd_stream;
static struct mad_frame rd_frame;
static struct mad_synth rd_synth;
static mad_fixed_t rd_sb[2][36][32], rd_sb_prev[2][36][32], rd_overlap[2][32][18];
static unsigned char rd_main[MAD_BUFFER_MDLEN];
static unsigned char rd_in[RD_IN + MAD_BUFFER_GUARD];
static int16_t rd_pcm[1152 * 2];
#define RD_ERR "/tmp/sloppy-radio.txt"

/* the stream's bytes: wget on the player; on the test build, a file */
static int rd_open(const char *url)
{
#ifdef NET_DEMO
    return url[0] == '/' ? open(url, O_RDONLY) : -1;
#else
    int fd[2];
    char path[128];
    /* -S: the server's answer goes with any error to RD_ERR, for the log */
    const char *argv[] = { "wget", "-q", "-S", "-T", "20", "-U", "GabagoolOS", "-O", "-", url, NULL };
    if (!net_path(argv[0], path, sizeof path) || pipe2(fd, O_CLOEXEC)) return -1;
    rd_pid = vfork();
    if (rd_pid < 0) { close(fd[0]); close(fd[1]); rd_pid = 0; return -1; }
    if (rd_pid == 0)
    {
        setsid();
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(fd[1], 1);
        int err = open(RD_ERR, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        dup2(err >= 0 ? err : null, 2);
        for (int i = 3; i < 256; i++) close(i);
        execv(path, (char *const *)argv);
        _exit(127);
    }
    close(fd[1]);
    return fd[0];
#endif
}
#ifndef NET_DEMO
#include <dlfcn.h>
/* HTTPS through the system's libssl.so.1.1 with our CA bundle (.rockbox/certs/ca.pem).
 * A secret goes only to a server with a bundle certificate for its name, or on the
 * home network the one it showed first (tls-pins); radio streams take any certificate. */
static struct {
    bool tried, ok;
    void *(*method)(void);
    void *(*ctx_new)(const void *);
    void *(*ssl_new)(void *);
    int (*set_fd)(void *, int);
    long (*ctrl)(void *, int, long, void *);
    int (*connect)(void *);
    int (*read)(void *, void *, int);
    int (*write)(void *, const void *, int);
    void (*ssl_free)(void *);
    int (*get_error)(const void *, int);   /* optional: a read that timed out, not failed */
    void *ctx;
    /* checking who the server is (all needed for any check at all) */
    int (*set1_host)(void *, const char *);
    long (*verify_result)(const void *);
    void *(*peer_cert)(const void *);
    int (*i2d)(void *, unsigned char **);
    void (*x509_free)(void *);
    unsigned char *(*sha256)(const unsigned char *, size_t, unsigned char *);
    const void *(*not_before)(const void *);
    const void *(*not_after)(const void *);   /* both optional: validity dates of a certificate */
    int (*cmp_now)(const void *);
    void *(*ssl_get0_param)(void *);
    int (*param_clear_flags)(void *, unsigned long);
    bool checks, ca, ca_rootfs;          /* the functions are there; the bundle is loaded */
} tls;
static pthread_mutex_t tls_lock = PTHREAD_MUTEX_INITIALIZER;   /* the radio and the Audiobookshelf worker both load it */
static bool tls_load_locked(void);
static bool tls_load(void)
{
    pthread_mutex_lock(&tls_lock);
    bool ok = tls_load_locked();
    pthread_mutex_unlock(&tls_lock);
    return ok;
}
static bool tls_load_locked(void)
{
    if (tls.tried) return tls.ok;
    tls.tried = true;
    signal(SIGPIPE, SIG_IGN);            /* OpenSSL writes without MSG_NOSIGNAL; a dropped station is an error, not a crash */
    void *c = dlopen("libcrypto.so.1.1", RTLD_NOW | RTLD_GLOBAL);
    void *s = c ? dlopen("libssl.so.1.1", RTLD_NOW) : NULL;
    if (!s)
    {
        c = dlopen("libcrypto.so.3", RTLD_NOW | RTLD_GLOBAL);
        s = c ? dlopen("libssl.so.3", RTLD_NOW) : NULL;
    }
    if (!s) { sl_log("radio: no libssl.so.1.1 or libssl.so.3 (%s): HTTPS goes through wget", dlerror()); return false; }
    *(void **)&tls.method = dlsym(s, "TLS_client_method");
    *(void **)&tls.ctx_new = dlsym(s, "SSL_CTX_new");
    *(void **)&tls.ssl_new = dlsym(s, "SSL_new");
    *(void **)&tls.set_fd = dlsym(s, "SSL_set_fd");
    *(void **)&tls.ctrl = dlsym(s, "SSL_ctrl");
    *(void **)&tls.connect = dlsym(s, "SSL_connect");
    *(void **)&tls.read = dlsym(s, "SSL_read");
    *(void **)&tls.write = dlsym(s, "SSL_write");
    *(void **)&tls.ssl_free = dlsym(s, "SSL_free");
    *(void **)&tls.get_error = dlsym(s, "SSL_get_error");
    tls.ok = tls.method && tls.ctx_new && tls.ssl_new && tls.set_fd && tls.ctrl && tls.connect && tls.read &&
             tls.write && tls.ssl_free && (tls.ctx = tls.ctx_new(tls.method()));
    *(void **)&tls.set1_host = dlsym(s, "SSL_set1_host");
    *(void **)&tls.verify_result = dlsym(s, "SSL_get_verify_result");
    *(void **)&tls.peer_cert = dlsym(s, "SSL_get_peer_certificate");
    if (!tls.peer_cert) *(void **)&tls.peer_cert = dlsym(s, "SSL_get1_peer_certificate");
    *(void **)&tls.i2d = dlsym(c, "i2d_X509");
    *(void **)&tls.x509_free = dlsym(c, "X509_free");
    *(void **)&tls.sha256 = dlsym(c, "SHA256");
    *(void **)&tls.not_before = dlsym(c, "X509_get0_notBefore");
    *(void **)&tls.not_after = dlsym(c, "X509_get0_notAfter");
    *(void **)&tls.cmp_now = dlsym(c, "X509_cmp_current_time");
    *(void **)&tls.ssl_get0_param = dlsym(s, "SSL_get0_param");
    *(void **)&tls.param_clear_flags = dlsym(c, "X509_VERIFY_PARAM_clear_flags");
    int (*load_ca)(void *, const char *, const char *) = (int (*)(void *, const char *, const char *))dlsym(s, "SSL_CTX_load_verify_locations");
    void *(*get0_param)(void *) = (void *(*)(void *))dlsym(s, "SSL_CTX_get0_param");
    int (*set_flags)(void *, unsigned long) = (int (*)(void *, unsigned long))dlsym(c, "X509_VERIFY_PARAM_set_flags");
    tls.checks = tls.ok && tls.set1_host && tls.verify_result && tls.peer_cert && tls.i2d && tls.x509_free && tls.sha256;
    if (tls.checks && load_ca)
    {
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
        /* On FiiO M6 hardware, prefer the immutable internal rootfs CA bundle
         * over the removable SD card so a tampered card cannot inject a rogue CA. */
        if (access("/etc/ssl/certs/ca-certificates.crt", R_OK) == 0 &&
            load_ca(tls.ctx, "/etc/ssl/certs/ca-certificates.crt", NULL) == 1)
        {
            tls.ca = true;
            tls.ca_rootfs = true;
        }
        else
        {
            char ca[256];
            snprintf(ca, sizeof ca, "%s" SL_RB_DIR "/certs/ca.pem", net_root());
            tls.ca = load_ca(tls.ctx, ca, NULL) == 1;
        }
#else
        char ca[256];
        snprintf(ca, sizeof ca, "%s" SL_RB_DIR "/certs/ca.pem", net_root());
        tls.ca = load_ca(tls.ctx, ca, NULL) == 1;
        if (!tls.ca && access("/etc/ssl/certs/ca-certificates.crt", R_OK) == 0 &&
            load_ca(tls.ctx, "/etc/ssl/certs/ca-certificates.crt", NULL) == 1)
        {
            tls.ca = true;
            tls.ca_rootfs = true;
        }
#endif
        /* Tolerate unset clocks at early boot; per-connection SSL clears
         * X509_V_FLAG_NO_CHECK_TIME (0x200000) once the clock is valid. */
        if (tls.ca && get0_param && set_flags) set_flags(get0_param(tls.ctx), 0x200000);
    }
    sl_log("tls: %s; servers %s", tls.ok ? "HTTPS through the system's OpenSSL" : "OpenSSL incomplete: HTTPS disabled",
           !tls.checks ? "cannot be checked" : tls.ca_rootfs ? "checked against rootfs CA bundle" :
           tls.ca ? "checked against the card's bundle" : "on the home network only (no CA bundle)");
    return tls.ok;
}
/* A name or address on the home network: there a server may well use a
 * certificate it made itself, so it is held to the first one it showed. */
static bool tls_home(const char *host)
{
    unsigned a, b, c2, d;
    char more;                           /* "10.0.0.1.example.com" is a name on the internet */
    if (sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c2, &d, &more) == 4)
        return a == 10 || a == 127 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) ||
               (a == 169 && b == 254) || (a == 100 && b >= 64 && b < 128);
    if (strchr(host, ':'))               /* IPv6, its brackets off */
        return !strncasecmp(host, "fd", 2) || !strncasecmp(host, "fc", 2) || !strncasecmp(host, "fe80:", 5) || !strcmp(host, "::1");
    size_t n = strlen(host);
    static const char *const ends[] = { ".local", ".lan", ".home", ".internal", ".home.arpa" };
    for (unsigned i = 0; i < sizeof ends / sizeof *ends; i++)
    {
        size_t e = strlen(ends[i]);
        if (n > e && !strcasecmp(host + n - e, ends[i])) return true;
    }
    return !strchr(host, '.');           /* a bare name: the router's own naming */
}
/* True when the system clock is trustworthy for X.509 validity checks
 * (set by NTP, or on FiiO M6 hardware whose RTC is past 2025-01-01 UTC). */
static bool tls_clock_sane(void)
{
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
    return net_clock_heard || (long long)time(NULL) >= 1735689600LL;
#else
    return net_clock_heard;
#endif
}
/* Enable full-chain notBefore/notAfter validation on ssl whenever clock is sane. */
static void tls_apply_time_check(void *ssl)
{
    if (tls_clock_sane() && tls.ssl_get0_param && tls.param_clear_flags)
    {
        void *param = tls.ssl_get0_param(ssl);
        if (param) tls.param_clear_flags(param, 0x200000);
    }
}
/* Leaf certificate validity check fallback (expired or not yet valid). */
static bool tls_over(void *ssl)
{
    void *x = tls_clock_sane() && tls.cmp_now ? tls.peer_cert(ssl) : NULL;
    bool bad = false;
    if (x)
    {
        if (tls.not_after && tls.cmp_now(tls.not_after(x)) < 0) bad = true;
        if (tls.not_before && tls.cmp_now(tls.not_before(x)) > 0) bad = true;
        tls.x509_free(x);
    }
    return bad;
}
/* After the handshake: may a secret go to this server? (under no lock:
 * the pins file is read and appended whole each time, rarely) */
static pthread_mutex_t tls_pin_lock = PTHREAD_MUTEX_INITIALIZER;
static bool tls_peer_ok(void *ssl, const char *host)
{
    if (!tls.checks) return false;
    if (tls.ca && tls.verify_result(ssl) == 0 && !tls_over(ssl)) return true;   /* X509_V_OK: a known authority vouches for this name */
    if (!tls_home(host)) return false;
    void *x = tls.peer_cert(ssl);
    if (!x) return false;
    unsigned char der[8192], *q = der, md[32];
    int dn = tls.i2d(x, NULL);
    bool fit = dn > 0 && dn <= (int)sizeof der && tls.i2d(x, &q) == dn;
    tls.x509_free(x);
    if (!fit) return false;
    tls.sha256(der, (size_t)dn, md);
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", md[i]);
    char path[256], line[320];
    snprintf(path, sizeof path, "%s" SL_RB_DIR "/gabagool/tls-pins", net_root());
    pthread_mutex_lock(&tls_pin_lock);
    bool known = false, same = false;
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f))
    {
        char h[256], p[80];
        if (sscanf(line, "%255s %79s", h, p) == 2 && !strcasecmp(h, host)) { known = true; same = !strcmp(p, hex); break; }
    }
    if (f) fclose(f);
    if (!known)
    {
        char dir[256];
        snprintf(dir, sizeof dir, "%s" SL_RB_DIR "/gabagool", net_root());
        mkdir(dir, 0750);
        int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0)
        {
            (void)fchmod(fd, 0600);
            if ((f = fdopen(fd, "a"))) { fprintf(f, "%s %s\n", host, hex); fclose(f); same = true; }
            else close(fd);
        }
    }
    pthread_mutex_unlock(&tls_pin_lock);
    if (!same) sl_log("tls: %s showed a different certificate than before: refused", host);
    return same;
}
/* A server the owner took off: signed in again, it may show a new certificate. */
void sl_net_tls_forget(const char *url)
{
    char host[200], path[256], tmp[264], line[320], h[256];
    size_t n;
    const char *s = url_host(url, &n);
    if (!n || n >= sizeof host) return;
    memcpy(host, s, n);
    host[n] = '\0';
    snprintf(path, sizeof path, "%s" SL_RB_DIR "/gabagool/tls-pins", net_root());
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    pthread_mutex_lock(&tls_pin_lock);
    FILE *f = fopen(path, "r"), *o = NULL;
    bool found = false;
    while (f && !found && fgets(line, sizeof line, f)) found = sscanf(line, "%255s", h) == 1 && !strcasecmp(h, host);
    int ofd = found ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (ofd >= 0) { (void)fchmod(ofd, 0600); o = fdopen(ofd, "w"); if (!o) { close(ofd); unlink(tmp); } }
    if (o)
    {
        rewind(f);
        while (fgets(line, sizeof line, f)) if (sscanf(line, "%255s", h) != 1 || strcasecmp(h, host)) fputs(line, o);
        bool ok = !ferror(f) && !fflush(o) && !fsync(fileno(o));
        if (fclose(o) || !ok || rename(tmp, path)) unlink(tmp);
    }
    if (f) fclose(f);
    pthread_mutex_unlock(&tls_pin_lock);
}
static bool nr_public(const struct sockaddr *a);
static bool nr_valid_host_port(const char *host, const char *port);
static void *rd_ssl;                     /* the stream's TLS, when it has one */
static volatile int rd_sock = -1;        /* the socket being opened, so a stop can cut it short */
static void rd_close(int s) { rd_sock = -1; close(s); }
static unsigned rd_metaint, rd_meta_left; /* ICY: audio bytes between song titles */
static ssize_t rd_recv(int fd, void *buf, size_t n)
{
    if (rd_ssl) { int r = tls.read(rd_ssl, buf, (int)n); return r > 0 ? r : -1; }
    return recv(fd, buf, n, 0);
}

/* Plain HTTP/HTTPS radio stream reader: hardened against CRLF injection, SSRF
 * into loopback/LAN/Tailnet (enforces nr_public on every resolved IP), and
 * unverified TLS (verifies hostname + CA bundle; never falls back to wget). */
static int rd_http(const char *url, char *https, size_t https_cap, char *why, size_t why_cap, bool raw)
{
    (void)https; (void)https_cap;
    char at[512];
    if (snprintf(at, sizeof at, "%s", url) >= (int)sizeof at) { snprintf(why, why_cap, "address too long"); return -1; }
    for (int hop = 0; hop < 5; hop++)
    {
        /* Reject control characters, CR/LF, and whitespace to prevent HTTP request injection. */
        for (const char *p = at; *p; p++)
            if ((unsigned char)*p <= 32 || *p == 127) { snprintf(why, why_cap, "bad address"); return -1; }
        bool secure = !strncasecmp(at, "https://", 8);
        if (!secure && strncasecmp(at, "http://", 7)) { snprintf(why, why_cap, "not a web address"); return -1; }
        if (secure && !tls_load()) { snprintf(why, why_cap, "TLS unavailable"); return -1; }
        char host[200], port[8];
        snprintf(port, sizeof port, secure ? "443" : "80");
        const char *h = at + (secure ? 8 : 7), *slash = strchr(h, '/');
        size_t hl = slash ? (size_t)(slash - h) : strlen(h);
        if (!hl || hl >= sizeof host) { snprintf(why, why_cap, "bad address"); return -1; }
        memcpy(host, h, hl);
        host[hl] = '\0';
        char *colon = strrchr(host, ':');
        if (colon && !strchr(colon, ']')) { snprintf(port, sizeof port, "%s", colon + 1); *colon = '\0'; }
        if (host[0] == '[') { memmove(host, host + 1, strlen(host)); char *e = strchr(host, ']'); if (e) *e = '\0'; }
        if (!nr_valid_host_port(host, port)) { snprintf(why, why_cap, "bad host or port"); return -1; }
        const char *path = slash ? slash : "/";
        struct addrinfo hints = { 0 }, *ai = NULL;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        int gai = sl_net_resolve(host, port, &hints, &ai, NULL, NULL);
        if (gai || !ai) { snprintf(why, why_cap, "%s: no such host", host); return -1; }
        int s = -1;
        bool blocked_priv = false;
        for (struct addrinfo *a = ai; a && s < 0 && rd_run; a = a->ai_next)
        {
#if !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
            if (!nr_public(a->ai_addr)) { blocked_priv = true; continue; }
#endif
            s = socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (s < 0) continue;
            fcntl(s, F_SETFL, O_NONBLOCK);
            int r = connect(s, a->ai_addr, a->ai_addrlen);
            struct pollfd pw = { s, POLLOUT, 0 };
            int err = 0, ready = 0;
            socklen_t el = sizeof err;
            for (int t = 0; r < 0 && errno == EINPROGRESS && t < 16 && rd_run && !ready; t++) ready = poll(&pw, 1, 500) == 1;
            if (r < 0 && (!ready || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) || err))
            { rd_close(s); s = -1; continue; }
            fcntl(s, F_SETFL, 0);
            rd_sock = s;
        }
        freeaddrinfo(ai);
        if (s < 0) { snprintf(why, why_cap, blocked_priv ? "private address refused" : "%s:%s did not connect", host, port); return -1; }
        struct timeval tv = { 15, 0 };   /* a station gone quiet ends, not hangs */
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (rd_ssl) { tls.ssl_free(rd_ssl); rd_ssl = NULL; }
        if (secure)
        {
            void *ssl = tls.ssl_new(tls.ctx);
            if (ssl && tls.set_fd(ssl, s) == 1)
            {
                tls.ctrl(ssl, 55, 0, host);   /* SSL_set_tlsext_host_name */
                if (tls.set1_host) tls.set1_host(ssl, host);
                tls_apply_time_check(ssl);
                if (tls.connect(ssl) == 1 && tls_peer_ok(ssl, host)) rd_ssl = ssl;
            }
            if (!rd_ssl)
            {
                if (ssl) tls.ssl_free(ssl);
                rd_close(s);
                snprintf(why, why_cap, "%s: TLS verification failed", host);
                return -1;
            }
        }
        char req[900];
        int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: GabagoolOS/1.0\r\n"
                         "Accept: */*\r\nIcy-MetaData: 1\r\nConnection: close\r\n\r\n", path, host);
        if (n <= 0 || n >= (int)sizeof req ||
            (rd_ssl ? tls.write(rd_ssl, req, n) : (int)send(s, req, (size_t)n, MSG_NOSIGNAL)) != n)
        {
            if (rd_ssl) { tls.ssl_free(rd_ssl); rd_ssl = NULL; }
            rd_close(s);
            snprintf(why, why_cap, "%s: request not sent", host);
            return -1;
        }
        /* the headers, a byte at a time: the body starts right after them */
        char hd[4096];
        size_t got = 0;
        while (rd_run && got + 1 < sizeof hd && rd_recv(s, hd + got, 1) == 1)
        {
            got++;
            if ((got >= 4 && !memcmp(hd + got - 4, "\r\n\r\n", 4)) || (got >= 2 && !memcmp(hd + got - 2, "\n\n", 2)))
                break;
        }
        hd[got] = '\0';
        const char *sp = strchr(hd, ' ');
        int status = sp ? atoi(sp + 1) : 0;   /* HTTP/1.x 200, or ICY 200 */
        /* a playlist where the stream should be (.pls, .m3u): the first address in it */
        bool list = false;
        for (const char *l = hd; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
            if (!strncasecmp(l, "Content-Type:", 13))
            {
                char ct[64];
                snprintf(ct, sizeof ct, "%.*s", (int)strcspn(l + 13, "\r\n"), l + 13);
                list = strcasestr(ct, "mpegurl") || strcasestr(ct, "scpls") || strcasestr(ct, "x-pls");
                break;
            }
        /* or by the address, when the type says nothing (Radio Deejay's .m3u8 came as audio) */
        size_t pl = strcspn(path, "?");
        if (!list && pl >= 5 && (!strncasecmp(path + pl - 5, ".m3u8", 5) || !strncasecmp(path + pl - 4, ".m3u", 4) ||
                                 !strncasecmp(path + pl - 4, ".pls", 4)))
            list = true;
        rd_metaint = 0;
        for (const char *l = hd; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
            if (!strncasecmp(l, "icy-metaint:", 12)) rd_metaint = (unsigned)atoi(l + 12);
        rd_meta_left = rd_metaint;
        if (status == 200 && (!list || raw)) return s;
        if (status == 200)
        {
            char body[4096];
            size_t bn = 0;
            ssize_t r;
            while (bn + 1 < sizeof body && (r = rd_recv(s, body + bn, sizeof body - 1 - bn)) > 0) bn += (size_t)r;
            body[bn] = '\0';
            if (rd_ssl) { tls.ssl_free(rd_ssl); rd_ssl = NULL; }
            rd_close(s);
            if (strstr(body, "#EXT-X-")) { snprintf(https, https_cap, "%s", at); return -3; }   /* HLS: its own reader */
            const char *u = strstr(body, "http://"), *u2 = strstr(body, "https://");
            if (!u || (u2 && u2 < u)) u = u2;
            if (!u) { snprintf(why, why_cap, "%s sent an empty playlist", host); return -1; }
            snprintf(at, sizeof at, "%.*s", (int)strcspn(u, " \t\r\n\""), u);
            continue;
        }
        if (rd_ssl) { tls.ssl_free(rd_ssl); rd_ssl = NULL; }
        rd_close(s);
        const char *loc = NULL;
        for (const char *l = hd; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
            if (!strncasecmp(l, "Location:", 9)) { loc = l + 9; break; }
        if (status >= 300 && status < 400 && loc)
        {
            while (*loc == ' ') loc++;
            size_t ll = strcspn(loc, "\r\n");
            char next[512];
            const char *dflt = secure ? "443" : "80";
            if (*loc == '/') snprintf(next, sizeof next, "%s://%s%s%s%.*s", secure ? "https" : "http", host,
                                      strcmp(port, dflt) ? ":" : "", strcmp(port, dflt) ? port : "", (int)ll, loc);
            else snprintf(next, sizeof next, "%.*s", (int)ll, loc);
            snprintf(at, sizeof at, "%s", next);
            continue;
        }
        snprintf(why, why_cap, "%s answered %d", host, status);
        return -1;
    }
    snprintf(why, why_cap, "too many redirects");
    return -1;
}
#endif
static char rd_why[200];                 /* our own client's failure, for sl_net_radio_why */
#ifdef NET_DEMO
char sl_net_tls_forgot[200];              /* for the tests */
void sl_net_tls_forget(const char *url) { snprintf(sl_net_tls_forgot, sizeof sl_net_tls_forgot, "%s", url); }
static volatile bool rd_hls;
static ssize_t rd_read_audio(int fd, unsigned char *buf, size_t n) { return read(fd, buf, n); }
#endif
/* the song on air, from the station's in-band titles */
static pthread_mutex_t rd_title_lock = PTHREAD_MUTEX_INITIALIZER;
static char rd_title[128];
void sl_net_radio_title(char *out, size_t cap)
{
    pthread_mutex_lock(&rd_title_lock);
    snprintf(out, cap, "%s", rd_title);
    pthread_mutex_unlock(&rd_title_lock);
}
#ifndef NET_DEMO
/* "StreamTitle='Artist - Song';": the song, without its quotes */
static void rd_meta(const char *m)
{
    const char *t = strstr(m, "StreamTitle='");
    if (!t) return;
    t += 13;
    const char *e = strstr(t, "';");
    size_t n = e ? (size_t)(e - t) : strlen(t);
    pthread_mutex_lock(&rd_title_lock);
    snprintf(rd_title, sizeof rd_title, "%.*s", (int)n, t);
    pthread_mutex_unlock(&rd_title_lock);
}
/* The stream's audio bytes, its titles taken out on the way past */
static volatile bool rd_hls;              /* the stream comes from the HLS reader's socket */
static ssize_t rd_read_audio(int fd, unsigned char *buf, size_t n)
{
    if (rd_hls) return read(fd, buf, n);
    if (!rd_metaint) return rd_ssl ? rd_recv(fd, buf, n) : read(fd, buf, n);
    if (!rd_meta_left)
    {
        unsigned char len;
        if (rd_recv(fd, &len, 1) != 1) return -1;
        char m[16 * 255 + 1];
        size_t want = (size_t)len * 16, got = 0;
        while (got < want) { ssize_t r = rd_recv(fd, m + got, want - got); if (r <= 0) return -1; got += (size_t)r; }
        m[got] = '\0';
        if (got) rd_meta(m);
        rd_meta_left = rd_metaint;
    }
    ssize_t r = rd_recv(fd, buf, n < rd_meta_left ? n : rd_meta_left);
    if (r > 0) rd_meta_left -= (unsigned)r;
    return r;
}
#endif
static inline int16_t rd_sample(mad_fixed_t v)
{
    v += 1L << (MAD_F_FRACBITS - 16);     /* round */
    if (v >= MAD_F_ONE) v = MAD_F_ONE - 1;
    else if (v < -MAD_F_ONE) v = -MAD_F_ONE;
    return (int16_t)(v >> (MAD_F_FRACBITS + 1 - 16));
}
static void rd_push(unsigned n)
{
    for (unsigned k = 0; k < n && rd_run; )
    {
        uint32_t room = RD_RING - (rd_head - rd_tail);
        if (!room) { net_sleep_ms(10); continue; }
        uint32_t take = n - k < room ? n - k : room;
        for (uint32_t i = 0; i < take; i++)
        {
            uint32_t at = (rd_head + i) & (RD_RING - 1);
            rd_ring[at * 2] = rd_pcm[(k + i) * 2];
            rd_ring[at * 2 + 1] = rd_pcm[(k + i) * 2 + 1];
        }
        __sync_synchronize();
        rd_head += take;
        k += take;
    }
}
/* An AAC stream (ADTS frames), through libfaad: the first bytes are
 * already in rd_in. The decoder's samples carry 28 fraction bits, as
 * libmad's do; HE-AAC plays its core only, at its lower rate. */
static void rd_aac(size_t have)
{
    NeAACDecHandle h = NeAACDecOpen();
    if (!h) { snprintf(rd_why, sizeof rd_why, "no memory for the AAC decoder"); rd_state = SL_RADIO_FAILED; return; }
    NeAACDecConfigurationPtr conf = NeAACDecGetCurrentConfiguration(h);
    conf->outputFormat = FAAD_FMT_24BIT; /* not used: the samples are read as they are */
    NeAACDecSetConfiguration(h, conf);
    unsigned frames = 0, bad = 0;
    bool inited = false;
    while (rd_run)
    {
        /* a frame's worth in hand before each decode (ADTS frames are under 2 KB) */
        while (have < 2048 - 12 && rd_run)
        {
            ssize_t r = rd_read_audio(rd_fd, rd_in + have, RD_IN - have);
            if (r <= 0) { rd_state = frames ? SL_RADIO_ENDED : SL_RADIO_FAILED; goto out; }
            have += (size_t)r;
            rd_kib = (unsigned)((bytes_in += (size_t)r) >> 10);
        }
        if (!inited)
        {
            uint32_t sr = 0;
            uint8_t ch = 0;
            int32_t skip = NeAACDecInit(h, rd_in, (uint32_t)(have < 2048 - 12 ? have : 2048 - 12), &sr, &ch);
            if (skip < 0) { snprintf(rd_why, sizeof rd_why, "AAC the decoder could not start on"); rd_state = SL_RADIO_FAILED; goto out; }
            memmove(rd_in, rd_in + skip, have - (size_t)skip);
            have -= (size_t)skip;
            inited = true;
            continue;
        }
        NeAACDecFrameInfo fi;
        memset(&fi, 0, sizeof fi);
        void *got = NeAACDecDecode(h, &fi, rd_in, (uint32_t)(have < 2048 - 12 ? have : 2048 - 12));
        (void)got;
        size_t used = fi.bytesconsumed;
        if (fi.error || !used)
        {
            rd_junk++;
            if (++bad > 512) { snprintf(rd_why, sizeof rd_why, "AAC %s", NeAACDecGetErrorMessage(fi.error)); rd_state = SL_RADIO_FAILED; goto out; }
            used = 1;                     /* past a bad byte, to the next sync */
        }
        else if (fi.samples && fi.channels)
        {
            bad = 0;
            unsigned n = fi.samples / fi.channels;
            if (n > 1152) n = 1152;
            rd_rate = fi.samplerate;
            const real_t *l = h->time_out[0], *rr = fi.channels > 1 ? h->time_out[1] : h->time_out[0];
            for (unsigned i = 0; i < n; i++)
            {
                int32_t a = l[i] >> 13, b = rr[i] >> 13;
                rd_pcm[i * 2] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
                rd_pcm[i * 2 + 1] = (int16_t)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
            }
            rd_push(n);
            rd_frames = ++frames;
            if (frames == 8) rd_state = SL_RADIO_PLAYING;
        }
        if (used > have) used = have;
        memmove(rd_in, rd_in + used, have - used);
        have -= used;
    }
out:
    (void)h;                              /* the library's one static decoder: nothing to free */
}
/* HLS: a thread of its own refetches the playlist and writes each new segment's
 * audio (AAC or MP3, from MPEG-TS or packed audio) into a socket the radio thread
 * reads. Variant nearest 160 kb/s AAC; encrypted and fMP4 streams are refused by name. */
#define RD_HLS_CAP (512 * 1024)           /* a segment, at most: 10 s at 320 kb/s and room over */
#define RD_HLS_SEGS 64
static pthread_t rd_hls_thread;
static bool rd_hls_up;
static volatile int rd_hls_tx = -1;
static char rd_hls_url[512];
struct rd_seg { unsigned seq; char uri[400]; };
struct rd_list { unsigned target, first; int n; bool end, master, encrypted, fmp4; struct rd_seg seg[RD_HLS_SEGS]; char best[400]; };

/* uri as an address of its own, from the playlist's */
static void rd_resolve(char *out, size_t cap, const char *base, const char *uri)
{
    if (strstr(uri, "://") || !base[0]) { snprintf(out, cap, "%s", uri); return; }
    if (uri[0] == '/')
    {
        const char *h = strstr(base, "://");
        const char *root = h ? strchr(h + 3, '/') : NULL;
        if (h && root) snprintf(out, cap, "%.*s%s", (int)(root - base), base, uri);
        else snprintf(out, cap, "%s", uri);
        return;
    }
    size_t q = strcspn(base, "?");
    const char *slash = NULL;
    for (const char *c = base; c < base + q; c++) if (*c == '/') slash = c;
    snprintf(out, cap, "%.*s%s", slash ? (int)(slash - base + 1) : 0, base, uri);
}
static void rd_list_parse(char *text, struct rd_list *l)
{
    memset(l, 0, sizeof *l);
    l->target = 6;
    unsigned k = 0;
    long best = -1, best_bw = 0;
    bool next_variant = false, next_seg = false;
    long bw = 0;
    bool aac_ok = true;
    for (char *line = text, *nl; line && *line; line = nl)
    {
        nl = strchr(line, '\n');
        if (nl) *nl++ = '\0';
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = '\0';
        if (!len) continue;
        if (!strncmp(line, "#EXT-X-TARGETDURATION:", 22)) l->target = (unsigned)atoi(line + 22);
        else if (!strncmp(line, "#EXT-X-MEDIA-SEQUENCE:", 22)) l->first = (unsigned)strtoul(line + 22, NULL, 10);
        else if (!strncmp(line, "#EXT-X-ENDLIST", 14)) l->end = true;
        else if (!strncmp(line, "#EXT-X-KEY:", 11) && !strstr(line, "METHOD=NONE")) l->encrypted = true;
        else if (!strncmp(line, "#EXT-X-MAP:", 11)) l->fmp4 = true;
        else if (!strncmp(line, "#EXT-X-STREAM-INF:", 18))
        {
            const char *b = strstr(line, "BANDWIDTH=");
            bw = b ? atol(b + 10) : 0;
            const char *c = strstr(line, "CODECS=");
            aac_ok = !c || strcasestr(c, "mp4a") || strcasestr(c, "mp3");
            next_variant = true;
            l->master = true;
        }
        else if (!strncmp(line, "#EXTINF:", 8)) next_seg = true;
        else if (line[0] == '#') continue;
        else if (next_variant)
        {
            next_variant = false;
            long d = bw > 160000 ? bw - 160000 : 160000 - bw;
            if (aac_ok && (best < 0 || d < best)) { best = d; best_bw = bw; snprintf(l->best, sizeof l->best, "%s", line); }
        }
        else if (next_seg || !l->master)
        {
            next_seg = false;
            if (l->n < RD_HLS_SEGS) { l->seg[l->n].seq = l->first + k; snprintf(l->seg[l->n].uri, sizeof l->seg[l->n].uri, "%s", line); l->n++; }
            else { memmove(l->seg, l->seg + 1, sizeof l->seg[0] * (RD_HLS_SEGS - 1)); l->seg[RD_HLS_SEGS - 1].seq = l->first + k;
                   snprintf(l->seg[RD_HLS_SEGS - 1].uri, sizeof l->seg[0].uri, "%s", line); }
            k++;
        }
    }
    (void)best_bw;
}
/* the whole of an address into buf: its length, -1 when it did not come */
static ssize_t rd_get_all(const char *url, unsigned char *buf, size_t cap)
{
#ifdef NET_DEMO
    int fd = open(url, O_RDONLY);
    bool tls_on = false, wget = false;
#else
    char https[512], why[200];
    bool wget = false;
    int fd = rd_http(url, https, sizeof https, why, sizeof why, true);
    if (fd == -2) { fd = rd_open(https); wget = true; }
    bool tls_on = !wget && rd_ssl;
#endif
    if (fd < 0) return -1;
    size_t n = 0;
    ssize_t r = 0;
    while (n < cap && rd_run)
    {
#ifndef NET_DEMO
        r = tls_on ? rd_recv(fd, buf + n, cap - n) : read(fd, buf + n, cap - n);
#else
        (void)tls_on;
        r = read(fd, buf + n, cap - n);
#endif
        if (r <= 0) break;
        n += (size_t)r;
    }
#ifndef NET_DEMO
    if (rd_ssl) { tls.ssl_free(rd_ssl); rd_ssl = NULL; }
    if (wget) { close(fd); net_reap(&rd_pid); }
    else rd_close(fd);
#else
    (void)wget;
    close(fd);
#endif
    return rd_run ? (ssize_t)n : -1;
}
/* MPEG-TS: the audio stream's bytes, its packets' payloads joined */
struct rd_ts { int pmt, audio; };
static size_t rd_ts_audio(struct rd_ts *t, const unsigned char *in, size_t n, unsigned char *out)
{
    size_t o = 0;
    for (size_t i = 0; i + 188 <= n; )
    {
        const unsigned char *p = in + i;
        if (p[0] != 0x47) { i++; continue; }   /* back in step */
        i += 188;
        int pid = ((p[1] & 0x1f) << 8) | p[2], afc = (p[3] >> 4) & 3, off = 4;
        bool start = p[1] & 0x40;
        if (afc & 2) off += 1 + p[4];
        if (!(afc & 1) || off >= 188) continue;
        const unsigned char *pl = p + off;
        int len = 188 - off;
        if (pid == 0 && start && len > 1 + pl[0] + 12)
        {
            const unsigned char *tb = pl + 1 + pl[0];
            int sl = ((tb[1] & 0x0f) << 8) | tb[2];
            for (int k = 8; k + 4 <= 3 + sl - 4 && 1 + pl[0] + k + 4 <= len; k += 4)
                if ((tb[k] << 8 | tb[k + 1]) != 0) { t->pmt = ((tb[k + 2] & 0x1f) << 8) | tb[k + 3]; break; }
        }
        else if (pid == t->pmt && start && len > 1 + pl[0] + 12)
        {
            const unsigned char *tb = pl + 1 + pl[0];
            int sl = ((tb[1] & 0x0f) << 8) | tb[2], pi = ((tb[10] & 0x0f) << 8) | tb[11];
            const unsigned char *es = tb + 12 + pi, *end = tb + 3 + sl - 4;
            if (end > p + 188) end = p + 188;
            while (es + 5 <= end && t->audio < 0)
            {
                int type = es[0], epid = ((es[1] & 0x1f) << 8) | es[2], el = ((es[3] & 0x0f) << 8) | es[4];
                if (type == 0x0f || type == 0x03 || type == 0x04) t->audio = epid;   /* AAC (ADTS), MPEG audio */
                es += 5 + el;
            }
        }
        else if (pid == t->audio)
        {
            if (start)
            {
                if (len < 9 || pl[0] || pl[1] || pl[2] != 1) continue;
                int h = 9 + pl[8];
                if (h >= len) continue;
                pl += h;
                len -= h;
            }
            memmove(out + o, pl, (size_t)len);   /* out may be in itself: never ahead of what it reads */
            o += (size_t)len;
        }
    }
    return o;
}
/* all of len into the radio thread's socket; false when it is gone */
static bool rd_hls_send(const unsigned char *b, size_t len)
{
    while (len && rd_run)
    {
        ssize_t w = send(rd_hls_tx, b, len, MSG_NOSIGNAL);
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
        if (w <= 0) return false;
        b += w;
        len -= (size_t)w;
    }
    return rd_run;
}
static void rd_hls_fail(const char *why)
{
    snprintf(rd_why, sizeof rd_why, "%s", why);
}
static void *rd_hls_loop(void *unused)
{
    (void)unused;
    unsigned char *buf = malloc(RD_HLS_CAP);
    static struct rd_list list;
    char url[512];
    snprintf(url, sizeof url, "%s", rd_hls_url);
    unsigned next = 0;
    bool started = false;
    int misses = 0;
    while (buf && rd_run)
    {
        ssize_t n = rd_get_all(url, buf, RD_HLS_CAP - 1);
        if (n <= 0)
        {
            if (++misses >= 3) { if (!started) rd_hls_fail("HLS playlist did not come"); break; }
            for (int i = 0; i < 20 && rd_run; i++) net_sleep_ms(100);
            continue;
        }
        misses = 0;
        buf[n] = '\0';
        if (!strstr((char *)buf, "#EXTM3U")) { rd_hls_fail("HLS playlist that is not one"); break; }
        rd_list_parse((char *)buf, &list);
        if (list.master)
        {
            if (!list.best[0]) { rd_hls_fail("HLS stream without AAC or MP3 audio"); break; }
            char variant[512];
            rd_resolve(variant, sizeof variant, url, list.best);
            snprintf(url, sizeof url, "%s", variant);
            continue;
        }
        if (list.encrypted) { rd_hls_fail("encrypted HLS stream, which the radio cannot play"); break; }
        if (list.fmp4) { rd_hls_fail("HLS stream in MP4 segments, which the radio does not play yet"); break; }
        if (!list.n) { rd_hls_fail("HLS playlist with no segments"); break; }
        if (!started)
        {
            /* live: a few segments from the end, as players start; on demand: the start */
            next = list.end || list.n <= 3 ? list.seg[0].seq : list.seg[list.n - 3].seq;
            started = true;
        }
        bool any = false;
        for (int i = 0; i < list.n && rd_run; i++)
        {
            if (list.seg[i].seq < next) continue;
            char seg[512];
            rd_resolve(seg, sizeof seg, url, list.seg[i].uri);
            ssize_t m = rd_get_all(seg, buf, RD_HLS_CAP);
            next = list.seg[i].seq + 1;
            if (m <= 0) continue;            /* one missing: on to the next */
            any = true;
            size_t a;
            if (buf[0] == 0x47)
            {
                struct rd_ts t = { -1, -1 };
                a = rd_ts_audio(&t, buf, (size_t)m, buf);   /* in place */
                if (!rd_hls_send(buf, a)) goto out;
            }
            else
            {
                size_t skip = 0;           /* packed audio: an ID3 tag with the time first */
                if (m > 10 && !memcmp(buf, "ID3", 3))
                    skip = 10 + ((size_t)(buf[6] & 0x7f) << 21 | (size_t)(buf[7] & 0x7f) << 14 | (size_t)(buf[8] & 0x7f) << 7 | (buf[9] & 0x7f));
                if (skip < (size_t)m && !rd_hls_send(buf + skip, (size_t)m - skip)) goto out;
            }
        }
        if (list.end && next > list.seg[list.n - 1].seq) break;   /* all of it */
        /* live: look again in half a segment's time */
        unsigned wait = (any ? list.target / 2 : list.target) * 1000u;
        if (wait < 1000) wait = 1000;
        for (unsigned w = 0; w < wait && rd_run; w += 100) net_sleep_ms(100);
    }
out:
    free(buf);
    shutdown(rd_hls_tx, SHUT_RDWR);       /* the radio thread reads the end */
    return NULL;
}
/* the reader started: the socket the radio thread reads, -1 when it could not */
static int rd_hls_start(const char *url)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return -1;
    snprintf(rd_hls_url, sizeof rd_hls_url, "%s", url);
    rd_hls_tx = sv[1];
    struct timeval tv = { 0, 500000 };
    setsockopt(sv[1], SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);   /* a stop is noticed while the radio is full */
    rd_hls = true;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 128 * 1024);
    rd_hls_up = pthread_create(&rd_hls_thread, &a, rd_hls_loop, NULL) == 0;
    pthread_attr_destroy(&a);
    if (!rd_hls_up) { close(sv[0]); close(sv[1]); rd_hls_tx = -1; rd_hls = false; return -1; }
    return sv[0];
}
static void rd_hls_stop(void)
{
    if (rd_hls_tx >= 0) shutdown(rd_hls_tx, SHUT_RDWR);
    if (rd_hls_up) pthread_join(rd_hls_thread, NULL);
    rd_hls_up = false;
    if (rd_hls_tx >= 0) close(rd_hls_tx);
    rd_hls_tx = -1;
    rd_hls = false;
}

/* FLAC and Ogg: FLAC native or in Ogg (flac/), Vorbis (tremor/, when built in)
 * and Opus (opus/). Samples come as 29-bit integers; 16 are kept. Mono plays on
 * both sides; more than two channels is refused by name. */
#define RD_BIG (96 * 1024)                /* a frame or packet in hand, and room to look past it */
static FLACContext rd_fc;
static int32_t *rd_flac_dec;              /* two channels of MAX_BLOCKSIZE */
static void rd_noyield(void) {}
static void rd_out16(const int32_t *l, const int32_t *r, unsigned n, int shift, unsigned rate)
{
    rd_rate = rate;
    for (unsigned k = 0; k < n && rd_run; )
    {
        unsigned take = n - k < 1152 ? n - k : 1152;
        for (unsigned i = 0; i < take; i++)
        {
            int32_t a = l[k + i] >> shift, b = r[k + i] >> shift;
            rd_pcm[i * 2] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
            rd_pcm[i * 2 + 1] = (int16_t)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
        }
        rd_push(take);
        k += take;
    }
}
/* STREAMINFO's 34 bytes: false for what the decoder cannot take */
static bool rd_flac_info(const unsigned char *b)
{
    memset(&rd_fc, 0, sizeof rd_fc);
    rd_fc.min_blocksize = b[0] << 8 | b[1];
    rd_fc.max_blocksize = b[2] << 8 | b[3];
    rd_fc.min_framesize = b[4] << 16 | b[5] << 8 | b[6];
    rd_fc.max_framesize = b[7] << 16 | b[8] << 8 | b[9];
    rd_fc.samplerate = b[10] << 12 | b[11] << 4 | (b[12] & 0xf0) >> 4;
    rd_fc.channels = ((b[12] & 0x0e) >> 1) + 1;
    rd_fc.bps = ((b[12] & 0x01) << 4 | (b[13] & 0xf0) >> 4) + 1;
    if (rd_fc.channels > 2) { snprintf(rd_why, sizeof rd_why, "FLAC with %d channels, which the radio does not play", rd_fc.channels); return false; }
    if (rd_fc.max_blocksize > MAX_BLOCKSIZE || !rd_fc.samplerate) { snprintf(rd_why, sizeof rd_why, "FLAC the decoder cannot take"); return false; }
    if (!rd_flac_dec) rd_flac_dec = malloc(2 * MAX_BLOCKSIZE * sizeof *rd_flac_dec);
    if (!rd_flac_dec) { snprintf(rd_why, sizeof rd_why, "no memory for the FLAC decoder"); return false; }
    rd_fc.decoded[0] = rd_flac_dec;
    rd_fc.decoded[1] = rd_flac_dec + MAX_BLOCKSIZE;
    return true;
}
/* one frame from b; bytes used, 0 when it is not one */
static int rd_flac_frame(unsigned char *b, int len, unsigned *frames)
{
    if (len < MIN_FRAME_SIZE || flac_decode_frame(&rd_fc, b, len, rd_noyield) < 0) return 0;
    const int32_t *l = rd_fc.decoded[0], *r = rd_fc.channels > 1 ? rd_fc.decoded[1] : rd_fc.decoded[0];
    rd_out16(l, r, (unsigned)rd_fc.blocksize, FLAC_OUTPUT_DEPTH - 16, (unsigned)rd_fc.samplerate);
    rd_frames = ++*frames;
    if (*frames == 4) rd_state = SL_RADIO_PLAYING;
    return rd_fc.framesize > 0 ? rd_fc.framesize : (int)((rd_fc.gb.index + 7) >> 3);
}
/* more of the stream into buf after have bytes; false at its end */
static bool rd_more(unsigned char *buf, size_t *have, size_t cap)
{
    if (*have >= cap) return true;
    ssize_t r = rd_read_audio(rd_fd, buf + *have, cap - *have);
    if (r <= 0) return false;
    *have += (size_t)r;
    rd_kib = (unsigned)((bytes_in += (size_t)r) >> 10);
    return true;
}
/* native FLAC: the first bytes are in rd_in */
static void rd_flac(size_t have0)
{
    unsigned char *buf = malloc(RD_BIG + FLAC_IN_PAD);
    if (!buf) { snprintf(rd_why, sizeof rd_why, "no memory for FLAC"); rd_state = SL_RADIO_FAILED; return; }
    size_t have = have0;
    memcpy(buf, rd_in, have);
    unsigned frames = 0, bad = 0;
    bool info = false;
    /* the metadata: STREAMINFO is the first block */
    size_t at = 4;
    for (bool last = false; !last; )
    {
        /* a header near the end of the buffer: what is left moves to the
         * front first, so the wait below always makes progress and never
         * reads past the buffer */
        if (at + 4 + 34 > RD_BIG) { memmove(buf, buf + at, have - at); have -= at; at = 0; }
        while (have < at + 4) if (!rd_run || !rd_more(buf, &have, RD_BIG)) goto end;
        last = buf[at] & 0x80;
        size_t len = (size_t)buf[at + 1] << 16 | (size_t)buf[at + 2] << 8 | buf[at + 3];
        if ((buf[at] & 0x7f) == 0)
        {
            while (have < at + 4 + 34) if (!rd_run || !rd_more(buf, &have, RD_BIG)) goto end;
            if (!rd_flac_info(buf + at + 4)) goto end;
            info = true;
        }
        at += 4 + len;
        /* a picture or tags bigger than the buffer go by, a piece at a time */
        while (at > have)
        {
            if (!rd_run) goto end;
            at -= have;
            have = 0;
            if (!rd_more(buf, &have, RD_BIG)) goto end;
        }
    }
    if (!info || at > have) { snprintf(rd_why, sizeof rd_why, "FLAC without its stream info"); goto end; }
    memmove(buf, buf + at, have - at);
    have -= at;
    while (rd_run)
    {
        while (have < RD_BIG / 2 && rd_run) if (!rd_more(buf, &have, RD_BIG)) break;
        if (!have) break;
        int used = buf[0] == 0xff && (buf[1] & 0xfe) == 0xf8 ? rd_flac_frame(buf, (int)have, &frames) : 0;
        if (!used)
        {
            /* not a frame here: on to the next sync */
            rd_junk++;
            if (++bad > 4096) { snprintf(rd_why, sizeof rd_why, "FLAC the decoder could not read"); break; }
            size_t k = 1;
            while (k + 1 < have && !(buf[k] == 0xff && (buf[k + 1] & 0xfe) == 0xf8)) k++;
            used = (int)k;
            if (have < 2) { if (!rd_more(buf, &have, RD_BIG)) break; continue; }
        }
        else bad = 0;
        if ((size_t)used > have) used = (int)have;
        memmove(buf, buf + used, have - (size_t)used);
        have -= (size_t)used;
        if (have < 64 && !rd_more(buf, &have, RD_BIG) && have < MIN_FRAME_SIZE) break;
    }
end:
    rd_state = frames ? SL_RADIO_ENDED : SL_RADIO_FAILED;
    free(buf);
}

/* Ogg: pages, their packets, and what the first packet says it is */
#define RD_TREMOR 1                       /* tremor/ is built in */
#include "tremor/ivorbiscodec.h"
#include "opus/opus.h"
/* Opus as the decoder gives it (16-bit, 48 kHz, interleaved) into the ring,
 * the pre-skip of a stream's start left out */
static void rd_opus_out(const int16_t *pcm, int n, int ch, int *skip)
{
    rd_rate = 48000;
    int from = *skip < n ? *skip : n;
    *skip -= from;
    for (int k = from; k < n && rd_run; )
    {
        int take = n - k < 1152 ? n - k : 1152;
        for (int i = 0; i < take; i++)
        {
            rd_pcm[i * 2] = pcm[(k + i) * ch];
            rd_pcm[i * 2 + 1] = pcm[(k + i) * ch + ch - 1];
        }
        rd_push((unsigned)take);
        k += take;
    }
}
static void rd_ogg(size_t have0)
{
    unsigned char *buf = malloc(RD_BIG), *pk = malloc(RD_BIG + FLAC_IN_PAD);
    if (!buf || !pk) { free(buf); free(pk); snprintf(rd_why, sizeof rd_why, "no memory for Ogg"); rd_state = SL_RADIO_FAILED; return; }
    size_t have = have0, pkn = 0;
    memcpy(buf, rd_in, have);
    unsigned frames = 0;
    int kind = 0;                         /* 1 FLAC, 2 Vorbis, 3 Opus */
    OpusDecoder *od = NULL;
    int16_t *opcm = NULL;
    int och = 0, oskip = 0;
    long packets = 0;
    uint32_t serial = 0;
#ifdef RD_TREMOR
    vorbis_info vi;
    vorbis_dsp_state vd;
    vorbis_block vb;
    bool vinit = false, vdsp = false;
    vorbis_info_init(&vi);
#endif
    while (rd_run)
    {
        while (have < 27 && rd_run) if (!rd_more(buf, &have, RD_BIG)) goto end;
        if (memcmp(buf, "OggS", 4))
        {
            /* out of step: the next page */
            size_t k = 1;
            while (k + 4 <= have && memcmp(buf + k, "OggS", 4)) k++;
            rd_junk++;
            memmove(buf, buf + k, have - k);
            have -= k;
            continue;
        }
        unsigned nseg = buf[26];
        while (have < 27 + nseg && rd_run) if (!rd_more(buf, &have, RD_BIG)) goto end;
        size_t body = 0;
        for (unsigned i = 0; i < nseg; i++) body += buf[27 + i];
        size_t page = 27 + nseg + body;
        while (have < page && rd_run) if (!rd_more(buf, &have, RD_BIG)) goto end;
        uint32_t ser = (uint32_t)buf[14] | (uint32_t)buf[15] << 8 | (uint32_t)buf[16] << 16 | (uint32_t)buf[17] << 24;
        bool bos = buf[5] & 2;
        if (bos && kind)
        {
            /* a new stream after this one (a station chaining tracks): begin again */
#ifdef RD_TREMOR
            if (vdsp) { vorbis_block_clear(&vb); vorbis_dsp_clear(&vd); vdsp = false; }
            vorbis_info_clear(&vi); vorbis_info_init(&vi);
            vinit = false;
#endif
            free(od); od = NULL;
            kind = 0; packets = 0; pkn = 0;
        }
        if (!kind && !bos && !packets) { memmove(buf, buf + page, have - page); have -= page; continue; }   /* joined mid-stream: wait for a beginning */
        if (kind && ser != serial) { memmove(buf, buf + page, have - page); have -= page; continue; }   /* another stream in it */
        if (!(buf[5] & 1)) pkn = 0;           /* not a continued packet: a fresh one */
        const unsigned char *d = buf + 27 + nseg;
        for (unsigned i = 0; i < nseg && rd_run; i++)
        {
            unsigned lace = buf[27 + i];
            if (pkn + lace <= RD_BIG) memcpy(pk + pkn, d, lace);
            pkn += lace;
            d += lace;
            if (lace == 255) continue;        /* the packet goes on */
            size_t n = pkn > RD_BIG ? 0 : pkn;
            pkn = 0;
            if (!n) continue;
            if (!packets++)
            {
                serial = ser;
                if (n >= 13 + 38 && pk[0] == 0x7f && !memcmp(pk + 1, "FLAC", 4) && !memcmp(pk + 9, "fLaC", 4))
                {
                    if (!rd_flac_info(pk + 13 + 4)) goto end;
                    kind = 1;
                }
                else if (n >= 7 && pk[0] == 1 && !memcmp(pk + 1, "vorbis", 6))
                {
#ifdef RD_TREMOR
                    ogg_packet op = { pk, (long)n, 1, 0, 0, 0 };
                    if (vorbis_synthesis_headerin(&vi, &op)) { snprintf(rd_why, sizeof rd_why, "Vorbis the decoder could not start on"); goto end; }
                    if (vi.channels > 2) { snprintf(rd_why, sizeof rd_why, "Vorbis with %d channels, which the radio does not play", vi.channels); goto end; }
                    kind = 2;
#else
                    snprintf(rd_why, sizeof rd_why, "Ogg Vorbis stream, which the radio does not play yet");
                    goto end;
#endif
                }
                else if (n >= 19 && !memcmp(pk, "OpusHead", 8))
                {
                    /* OpusHead: version, channels, pre-skip, rate, gain, mapping */
                    och = pk[9];
                    if ((pk[8] & 0xf0) || !och) { snprintf(rd_why, sizeof rd_why, "Ogg Opus the decoder cannot take"); goto end; }
                    if (och > 2 || (pk[18] && (n < 21 || pk[19] != 1)))
                    {
                        snprintf(rd_why, sizeof rd_why, "Ogg Opus with %d channels, which the radio does not play", och);
                        goto end;
                    }
                    oskip = pk[10] | pk[11] << 8;
                    int gain = (int16_t)(pk[16] | pk[17] << 8);
                    if (!opcm) opcm = malloc(5760 * 2 * sizeof *opcm);   /* 120 ms, the longest packet */
                    od = opcm ? malloc((size_t)opus_decoder_get_size(och)) : NULL;
                    if (!od || opus_decoder_init_rockbox(od, 48000, och) != OPUS_OK)
                    {
                        snprintf(rd_why, sizeof rd_why, "no memory for Opus");
                        goto end;
                    }
                    if (gain) opus_decoder_ctl(od, OPUS_SET_GAIN(gain));
                    kind = 3;
                }
                else
                {
                    snprintf(rd_why, sizeof rd_why, "Ogg stream, which the radio does not play yet");
                    goto end;
                }
                continue;
            }
            if (kind == 1)
            {
                if (pk[0] == 0xff && (pk[1] & 0xfe) == 0xf8 && !rd_flac_frame(pk, (int)n, &frames)) rd_junk++;
            }
#ifdef RD_TREMOR
            else if (kind == 2)
            {
                ogg_packet op = { pk, (long)n, 0, 0, -1, packets - 1 };
                if (packets <= 3)
                {
                    if (vorbis_synthesis_headerin(&vi, &op)) { snprintf(rd_why, sizeof rd_why, "Vorbis headers the decoder could not read"); goto end; }
                    if (packets == 3)
                    {
                        if (vorbis_synthesis_init(&vd, &vi) || vorbis_block_init(&vd, &vb)) { snprintf(rd_why, sizeof rd_why, "no memory for Vorbis"); goto end; }
                        vdsp = true;
                        vinit = true;
                    }
                    continue;
                }
                if (!vinit || vorbis_synthesis(&vb, &op) || vorbis_synthesis_blockin(&vd, &vb)) { rd_junk++; continue; }
                ogg_int32_t **pcm;
                int got;
                while ((got = vorbis_synthesis_pcmout(&vd, &pcm)) > 0 && rd_run)
                {
                    rd_out16(pcm[0], pcm[vi.channels > 1 ? 1 : 0], (unsigned)got, 9, (unsigned)vi.rate);
                    vorbis_synthesis_read(&vd, got);
                }
                rd_frames = ++frames;
                if (frames == 8) rd_state = SL_RADIO_PLAYING;
            }
#endif
            else if (kind == 3)
            {
                if (packets == 2) continue;   /* OpusTags */
                int got = opus_decode_rockbox(od, pk, (opus_int32)n, opcm, 5760, 0);
                if (got <= 0) { rd_junk++; continue; }
                rd_opus_out(opcm, got, och, &oskip);
                rd_frames = ++frames;
                if (frames == 25) rd_state = SL_RADIO_PLAYING;   /* half a second of 20 ms packets */
            }
        }
        memmove(buf, buf + page, have - page);
        have -= page;
    }
end:
#ifdef RD_TREMOR
    if (vdsp) { vorbis_block_clear(&vb); vorbis_dsp_clear(&vd); }
    vorbis_info_clear(&vi);
#endif
    free(od);
    free(opcm);
    rd_state = frames ? SL_RADIO_ENDED : SL_RADIO_FAILED;
    free(buf);
    free(pk);
}

static void *rd_loop(void *unused)
{
    (void)unused;
    rd_frame.sbsample = &rd_sb;
    rd_frame.sbsample_prev = &rd_sb_prev;
    rd_frame.overlap = &rd_overlap;
    rd_stream.main_data = &rd_main;
    mad_stream_init(&rd_stream);
    mad_frame_init(&rd_frame);
    mad_synth_init(&rd_synth);
    if (rd_fd < 0 && rd_hls_url[0]) rd_fd = rd_hls_start(rd_hls_url);   /* a playlist from the start */
    if (rd_fd < 0 && rd_hls_url[0]) { rd_state = SL_RADIO_FAILED; return NULL; }
#ifndef NET_DEMO
    if (rd_fd < 0 && rd_url[0])
    {
        char https[512];
        int fd = rd_http(rd_url, https, sizeof https, rd_why, sizeof rd_why, false);
        if (fd == -3) fd = rd_hls_start(https);   /* segments, read by their own thread */
        else if (fd == -2) fd = rd_open(https);   /* moved to HTTPS: wget's */
        if (fd < 0 || !rd_run) { if (fd >= 0) close(fd); rd_state = SL_RADIO_FAILED; return NULL; }
        rd_fd = fd;
    }
#endif
    size_t keep = 0, bytes = 0;
    unsigned frames = 0, junk = 0;
    bytes_in = 0;
    while (rd_run)
    {
        if (rd_stream.next_frame && rd_stream.bufend > rd_stream.next_frame)
        {
            keep = (size_t)(rd_stream.bufend - rd_stream.next_frame);
            memmove(rd_in, rd_stream.next_frame, keep);
        }
        else keep = 0;
        ssize_t r = rd_read_audio(rd_fd, rd_in + keep, RD_IN - keep);
        if (r <= 0) { rd_state = frames ? SL_RADIO_ENDED : SL_RADIO_FAILED; break; }
        if (!bytes && r >= 4)
        {
            /* what came: AAC goes to its own decoder; what is neither is
             * said by name, not "did not answer" */
            const unsigned char *b = rd_in + keep;
            if (b[0] == 0xff && (b[1] & 0xf6) == 0xf0) { bytes_in = (size_t)r; rd_aac(keep + (size_t)r); return NULL; }
            /* a playlist after all (wget fetched it): HLS reads it itself */
            if (!rd_hls && !memcmp(b, "#EXTM3U", r >= 7 ? 7 : 4) && memmem(b, (size_t)r, "#EXT-X-", 7) && (rd_url[0] || rd_hls_url[0]))
            {
                close(rd_fd);
#ifndef NET_DEMO
                net_reap(&rd_pid);
#endif
                rd_fd = rd_hls_start(rd_hls_url[0] ? rd_hls_url : rd_url);
                if (rd_fd < 0) { rd_state = SL_RADIO_FAILED; break; }
                keep = 0;
                continue;
            }
            if (!memcmp(b, "fLaC", 4)) { bytes_in = (size_t)r; rd_flac(keep + (size_t)r); return NULL; }
            if (!memcmp(b, "OggS", 4)) { bytes_in = (size_t)r; rd_ogg(keep + (size_t)r); return NULL; }
            const char *kind = !memcmp(b, "<", 1) || !memcmp(b, "{", 1) ? "a web page" : NULL;
            if (kind) { snprintf(rd_why, sizeof rd_why, "%s stream, which the radio does not play yet", kind); rd_state = SL_RADIO_FAILED; break; }
        }
        bytes += (size_t)r;
        bytes_in = bytes;
        rd_kib = (unsigned)(bytes >> 10);
        mad_stream_buffer(&rd_stream, rd_in, keep + (size_t)r);
        while (rd_run)
        {
            if (mad_frame_decode(&rd_frame, &rd_stream))
            {
                if (rd_stream.error == MAD_ERROR_BUFLEN) break;
                rd_junk++;
                if (MAD_RECOVERABLE(rd_stream.error) && ++junk < 4096) continue;   /* in a row: a tag, a glitch */
                rd_state = SL_RADIO_FAILED;   /* not MP3, or broken past repair */
                rd_run = false;
                break;
            }
            junk = 0;
            rd_frames = frames + 1;
            mad_synth_frame(&rd_synth, &rd_frame);
            const struct mad_pcm *pcm = &rd_synth.pcm;
            rd_rate = pcm->samplerate;
            for (unsigned i = 0; i < pcm->length; i++)
            {
                rd_pcm[i * 2] = rd_sample(pcm->samples[0][i]);
                rd_pcm[i * 2 + 1] = rd_sample(pcm->samples[pcm->channels > 1 ? 1 : 0][i]);
            }
            rd_push(pcm->length);
            if (++frames == 8) rd_state = SL_RADIO_PLAYING;
        }
    }
    return NULL;
}
bool sl_net_radio_start(const char *url)
{
    sl_net_radio_stop();
    rd_url[0] = rd_hls_url[0] = '\0';
    rd_why[0] = '\0';
    pthread_mutex_lock(&rd_title_lock);
    rd_title[0] = '\0';
    pthread_mutex_unlock(&rd_title_lock);
#ifndef NET_DEMO
    rd_why[0] = '\0';
    rd_metaint = rd_meta_left = 0;           /* wget's streams carry no titles: it does not ask */
    if (!strncasecmp(url, "http://", 7) || !strncasecmp(url, "https://", 8))
    { snprintf(rd_url, sizeof rd_url, "%s", url); rd_fd = -1; }
    else
#endif
    {
        size_t ul = strcspn(url, "?");
        if (ul > 5 && !strncasecmp(url + ul - 5, ".m3u8", 5)) { snprintf(rd_hls_url, sizeof rd_hls_url, "%s", url); rd_fd = -1; }
        else
        {
            rd_fd = rd_open(url);
            if (rd_fd < 0) { rd_state = SL_RADIO_FAILED; return false; }
        }
    }
    rd_head = rd_tail = 0;
    rd_rate = rd_kib = rd_frames = rd_junk = 0;
    rd_state = SL_RADIO_CONNECTING;
    rd_run = true;
    if (pthread_create(&rd_thread, NULL, rd_loop, NULL))
    {
        rd_run = false;
        if (rd_fd >= 0) close(rd_fd);
        rd_fd = -1;
        rd_state = SL_RADIO_FAILED;
        return false;
    }
    rd_up = true;
    return true;
}
void sl_net_radio_stop(void)
{
    if (!rd_up) { rd_state = SL_RADIO_OFF; return; }
    rd_run = false;
    if (rd_hls && rd_fd >= 0) shutdown(rd_fd, SHUT_RDWR);   /* HLS: the radio thread's read returns */
    if (rd_hls_tx >= 0) shutdown(rd_hls_tx, SHUT_RDWR);
#ifndef NET_DEMO
    net_reap(&rd_pid);                    /* its pipe closes: a blocked read returns */
    if (rd_fd >= 0) shutdown(rd_fd, SHUT_RDWR);   /* our own socket: the same */
    if (rd_sock >= 0) shutdown(rd_sock, SHUT_RDWR);   /* or the one still being opened */
#endif
    pthread_join(rd_thread, NULL);
    rd_hls_stop();
#ifndef NET_DEMO
    if (rd_ssl) { tls.ssl_free(rd_ssl); rd_ssl = NULL; }
    rd_sock = -1;
    net_reap(&rd_pid);                    /* a wget the thread started after the first reap */
#endif
    if (rd_fd >= 0) close(rd_fd);
    rd_fd = -1;
    rd_up = false;
    rd_state = SL_RADIO_OFF;
}
int sl_net_radio_state(void) { return rd_state; }
unsigned sl_net_radio_rate(void) { return rd_rate; }
size_t sl_net_radio_buffered(void) { return rd_head - rd_tail; }
void sl_net_radio_why(char *out, size_t cap)
{
    char said[160] = "";
#ifndef NET_DEMO
    /* wget's last line: its error, or the last header the server sent */
    char buf[2048];
    int fd = open(RD_ERR, O_RDONLY);
    ssize_t n = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1;
    if (fd >= 0) close(fd);
    if (n > 0)
    {
        buf[n] = '\0';
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) buf[--n] = '\0';
        char *line = strrchr(buf, '\n');
        snprintf(said, sizeof said, "%s", line ? line + 1 : buf);
    }
#endif
    if (rd_why[0]) snprintf(said, sizeof said, "%s", rd_why);
    snprintf(out, cap, "%u KiB, %u frames, %u bad; %s", rd_kib, rd_frames, rd_junk, said[0] ? said : "wget said nothing");
}
size_t sl_net_radio_read(int16_t *dst, size_t frames)
{
    uint32_t have = rd_head - rd_tail;
    if (frames > have) frames = have;
    for (size_t k = 0; k < frames; k++)
    {
        uint32_t at = (rd_tail + (uint32_t)k) & (RD_RING - 1);
        dst[k * 2] = rd_ring[at * 2];
        dst[k * 2 + 1] = rd_ring[at * 2 + 1];
    }
    __sync_synchronize();
    rd_tail += (uint32_t)frames;
    return frames;
}

/* remote */
/* One small HTTP server: the page, the cover, and /api/... handed one at a time
 * to the interface thread (503 after three seconds unanswered). Several
 * connections are read at once: a browser's idle spare must not block a poll. */
#include "sloppy_remote_page.h"
static int rm_sock = -1;
static int rm_wake[2] = { -1, -1 };
static volatile bool rm_run;
static pthread_t rm_thread;
static bool rm_up;
static pthread_mutex_t rm_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t rm_cond = PTHREAD_COND_INITIALIZER;
static char rm_path[64], rm_query[256];
static bool rm_pending, rm_taken, rm_done;
static unsigned rm_seq, rm_taken_seq;    /* which request an answer is for: a late one is dropped */
static char rm_body[24 * 1024];
/* what the interface tells this thread: the cover playing now, and the
 * icons' colours */
static struct { char path[512]; long off, size; int kind; unsigned key; } rm_cov;   /* under rm_lock */
static volatile uint32_t rm_ic_acc = 0x72d8cd, rm_ic_ink = 0x182735;
#define RM_CONNS 6
#define RM_REQ 2048
static struct { int fd; size_t got; uint32_t t0; bool up; uint64_t up_left; char req[RM_REQ]; } rm_conn[RM_CONNS];
/* POST /update: a GabagoolOS update file from the page, as its body. It
 * goes to the card a piece at a time between the other requests (an update
 * is tens of MB; polls must not wait for it), into sloppy_ota.c's hands. */
#define RM_UP_IDLE_MS 15000
unsigned sl_net_remote_served;           /* requests answered, for the tests */

/* when the answer being sent must be done: a phone that reads a byte at a
 * time (each send making a little progress, so SO_SNDTIMEO never fires)
 * must not keep the only server thread, nor a cover open on the card */
static uint32_t rm_send_by;
static void rm_send(int fd, const char *b, size_t n)
{
    while (n && (int32_t)(net_ms() - rm_send_by) < 0)
    {
        ssize_t w = send(fd, b, n, MSG_NOSIGNAL);   /* a phone gone away must not end the player */
        if (w <= 0) return;
        b += w;
        n -= (size_t)w;
    }
}
/* the head; len < 0: no length, the body ends when the connection does */
static const char *rm_extra = "";        /* one more header line for the next head (a pairing's cookie) */
static void rm_head(int fd, const char *status, const char *type, const char *cache, long len)
{
    rm_send_by = net_ms() + 20000;   /* every answer starts here: 20 s to send it all */
    char h[448];
    int n = len >= 0 ? snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %ld\r\n"
                                "Cache-Control: %s\r\n%sConnection: close\r\n\r\n", status, type, len, cache, rm_extra)
                     : snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nCache-Control: %s\r\n%sConnection: close\r\n\r\n",
                                status, type, cache, rm_extra);
    rm_extra = "";
    rm_send(fd, h, (size_t)n);
}
static void rm_reply_c(int fd, const char *status, const char *type, const char *cache, const void *body, size_t len)
{
    rm_head(fd, status, type, cache, (long)len);
    rm_send(fd, body, len);
    sl_net_remote_served++;
}
static void rm_reply(int fd, const char *status, const char *type, const char *body, size_t len)
{
    rm_reply_c(fd, status, type, "no-store", body, len);
}
bool sl_net_query_param(const char *query, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key), o = 0;
    for (const char *p = query; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL)
    {
        if (strncmp(p, key, kl) || p[kl] != '=') continue;
        for (p += kl + 1; *p && *p != '&' && o + 1 < n; p++)
        {
            if (*p == '+') out[o++] = ' ';
            else if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2]))
            {
                char hex[3] = { p[1], p[2], 0 };
                out[o++] = (char)strtol(hex, NULL, 16);
                p += 2;
            }
            else out[o++] = *p;
        }
        out[o] = '\0';
        return true;
    }
    if (n) out[0] = '\0';
    return false;
}

/* ---- the app's icon, drawn here at the size asked: the accent's disc with
 * a play mark on the night blue, all of it inside the middle 80 % that a
 * launcher's mask keeps. No picture file: a few hundred lines of pixels. */
static float rm_clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
/* signed distance from (px, py) to the triangle v (three x, y pairs): < 0 inside */
static float rm_tri_sd(float px, float py, const float *v)
{
    float e[3][2], w[3][2], best = 1e30f, sgn = 1;
    for (int i = 0; i < 3; i++)
    {
        int j = (i + 1) % 3;
        e[i][0] = v[2 * j] - v[2 * i]; e[i][1] = v[2 * j + 1] - v[2 * i + 1];
        w[i][0] = px - v[2 * i]; w[i][1] = py - v[2 * i + 1];
    }
    float s = e[0][0] * e[2][1] - e[0][1] * e[2][0] > 0 ? 1.f : -1.f;
    for (int i = 0; i < 3; i++)
    {
        float t = rm_clamp01((w[i][0] * e[i][0] + w[i][1] * e[i][1]) / (e[i][0] * e[i][0] + e[i][1] * e[i][1]));
        float qx = w[i][0] - e[i][0] * t, qy = w[i][1] - e[i][1] * t, d = qx * qx + qy * qy;
        float side = s * (w[i][0] * e[i][1] - w[i][1] * e[i][0]);
        if (d < best) best = d;
        if (side < 0) sgn = -1;   /* outside one edge: outside */
    }
    float d = sqrtf(best);
    return sgn < 0 ? d : -d;
}
static unsigned char rm_mix(unsigned a, unsigned b, float t) { return (unsigned char)(a + (b - (float)a) * t + 0.5f); }
static size_t rm_icon(int s, unsigned char **png)
{
    unsigned char *rgb = malloc((size_t)s * s * 3);
    *png = NULL;
    if (!rgb) return 0;
    uint32_t acc = rm_ic_acc, ink = rm_ic_ink;
    unsigned ar = acc >> 16 & 255, ag = acc >> 8 & 255, ab = acc & 255;
    float c = s / 2.f, r = s * 0.30f, glow = s * 0.46f, round = s * 0.028f;
    /* the play mark: its middle a little right of the disc's, as the eye wants it */
    float tri[6] = { c - s * 0.073f, c - s * 0.125f, c - s * 0.073f, c + s * 0.125f, c + s * 0.147f, c };
    for (int y = 0; y < s; y++)
    {
        float fy = (float)y / (s - 1);
        /* the night blue, a step lighter at the top */
        unsigned br = rm_mix(0x1b, 0x0b, fy), bg = rm_mix(0x25, 0x10, fy), bb = rm_mix(0x33, 0x17, fy);
        for (int x = 0; x < s; x++)
        {
            float dx = x + 0.5f - c, dy = y + 0.5f - c, d = sqrtf(dx * dx + dy * dy);
            float R = br, G = bg, B = bb;
            /* the accent's light round the disc, faint */
            float gl = rm_clamp01(1 - (d - r) / (glow - r));
            gl = gl * gl * 0.22f;
            R += (ar - R) * gl; G += (ag - G) * gl; B += (ab - B) * gl;
            float cov = rm_clamp01(r - d + 0.5f);
            if (cov > 0)
            {
                /* the disc, lit from above */
                float lt = (dy / r) * -0.5f + 0.5f, k = lt * 0.16f;
                float dr = ar + (255 - ar) * k, dg = ag + (255 - ag) * k, db = ab + (255 - ab) * k;
                if (lt < 0.5f) { float m = (0.5f - lt) * 0.14f; dr *= 1 - m; dg *= 1 - m; db *= 1 - m; }
                float tc = rm_clamp01(0.5f - (rm_tri_sd(x + 0.5f, y + 0.5f, tri) - round));
                dr += ((ink >> 16 & 255) - dr) * tc; dg += ((ink >> 8 & 255) - dg) * tc; db += ((ink & 255) - db) * tc;
                R += (dr - R) * cov; G += (dg - G) * cov; B += (db - B) * cov;
            }
            unsigned char *o = rgb + ((size_t)y * s + x) * 3;
            o[0] = (unsigned char)(R + 0.5f); o[1] = (unsigned char)(G + 0.5f); o[2] = (unsigned char)(B + 0.5f);
        }
    }
    size_t n = sl_png_encode_rgb(rgb, s, s, png);
    free(rgb);
    return n;
}
size_t sl_net_remote_icon(int size, unsigned char **png) { return rm_icon(size, png); }

/* the manifest: what a phone needs to keep the page as an app */
static const char rm_manifest[] =
    "{\"name\":\"GabagoolOS Remote\",\"short_name\":\"GabagoolOS\",\"id\":\"/\",\"start_url\":\"/?app\","
    "\"scope\":\"/\",\"display\":\"standalone\",\"orientation\":\"portrait\","
    "\"background_color\":\"#0d1219\",\"theme_color\":\"#0d1219\","
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    "\"description\":\"Play, pause, skip, search and queue on your FiiO M6 from your phone.\","
#else
    "\"description\":\"Play, pause, skip, search and queue on your HiBy R1 from your phone.\","
#endif
    "\"icons\":[{\"src\":\"/icon-192.png\",\"sizes\":\"192x192\",\"type\":\"image/png\",\"purpose\":\"any\"},"
    "{\"src\":\"/icon-512.png\",\"sizes\":\"512x512\",\"type\":\"image/png\",\"purpose\":\"any\"},"
    "{\"src\":\"/icon-512.png\",\"sizes\":\"512x512\",\"type\":\"image/png\",\"purpose\":\"maskable\"}]}";

void sl_net_remote_tint(uint32_t accent, uint32_t ink) { rm_ic_acc = accent; rm_ic_ink = ink; }
void sl_net_remote_cover(const char *path, long off, long size, int kind, unsigned key)
{
    pthread_mutex_lock(&rm_lock);
    snprintf(rm_cov.path, sizeof rm_cov.path, "%s", path ? path : "");
    rm_cov.off = off;
    rm_cov.size = size;
    rm_cov.kind = kind;
    rm_cov.key = key;
    pthread_mutex_unlock(&rm_lock);
}
/* the cover's own bytes, as they are on the card: nothing decoded here,
 * the phone scales it. A tag's unsynchronised picture is undone on the way. */
static void rm_cover(int fd, const char *query)
{
    char k[16], real[600];
    sl_net_query_param(query, "k", k, sizeof k);
    pthread_mutex_lock(&rm_lock);
    long off = rm_cov.off, size = rm_cov.size;
    int kind = rm_cov.kind;
    unsigned key = rm_cov.key;
    snprintf(real, sizeof real, "%s%s", net_root() ? net_root() : "", rm_cov.path);
    pthread_mutex_unlock(&rm_lock);
    int f = key && (unsigned)strtoul(k, NULL, 10) == key && !net_card_held ? open(real, O_RDONLY) : -1;
    if (f >= 0 && size < 0) { off_t end = lseek(f, 0, SEEK_END); size = end > off ? (long)(end - off) : 0; }
    if (f < 0 || size <= 0 || size > SL_REMOTE_COVER_MAX || lseek(f, off, SEEK_SET) != off)
    {
        if (f >= 0) close(f);
        rm_reply(fd, "404 Not Found", "text/plain", "No cover", 8);
        return;
    }
    bool unsync = (kind & SL_REMOTE_COVER_UNSYNC) != 0;
    const char *type = (kind & 15) == SL_REMOTE_COVER_PNG ? "image/png" : "image/jpeg";
    /* the URL names this cover alone: the phone keeps it */
    rm_head(fd, "200 OK", type, "max-age=31536000, immutable", unsync ? -1 : size);
    static char buf[16 * 1024];
    bool ff = false;
    while (size > 0 && !net_card_held && (int32_t)(net_ms() - rm_send_by) < 0)   /* USB mode: let go of the card at once */
    {
        ssize_t r = read(f, buf, (size_t)(size < (long)sizeof buf ? size : (long)sizeof buf));
        if (r <= 0) break;
        size -= r;
        size_t n = (size_t)r;
        if (unsync)
        {
            size_t o = 0;
            for (size_t i = 0; i < n; i++)
            {
                if (ff && buf[i] == 0) { ff = false; continue; }   /* FF 00 was FF */
                ff = (unsigned char)buf[i] == 0xff;
                buf[o++] = buf[i];
            }
            n = o;
        }
        rm_send(fd, buf, n);
    }
    close(f);
    sl_net_remote_served++;
}
/* a header's value in the head req (up to its blank line), cut to n */
static bool rm_header(const char *req, const char *name, char *out, size_t n)
{
    const char *end = strstr(req, "\r\n\r\n"), *h = req;
    size_t k = strlen(name);
    while ((h = strstr(h, "\r\n")) && (!end || h < end))
    {
        h += 2;
        if (strncasecmp(h, name, k) || h[k] != ':') continue;
        h += k + 1;
        while (*h == ' ' || *h == '\t') h++;
        size_t l = strcspn(h, "\r\n");
        if (l >= n) l = n - 1;
        memcpy(out, h, l);
        out[l] = '\0';
        return true;
    }
    return false;
}
/* Only the page this player serves, at its own address: not another site a
 * phone has open, nor a DNS-rebinding name. Require a valid local Host header. */
static bool rm_trusted(const char *req)
{
    char v[200];
    if (rm_header(req, "Sec-Fetch-Site", v, sizeof v) && strcmp(v, "same-origin") && strcmp(v, "none")) return false;
    char host[200] = "";
    if (!rm_header(req, "Host", host, sizeof host) || !net_host_is_local_literal(host)) return false;
    if (rm_header(req, "Origin", v, sizeof v) && (strncmp(v, "http://", 7) || strcmp(v + 7, host))) return false;
    return true;
}
/* ---- pairing: /pair shows a six-digit code for two minutes; /pair?code= right
 * gives a cookie token (kept on the card) that all but the page and /pair need (401).
 * Five wrong codes: code gone, 429 for a minute, so five tries a minute at a million. */
#define RM_PAIRS 8
#define RM_TOK 32                            /* hex digits: 128 random bits */
#define RM_CODE_MS 120000
#define RM_TRIES 5
#define RM_LOCK_MS 60000
#define RM_LOCKS 8
#define RM_PAIR_FILE SL_RB_DIR "/gabagool/remote-phones"
static pthread_mutex_t rm_pair_lock = PTHREAD_MUTEX_INITIALIZER;
static char rm_tok[RM_PAIRS][RM_TOK + 1];    /* under rm_pair_lock; oldest first */
static int rm_ntok;
static bool rm_tok_read;                     /* the card's list is in */
static char rm_pcode[8];                     /* the code on screen; "" none */
static uint32_t rm_pcode_until;
static unsigned rm_pcode_serial;
static int rm_pfails;
/* Multi-slot lockout table so a second IP cannot overwrite IP #1's cooldown. */
#define RM_REFUSED 8
static char rm_pcode_ip[64], rm_refused[RM_REFUSED][64];
static struct { char ip[64]; uint32_t until; } rm_locks[RM_LOCKS];
static int rm_nrefused;
static bool rm_is_locked(const char *ip, uint32_t now)
{
    for (int i = 0; i < RM_LOCKS; i++)
        if (rm_locks[i].ip[0] && (int32_t)(now - rm_locks[i].until) < 0 && !strcmp(rm_locks[i].ip, ip))
            return true;
    return false;
}
static void rm_lock_ip(const char *ip, uint32_t now)
{
    int slot = -1;
    for (int i = 0; i < RM_LOCKS; i++)
    {
        if (rm_locks[i].ip[0] && !strcmp(rm_locks[i].ip, ip)) { slot = i; break; }
        if (!rm_locks[i].ip[0] || (int32_t)(now - rm_locks[i].until) >= 0) slot = i;
    }
    if (slot < 0)
    {
        slot = 0;
        for (int i = 1; i < RM_LOCKS; i++)
            if ((int32_t)(rm_locks[i].until - rm_locks[slot].until) < 0) slot = i;
    }
    snprintf(rm_locks[slot].ip, sizeof rm_locks[slot].ip, "%s", ip);
    rm_locks[slot].until = now + RM_LOCK_MS;
}
static bool rm_code_eq_ct(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned diff = (unsigned)(la ^ lb);
    size_t n = la < lb ? la : lb;
    for (size_t i = 0; i < n; i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0 && la == 6;
}
static void rm_peer(int fd, char *ip, size_t n)
{
    struct sockaddr_storage a;
    socklen_t al = sizeof a;
    ip[0] = '\0';
    if (!getpeername(fd, (struct sockaddr *)&a, &al))
        getnameinfo((struct sockaddr *)&a, al, ip, (socklen_t)n, NULL, 0, NI_NUMERICHOST);
}
static bool rm_is_refused(const char *ip)
{
    for (int i = 0; i < rm_nrefused; i++) if (!strcmp(rm_refused[i], ip)) return true;
    return false;
}
static void rm_random(unsigned char *b, size_t n)
{
    int f = open("/dev/urandom", O_RDONLY);
    ssize_t r = f >= 0 ? read(f, b, n) : -1;
    if (f >= 0) close(f);
    if (r != (ssize_t)n)                     /* never on Linux; still something */
    {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        uint32_t x = (uint32_t)t.tv_nsec ^ (uint32_t)t.tv_sec * 2654435761u ^ (uint32_t)getpid();
        for (size_t i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; b[i] = (unsigned char)x; }
    }
}
static void rm_tok_load(void)                /* under rm_pair_lock */
{
    if (rm_tok_read || net_card_held || !net_root()) return;
    char path[256], line[64];
    snprintf(path, sizeof path, "%s" RM_PAIR_FILE, net_root());
    FILE *f = fopen(path, "r");
    if (!f && errno != ENOENT) return;       /* the card away: ask again later */
    rm_tok_read = true;
    rm_ntok = 0;
    while (f && rm_ntok < RM_PAIRS && fgets(line, sizeof line, f))
        if (strspn(line, "0123456789abcdef") == RM_TOK) { memcpy(rm_tok[rm_ntok], line, RM_TOK); rm_tok[rm_ntok++][RM_TOK] = '\0'; }
    if (f) fclose(f);
}
static void rm_tok_save(void)                /* under rm_pair_lock */
{
    if (net_card_held || !net_root()) return;   /* kept until the player stops */
    char path[256], tmp[264];
    snprintf(path, sizeof path, "%s" RM_PAIR_FILE, net_root());
    if (!rm_ntok) { remove(path); return; }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return;
    (void)fchmod(fd, 0600);
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); unlink(tmp); return; }
    for (int i = 0; i < rm_ntok; i++) fprintf(f, "%s\n", rm_tok[i]);
    bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;   /* on the card before the rename */
    if (fclose(f) || !ok || rename(tmp, path)) remove(tmp);
}
/* the request's token is one we gave */
static bool rm_paired(const char *req)
{
    char c[512];
    if (!rm_header(req, "Cookie", c, sizeof c)) return false;
    const char *v = NULL;
    for (const char *p = c; (p = strstr(p, "gbtok=")); p += 6)
        if (p == c || p[-1] == ' ' || p[-1] == ';') { v = p + 6; break; }
    if (!v || strspn(v, "0123456789abcdef") != RM_TOK) return false;
    bool ok = false;
    pthread_mutex_lock(&rm_pair_lock);
    rm_tok_load();
    for (int i = 0; i < rm_ntok; i++)
    {
        unsigned d = 0;                      /* every digit looked at: no timing to learn it by */
        for (int k = 0; k < RM_TOK; k++) d |= (unsigned)(rm_tok[i][k] ^ v[k]);
        ok |= !d;
    }
    pthread_mutex_unlock(&rm_pair_lock);
    return ok;
}
static void rm_pair(int fd, const char *query)
{
    char code[16], cookie[128], tok[RM_TOK + 1], ip[64];
    bool has = query && sl_net_query_param(query, "code", code, sizeof code);
    uint32_t now = net_ms();
    int st;
    rm_peer(fd, ip, sizeof ip);
    pthread_mutex_lock(&rm_pair_lock);
    if (rm_pcode[0] && (int32_t)(now - rm_pcode_until) >= 0) rm_pcode[0] = '\0';
    if ((!has && rm_is_refused(ip)) || rm_is_locked(ip, now)) st = 429;
    else if (!has)
    {
        if (rm_pcode[0] && strcmp(ip, rm_pcode_ip)) st = 409;   /* another phone's code is on the screen */
        else if (!rm_pcode[0])               /* a code on the player's screen: a new one only when none waits */
        {
            snprintf(rm_pcode_ip, sizeof rm_pcode_ip, "%s", ip);
            rm_pfails = 0;
            unsigned char r[4];
            rm_random(r, sizeof r);
            snprintf(rm_pcode, sizeof rm_pcode, "%06lu", (unsigned long)(((uint32_t)r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3]) % 1000000u));
            rm_pcode_serial++;
            rm_pcode_until = now + RM_CODE_MS;   /* asking again keeps neither it nor its tries going */
            st = 202;
        }
        else st = 202;
    }
    else if (!rm_pcode[0]) st = 410;
    else if (strcmp(ip, rm_pcode_ip)) st = 403;  /* not the phone the code was shown for: counts for nothing */
    else if (!rm_code_eq_ct(code, rm_pcode))
    {
        st = 403;
        if (++rm_pfails >= RM_TRIES)
        {
            rm_pcode[0] = '\0'; rm_pfails = 0;
            rm_lock_ip(ip, now);
            st = 429;
        }
    }
    else
    {
        unsigned char r[RM_TOK / 2];
        rm_random(r, sizeof r);
        for (int i = 0; i < RM_TOK / 2; i++) snprintf(tok + 2 * i, 3, "%02x", r[i]);
        rm_tok_load();
        if (rm_ntok == RM_PAIRS) { memmove(rm_tok[0], rm_tok[1], sizeof rm_tok[0] * (RM_PAIRS - 1)); rm_ntok--; }   /* the oldest phone goes */
        memcpy(rm_tok[rm_ntok++], tok, sizeof tok);
        rm_tok_save();
        rm_pcode[0] = '\0';
        rm_pfails = 0;
        st = 200;
    }
    pthread_mutex_unlock(&rm_pair_lock);
    static const struct { int code; const char *status, *body; } a[] = {
        { 200, "200 OK", "{\"ok\":true}" },
        { 202, "202 Accepted", "{\"code\":6}" },   /* the player shows it */
        { 403, "403 Forbidden", "{\"error\":\"code\"}" },
        { 409, "409 Conflict", "{\"error\":\"busy\"}" },   /* another phone is pairing right now */
        { 410, "410 Gone", "{\"error\":\"expired\"}" },
        { 429, "429 Too Many Requests", "{\"error\":\"wait\"}" },
    };
    unsigned k = 0;
    while (a[k].code != st) k++;
    if (st == 200)
    {
        /* a year, then pair again; never sent to another site, nor read by a script */
        snprintf(cookie, sizeof cookie, "Set-Cookie: gbtok=%s; Max-Age=31536000; Path=/; HttpOnly; SameSite=Strict\r\n", tok);
        rm_extra = cookie;
    }
    rm_reply(fd, a[k].status, "application/json", a[k].body, strlen(a[k].body));
}
bool sl_net_remote_pair_code(char *code, size_t n, unsigned *serial)
{
    pthread_mutex_lock(&rm_pair_lock);
    if (rm_pcode[0] && (int32_t)(net_ms() - rm_pcode_until) >= 0) rm_pcode[0] = '\0';
    bool on = rm_pcode[0];
    snprintf(code, n, "%s", rm_pcode);
    *serial = rm_pcode_serial;
    pthread_mutex_unlock(&rm_pair_lock);
    return on;
}
void sl_net_remote_pair_cancel(void)
{
    pthread_mutex_lock(&rm_pair_lock);
    if (rm_pcode[0] && (int32_t)(net_ms() - rm_pcode_until) >= 0) rm_pcode[0] = '\0';   /* run out: nobody refused it */
    if (rm_pcode[0] && rm_pcode_ip[0] && !rm_is_refused(rm_pcode_ip))   /* dismissed while it waited: that address asks no more */
    {
        if (rm_nrefused == RM_REFUSED) memmove(rm_refused[0], rm_refused[1], sizeof rm_refused[0] * (RM_REFUSED - 1)), rm_nrefused--;
        snprintf(rm_refused[rm_nrefused++], sizeof rm_refused[0], "%s", rm_pcode_ip);
    }
    rm_pcode[0] = '\0';
    pthread_mutex_unlock(&rm_pair_lock);
}
int sl_net_remote_paired(void)
{
    pthread_mutex_lock(&rm_pair_lock);
    rm_tok_load();
    int n = rm_ntok;
    pthread_mutex_unlock(&rm_pair_lock);
    return n;
}
void sl_net_remote_forget(void)
{
    pthread_mutex_lock(&rm_pair_lock);
    rm_tok_load();
    rm_ntok = 0;
    rm_tok_read = true;                      /* none, even if the card could not be told */
    rm_tok_save();
    if (!net_card_held && net_root())
    {
        char rb[256];
        snprintf(rb, sizeof rb, "%s" SL_RB_DIR, net_root());
        sl_keyfiles_signed_out(rb, SL_KEYS_REMOTE);
    }
    rm_pcode[0] = '\0';
    rm_pfails = 0;
    memset(rm_locks, 0, sizeof rm_locks);    /* a fresh start: whoever holds the player may pair at once */
    rm_nrefused = 0;
    pthread_mutex_unlock(&rm_pair_lock);
}
/* A question for the UI thread (rm_tick answers it): false when it gave
 * no answer within `secs`. */
static bool rm_ask_ui(const char *path, const char *q, char *out, size_t n, int secs)
{
    bool ok = false;
    pthread_mutex_lock(&rm_lock);
    snprintf(rm_path, sizeof rm_path, "%s", path);
    snprintf(rm_query, sizeof rm_query, "%s", q ? q : "");
    rm_pending = true;
    rm_taken = rm_done = false;
    rm_seq++;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += secs;
    while (!rm_done && rm_run)
        if (pthread_cond_timedwait(&rm_cond, &rm_lock, &until)) break;
    if (rm_done) { snprintf(out, n, "%s", rm_body); ok = true; }
    rm_pending = false;
    pthread_mutex_unlock(&rm_lock);
    return ok;
}
/* "Download bug report": the player writes it to the card (the same file
 * Settings > System > Bug reports makes), and the phone gets that file to save */
static void rm_report(int fd)
{
    static char answer[512];
    char path[300] = "", disp[160];
    const char *p = rm_ask_ui("/api/report", NULL, answer, sizeof answer, 10) ? strstr(answer, "\"path\":\"") : NULL;
    if (p) { p += 8; snprintf(path, sizeof path, "%.*s", (int)strcspn(p, "\""), p); }
    int in = path[0] ? open(path, O_RDONLY) : -1;
    struct stat st;
    char *body = in >= 0 && fstat(in, &st) == 0 && st.st_size > 0 && st.st_size < 1024 * 1024 ? malloc(st.st_size) : NULL;
    ssize_t got = body ? read(in, body, st.st_size) : -1;
    if (in >= 0) close(in);
    if (got > 0)
    {
        const char *name = strrchr(path, '/');
        snprintf(disp, sizeof disp, "Content-Disposition: attachment; filename=\"%s\"\r\n", name ? name + 1 : path);
        rm_extra = disp;
        rm_reply(fd, "200 OK", "text/plain; charset=utf-8", body, (size_t)got);
    }
    else rm_reply(fd, "503 Service Unavailable", "text/plain", "The report could not be made", 28);
    free(body);
}
static void rm_client(int fd, char *req)
{
    struct timeval tv = { 5, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);   /* a phone that stops reading lets go in time */
    if (!rm_trusted(req))
    {
        rm_reply(fd, "403 Forbidden", "text/plain", "Open this from the player's own address", 39);
        return;
    }
    bool paired = rm_paired(req);        /* before the path is cut out of req, its headers with it */
    char *sp = strchr(req, ' ');
    if (!sp) return;
    char *path = sp + 1, *end = strchr(path, ' ');
    if (!end) return;
    *end = '\0';
    char *q = strchr(path, '?');
    if (q) *q++ = '\0';
    if (!strcmp(path, "/"))
    {
        rm_reply_c(fd, "200 OK", "text/html; charset=utf-8", "no-cache", sl_remote_html, sizeof sl_remote_html - 1);
        return;
    }
    if (!strcmp(path, "/manifest.webmanifest"))
    {
        rm_reply_c(fd, "200 OK", "application/manifest+json", "no-cache", rm_manifest, sizeof rm_manifest - 1);
        return;
    }
    int isz = !strcmp(path, "/icon-192.png") ? 192 : !strcmp(path, "/icon-512.png") ? 512 :
              !strcmp(path, "/apple-touch-icon.png") || !strcmp(path, "/apple-touch-icon-precomposed.png") ? 180 :
              !strcmp(path, "/favicon.ico") || !strcmp(path, "/icon-48.png") ? 48 : 0;
    if (isz)
    {
        unsigned char *png;
        size_t n = rm_icon(isz, &png);
        if (n) rm_reply_c(fd, "200 OK", "image/png", "max-age=86400", png, n);
        else rm_reply(fd, "503 Service Unavailable", "text/plain", "No memory", 9);
        free(png);
        return;
    }
    if (!strcmp(path, "/pair")) { rm_pair(fd, q); return; }
    /* the page's words may come before pairing: its pairing card needs them */
    if (strcmp(path, "/api/hello") && !paired)
    {
        rm_reply(fd, "401 Unauthorized", "application/json", "{\"error\":\"pair\"}", 16);
        return;
    }
    if (!strcmp(path, "/cover")) { rm_cover(fd, q); return; }
    if (!strcmp(path, "/report.txt")) { rm_report(fd); return; }
    if (!strcmp(path, "/shot.png"))
    {
        /* the last screenshot, as it went to the card (sloppy_png.c keeps it) */
        size_t cap = sl_shot_png_size();
        void *png = cap ? malloc(cap) : NULL;
        size_t n = png ? sl_shot_png(png, cap, NULL) : 0;
        if (n) rm_reply(fd, "200 OK", "image/png", png, n);
        else rm_reply(fd, "404 Not Found", "text/plain", "No screenshot yet", 17);
        free(png);
        return;
    }
    if (strncmp(path, "/api/", 5))
    {
        rm_reply(fd, "404 Not Found", "text/plain", "Not found", 9);
        return;
    }
    static char out[sizeof rm_body];
    if (rm_ask_ui(path, q, out, sizeof out, 3)) rm_reply(fd, "200 OK", "application/json; charset=utf-8", out, strlen(out));
    else rm_reply(fd, "503 Service Unavailable", "application/json", "{\"error\":\"busy\"}", 16);
}
static void rm_drop(int i)
{
    if (rm_conn[i].up) { rm_conn[i].up = false; sl_ota_upload_end(false); }   /* gone before the end: nothing kept */
    close(rm_conn[i].fd);
    rm_conn[i].fd = -1;
}
static void rm_up_answer(int i, int code)
{
    static const struct { int code; const char *status, *body; } a[] = {
        { 200, "200 OK", "{\"ok\":true}" },
        { 400, "400 Bad Request", "{\"error\":\"length\"}" },
        { 401, "401 Unauthorized", "{\"error\":\"pair\"}" },
        { 403, "403 Forbidden", "{\"error\":\"nokey\"}" },
        { 409, "409 Conflict", "{\"error\":\"busy\"}" },
        { 413, "413 Payload Too Large", "{\"error\":\"size\"}" },
        { 421, "421 Misdirected Request", "{\"error\":\"origin\"}" },   /* not from the player's own page */
        { 503, "503 Service Unavailable", "{\"error\":\"usb\"}" },
        { 507, "507 Insufficient Storage", "{\"error\":\"space\"}" },
    };
    unsigned k = 0;
    while (k + 1 < sizeof a / sizeof *a && a[k].code != code) k++;
    if (a[k].code != code) k = 1;
    rm_reply(rm_conn[i].fd, a[k].status, "application/json", a[k].body, strlen(a[k].body));
}
/* the head is in: an upload starts (true), or it is an ordinary request */
static bool rm_up_begin(int i)
{
    char *req = rm_conn[i].req, *end = strstr(req, "\r\n\r\n");
    if (strncmp(req, "POST /update ", 13) || !end) return false;
    if (!rm_trusted(req)) { rm_up_answer(i, 421); rm_drop(i); return true; }
    if (!rm_paired(req)) { rm_up_answer(i, 401); rm_drop(i); return true; }
    char *cl = strcasestr(req, "\r\nContent-Length:");
    unsigned long long len = cl && cl < end ? strtoull(cl + 17, NULL, 10) : 0;
    int code = len ? sl_ota_upload_begin(len) : 400;
    if (code) { rm_up_answer(i, code); rm_drop(i); return true; }
    rm_conn[i].up = true;
    rm_conn[i].up_left = len;
    size_t have = rm_conn[i].got - (size_t)(end + 4 - req);
    if (have > len) have = (size_t)len;
    if (have && !sl_ota_upload_write(end + 4, have)) { rm_conn[i].up = false; sl_ota_upload_end(false); rm_up_answer(i, 503); rm_drop(i); return true; }
    rm_conn[i].up_left -= have;
    if (!rm_conn[i].up_left) { rm_conn[i].up = false; sl_ota_upload_end(true); rm_up_answer(i, 200); rm_drop(i); }
    return true;
}
static void rm_up_more(int i)
{
    static char buf[16 * 1024];
    size_t want = rm_conn[i].up_left < sizeof buf ? (size_t)rm_conn[i].up_left : sizeof buf;
    ssize_t r = recv(rm_conn[i].fd, buf, want, 0);
    if (r <= 0) { rm_drop(i); return; }
    rm_conn[i].t0 = net_ms();
    if (!sl_ota_upload_write(buf, (size_t)r)) { rm_conn[i].up = false; sl_ota_upload_end(false); rm_up_answer(i, 503); rm_drop(i); return; }
    rm_conn[i].up_left -= (uint64_t)r;
    if (!rm_conn[i].up_left) { rm_conn[i].up = false; sl_ota_upload_end(true); rm_up_answer(i, 200); rm_drop(i); }
}
static void *rm_loop(void *unused)
{
    (void)unused;
    for (int i = 0; i < RM_CONNS; i++) rm_conn[i].fd = -1;
    while (rm_run)
    {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(rm_sock, &rd);
        int top = rm_sock;
        if (rm_wake[0] >= 0) { FD_SET(rm_wake[0], &rd); if (rm_wake[0] > top) top = rm_wake[0]; }
        bool any_conn = false;
        for (int i = 0; i < RM_CONNS; i++)
            if (rm_conn[i].fd >= 0) { any_conn = true; FD_SET(rm_conn[i].fd, &rd); if (rm_conn[i].fd > top) top = rm_conn[i].fd; }
        /* No open HTTP client: wake only on incoming TCP accept() or wakeup pipe. */
        struct timeval tv = { any_conn ? 0 : 5, any_conn ? 500000 : 0 };
        int ready = select(top + 1, &rd, NULL, NULL, &tv);
        if (ready > 0 && rm_wake[0] >= 0 && FD_ISSET(rm_wake[0], &rd))
        {
            char drain[16];
            while (read(rm_wake[0], drain, sizeof drain) > 0) {}
        }
        if (!rm_run) break;
        uint32_t now = net_ms();
        if (ready > 0 && FD_ISSET(rm_sock, &rd))
        {
            int c = accept(rm_sock, NULL, NULL);
            int slot = -1;
            for (int i = 0; c >= 0 && i < RM_CONNS && slot < 0; i++) if (rm_conn[i].fd < 0) slot = i;
            if (c >= 0 && slot < 0) close(c);   /* all six busy: the phone tries again */
            else if (c >= 0)
            {
                struct timeval rtv = { 2, 0 };
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof rtv);
                rm_conn[slot].fd = c; rm_conn[slot].got = 0; rm_conn[slot].t0 = now; rm_conn[slot].up = false;
            }
        }
        for (int i = 0; i < RM_CONNS; i++)
        {
            if (rm_conn[i].fd < 0) continue;
            if (rm_conn[i].up)
            {
                if (ready > 0 && FD_ISSET(rm_conn[i].fd, &rd)) rm_up_more(i);
                else if (now - rm_conn[i].t0 > RM_UP_IDLE_MS) rm_drop(i);   /* the phone went quiet */
                continue;
            }
            if (ready > 0 && FD_ISSET(rm_conn[i].fd, &rd))
            {
                ssize_t r = recv(rm_conn[i].fd, rm_conn[i].req + rm_conn[i].got, RM_REQ - 1 - rm_conn[i].got, 0);
                if (r <= 0) { rm_drop(i); continue; }
                rm_conn[i].got += (size_t)r;
                rm_conn[i].req[rm_conn[i].got] = '\0';
                char *hend = strstr(rm_conn[i].req, "\r\n\r\n");
                if (hend && rm_up_begin(i)) continue;
                if (hend)
                {
                    rm_client(rm_conn[i].fd, rm_conn[i].req);
                    rm_drop(i);
                    continue;
                }
                if (rm_conn[i].got >= RM_REQ - 1)
                {
                    /* Never dispatch truncated headers into rm_trusted() (bypass risk). */
                    rm_reply(rm_conn[i].fd, "431 Request Header Fields Too Large", "text/plain", "Headers too large", 17);
                    rm_drop(i);
                    continue;
                }
            }
            if (now - rm_conn[i].t0 > 5000) rm_drop(i);   /* opened and never asked */
        }
    }
    for (int i = 0; i < RM_CONNS; i++) if (rm_conn[i].fd >= 0) rm_drop(i);
    return NULL;
}
bool sl_net_remote_start(void)
{
    if (rm_up) return true;
    rm_nrefused = 0;                         /* a new session: earlier "Don't pair" answers are forgotten */
    int one = 1;
    rm_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (rm_sock < 0) return false;
    setsockopt(rm_sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(SL_REMOTE_PORT);
    if (bind(rm_sock, (struct sockaddr *)&a, sizeof a) || listen(rm_sock, 4)) goto fail;
    if (pipe(rm_wake) == 0)
    {
        fcntl(rm_wake[0], F_SETFD, FD_CLOEXEC); fcntl(rm_wake[1], F_SETFD, FD_CLOEXEC);
        fcntl(rm_wake[0], F_SETFL, O_NONBLOCK); fcntl(rm_wake[1], F_SETFL, O_NONBLOCK);
    }
    else rm_wake[0] = rm_wake[1] = -1;
    rm_run = true;
    if (pthread_create(&rm_thread, NULL, rm_loop, NULL)) goto fail;
    rm_up = true;
    return true;
fail:
    rm_run = false;
    if (rm_wake[0] >= 0) { close(rm_wake[0]); close(rm_wake[1]); rm_wake[0] = rm_wake[1] = -1; }
    close(rm_sock);
    rm_sock = -1;
    return false;
}
void sl_net_remote_stop(void)
{
    if (!rm_up) return;
    rm_run = false;
    if (rm_wake[1] >= 0) { char b = 1; ssize_t w = write(rm_wake[1], &b, 1); (void)w; }
    if (rm_sock >= 0) shutdown(rm_sock, SHUT_RD);
    pthread_mutex_lock(&rm_lock);
    pthread_cond_broadcast(&rm_cond);
    pthread_mutex_unlock(&rm_lock);
    pthread_join(rm_thread, NULL);
    if (rm_wake[0] >= 0) { close(rm_wake[0]); close(rm_wake[1]); rm_wake[0] = rm_wake[1] = -1; }
    close(rm_sock);
    rm_sock = -1;
    rm_up = false;
}
bool sl_net_remote_on(void) { return rm_up; }
bool sl_net_remote_take(char *path, size_t pn, char *query, size_t qn)
{
    bool got = false;
    pthread_mutex_lock(&rm_lock);
    if (rm_pending && !rm_taken)
    {
        snprintf(path, pn, "%s", rm_path);
        snprintf(query, qn, "%s", rm_query);
        rm_taken = got = true;
        rm_taken_seq = rm_seq;
    }
    pthread_mutex_unlock(&rm_lock);
    return got;
}
void sl_net_remote_answer(const char *json)
{
    pthread_mutex_lock(&rm_lock);
    if (rm_pending && rm_taken && rm_taken_seq == rm_seq)   /* not an answer to a request that timed out */
    {
        snprintf(rm_body, sizeof rm_body, "%s", json);
        rm_done = true;
        pthread_cond_signal(&rm_cond);
    }
    pthread_mutex_unlock(&rm_lock);
}

/* scrobbling */
/* ListenBrainz and the Audioscrobbler log, on one worker thread. The R1 has no
 * curl or openssl program; busybox (1.31.1) wget's TLS checks no certificate.
 * Nothing is sent without a token, and the token is never logged. */
#define SCR_QUEUE   SL_CAST_DIR "/scrobble.tsv"
#define SCR_TOKEN   SL_CAST_DIR "/listenbrainz.token"
#define SCR_LOG     "/.scrobbler.log"
#define SCR_API     "https://api.listenbrainz.org/1/"
#define SCR_CAP     2000             /* listens kept waiting; the oldest go first */
#define SCR_BATCH   20               /* listens per request */
#define SCR_INBOX   16
#define SCR_MSGS    8
#define SCR_LINE    512              /* a queue line: three tags of SL_SCROB_TEXT and numbers */
/* Last.fm: its own queue, and the session a sign-in gives */
#define SCR_LFM_QUEUE   SL_CAST_DIR "/lastfm.tsv"
#define SCR_LFM_SESSION SL_CAST_DIR "/lastfm.session"
#define LFM_TOKEN_MS    (10u * 60u * 1000u)   /* how long a phone sign-in is waited for */
#include "sloppy_lastfm_state.h"
/* sloppy_keyfiles.h included at top of file */
/* The Last.fm key and secret are never in the source: a release carries them
 * scrambled in SCR_KEYS (make-keys.py); without it Last.fm says "Not in this build". */
#define SCR_KEYS    SL_CAST_DIR "/keys.bin"
const char *sl_lastfm_key = "", *sl_lastfm_secret = "";
unsigned sl_lastfm_poll_ms = 4000;      /* how often a phone sign-in is asked after */

static pthread_mutex_t scr_lock = PTHREAD_MUTEX_INITIALIZER;   /* the shared state below */
static pthread_mutex_t scr_files = PTHREAD_MUTEX_INITIALIZER;  /* held while the worker writes */
static pthread_cond_t scr_cond;
static struct {
    /* from the Rockbox side */
    struct sl_listen inbox[SCR_INBOX];
    int n_inbox, writing;
    struct sl_listen now;
    bool now_pending;
    uint32_t now_ms;
    bool lb_on, log_on, online, hold, test, reload, key_reload, kick, retry;
    bool net_active, lfm_backing_off, lb_backing_off;
    char token[64];
    bool token_new;
    bool lfm_on;
    int lfm_req;                         /* LFM_REQ_*: a sign-in or out asked for */
    char lfm_user[64], lfm_pass[128];    /* a password sign-in's, wiped once used */
    /* to it */
    struct sl_scrobble_status st;
    char msgs[SCR_MSGS][120];
    int msg_first, n_msgs;
    bool started;
} scr;
/* the worker's own */
static struct {
    bool loaded, token_bad, waiting_said, fail_said;
    char token[64];
    int queued, failures, split;
    uint32_t next_ms;
    /* Last.fm */
    bool lfm_loaded, lfm_lost, lfm_waiting_said, lfm_fail_said, lfm_key_refused;
    char lfm_sk[40], lfm_name[64];       /* the session: never logged */
    int lfm_queued, lfm_failures;
    uint32_t lfm_next_ms;
    char lfm_token[40];                  /* a phone sign-in waiting to be allowed */
    uint32_t lfm_token_until, lfm_poll_ms;
} sw;
enum { LFM_REQ_NONE, LFM_REQ_PHONE, LFM_REQ_PASSWORD, LFM_REQ_CANCEL, LFM_REQ_SIGNOUT };
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
int (*sl_net_scrobble_fake)(const char *url, const char *auth, const char *body, char *out, size_t cap);
#endif

/* a line for the Rockbox log (the worker may not write it itself) */
static void __attribute__((format(printf, 1, 2))) scr_say(const char *fmt, ...)
{
    char b[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&scr_lock);
    if (scr.n_msgs == SCR_MSGS) { scr.msg_first = (scr.msg_first + 1) % SCR_MSGS; scr.n_msgs--; }   /* the oldest goes */
    memcpy(scr.msgs[(scr.msg_first + scr.n_msgs++) % SCR_MSGS], b, sizeof b);
    pthread_mutex_unlock(&scr_lock);
}

static void scr_error(const char *e, bool tell)
{
    pthread_mutex_lock(&scr_lock);
    snprintf(scr.st.error, sizeof scr.st.error, "%s", e);
    if (tell) scr.st.fail_seq++;
    pthread_mutex_unlock(&scr_lock);
}

static bool scr_path(char *p, size_t n, const char *name)
{
    const char *root = net_root();
    return root && snprintf(p, n, "%s%s", root, name) < (int)n;
}

/* ---- the files: only with scr_files held and no USB mode */
/* signed out: no copy of the key stays on the card either */
static void scr_keys_gone(int who)
{
    char p[256];
    if (scr_path(p, sizeof p, SL_RB_DIR) && !sl_keyfiles_signed_out(p, who)) scr_say("a copy of the sign-in could not be removed; the next start tries again");
}
static void scr_token_load(void)
{
    char p[256], t[80] = "";
    sw.token[0] = '\0';
    int fd = scr_path(p, sizeof p, SCR_TOKEN) ? open(p, O_RDONLY) : -1;
    if (fd < 0) return;
    ssize_t r = read(fd, t, sizeof t - 1);
    close(fd);
    t[r > 0 ? r : 0] = '\0';
    t[strcspn(t, " \t\r\n")] = '\0';
    bool ok = t[0] && strlen(t) < sizeof sw.token;
    for (const char *c = t; ok && *c; c++)
        ok = (*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '-';
    if (ok) strcpy(sw.token, t);
    else scr_say("token file is not a token, ignored");
    memset(t, 0, sizeof t);
}

static void scr_token_save(const char *t)
{
    char p[256];
    if (!scr_path(p, sizeof p, SCR_TOKEN)) return;
    if (!t[0]) { unlink(p); scr_keys_gone(SL_KEYS_LISTENBRAINZ); scr_say("token forgotten"); return; }
    char tmp[260];                       /* written aside, then renamed: a power cut keeps the old one */
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    bool ok = fd >= 0 && write(fd, t, strlen(t)) == (ssize_t)strlen(t) && write(fd, "\n", 1) == 1 && fsync(fd) == 0;
    if (fd >= 0 && close(fd)) ok = false;
    if (ok) ok = rename(tmp, p) == 0;
    if (!ok) unlink(tmp);
    scr_say(ok ? "token saved" : "could not save the token");
}

static int scr_count_lines(const char *name)
{
    char p[256], b[4096];
    int fd = scr_path(p, sizeof p, name) ? open(p, O_RDONLY) : -1, n = 0;
    if (fd < 0) return 0;
    ssize_t r;
    while ((r = read(fd, b, sizeof b)) > 0)
        for (ssize_t i = 0; i < r; i++) n += b[i] == '\n';
    close(fd);
    return n;
}

/* one line at the end of a file; a line torn by a power cut is ended first */
static bool scr_append(const char *name, const char *header, const char *line)
{
    char p[256];
    if (!scr_path(p, sizeof p, name)) return false;
    int fd = open(p, O_RDWR | O_CREAT | O_APPEND, 0666);
    if (fd < 0) return false;
    off_t size = lseek(fd, 0, SEEK_END);
    char last = '\n';
    if (size > 0 && pread(fd, &last, 1, size - 1) != 1) last = '\n';
    bool ok = size >= 0;
    if (ok && size == 0 && header) ok = write(fd, header, strlen(header)) == (ssize_t)strlen(header);
    if (ok && last != '\n') ok = write(fd, "\n", 1) == 1;
    if (ok) ok = write(fd, line, strlen(line)) == (ssize_t)strlen(line);
    fsync(fd);
    close(fd);
    return ok;
}

/* a queue without its first n lines: copied to a new file, then renamed;
 * *queued gets what is left */
static bool scr_drop(const char *name, int n, int *queued)
{
    char p[256], tmp[272], b[4096];
    if (n <= 0) return true;
    if (!scr_path(p, sizeof p, name)) return false;
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    int in = open(p, O_RDONLY);
    if (in < 0) { *queued = 0; return true; }
    int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) { close(in); return false; }
    int skip = n, kept = 0;
    bool ok = true;
    ssize_t r;
    while (ok && (r = read(in, b, sizeof b)) > 0)
    {
        ssize_t from = 0;
        while (skip && from < r) if (b[from++] == '\n') skip--;
        for (ssize_t i = from; i < r; i++) kept += b[i] == '\n';
        if (from < r) ok = write(out, b + from, (size_t)(r - from)) == r - from;
    }
    close(in);
    if (ok) ok = fsync(out) == 0;
    if (close(out)) ok = false;
    if (!ok || rename(tmp, p)) { unlink(tmp); return false; }
    *queued = kept;
    return true;
}

/* Up to max listens from the start of the queue. A first line that is no
 * listen (a power cut's leftover) is dropped on the spot. */
static int scr_read(const char *name, int *queued, struct sl_listen *l, int max)
{
    char p[256];
    static char b[SCR_BATCH * SCR_LINE];
    for (int tries = 0; tries < 8; tries++)
    {
        int fd = scr_path(p, sizeof p, name) ? open(p, O_RDONLY) : -1;
        if (fd < 0) return 0;
        ssize_t r = read(fd, b, sizeof b - 1);
        close(fd);
        if (r <= 0) return 0;
        b[r] = '\0';
        int n = 0;
        bool whole = strchr(b, '\n') != NULL;   /* at least one ended line */
        char *s = b, *e;
        while (n < max && (e = strchr(s, '\n')))
        {
            *e = '\0';
            if (!sl_scrob_parse_line(s, &l[n])) break;
            n++;
            s = e + 1;
        }
        if (n || !whole) return n;
        scr_say("dropped a queue line that is not a listen");
        if (!scr_drop(name, 1, queued)) return 0;
    }
    return 0;
}

/* ---- the network */
#ifndef NET_DEMO
/* an answer's body into a fixed buffer, the rest dropped */
struct scr_buf { char *b; size_t cap, len; };
static bool scr_buf_add(void *ctx, const char *data, size_t n)
{
    struct scr_buf *sb = ctx;
    size_t room = sb->cap - 1 - sb->len;
    if (n > room) n = room;
    memcpy(sb->b + sb->len, data, n);
    sb->len += n;
    sb->b[sb->len] = '\0';
    return true;
}
static void scr_reason(const char *out, char *r, size_t n);
#endif
/* One HTTPS request; body NULL for a GET. Returns the HTTP status, -1 with no
 * answer or SL_NET_UNPROVEN; out gets a status line and the answer's body. */
static int scr_http_as(const char *url, const char *body, char *out, size_t cap, bool listenbrainz)
{
    char auth[96] = "";
    if (listenbrainz) snprintf(auth, sizeof auth, "Authorization: Token %s", sw.token);
    int status;
#ifdef NET_DEMO
    out[0] = '\0';
    if (sl_net_scrobble_fake) status = sl_net_scrobble_fake(url, auth, body, out, cap);
    else
    {
        /* the simulator's pretend server takes anything */
        snprintf(out, cap, "  HTTP/1.1 200 OK\n%s", strstr(url, "validate-token") ?
                 "{\"code\":200,\"message\":\"Token valid.\",\"valid\":true,\"user_name\":\"demo\"}" : "{\"status\":\"ok\"}");
        status = 200;
    }
#else
    /* the system's OpenSSL, and nothing else */
    char hdr[112] = "";
    if (auth[0]) snprintf(hdr, sizeof hdr, "%s\r\n", auth);
    struct scr_buf sb = { out, cap, 0 };
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    r.method = body ? "POST" : "GET"; r.url = url; r.ua = "GabagoolOS"; r.headers = hdr;
    r.body = body; r.ctype = listenbrainz ? "application/json" : "application/x-www-form-urlencoded";
    r.timeout_ms = 20000; r.sink = scr_buf_add; r.ctx = &sb;
    out[0] = '\0';
    uint32_t t1 = net_ms();
    status = sl_net_http_req(&r);
    memset(hdr, 0, sizeof hdr);
    if (status > 0)
    {
        /* the status line first: scr_reason passes over it */
        char line[24];
        int n = snprintf(line, sizeof line, "  HTTP/1.1 %d\n", status);
        size_t keep = sb.len + (size_t)n < cap ? sb.len : cap - 1 - (size_t)n;
        memmove(out + n, out, keep);
        memcpy(out, line, (size_t)n);
        out[n + keep] = '\0';
    }
    else if (r.cert_bad)
    {
        scr_say("net: the server could not prove who it is: nothing sent");
        status = SL_NET_UNPROVEN;
    }
    else
    {
        scr_say("net: no answer in %u ms (%s)", (unsigned)(net_ms() - t1), r.why[0] ? r.why : "no reason given");
        snprintf(out, cap, "%s", r.why);   /* the token check's line says it too (scr_reason) */
        status = -1;
    }
#endif
    /* whatever came back, the token is not in it (a Last.fm answer is
     * only read for its numbers and a new session, never logged) */
    for (char *t = sw.token[0] ? strstr(out, sw.token) : NULL; t; t = strstr(t, sw.token))
        memset(t, '*', strlen(sw.token));
    memset(auth, 0, sizeof auth);
    return status;
}
static int scr_http(const char *url, const char *body, char *out, size_t cap) { return scr_http_as(url, body, out, cap, true); }


#ifndef NET_DEMO
struct net_buf_sink { char *buf; size_t cap, len; int fd; bool err; };
static bool net_buf_sink_cb(void *ctx, const char *d, size_t n)
{
    struct net_buf_sink *s = ctx;
    if (s->fd >= 0)
    {
        while (n)
        {
            ssize_t w = write(s->fd, d, n);
            if (w <= 0) { if (w < 0 && errno == EINTR) continue; s->err = true; return false; }
            d += w; n -= (size_t)w; s->len += (size_t)w;
        }
        return true;
    }
    if (!s->buf || s->cap < 2) return false;
    size_t room = s->cap - 1 - s->len;
    if (n > room) n = room;
    if (n) { memcpy(s->buf + s->len, d, n); s->len += n; s->buf[s->len] = '\0'; }
    return s->len + 1 < s->cap;
}
int sl_net_get(const char *url, char *out, size_t cap)
{
    if (cap < 2) return -1;
    out[0] = '\0';
    if (!strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7))
    {
        struct net_buf_sink bs = { out, cap, 0, -1, false };
        struct sl_net_req r;
        memset(&r, 0, sizeof r);
        r.method = "GET"; r.url = url; r.ua = "GabagoolOS"; r.timeout_ms = 30000;
        r.any_host = true;
#if !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
        r.public_only = true;
#endif
        r.sink = net_buf_sink_cb; r.ctx = &bs;
        int st = sl_net_http_req(&r);
        if (st >= 200 && st < 300) return (int)bs.len;
        return -1; /* fail closed: never fall back to unverified wget */
    }
    return -1;
}
#endif

/* A GET for the library jobs: text into out, or bytes into path when given.
 * HTTP status, -1 with no answer. Blocking up to timeout_ms: its own thread only. */
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
int (*sl_net_http_fake)(const char *url, char *out, size_t cap, const char *path);
#endif
int sl_net_http_get(const char *url, const char *ua, char *out, size_t cap, const char *path, int timeout_ms)
{
    if (out && cap) out[0] = '\0';
#ifdef NET_DEMO
    (void)ua; (void)timeout_ms;
    return sl_net_http_fake ? sl_net_http_fake(url, out, cap, path) : -1;
#else
    if (!strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7))
    {
        int fd = path ? open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644) : -1;
        if (path && fd < 0) return -1;
        struct net_buf_sink bs = { path ? NULL : out, path ? 0 : cap, 0, fd, false };
        struct sl_net_req r;
        memset(&r, 0, sizeof r);
        r.method = "GET"; r.url = url; r.ua = ua; r.timeout_ms = timeout_ms > 0 ? timeout_ms : 20000;
        r.any_host = true;
#if !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
        r.public_only = true;
#endif
        r.sink = net_buf_sink_cb; r.ctx = &bs;
        int st = sl_net_http_req(&r);
        if (fd >= 0) close(fd);
        if (bs.err) { if (path) remove(path); return -1; }
        return st > 0 ? st : -1; /* fail closed: never fall back to unverified wget */
    }
    return -1;
#endif
}

/* A GET streamed to sink a slice at a time, never kept whole (a feed of
 * megabytes is parsed in 4 KB). sink false, *stop or timeout_ms idle ends it.
 * HTTP status, -1 with no answer. Blocking: a worker thread's. */
/* The same with a secret in the address (Subsonic): always our own socket (never wget),
 * Tailscale allowed for user-configured home servers, never cross-host/downgrade redirects. */
int sl_net_http_stream_checked(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                               void *ctx, volatile bool *stop)
{
#ifndef NET_DEMO
    if (!strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7))
    {
        struct sl_net_req r;
        memset(&r, 0, sizeof r);
        r.method = "GET"; r.url = url; r.ua = ua; r.timeout_ms = timeout_ms; r.stop = stop; r.sink = sink; r.ctx = ctx;
        r.allow_tailscale = true; r.has_creds = true;
        int status = sl_net_http_req(&r);
        return status > 0 ? status : r.cert_bad ? SL_NET_UNPROVEN : -1;
    }
#endif
    return sl_net_http_stream(url, ua, timeout_ms, sink, ctx, stop);
}
bool sl_net_tls_checked(void)
{
#ifdef NET_DEMO
    return true;
#else
    return tls_load() && tls.checks;
#endif
}
/* what wget's report (-S, errors to the same pipe) says went wrong: its own
 * error line, else the last status; never past a '?', where a token may be */
static void net_why(const char *report, int status, char *out, size_t cap)
{
    if (!out || !cap) return;
    const char *w = strstr(report, "wget: ");
    if (w)
    {
        size_t n = strcspn(w, "\r\n?");
        snprintf(out, cap, "%.*s", (int)(n < 90 ? n : 90), w);
    }
    else if (report[0] && !strstr(report, "HTTP/"))
        snprintf(out, cap, "%.*s", (int)strcspn(report, "\r\n?"), report);   /* our own words (sl_net_dl_start_follow) */
    else if (status > 0) snprintf(out, cap, "HTTP %d", status);
    else snprintf(out, cap, "no answer");
}
static int net_wget_stream(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                           void *ctx, volatile bool *stop, char *why, size_t why_cap);
int sl_net_http_stream(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                       void *ctx, volatile bool *stop)
{
#ifndef NET_DEMO
    if (!strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7))
        if (tls_load()) return sl_net_http_stream_follow(url, ua, timeout_ms, sink, ctx, stop, NULL, 0);
#endif
    return net_wget_stream(url, ua, timeout_ms, sink, ctx, stop, NULL, 0);
}
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
bool sl_net_follow_real;
#endif
/* the _follow ones go our own way: a web address, and OpenSSL to go with it */
static bool net_follow_own(const char *url)
{
    if (strncasecmp(url, "https://", 8) && strncasecmp(url, "http://", 7)) return false;
#ifdef NET_DEMO
    return sl_net_follow_real;
#else
    return tls_load();
#endif
}
int sl_net_http_stream_follow(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                              void *ctx, volatile bool *stop, char *why, size_t why_cap)
{
    if (why && why_cap) why[0] = '\0';
    if (!net_follow_own(url)) return net_wget_stream(url, ua, timeout_ms, sink, ctx, stop, why, why_cap);
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    r.method = "GET"; r.url = url; r.ua = ua; r.timeout_ms = timeout_ms; r.stop = stop; r.sink = sink; r.ctx = ctx;
    r.any_host = true;
#if !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
    r.public_only = true;
#endif
    int status = sl_net_http_req(&r);
    if (why && why_cap && status != 200) snprintf(why, why_cap, "%s", r.why[0] ? r.why : status > 0 ? "" : "no answer");
    if (why && why_cap && status > 0 && status != 200 && !r.why[0]) snprintf(why, why_cap, "HTTP %d", status);
    return status > 0 ? status : -1;
}
static int net_wget_stream(const char *url, const char *ua, int timeout_ms, bool (*sink)(void *ctx, const char *data, size_t n),
                           void *ctx, volatile bool *stop, char *why, size_t why_cap)
{
    if (why && why_cap) why[0] = '\0';
#ifdef NET_DEMO
    (void)ua; (void)timeout_ms;
    if (!sl_net_http_fake || (stop && *stop)) { if (why && why_cap) snprintf(why, why_cap, "no answer"); return -1; }
    size_t cap = 4 * 1024 * 1024;
    char *buf = malloc(cap);
    if (!buf) return -1;
    buf[0] = '\0';
    int status = sl_net_http_fake(url, buf, cap, NULL);
    /* the fake's answer may be bytes (a picture): its length, kept by a fake that says so */
    size_t n = sl_net_http_fake_len ? sl_net_http_fake_len : strlen(buf);
    sl_net_http_fake_len = 0;
    if (status == 200 && sink) for (size_t at = 0; at < n; at += 4096)
        if (!sink(ctx, buf + at, n - at < 4096 ? n - at : 4096) || (stop && *stop)) break;
    free(buf);
    if (why && why_cap && status != 200) { if (status > 0) snprintf(why, why_cap, "HTTP %d", status); else snprintf(why, why_cap, "no answer"); }
    return status;
#else
    int body[2], rep[2];
    char path[128];
    if (!net_path("wget", path, sizeof path)) return -1;
    if (pipe2(body, O_CLOEXEC)) return -1;
    if (pipe2(rep, O_CLOEXEC)) { close(body[0]); close(body[1]); return -1; }
    const char *argv[] = { "wget", "-q", "-S", "-T", "20", "-U", ua, "-O", "-", url, NULL };
    pid_t pid = vfork();
    if (pid < 0) { close(body[0]); close(body[1]); close(rep[0]); close(rep[1]); return -1; }
    if (pid == 0)
    {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(body[1], 1);
        dup2(rep[1], 2);
        for (int i = 3; i < 256; i++) close(i);
        execv(path, (char *const *)argv);
        _exit(127);
    }
    close(body[1]);
    close(rep[1]);
    char report[1536], buf[4096];
    size_t rn = 0;
    report[0] = '\0';
    bool body_open = true, rep_open = true, killed = false, enough = false;
    uint32_t quiet_since = net_ms();
    while (body_open || rep_open)
    {
        if ((stop && *stop) || (int32_t)(net_ms() - quiet_since) > timeout_ms) { kill(pid, SIGKILL); killed = true; break; }
        struct pollfd p[2] = { { body_open ? body[0] : -1, POLLIN, 0 }, { rep_open ? rep[0] : -1, POLLIN, 0 } };
        if (poll(p, 2, 250) <= 0) continue;
        if (p[0].revents)
        {
            ssize_t r = read(body[0], buf, sizeof buf);
            if (r <= 0) body_open = false;
            else
            {
                quiet_since = net_ms();
                if (sink && !sink(ctx, buf, (size_t)r)) { kill(pid, SIGKILL); killed = enough = true; break; }
            }
        }
        if (p[1].revents)
        {
            ssize_t r = read(rep[0], buf, sizeof buf);
            if (r <= 0) rep_open = false;
            else
            {
                size_t take = (size_t)r < sizeof report - 1 - rn ? (size_t)r : sizeof report - 1 - rn;
                memcpy(report + rn, buf, take);
                rn += take;
                report[rn] = '\0';
            }
        }
    }
    close(body[0]);
    close(rep[0]);
    int end = 0;
    bool cut = waitpid(pid, &end, 0) == pid && WIFEXITED(end) && WEXITSTATUS(end) && !killed;
    if (killed && !enough)               /* timed out, or stopped */
    {
        if (why && why_cap) snprintf(why, why_cap, stop && *stop ? "stopped" : "nothing came for %d s", timeout_ms / 1000);
        return -1;
    }
    int status = 0;
    for (const char *h = strstr(report, "HTTP/1."); h; h = strstr(h + 1, "HTTP/1.")) status = atoi(h + 9);
    if (!status && strstr(report, "server returned error")) status = 500;
    if (status != 200) net_why(report, status, why, why_cap);
    if (status == 200 && cut)            /* the headers came, not all that they announced */
    {
        if (why && why_cap) snprintf(why, why_cap, "cut off");
        return -1;
    }
    return status ? status : -1;
#endif
}
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
size_t sl_net_http_fake_len;
int (*sl_net_dl_fake)(const char *url, const char *path, long long have);
#endif

/* A background download: wget -c continues a part already there (a server that
 * won't resume sends it whole, over the part). The starter polls; stopping keeps
 * the part. Never blocks, except sl_net_dl_stop (up to a second). */
bool sl_net_dl_start(struct sl_net_dl *d, const char *url, const char *ua, const char *path)
{
    memset(d, 0, sizeof *d);
    d->fd = -1;
    snprintf(d->url, sizeof d->url, "%s", url);
    snprintf(d->path, sizeof d->path, "%s", path);
#ifdef NET_DEMO
    (void)ua;
    d->pid = 1;                           /* the fake comes a slice a poll */
    return sl_net_dl_fake != NULL;
#else
    int rep[2];
    char prog[128];
    if (!net_path("wget", prog, sizeof prog) || pipe2(rep, O_CLOEXEC)) return false;
    const char *argv[] = { "wget", "-c", "-q", "-S", "-T", "30", "-U", ua, "-O", path, url, NULL };
    pid_t pid = vfork();
    if (pid < 0) { close(rep[0]); close(rep[1]); return false; }
    if (pid == 0)
    {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(null, 1);
        dup2(rep[1], 2);
        for (int i = 3; i < 256; i++) close(i);
        execv(prog, (char *const *)argv);
        _exit(127);
    }
    close(rep[1]);
    fcntl(rep[0], F_SETFL, O_NONBLOCK);
    d->pid = pid;
    d->fd = rep[0];
    return true;
#endif
}
/* sl_net_dl_start_checked's own download: one thread, the part on the card
 * continued with a Range when it has bytes already. Stopping closes the part
 * at once and leaves the thread to end by itself (a name's look-up can take
 * long): whoever comes last frees the job. */
#define DLC_ALIVE_MAX 16                  /* threads, the ones left to end too */
#ifndef DLC_TRY_MS
#define DLC_TRY_MS 60000u                 /* a song: tried again for this long without a new byte */
#define DLC_STALL_MS 15000                /* and asked for again when it stands still this long */
#endif
#ifndef DLC_SPARE
#define DLC_SPARE (32LL << 20)            /* a song leaves this much of the card free: settings and history are saved there too */
#define DLC_LOOK (4 << 20)                /* looked at again after so much */
#endif
#define DLC_BACK 65536                    /* of an older part, asked for again and compared: a power cut may have spoilt its end */
struct dlc_job {
    pthread_mutex_t lock;                 /* fd, done, left */
    volatile bool stop;
    bool done, left;                      /* ended; its owner is gone */
    int status;
    int fd;                               /* the part, open for writing */
    long long have;                       /* bytes it has */
    long long synced;                     /* bytes fdatasync'd so far */
    bool started, write_err, full, cert_bad, any_host;
    bool public_only, allow_tailscale, has_creds;
    /* a song that plays while it comes */
    int id;
    long long at, total, least, looked;          /* where in it the answer is; its length, -1 not known */
    bool text, changed, not_self, asked;
    struct sl_net_req r;
    char url[2048], ua[96], extra[160], headers[224], why[96];
};
static pthread_mutex_t dlc_count_lock = PTHREAD_MUTEX_INITIALIZER;
static int dlc_alive;
static bool dlc_count(int by)
{
    pthread_mutex_lock(&dlc_count_lock);
    bool ok = by < 0 || dlc_alive < DLC_ALIVE_MAX;
    if (ok) dlc_alive += by;
    pthread_mutex_unlock(&dlc_count_lock);
    return ok;
}
static void dlc_free(struct dlc_job *j) { pthread_mutex_destroy(&j->lock); free(j); }
static bool dlc_failed(struct dlc_job *j)
{
    j->write_err = true;
    j->full = errno == ENOSPC;
    snprintf(j->why, sizeof j->why, j->full ? "the card is full" : "the card could not be written");
    return false;
}
/* the song on the server is not the one half of which is here: from the start, unless it plays */
static bool dlc_again(struct dlc_job *j)
{
    if (!sl_stream_over(j->id))
    {
        j->changed = true;
        snprintf(j->why, sizeof j->why, "the song changed on the server");
        return false;
    }
    if (ftruncate(j->fd, 0)) return dlc_failed(j);
    j->have = 0;
    j->synced = 0;
    j->total = -1;
    return true;
}
/* the card's room for that much more of a song */
static bool dlc_room(struct dlc_job *j, long long more)
{
    struct statvfs v;
    if (!sl_net_test_full &&
        (fstatvfs(j->fd, &v) || !v.f_blocks || (long long)v.f_bavail * (long long)v.f_frsize >= more + DLC_SPARE)) return true;
    errno = ENOSPC;
    return dlc_failed(j);
}
/* a song's answer starts: where in it, how long it is, and whether there is room */
static bool dlc_song_starts(struct dlc_job *j)
{
    struct sl_net_req *r = &j->r;
    if (!strncasecmp(r->type, "text/", 5) || strcasestr(r->type, "json") || strcasestr(r->type, "xml")) { j->text = true; return true; }
    j->at = r->status == 200 ? 0 : r->range_at >= 0 ? r->range_at : j->have;
    long long total = r->status == 206 ? r->range_of : r->length;
    if (total >= 0 && ((j->total >= 0 && total != j->total) || j->have > total) && !dlc_again(j)) return false;
    if (j->at > j->have) return false;    /* not what was asked for: again */
    if (total >= 0)
    {
        j->total = total;
        sl_stream_total(j->id, total);
    }
    j->looked = j->have;
    return dlc_room(j, total >= 0 ? total - j->have : 0);
}
/* what is here already, sent once more: the same, or it is another song */
static bool dlc_same(struct dlc_job *j, const char *data, size_t n)
{
    char b[1024];
    for (size_t k = 0; k < n; )
    {
        size_t w = n - k < sizeof b ? n - k : sizeof b;
        if (pread(j->fd, b, w, (off_t)(j->at + (long long)k)) != (ssize_t)w || memcmp(b, data + k, w)) return false;
        k += w;
    }
    return true;
}
/* what comes: written after the part (206), over it (200 to a Range), or not at all (an error's words) */
static bool dlc_take(struct dlc_job *j, const char *data, size_t n)
{
    if (j->r.status != 200 && j->r.status != 206) return true;   /* read to the end, kept nowhere */
    if (!j->started)
    {
        j->started = true;
        if (j->id) { if (!dlc_song_starts(j)) return false; }
        else if (j->r.status == 200) { if (ftruncate(j->fd, 0)) return dlc_failed(j); j->have = 0; j->synced = 0; }
        if (!j->id) j->at = j->have;
    }
    if (j->text) return true;
    if (j->at < j->have)
    {
        size_t k = (long long)n < j->have - j->at ? n : (size_t)(j->have - j->at);
        if (!dlc_same(j, data, k))
        {
            long long at = j->at;
            /* the bytes before this were the same, but they are gone: ask from the start */
            if (!dlc_again(j)) return false;
            if (at) return false;
        }
        else { j->at += (long long)k; data += k; n -= k; }
    }
    if (j->id && j->have - j->looked >= DLC_LOOK)     /* others write to the card too, and a length may not be told */
    {
        j->looked = j->have;
        if (!dlc_room(j, j->total >= 0 ? j->total - j->have : 0)) return false;
    }
    while (n)
    {
        ssize_t w = pwrite(j->fd, data, n, (off_t)j->have);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { if (!w) errno = ENOSPC; return dlc_failed(j); }
        data += w;
        n -= (size_t)w;
        j->have += w;
        j->at = j->have;
    }
    if (j->id) sl_stream_have(j->id, j->have);
    return true;
}
static bool dlc_sink(void *ctx, const char *data, size_t n)
{
    struct dlc_job *j = ctx;
    pthread_mutex_lock(&j->lock);
    bool ok = j->fd >= 0 && dlc_take(j, data, n);
    pthread_mutex_unlock(&j->lock);
    if (ok)
    {
        int keep = -1;
        long long upto = 0;
        bool is_stream = false;
        pthread_mutex_lock(&j->lock);
        if (j->fd >= 0 && j->have - j->synced >= (j->id ? (1LL << 20) : (256LL << 10)))
        {
            keep = dup(j->fd);
            upto = j->have;
            is_stream = j->id != 0;
            if (keep >= 0) j->synced = upto;
        }
        pthread_mutex_unlock(&j->lock);
        if (keep >= 0)
        {
            (void)fdatasync(keep);
#ifdef __linux__
            /* Keep live-streaming songs (j->id != 0) in page cache for the reader;
             * drop background sync downloads so 100+ GB libraries don't evict UI caches. */
            if (!is_stream)
                (void)posix_fadvise(keep, 0, (off_t)upto, POSIX_FADV_DONTNEED);
#endif
            close(keep);
        }
    }
    return ok;
}
static int dlc_ask(struct dlc_job *j)
{
    memset(&j->r, 0, sizeof j->r);
    j->r.method = "GET"; j->r.url = j->url; j->r.ua = j->ua; j->r.timeout_ms = 30000;
    j->r.stop = &j->stop; j->r.sink = dlc_sink; j->r.ctx = j;
    if (j->id) j->r.stall_ms = DLC_STALL_MS;
    int n = snprintf(j->headers, sizeof j->headers, "%s", j->extra);
    long long from = !j->id || j->asked ? j->have : j->have > DLC_BACK ? j->have - DLC_BACK : 0;
    j->asked = true;
    if (from) snprintf(j->headers + n, sizeof j->headers - (size_t)n, "Range: bytes=%lld-\r\n", from);
    j->r.headers = j->headers[0] ? j->headers : NULL;
    /* Never strip credential redirect/downgrade protection for query-string-authenticated streams! */
    j->r.any_host = j->any_host;
    j->r.public_only = j->public_only;
    j->r.allow_tailscale = j->allow_tailscale;
    j->r.has_creds = j->has_creds;
    j->r.not_self = j->not_self;
    j->started = false;
    return sl_net_http_req(&j->r);
}
/* a song, asked for until it is whole or a minute brought nothing: 200, or what it ended with */
static int dlc_song(struct dlc_job *j)
{
    uint32_t news = net_ms();
    long long short_at = -1;
    for (int tries = 0; ; tries++)
    {
        long long was = j->have;
        int status = dlc_ask(j);
        if (j->stop || j->write_err || j->changed || j->r.cert_bad || j->r.self) return -1;
        if (j->text) return 404;          /* a server's "not found" with a 200 */
        if (status == 200 || status == 206)
        {
            if (j->total >= 0 ? j->have == j->total : j->have > 0 && (j->have >= j->least || j->have == short_at)) return 200;
            if (j->total < 0) short_at = j->have;   /* shorter than it can be: whole only if it ends there again */
        }
        else if (status == 416 && j->have)
        {
            long long of = j->r.range_of >= 0 ? j->r.range_of : j->total;
            if (of < 0 || of == j->have) return 200;             /* it was whole already */
            pthread_mutex_lock(&j->lock);
            bool ok = j->fd >= 0 && dlc_again(j);
            pthread_mutex_unlock(&j->lock);
            if (!ok) return -1;
        }
        else if (status >= 300 && status < 500 && status != 408 && status != 429) return status;
        if (j->have > was) { news = net_ms(); tries = 0; }
        if (net_ms() - news >= DLC_TRY_MS) return status >= 500 || status == 408 || status == 429 ? status : -1;
        sl_log("download: a song's rest is asked for again from %lld", j->have);   /* not from whom: logs go in reports */
        for (int i = 0; i < 10 * (tries < 4 ? tries + 1 : 5) && !j->stop; i++) usleep(100000);
        if (j->stop) return -1;
    }
}
static void *dlc_run(void *arg)
{
    struct dlc_job *j = arg;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    if (!j->id)
    {
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#ifdef SYS_ioprio_set
        (void)syscall(SYS_ioprio_set, 1, 0, (3 << 13)); /* IOPRIO_CLASS_IDLE for CFQ */
#endif
    }
#endif
    int status;
    if (j->id) status = dlc_song(j);
    else
    {
        long long had = j->have;
        status = dlc_ask(j);
        if (status == 416 && had) status = 200;                  /* the part was whole already */
        if (j->write_err || (status == 206 && !had)) status = -1;
    }
    j->cert_bad = j->r.cert_bad;
    if (j->cert_bad) sl_log("download: the server could not prove who it is; nothing was asked of it");
    memset(j->url, 0, sizeof j->url);   /* it held the token */
    if (!j->why[0]) snprintf(j->why, sizeof j->why, "%s", j->r.why);
    /* on the card before it takes its own name: a power cut would leave holes in a song that looks whole */
    pthread_mutex_lock(&j->lock);
    int keep = (status == 200 || status == 206) && j->fd >= 0 ? dup(j->fd) : -1;
    pthread_mutex_unlock(&j->lock);
    if (keep >= 0) { fsync(keep); close(keep); }
    pthread_mutex_lock(&j->lock);
    if (j->fd >= 0) close(j->fd);
    j->fd = -1;
    j->status = status > 0 ? status : -1;
    j->done = true;
    bool left = j->left;
    pthread_mutex_unlock(&j->lock);
    if (left) dlc_free(j);
    dlc_count(-1);
    return NULL;
}
static bool dlc_start(struct sl_net_dl *d, const char *url, const char *ua, const char *path,
                      bool any_host, bool public_only, bool allow_tailscale, bool has_creds, const struct sl_net_song *w);
bool sl_net_dl_start_checked(struct sl_net_dl *d, const char *url, const char *ua, const char *path)
{
    bool own = !strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7);
#ifdef NET_DEMO
    own = !strncasecmp(url, "https://", 8) && sl_net_req_fake; /* the tests' fake server; else the fake download */
#endif
    if (!own) return sl_net_dl_start(d, url, ua, path);
    return dlc_start(d, url, ua, path, false, false, true, true, NULL);
}
bool sl_net_dl_start_follow(struct sl_net_dl *d, const char *url, const char *ua, const char *path)
{
    if (!net_follow_own(url)) return sl_net_dl_start(d, url, ua, path);
#if !defined(SIMULATOR) && !defined(SLOPPY_NET_TEST)
    bool pub = true;
#else
    bool pub = false;
#endif
    return dlc_start(d, url, ua, path, true, pub, false, false, NULL);
}
bool sl_net_dl_start_song(struct sl_net_dl *d, const char *url, const char *ua, const char *path, const struct sl_net_song *w)
{
    bool https = !strncasecmp(url, "https://", 8);
#ifdef NET_DEMO
    bool own = sl_net_follow_real || (https && sl_net_req_fake);
#else
    bool own = true;
    (void)https;
#endif
    if (own) return dlc_start(d, url, ua, path, w->any_host, false, w->allow_tailscale, w->has_creds, w);
    bool ok = sl_net_dl_start(d, url, ua, path);
    d->stream = w->id;                    /* told of its bytes at each poll */
    return ok;
}
void sl_net_dl_why(const struct sl_net_dl *d, char *out, size_t cap)
{
    net_why(d->report, d->status, out, cap);
}
static bool dlc_start(struct sl_net_dl *d, const char *url, const char *ua, const char *path,
                      bool any_host, bool public_only, bool allow_tailscale, bool has_creds, const struct sl_net_song *w)
{
    memset(d, 0, sizeof *d);
    d->fd = -1;
    snprintf(d->path, sizeof d->path, "%s", path);
    if (!dlc_count(1)) return false;
    struct dlc_job *j = calloc(1, sizeof *j);
    struct stat st;
    if (!j) { dlc_count(-1); return false; }
    j->fd = -1;
    j->any_host = any_host;
    j->public_only = public_only;
    j->allow_tailscale = allow_tailscale;
    j->has_creds = has_creds;
    j->total = -1;
    bool ok = snprintf(j->url, sizeof j->url, "%s", url) < (int)sizeof j->url;
    snprintf(j->ua, sizeof j->ua, "%s", ua ? ua : "GabagoolOS");
    if (ok && w)
    {
        j->id = w->id;
        j->least = w->least;
        j->not_self = w->not_self;
        ok = snprintf(j->extra, sizeof j->extra, "%s", w->headers ? w->headers : "") < (int)sizeof j->extra;
    }
    if (ok) j->fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (j->fd < 0 && errno == ENOSPC) d->full = true;
    ok = ok && j->fd >= 0 && !fstat(j->fd, &st);
    if (ok)
    {
        j->have = st.st_size;
        j->synced = j->have;
        if (j->id)
        {
            j->total = sl_stream_known(j->id);
            if (j->have) sl_stream_have(j->id, j->have);
        }
        pthread_mutex_init(&j->lock, NULL);
        pthread_t th;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 256 * 1024);   /* the TLS handshake's own */
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        ok = pthread_create(&th, &a, dlc_run, j) == 0;
        pthread_attr_destroy(&a);
        if (!ok) pthread_mutex_destroy(&j->lock);
    }
    if (!ok) { if (j->fd >= 0) close(j->fd); free(j); dlc_count(-1); return false; }
    d->job = j;
    d->pid = 1;                           /* "running", as for wget */
    return true;
}
static int dlc_end(struct sl_net_dl *d, bool stop)
{
    struct dlc_job *j = d->job;
    if (stop) j->stop = true;
    pthread_mutex_lock(&j->lock);         /* a write to the card at most */
    bool done = j->done;
    if (!done && !stop) { pthread_mutex_unlock(&j->lock); return 0; }
    if (!done)
    {
        if (j->fd >= 0) close(j->fd);     /* nothing more is written; the thread ends by itself */
        j->fd = -1;
        j->left = true;
    }
    pthread_mutex_unlock(&j->lock);
    int status = stop ? -1 : j->status;
    d->job = NULL;
    d->pid = 0;
    d->status = status;
    if (!done) return status;             /* the job is its thread's now */
    d->full = j->full;
    d->changed = j->changed;
    if (status != 200 && status != 206) snprintf(d->report, sizeof d->report, "%s", j->why);
    dlc_free(j);
    return status;
}
/* 0 still coming, else the HTTP status of the end (200 or 206 whole, -1 none) */
int sl_net_dl_poll(struct sl_net_dl *d)
{
    if (d->job) return dlc_end(d, false);
    if (d->pid <= 0) return d->status ? d->status : -1;
    struct stat st;
    if (d->stream && !stat(d->path, &st)) sl_stream_have(d->stream, (long long)st.st_size);
#ifdef NET_DEMO
    long long have = stat(d->path, &st) ? 0 : (long long)st.st_size;
    int r = sl_net_dl_fake ? sl_net_dl_fake(d->url, d->path, have) : -1;
    if (r == 0) return 0;
    d->pid = 0;
    d->status = r;
    return r;
#else
    char buf[512];
    for (;;)
    {
        ssize_t r = read(d->fd, buf, sizeof buf);
        if (r <= 0) break;
        size_t take = (size_t)r < sizeof d->report - 1 - d->n ? (size_t)r : sizeof d->report - 1 - d->n;
        memcpy(d->report + d->n, buf, take);
        d->n += take;
        d->report[d->n] = '\0';
    }
    int ws;
    pid_t w = waitpid(d->pid, &ws, WNOHANG);
    if (w == 0) return 0;
    d->pid = 0;
    close(d->fd);
    d->fd = -1;
    int status = 0;
    for (const char *h = strstr(d->report, "HTTP/1."); h; h = strstr(h + 1, "HTTP/1.")) status = atoi(h + 9);
    bool ok = w > 0 && WIFEXITED(ws) && WEXITSTATUS(ws) == 0;
    /* wget said nothing but ended well: a part that was whole already (416 is "nothing left") */
    if (ok && !status) status = 200;
    if (!ok && (status == 200 || status == 206)) status = -1;   /* cut off half way */
    if (!status && strstr(d->report, "server returned error")) status = 500;
    d->status = status ? status : -1;
    return d->status;
#endif
}
void sl_net_dl_stop(struct sl_net_dl *d)
{
    if (d->job) { dlc_end(d, true); return; }
#ifdef NET_DEMO
    d->pid = 0;
#else
    if (d->pid > 0) net_reap(&d->pid);
    if (d->fd >= 0) close(d->fd);
    d->fd = -1;
#endif
    d->status = -1;
}

/* ---- one request of any method, read by us (sloppy_net.h) */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0                    /* macOS: SO_NOSIGPIPE on the socket instead */
#endif
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
int (*sl_net_req_fake)(struct sl_net_req *r);
#endif
struct nr_conn { int s; void *ssl; };
static int nr_send(struct nr_conn *c, const char *b, size_t n)
{
    while (n)
    {
        ssize_t w;
#ifndef NET_DEMO
        if (c->ssl) w = tls.write(c->ssl, b, (int)(n > 16384 ? 16384 : n));
        else
#endif
            w = send(c->s, b, n, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        b += w;
        n -= (size_t)w;
    }
    return 0;
}
/* bytes, 0 at the end, -1 broken, -2 nothing for a second (the socket's timeout) */
static ssize_t nr_recv(struct nr_conn *c, char *b, size_t n)
{
    for (;;)
    {
#ifndef NET_DEMO
        if (c->ssl)
        {
            int r = tls.read(c->ssl, b, (int)n);
            if (r > 0) return r;
            int e = tls.get_error ? tls.get_error(c->ssl, r) : 5;
            if (e == 6) return 0;                         /* SSL_ERROR_ZERO_RETURN: closed cleanly */
            if (e == 2 || (e == 5 && (errno == EAGAIN || errno == EWOULDBLOCK))) return -2;
            if (e == 5 && errno == EINTR) continue;
            return r == 0 ? 0 : -1;
        }
#endif
        ssize_t r = recv(c->s, b, n, 0);
        if (r >= 0) return r;
        if (errno == EINTR) continue;
        return errno == EAGAIN || errno == EWOULDBLOCK ? -2 : -1;
    }
}
static void nr_close(struct nr_conn *c)
{
#ifndef NET_DEMO
    if (c->ssl) tls.ssl_free(c->ssl);
#endif
    c->ssl = NULL;
    if (c->s >= 0) close(c->s);
    c->s = -1;
}
/* "Wed, 28 Oct 2026 20:59:18 GMT" -> Unix seconds, 0 when it is not that */
static long long nr_date(const char *v)
{
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char m[4];
    int d, y, hh, mm, ss;
    const char *c = strchr(v, ',');
    if (!c || sscanf(c + 1, "%d %3s %d %d:%d:%d", &d, m, &y, &hh, &mm, &ss) != 6 || y < 1970) return 0;
    const char *at = strstr(mon, m);
    if (!at || (at - mon) % 3) return 0;
    int mo = (int)(at - mon) / 3;
    /* days since 1970 (no timegm on every C library) */
    static const int cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    long long days = (long long)(y - 1970) * 365 + (y - 1969) / 4 - (y - 1901) / 100 + (y - 1601) / 400 + cum[mo] + d - 1;
    if (mo > 1 && ((y % 4 == 0 && y % 100) || y % 400 == 0)) days++;
    return days * 86400 + hh * 3600 + mm * 60 + ss;
}
/* the body as it comes: whole, by Content-Length, or chunked */
struct nr_body { bool chunked, in_trailer, refused; long long left, want; int crlf; char sz[20]; int szn; };
static bool nr_body_feed(struct sl_net_req *r, struct nr_body *b, const char *d, size_t n, bool *done)
{
    if (!b->chunked)
    {
        if (b->want >= 0 && (long long)n > b->left) n = (size_t)b->left;
        if (b->want >= 0) { b->left -= (long long)n; if (!b->left) *done = true; }
        if (n && r->sink && !r->sink(r->ctx, d, n)) { b->refused = true; return false; }
        return true;
    }
    while (n)
    {
        if (b->left > 0)
        {
            size_t k = (long long)n < b->left ? n : (size_t)b->left;
            if (r->sink && !r->sink(r->ctx, d, k)) { b->refused = true; return false; }
            d += k; n -= k; b->left -= (long long)k;
            if (!b->left) b->crlf = 2;
            continue;
        }
        char ch = *d++;
        n--;
        if (b->crlf) { if (ch == '\n') b->crlf = 0; continue; }   /* the line end after a chunk */
        if (b->in_trailer) { if (ch == '\n') { if (b->szn == 0) { *done = true; return true; } b->szn = 0; } else if (ch != '\r') b->szn++; continue; }
        if (ch == '\r') continue;
        if (ch != '\n') { if (b->szn + 1 < (int)sizeof b->sz) b->sz[b->szn++] = ch; continue; }
        b->sz[b->szn] = '\0';
        b->szn = 0;
        long long size = strtoll(b->sz, NULL, 16);
        if (size < 0) return false;
        if (!size) { b->in_trailer = true; continue; }
        b->left = size;
    }
    return true;
}
static bool nr_ours(int family, const void *addr, size_t n)
{
    struct ifaddrs *list, *i;
    bool any = false;
    if (getifaddrs(&list)) return false;
    for (i = list; i && !any; i = i->ifa_next)
        if (i->ifa_addr && i->ifa_addr->sa_family == family)
            any = !memcmp(family == AF_INET ? (void *)&((struct sockaddr_in *)i->ifa_addr)->sin_addr :
                                              (void *)&((struct sockaddr_in6 *)i->ifa_addr)->sin6_addr, addr, n);
    freeifaddrs(list);
    return any;
}
/* an address of the player itself: a phone's link may not lead back here */
static bool nr_self(const struct sockaddr *a)
{
    if (a->sa_family == AF_INET)
    {
        uint32_t v = ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr);
        return v >> 24 == 127 || v >> 24 == 0 || nr_ours(AF_INET, &((const struct sockaddr_in *)a)->sin_addr, 4);
    }
    if (a->sa_family != AF_INET6) return true;
    const struct in6_addr *v = &((const struct sockaddr_in6 *)a)->sin6_addr;
    if (IN6_IS_ADDR_V4MAPPED(v)) return v->s6_addr[12] == 127 || v->s6_addr[12] == 0 || nr_ours(AF_INET, &v->s6_addr[12], 4);
    return IN6_IS_ADDR_LOOPBACK(v) || IN6_IS_ADDR_UNSPECIFIED(v) || nr_ours(AF_INET6, v, 16);
}
/* out on the internet: not the player itself, the home network, a provider's inside, a test range,
 * many at once, or an IPv4 one of those written as IPv6 */
static bool nr_public4(const uint8_t *b)
{
    return b[0] != 0 && b[0] != 10 && b[0] != 127 && b[0] < 224 && !(b[0] == 100 && (b[1] & 0xc0) == 64) &&
           !(b[0] == 169 && b[1] == 254) && !(b[0] == 172 && (b[1] & 0xf0) == 16) && !(b[0] == 192 && b[1] == 168) &&
           !(b[0] == 192 && b[1] == 0 && (b[2] == 0 || b[2] == 2)) && !(b[0] == 198 && (b[1] & 0xfe) == 18) &&
           !(b[0] == 198 && b[1] == 51 && b[2] == 100) && !(b[0] == 203 && b[1] == 0 && b[2] == 113);
}
static bool nr_valid_host_port(const char *host, const char *port)
{
    if (!host || !host[0] || !port || !port[0]) return false;
    for (const char *p = host; *p; p++)
    {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || c == '.' || c == '-' || c == ':' || c == '_')) return false;
    }
    unsigned long pv = 0;
    for (const char *p = port; *p; p++)
    {
        if (!isdigit((unsigned char)*p)) return false;
        pv = pv * 10u + (unsigned long)(*p - '0');
        if (pv > 65535u) return false;
    }
    return pv >= 1u && pv <= 65535u;
}
static bool nr_public(const struct sockaddr *a)
{
    if (a->sa_family == AF_INET) return nr_public4((const uint8_t *)&((const struct sockaddr_in *)a)->sin_addr);
    if (a->sa_family != AF_INET6) return false;
    const uint8_t *b = (const uint8_t *)&((const struct sockaddr_in6 *)a)->sin6_addr;
    static const uint8_t nat64[12] = { 0, 0x64, 0xff, 0x9b };
    if (!memcmp(b, nat64, 12)) return nr_public4(b + 12);
    if (b[0] == 0x20 && b[1] == 0x02) return nr_public4(b + 2);      /* 6to4 */
    return (b[0] & 0xe0) == 0x20 && !(b[0] == 0x20 && b[1] == 0x01 && b[2] < 2);   /* 2000::/3 without Teredo and the like */
}
bool sl_net_ip_public(const char *ip)
{
    struct sockaddr_in a = { .sin_family = AF_INET };
    struct sockaddr_in6 b = { .sin6_family = AF_INET6 };
    if (inet_pton(AF_INET, ip, &a.sin_addr) == 1) return nr_public((struct sockaddr *)&a);
    return inet_pton(AF_INET6, ip, &b.sin6_addr) == 1 && nr_public((struct sockaddr *)&b);
}

/* ---- Tailscale userspace-networking status & HTTP CONNECT proxy routing ---- */
static pthread_mutex_t ts_net_lock = PTHREAD_MUTEX_INITIALIZER;
static struct sl_ts_status ts_net_cache;
static uint32_t ts_net_cache_ms;
static bool ts_net_cache_valid;
static uint32_t ts_fallback_log_ms;

static const char *ts_status_path(void)
{
#if defined(SLOPPY_NET_TEST) || defined(SIMULATOR)
    const char *env = getenv("SL_TS_STATUS_FILE");
    return (env && env[0]) ? env : NULL;
#elif defined(FIIO_M6_LINUX)
    return "/run/wifi/res/ts-status";
#else
    return "/data/local/gabagool/wifi-ipc/res/ts-status";
#endif
}

static bool ts_parse_status(const char *text, struct sl_ts_status *out)
{
    memset(out, 0, sizeof *out);
    snprintf(out->state, sizeof out->state, "Stopped");
    snprintf(out->proxy, sizeof out->proxy, "127.0.0.1:1055");
    if (!text || !text[0]) return false;
    bool any = false;
    const char *p = text;
    while (*p)
    {
        size_t len = strcspn(p, "\r\n");
        char line[512];
        size_t copy = len < sizeof line - 1 ? len : sizeof line - 1;
        memcpy(line, p, copy);
        line[copy] = '\0';
        p += len;
        while (*p == '\r' || *p == '\n') p++;

        if (!strncmp(line, "installed=", 10)) { out->installed = atoi(line + 10) != 0; any = true; }
        else if (!strncmp(line, "enabled=", 8)) { out->enabled = atoi(line + 8) != 0; any = true; }
        else if (!strncmp(line, "running=", 8)) { out->running = atoi(line + 8) != 0; any = true; }
        else if (!strncmp(line, "online=", 7)) { out->online = atoi(line + 7) != 0; any = true; }
        else if (!strncmp(line, "state=", 6)) { snprintf(out->state, sizeof out->state, "%s", line + 6); any = true; }
        else if (!strncmp(line, "proxy=", 6)) { if (line[6]) snprintf(out->proxy, sizeof out->proxy, "%s", line + 6); }
        else if (!strncmp(line, "hostname=", 9)) snprintf(out->hostname, sizeof out->hostname, "%s", line + 9);
        else if (!strncmp(line, "dns=", 4)) snprintf(out->dns, sizeof out->dns, "%s", line + 4);
        else if (!strncmp(line, "ip=", 3)) snprintf(out->ip, sizeof out->ip, "%s", line + 3);
        else if (!strncmp(line, "auth_url=", 9)) snprintf(out->auth_url, sizeof out->auth_url, "%s", line + 9);
        else if (!strncmp(line, "peer=", 5) && out->n_peers < SL_TS_MAX_PEERS)
        {
            char *s = line + 5;
            char *f_host = s;
            char *f_dns = strchr(f_host, '\t');
            if (!f_dns) continue;
            *f_dns++ = '\0';
            char *f_ip = strchr(f_dns, '\t');
            if (!f_ip) continue;
            *f_ip++ = '\0';
            char *f_on = strchr(f_ip, '\t');
            if (f_on) *f_on++ = '\0';
            struct sl_ts_peer *pr = &out->peers[out->n_peers++];
            memset(pr, 0, sizeof *pr);
            snprintf(pr->host, sizeof pr->host, "%s", f_host);
            snprintf(pr->dns, sizeof pr->dns, "%s", f_dns);
            snprintf(pr->ip, sizeof pr->ip, "%s", f_ip);
            pr->online = f_on && atoi(f_on) != 0;
        }
    }
    return any;
}

static void ts_cache_store(const struct sl_ts_status *st)
{
    pthread_mutex_lock(&ts_net_lock);
    ts_net_cache = *st;
    ts_net_cache_ms = net_ms();
    ts_net_cache_valid = true;
    pthread_mutex_unlock(&ts_net_lock);
}

static bool ts_read_status_file(struct sl_ts_status *out)
{
    const char *path = ts_status_path();
    if (!path) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    return ts_parse_status(buf, out);
}

bool sl_net_ts_status(struct sl_ts_status *out, bool refresh)
{
    uint32_t now = net_ms();
    if (!refresh)
    {
        pthread_mutex_lock(&ts_net_lock);
        if (ts_net_cache_valid && (uint32_t)(now - ts_net_cache_ms) < 2000u)
        {
            if (out) *out = ts_net_cache;
            pthread_mutex_unlock(&ts_net_lock);
            return true;
        }
        pthread_mutex_unlock(&ts_net_lock);
    }
    struct sl_ts_status st;
    memset(&st, 0, sizeof st);
    snprintf(st.state, sizeof st.state, "Stopped");
    snprintf(st.proxy, sizeof st.proxy, "127.0.0.1:1055");
    bool ok = false;
#if defined(FIIO_M6_LINUX) && !defined(NET_DEMO)
    if (refresh)
    {
        char reply[8192];
        if (wpa(reply, sizeof reply, "ts_status", NULL, NULL, NULL) == 0)
            ok = ts_parse_status(reply, &st);
    }
#endif
    if (!ok) ok = ts_read_status_file(&st);
    if (ok) ts_cache_store(&st);
    if (out) *out = st;
    return ok;
}

static bool ts_broker_op(const char *op, const char *a4)
{
#if defined(FIIO_M6_LINUX) && !defined(NET_DEMO)
    char reply[8192];
    if (wpa(reply, sizeof reply, op, NULL, NULL, a4) != 0) return false;
    if (!strncmp(reply, "FAIL", 4)) return false;
    struct sl_ts_status st;
    if (ts_parse_status(reply, &st)) ts_cache_store(&st);
    return true;
#else
    (void)op; (void)a4;
    return false;
#endif
}

bool sl_net_ts_enable(bool on) { return ts_broker_op(on ? "ts_enable" : "ts_disable", NULL); }
bool sl_net_ts_login(void) { return ts_broker_op("ts_login", NULL); }
bool sl_net_ts_authkey(const char *key)
{
    if (!key || !key[0] || strlen(key) > 256) return false;
    return ts_broker_op("ts_authkey", key);
}
bool sl_net_ts_logout(void) { return ts_broker_op("ts_logout", NULL); }

static bool ts_host_needs_proxy(const char *host)
{
    if (!host || !host[0]) return false;
    size_t n = strlen(host);
    while (n > 0 && host[n - 1] == '.') n--;
    if (n > 7 && !strncasecmp(host + n - 7, ".ts.net", 7)) return true;
    unsigned a, b, c2, d;
    char more;
    if (sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c2, &d, &more) == 4 &&
        a == 100 && b >= 64 && b < 128 && c2 <= 255 && d <= 255)
        return true;
    return false;
}

bool sl_net_ts_peer_for_local(const char *local_host, char *ts_dns_out, size_t cap)
{
    if (!mdns_is_local(local_host) || !ts_dns_out || cap < 2) return false;
    const char *dot = strchr(local_host, '.');
    if (!dot || dot == local_host) return false;
    size_t l = (size_t)(dot - local_host);
    if (l >= 64) return false;
    char label[64];
    memcpy(label, local_host, l);
    label[l] = '\0';

    struct sl_ts_status st;
    if (!sl_net_ts_status(&st, false) || !st.running || strcmp(st.state, "Running") != 0 || !st.proxy[0])
        return false;

    const struct sl_ts_peer *best = NULL;
    for (int i = 0; i < st.n_peers; i++)
    {
        const struct sl_ts_peer *pr = &st.peers[i];
        if (!pr->dns[0]) continue;
        bool match = (pr->host[0] && !strcasecmp(pr->host, label)) ||
                     (!strncasecmp(pr->dns, label, l) && pr->dns[l] == '.');
        if (!match) continue;
        if (pr->online) { best = pr; break; }
        if (!best) best = pr;
    }
    if (!best) return false;
    snprintf(ts_dns_out, cap, "%s", best->dns);
    return true;
}

static int nr_connect_http_proxy(const char *proxy_hp, const char *target_host, const char *target_port, struct sl_net_req *r)
{
    char phost[128], pport[16] = "1055";
    snprintf(phost, sizeof phost, "%s", proxy_hp);
    char *col = strrchr(phost, ':');
    if (col && !strchr(phost, ']')) { *col = '\0'; snprintf(pport, sizeof pport, "%s", col + 1); }
    if (!phost[0] || !pport[0]) return -1;

    struct addrinfo hints, *ai = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(phost, pport, &hints, &ai) != 0 || !ai) return -1;
    int s = socket(ai->ai_family, SOCK_STREAM, 0);
    if (s < 0) { freeaddrinfo(ai); return -1; }
    fcntl(s, F_SETFD, FD_CLOEXEC);
    fcntl(s, F_SETFL, O_NONBLOCK);
    int rc = connect(s, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    struct pollfd pw = { s, POLLOUT, 0 };
    int err = 0, ready = 0;
    socklen_t el = sizeof err;
    for (int t = 0; rc < 0 && (errno == EINPROGRESS || errno == EINTR) && t < 10 && !ready && !(r->stop && *r->stop); t++)
        ready = poll(&pw, 1, 500) == 1;
    if (rc < 0 && (!ready || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) || err)) { close(s); return -1; }

    char req[512];
    int rn = snprintf(req, sizeof req, "CONNECT %s:%s HTTP/1.1\r\nHost: %s:%s\r\n\r\n",
                      target_host, target_port, target_host, target_port);
    if (rn <= 0 || rn >= (int)sizeof req) { close(s); return -1; }
    size_t sent = 0;
    uint32_t deadline = net_ms() + 10000u;
    while (sent < (size_t)rn && !(r->stop && *r->stop))
    {
        if ((int32_t)(net_ms() - deadline) >= 0) { close(s); return -1; }
        struct pollfd pf = { s, POLLOUT, 0 };
        if (poll(&pf, 1, 250) <= 0) continue;
        ssize_t w = send(s, req + sent, (size_t)rn - sent, 0);
        if (w <= 0) { if (errno == EAGAIN || errno == EINTR) continue; close(s); return -1; }
        sent += (size_t)w;
    }
    char resp[2048];
    size_t got = 0;
    char *end = NULL;
    while (!end && got + 1 < sizeof resp && !(r->stop && *r->stop))
    {
        if ((int32_t)(net_ms() - deadline) >= 0) break;
        struct pollfd pf = { s, POLLIN, 0 };
        if (poll(&pf, 1, 250) <= 0) continue;
        ssize_t k = recv(s, resp + got, sizeof resp - 1 - got, 0);
        if (k <= 0) { if (k < 0 && (errno == EAGAIN || errno == EINTR)) continue; break; }
        got += (size_t)k;
        resp[got] = '\0';
        end = strstr(resp, "\r\n\r\n");
    }
    if (!end || strncmp(resp, "HTTP/1.", 7) != 0 || atoi(resp + 9) != 200)
    {
        close(s);
        return -1;
    }
    fcntl(s, F_SETFL, 0);
    struct timeval tv = { 1, 0 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct timeval tw = { 20, 0 };
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tw, sizeof tw);
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    return s;
}

static int nr_connect(const char *host, const char *port, struct sl_net_req *r)
{
    int s = -1;
    for (int attempt = 0; attempt < 2 && s < 0 && !(r->stop && *r->stop); attempt++)
    {
        struct addrinfo hints, *ai = NULL;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        bool from_cache = false;
        if (sl_net_resolve(host, port, &hints, &ai, r->stop, &from_cache) || !ai) return -1;
        /* IPv4 first: a network may hand out IPv6 addresses but route none. Each
         * address gets a few seconds, not all of them, while more are left to try */
        for (int pass = 0; pass < 2 && s < 0; pass++)
        for (struct addrinfo *a = ai; a && s < 0 && !(r->stop && *r->stop); a = a->ai_next)
        {
            if ((a->ai_family == AF_INET) != (pass == 0)) continue;
            if (r->not_self && nr_self(a->ai_addr)) { r->self = true; continue; }
            if (r->public_only && !nr_public(a->ai_addr)) continue;      /* the very address connected to: a name can't change its mind between */
            bool more = false;
            for (struct addrinfo *b = a->ai_next; b && !more; b = b->ai_next) more = (b->ai_family == AF_INET) == (pass == 0);
            int halves = more || pass == 0 ? 16 : 2 * (r->timeout_ms / 1000 + 1);   /* 8 s while others wait */
            s = socket(a->ai_family, SOCK_STREAM, 0);
            if (s < 0) continue;
            fcntl(s, F_SETFD, FD_CLOEXEC);
            fcntl(s, F_SETFL, O_NONBLOCK);
            int c = connect(s, a->ai_addr, a->ai_addrlen), err = 0, ready = 0;
            struct pollfd pw = { s, POLLOUT, 0 };
            socklen_t el = sizeof err;
            for (int t = 0; c < 0 && (errno == EINPROGRESS || errno == EINTR) && t < halves && !ready && !(r->stop && *r->stop); t++)
                ready = poll(&pw, 1, 500) == 1;
            if (c < 0 && (!ready || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) || err)) { close(s); s = -1; continue; }
            fcntl(s, F_SETFL, 0);
        }
        freeaddrinfo(ai);
        if (s < 0 && from_cache && attempt == 0) { mdns_cache_drop(host); continue; }
        break;
    }
    if (s < 0) return -1;
    struct timeval tv = { 1, 0 };         /* a second at a time: a stop is heard */
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct timeval tw = { 20, 0 };
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tw, sizeof tw);
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    return s;
}
/* The answer's head: GitHub's redirects carry 5.6 KB (a 4 KB CSP line) and a
 * Location of 900 letters to another host. */
#define NR_HEAD_MAX (16 * 1024)
static int nr_http_req(struct sl_net_req *r, char *hd, size_t hd_cap)
{
    r->date = 0;
    r->status = 0;
    r->https_failed = false;
    r->cert_bad = false;
    r->why[0] = r->type[0] = '\0';
    r->length = r->range_at = r->range_of = -1;
    r->self = false;
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
    if (sl_net_req_fake) return sl_net_req_fake(r);
#endif
#define NR_WHY(...) snprintf(r->why, sizeof r->why, __VA_ARGS__)
    char at[2048];
    if (snprintf(at, sizeof at, "%s", r->url) >= (int)sizeof at) { NR_WHY("the address is too long"); return -1; }
    char first_host[200] = "";
    for (int hop = 0; hop < 8; hop++)   /* a GitHub release takes three (old repo name, latest, the file's store): four left none to spare */
    {
        if (r->stop && *r->stop) { NR_WHY("stopped"); return -1; }
        /* Reject control bytes and spaces so neither HTTP request lines nor proxy CONNECT lines can be injected. */
        for (const char *p = at; *p; p++) if ((unsigned char)*p <= 32 || *p == 127) { NR_WHY("not a web address"); return -1; }
        bool secure = !strncasecmp(at, "https://", 8);
        if (!secure && (r->https_only || strncasecmp(at, "http://", 7))) { NR_WHY("not a%s web address", r->https_only ? " secure" : ""); return -1; }
        char host[200], port[8], hosthdr[210];
        snprintf(port, sizeof port, secure ? "443" : "80");
        const char *h = at + (secure ? 8 : 7), *slash = strchr(h, '/');
        size_t hl = slash ? (size_t)(slash - h) : strlen(h);
        if (!hl || hl >= sizeof host) { NR_WHY("no host in the address"); return -1; }
        memcpy(host, h, hl);
        host[hl] = '\0';
        snprintf(hosthdr, sizeof hosthdr, "%s", host);
        char *colon = strrchr(host, ':');
        if (colon && !strchr(colon, ']')) { snprintf(port, sizeof port, "%s", colon + 1); *colon = '\0'; }
        if (host[0] == '[') { memmove(host, host + 1, strlen(host)); char *e = strchr(host, ']'); if (e) *e = '\0'; }
        if (!nr_valid_host_port(host, port)) { NR_WHY("invalid host or port"); return -1; }
        /* the sign-in goes nowhere but where it was meant for */
        if (!first_host[0]) snprintf(first_host, sizeof first_host, "%s", host);
        /* a request that carries no sign-in may follow a redirect to another
         * host (a release's file is served from GitHub's storage) */
        else if (strcasecmp(first_host, host) && ((r->headers && r->headers[0]) || r->body || r->has_creds) && !r->any_host) { NR_WHY("a redirect to another host"); return 310; }
        const char *path = slash ? slash : "/";
        struct nr_conn c = { -1, NULL };
#ifdef NET_DEMO
        if (secure) { r->https_failed = true; NR_WHY("no OpenSSL here"); return -1; }
#else
        if (secure && !tls_load()) { r->https_failed = true; NR_WHY("no OpenSSL here"); return -1; }
#endif
        uint32_t t0 = net_ms();
        char eff_host[200], eff_hosthdr[210], ts_dns[128] = "";
        snprintf(eff_host, sizeof eff_host, "%s", host);
        snprintf(eff_hosthdr, sizeof eff_hosthdr, "%s", hosthdr);
        bool used_ts_fallback = false;
        /* Only explicitly opted-in user-configured servers on their configured host
         * may route through the local Tailscale HTTP CONNECT proxy (never public_only
         * fetches or cross-host redirects from untrusted third-party servers). */
        bool can_ts = r->allow_tailscale && !r->public_only && (hop == 0 || !strcasecmp(first_host, host));
        if (ts_host_needs_proxy(host))
        {
            if (r->public_only) { NR_WHY("private address refused"); return -1; }
            if (can_ts)
            {
                struct sl_ts_status tst;
                if (sl_net_ts_status(&tst, false) && tst.running && !strcmp(tst.state, "Running") && tst.proxy[0])
                {
                    if ((tst.ip[0] && !strcasecmp(host, tst.ip)) || (tst.dns[0] && !strcasecmp(host, tst.dns)))
                    { r->self = true; NR_WHY("%.60s is this player", host); return -1; }
                    c.s = nr_connect_http_proxy(tst.proxy, host, port, r);
                }
            }
            if (c.s < 0) c.s = nr_connect(host, port, r);
        }
        else if (can_ts && mdns_is_local(host) && sl_net_ts_peer_for_local(host, ts_dns, sizeof ts_dns))
        {
            struct sl_ts_status tst;
            bool have_tst = sl_net_ts_status(&tst, false) && tst.running && !strcmp(tst.state, "Running") && tst.proxy[0];
            if (have_tst && tst.dns[0] && !strcasecmp(ts_dns, tst.dns)) have_tst = false;
            if (have_tst && mdns_cache_is_miss(host))
            {
                c.s = nr_connect_http_proxy(tst.proxy, ts_dns, port, r);
                if (c.s >= 0) used_ts_fallback = true;
            }
            if (c.s < 0)
            {
                c.s = nr_connect(host, port, r);
                if (c.s < 0 && have_tst)
                {
                    mdns_cache_set_miss(host);
                    c.s = nr_connect_http_proxy(tst.proxy, ts_dns, port, r);
                    if (c.s >= 0) used_ts_fallback = true;
                }
            }
            if (used_ts_fallback)
            {
                snprintf(eff_host, sizeof eff_host, "%s", ts_dns);
                if (strcmp(port, secure ? "443" : "80") != 0)
                    snprintf(eff_hosthdr, sizeof eff_hosthdr, "%s:%s", ts_dns, port);
                else
                    snprintf(eff_hosthdr, sizeof eff_hosthdr, "%s", ts_dns);
                uint32_t now_log = net_ms();
                if (!ts_fallback_log_ms || (uint32_t)(now_log - ts_fallback_log_ms) >= 60000u)
                {
                    ts_fallback_log_ms = now_log | 1;
                    sl_log("tailscale: %s -> %s", host, ts_dns);
                }
            }
        }
        else
        {
            c.s = nr_connect(host, port, r);
        }
        if (r->trace) sl_log("%s: %s %s after %u ms", r->trace, eff_host, c.s < 0 ? "not reached (name or connection)" : "connected", (unsigned)(net_ms() - t0));
        if (c.s < 0) { NR_WHY(r->self ? "%.60s is this player" : "%.60s not reached (name or connection)", host); return -1; }
        r->self = false;
#ifndef NET_DEMO
        if (secure)
        {
            void *ssl = tls.ssl_new(tls.ctx);
            if (ssl && tls.set_fd(ssl, c.s) == 1)
            {
                tls.ctrl(ssl, 55, 0, eff_host);   /* SSL_set_tlsext_host_name */
                if (tls.set1_host) tls.set1_host(ssl, eff_host);   /* the certificate must be for this name */
                tls_apply_time_check(ssl);
                struct timeval tv = { 20, 0 };
                setsockopt(c.s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                if (tls.connect(ssl) == 1)
                {
                    if (r->any_cert || tls_peer_ok(ssl, eff_host)) c.ssl = ssl;
                    else { r->cert_bad = true; if (r->trace) sl_log("%s: %s could not prove who it is", r->trace, eff_host); }
                }
                struct timeval t1 = { 1, 0 };
                setsockopt(c.s, SOL_SOCKET, SO_RCVTIMEO, &t1, sizeof t1);
            }
            if (r->trace) sl_log("%s: TLS %s after %u ms", r->trace, c.ssl ? "up" : "did not start", (unsigned)(net_ms() - t0));
            if (!c.ssl)
            {
                if (r->cert_bad) NR_WHY("%.60s could not prove who it is", eff_host);
                else NR_WHY("TLS did not start with %.60s", eff_host);
                if (ssl) tls.ssl_free(ssl);
                nr_close(&c);
                r->https_failed = !r->cert_bad;
                return -1;
            }
        }
#endif
        size_t blen = r->body ? strlen(r->body) : 0;
        char head[2560];
        int n = snprintf(head, sizeof head, "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: application/json, */*\r\n"
                         "Accept-Encoding: identity\r\nConnection: close\r\n%s", r->method ? r->method : "GET", path, eff_hosthdr,
                         r->ua ? r->ua : "GabagoolOS", r->headers ? r->headers : "");
        if (r->body && n > 0 && n < (int)sizeof head)
            n += snprintf(head + n, sizeof head - (size_t)n, "Content-Type: %s\r\nContent-Length: %zu\r\n",
                          r->ctype ? r->ctype : "application/json", blen);
        if (n > 0 && n < (int)sizeof head) n += snprintf(head + n, sizeof head - (size_t)n, "\r\n");
        bool sent = n > 0 && n < (int)sizeof head && !nr_send(&c, head, (size_t)n) && (!blen || !nr_send(&c, r->body, blen));
        memset(head, 0, sizeof head);     /* it held the token */
        if (!sent) { if (r->trace) sl_log("%s: the request could not be sent", r->trace); NR_WHY("the request did not go to %.60s", host); nr_close(&c); return -1; }
        /* the head of the answer, then the body as it comes */
        char buf[4096];
        size_t got = 0;
        int quiet = 0, status = 0;
        ssize_t k = 0;
        char *end = NULL;
        while (!end)
        {
            if (r->stop && *r->stop) { NR_WHY("stopped"); nr_close(&c); return -1; }
            k = nr_recv(&c, hd + got, hd_cap - 1 - got);
            if (k == -2) { if (++quiet * 1000 >= r->timeout_ms) break; continue; }
            if (k <= 0) break;
            quiet = 0;
            got += (size_t)k;
            hd[got] = '\0';
            end = strstr(hd, "\r\n\r\n");
            if (!end && got + 1 >= hd_cap) break;
        }
        if (!end)
        {
            if (r->trace) sl_log("%s: no answer's head from %s after %u ms (%u bytes came)", r->trace, host, (unsigned)(net_ms() - t0), (unsigned)got);
            NR_WHY("no answer from %.60s in %u ms (%u bytes came)", host, (unsigned)(net_ms() - t0), (unsigned)got);
            nr_close(&c);
            return -1;
        }
        *end = '\0';
        size_t body_at = (size_t)(end + 4 - hd);
        status = !strncmp(hd, "HTTP/1.", 7) ? atoi(hd + 9) : 0;
        r->status = status;
        struct nr_body b;
        memset(&b, 0, sizeof b);
        b.want = -1;
        char loc[2048] = "";
        for (char *l = strstr(hd, "\r\n"); l; l = strstr(l + 2, "\r\n"))
        {
            const char *v = l + 2;
            if (!strncasecmp(v, "Content-Length:", 15)) b.want = b.left = atoll(v + 15);
            else if (!strncasecmp(v, "Transfer-Encoding:", 18) && strcasestr(v, "chunked") && strcasestr(v, "chunked") < (strstr(v, "\r\n") ? strstr(v, "\r\n") : v + strlen(v))) b.chunked = true;
            else if (!strncasecmp(v, "Date:", 5)) r->date = nr_date(v + 5);
            else if (!strncasecmp(v, "Content-Type:", 13)) { const char *t = v + 13 + strspn(v + 13, " "); snprintf(r->type, sizeof r->type, "%.*s", (int)strcspn(t, ";\r\n"), t); }
            else if (!strncasecmp(v, "Content-Range:", 14))
            {
                /* "bytes 100-199/500", "bytes 100-199/ *" and "bytes * /500" (without the blanks) */
                const char *t = v + 14 + strspn(v + 14, " ");
                if (!strncasecmp(t, "bytes", 5)) t += 5;
                t += strspn(t, " =");
                const char *of = memchr(t, '/', strcspn(t, "\r\n"));
                r->range_at = isdigit((unsigned char)*t) ? atoll(t) : -1;
                r->range_of = of && isdigit((unsigned char)of[1]) ? atoll(of + 1) : -1;
            }
            else if (!strncasecmp(v, "Location:", 9))
            {
                const char *s = v + 9;
                while (*s == ' ') s++;
                snprintf(loc, sizeof loc, "%.*s", (int)strcspn(s, "\r\n"), s);
            }
        }
        if (b.chunked) b.want = -1;
        r->length = b.want;
        if (r->trace) sl_log("%s: HTTP %d from %s after %u ms, %lld bytes to come", r->trace, status, host, (unsigned)(net_ms() - t0), (long long)b.want);
        if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && loc[0])
        {
            nr_close(&c);
            char next[2048];
            if (!strncasecmp(loc, "http://", 7) || !strncasecmp(loc, "https://", 8)) snprintf(next, sizeof next, "%s", loc);
            else if (loc[0] == '/') snprintf(next, sizeof next, "%.*s%s", (int)(h - at + hl), at, loc);
            else { NR_WHY("HTTP %d from %.60s, to an address it can't follow", status, host); return status; }
            /* out of https only with nothing to lose */
            if (secure && !r->any_host && strncasecmp(next, "https://", 8)) { NR_WHY("a redirect out of https"); return 310; }
            snprintf(at, sizeof at, "%s", next);
            continue;
        }
        bool done = !b.chunked && b.want == 0, ok = true;
        if (!done && got > body_at) ok = nr_body_feed(r, &b, hd + body_at, got - body_at, &done);
        quiet = 0;
        while (ok && !done)
        {
            if (r->stop && *r->stop) { NR_WHY("stopped"); nr_close(&c); return -1; }
            k = nr_recv(&c, buf, sizeof buf);
            if (k == -2) { if (++quiet * 1000 >= (r->stall_ms ? r->stall_ms : r->timeout_ms)) { ok = false; break; } continue; }
            if (k < 0) { ok = false; break; }
            if (k == 0) { if (b.chunked || b.want > 0) ok = false; break; }   /* the end, early or not */
            quiet = 0;
            ok = nr_body_feed(r, &b, buf, (size_t)k, &done);
        }
        nr_close(&c);
        if (r->trace && !ok) sl_log("%s: the body stopped after %u ms (%s)", r->trace, (unsigned)(net_ms() - t0), b.refused ? "not taken" : quiet ? "nothing more came" : "cut off");
        if (!ok && !b.refused) { NR_WHY("%.60s stopped sending after %u ms", host, (unsigned)(net_ms() - t0)); return -1; }   /* cut off; a sink that had enough is not an error */
        if (!status) NR_WHY("%.60s did not answer in HTTP", host);
        return status ? status : -1;
    }
    NR_WHY("more than seven redirects");
    return -1;
#undef NR_WHY
}
int sl_net_http_req(struct sl_net_req *r)
{
    char *hd = malloc(NR_HEAD_MAX);
    if (!hd) return -1;
    int status = nr_http_req(r, hd, NR_HEAD_MAX);
    free(hd);
    return status;
}

/* the first line of wget's report that says what went wrong */
static void scr_reason(const char *out, char *r, size_t n)
{
    snprintf(r, n, "no answer");
    for (const char *s = out; *s; )
    {
        size_t len = strcspn(s, "\n");
        if (len && strncmp(s, "note:", 5) && strncmp(s, "  ", 2))
        {
            snprintf(r, n, "%.*s", (int)(len < 80 ? len : 80), s);
            return;
        }
        s += len + (s[len] == '\n');
    }
}

/* what to say when nothing came back */
static const char *net_silent(int status, const char *words)
{
    return status == SL_NET_UNPROVEN ? "The server couldn't prove who it is, so nothing was sent." : words;
}

static void scr_validate(void)
{
    static char out[2048];
    char user[48] = "";
    uint32_t t0 = net_ms();
    int status = scr_http(SCR_API "validate-token", NULL, out, sizeof out);
    int result = status == 200 && sl_scrob_json_true(out, "valid") ? SL_SCROB_GOOD :
                 status == 200 || status == 401 ? SL_SCROB_BAD : SL_SCROB_NO_ANSWER;
    if (result == SL_SCROB_GOOD) sl_scrob_json_text(out, "user_name", user, sizeof user);
    if (result == SL_SCROB_NO_ANSWER) { char why[96]; scr_reason(out, why, sizeof why);
        scr_say("token check: no answer (HTTP %d, %s)", status, why); }
    else scr_say("token check: %s (HTTP %d, %u ms)", result == SL_SCROB_GOOD ? "valid" : "token invalid",
                 status, (unsigned)(net_ms() - t0));
    if (result != SL_SCROB_NO_ANSWER) sw.token_bad = result == SL_SCROB_BAD;
    if (result == SL_SCROB_GOOD) { sw.next_ms = net_ms(); sw.fail_said = false; }
    pthread_mutex_lock(&scr_lock);
    scr.st.test = result;
    snprintf(scr.st.user, sizeof scr.st.user, "%s", user);
    snprintf(scr.st.error, sizeof scr.st.error, "%s", result == SL_SCROB_BAD ? "ListenBrainz did not accept the token" :
             result == SL_SCROB_NO_ANSWER ? net_silent(status, "ListenBrainz did not answer") : "");
    scr.st.test_seq++;
    pthread_mutex_unlock(&scr_lock);
}

static void scr_playing_now(const struct sl_listen *l)
{
    static char body[2048], out[1024];
    if (!sl_scrob_json(body, sizeof body, "playing_now", l, 1)) return;
    uint32_t t0 = net_ms();
    int status = scr_http(SCR_API "submit-listens", body, out, sizeof out);
    scr_say("playing now sent (HTTP %d, %u ms)", status, (unsigned)(net_ms() - t0));
    if (status == 401) { sw.token_bad = true; scr_error("ListenBrainz did not accept the token", true); }
}

/* The oldest listens in one request. ListenBrainz refuses a whole request for
 * one bad listen, so after a 400 they go one at a time until it is dropped. */
static void scr_submit(void)
{
    static struct sl_listen l[SCR_BATCH];
    static char body[SCR_BATCH * 1200], out[2048];
    pthread_mutex_lock(&scr_files);
    int n = scr.hold ? 0 : scr_read(SCR_QUEUE, &sw.queued, l, sw.split ? 1 : SCR_BATCH);
    if (!n && !scr.hold) sw.queued = scr_count_lines(SCR_QUEUE);   /* nothing readable after all */
    pthread_mutex_unlock(&scr_files);
    if (!n) { sw.next_ms = net_ms() + 60000; return; }    /* a card that will not read: not in a loop */
    size_t len;
    while (!(len = sl_scrob_json(body, sizeof body, n > 1 ? "import" : "single", l, n)) && n > 1) n--;
    if (!len) n = 1;                       /* cannot happen: one listen always fits */
    uint32_t t0 = net_ms();
    int status = len ? scr_http(SCR_API "submit-listens", body, out, sizeof out) : 400;
    unsigned ms = (unsigned)(net_ms() - t0);
    int drop = 0;
    if (status >= 200 && status < 300)
    {
        drop = n;
        sw.failures = 0;
        if (sw.split) sw.split--;
        scr_say("batch sent: %d listen%s (HTTP %d, %u ms)", n, n == 1 ? "" : "s", status, ms);
        pthread_mutex_lock(&scr_lock);
        scr.st.sent += n;
        scr.st.last_sent = (uint32_t)time(NULL);
        scr.st.error[0] = '\0';
        pthread_mutex_unlock(&scr_lock);
        sw.fail_said = false;
    }
    else if (status == 401)
    {
        sw.token_bad = true;
        scr_say("token invalid (HTTP 401): sending stops until a new token is saved");
        scr_error("ListenBrainz did not accept the token", true);
    }
    else if (status == 400 && n > 1)
    {
        sw.split = n;
        scr_say("batch of %d refused (HTTP 400, %u ms): sending one at a time", n, ms);
    }
    else if (status == 400)
    {
        drop = 1;
        sw.split = 0;
        scr_say("listen refused (HTTP 400), dropped: %.40s - %.40s", l[0].artist, l[0].title);
    }
    else
    {
        /* no answer, a server error or too many requests: later, then less often */
        char why[96];
        scr_reason(out, why, sizeof why);
        sw.failures++;
        uint32_t wait = status == 429 ? 60 : sl_scrob_backoff(sw.failures);
        sw.next_ms = net_ms() + wait * 1000u;
        if (status > 0) scr_say("batch failed (HTTP %d, %u ms), backoff %u s", status, ms, (unsigned)wait);
        else scr_say("batch failed (%s), backoff %u s", why, (unsigned)wait);
        /* five in a row is over an hour of trying: say so once */
        bool tell = sw.failures >= 5 && !sw.fail_said;
        if (tell) sw.fail_said = true;
        scr_error(status > 0 ? "ListenBrainz is having trouble" : net_silent(status, "ListenBrainz did not answer"), tell);
    }
    if (drop)
    {
        pthread_mutex_lock(&scr_files);
        if (!scr.hold && !scr_drop(SCR_QUEUE, drop, &sw.queued))
        {
            scr_say("could not take sent listens off the queue");
            sw.next_ms = net_ms() + 60000;
        }
        pthread_mutex_unlock(&scr_files);
    }
}

/* ---- Last.fm: its own queue and session, the same worker */
static bool lfm_save_pending;            /* a sign-in came during USB mode: saved once it is over */
static bool lfm_keyed(void) { return sl_lastfm_key[0] && sl_lastfm_secret[0] && !sw.lfm_key_refused; }
static void lfm_set_auth(int state, const char *error, const char *url)
{
    pthread_mutex_lock(&scr_lock);
    scr.st.lfm_auth = state;
    if (error) snprintf(scr.st.lfm_error, sizeof scr.st.lfm_error, "%s", error);
    snprintf(scr.st.lfm_url, sizeof scr.st.lfm_url, "%s", url ? url : "");
    scr.st.lfm_auth_seq++;
    pthread_mutex_unlock(&scr_lock);
}
static void lfm_error(const char *e, bool tell)
{
    pthread_mutex_lock(&scr_lock);
    snprintf(scr.st.lfm_error, sizeof scr.st.lfm_error, "%s", e);
    if (tell) scr.st.lfm_fail_seq++;
    pthread_mutex_unlock(&scr_lock);
}
/* The keys file: "GBK1", then "lastfm\t<key>\t<secret>\n" scrambled by
 * the xorshift stream below (make-keys.py does the same). Read at each
 * load of the files until a key is in; with scr_files held. */
static void lfm_keys_load(void)
{
    static char key[64], secret[64];
    if (sl_lastfm_key[0] && sl_lastfm_secret[0] && !sw.lfm_key_refused) return;
    char p[256];
    unsigned char b[200];
    int fd = scr_path(p, sizeof p, SCR_KEYS) ? open(p, O_RDONLY) : -1;
    if (fd < 0) return;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    if (r < 8 || memcmp(b, "GBK1", 4)) { scr_say("keys file is not one, ignored"); return; }
    uint32_t x = 0x9e3779b9u;
    for (ssize_t i = 4; i < r; i++)
    {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        b[i] ^= (unsigned char)x;
    }
    b[r] = '\0';
    char *line = (char *)b + 4, *k, *sec;
    line[strcspn(line, "\r\n")] = '\0';
    if (!strncmp(line, "lastfm\t", 7) && (k = line + 7, sec = strchr(k, '\t')) && sec - k < (long)sizeof key
        && strlen(sec + 1) < sizeof secret && sec > k && sec[1])
    {
        *sec++ = '\0';
        snprintf(key, sizeof key, "%s", k);
        snprintf(secret, sizeof secret, "%s", sec);
        sl_lastfm_key = key; sl_lastfm_secret = secret;
        sw.lfm_key_refused = false;
        scr_say("Last.fm key loaded");
    }
    else scr_say("keys file has no Last.fm key, ignored");
    memset(b, 0, sizeof b);
}
/* the session on the card: its name, a tab, the key; with scr_files held */
static void lfm_session_load(void)
{
    char p[256], b[160] = "";
    sw.lfm_sk[0] = sw.lfm_name[0] = '\0';
    int fd = scr_path(p, sizeof p, SCR_LFM_SESSION) ? open(p, O_RDONLY) : -1;
    if (fd < 0) return;
    ssize_t r = read(fd, b, sizeof b - 1);
    close(fd);
    b[r > 0 ? r : 0] = '\0';
    char *tab = strchr(b, '\t');
    if (tab)
    {
        *tab = '\0';
        tab[1 + strcspn(tab + 1, " \t\r\n")] = '\0';
        if (strlen(tab + 1) > 8 && strlen(tab + 1) < sizeof sw.lfm_sk)
        {
            snprintf(sw.lfm_name, sizeof sw.lfm_name, "%s", b);
            snprintf(sw.lfm_sk, sizeof sw.lfm_sk, "%s", tab + 1);
        }
    }
    if (!sw.lfm_sk[0]) scr_say("Last.fm session file is not a session, ignored");
    memset(b, 0, sizeof b);
}
static bool lfm_session_write(void)
{
    char p[256], b[128];
    if (!scr_path(p, sizeof p, SCR_LFM_SESSION)) return false;
    if (!sw.lfm_sk[0]) { unlink(p); scr_keys_gone(SL_KEYS_LASTFM); return true; }
    int n = snprintf(b, sizeof b, "%s\t%s\n", sw.lfm_name, sw.lfm_sk);
    char tmp[260];                       /* written aside, then renamed: a power cut keeps the old one */
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    bool ok = fd >= 0 && write(fd, b, (size_t)n) == n && fsync(fd) == 0;
    if (fd >= 0 && close(fd)) ok = false;
    memset(b, 0, sizeof b);
    if (ok) ok = rename(tmp, p) == 0;
    if (!ok) unlink(tmp);
    return ok;
}
static void lfm_session_save(void)
{
    pthread_mutex_lock(&scr_files);
    if (scr.hold) lfm_save_pending = true;
    else { scr_say(lfm_session_write() ? "Last.fm session saved" : "could not save the Last.fm session"); lfm_save_pending = false; }
    pthread_mutex_unlock(&scr_files);
}
/* One signed call; *err gets Last.fm's error code (0 none). The form
 * carries the session or a password: it is wiped after. */
static int lfm_call(struct sl_lfm_param *p, int n, char *out, size_t cap, int *err)
{
    static char body[SL_LFM_BATCH * 1500 + 512];
    char sig[33];
    sl_lfm_sign(p, n, sl_lastfm_secret, sig);
    size_t len = sl_lfm_body(body, sizeof body, p, n, sig);
    *err = 0;
    if (!len) return 413;
    int status = scr_http_as(SL_LFM_API, body, out, cap, false);
    memset(body, 0, len);
    *err = sl_lfm_error(out);
    return status;
}
/* Last.fm let the session go (the owner took the player off the account):
 * said once, loudly; what waits keeps waiting for a new sign-in */
static void lfm_lost_now(void)
{
    if (!sw.lfm_lost) scr_say("Last.fm session refused (error 9): sending stops until a new sign-in, %d waiting", sw.lfm_queued);
    sw.lfm_lost = true;
    lfm_error("Last.fm signed this player out", true);
}
static void lfm_signed_in(const char *out, const char *how)
{
    char name[64] = "", sk[40] = "";
    sl_scrob_json_text(out, "name", name, sizeof name);
    sl_scrob_json_text(out, "key", sk, sizeof sk);
    if (strlen(sk) < 8) { lfm_set_auth(SL_LFM_AUTH_FAILED, "Last.fm sent no session", NULL); return; }
    snprintf(sw.lfm_name, sizeof sw.lfm_name, "%s", name);
    snprintf(sw.lfm_sk, sizeof sw.lfm_sk, "%s", sk);
    memset(sk, 0, sizeof sk);
    sw.lfm_lost = sw.lfm_fail_said = false;
    sw.lfm_failures = 0;
    sw.lfm_next_ms = net_ms();
    sw.lfm_token[0] = '\0';
    lfm_session_save();
    scr_say("Last.fm: signed in %s", how);
    lfm_error("", false);
    lfm_set_auth(SL_LFM_AUTH_OK, "", NULL);
}
/* a phone sign-in: a token, shown as a QR code the phone opens */
static void lfm_get_token(void)
{
    static char out[2048];
    struct sl_lfm_param p[] = { { "method", "auth.getToken" }, { "api_key", sl_lastfm_key } };
    int err, status = lfm_call(p, 2, out, sizeof out, &err);
    char tok[40] = "";
    if (status == 200 && !err && sl_scrob_json_text(out, "token", tok, sizeof tok) && strlen(tok) >= 8)
    {
        char url[160];
        snprintf(sw.lfm_token, sizeof sw.lfm_token, "%s", tok);
        sw.lfm_token_until = net_ms() + LFM_TOKEN_MS;
        sw.lfm_poll_ms = net_ms() + sl_lastfm_poll_ms;
        sl_lfm_auth_url(url, sizeof url, sl_lastfm_key, tok);
        scr_say("Last.fm: waiting for the phone sign-in");
        lfm_set_auth(SL_LFM_AUTH_WAIT, "", url);
        return;
    }
    if (err == SL_LFM_E_KEY || err == SL_LFM_E_SUSPENDED) sw.lfm_key_refused = true;
    scr_say("Last.fm: no sign-in token (HTTP %d, error %d)", status, err);
    lfm_set_auth(SL_LFM_AUTH_FAILED, sw.lfm_key_refused ? "Last.fm turned this player's key away" : net_silent(status, "Last.fm did not answer"), NULL);
}
/* has the phone let the player in yet */
static void lfm_poll_session(void)
{
    static char out[2048];
    struct sl_lfm_param p[] = { { "method", "auth.getSession" }, { "api_key", sl_lastfm_key }, { "token", sw.lfm_token } };
    int err, status = lfm_call(p, 3, out, sizeof out, &err);
    if (status == 200 && !err) { lfm_signed_in(out, "from a phone"); return; }
    bool waiting = err == SL_LFM_E_UNAUTHORISED_TOKEN || (!err && (status == 403 || status <= 0 || status >= 500));
    if (waiting && (int32_t)(net_ms() - sw.lfm_token_until) < 0) { sw.lfm_poll_ms = net_ms() + sl_lastfm_poll_ms; return; }
    sw.lfm_token[0] = '\0';
    scr_say("Last.fm: phone sign-in ended (HTTP %d, error %d)", status, err);
    lfm_set_auth(SL_LFM_AUTH_FAILED, waiting || err == SL_LFM_E_TOKEN_EXPIRED ? "The sign-in ran out of time" : "Last.fm did not answer", NULL);
}
static void lfm_password(const char *user, const char *pass)
{
    static char out[2048];
    struct sl_lfm_param p[] = { { "method", "auth.getMobileSession" }, { "api_key", sl_lastfm_key },
                                { "username", user }, { "password", pass } };
    int err, status = lfm_call(p, 4, out, sizeof out, &err);
    for (char *t = pass[0] ? strstr(out, pass) : NULL; t; t = strstr(t, pass)) memset(t, '*', strlen(pass));
    if (status == 200 && !err) { lfm_signed_in(out, "with a password"); return; }
    scr_say("Last.fm: password sign-in refused (HTTP %d, error %d)", status, err);
    lfm_set_auth(SL_LFM_AUTH_FAILED, err == SL_LFM_E_AUTH || (!err && status >= 400 && status < 500) ?
                 "Last.fm did not accept that name and password" : net_silent(status, "Last.fm did not answer"), NULL);
}
/* a listen's tags as parameters; num keeps its numbers */
static int lfm_track_params(struct sl_lfm_param *p, const struct sl_listen *l, int i, char num[3][16], bool when)
{
    int n = 0;
    char idx[8] = "";
    if (i >= 0) snprintf(idx, sizeof idx, "[%d]", i);
    snprintf(p[n].k, sizeof p[n].k, "artist%s", idx); p[n++].v = l->artist;
    snprintf(p[n].k, sizeof p[n].k, "track%s", idx); p[n++].v = l->title;
    if (when) { snprintf(num[0], 16, "%lu", (unsigned long)l->when); snprintf(p[n].k, sizeof p[n].k, "timestamp%s", idx); p[n++].v = num[0]; }
    if (l->album[0]) { snprintf(p[n].k, sizeof p[n].k, "album%s", idx); p[n++].v = l->album; }
    if (l->track > 0) { snprintf(num[1], 16, "%d", l->track); snprintf(p[n].k, sizeof p[n].k, "trackNumber%s", idx); p[n++].v = num[1]; }
    if (l->secs) { snprintf(num[2], 16, "%lu", (unsigned long)l->secs); snprintf(p[n].k, sizeof p[n].k, "duration%s", idx); p[n++].v = num[2]; }
    if (l->mbid[0]) { snprintf(p[n].k, sizeof p[n].k, "mbid%s", idx); p[n++].v = l->mbid; }
    return n;
}
static void lfm_playing_now(const struct sl_listen *l)
{
    static char out[2048];
    struct sl_lfm_param p[12] = { { "method", "track.updateNowPlaying" }, { "api_key", sl_lastfm_key }, { "sk", sw.lfm_sk } };
    char num[3][16];
    int n = 3 + lfm_track_params(p + 3, l, -1, num, false), err;
    uint32_t t0 = net_ms();
    int status = lfm_call(p, n, out, sizeof out, &err);
    scr_say("Last.fm playing now sent (HTTP %d, %u ms)", status, (unsigned)(net_ms() - t0));
    if (err == SL_LFM_E_SESSION || (!err && status == 403)) lfm_lost_now();
}
/* the oldest listens in one request; what Last.fm took or let go of
 * leaves the queue, the rest waits */
static void lfm_submit(void)
{
    static struct sl_listen l[SL_LFM_BATCH];
    static struct sl_lfm_param p[SL_LFM_PARAMS];
    static char num[SL_LFM_BATCH][3][16], out[32768];   /* Last.fm echoes every scrobble back: 20 can pass 16 KB */
    static int split;
    pthread_mutex_lock(&scr_files);
    int n = scr.hold ? 0 : scr_read(SCR_LFM_QUEUE, &sw.lfm_queued, l, split ? 1 : SL_LFM_BATCH);
    if (!n && !scr.hold) sw.lfm_queued = scr_count_lines(SCR_LFM_QUEUE);
    pthread_mutex_unlock(&scr_files);
    if (!n) { sw.lfm_next_ms = net_ms() + 60000; return; }
    int k = 0, err;
    p[k] = (struct sl_lfm_param){ "method", "track.scrobble" }; k++;
    p[k] = (struct sl_lfm_param){ "api_key", sl_lastfm_key }; k++;
    p[k] = (struct sl_lfm_param){ "sk", sw.lfm_sk }; k++;
    for (int i = 0; i < n; i++) k += lfm_track_params(p + k, &l[i], i, num[i], true);
    uint32_t t0 = net_ms();
    int status = lfm_call(p, k, out, sizeof out, &err);
    unsigned ms = (unsigned)(net_ms() - t0);
    int accepted = 0, ignored = 0, drop = 0;
    bool counted = status == 200 && !err && sl_lfm_counts(out, &accepted, &ignored);
    if (!counted && status == 200 && !err && strlen(out) >= sizeof out - 2)
    {
        counted = true;                  /* an answer longer than ours, its counts cut off: they went, don't send them twice */
        accepted = n;
    }
    if (counted)
    {
        drop = n;
        sw.lfm_failures = 0;
        sw.lfm_next_ms = net_ms();
        if (split) split--;
        scr_say("Last.fm: %d scrobbled, %d ignored (HTTP %d, %u ms)", accepted, ignored, status, ms);
        pthread_mutex_lock(&scr_lock);
        scr.st.lfm_sent += accepted;
        scr.st.lfm_last_sent = (uint32_t)time(NULL);
        scr.st.lfm_error[0] = '\0';
        pthread_mutex_unlock(&scr_lock);
        sw.lfm_fail_said = false;
    }
    else if (err == SL_LFM_E_SESSION || (!err && status == 403)) lfm_lost_now();
    else if (err == SL_LFM_E_KEY || err == SL_LFM_E_SUSPENDED)
    {
        sw.lfm_key_refused = true;
        scr_say("Last.fm refused the API key (error %d): Last.fm sending stops", err);
        lfm_error("Last.fm turned this player's key away", true);
    }
    else if (err == 6 && n > 1) { split = n; scr_say("Last.fm refused a batch of %d (error 6): one at a time", n); }
    else if (err == 6) { drop = 1; split = 0; scr_say("Last.fm refused a listen (error 6), dropped: %.40s - %.40s", l[0].artist, l[0].title); }
    else
    {
        sw.lfm_failures++;
        uint32_t wait = err == SL_LFM_E_RATE ? 300 : sl_scrob_backoff(sw.lfm_failures);
        sw.lfm_next_ms = net_ms() + wait * 1000u;
        scr_say("Last.fm batch failed (HTTP %d, error %d, %u ms), backoff %u s", status, err, ms, (unsigned)wait);
        bool tell = sw.lfm_failures >= 5 && !sw.lfm_fail_said;
        if (tell) sw.lfm_fail_said = true;
        lfm_error(status > 0 ? "Last.fm is having trouble" : net_silent(status, "Last.fm did not answer"), tell);
    }
    if (drop)
    {
        pthread_mutex_lock(&scr_files);
        if (!scr.hold && !scr_drop(SCR_LFM_QUEUE, drop, &sw.lfm_queued))
        {
            scr_say("could not take sent listens off the Last.fm queue");
            sw.lfm_next_ms = net_ms() + 60000;
        }
        pthread_mutex_unlock(&scr_files);
    }
}
static bool lfm_ready(void) { return lfm_keyed() && sw.lfm_sk[0] && !sw.lfm_lost; }

static void scr_kick_locked(void);
#include "sloppy_recall_net.inc"

/* ---- the worker */
static void scr_pass(void)
{
    struct sl_listen in[SCR_INBOX], now;
    char token[64];
    pthread_mutex_lock(&scr_lock);
    int n = scr.n_inbox;
    memcpy(in, scr.inbox, sizeof in[0] * (size_t)n);
    scr.n_inbox = 0;
    scr.writing = n;
    bool lb = scr.lb_on, log = scr.log_on, online = scr.online, test = scr.test, reload = scr.reload;
    bool key_reload = scr.key_reload;
    bool token_new = scr.token_new, now_pending = scr.now_pending && net_ms() - scr.now_ms < 5 * 60 * 1000u;
    now = scr.now;
    memcpy(token, scr.token, sizeof token);
    memset(scr.token, 0, sizeof scr.token);
    bool retry = scr.retry;
    bool lfm = scr.lfm_on;
    int lfm_req = scr.lfm_req;
    char lfm_user[64], lfm_pass[128];
    memcpy(lfm_user, scr.lfm_user, sizeof lfm_user);
    memcpy(lfm_pass, scr.lfm_pass, sizeof lfm_pass);
    memset(scr.lfm_pass, 0, sizeof scr.lfm_pass);
    scr.lfm_req = LFM_REQ_NONE;
    scr.test = scr.token_new = scr.now_pending = scr.kick = scr.retry = scr.key_reload = false;
    pthread_mutex_unlock(&scr_lock);

    if (retry) { sw.next_ms = sw.lfm_next_ms = net_ms(); sw.waiting_said = sw.lfm_waiting_said = false; }
    pthread_mutex_lock(&scr_files);
    if (!scr.hold)
    {
        if (!sw.loaded || reload)
        {
            char p[256];
            if (scr_path(p, sizeof p, SL_CAST_DIR)) mkdir(p, 0777);
            if (!token_new) scr_token_load();
            sw.queued = scr_count_lines(SCR_QUEUE);
            sw.lfm_queued = scr_count_lines(SCR_LFM_QUEUE);
            lfm_keys_load();
            lfm_session_load();
            if (!sw.loaded || reload) scr_say("%d listen%s waiting, token %s", sw.queued, sw.queued == 1 ? "" : "s",
                                              sw.token[0] || token_new ? "set" : "not set");
            sw.loaded = true;
            pthread_mutex_lock(&scr_lock);
            scr.reload = false;
            pthread_mutex_unlock(&scr_lock);
        }
        else if (key_reload)
            lfm_keys_load();
        if (token_new)
        {
            memcpy(sw.token, token, sizeof sw.token);
            sw.token_bad = false;
            sw.fail_said = false;
            sw.next_ms = net_ms();
            scr_token_save(sw.token);
        }
        for (int i = 0; i < n; i++)
        {
            char line[SCR_LINE];
            if (log && sl_scrob_log_line(line, sizeof line, &in[i]))
            {
                if (scr_append(SCR_LOG, SL_SCROB_LOG_HEADER, line)) scr_say("listen logged to .scrobbler.log");
                else scr_say("could not write .scrobbler.log");
            }
            if (lb && sl_scrob_queue_line(line, sizeof line, &in[i]))
            {
                if (scr_append(SCR_QUEUE, NULL, line)) sw.queued++;
                if (sw.queued) scr_say("listen queued (%d waiting)", sw.queued);
            }
            /* Last.fm keeps its own, signed in or not: a sign-in later sends them */
            if (lfm && sl_scrob_queue_line(line, sizeof line, &in[i]) && scr_append(SCR_LFM_QUEUE, NULL, line))
            {
                if (!sw.lfm_failures) sw.lfm_next_ms = net_ms();
                scr_say("Last.fm listen queued (%d waiting)", ++sw.lfm_queued);
            }
        }
        if (sw.lfm_queued > SCR_CAP)
        {
            int over = sw.lfm_queued - SCR_CAP;
            if (scr_drop(SCR_LFM_QUEUE, over, &sw.lfm_queued)) scr_say("Last.fm queue full: dropped the %d oldest", over);
        }
        if (lfm_req == LFM_REQ_SIGNOUT)
        {
            sw.lfm_sk[0] = sw.lfm_name[0] = sw.lfm_token[0] = '\0';
            sw.lfm_lost = false;
            scr_say(lfm_session_write() ? "Last.fm: signed out" : "Last.fm: could not remove the session file");
            lfm_error("", false);
        }
        if (lfm_save_pending) { lfm_session_write(); lfm_save_pending = false; }
        if (sw.queued > SCR_CAP)
        {
            int over = sw.queued - SCR_CAP;
            if (scr_drop(SCR_QUEUE, over, &sw.queued)) scr_say("queue full: dropped the %d oldest listen%s", over, over == 1 ? "" : "s");
        }
    }
    else
    {
        /* USB mode came first: they go back for later */
        pthread_mutex_lock(&scr_lock);
        int room = SCR_INBOX - scr.n_inbox, keep = n < room ? n : room;
        memmove(&scr.inbox[keep], scr.inbox, sizeof scr.inbox[0] * (size_t)scr.n_inbox);
        memcpy(scr.inbox, in, sizeof in[0] * (size_t)keep);
        scr.n_inbox += keep;
        if (token_new && !scr.token_new) { memcpy(scr.token, token, sizeof scr.token); scr.token_new = true; }
        pthread_mutex_unlock(&scr_lock);
    }
    pthread_mutex_unlock(&scr_files);
    memset(token, 0, sizeof token);
    pthread_mutex_lock(&scr_lock);
    scr.writing = 0;
    scr.net_active = online;
    pthread_mutex_unlock(&scr_lock);

    bool ready = lb && sw.loaded && sw.token[0];
    if (test)
    {
        if (!sw.token[0]) scr_say("token check: no token");
        else if (!online)
        {
            scr_say("token check: Wi-Fi is not connected");
            pthread_mutex_lock(&scr_lock);
            scr.st.test = SL_SCROB_NO_ANSWER;
            snprintf(scr.st.error, sizeof scr.st.error, "Join a Wi-Fi network first");
            scr.st.test_seq++;
            pthread_mutex_unlock(&scr_lock);
        }
        else scr_validate();
    }
    if (ready && online && !sw.token_bad && now_pending) scr_playing_now(&now);
    /* Last.fm: a sign-in asked for, one waiting on a phone, what plays, what waits */
    if (lfm_req == LFM_REQ_CANCEL) { sw.lfm_token[0] = '\0'; lfm_set_auth(SL_LFM_AUTH_IDLE, NULL, NULL); }
    if (lfm_req == LFM_REQ_SIGNOUT) lfm_set_auth(SL_LFM_AUTH_IDLE, NULL, NULL);
    if (lfm_req == LFM_REQ_PHONE || lfm_req == LFM_REQ_PASSWORD)
    {
        if (!lfm_keyed()) lfm_set_auth(SL_LFM_AUTH_FAILED, "This build has no Last.fm key", NULL);
        else if (!online) lfm_set_auth(SL_LFM_AUTH_FAILED, "Join a Wi-Fi network first", NULL);
        else if (lfm_req == LFM_REQ_PHONE) lfm_get_token();
        else lfm_password(lfm_user, lfm_pass);
    }
    memset(lfm_pass, 0, sizeof lfm_pass);
    if (sw.lfm_token[0] && online && (int32_t)(net_ms() - sw.lfm_poll_ms) >= 0) lfm_poll_session();
    if (lfm && lfm_ready() && online && now_pending && now.artist[0]) lfm_playing_now(&now);
    if (lfm && lfm_ready() && sw.lfm_queued)
    {
        if (!online)
        {
            if (!sw.lfm_waiting_said) scr_say("Wi-Fi down, %d Last.fm listen%s waiting", sw.lfm_queued, sw.lfm_queued == 1 ? "" : "s");
            sw.lfm_waiting_said = true;
        }
        else if ((int32_t)(net_ms() - sw.lfm_next_ms) >= 0)
        {
            sw.lfm_waiting_said = false;
            lfm_submit();
        }
    }
    if (ready && !sw.token_bad && sw.queued)
    {
        if (!online)
        {
            if (!sw.waiting_said) scr_say("Wi-Fi down, %d listen%s waiting", sw.queued, sw.queued == 1 ? "" : "s");
            sw.waiting_said = true;
        }
        else if ((int32_t)(net_ms() - sw.next_ms) >= 0)
        {
            sw.waiting_said = false;
            scr_submit();
        }
    }
    if (!scr.hold) rc_pass(online);
    pthread_mutex_lock(&scr_lock);
    scr.net_active = false;
    scr.lfm_backing_off = sw.lfm_failures > 0;
    scr.lb_backing_off = sw.failures > 0;
    scr.st.queued = sw.queued;
    scr.st.has_token = sw.token[0] != '\0';
    scr.st.token_bad = sw.token_bad;
    scr.st.lfm = !sw.lfm_sk[0] ? SL_LFM_OUT : sw.lfm_lost ? SL_LFM_LOST : SL_LFM_IN;
    scr.st.lfm_queued = sw.lfm_queued;
    scr.st.lfm_keyless = !sl_lastfm_key[0] || !sl_lastfm_secret[0];
    snprintf(scr.st.lfm_user, sizeof scr.st.lfm_user, "%s", sw.lfm_name);
    pthread_mutex_unlock(&scr_lock);
}

/* Is there something to do now? Else how long until there may be. */
static bool scr_due(uint32_t *wait_ms)
{
    *wait_ms = 60000;
    if (scr.hold) return false;           /* USB mode: sl_net_scrobble_hold(false) wakes it */
    if (scr.n_inbox || scr.now_pending || scr.test || scr.token_new || scr.reload || scr.key_reload || scr.kick || scr.retry || scr.lfm_req || rc.req) return true;
    uint32_t at[4];
    int n = 0;
    if (scr.lb_on && scr.online && sw.token[0] && !sw.token_bad && sw.queued) at[n++] = sw.next_ms;
    if (scr.lfm_on && scr.online && lfm_ready() && sw.lfm_queued) at[n++] = sw.lfm_next_ms;
    if (sw.lfm_token[0] && scr.online) at[n++] = sw.lfm_poll_ms;   /* a phone sign-in being waited for */
    if (rw.looking) at[n++] = rw.next_ms;
    for (int i = 0; i < n; i++)
    {
        int32_t left = (int32_t)(at[i] - net_ms());
        if (left <= 0) return true;
        if ((uint32_t)left < *wait_ms) *wait_ms = (uint32_t)left;
    }
    return false;
}

#ifndef NET_DEMO
static void *scr_worker(void *unused)
{
    (void)unused;
    for (;;)
    {
        scr_pass();
        pthread_mutex_lock(&scr_lock);
        uint32_t wait;
        while (!scr_due(&wait))
        {
            struct timespec until;
            clock_gettime(CLOCK_MONOTONIC, &until);
            until.tv_sec += wait / 1000;
            until.tv_nsec += (long)(wait % 1000) * 1000000L;
            if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
            if (pthread_cond_timedwait(&scr_cond, &scr_lock, &until) == ETIMEDOUT) break;
        }
        pthread_mutex_unlock(&scr_lock);
    }
    return NULL;
}
#endif

static void scr_kick_locked(void)
{
    scr.kick = true;
    if (scr.started) pthread_cond_signal(&scr_cond);
}

void sl_net_scrobble_start(void)
{
    pthread_mutex_lock(&scr_lock);
    bool start = !scr.started;
    scr.started = true;
    pthread_mutex_unlock(&scr_lock);
    if (!start) return;
#ifndef NET_DEMO
    /* the wall clock jumps when it is set from the internet: wait on the other */
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&scr_cond, &a);
    pthread_condattr_destroy(&a);
    pthread_t t;
    pthread_attr_t ta;
    pthread_attr_init(&ta);
    pthread_attr_setstacksize(&ta, 128 * 1024);
    if (pthread_create(&t, &ta, scr_worker, NULL) == 0) pthread_detach(t);
    else
    {
        pthread_mutex_lock(&scr_lock);
        scr.started = false;
        pthread_mutex_unlock(&scr_lock);
    }
    pthread_attr_destroy(&ta);
#else
    pthread_cond_init(&scr_cond, NULL);
#endif
}

void sl_net_scrobble_config(bool listenbrainz, bool log, bool lastfm)
{
    pthread_mutex_lock(&scr_lock);
    scr.lb_on = listenbrainz;
    scr.log_on = log;
    scr.lfm_on = lastfm;
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}

void sl_net_scrobble_token(const char *token)
{
    pthread_mutex_lock(&scr_lock);
    snprintf(scr.token, sizeof scr.token, "%s", token);
    scr.token_new = true;
    scr.st.test = SL_SCROB_UNTESTED;
    scr.st.user[0] = scr.st.error[0] = '\0';
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}

void sl_net_scrobble_online(bool up)
{
    pthread_mutex_lock(&scr_lock);
    if (up != scr.online)
    {
        scr.online = up;
        scr.retry = up;                       /* a new chance at once */
        scr_kick_locked();
    }
    pthread_mutex_unlock(&scr_lock);
}

void sl_net_scrobble_hold(bool hold)
{
    net_card_held = hold;
    if (hold) dl_let_go();                    /* what a phone sends: it stops now */
    pthread_mutex_lock(&scr_files);           /* a write in progress ends first */
    pthread_mutex_lock(&scr_lock);
    scr.hold = hold;
    if (!hold) { scr.reload = true; scr_kick_locked(); }   /* the computer may have changed the files */
    pthread_mutex_unlock(&scr_lock);
    pthread_mutex_unlock(&scr_files);
}

bool sl_net_scrobble_add(const struct sl_listen *l)
{
    pthread_mutex_lock(&scr_lock);
    bool ok = scr.n_inbox < SCR_INBOX;
    if (ok) scr.inbox[scr.n_inbox++] = *l;
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
    return ok;
}

void sl_net_scrobble_now(const struct sl_listen *l)
{
    pthread_mutex_lock(&scr_lock);
    scr.now = *l;
    scr.now_pending = true;
    scr.now_ms = net_ms();
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}

static void lfm_ask(int req, const char *user, const char *pass)
{
    pthread_mutex_lock(&scr_lock);
    scr.lfm_req = req;
    snprintf(scr.lfm_user, sizeof scr.lfm_user, "%s", user ? user : "");
    snprintf(scr.lfm_pass, sizeof scr.lfm_pass, "%s", pass ? pass : "");
    if (req == LFM_REQ_PHONE || req == LFM_REQ_PASSWORD)
    {
        scr.st.lfm_auth = req == LFM_REQ_PHONE ? SL_LFM_AUTH_TOKEN : SL_LFM_AUTH_CHECKING;
        scr.st.lfm_url[0] = scr.st.lfm_error[0] = '\0';
        scr.st.lfm_auth_seq++;
    }
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}
void sl_net_lastfm_signin_phone(void) { lfm_ask(LFM_REQ_PHONE, NULL, NULL); }
void sl_net_lastfm_signin_password(const char *user, const char *pass) { lfm_ask(LFM_REQ_PASSWORD, user, pass); }
void sl_net_lastfm_signin_cancel(void) { lfm_ask(LFM_REQ_CANCEL, NULL, NULL); }
void sl_net_lastfm_signout(void) { lfm_ask(LFM_REQ_SIGNOUT, NULL, NULL); }

void sl_net_lastfm_reload_keys(void)
{
    pthread_mutex_lock(&scr_lock);
    scr.key_reload = true;
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}

void sl_net_scrobble_test(void)
{
    pthread_mutex_lock(&scr_lock);
    scr.test = true;
    scr.st.test = SL_SCROB_TESTING;
    scr_kick_locked();
    pthread_mutex_unlock(&scr_lock);
}

void sl_net_scrobble_status(struct sl_scrobble_status *s)
{
    pthread_mutex_lock(&scr_lock);
    *s = scr.st;
    pthread_mutex_unlock(&scr_lock);
}

bool sl_net_scrobble_busy(void)
{
    pthread_mutex_lock(&scr_lock);
    bool active = scr.started && scr.online && !scr.hold &&
                  (scr.net_active || scr.retry ||
                   (scr.lfm_on && scr.st.lfm == SL_LFM_IN && !scr.st.lfm_keyless &&
                    scr.st.lfm_queued > 0 && !scr.lfm_backing_off) ||
                   (scr.lb_on && scr.st.has_token && !scr.st.token_bad &&
                    scr.st.queued > 0 && !scr.lb_backing_off));
    pthread_mutex_unlock(&scr_lock);
    return active;
}

bool sl_net_scrobble_message(char *out, size_t n)
{
    pthread_mutex_lock(&scr_lock);
    bool any = scr.n_msgs > 0;
    if (any)
    {
        snprintf(out, n, "%s", scr.msgs[scr.msg_first]);
        scr.msg_first = (scr.msg_first + 1) % SCR_MSGS;
        scr.n_msgs--;
    }
    pthread_mutex_unlock(&scr_lock);
    return any;
}

void sl_net_scrobble_poll(void)
{
#ifdef NET_DEMO
    uint32_t wait;
    if (scr.started && scr_due(&wait)) scr_pass();   /* the worker, in place */
#endif
}

bool sl_net_scrobble_flush(int ms)
{
    uint32_t until = net_ms() + (uint32_t)ms;
    rc_stop = true;                       /* a look for lost plays would keep the worker busy */
    for (;;)
    {
        sl_net_scrobble_poll();
        pthread_mutex_lock(&scr_lock);
        bool done = !scr.started || scr.hold || (!scr.n_inbox && !scr.writing);
        pthread_mutex_unlock(&scr_lock);
        if (done) return true;
        if ((int32_t)(net_ms() - until) >= 0) return false;
        net_sleep_ms(20);
    }
}

/* erasing */
/* What "Erase GabagoolOS data" set aside (.rockbox/gabagool-erased0..9, thousands
 * of files) is deleted on a lowest-priority thread; a half-done one resumes at start. */
#include <sys/resource.h>
static volatile int erase_files;          /* deleted so far, for the log and the tests */
static volatile bool erase_running;
static void erase_tree(char *path, size_t cap)
{
    DIR *d = opendir(path);
    if (d)
    {
        size_t n = strlen(path);
        struct dirent *e;
        while ((e = readdir(d)))
        {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if (n + 1 + strlen(e->d_name) + 1 > cap) continue;
            path[n] = '/';
            strcpy(path + n + 1, e->d_name);
            struct stat st;
            if (!lstat(path, &st) && S_ISDIR(st.st_mode)) erase_tree(path, cap);
            else if (!unlink(path)) erase_files++;
            path[n] = '\0';
        }
        closedir(d);
    }
    rmdir(path);
}
static void *erase_run(void *arg)
{
    (void)arg;
    setpriority(PRIO_PROCESS, 0, 19);     /* this thread only, on Linux */
    char base[512], path[1024];
    snprintf(base, sizeof base, "%s" SL_RB_DIR, net_root() ? net_root() : "");
    for (int i = 0; i < 10; i++)
    {
        snprintf(path, sizeof path, "%s/gabagool-erased%d", base, i);
        erase_tree(path, sizeof path);
    }
    erase_running = false;
    return NULL;
}
/* start deleting what was set aside, if anything was; false when nothing is */
bool sl_net_erase_start(void)
{
    if (erase_running || !net_root()) return erase_running;
    char path[512];
    bool any = false;
    struct stat st;
    for (int i = 0; i < 10 && !any; i++)
    {
        snprintf(path, sizeof path, "%s" SL_RB_DIR "/gabagool-erased%d", net_root(), i);
        any = !stat(path, &st);
    }
    if (!any) return false;
    erase_running = true;
    pthread_t t;
    if (pthread_create(&t, NULL, erase_run, NULL)) { erase_running = false; return false; }
    pthread_detach(t);
    return true;
}
bool sl_net_erase_busy(void) { return erase_running; }
int sl_net_erase_count(void) { return erase_files; }

/* ---- Screen lock credential storage (internal flash on M6, gabagool/lock.auth elsewhere) ---- */
static bool sl_net_lock_path(char *out, size_t cap)
{
    if (!out || cap < 32)
        return false;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    return snprintf(out, cap, "/usr/data/m6-lock.auth") < (int)cap;
#else
    const char *root = net_root();
    if (!root)
        root = "";
    return snprintf(out, cap, "%s" SL_RB_DIR "/gabagool/lock.auth", root) < (int)cap;
#endif
}

bool sl_net_random_bytes(uint8_t *out, size_t len)
{
    if (!out || len == 0)
        return false;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    size_t got = 0;
    while (got < len)
    {
        ssize_t n = read(fd, out + got, len - got);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (n == 0)
        {
            close(fd);
            return false;
        }
        got += (size_t)n;
    }
    close(fd);
    return true;
}

bool sl_net_lock_load(uint8_t *buf, size_t cap, size_t *len_out)
{
    if (len_out)
        *len_out = 0;
    if (!buf || cap == 0)
        return false;
    char path[288];
    if (!sl_net_lock_path(path, sizeof path))
        return false;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || (size_t)st.st_size > cap)
    {
        close(fd);
        return false;
    }
    size_t want = (size_t)st.st_size, got = 0;
    while (got < want)
    {
        ssize_t n = read(fd, buf + got, want - got);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (n == 0)
            break;
        got += (size_t)n;
    }
    close(fd);
    if (got != want)
        return false;
    if (len_out)
        *len_out = got;
    return true;
}

bool sl_net_lock_save(const uint8_t *buf, size_t len)
{
    if (!buf || len == 0)
        return false;
    char path[288], tmp[296];
    if (!sl_net_lock_path(path, sizeof path) ||
        snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
        return false;
#if !(defined(FIIO_M6_LINUX) && !defined(SIMULATOR))
    const char *root = net_root();
    char dir[272];
    if (snprintf(dir, sizeof dir, "%s" SL_RB_DIR "/gabagool", root ? root : "") < (int)sizeof dir)
        mkdir(dir, 0750);
#endif
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    (void)fchmod(fd, 0600);
    size_t off = 0;
    bool ok = true;
    while (off < len)
    {
        ssize_t n = write(fd, buf + off, len - off);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        if (n == 0) { ok = false; break; }
        off += (size_t)n;
    }
    if (ok && fsync(fd) != 0)
        ok = false;
    if (close(fd) != 0)
        ok = false;
    if (!ok || rename(tmp, path) != 0)
    {
        unlink(tmp);
        return false;
    }
    return true;
}

bool sl_net_lock_erase(void)
{
    char path[288], tmp[296];
    bool ok = true;
    if (sl_net_lock_path(path, sizeof path))
    {
        if (unlink(path) != 0 && errno != ENOENT)
            ok = false;
        if (snprintf(tmp, sizeof tmp, "%s.tmp", path) < (int)sizeof tmp)
            unlink(tmp);
    }
    const char *root = net_root();
    if (root)
    {
        char rb[272];
        if (snprintf(rb, sizeof rb, "%s" SL_RB_DIR, root) < (int)sizeof rb)
            if (!sl_keyfiles_signed_out(rb, SL_KEYS_LOCK))
                ok = false;
    }
    return ok;
}
