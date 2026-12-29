/* Software updates from the card and the phone remote; included from ui_test.c after
 * batch_remote.inc (uses rmt_get). Signatures are real Ed25519 via OpenSSL 1.1.1 loaded with
 * dlopen as on the player (SLOPPY_OTA_CRYPTO=<path>); the key pair is per run, never kept. */
#include <dlfcn.h>
#include "inflate.h"
#include "sloppy_ota_key.h"
#define OT_LIB_MAC "/Applications/DaVinci Resolve/DaVinci Resolve.app/Contents/Libraries/libcrypto.1.1.dylib"
#define OT_W SIM_TMP "/sloppy-ota-work"
#define OT_TOOL "sloppyos/sloppy-dev/ota/make-update.py"
static struct {
    void *(*priv)(int, void *, const unsigned char *, size_t);
    int (*getpub)(const void *, unsigned char *, size_t *);
    void *(*ctx_new)(void);
    void (*ctx_free)(void *);
    int (*ds_init)(void *, void **, const void *, void *, void *);
    int (*ds)(void *, unsigned char *, size_t *, const unsigned char *, size_t);
    void *pkey;
    const char *lib;
} ots;
static unsigned char ot_pub[32];
static const char *ot_lib(void) { return getenv("SLOPPY_OTA_CRYPTO") ? getenv("SLOPPY_OTA_CRYPTO") : OT_LIB_MAC; }
/* a fresh key pair, the player told its public half */
static void ot_keys(void)
{
    if (!ots.pkey)
    {
        void *c = dlopen(ot_lib(), RTLD_NOW);
        if (!c) { printf("ota: no OpenSSL 1.1.1 at %s (%s): set SLOPPY_OTA_CRYPTO\n", ot_lib(), dlerror()); assert(c); }
        *(void **)&ots.priv = dlsym(c, "EVP_PKEY_new_raw_private_key");
        *(void **)&ots.getpub = dlsym(c, "EVP_PKEY_get_raw_public_key");
        *(void **)&ots.ctx_new = dlsym(c, "EVP_MD_CTX_new");
        *(void **)&ots.ctx_free = dlsym(c, "EVP_MD_CTX_free");
        *(void **)&ots.ds_init = dlsym(c, "EVP_DigestSignInit");
        *(void **)&ots.ds = dlsym(c, "EVP_DigestSign");
        assert(ots.priv && ots.getpub && ots.ctx_new && ots.ctx_free && ots.ds_init && ots.ds);
        unsigned char seed[32];
        arc4random_buf(seed, sizeof seed);
        ots.pkey = ots.priv(1087, NULL, seed, 32);
        size_t n = 32;
        assert(ots.pkey && ots.getpub(ots.pkey, ot_pub, &n) == 1 && n == 32);
        const char *(*ver)(int) = (const char *(*)(int))dlsym(c, "OpenSSL_version");
        printf("ota: signing and checking with %s (%s), a key pair made for this run\n", ver ? ver(0) : "?", ot_lib());
    }
    memcpy(sl_ota_test_key, ot_pub, 32);
    sl_ota_test_key_set = true;
    sl_ota_crypto_lib = ot_lib();
}
static void ot_sign(const void *m, size_t n, unsigned char sig[64])
{
    void *ctx = ots.ctx_new();
    size_t sn = 64;
    assert(ctx && ots.ds_init(ctx, NULL, NULL, NULL, ots.pkey) == 1 && ots.ds(ctx, sig, &sn, m, n) == 1 && sn == 64);
    ots.ctx_free(ctx);
}

/* ---- files */
static void ot_path(char *b, size_t n, const char *rel) { snprintf(b, n, "%s/%s", sim_root_dir, rel); }
static void ot_sh(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void ot_sh(const char *fmt, ...)
{
    char c[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c, sizeof c, fmt, ap);
    va_end(ap);
    int rc = system(c);
    if (rc) printf("ota: \"%s\" said %d\n", c, rc);
    assert(rc == 0);
}
static void ot_put(const char *full, const void *b, size_t n)
{
    char d[700];
    snprintf(d, sizeof d, "%s", full);
    char *slash = strrchr(d, '/');
    *slash = '\0';
    struct stat st;
    if (stat(d, &st)) ot_sh("mkdir -p '%s'", d);
    FILE *f = fopen(full, "wb");
    assert(f && fwrite(b, 1, n, f) == n && !fclose(f));
}
static char *ot_slurp(const char *full, size_t *n)
{
    FILE *f = fopen(full, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)l + 1);
    assert(b && fread(b, 1, (size_t)l, f) == (size_t)l);
    fclose(f);
    b[l] = '\0';
    if (n) *n = (size_t)l;
    return b;
}
static bool ot_is(const char *rel, const void *want, size_t n)
{
    char p[600];
    size_t got;
    ot_path(p, sizeof p, rel);
    char *b = ot_slurp(p, &got);
    bool same = b && got == n && !memcmp(b, want, n);
    free(b);
    return same;
}
static bool ot_there(const char *rel) { char p[600]; struct stat st; ot_path(p, sizeof p, rel); return !stat(p, &st); }

/* the two releases: 1.0 on the card, 1.1 coming. The program is 300 KB of
 * words that repeat at a distance, so inflate's window is used. */
#define OT_R1_OLD 260000
#define OT_R1_NEW 300000
static char *ot_r1_old, *ot_r1_new;
static const char ot_a_old[] = "codec a, 1.0", ot_a_new[] = "codec a, 1.1, a little longer", ot_gone[] = "a codec 1.1 drops",
                  ot_same[] = "the same in both", ot_rock[] = "a plugin 1.1 brings";
static const char *const ot_user[] = { ".rockbox/gabagool/ota_test_save.dat", "Playlists/ota_test.m3u", ".rockbox/ota_test_playlist_control" };
static char *ot_cfg0;                    /* config.cfg as it was, if there was one */
static size_t ot_cfg0_n;
static void ot_fill(char *b, size_t n, unsigned seed)
{
    /* 1 KB pieces: noise, or a piece from up to 24 KB back (inflate's window
     * at work), so the zip is a few hundred KB, read in many pieces */
    uint32_t x = seed * 2654435761u + 1;
    for (size_t at = 0; at < n; at += 1024)
    {
        size_t l = n - at < 1024 ? n - at : 1024;
        x = x * 1664525u + 1013904223u;
        if (at >= 24 * 1024 && (x >> 28) < 6) memcpy(b + at, b + at - 1024 * (1 + (x >> 8) % 24), l);
        else for (size_t i = 0; i < l; i++) { x = x * 1664525u + 1013904223u; b[at + i] = (char)(x >> 24); }
    }
}
/* the card as 1.0 left it, and the owner's files */
static void ot_card_old(void)
{
    char p[600];
    ot_path(p, sizeof p, ".rockbox/rockbox.r1"); ot_put(p, ot_r1_old, OT_R1_OLD);
    ot_path(p, sizeof p, ".rockbox/codecs/ota_a.codec"); ot_put(p, ot_a_old, sizeof ot_a_old);
    ot_path(p, sizeof p, ".rockbox/codecs/ota_gone.codec"); ot_put(p, ot_gone, sizeof ot_gone);
    ot_path(p, sizeof p, ".rockbox/langs/ota_same.lng"); ot_put(p, ot_same, sizeof ot_same);
    ot_path(p, sizeof p, ".rockbox/rocks/ota_new.rock"); unlink(p);
    ot_path(p, sizeof p, ".rockbox/gabagool/tape/ota_shell.raw"); unlink(p);
    for (unsigned i = 0; i < ARRAYLEN(ot_user); i++) { ot_path(p, sizeof p, ot_user[i]); ot_put(p, ot_user[i], strlen(ot_user[i])); }
    ot_sh("rm -rf '%s/.rockbox/update' '%s/" SL_OTA_UNDO "'", sim_root_dir, sim_root_dir);
    snprintf(sl_ota_running, sizeof sl_ota_running, "1.0");   /* the old build is the one running, whatever this build is */
}
static bool ot_set_old(void)
{
    return ot_is(".rockbox/rockbox.r1", ot_r1_old, OT_R1_OLD) && ot_is(".rockbox/codecs/ota_a.codec", ot_a_old, sizeof ot_a_old) &&
           ot_is(".rockbox/codecs/ota_gone.codec", ot_gone, sizeof ot_gone) && ot_is(".rockbox/langs/ota_same.lng", ot_same, sizeof ot_same) &&
           !ot_there(".rockbox/rocks/ota_new.rock");
}
static bool ot_set_new(void)
{
    return ot_is(".rockbox/rockbox.r1", ot_r1_new, OT_R1_NEW) && ot_is(".rockbox/codecs/ota_a.codec", ot_a_new, sizeof ot_a_new) &&
           !ot_there(".rockbox/codecs/ota_gone.codec") && ot_is(".rockbox/langs/ota_same.lng", ot_same, sizeof ot_same) &&
           ot_is(".rockbox/rocks/ota_new.rock", ot_rock, sizeof ot_rock);
}
static void ot_user_untouched(void)
{
    for (unsigned i = 0; i < ARRAYLEN(ot_user); i++) assert(ot_is(ot_user[i], ot_user[i], strlen(ot_user[i])));
    char p[600];
    size_t n;
    ot_path(p, sizeof p, ".rockbox/config.cfg");
    char *now = ot_slurp(p, &n);
    assert(!ot_cfg0 == !now && (!now || (n == ot_cfg0_n && !memcmp(now, ot_cfg0, n))));
    free(now);
}

/* the releases as zips, the update as a release makes it */
static char *ot_man, *ot_zip;             /* the 1.1 update's manifest and zip */
static size_t ot_man_n, ot_zip_n;
static void ot_release(const char *dir, bool new)
{
    char p[600];
    ot_sh("rm -rf '%s' && mkdir -p '%s'", dir, dir);
    snprintf(p, sizeof p, "%s/.rockbox/rockbox.r1", dir); ot_put(p, new ? ot_r1_new : ot_r1_old, new ? OT_R1_NEW : OT_R1_OLD);
    snprintf(p, sizeof p, "%s/.rockbox/codecs/ota_a.codec", dir); ot_put(p, new ? ot_a_new : ot_a_old, new ? sizeof ot_a_new : sizeof ot_a_old);
    snprintf(p, sizeof p, "%s/.rockbox/langs/ota_same.lng", dir); ot_put(p, ot_same, sizeof ot_same);
    if (new) { snprintf(p, sizeof p, "%s/.rockbox/rocks/ota_new.rock", dir); ot_put(p, ot_rock, sizeof ot_rock); }
    else { snprintf(p, sizeof p, "%s/.rockbox/codecs/ota_gone.codec", dir); ot_put(p, ot_gone, sizeof ot_gone); }
    /* what a release also carries and an update must leave */
    snprintf(p, sizeof p, "%s/.rockbox/gabagool/gabagool.wav", dir); ot_put(p, "RIFF", 4);
    if (new) { snprintf(p, sizeof p, "%s/.rockbox/gabagool/tape/ota_shell.raw", dir); ot_put(p, "TAPE", 4); }
    snprintf(p, sizeof p, "%s/Games/Put mario.gbc here.txt", dir); ot_put(p, "x", 1);
    ot_sh("cd '%s' && rm -f ../%s.zip && COPYFILE_DISABLE=1 zip -qrX ../%s.zip .rockbox Games", dir, new ? "new" : "old", new ? "new" : "old");
}
static void ot_make(void)
{
    if (ot_man) return;
    ot_r1_old = malloc(OT_R1_OLD); ot_r1_new = malloc(OT_R1_NEW);
    ot_fill(ot_r1_old, OT_R1_OLD, 1); ot_fill(ot_r1_new, OT_R1_NEW, 2);
    ot_release(OT_W "/old", false);
    ot_release(OT_W "/new", true);
    FILE *f = fopen(OT_W "/notes.json", "w");
    fputs("{\"en\":\"Game on then: Sudoku hints and a faster All list.\",\"he\":\"\\u05de\\u05e9\\u05d7\\u05e7\\u05d9\\u05dd \\u05d7\\u05d3\\u05e9\\u05d9\\u05dd.\"}", f);
    fclose(f);
    ot_sh("python3 -I %s build --zip " OT_W "/new.zip --from " OT_W "/old.zip --version 1.1 --min-from 1.0 --build-date 2026-10-29 "
          "--notes " OT_W "/notes.json -o " OT_W "/u11 > /dev/null", OT_TOOL);
    ot_man = ot_slurp(OT_W "/u11.manifest.json", &ot_man_n);
    ot_zip = ot_slurp(OT_W "/u11.payload.zip", &ot_zip_n);
    assert(ot_man && ot_zip);
    assert(!strstr(ot_man, "sloppy/") && !strstr(ot_man, "gabagool/gabagool.wav") && !strstr(ot_man, "Games/") && !strstr(ot_man, "ota_same"));
    assert(strstr(ot_man, "\".rockbox/gabagool/tape/ota_shell.raw\""));   /* program art in the owner's folder goes in */
    assert(strstr(ot_man, "\"remove\":[\".rockbox/codecs/ota_gone.codec\"]"));
    /* signed here, packed by the tool */
    unsigned char sig[64];
    ot_sign(ot_man, ot_man_n, sig);
    ot_put(OT_W "/u11.manifest.sig", sig, 64);
    ot_sh("python3 -I %s pack " OT_W "/u11 > /dev/null", OT_TOOL);
}
static char *ot_sub(const char *s, const char *a, const char *b)   /* s with the first a made b */
{
    const char *at = strstr(s, a);
    assert(at);
    size_t n = strlen(s) - strlen(a) + strlen(b);
    char *o = malloc(n + 1);
    memcpy(o, s, (size_t)(at - s));
    strcpy(o + (at - s), b);
    strcat(o, at + strlen(a));
    return o;
}
/* an update file at the card's top, from a manifest; flags: 1 a bad
 * signature, 2 cut short, 4 a byte of the zip changed */
static void ot_drop(const char *name, const char *man, int flags)
{
    char p[600];
    ot_sh("rm -f '%s'/*.gbupdate", sim_root_dir);
    size_t mn = strlen(man), n = 20 + mn + 64 + ot_zip_n;
    unsigned char *b = malloc(n);
    memcpy(b, "GBUPDATE\x01\0\0\0", 12);
    for (int i = 0; i < 4; i++) { b[12 + i] = (unsigned char)(mn >> 8 * i); b[16 + i] = (unsigned char)(64 >> 8 * i); }
    memcpy(b + 20, man, mn);
    ot_sign(man, mn, b + 20 + mn);
    if (flags & 1) b[20 + mn + 5] ^= 0x40;
    memcpy(b + 20 + mn + 64, ot_zip, ot_zip_n);
    if (flags & 4) b[20 + mn + 64 + 40] ^= 0x01;
    ot_path(p, sizeof p, name);
    ot_put(p, b, flags & 2 ? n - 300 : n);
    free(b);
}
/* the internet the online check sees: the release's text and its update file */
static const char *ot_net_feed, *ot_net_u;
static size_t ot_net_n;
static int ot_net_cut;
static char ot_net_asked[1024];
static int ot_net(const char *url, char *out, size_t cap, const char *path)
{
    (void)path;
    if (strlen(ot_net_asked) + strlen(url) + 2 < sizeof ot_net_asked) { strcat(ot_net_asked, url); strcat(ot_net_asked, "\n"); }
    if (strstr(url, SL_OTA_FEED_NAME)) { snprintf(out, cap, "%s", ot_net_feed); return strncmp(ot_net_feed, "GBFEED1", 7) ? 404 : 200; }
    if (strstr(url, ".gbupdate") && ot_net_u && ot_net_n <= cap)
    {
        size_t give = ot_net_cut ? ot_net_n / 2 : ot_net_n;
        memcpy(out, ot_net_u, give);
        sl_net_http_fake_len = give;
        return 200;
    }
    return 404;
}
static struct sl_ota_status ot_net_wait(void)
{
    struct sl_ota_status s;
    for (uint64_t t0 = h_ms(); h_ms() - t0 < 20000; )
    {
        sl_ota_status(&s);
        if (s.net != SL_OTA_NET_CHECKING && s.net != SL_OTA_NET_DOWNLOADING && s.state != SL_OTA_RECEIVING) { usleep(5000); sl_ota_status(&s); return s; }
        frame(20);
        usleep(2000);
    }
    assert(!"the online check never settled");
    return s;
}
static void ot_wait(void)
{
    for (uint64_t t0 = h_ms(); h_ms() - t0 < 20000; )
    {
        struct sl_ota_status s;
        sl_ota_status(&s);
        if (!sl_ota_busy() && s.state != SL_OTA_LOOKING && s.state != SL_OTA_WORKING) return;
        frame(20);
        usleep(2000);
    }
    assert(!"the update's worker never settled");
}
static struct sl_ota_status ot_scan(void)
{
    struct sl_ota_status s;
    sl_ota_scan();
    usleep(1000);
    ot_wait();
    sl_ota_status(&s);
    return s;
}
static struct sl_ota_status ot_install(void)
{
    struct sl_ota_status s;
    assert(sl_ota_install());
    ot_wait();
    sl_ota_status(&s);
    return s;
}
/* a start: the build on the card's rockbox.r1 is the one the boot menu runs */
static struct sl_ota_status ot_restart(void)
{
    struct sl_ota_status s;
    sl_ota_test_reset();
    ot_keys();
    snprintf(sl_ota_running, sizeof sl_ota_running, "%s", ot_is(".rockbox/rockbox.r1", ot_r1_new, OT_R1_NEW) ? "1.1" : "1.0");
    sl_ota_cut_after = 0;
    sl_ota_boot();
    sl_ota_status(&s);
    return s;
}
static char *ot_journal(void) { char p[600]; ot_path(p, sizeof p, ".rockbox/update/journal"); return ot_slurp(p, NULL); }
static void ot_stage_good(void)
{
    ot_card_old();
    snprintf(sl_ota_running, sizeof sl_ota_running, "1.0");
    sl_ota_test_reset();
    ot_keys();
    ot_drop("GabagoolOS 1.1.gbupdate", ot_man, 0);
    struct sl_ota_status s = ot_scan();
    assert(s.state == SL_OTA_FOUND);
    s = ot_install();
    assert(s.state == SL_OTA_READY);
}

/* ---- the phone remote's upload */
static int ot_post(const void *b, size_t n, size_t send_n, char *answer, size_t an)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(SL_REMOTE_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);   /* a refusal closes early: the rest of the body is not a crash */
    assert(s >= 0 && !connect(s, (struct sockaddr *)&a, sizeof a));
    char h[256];
    int hn = snprintf(h, sizeof h, "POST /update HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/octet-stream\r\nContent-Length: %zu\r\n%s\r\n", n, rm_cookie);
    send(s, h, (size_t)hn, 0);
    size_t at = 0;
    int got = 0;
    while (at < send_n)
    {
        ssize_t w = send(s, (const char *)b + at, send_n - at > 8192 ? 8192 : send_n - at, MSG_DONTWAIT);
        if (w > 0) at += (size_t)w;
        else if (errno != EAGAIN) break;
        frame(5);
        usleep(500);
    }
    if (send_n < n) { close(s); return 0; }   /* the phone went away part way */
    for (uint64_t until = h_ms() + 8000; h_ms() < until && got < (int)an - 1; )
    {
        ssize_t r = recv(s, answer + got, an - 1 - (size_t)got, MSG_DONTWAIT);
        if (r > 0) { got += (int)r; continue; }
        if (r == 0) break;
        frame(5);
        usleep(1000);
    }
    answer[got] = '\0';
    close(s);
    return atoi(answer + 9);
}

/* GitHub's answer to a release's "latest/download" link: a 302 with 5.6 KB of head,
 * one line of it over 4 KB, and a 900-letter Location on another host. */
static int ot_gh_lfd, ot_gh_port;
static void *ot_gh_server(void *unused)
{
    (void)unused;
    for (int turn = 0; turn < 4; turn++)   /* latest, asset, latest again (refused there), one to end on */
    {
        int c = accept(ot_gh_lfd, NULL, NULL);
        if (c < 0) break;
        char req[4096];
        ssize_t n = recv(c, req, sizeof req - 1, 0);
        req[n > 0 ? n : 0] = '\0';
        static char out[12000];
        int o = 0;
        if (!strncmp(req, "GET /latest", 11))
        {
            o += snprintf(out + o, sizeof out - o, "HTTP/1.1 302 Found\r\nContent-Security-Policy: ");
            for (int i = 0; i < 4200; i++) out[o++] = "default-src 'none'; "[i % 20];
            o += snprintf(out + o, sizeof out - o, "\r\nVary: X-PJAX\r\nX-Padding: ");
            for (int i = 0; i < 900; i++) out[o++] = 'p';
            o += snprintf(out + o, sizeof out - o, "\r\nLocation: http://localhost:%d/asset?sig=", ot_gh_port);
            for (int i = 0; i < 880; i++) out[o++] = "abcdefghij"[i % 10];
            o += snprintf(out + o, sizeof out - o, "\r\nContent-Length: 0\r\n\r\n");
        }
        else if (!strncmp(req, "GET /asset?sig=", 15) && strlen(req) > 880)
            o = snprintf(out, sizeof out, "HTTP/1.1 200 OK\r\nContent-Length: 27\r\n\r\nGBFEED1\nversion 9.9\nthe end");
        else o = snprintf(out, sizeof out, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
        send(c, out, (size_t)o, 0);
        close(c);
    }
    return NULL;
}
struct ot_fb { char *b; size_t cap, len; };
static bool ot_fb_sink(void *ctx, const char *d, size_t n)
{
    struct ot_fb *f = ctx;
    if (n > f->cap - 1 - f->len) n = f->cap - 1 - f->len;
    memcpy(f->b + f->len, d, n);
    f->len += n;
    f->b[f->len] = '\0';
    return true;
}
static void ot_github_shape(void)
{
    ot_gh_lfd = sb_listen(&ot_gh_port);
    assert(!listen(ot_gh_lfd, 4));
    pthread_t th;
    assert(!pthread_create(&th, NULL, ot_gh_server, NULL));
    int (*kept)(struct sl_net_req *) = sl_net_req_fake;
    sl_net_req_fake = NULL;               /* the client itself, to the server above */
    char url[80], t[256] = "";
    snprintf(url, sizeof url, "http://127.0.0.1:%d/latest/download/feed.txt", ot_gh_port);
    struct ot_fb fb = { t, sizeof t, 0 };
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    r.method = "GET"; r.url = url; r.ua = "GabagoolOS/test"; r.timeout_ms = 5000; r.sink = ot_fb_sink; r.ctx = &fb;
    int status = sl_net_http_req(&r);
    assert(status == 200 && !strcmp(t, "GBFEED1\nversion 9.9\nthe end"));
    /* a request that carries a sign-in still goes nowhere but its own host */
    r.headers = "Authorization: Token secret\r\n";
    fb.len = 0; t[0] = '\0';
    assert(sl_net_http_req(&r) == 310 && !t[0]);
    /* the server.s last turn */
    r.headers = NULL; snprintf(url, sizeof url, "http://127.0.0.1:%d/none", ot_gh_port);
    assert(sl_net_http_req(&r) == 404);
    pthread_join(th, NULL);
    close(ot_gh_lfd);
    sl_net_req_fake = kept;
    printf("PASS: updates: a redirect shaped like GitHub's (5.6 KB of head, a 900-letter link to another host) is followed; one with a sign-in is not.\n");
}
/* the swap's stand-ins: what is on the screen when it starts */
static int ot_lv_swaps, ot_lv_opa, ot_lv_ret;
static int ot_lv_swap(void)
{
    ot_lv_swaps++;
    static const char say[] = "Finishing the update\xe2\x80\xa6";
    bool banner = global_settings.sloppy_notifications != 0;
    ot_lv_opa = banner ? (nb.id && !strcmp(lv_label_get_text(nb.title), say) ? lv_obj_get_style_opa(nb.obj, 0) : -1)
                       : (pop.up && !strcmp(lv_label_get_text(pop.title), say) ? lv_obj_get_style_opa(pop.obj, 0) : -1);
    assert(!sl_beat_ms);                 /* no freeze: the watchdog is held */
    return ot_lv_ret;
}
static void ot_tests(void)
{
    ot_github_shape();
    struct sl_ota_status s;
    char p[600], ans[512];
    ot_sh("rm -rf " OT_W " && mkdir -p " OT_W " '%s/.rockbox' '%s/Playlists'", sim_root_dir, sim_root_dir);
    ot_path(p, sizeof p, ".rockbox/config.cfg");
    ot_cfg0 = ot_slurp(p, &ot_cfg0_n);
    ot_keys();
    ot_make();
    printf("ota: the update: manifest %zu bytes, zip %zu bytes\n", ot_man_n, ot_zip_n);

    /* ---- nothing at the top: nothing found */
    ot_card_old();
    ot_sh("rm -f '%s'/*.gbupdate", sim_root_dir);
    s = ot_scan();
    assert(s.state == SL_OTA_NONE && s.key && s.crypto);

    /* ---- the build with no key refuses everything, and says so */
    sl_ota_test_key_set = false;
    ot_drop("GabagoolOS 1.1.gbupdate", ot_man, 0);
    s = ot_scan();
    assert(!s.key && s.state == SL_OTA_REJECTED && s.why == SL_OTA_E_NOKEY);
    assert(!sl_ota_install());
    update_page(); frame(300);
    assert(has_text(lv_screen_active(), sl_tr("This build can't check updates")));
    page_pop(); frame(300);
    ot_keys();
    printf("PASS: ota: a build with no release key checks nothing and installs nothing.\n");

    /* ---- the player's OpenSSL without Ed25519 (or none): nothing installed */
    sl_ota_test_reset();
    sl_ota_crypto_lib = "/nonexistent/libcrypto.so.1.1";
    s = ot_scan();
    assert(s.state == SL_OTA_REJECTED && s.why == SL_OTA_E_NOCRYPTO && !s.crypto);
    sl_ota_test_reset();
    ot_keys();
    printf("PASS: ota: no OpenSSL with Ed25519: refused, the page says so.\n");

    /* ---- as the release script writes it: nothing to remove, no notes. An empty
     * list or object must not read as a broken manifest. */
    {
        char *m1 = ot_sub(ot_man, "\"remove\":[\".rockbox/codecs/ota_gone.codec\"]", "\"remove\":[]");
        char *n0 = strstr(m1, "\"notes\":{"), *n1 = n0 ? strchr(n0, '}') : NULL;
        assert(strstr(m1, "\"remove\":[]") && n0 && n1);
        memmove(n0 + 9, n1, strlen(n1) + 1);              /* "notes":{} */
        assert(strstr(m1, "\"notes\":{}"));
        ot_card_old();
        ot_drop("GabagoolOS 1.1.gbupdate", m1, 0);
        s = ot_scan();
        if (s.state != SL_OTA_FOUND) printf("ota: empty remove and notes: state %d why %d\n", s.state, s.why);
        assert(s.state == SL_OTA_FOUND && s.files >= 1);
        free(m1);
        printf("PASS: ota: a manifest with nothing to remove and no notes, as every release has, is taken.\n");
    }

    /* ---- the broken ones: each rejected, nothing on the card changed */
    {
        struct { const char *what; char *man; int flags, why; bool at_install; } bad[] = {
            { "a bad signature", ot_man, 1, SL_OTA_E_NOTOURS, false },
            { "an older version", ot_sub(ot_man, "\"version\":\"1.1\"", "\"version\":\"0.9\""), 0, SL_OTA_E_OLDER, false },
            { "min_from too high", ot_sub(ot_man, "\"min_from\":\"1.0\"", "\"min_from\":\"1.5\""), 0, SL_OTA_E_MINFROM, false },
            { "a file's hash wrong", NULL, 0, SL_OTA_E_DAMAGED, true },
            { "the file cut short", ot_man, 2, SL_OTA_E_DAMAGED, false },
            { "a byte of the zip changed", ot_man, 4, SL_OTA_E_DAMAGED, true },
            { "a file outside .rockbox", ot_sub(ot_man, "\".rockbox/rocks/ota_new.rock\"", "\"Music/ota_new.rock\""), 0, SL_OTA_E_PATH, false },
            { "a climb out with ..", ot_sub(ot_man, "\".rockbox/rocks/ota_new.rock\"", "\".rockbox/../ota_new.rock\""), 0, SL_OTA_E_PATH, false },
            { "the owner's saves", ot_sub(ot_man, "\".rockbox/rocks/ota_new.rock\"", "\".rockbox/gabagool/pet.dat\""), 0, SL_OTA_E_PATH, false },
            { "config.cfg", ot_sub(ot_man, "\".rockbox/rocks/ota_new.rock\"", "\".rockbox/config.cfg\""), 0, SL_OTA_E_PATH, false },
            { "a remove outside", ot_sub(ot_man, "\"remove\":[\".rockbox/codecs/ota_gone.codec\"]", "\"remove\":[\"Music/song.flac\"]"), 0, SL_OTA_E_PATH, false },
            { "not a manifest", ot_sub(ot_man, "\"product\":\"GabagoolOS\"", "\"product\":\"OtherOS\""), 0, SL_OTA_E_NOTOURS, false },
        };
        /* a file's hash wrong: the first file's first hex digit */
        {
            char *at = strstr(strstr(ot_man, "\"files\""), "\"sha256\":\"") + 10;
            bad[3].man = strdup(ot_man);
            bad[3].man[at - ot_man] = *at == '0' ? '1' : '0';
        }
        for (unsigned i = 0; i < ARRAYLEN(bad); i++)
        {
            ot_card_old();
            ot_drop("GabagoolOS 1.1.gbupdate", bad[i].man, bad[i].flags);
            s = ot_scan();
            if (bad[i].at_install) { assert(s.state == SL_OTA_FOUND); s = ot_install(); }
            /* an older one on the card is no error: it is left alone, and the page goes on offering the check online */
            bool quiet = bad[i].why == SL_OTA_E_OLDER;
            if (s.state != (quiet ? SL_OTA_NONE : SL_OTA_REJECTED) || s.why != (quiet ? SL_OTA_OK : bad[i].why)) printf("ota: %s: state %d why %d\n", bad[i].what, s.state, s.why);
            assert(quiet ? s.state == SL_OTA_NONE && s.why == SL_OTA_OK && ot_there("GabagoolOS 1.1.gbupdate") : s.state == SL_OTA_REJECTED && s.why == bad[i].why);
            if (quiet)
            {
                update_page(); frame(300);
                assert(has_text(lv_screen_active(), sl_tr("Check for updates")) && !has_text(lv_screen_active(), sl_tr("Look again")));
                page_pop(); frame(300);
            }
            assert(ot_set_old() && !ot_there(".rockbox/update/stage/plan") && !ot_there(".rockbox/update/journal"));
            ot_user_untouched();
            if (bad[i].man != ot_man) free(bad[i].man);
        }
        /* the words for each, in the page */
        update_page(); frame(300);
        assert(has_text(lv_screen_active(), sl_tr("This file isn't a GabagoolOS update")));
        page_pop(); frame(300);
    }
    printf("PASS: ota: a bad signature, an older version, min_from too high, a wrong hash, a cut file, a changed zip and "
           "files outside .rockbox are each refused; the card is as it was.\n");

    /* ---- a deflate stream ending under a code's width after its last code: inflate reads
     * a whole code's width (up to 15 bits) first and must not fail (-33) at the file's end.
     * Six bytes over 0x8f: a fixed block whose end code stops 7 bits before the last byte. */
    {
        static const char tail[] = "\xa0\xb1\xc2\xd3\xe4\xf5";
        ot_sh("rm -rf " OT_W "/tail && cp -R " OT_W "/new " OT_W "/tail");
        ot_put(OT_W "/tail/.rockbox/rocks/ota_tail.rock", tail, sizeof tail - 1);
        ot_sh("cd " OT_W "/tail && rm -f ../tail.zip && COPYFILE_DISABLE=1 zip -qrX ../tail.zip .rockbox Games");
        ot_sh("python3 -I %s build --zip " OT_W "/tail.zip --from " OT_W "/old.zip --version 1.1 --min-from 1.0 --build-date 2026-10-29 "
              "-o " OT_W "/ut > /dev/null", OT_TOOL);
        const char *name = ".rockbox/rocks/ota_tail.rock";
        size_t mn, zn;
        char *z = ot_slurp(OT_W "/ut.payload.zip", &zn);
        assert(z);
        /* the tool puts that file in stored (make-update.py runs every stream through the player's inflate) */
        const unsigned char *lh = memmem(z, zn, name, strlen(name));
        assert(lh && lh - (const unsigned char *)z >= 30 && !memcmp(lh - 30, "PK\3\4", 4) && (lh - 30)[8] == 0);
        free(z);
        /* an update from a tool before that deflates it all: the payload made again so, the manifest told */
        static const char deflate_all[] =
            "import hashlib, json, sys, zipfile\n"
            "w = sys.argv[1]\n"
            "with zipfile.ZipFile(w + '.payload.zip') as z: put = {i.filename: z.read(i) for i in z.infolist()}\n"
            "with zipfile.ZipFile(w + '.payload.zip', 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:\n"
            "    for p in sorted(put):\n"
            "        i = zipfile.ZipInfo(p, (2026, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED; z.writestr(i, put[p])\n"
            "zb = open(w + '.payload.zip', 'rb').read()\n"
            "m = json.load(open(w + '.manifest.json', encoding='utf-8'))\n"
            "m['zip']['size'] = len(zb); m['zip']['sha256'] = hashlib.sha256(zb).hexdigest()\n"
            "open(w + '.manifest.json', 'wb').write(json.dumps(m, ensure_ascii=False, separators=(',', ':')).encode('utf-8'))\n";
        ot_put(OT_W "/deflate_all.py", deflate_all, sizeof deflate_all - 1);
        ot_sh("python3 -I " OT_W "/deflate_all.py " OT_W "/ut");
        char *m = ot_slurp(OT_W "/ut.manifest.json", &mn);
        z = ot_slurp(OT_W "/ut.payload.zip", &zn);
        assert(m && z);
        unsigned char sig[64];
        ot_sign(m, mn, sig);
        ot_put(OT_W "/ut.manifest.sig", sig, 64);
        ot_sh("python3 -I %s pack " OT_W "/ut > /dev/null", OT_TOOL);
        /* the stream as deflated, fed to inflate to its last byte and no further: it fails */
        lh = memmem(z, zn, name, strlen(name));
        assert(lh && lh - (const unsigned char *)z >= 30);
        lh -= 30;
        uint32_t cs = lh[18] | lh[19] << 8 | (uint32_t)lh[20] << 16 | (uint32_t)lh[21] << 24;
        assert(!memcmp(lh, "PK\3\4", 4) && lh[8] == 8 && cs);
        void *it = malloc(inflate_size);
        char out[64];
        struct inflate_bufferctx in = { (void *)(lh + 30 + (lh[26] | lh[27] << 8) + (lh[28] | lh[29] << 8)), NULL }, o = { out, out + sizeof out };
        in.end = (char *)in.buf + cs;
        int rc = inflate(it, INFLATE_RAW, inflate_buffer_reader, &in, inflate_buffer_writer, &o);
        if (rc != -33) printf("ota: the stream that ends short: inflate gave %d, not -33 (the compressor changed?)\n", rc);
        assert(rc == -33);
        free(it);
        /* and the update with it installs */
        ot_card_old();
        sl_ota_test_reset();
        ot_keys();
        ot_sh("rm -f '%s'/*.gbupdate && cp " OT_W "/ut.gbupdate '%s/GabagoolOS 1.1.gbupdate'", sim_root_dir, sim_root_dir);
        s = ot_scan();
        assert(s.state == SL_OTA_FOUND && s.files == 5);
        s = ot_install();
        if (s.state != SL_OTA_READY || s.changed != 5) printf("ota: the stream that ends short: state %d why %d changed %d\n", s.state, s.why, s.changed);
        assert(s.state == SL_OTA_READY && s.changed == 5);
        assert(ot_is(".rockbox/update/stage/.rockbox/rocks/ota_tail.rock", tail, sizeof tail - 1) && ot_set_old());
        ot_user_untouched();
        free(m); free(z);
        ot_card_old();
        sl_ota_test_reset();
        ot_keys();
    }
    printf("PASS: ota: a file whose deflate stream ends less than a code's width after its last code (as 1.2.8's cube.rock) installs.\n");

    /* ---- found: what it is, its notes in the player's language */
    ot_card_old();
    ot_drop("GabagoolOS 1.1.gbupdate", ot_man, 0);
    sl_ota_lang("en");
    s = ot_scan();
    assert(s.state == SL_OTA_FOUND && !strcmp(s.version, "1.1") && !strcmp(s.min_from, "1.0") && !strcmp(s.file, "GabagoolOS 1.1.gbupdate"));
    assert(strstr(s.notes, "Sudoku hints") && s.files == 4 && s.size == 20 + ot_man_n + 64 + ot_zip_n);
    sl_ota_lang("he");
    s = ot_scan();
    assert(!strncmp(s.notes, "\xd7\x9e\xd7\xa9\xd7\x97\xd7\xa7", 8));
    sl_ota_lang("fr");                    /* none in French: English */
    s = ot_scan();
    assert(strstr(s.notes, "Sudoku hints"));
    sl_ota_lang("en");
    /* the same version as running is the one installed: quiet */
    snprintf(sl_ota_running, sizeof sl_ota_running, "1.1");
    s = ot_scan();
    assert(s.state == SL_OTA_NONE);
    snprintf(sl_ota_running, sizeof sl_ota_running, "1.0");
    printf("PASS: ota: an update at the card's top is found, with its version, size and notes in the player's language.\n");

    /* ---- not enough space: the MB needed, nothing written */
    s = ot_scan();
    sl_ota_free_fake = 100 * 1024;
    s = ot_install();
    assert(s.state == SL_OTA_REJECTED && s.why == SL_OTA_E_SPACE && s.need > (2u << 20));
    assert(!ot_there(".rockbox/update/stage") && ot_set_old());
    sl_ota_free_fake = -1;
    printf("PASS: ota: not enough space: refused before anything is written, with how much more.\n");

    /* ---- USB mode part way through: stopped, nothing half-staged, back after */
    s = ot_scan();
    assert(s.state == SL_OTA_FOUND);
    sl_ota_slow_ms = 40;
    assert(sl_ota_install());
    for (uint64_t t0 = h_ms(); h_ms() - t0 < 5000; usleep(2000)) { sl_ota_status(&s); if (s.state == SL_OTA_WORKING && s.done) break; }
    assert(s.state == SL_OTA_WORKING);
    sl_ota_hold(true);
    ot_wait();
    sl_ota_status(&s);
    assert(s.state == SL_OTA_REJECTED && s.why == SL_OTA_E_USB && !ot_there(".rockbox/update/stage/plan") && ot_set_old());
    assert(!sl_ota_install());
    sl_ota_slow_ms = 0;
    sl_ota_hold(false);
    ot_wait();
    sl_ota_status(&s);
    assert(s.state == SL_OTA_FOUND);
    printf("PASS: ota: USB mode stops a check part way; nothing half-staged stays, and the update is found again after.\n");

    /* ---- installed from the card: checked, staged, and the memory given back */
    {
        malloc_statistics_t m0, m1;
        malloc_zone_statistics(NULL, &m0);
        s = ot_install();
        assert(s.state == SL_OTA_READY && s.changed == 4);
        malloc_zone_statistics(NULL, &m1);
        long after = ((long)m1.size_in_use - (long)m0.size_in_use) / 1024;
        printf("ota: memory: the engine's state %u KB always; %ld KB left after a check and stage of %zu KB\n",
               (unsigned)(sl_ota_test_static_bytes() / 1024), after, ot_zip_n / 1024);
#if !__has_feature(address_sanitizer)
        assert(after < 16);
#endif
    }
    assert(ot_set_old());                 /* staged, not swapped: nothing changed yet */
    assert(ot_is(".rockbox/update/stage/.rockbox/rockbox.r1", ot_r1_new, OT_R1_NEW) && !ot_there(".rockbox/update/stage/.rockbox/langs/ota_same.lng"));
    s = ot_restart();                     /* a power off before Restart: still ready */
    s = ot_scan();
    assert(s.state == SL_OTA_READY && !strcmp(s.version, "1.1"));
    update_page(); frame(300);
    assert(has_text(lv_screen_active(), sl_tr("Verified")) && has_text(lv_screen_active(), sl_tr("Restart to update")));
    page_pop(); frame(300);
    /* the no-key build will not swap a staged one either */
    sl_ota_test_key_set = false;
    assert(sl_ota_swap() == SL_OTA_E_NOKEY && ot_set_old());
    ot_keys();
    {   /* a byte of the staged program lost on the card since: said, nothing swapped */
        char p[600]; ot_path(p, sizeof p, ".rockbox/update/stage/.rockbox/rockbox.r1");
        char c, d; FILE *f = fopen(p, "r+b"); assert(f && !fseek(f, 1000, SEEK_SET) && fread(&c, 1, 1, f) == 1); d = (char)(c ^ 4);
        assert(!fseek(f, 1000, SEEK_SET) && fwrite(&d, 1, 1, f) == 1 && !fclose(f));
        assert(sl_ota_swap() == SL_OTA_E_DAMAGED && ot_set_old() && !ot_there(SL_OTA_UNDO));
        f = fopen(p, "r+b"); assert(f && !fseek(f, 1000, SEEK_SET) && fwrite(&c, 1, 1, f) == 1 && !fclose(f));
    }
    printf("PASS: ota: checked and staged: only the files that differ, nothing in place yet, ready after a restart too.\n");

    /* ---- the swap, and the start after it */
    assert(sl_ota_swap() == 0);
    assert(ot_set_new() && ot_there(SL_OTA_UNDO) && ot_is(".rockbox/update/prev/.rockbox/rockbox.r1", ot_r1_old, OT_R1_OLD));
    assert(ot_is(".rockbox/update/prev/.rockbox/codecs/ota_gone.codec", ot_gone, sizeof ot_gone));
    ot_user_untouched();
    s = ot_restart();
    assert(!strcmp(sl_ota_running, "1.1") && s.trial && !strcmp(s.updated_to, "1.1") && s.prev && !strcmp(s.prev_version, "1.0") && !s.restart);
    up_since_ms = 0;
    {
        int on0 = global_settings.sloppy_notifications;
        global_settings.sloppy_notifications = 1;
        notes_load();
        up_poll();
        assert(e_note_has("Updated to GabagoolOS 1.1"));
        global_settings.sloppy_notifications = on0;
        pop_hide_now();
    }
    sl_ota_status(&s);
    assert(!s.updated_to[0]);
    sl_ota_healthy();
    { char *j = ot_journal(); assert(j && strstr(j, "S committed\n")); free(j); }
    assert(!ot_there(SL_OTA_UNDO) && !ot_there("GabagoolOS 1.1.gbupdate"));
    sl_ota_status(&s);
    assert(!s.trial && s.prev);
    s = ot_scan();
    assert(s.state == SL_OTA_NONE && strstr(s.notes, "Sudoku"));   /* What's new, of what is installed */
    printf("PASS: ota: Restart to update swaps it in, the program last; the next start is on 1.1, says so once, keeps it after it is healthy.\n");

    /* ---- Previous version: 1.0 back, the owner's files as they were */
    assert(sl_ota_revert() == 0);
    assert(ot_set_old() && !ot_there(".rockbox/update/journal") && !ot_there(".rockbox/update/prev/.rockbox/rockbox.r1"));
    ot_user_untouched();
    s = ot_restart();
    assert(!strcmp(sl_ota_running, "1.0") && !s.prev && !s.trial && !s.restart);
    printf("PASS: ota: Previous version puts 1.0 back whole.\n");

    /* ---- a power cut at every step of the swap: the next start finishes it */
    int steps = 0;
    for (int k = 1; k < 60; k++)
    {
        ot_stage_good();
        sl_ota_cut_after = k;
        int r = sl_ota_swap();
        sl_ota_cut_after = 0;
        if (r == 0) { steps = k - 1; break; }
        assert(r == SL_OTA_E_STOPPED);
        bool began = ot_there(".rockbox/update/journal");
        s = ot_restart();
        char *j = ot_journal();
        bool trial = j && strstr(j, "S trial\n");
        free(j);
        /* either the old set whole and no journal, or the new set whole on trial */
        if (!(trial ? ot_set_new() : ot_set_old() && !ot_there(".rockbox/update/journal")))
            printf("ota: cut after %d steps: began %d trial %d\n", k, began, trial);
        assert(trial ? ot_set_new() : ot_set_old() && !ot_there(".rockbox/update/journal"));
        assert(trial == ot_there(SL_OTA_UNDO));
        if (trial && strcmp(sl_ota_running, "1.1"))
        {
            assert(s.restart);            /* 1.0 finished the swap: once, the restart that starts 1.1 */
            s = ot_restart();
            assert(!s.restart && s.trial && !strcmp(sl_ota_running, "1.1"));
        }
        ot_user_untouched();
    }
    assert(steps > 10);
    printf("PASS: ota: a power cut after each of the swap's %d steps: the next start has the old set or the new one, whole.\n", steps);

    /* ---- a staged file gone before a cut swap is finished: rolled back */
    ot_stage_good();
    sl_ota_cut_after = 9;                 /* past "S swapping", before the program */
    assert(sl_ota_swap() == SL_OTA_E_STOPPED);
    ot_path(p, sizeof p, ".rockbox/update/stage/.rockbox/rockbox.r1");
    assert(!unlink(p));
    s = ot_restart();
    assert(ot_set_old() && !ot_there(".rockbox/update/journal") && !ot_there(SL_OTA_UNDO) && !s.restart);
    ot_user_untouched();
    printf("PASS: ota: a swap that can't be finished is rolled back: 1.0 whole.\n");

    /* ---- a cut at every step of Previous version */
    int rsteps = 0;
    for (int k = 1; k < 60; k++)
    {
        ot_stage_good();
        assert(sl_ota_swap() == 0);
        s = ot_restart();
        assert(s.prev);
        sl_ota_cut_after = k;
        int r = sl_ota_revert();
        sl_ota_cut_after = 0;
        if (r == 0) { rsteps = k - 1; break; }
        s = ot_restart();
        bool back = ot_set_old();
        assert(back || ot_set_new());
        if (back && strcmp(sl_ota_running, "1.0")) { assert(s.restart); s = ot_restart(); assert(!s.restart); }
        if (!back) assert(s.prev || ot_there(SL_OTA_UNDO));   /* never began: still undoable */
        ot_user_untouched();
    }
    assert(rsteps > 5);
    printf("PASS: ota: a power cut after each of Previous version's %d steps leaves 1.1 or 1.0 whole.\n", rsteps);

    /* ---- the boot menu's way back: the undo script, run by sh, at any step */
    for (int k = 7; k < 30; k += 4)
    {
        ot_stage_good();
        sl_ota_cut_after = k;
        sl_ota_swap();
        sl_ota_cut_after = 0;
        if (!ot_there(SL_OTA_UNDO)) continue;
        ot_sh("cd / && /bin/sh '%s/" SL_OTA_UNDO "' > /dev/null", sim_root_dir);
        assert(ot_set_old() && !ot_there(SL_OTA_UNDO));
        s = ot_restart();
        assert(!ot_there(".rockbox/update/journal") && !s.prev && !s.restart && ot_set_old());
        ot_user_untouched();
    }
    ot_stage_good();
    assert(sl_ota_swap() == 0);
    ot_sh("cd / && /bin/sh '%s/" SL_OTA_UNDO "' > /dev/null", sim_root_dir);
    assert(ot_set_old());
    s = ot_restart();
    assert(!ot_there(".rockbox/update/journal") && !s.prev);
    printf("PASS: ota: the undo script puts 1.0 back from any step, and the next start tidies up.\n");

    /* ---- install from the phone remote: the upload, its progress, the same checks */
    ot_card_old();
    ot_sh("rm -f '%s'/*.gbupdate", sim_root_dir);
    sl_ota_test_reset();
    ot_keys();
    snprintf(sl_ota_running, sizeof sl_ota_running, "1.0");
    rm_set(1);
    pop_hide_now();
    rm_test_pair();
    {
        size_t n;
        char *u = ot_slurp(OT_W "/u11.gbupdate", &n);
        assert(u);
        char *b;
        rmt_get("/api/update", &b);
        assert(rmt_json(b) && strstr(b, "\"state\":\"none\"") && strstr(b, "\"key\":true"));
        /* no key: refused before a byte lands */
        sl_ota_test_key_set = false;
        assert(ot_post(u, n, n, ans, sizeof ans) == 403 && !ot_there(".rockbox/update/incoming.part"));
        ot_keys();
        /* USB mode: refused */
        sl_ota_hold(true);
        assert(ot_post(u, n, n, ans, sizeof ans) == 503);
        sl_ota_hold(false);
        ot_wait();
        /* the phone gone part way: nothing kept */
        ot_post(u, n, n / 2, ans, sizeof ans);
        for (int i = 0; i < 400 && ot_there(".rockbox/update/incoming.part"); i++) { frame(20); usleep(5000); }
        assert(!ot_there(".rockbox/update/incoming.part") && !ot_there(".rockbox/update/incoming.gbupdate"));
        /* the whole file: checked like one at the top, from the remote */
        update_page(); frame(200);
        assert(ot_post(u, n, n, ans, sizeof ans) == 200 && strstr(ans, "{\"ok\":true}"));
        ot_wait();
        sl_ota_status(&s);
        assert(s.state == SL_OTA_FOUND && !s.file[0] && !strcmp(s.version, "1.1"));
        for (int i = 0; i < 4; i++) { up_poll(); frame(100); }
        assert(has_text(lv_screen_active(), "SENT FROM THE PHONE REMOTE"));   /* the header, in capitals */
        rmt_get("/api/update", &b);
        assert(rmt_json(b) && strstr(b, "\"state\":\"found\"") && strstr(b, "1.1"));
        s = ot_install();
        assert(s.state == SL_OTA_READY && !ot_there(".rockbox/update/incoming.gbupdate"));
        assert(sl_ota_swap() == 0 && ot_set_new());
        s = ot_restart();
        assert(s.trial && !strcmp(sl_ota_running, "1.1"));
        /* a damaged upload: rejected in plain words */
        assert(sl_ota_revert() == 0);
        s = ot_restart();
        u[n - 10] ^= 1;
        assert(ot_post(u, n, n, ans, sizeof ans) == 200);
        ot_wait();
        s = ot_install();
        assert(s.state == SL_OTA_REJECTED && s.why == SL_OTA_E_DAMAGED && ot_set_old());
        rmt_get("/api/update", &b);
        assert(rmt_json(b) && strstr(b, "\"state\":\"rejected\""));
        assert(!ot_there(".rockbox/update/incoming.gbupdate"));   /* not left on the card */
        /* one that is not ours at all: refused at once, and gone */
        assert(ot_post("not an update at all", 20, 20, ans, sizeof ans) == 200);
        ot_wait();
        sl_ota_status(&s);
        assert(s.state == SL_OTA_REJECTED && !ot_there(".rockbox/update/incoming.gbupdate"));
        free(u);
        while (npages > 1) { page_pop(); frame(300); }
    }
    rm_set(0);
    pop_hide_now();
    ot_user_untouched();
    printf("PASS: ota: from the phone remote: the upload lands, is checked and installs; no key, USB mode and a dropped phone keep nothing.\n");

    /* the release key is in this build: 32 bytes, not the zeros of a build without one */
    {
        static const unsigned char rk[32] = SL_OTA_KEY;
        int nz = 0;
        for (int i = 0; i < 32; i++) nz += rk[i] != 0;
        assert(SL_OTA_KEY_SET == 1 && nz > 20);
    }
    /* ---- online: the newest release's text, then its update file, checked as one from the remote */
    {
        /* the feed's text: only plain names and sizes, nothing else taken */
        char v[16], f[96];
        uint64_t sz;
        assert(sl_ota_feed_parse("GBFEED1\nversion 1.2\nfile GabagoolOS-1.2.gbupdate\nsize 1234\n", v, sizeof v, f, sizeof f, &sz) &&
               !strcmp(v, "1.2") && !strcmp(f, "GabagoolOS-1.2.gbupdate") && sz == 1234);
        assert(sl_ota_feed_parse("GBFEED1\r\nversion 10.0.1\r\nsize 9\r\nfile a.gbupdate\r\n", v, sizeof v, f, sizeof f, &sz) && !strcmp(v, "10.0.1"));
        assert(!sl_ota_feed_parse("<html>Not Found</html>", v, sizeof v, f, sizeof f, &sz));
        assert(!sl_ota_feed_parse("GBFEED1\nversion 1.2\nfile ../../x.gbupdate\nsize 9\n", v, sizeof v, f, sizeof f, &sz));
        assert(!sl_ota_feed_parse("GBFEED1\nversion 1.2\nfile x.gbupdate?a=b\nsize 9\n", v, sizeof v, f, sizeof f, &sz));
        /* What's new rides after the first kilobyte's lines: the old parse still reads the feed,
         * the notes come in the language asked for, else English, a \n a new line */
        {
            static const char fd[] = "GBFEED1\nversion 1.6\nfile GabagoolOS-1.6.gbupdate\nsize 99\n"
                                     "notes en Snow on Home.\\nSanta on the lock screen.\n"
                                     "notes he \xd7\xa9\xd7\x9c\xd7\x92\n";
            char nt[200];
            assert(sl_ota_feed_parse(fd, v, sizeof v, f, sizeof f, &sz) && !strcmp(v, "1.6") && sz == 99);
            assert(sl_ota_feed_notes(fd, "en", nt, sizeof nt) && !strcmp(nt, "Snow on Home.\nSanta on the lock screen."));
            assert(sl_ota_feed_notes(fd, "he", nt, sizeof nt) && !strcmp(nt, "\xd7\xa9\xd7\x9c\xd7\x92"));
            assert(sl_ota_feed_notes(fd, "fr", nt, sizeof nt) && !strncmp(nt, "Snow on Home.", 13));
            assert(!sl_ota_feed_notes("GBFEED1\nversion 1.2\nfile a.gbupdate\nsize 9\n", "en", nt, sizeof nt) && !nt[0]);
            printf("PASS: update: the feed's What's new, in the language asked for or English, old players' lines untouched\n");
        }
        assert(!sl_ota_feed_parse("GBFEED1\nversion 1.2\nfile x.zip\nsize 9\n", v, sizeof v, f, sizeof f, &sz));
        assert(!sl_ota_feed_parse("GBFEED1\nversion x1\nfile x.gbupdate\nsize 9\n", v, sizeof v, f, sizeof f, &sz));
        assert(!sl_ota_feed_parse("GBFEED1\nversion 1.2\nfile x.gbupdate\nsize 0\n", v, sizeof v, f, sizeof f, &sz));
        assert(!sl_ota_feed_parse("GBFEED1\nversion 1.2\nfile x.gbupdate\nsize 99999999999\n", v, sizeof v, f, sizeof f, &sz));
    }
    ot_card_old();
    ot_sh("rm -f '%s'/*.gbupdate", sim_root_dir);
    sl_ota_test_reset();
    ot_keys();
    snprintf(sl_ota_running, sizeof sl_ota_running, "1.0");
    {
        size_t n;
        char *u = ot_slurp(OT_W "/u11.gbupdate", &n);
        assert(u);
        /* the release tool writes the text the player reads */
        ot_sh("cp " OT_W "/u11.gbupdate " OT_W "/GabagoolOS-1.1.gbupdate && python3 -I %s feed " OT_W "/GabagoolOS-1.1.gbupdate > /dev/null", OT_TOOL);
        char want[160];
        snprintf(want, sizeof want, "GBFEED1\nversion 1.1\nfile GabagoolOS-1.1.gbupdate\nsize %zu\n", n);
        char *fd = ot_slurp(OT_W "/gabagoolOS-update.txt", NULL);
        assert(fd && !strncmp(fd, want, strlen(want)));   /* the old lines first, What's new after them */
        for (const char *l = fd + strlen(want); *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : l + strlen(l)) assert(!strncmp(l, "notes ", 6));
        static char feed[200];
        snprintf(feed, sizeof feed, "%s", fd);
        free(fd);
        ot_net_feed = feed; ot_net_u = u; ot_net_n = n; ot_net_cut = 0; ot_net_asked[0] = '\0';
        sl_net_http_fake = ot_net;
        struct sl_ota_status s;
        /* no key: nothing asked of the internet */
        sl_ota_test_key_set = false;
        sl_ota_check_online(); s = ot_net_wait();
        assert(s.net == SL_OTA_NET_IDLE && !ot_net_asked[0]);
        ot_keys();
        /* a newer one: said on the page, with its size and Download */
        update_page(); frame(200);
        sl_ota_check_online(); s = ot_net_wait();
        assert(s.net == SL_OTA_NET_NEWER && !strcmp(s.net_version, "1.1") && s.net_size == n);
        assert(strstr(ot_net_asked, SL_OTA_FEED_BASE SL_OTA_FEED_NAME));
        for (int i = 0; i < 4; i++) { up_poll(); frame(100); }
        assert(!strcmp(set_v_update(), "Update available"));
        assert(has_text(lv_screen_active(), "GabagoolOS 1.1 is available") && has_text(lv_screen_active(), "Download"));
        shot("update-online.ppm");
        /* fetched: from the release's own address, then checked and installed as from the remote */
        assert(sl_ota_download());
        s = ot_net_wait();
        ot_wait();
        sl_ota_status(&s);
        assert(strstr(ot_net_asked, SL_OTA_FEED_BASE "GabagoolOS-1.1.gbupdate"));
        assert(s.state == SL_OTA_FOUND && s.from_net && !s.file[0] && !strcmp(s.version, "1.1"));
        for (int i = 0; i < 4; i++) { up_poll(); frame(100); }
        assert(has_text(lv_screen_active(), "DOWNLOADED"));
        s = ot_install();
        assert(s.state == SL_OTA_READY && !ot_there(".rockbox/update/incoming.gbupdate"));
        assert(sl_ota_swap() == 0 && ot_set_new());
        s = ot_restart();
        assert(s.trial && !strcmp(sl_ota_running, "1.1"));
        /* the newest already: said so */
        sl_net_http_fake = ot_net;
        sl_ota_check_online(); s = ot_net_wait();
        assert(s.net == SL_OTA_NET_LATEST);
        assert(sl_ota_revert() == 0);
        s = ot_restart();
        sl_net_http_fake = ot_net;
        /* the file cut short on the way: nothing kept, said as not reaching it */
        sl_ota_check_online(); s = ot_net_wait();
        assert(s.net == SL_OTA_NET_NEWER);
        ot_net_cut = 1;
        assert(sl_ota_download());
        s = ot_net_wait();
        ot_wait();
        sl_ota_status(&s);
        assert(s.net == SL_OTA_NET_FAILED && s.state == SL_OTA_NONE && !ot_there(".rockbox/update/incoming.part") &&
               !ot_there(".rockbox/update/incoming.gbupdate") && ot_set_old());
        ot_net_cut = 0;
        /* no answer, or one that is not the text: failed, nothing changed */
        ot_net_feed = "<html>404</html>";
        sl_ota_check_online(); s = ot_net_wait();
        assert(s.net == SL_OTA_NET_FAILED && s.state == SL_OTA_NONE);
        /* said as the server's fault only when on a network; off one, as that */
        { bool was = wf_st.connected;
          wf_st.connected = true;
          for (int i = 0; i < 4; i++) { up_poll(); frame(100); }
          assert(has_text(lv_screen_active(), "Couldn't reach the update server"));
          sl_ota_check_online(); s = ot_net_wait();
          /* the Wi-Fi tick may put its own word back between frames: said false, then drawn at once */
          for (int i = 0; i < 4; i++) { up_poll(); frame(100); }
          wf_st.connected = false; up_seq--; up_shape = -1; up_poll();   /* the page redraws when its shape changes */
          assert(s.net == SL_OTA_NET_FAILED && has_text(lv_screen_active(), "Join a Wi-Fi network first") &&
                 !has_text(lv_screen_active(), "Couldn't reach the update server"));
          wf_st.connected = was; }
        ot_net_feed = feed;
        /* Once a day by itself: a look on Wi-Fi with the battery at 30% or charging, a
         * question on a quiet home screen, not now kept for a day or until a newer version, Update now
         * opening Software update with the download started, nothing at all with the setting off */
        {
            bool was = wf_st.connected, chg = test_charging;
            int lvl = test_level, ks = test_status;
            while (npages > 1) { page_pop(); frame(300); }
            if (acts_open_now) { acts_close(); frame(300); }
            remove(UP_AUTO_FILE);
            memset(&up_auto, 0, sizeof up_auto);
            global_settings.sloppy_update_auto = 1;
            test_status = 0; test_charging = false; test_level = 83;
            struct sl_ota_status z; memset(&z, 0, sizeof z); z.key = true; sl_ota_test_force(&z);   /* nothing known yet */
            bool ua_wifi = false;                                     /* held: the Wi-Fi tick puts its own word back between frames */
            #define UA_POLL(n) do { for (int i_ = 0; i_ < (n); i_++) { wf_st.connected = ua_wifi; up_poll(); frame(50); } } while (0)
            #define UA_TAP(label) do { lv_obj_t *l_ = find_label(acts, label); assert(l_); \
                                       lv_obj_send_event(lv_obj_get_parent(l_), LV_EVENT_CLICKED, NULL); frame(300); } while (0)
            /* off Wi-Fi, or on a low battery: nothing asked of the internet */
            ua_wifi = false; ot_net_asked[0] = '\0';
            UA_POLL(4); assert(!ot_net_asked[0] && !up_auto.mine);
            ua_wifi = true; test_level = 20;
            UA_POLL(4); assert(!ot_net_asked[0] && !up_auto.mine);
            test_level = 83;
            /* the look: the feed only, and the question on the home screen */
            UA_POLL(1); assert(up_auto.mine);
            ot_net_wait();
            assert(strstr(ot_net_asked, SL_OTA_FEED_NAME) && !strstr(ot_net_asked, ".gbupdate"));   /* the feed's lines only */
            UA_POLL(3);
            assert(!up_auto.mine && up_auto.last > 0 && acts_open_now && has_text(acts, "GabagoolOS 1.1 is available") && has_text(acts, "Update now"));
            shot("update-daily-ask.ppm");
            /* not now: kept, the next start does not ask again today */
            UA_TAP("Not now");
            assert(!acts_open_now && !strcmp(up_auto.no, "1.1"));
            memset(&up_auto, 0, sizeof up_auto);                      /* the next start */
            UA_POLL(4); assert(!up_auto.mine && !acts_open_now && !strcmp(up_auto.no, "1.1"));
            /* a day later: looked at again, and asked again */
            up_auto.last -= UP_AUTO_DAY + 5; up_auto.no_at -= UP_AUTO_DAY + 5; up_auto_save();
            memset(&up_auto, 0, sizeof up_auto); z.net = SL_OTA_NET_IDLE; sl_ota_test_force(&z); ot_net_asked[0] = '\0';
            UA_POLL(1); assert(up_auto.mine); ot_net_wait(); UA_POLL(3);
            assert(acts_open_now && has_text(acts, "GabagoolOS 1.1 is available"));
            UA_TAP("Not now");
            /* a newer version the same day: asked at once */
            static const char *feed12 = "GBFEED1\nversion 1.2\nfile GabagoolOS-1.2.gbupdate\nsize 99\n";
            ot_net_feed = feed12; up_auto.last -= UP_AUTO_DAY + 5; up_auto_save();
            memset(&up_auto, 0, sizeof up_auto); sl_ota_test_force(&z);
            UA_POLL(1); ot_net_wait(); UA_POLL(3);
            assert(acts_open_now && has_text(acts, "GabagoolOS 1.2 is available"));
            /* Update now: Software update opens, and the download starts */
            ot_net_asked[0] = '\0';
            UA_TAP("Update now");
            assert(!acts_open_now && npages == 2 && has_text(lv_screen_active(), "Software update"));
            ot_net_wait(); ot_wait();
            assert(strstr(ot_net_asked, "GabagoolOS-1.2.gbupdate"));   /* the download's thread asks: looked at once it is done */
            while (npages > 1) { page_pop(); frame(300); }
            /* music playing: the question waits; the setting off: no look at all */
            memset(&up_auto, 0, sizeof up_auto); remove(UP_AUTO_FILE); sl_ota_test_force(&z);
            test_status = AUDIO_STATUS_PLAY;
            UA_POLL(1); ot_net_wait(); UA_POLL(3); assert(!acts_open_now);
            test_status = 0; UA_POLL(2); assert(acts_open_now); acts_close(); frame(300);
            memset(&up_auto, 0, sizeof up_auto); remove(UP_AUTO_FILE); sl_ota_test_force(&z);
            global_settings.sloppy_update_auto = 0; ot_net_asked[0] = '\0';
            UA_POLL(6); assert(!ot_net_asked[0] && !acts_open_now);
            /* the switch on Software update */
            update_page(); frame(300);
            assert(has_text(lv_screen_active(), "Check for updates automatically"));
            shot("update-daily-switch.ppm");
            page_pop(); frame(300);
            global_settings.sloppy_update_auto = 1;
            #undef UA_POLL
            #undef UA_TAP
            remove(UP_AUTO_FILE); memset(&up_auto, 0, sizeof up_auto); up_auto.looked = true; up_auto.last = (long)time(NULL);
            ot_net_feed = feed; sl_ota_test_force(&z);
            wf_st.connected = was; test_charging = chg; test_level = lvl; test_status = ks;
            update_page(); frame(300);                               /* the page the tests after this read, as it was */
            printf("PASS: update: once a day by itself on Wi-Fi with battery, the question on a quiet home, not now for a day or until a newer one, Update now downloads, off means off\n");
        }
        /* a damaged file from the internet: refused by its signature, as one from anywhere */
        sl_ota_check_online(); s = ot_net_wait();
        u[n - 10] ^= 1;
        assert(sl_ota_download());
        ot_net_wait();
        ot_wait();
        s = ot_install();
        assert(s.state == SL_OTA_REJECTED && s.why == SL_OTA_E_DAMAGED && ot_set_old() && !ot_there(".rockbox/update/incoming.gbupdate"));
        /* bytes arriving move the bar and its line, though no state changes while they come */
        {
            static char half[512 * 1024];
            assert(sl_ota_upload_begin(1 << 20) == 0);
            for (int i = 0; i < 2; i++) { up_poll(); frame(100); }
            assert(up_line && up_bar && !strcmp(lv_label_get_text(up_line), "0.0 MB of 1.0 MB") && lv_bar_get_value(up_bar) == 0);
            assert(sl_ota_upload_write(half, sizeof half));
            up_poll(); frame(100);
            assert(!strcmp(lv_label_get_text(up_line), "0.5 MB of 1.0 MB") && lv_bar_get_value(up_bar) == 500);
            sl_ota_upload_end(false);
            for (int i = 0; i < 2; i++) { up_poll(); frame(100); }
            printf("PASS: ota: the download's bar and its megabytes follow the bytes as they come.\n");
        }
        sl_net_http_fake = NULL;
        free(u);
        while (npages > 1) { page_pop(); frame(300); }
    }
    ot_user_untouched();
    printf("PASS: ota: online: the newest release's text, then its file, checked and installed; up to date, cut short, no answer and damaged are said and keep nothing.\n");

    /* ---- the boot menu: carried under .rockbox/bootmenu, put in through
     * HiBy's recovery (a stand-in tool and switch here), back after */
    {
        char run[600], tool[600], flag[600], parts[600], t[1400];
        snprintf(parts, sizeof parts, "%s", OT_W "/mtd");
        #define OT_PARTS "dev:    size   erasesize  name\\nmtd0: 00080000 00020000 \\\"uboot\\\"\\nmtd1: 00500000 00020000 \\\"kernel\\\"\\nmtd2: 02d00000 00020000 \\\"rootfs\\\"\\nmtd3: 00500000 00020000 \\\"kernel2\\\"\\nmtd4: 01800000 00020000 \\\"rootfs2\\\"\\nmtd5: 00080000 00020000 \\\"ota\\\"\\n"
        ot_sh("printf \"" OT_PARTS "\" > '%s'", parts);
        snprintf(run, sizeof run, "%s", OT_W "/bootloader.rb");
        snprintf(tool, sizeof tool, "%s", OT_W "/bootmode.sh");
        snprintf(flag, sizeof flag, "%s", OT_W "/mtd5");
        ot_sh("rm -rf '%s/.rockbox/bootmenu' '%s/r1.upt.before-gabagoolos'", sim_root_dir, sim_root_dir);   /* a run that stopped half way */
        ot_sh("mkdir -p '%s/.rockbox/bootmenu' && printf old > '%s' && printf 'ota:kernel' > '%s'", sim_root_dir, run, flag);
        snprintf(t, sizeof t, "#!/bin/sh\n[ \"$1\" = Recovery ] && printf '%%-256s' ota:kernel2 > '%s' || printf '%%-256s' ota:kernel > '%s'\n", flag, flag);
        ot_put(tool, t, strlen(t));
        ot_sh("chmod +x '%s' && printf 'HIBYFIRMWARE' > '%s/.rockbox/bootmenu/r1.upt' && printf 'keep me' > '%s/r1.upt'", tool, sim_root_dir, sim_root_dir);
        /* the menu inside: "new" */
        ot_sh("printf 'menu %%s\\nsize 12\\n' $(printf new | shasum -a 256 | cut -c1-64) > '%s/.rockbox/bootmenu/bootmenu.txt'", sim_root_dir);
        const char *r0 = sl_ota_bm_running, *t0 = sl_ota_bm_tool, *f0 = sl_ota_bm_flag, *p0 = sl_ota_bm_parts;
        sl_ota_bm_running = run; sl_ota_bm_tool = tool; sl_ota_bm_flag = flag; sl_ota_bm_parts = parts;
        /* no bootmenu-check.txt, so not the file's checksum: nothing could be checked, and it is not offered */
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_NONE && sl_ota_bootmenu_go() == SL_OTA_E_DAMAGED && ot_is("r1.upt", "keep me", 7));
        #define OT_NOTE "printf 'menu %%s\\nsize 12\\nsha %%s\\nfor %s\\nkernel %d\\nrootfs %d\\n' $(printf new | shasum -a 256 | cut -c1-64) $(printf HIBYFIRMWARE | shasum -a 256 | cut -c1-64) > '%s/.rockbox/bootmenu/bootmenu-check.txt'"
        ot_sh(OT_NOTE, "hiby_r3", 3731520, 40345600, sim_root_dir);   /* another player's */
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_NONE);
        /* a check file left from another r1.upt: not offered either */
        ot_sh("printf 'menu %%s\\nsize 12\\nsha %%s\\nfor hiby_r1\\nkernel 1\\nrootfs 1\\n' $(printf other | shasum -a 256 | cut -c1-64) $(printf HIBYFIRMWARE | shasum -a 256 | cut -c1-64) > '%s/.rockbox/bootmenu/bootmenu-check.txt'", sim_root_dir);
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_NONE);
        ot_sh(OT_NOTE, "hiby_r1", 3731520, 40345600, sim_root_dir);
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_DUE && !s.bm_brings_picture);
        /* the check note says it shows the start picture: only that word, and only in a note that is whole */
        ot_sh("printf 'picture yes\\n' >> '%s/.rockbox/bootmenu/bootmenu-check.txt'", sim_root_dir);
        sl_ota_boot(); sl_ota_status(&s); assert(s.bm == SL_OTA_BM_DUE && s.bm_brings_picture);
        ot_sh(OT_NOTE " && printf 'picture yes\\n' >> '%s/.rockbox/bootmenu/bootmenu-check.txt'", "hiby_r3", 1, 1, sim_root_dir, sim_root_dir);
        sl_ota_boot(); sl_ota_status(&s); assert(s.bm == SL_OTA_BM_NONE && !s.bm_brings_picture);
        ot_sh(OT_NOTE, "hiby_r1", 3731520, 40345600, sim_root_dir);
        sl_ota_boot(); sl_ota_status(&s); assert(s.bm == SL_OTA_BM_DUE);
        {   /* the question at a start: who gets it is the note's to say, and only when it is certain which boot menu runs */
            bool asked0 = up_bm_asked; uint32_t since0 = up_since_ms; int stored0 = global_settings.sloppy_bootmenu_asked, lvl = test_level;
            #define OT_ASK(lines) do { ot_sh(OT_NOTE, "hiby_r1", 3731520, 40345600, sim_root_dir); \
                ot_sh("{ " lines "; } >> '%s/.rockbox/bootmenu/bootmenu-check.txt'", sim_root_dir); sl_ota_boot(); sl_ota_status(&s); } while (0)
            /* a start: home first (6 s), then the question or none */
            #define OT_START(want) do { up_bm_asked = false; up_bm_open = 0; up_since_ms = (sl_ms() - 5000) | 1; up_poll(); frame(300); assert(!acts_open_now); \
                up_since_ms = (sl_ms() - 7000) | 1; up_poll(); frame(400); assert(acts_open_now == (want)); } while (0)
            #define OT_RUNS(what) ot_sh("printf '" what "' > '%s'", run)
            #define OT_OLDER "echo ask older; echo older $(printf first | shasum -a 256 | cut -c1-64); echo older $(printf old | shasum -a 256 | cut -c1-64)"
            global_settings.sloppy_bootmenu_asked = 0; test_level = 80;
            OT_ASK("echo picture yes"); assert(s.bm == SL_OTA_BM_DUE && !s.bm_ask); OT_START(false);       /* packed for nobody */
            OT_RUNS("launcher 1.6.3"); OT_ASK(OT_OLDER); assert(s.bm == SL_OTA_BM_DUE && !s.bm_ask);
            assert(lbf_log_has("not on the list of older ones: not asked about")); OT_START(false);         /* the launcher 1.6.3 brought; a test build or another's is the same case */
            OT_RUNS("new"); OT_ASK(OT_OLDER); assert(s.bm == SL_OTA_BM_NONE && !s.bm_ask); OT_START(false); /* the new one runs */
            sl_ota_bm_running = "/nonexistent/bootloader.rb"; OT_ASK(OT_OLDER);                            /* can't tell: not asked, and said */
            assert(!s.bm_ask && lbf_log_has("can't read the one running, so not asked about")); OT_START(false);
            sl_ota_bm_running = run; OT_RUNS("launcher 1.6.3"); OT_ASK("echo ask everyone"); assert(s.bm_ask); OT_START(true); acts_close(); frame(400);
            up_bm_open = 0; global_settings.sloppy_bootmenu_asked = 0;
            {   /* packed for everyone, as every release with a new boot menu is: each is asked once, whatever runs, but not with the new one */
                static const char *const runs[] = { "old", "first", "launcher 1.6.3", "another's" };       /* 1.6 to 1.6.2, 1.1, 1.6.3 to 1.6.5, one not known */
                for (unsigned i = 0; i < sizeof runs / sizeof *runs; i++)
                {
                    ot_sh("printf \"%s\" > '%s'", runs[i], run); OT_ASK("echo ask everyone"); assert(s.bm == SL_OTA_BM_DUE && s.bm_ask);
                    test_level = SL_OTA_BM_BATTERY - 1; OT_START(false); assert(!up_bm_asked);               /* not on a low battery */
                    test_level = SL_OTA_BM_BATTERY; up_poll(); frame(400);                                   /* charged since: now */
                    assert(acts_open_now && has_text(acts, "Install the new boot menu") && has_text(acts, "Keep the card in and don't turn it off."));
                    i_early_sheet_tap("Not now"); frame(400); up_poll(); assert(global_settings.sloppy_bootmenu_asked == s.bm_id);
                    sl_ota_boot(); OT_START(false); OT_START(false);                                        /* answered: at no later start */
                    s.bm_id ^= 2; sl_ota_test_force(&s); OT_START(true); i_early_sheet_tap("Not now"); frame(400); up_poll();   /* a later boot menu: once again */
                    OT_START(false);
                    global_settings.sloppy_bootmenu_asked = 0; test_level = 80;
                }
                const char *tool = sl_ota_bm_tool, *parts = sl_ota_bm_parts;                               /* where the install would be refused: not asked */
                sl_ota_bm_tool = "/nonexistent/tool"; sl_ota_boot(); sl_ota_status(&s); assert(s.bm == SL_OTA_BM_DUE && !s.bm_ask); OT_START(false); sl_ota_bm_tool = tool;
                sl_ota_bm_parts = "/nonexistent/mtd"; sl_ota_boot(); sl_ota_status(&s); assert(!s.bm_ask && lbf_log_has("can't install it, so not asked about")); OT_START(false); sl_ota_bm_parts = parts;
                OT_RUNS("new"); OT_ASK("echo ask everyone"); assert(s.bm == SL_OTA_BM_NONE && !s.bm_ask); OT_START(false);
            }
            for (int first = 0; first < 2; first++)                                                        /* each older one on the list */
            {
                if (first) OT_RUNS("first"); else OT_RUNS("old");
                OT_ASK(OT_OLDER); assert(s.bm == SL_OTA_BM_DUE && s.bm_ask && s.bm_id && lbf_log_has("an older one of ours: asked about"));
                OT_START(true); assert(has_text(acts, "Install the new boot menu"));
                up_poll(); assert(!global_settings.sloppy_bootmenu_asked);                                  /* only shown: a restart now asks again */
                acts_close(); frame(400); up_bm_open = 0;
                OT_START(true);
                test_level = SL_OTA_BM_BATTERY - 1; i_early_sheet_tap("Install now"); up_poll();             /* the switch's own checks: half a battery */
                assert(!acts_open_now && !up_leaving && !global_settings.sloppy_bootmenu_asked && has_text(lv_layer_top(), "Charge to 50% first."));
                test_level = 80; frame(5000);
                OT_START(true);
                if (first) lv_obj_send_event(acts_scrim, LV_EVENT_CLICKED, NULL); else i_early_sheet_tap("Not now");
                frame(400); up_poll(); assert(!acts_open_now && !up_leaving && global_settings.sloppy_bootmenu_asked == s.bm_id);
                up_poll(); frame(400); assert(!acts_open_now);
                sl_ota_boot(); OT_START(false); OT_START(false);                                            /* answered: at no start again */
                s.bm_id ^= 2; sl_ota_test_force(&s); OT_START(true); acts_close(); frame(400); up_bm_open = 0; /* another boot menu is asked about */
                s.bm_id ^= 2; s.bm = SL_OTA_BM_FAILED; sl_ota_test_force(&s); OT_START(true);                /* one tried that did not take is always said */
                assert(has_text(acts, "The boot menu didn't install")); acts_close(); frame(400);
                global_settings.sloppy_bootmenu_asked = 0;
            }
            /* yes: the switch's way, with its whole-screen words, and its checks (a damaged file here) */
            ot_sh("printf 'HIBYFIRMWARX' > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir); sl_ota_boot(); OT_START(true);
            i_early_sheet_tap("Install now"); assert(up_leaving == sl_ota_bootmenu_go && up_bm_cover && has_text(up_bm_cover, "don't turn the player off"));
            for (int k = 0; k < 20 && up_leaving; k++) frame(100);
            assert(!up_leaving && !up_bm_cover && !up_restarting && ot_is("r1.upt", "keep me", 7) && !ot_there(".rockbox/bootmenu/moved"));
            ot_sh("printf 'HIBYFIRMWARE' > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir); frame(5000);
            up_bm_asked = asked0; up_bm_open = 0; up_since_ms = since0; global_settings.sloppy_bootmenu_asked = stored0; test_level = lvl;
            OT_RUNS("old"); ot_sh(OT_NOTE, "hiby_r1", 3731520, 40345600, sim_root_dir);
            sl_ota_boot(); sl_ota_status(&s); assert(s.bm == SL_OTA_BM_DUE && !s.bm_ask);
            printf("PASS: a new boot menu is asked about at a start only where an older one of ours runs (or for everyone, or nobody, as packed); the 1.6.3 launcher, the new one and an unknown one are not; answered once it stays answered; one that did not install is always said\n");
        }
        update_page(); frame(300);
        assert(has_text(lv_screen_active(), sl_tr("Install the boot menu")));
        page_pop(); frame(300);
        {   /* the swap holds the screen for seconds: the words are up, whole, before it starts */
            int notes = global_settings.sloppy_notifications;
            for (int on = 0; on < 2; on++)              /* as a pill, and as the notifications' banner */
            {
                int rb = test_reboots, n0 = ot_lv_swaps;
                global_settings.sloppy_notifications = on;
                ot_lv_ret = SL_OTA_E_CARD; sl_beat_ms = 1;
                up_leave(ot_lv_swap); assert(ot_lv_swaps == n0 && up_leaving);
                up_leave(ot_lv_swap);                   /* tapped twice: once */
                for (int i = 0; i < 24; i++) frame(50);
                if (ot_lv_opa != LV_OPA_COVER) printf("update: notifications %d: the words at %d of 255, %d swaps\n", on, ot_lv_opa, ot_lv_swaps - n0);
                assert(ot_lv_swaps == n0 + 1 && ot_lv_opa == LV_OPA_COVER && !up_leaving && !up_restarting && test_reboots == rb);   /* it failed: stays, says so */
                ot_wait();                              /* and looks at the card again */
                ot_lv_ret = 0; up_leave(ot_lv_swap);    /* tried again at once, the warning still up */
                for (int i = 0; i < 24; i++) frame(50);
                assert(ot_lv_swaps == n0 + 2 && ot_lv_opa == LV_OPA_COVER && up_restarting && test_reboots == rb + 1);
                assert(lbf_log_has("update: restarting"));   /* or the next start takes it for a crash */
                up_restarting = false; nbanner_hide_now(); pop_hide_now(); frame(100);
            }
            global_settings.sloppy_notifications = notes;
            printf("PASS: an update's last step says so on the screen before the files are changed over, once, and is no freeze\n");
        }
        /* checked before anything moves, each on its own: nothing on the card or in HiBy's switch changes */
        #define OT_BM_UNTOUCHED() do { char fb_[12] = { 0 }; FILE *ff_ = fopen(flag, "r"); assert(ff_ && fread(fb_, 1, 10, ff_) == 10 && !strcmp(fb_, "ota:kernel")); \
            fclose(ff_); assert(ot_there(".rockbox/bootmenu/r1.upt") && ot_is("r1.upt", "keep me", 7) && !ot_there(".rockbox/bootmenu/moved")); } while (0)
        ot_sh("printf 'HIBYFIRMWARX' > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir);        /* the right size, a byte wrong */
        assert(sl_ota_bootmenu_go() == SL_OTA_E_DAMAGED); OT_BM_UNTOUCHED();
        ot_sh("printf 'HIBYFIRMWARE' > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir);
        ot_sh(OT_NOTE, "hiby_r1", 3731520, 0x2d00000 + 1, sim_root_dir);                      /* larger than its place */
        assert(sl_ota_bootmenu_go() == SL_OTA_E_NOTOURS); OT_BM_UNTOUCHED();
        ot_sh(OT_NOTE, "hiby_r1", 3731520, 40345600, sim_root_dir);
        ot_sh("grep -v rootfs2 '%s' > '%s.x' && mv '%s.x' '%s'", parts, parts, parts, parts);   /* no recovery system to come back by */
        assert(sl_ota_bootmenu_go() == SL_OTA_E_NOTOURS); OT_BM_UNTOUCHED();
        ot_sh("printf \"" OT_PARTS "\" > '%s'", parts);
        /* 50% of battery, charger or not */
        {   int lvl = test_level; test_level = SL_OTA_BM_BATTERY - 1;
            up_bm_go(); OT_BM_UNTOUCHED();
            test_level = lvl; }
        /* the same from the page: a damaged file is said in words, and the screen that says to leave it be goes */
        ot_sh("printf 'HIBYFIRMWARX' > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir);
        frame(6000);                     /* the battery's word goes first */
        {   int lvl = test_level; test_level = 80;
            up_bm_go(); assert(up_bm_cover && up_leaving);
            for (int k = 0; k < 30 && up_leaving; k++) frame(100);
            assert(!up_bm_cover && !up_leaving && !up_restarting); frame(100);
            assert(has_text(lv_layer_top(), "The boot menu file is damaged") && has_text(lv_layer_top(), "Nothing was changed")); OT_BM_UNTOUCHED();
            frame(6000); test_level = lvl; }
        ot_sh("printf 'HIBYFIRMWARE' > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir);
        /* whether the menu running shows pictures is asked of the program itself, wherever in it the mark lies */
        assert(!s.bm_picture);
        ot_sh("(head -c %d /dev/zero; printf /data/mnt/sd_0/.rockbox/gabagool/bootlogo.rgb565; head -c 500 /dev/zero) > '%s'", 32768 - 40, run);
        sl_ota_boot(); sl_ota_status(&s); assert(s.bm_picture);
        /* and the day it was built, from its version text, with or without a commit, across two reads too */
        static const struct { int at; const char *txt, *day; } built[] = { { 900, "-261219", "2026-12-19" }, { 32768 - 5, "42c2ffff8-261225", "2026-12-25" },
            { 32768 - 11, "42c2ffff8M-261225", "2026-12-25" }, { 700, "-261399", "" }, { 700, "x-261219", "" }, { 700, "-2612199", "" } };
        for (int k = 0; k < (int)ARRAYLEN(built); k++) {
            ot_sh("(head -c %d /dev/zero; printf %%s '%s'; head -c 500 /dev/zero) > '%s'", built[k].at, built[k].txt, run);
            sl_ota_boot(); sl_ota_status(&s); assert(!strcmp(s.bm_built, built[k].day)); }
        ot_sh("printf old > '%s'", run);
        sl_ota_boot(); sl_ota_status(&s); assert(!s.bm_picture && !s.bm_built[0] && s.bm == SL_OTA_BM_DUE);
        /* the update that brought the new one moved the old one's file into prev/: kept beside the new one */
        ot_sh("mkdir -p '%s/.rockbox/update/prev/.rockbox/bootmenu' && printf OLDFIRMWARE > '%s/.rockbox/update/prev/.rockbox/bootmenu/r1.upt'", sim_root_dir, sim_root_dir);
        ot_sh("printf 'menu %%s\\nsize 11\\n' $(printf old | shasum -a 256 | cut -c1-64) > '%s/.rockbox/update/prev/.rockbox/bootmenu/bootmenu.txt'", sim_root_dir);
        assert(sl_ota_bootmenu_go() == SL_OTA_OK);
        assert(ot_is(".rockbox/bootmenu/r1.upt.previous", "OLDFIRMWARE", 11) && ot_there(".rockbox/bootmenu/bootmenu.txt.previous")
               && ot_is(".rockbox/update/prev/.rockbox/bootmenu/r1.upt", "OLDFIRMWARE", 11));
        ot_sh("rm -rf '%s/.rockbox/update/prev/.rockbox/bootmenu'", sim_root_dir);
        assert(ot_is("r1.upt", "HIBYFIRMWARE", 12) && ot_is("r1.upt.before-gabagoolos", "keep me", 7));
        assert(!ot_there(".rockbox/bootmenu/r1.upt") && ot_there(".rockbox/bootmenu/moved"));
        { FILE *ff = fopen(flag, "r"); char fb[12] = { 0 }; assert(ff && fread(fb, 1, 11, ff) == 11 && !strcmp(fb, "ota:kernel2")); fclose(ff); }
        /* HiBy's recovery wrote it: the next start finds the new menu, r1.upt goes home */
        ot_sh("printf new > '%s' && printf 'ota:kernel' > '%s'", run, flag);
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_NONE && ot_is(".rockbox/bootmenu/r1.upt", "HIBYFIRMWARE", 12) && !ot_there("r1.upt")
               && !ot_there(".rockbox/bootmenu/moved") && ot_is("r1.upt.before-gabagoolos", "keep me", 7));
        /* an install that did not take: said, and offered again */
        ot_sh("printf old > '%s'", run);
        sl_ota_boot();
        /* a card with room for the old file but not much after it: the install goes on without keeping it */
        ot_sh("cd '%s/.rockbox'; mkdir -p update/prev/.rockbox/bootmenu; mv bootmenu/r1.upt.previous update/prev/.rockbox/bootmenu/r1.upt; mv bootmenu/bootmenu.txt.previous update/prev/.rockbox/bootmenu/bootmenu.txt", sim_root_dir);
        sl_ota_free_fake = 11 + (32 << 20) - 1;
        assert(sl_ota_bootmenu_go() == SL_OTA_OK && !ot_there(".rockbox/bootmenu/r1.upt.previous") && ot_is(".rockbox/update/prev/.rockbox/bootmenu/r1.upt", "OLDFIRMWARE", 11));
        sl_ota_free_fake = -1; ot_sh("rm -rf '%s/.rockbox/update/prev/.rockbox/bootmenu'", sim_root_dir);
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_FAILED && ot_there(".rockbox/bootmenu/r1.upt") && !ot_there("r1.upt"));
        /* HiBy's switch that will not move: nothing changed */
        ot_sh("printf '#!/bin/sh\\nexit 0\\n' > '%s' && printf 'ota:kernel' > '%s'", tool, flag);
        assert(sl_ota_bootmenu_go() != SL_OTA_OK);
        assert(ot_there(".rockbox/bootmenu/r1.upt") && !ot_there("r1.upt") && !ot_there(".rockbox/bootmenu/moved"));
        /* a file of the wrong size: nothing offered */
        ot_sh("printf short > '%s/.rockbox/bootmenu/r1.upt'", sim_root_dir);
        sl_ota_boot();
        sl_ota_status(&s);
        assert(s.bm == SL_OTA_BM_NONE);
        sl_ota_bm_running = r0; sl_ota_bm_tool = t0; sl_ota_bm_flag = f0; sl_ota_bm_parts = p0;
        ot_sh("rm -rf '%s/.rockbox/bootmenu' '%s/r1.upt.before-gabagoolos'", sim_root_dir, sim_root_dir);
        sl_ota_boot();
        printf("PASS: ota: boot menu: offered when the one running differs, r1.upt to the top and HiBy's recovery chosen, back home after; a failed install is offered again; a switch that will not move changes nothing. Before anything moves: no check file or one of another r1.upt, another player's file, a damaged one, one that does not fit, no recovery system or under half a battery stop it; the menu running is kept.\n");
    }

    /* ---- tidy: the card as it was */
    ot_sh("rm -rf '%s/.rockbox/update' '%s/" SL_OTA_UNDO "' '%s/.rockbox/rockbox.r1' '%s/.rockbox/codecs/ota_a.codec' '%s/.rockbox/codecs/ota_gone.codec' "
          "'%s/.rockbox/langs/ota_same.lng' '%s/.rockbox/rocks/ota_new.rock' '%s/.rockbox/gabagool/ota_test_save.dat' '%s/Playlists/ota_test.m3u' "
          "'%s/.rockbox/ota_test_playlist_control' " OT_W, sim_root_dir, sim_root_dir, sim_root_dir, sim_root_dir, sim_root_dir, sim_root_dir,
          sim_root_dir, sim_root_dir, sim_root_dir, sim_root_dir);
    ot_sh("rm -f '%s'/*.gbupdate", sim_root_dir);
    sl_ota_test_reset();
    sl_ota_test_key_set = false;
    snprintf(sl_ota_running, sizeof sl_ota_running, "%s", SL_VERSION);
    free(ot_cfg0); ot_cfg0 = NULL;
    sl_ota_boot();
}

/* ---- the screens, for the audit and the shots */
static bool ot_au_dirty;
static void ot_au_reset(void)
{
    if (!ot_au_dirty) return;
    ot_au_dirty = false;
    sl_ota_test_frozen = false;
    sl_ota_test_reset();
    sl_ota_test_key_set = false;
    sl_ota_boot();
    sl_ota_status(&up_st);
}
static void ot_au(int which)
{
    ot_au_dirty = true;
    struct sl_ota_status s;
    memset(&s, 0, sizeof s);
    s.key = s.crypto = true;
    snprintf(s.version, sizeof s.version, "1.1");
    snprintf(s.min_from, sizeof s.min_from, "1.0");
    snprintf(s.file, sizeof s.file, "GabagoolOS-1.1.gbupdate");
    s.size = 24117248;
    s.files = 212;
    snprintf(s.notes, sizeof s.notes, "%s", "Sudoku hints, a faster All list and a Year tile. Bluetooth pairs with a PIN. "
             "The volume remembers where it was after USB mode.");
    switch (which)
    {
        case 0: s.state = SL_OTA_NONE; s.notes[0] = '\0'; break;
        case 1: s.key = false; s.state = SL_OTA_NONE; break;
        case 2: s.state = SL_OTA_FOUND; break;
        case 3: s.state = SL_OTA_WORKING; s.phase = SL_OTA_PH_UNPACK; s.done = 9u << 20; s.total = 21u << 20; s.changed = 37; break;
        case 4: s.state = SL_OTA_READY; s.changed = 37; break;
        case 5: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_NOTOURS; break;
        case 6: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_OLDER; snprintf(s.version, sizeof s.version, "0.9"); break;
        case 7: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_MINFROM; snprintf(s.version, sizeof s.version, "2.0"); snprintf(s.min_from, sizeof s.min_from, "1.5"); break;
        case 8: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_DAMAGED; break;
        case 9: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_SPACE; s.need = 37u << 20; break;
        case 10: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_USB; break;
        case 11: s.state = SL_OTA_RECEIVING; s.rx = 14u << 20; s.rx_total = 23u << 20; s.file[0] = '\0'; break;
        case 12: s.state = SL_OTA_NONE; s.trial = true; s.prev = true; snprintf(s.prev_version, sizeof s.prev_version, "0.9"); break;
        case 13: s.state = SL_OTA_REJECTED; s.why = SL_OTA_E_NOCRYPTO; break;
        case 14: s.state = SL_OTA_FOUND; s.file[0] = '\0'; s.boot_menu = true; break;
        case 15: s.state = SL_OTA_NONE; s.notes[0] = '\0'; s.prev = true; snprintf(s.prev_version, sizeof s.prev_version, "0.9"); break;
        case 16: case 17: s.state = SL_OTA_NONE; s.notes[0] = '\0'; s.bm = SL_OTA_BM_DUE; break;
        case 18: s.state = SL_OTA_NONE; s.notes[0] = '\0'; s.bm = SL_OTA_BM_FAILED; break;
    }
    sl_ota_test_frozen = true;
    sl_ota_test_force(&s);
    sl_ota_status(&up_st);
    if (which == 15) { up_st = s; up_revert_page(); return; }
    update_page();
    frame(300);
    if (which >= 17) { up_bm_sheet(s.bm); frame(400); }
}
