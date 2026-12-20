/* On-demand RFC 6762 mDNS (.local) resolver unit tests (plus optional --live <host>).
 * cc -std=gnu99 -Wall -Wextra -DSLOPPY_NET_TEST -I.. -Istubs -I../../../firmware/target/hosted/fiio/fiio_m6 \
 *    -fsanitize=address,undefined mdns_test.c -lpthread -lm -ldl */
#include "../sloppy_net.c"
#undef assert
#include <assert.h>

void sl_log(const char *fmt, ...)
{
    (void)fmt;
}

static size_t append_rr(uint8_t *buf, size_t off, const uint8_t *name, size_t nlen,
                        uint16_t type, uint16_t rclass, uint32_t ttl,
                        const uint8_t *rdata, uint16_t rdlen)
{
    memcpy(buf + off, name, nlen);
    off += nlen;
    buf[off++] = (uint8_t)(type >> 8);
    buf[off++] = (uint8_t)(type & 0xFF);
    buf[off++] = (uint8_t)(rclass >> 8);
    buf[off++] = (uint8_t)(rclass & 0xFF);
    buf[off++] = (uint8_t)(ttl >> 24);
    buf[off++] = (uint8_t)((ttl >> 16) & 0xFF);
    buf[off++] = (uint8_t)((ttl >> 8) & 0xFF);
    buf[off++] = (uint8_t)(ttl & 0xFF);
    buf[off++] = (uint8_t)(rdlen >> 8);
    buf[off++] = (uint8_t)(rdlen & 0xFF);
    if (rdlen) memcpy(buf + off, rdata, rdlen);
    return off + rdlen;
}

static void test_is_local(void)
{
    assert(mdns_is_local("korraos.local"));
    assert(mdns_is_local("KORRAOS.LOCAL"));
    assert(mdns_is_local("korraos.local."));
    assert(mdns_is_local("a.b.local"));
    assert(mdns_is_local("x.local"));
    assert(!mdns_is_local(NULL));
    assert(!mdns_is_local(""));
    assert(!mdns_is_local(".local"));
    assert(!mdns_is_local("..local"));
    assert(!mdns_is_local("local"));
    assert(!mdns_is_local("192.168.50.53"));
    assert(!mdns_is_local("korraos.local.home"));
    assert(!mdns_is_local("korraos.lan"));
    assert(!mdns_is_local("korra os.local"));
    assert(!mdns_is_local("korraos\n.local"));
}

static void test_encode_decode(void)
{
    uint8_t q[64];
    int n = mdns_encode_qname("korraos.local", q, sizeof q);
    assert(n == 15);
    assert(q[0] == 7 && memcmp(q + 1, "korraos", 7) == 0);
    assert(q[8] == 5 && memcmp(q + 9, "local", 5) == 0);
    assert(q[14] == 0);

    /* Trailing dot accepted, double dot rejected, tiny buffer rejected */
    assert(mdns_encode_qname("korraos.local.", q, sizeof q) == 15);
    assert(mdns_encode_qname("bad..local", q, sizeof q) < 0);
    assert(mdns_encode_qname("korraos.local", q, 10) < 0);

    char out[256];
    int nx = mdns_decode_name(q, (size_t)n, 0, out, sizeof out);
    assert(nx == n && strcmp(out, "korraos.local") == 0);

    /* Compression pointer */
    uint8_t pkt[64];
    memset(pkt, 0, sizeof pkt);
    memcpy(pkt + 12, q, (size_t)n);
    pkt[30] = 3; memcpy(pkt + 31, "Sub", 3);
    pkt[34] = 0xC0; pkt[35] = 12; /* -> korraos.local */
    nx = mdns_decode_name(pkt, 40, 30, out, sizeof out);
    assert(nx == 36 && strcmp(out, "sub.korraos.local") == 0);

    /* Pointer loop must be rejected cleanly */
    uint8_t loop[16] = { 0 };
    loop[12] = 0xC0; loop[13] = 12;
    assert(mdns_decode_name(loop, sizeof loop, 12, out, sizeof out) < 0);

    /* Out-of-bounds pointer and truncated label */
    uint8_t bad[16] = { 0 };
    bad[0] = 0xC0; bad[1] = 99;
    assert(mdns_decode_name(bad, sizeof bad, 0, out, sizeof out) < 0);
    bad[0] = 20;
    assert(mdns_decode_name(bad, sizeof bad, 0, out, sizeof out) < 0);

    /* Small output buffer must reject rather than silently truncate */
    char tiny[8];
    assert(mdns_decode_name(q, (size_t)n, 0, tiny, sizeof tiny) < 0);
}

static void test_parse_reply(void)
{
    uint8_t pkt[512];
    char ip[24];

    /* 1. Standard reply with question + compressed A answer (cache-flush bit 0x8001) */
    memset(pkt, 0, sizeof pkt);
    pkt[2] = 0x84; /* QR=1, AA=1 */
    pkt[5] = 1;    /* QDCOUNT=1 */
    pkt[7] = 2;    /* ANCOUNT=2 (first AAAA, then A) */
    size_t off = 12;
    int ql = mdns_encode_qname("KorraOS.local", pkt + off, sizeof pkt - off);
    assert(ql > 0);
    off += (size_t)ql;
    pkt[off++] = 0; pkt[off++] = 1;
    pkt[off++] = 0; pkt[off++] = 1;
    const uint8_t ptr_q[2] = { 0xC0, 12 };
    const uint8_t v6[16] = { 0xfe, 0x80, 0,0, 0,0, 0,0, 0,0, 0,0, 0,0, 0,1 };
    off = append_rr(pkt, off, ptr_q, sizeof ptr_q, 28, 0x8001, 120, v6, sizeof v6);
    const uint8_t v4[4] = { 192, 168, 50, 53 };
    off = append_rr(pkt, off, ptr_q, sizeof ptr_q, 1, 0x8001, 120, v4, sizeof v4);

    assert(mdns_parse_reply(pkt, off, "korraos.local", ip, sizeof ip));
    assert(strcmp(ip, "192.168.50.53") == 0);
    assert(!mdns_parse_reply(pkt, off, "other.local", ip, sizeof ip));

    /* 2. Query packet (QR=0) must be ignored */
    pkt[2] = 0x00;
    assert(!mdns_parse_reply(pkt, off, "korraos.local", ip, sizeof ip));
    pkt[2] = 0x84;

    /* 3. Truncated packet rejected */
    assert(!mdns_parse_reply(pkt, off - 2, "korraos.local", ip, sizeof ip));
    assert(!mdns_parse_reply(pkt, 8, "korraos.local", ip, sizeof ip));

    /* 4. Goodbye packet (TTL=0) and loopback/multicast IPs rejected */
    const uint8_t bad_ips[3][4] = {
        { 127, 0, 0, 1 },
        { 0, 0, 0, 0 },
        { 224, 0, 0, 251 },
    };
    for (int i = 0; i < 3; i++)
    {
        memset(pkt, 0, sizeof pkt);
        pkt[2] = 0x84; pkt[7] = 1;
        uint8_t q[32];
        int n = mdns_encode_qname("korraos.local", q, sizeof q);
        size_t l = append_rr(pkt, 12, q, (size_t)n, 1, 1, 120, bad_ips[i], 4);
        assert(!mdns_parse_reply(pkt, l, "korraos.local", ip, sizeof ip));
    }
    memset(pkt, 0, sizeof pkt);
    pkt[2] = 0x84; pkt[7] = 1;
    uint8_t q[32];
    int n = mdns_encode_qname("korraos.local", q, sizeof q);
    size_t l = append_rr(pkt, 12, q, (size_t)n, 1, 1, 0 /* TTL=0 */, v4, 4);
    assert(!mdns_parse_reply(pkt, l, "korraos.local", ip, sizeof ip));
}

static void test_cache(void)
{
    uint32_t now = net_ms();
    pthread_mutex_lock(&mdns_lock);
    memset(mdns_cache, 0, sizeof mdns_cache);
    snprintf(mdns_cache[0].host, sizeof mdns_cache[0].host, "korraos.local");
    snprintf(mdns_cache[0].ip, sizeof mdns_cache[0].ip, "192.168.50.53");
    mdns_cache[0].at_ms = now;
    pthread_mutex_unlock(&mdns_lock);

    char ip[24];
    bool cached = false;
    assert(sl_mdns_resolve("KORRAOS.LOCAL.", ip, sizeof ip, NULL, &cached));
    assert(cached);
    assert(strcmp(ip, "192.168.50.53") == 0);

    /* sl_net_resolve should return numeric AF_INET addrinfo with from_cache=true */
    struct addrinfo hints, *ai = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    cached = false;
    assert(sl_net_resolve("korraos.local", "443", &hints, &ai, NULL, &cached) == 0);
    assert(ai != NULL && cached);
    assert(ai->ai_family == AF_INET);
    char nbuf[32] = "";
    inet_ntop(AF_INET, &((struct sockaddr_in *)ai->ai_addr)->sin_addr, nbuf, sizeof nbuf);
    assert(strcmp(nbuf, "192.168.50.53") == 0);
    freeaddrinfo(ai);

    mdns_cache_drop("korraos.local.");
    volatile bool stop = true;
    assert(!sl_mdns_resolve("korraos.local", ip, sizeof ip, &stop, &cached));
    assert(!cached);
}

int main(int argc, char **argv)
{
    test_is_local();
    test_encode_decode();
    test_parse_reply();
    test_cache();
    printf("mdns_test: unit tests passed\n");

    if (argc >= 3 && !strcmp(argv[1], "--live"))
    {
        mdns_cache_drop(argv[2]);
        char ip[24];
        bool cached = true;
        uint32_t t0 = net_ms();
        bool ok = sl_mdns_resolve(argv[2], ip, sizeof ip, NULL, &cached);
        uint32_t dt = net_ms() - t0;
        printf("mdns_test: live %s -> %s (ok=%d cached=%d %ums)\n",
               argv[2], ok ? ip : "(none)", ok, cached, dt);
        assert(ok && !cached);
        if (argc >= 4) assert(strcmp(ip, argv[3]) == 0);

        cached = false;
        t0 = net_ms();
        ok = sl_mdns_resolve(argv[2], ip, sizeof ip, NULL, &cached);
        dt = net_ms() - t0;
        printf("mdns_test: cached %s -> %s (ok=%d cached=%d %ums)\n",
               argv[2], ok ? ip : "(none)", ok, cached, dt);
        assert(ok && cached && dt < 50);
    }
    return 0;
}
