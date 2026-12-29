/* Requests that carry a sign-in, against net_link_server.py: they arrive at a
 * server that proves who it is, and nowhere else. run-net-link-test.sh */
#include "net_real.h"
#ifndef SL_NET_UNPROVEN
#define SL_NET_UNPROVEN (-2)
#define net_silent(s, w) (w)
#endif

/* what sloppy_subjob.inc's sj_folder_cover needs (COVERFILE is that function, cut out) */
struct sj_srv { int unused; };
#define SL_SUB_UA "test"
#define SJ_ART_CAP (2 * 1024 * 1024)
static const char *sl_sub_folder = "/none";
static pthread_mutex_t sj_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { bool hold, stop_job; } sj;
static char cover_url[600];
static size_t cover_kept;
static char cover_last;                   /* its last byte */
static bool pj_real(char *o, size_t n, const char *p) { snprintf(o, n, "/none%s", p); return true; }
static bool sj_art_url(char *o, size_t n, const struct sj_srv *s, const char *c, int px)
{ (void)s; (void)c; (void)px; snprintf(o, n, "%s", cover_url); return true; }
static bool pj_write(const char *rb, const char *d, size_t n) { (void)rb; cover_kept = n; cover_last = d[n - 1]; return true; }
struct pj_mem { unsigned char *b; size_t n, cap; };
static __attribute__((unused)) bool pj_mem_sink(void *ctx, const char *data, size_t n)
{
    struct pj_mem *m = ctx;
    if (m->n + n > m->cap) return false;
    memcpy(m->b + m->n, data, n);
    m->n += n;
    return true;
}
#include COVERFILE

/* has a request with this mark arrived anywhere? */
static bool arrived(const char *mark)
{
    char p[400], l[4096];
    bool y = false;
    snprintf(p, sizeof p, "%s/requests.log", getenv("DATA"));
    usleep(100000);
    FILE *f = fopen(p, "r");
    while (f && fgets(l, sizeof l, f)) if (strstr(l, mark)) y = true;
    if (f) fclose(f);
    return y;
}
static bool sink(void *c, const char *d, size_t n) { (void)d; *(size_t *)c += n; return true; }

/* a busy computer, or its firewall, can keep a new program's first calls waiting */
static void reach(int port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int i = 0; i < 300; i++)
    {
        int c = socket(AF_INET, SOCK_STREAM, 0);
        bool up = !connect(c, (struct sockaddr *)&a, sizeof a);
        close(c);
        if (up) return;
        usleep(100000);
    }
    printf("nothing listens at %d\n", port);
    exit(2);
}

enum { GOOD, SELF, OLD, WRONG, UNKNOWN, BROKEN, BOX1, BOX2 };   /* the servers' ports, in this order */
static const struct { int at; const char *host, *what; bool good, answers; } S[] = {
    { GOOD, "good.example.org", "a known authority", true, true },
    { SELF, "self.example.org", "signed by itself", false, true },
    { WRONG, "wrong.example.org", "another server's name", false, true },
    { UNKNOWN, "unknown.example.org", "an unknown authority", false, true },
    { OLD, "old.example.org", "its last day gone by", true, true },   /* not once the clock is set */
    { BROKEN, "broken.example.org", "a connection that does not come up", false, false },
};

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 0, st;
    char url[600], out[2048], mark[64], file[400];
    size_t got = 0;
    volatile bool stop = false;
    memset(sw.token, 'x', 16);
    net_clock_heard = argc > 2;           /* any second argument: the clock was set from the network */
    for (int i = GOOD; i <= BOX2; i++) if (i != BROKEN) reach(port + i);   /* that one counts its callers */
    for (int i = 0; i < (int)(sizeof S / sizeof *S); i++)
    {
        bool want = S[i].good && !(S[i].at == OLD && net_clock_heard);
        int at = port + S[i].at;
        printf("%s\n", S[i].what);
        snprintf(mark, sizeof mark, "mark-listens-%d-", i);
        snprintf(url, sizeof url, "https://%s:%d/1/submit", S[i].host, at);
        st = scr_http_as(url, mark, out, sizeof out, true);
        CHECK((st == 200) == want && arrived(mark) == want, "listens: %d, arrived %d%s%s", st, arrived(mark), st == -1 ? ", " : "", st == -1 ? out : "");
        if (!want && S[i].answers)
            CHECK(st == SL_NET_UNPROVEN && !strcmp(net_silent(st, ""), "The server couldn't prove who it is, so nothing was sent."), "and it says so");
        snprintf(mark, sizeof mark, "mark-form-%d-", i);
        st = scr_http_as(url, mark, out, sizeof out, false);
        CHECK((st == 200) == want && arrived(mark) == want, "a form: %d, arrived %d", st, arrived(mark));
        snprintf(mark, sizeof mark, "t=mark-call-%d-", i);
        snprintf(url, sizeof url, "https://%s:%d/rest/ping?u=me&%s", S[i].host, at, mark);
        st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
        CHECK((st == 200) == want && arrived(mark) == want, "a music server's call: %d, arrived %d", st, arrived(mark));
        if (!want && S[i].answers) CHECK(st == SL_NET_UNPROVEN, "and it says so");
        snprintf(mark, sizeof mark, "t=mark-cover-%d-", i);
        snprintf(cover_url, sizeof cover_url, "https://%s:%d/rest/getCoverArt?u=me&%s", S[i].host, at, mark);
        cover_kept = 0;
        struct sj_srv sv = { 0 };
        sj_folder_cover(&sv, "A/B/c.flac", "x");
        CHECK((cover_kept == 5004) == want && arrived(mark) == want, "its cover: %d bytes kept, arrived %d", (int)cover_kept, arrived(mark));
        snprintf(mark, sizeof mark, "t=mark-song-%d-", i);
        snprintf(url, sizeof url, "https://%s:%d/rest/stream?u=me&%s", S[i].host, at, mark);
        snprintf(file, sizeof file, "%s/song.part", getenv("DATA"));
        unlink(file);
        struct sl_net_dl d;
        st = sl_net_dl_start_checked(&d, url, "test", file) ? 0 : -9;
        for (int k = 0; !st && k < 400; k++) { st = sl_net_dl_poll(&d); usleep(25000); }
        CHECK((st == 200) == want && arrived(mark) == want, "its song: %d, arrived %d", st, arrived(mark));
    }
    printf("covers by their size\n");
    static const int sizes[] = { 300000, SJ_ART_CAP - 1, SJ_ART_CAP, SJ_ART_CAP + 1, SJ_ART_CAP + 700000 };
    for (int i = 0; i < (int)(sizeof sizes / sizeof *sizes); i++)
    {
        struct sj_srv sv = { 0 };
        snprintf(cover_url, sizeof cover_url, "https://good.example.org:%d/rest/getCoverArt?u=me&t=s&size=%d", port + GOOD, sizes[i]);
        cover_kept = 0;
        cover_last = 0;
        sj_folder_cover(&sv, "A/B/c.flac", "x");
        if (sizes[i] <= SJ_ART_CAP) CHECK(cover_kept == (size_t)sizes[i] && cover_last == 'E', "%d bytes: kept whole (%d)", sizes[i], (int)cover_kept);
        else CHECK(!cover_kept, "%d bytes, too big: nothing kept (%d)", sizes[i], (int)cover_kept);
    }
    printf("sent on by a good server\n");
    snprintf(url, sizeof url, "https://good.example.org:%d/to-good", port + GOOD);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st == 200, "to itself: %d", st);
    snprintf(url, sizeof url, "https://good.example.org:%d/to-self?t=mark-on-", port + GOOD);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK((st < 0 || st == 310) && !arrived("landed?t=mark-on-"), "to one signed by itself: %d, arrived %d", st, arrived("landed?t=mark-on-"));
    st = scr_http_as(url, "mark-form-on-", out, sizeof out, false);
    CHECK(st != 200 && !arrived("self POST /landed"), "a form, to one signed by itself: %d", st);
    printf("a home server with a certificate of its own\n");
    snprintf(url, sizeof url, "https://box.lan:%d/rest/ping?t=mark-box1-", port + BOX1);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st == 200, "the first time: %d", st);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st == 200, "and again: %d", st);
    snprintf(url, sizeof url, "https://box.lan:%d/rest/ping?t=mark-box2-", port + BOX2);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st < 0 && !arrived("mark-box2-"), "another one in its place: %d, arrived %d", st, arrived("mark-box2-"));
    sl_net_tls_forget("https://other.lan/x");
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st < 0, "another server taken off: still not: %d", st);
    snprintf(url, sizeof url, "https://BOX.lan:%d/rest", port + BOX2);
    sl_net_tls_forget(url);
    snprintf(url, sizeof url, "https://box.lan:%d/rest/ping?t=mark-box3-", port + BOX2);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st == 200, "taken off and signed in again: %d", st);
    snprintf(url, sizeof url, "https://box.lan:%d/rest/ping?t=mark-box4-", port + BOX1);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st < 0 && !arrived("mark-box4-"), "and held to the new one: %d", st);
    static const struct { const char *host; bool home; } H[] = { { "192.168.1.5", true }, { "10.0.0.1", true }, { "10.0.0.1.example.com", false },
        { "8.8.8.8", false }, { "nas", true }, { "nas.local", true }, { "local.example.com", false }, { "fd12::1", true }, { "fe80::1", true },
        { "::1", true }, { "2001:db8::1", false } };
    for (unsigned i = 0; i < sizeof H / sizeof *H; i++) CHECK(tls_home(H[i].host) == H[i].home, "%s at home: %d", H[i].host, tls_home(H[i].host));
    snprintf(url, sizeof url, "https://good.example.org:%d/x\r\nX-Own: line", port + GOOD);
    st = sl_net_http_stream_checked(url, "test", 5000, sink, &got, &stop);
    CHECK(st < 0 && !arrived("X-Own"), "a line break in the address: %d", st);
    if (bad) printf("%s\n", said);
    printf("%d checks, %d bad\n", runs, bad);
    return bad != 0;
}
