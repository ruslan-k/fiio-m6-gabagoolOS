/* sloppy_net.c as the player builds it (no pretend network), for the tests that
 * talk to servers of their own. NETFILE is a copy whose card is $CARD. */
#define _GNU_SOURCE 1
#include <dlfcn.h>
#include <netdb.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef __APPLE__
#define SOCK_CLOEXEC 0
#define pthread_condattr_setclock(a, c) ((void)(a), 0)
#endif
int test_execv(const char *path, char *const argv[]);
#define execv test_execv
/* every name is this computer */
static int real_getaddrinfo(const char *port, const struct addrinfo *q, struct addrinfo **r) { return getaddrinfo("127.0.0.1", port, q, r); }
#define getaddrinfo(h, p, q, r) ((void)(h), real_getaddrinfo(p, q, r))
#ifndef __mips__
/* the system's own OpenSSL or LibreSSL, under its own names */
#ifdef __APPLE__
static void *test_dlopen(const char *n, int f) { (void)n; return dlopen("/usr/lib/libssl.48.dylib", f); }
#else
static void *test_dlopen(const char *n, int f) { return dlopen(strstr(n, "crypto") ? "libcrypto.so.3" : "libssl.so.3", f); }
#endif
static void *test_dlsym(void *h, const char *n)
{
    void *p = dlsym(h, n);
    return p || strcmp(n, "SSL_get_peer_certificate") ? p : dlsym(h, "SSL_get1_peer_certificate");
}
#define dlopen test_dlopen
#define dlsym test_dlsym
#endif
#include NETFILE
#undef execv
static char said[16384];
void sl_log(const char *f, ...)
{
    size_t n = strlen(said);
    va_list a;
    va_start(a, f);
    vsnprintf(said + n, sizeof said - n, f, a);
    va_end(a);
}
bool usb_card_away(void) { return false; }
/* a program the player would start: noted, and run by $BOX when there is one */
int test_execv(const char *path, char *const argv[])
{
    const char *box = getenv("BOX"), *data = getenv("DATA");
    char p[400], *v[40];
    int n = 0;
    snprintf(p, sizeof p, "%s/requests.log", data ? data : "/tmp");
    if (!box)
    {
        int fd = open(p, O_WRONLY | O_CREAT | O_APPEND, 0644);
        for (int i = 0; argv[i]; i++) if (write(fd, argv[i], strlen(argv[i])) < 0 || write(fd, " ", 1) < 0) break;
        if (write(fd, "\n", 1) < 0) _exit(127);
        _exit(127);
    }
    v[n++] = (char *)box;
    v[n++] = (char *)path;
    for (int i = 0; argv[i] && n < 39; i++) v[n++] = argv[i];
    v[n] = NULL;
    return execv(box, v);
}
static int bad, runs;
#define CHECK(c, ...) do { bool y_ = (c); runs++; bad += !y_; printf(y_ ? "  ok   " : "  BAD  "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)
