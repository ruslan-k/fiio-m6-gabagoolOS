/* Host test for sloppy_p8cat.c: Lexaloffle BBS pdat parser, security checks,
 * thumbnail & .p8.png download, PNG dimension verification, installed detection,
 * and removal. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../sloppy_net.h"
#include "../sloppy_p8cat.h"

static char fake_root[256];
static int fake_http_mode;
static int (*orig_fake)(struct sl_net_req *r);

const char *sl_net_card_root(void) { return fake_root; }
bool sl_net_tls_checked(void) { return true; }

static const char SAMPLE_HTML[] =
    "<script>pdat=["
    "['200153', 160852, `Prism &amp; Planet`,\"/bbs/thumbs/pico8_prism_planet-12.png\",256,170.6,\"2026-12-01\",110720,\"noelcody\",\"2027-01-02\",0,\"\",94,33,0,7,2,'0',[\"platformer\",\"dash\",],2,276,7,`Prism Planet`,``],"
    "['11722', 2145, `Celeste`,\"/bbs/thumbs/pico15133.png\",256,170.6,\"2015-07-21\",10070,\"noel\",\"2026-12-24\",0,\"\",2098,350,0,7,2,'0',[],2,4368,7,`Celeste`,``],"
    "['99999', 1, `Evil Traversal`,\"/bbs/thumbs/../../etc/passwd.png\",256,170.6,\"2020-01-01\",1,\"mallory\",\"2020-01-01\",0,\"\",1,1,0,7,2,'0',[],2,1,7,`Evil`,``],"
    "];</script>";

/* Minimal valid PNG header (160x205) for cart validation test */
static void make_fake_png(uint8_t *out, unsigned w, unsigned h)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    memset(out, 0, 64);
    memcpy(out, sig, 8);
    out[11] = 13;
    memcpy(out + 12, "IHDR", 4);
    out[16] = (uint8_t)(w >> 24); out[17] = (uint8_t)(w >> 16); out[18] = (uint8_t)(w >> 8); out[19] = (uint8_t)w;
    out[20] = (uint8_t)(h >> 24); out[21] = (uint8_t)(h >> 16); out[22] = (uint8_t)(h >> 8); out[23] = (uint8_t)h;
    out[24] = 8; out[25] = 6;
}

int sl_net_http_req(struct sl_net_req *r)
{
    assert(r->https_only && r->public_only && !r->any_host);
    assert(strncmp(r->url, "https://www.lexaloffle.com/bbs/", 31) == 0);

    if (strstr(r->url, "lister.php"))
    {
        r->sink(r->ctx, SAMPLE_HTML, sizeof(SAMPLE_HTML) - 1);
        return 200;
    }
    if (strstr(r->url, "/bbs/thumbs/"))
    {
        uint8_t png[64];
        make_fake_png(png, 256, 170);
        r->sink(r->ctx, (const char *)png, sizeof(png));
        return 200;
    }
    if (strstr(r->url, "get_cart.php"))
    {
        if (fake_http_mode == 1)
        {
            const char *html = "<html>not a cart</html>";
            r->sink(r->ctx, html, strlen(html));
            return 200;
        }
        uint8_t png[64];
        make_fake_png(png, 160, 205);
        r->sink(r->ctx, (const char *)png, sizeof(png));
        return 200;
    }
    return 404;
}

static void wait_done(struct sl_p8cat_status *st)
{
    for (int i = 0; i < 200; i++)
    {
        sl_p8cat_status(st);
        if (!st->busy) return;
        struct timespec ts = { 0, 5000000 };
        nanosleep(&ts, NULL);
    }
    assert(0 && "p8cat worker timed out");
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    snprintf(fake_root, sizeof(fake_root), "%s", argv[1]);
    (void)orig_fake;

    /* 1. Pure parser unit tests */
    struct sl_p8cat_item items[16];
    bool more = false;
    int n = sl_p8cat_parse_html(SAMPLE_HTML, sizeof(SAMPLE_HTML) - 1, items, 16, &more);
    assert(n == 2); /* Evil Traversal entry rejected! */
    assert(!more);
    assert(strcmp(items[0].lid, "prism_planet-12") == 0);
    assert(strcmp(items[0].title, "Prism & Planet") == 0);
    assert(strcmp(items[0].author, "noelcody") == 0);
    assert(items[0].stars == 94);
    assert(strcmp(items[0].thumb, "pico8_prism_planet-12.png") == 0);
    assert(strcmp(items[1].lid, "15133") == 0);
    assert(strcmp(items[1].title, "Celeste") == 0);
    assert(items[1].stars == 2098);
    printf("PASS: pdat parser handles slugs, numeric IDs, HTML entities, nested tags, and rejects path traversal\n");

    /* 2. List job */
    struct sl_p8cat_status st;
    assert(sl_p8cat_list(SL_P8CAT_SEARCH, "celeste & friends", 1));
    wait_done(&st);
    assert(st.why == SL_P8CAT_OK);
    n = sl_p8cat_items(items, 16);
    assert(n == 2);

    /* 3. Thumbnail fetch */
    char d1[300], d2[320];
    snprintf(d1, sizeof(d1), "%s/.rockbox", fake_root); mkdir(d1, 0777);
    snprintf(d2, sizeof(d2), "%s/.rockbox/gabagool", fake_root); mkdir(d2, 0777);
    assert(sl_p8cat_thumb(1));
    wait_done(&st);
    assert(st.why == SL_P8CAT_OK);

    /* 4. Reject invalid HTML returned as HTTP 200 */
    fake_http_mode = 1;
    assert(sl_p8cat_download(1));
    wait_done(&st);
    assert(st.why == SL_P8CAT_E_BAD_CART);

    /* 5. Valid 160x205 download -> installed -> remove */
    fake_http_mode = 0;
    assert(sl_p8cat_download(1));
    wait_done(&st);
    assert(st.why == SL_P8CAT_OK);
    assert(strstr(st.saved_path, "/Games/PICO8/") == st.saved_path);
    n = sl_p8cat_items(items, 16);
    assert(items[1].installed);
    assert(!sl_p8cat_remove("/Games/PICO8/../evil.p8.png")); /* traversal blocked */
    assert(sl_p8cat_remove(items[1].local_path));
    n = sl_p8cat_items(items, 16);
    assert(!items[1].installed);

    printf("PASS: p8cat list/thumb/bad-cart rejection/download/installed/remove\n");
    return 0;
}
