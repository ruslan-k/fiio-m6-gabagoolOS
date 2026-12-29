/* Add-on packs through the real installer, a folder standing in for the card. run-addon-test.sh.
 *   addon_test <card> install <pack> [cut] | boot | list | remove <id> | full <pack> | fuzz <pack> <n> */
#define _GNU_SOURCE 1
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/uio.h>
#include <unistd.h>
#include "inflate.h"
#include "sloppy_addon.h"
#include "sloppy_net.h"
#include "sloppy_ota.h"

extern long long sl_addon_free_fake;
extern int sl_addon_cut_after, sl_addon_steps;
static const char *card;
/* a card that fills up after so many bytes */
static long fills = -1;
ssize_t write(int fd, const void *b, size_t n)
{
    if (fills >= 0 && (fills -= (long)n) < 0) { fills = 0; errno = ENOSPC; return -1; }
    return writev(fd, &(struct iovec){ (void *)b, n }, 1);
}
const char *sl_net_card_root(void) { return card; }
void sl_log(const char *fmt, ...) { (void)fmt; }

/* the internet: a folder, its files served whatever the address before their name; a signature is good
 * when it is the list's first 64 bytes turned over */
extern const unsigned char *sl_addon_test_key;
static const char *web;
static bool no_tls;
static volatile int slow, hung;
bool sl_net_tls_checked(void) { return !no_tls; }
bool sl_ota_signed(const unsigned char *key, const unsigned char *sig, const void *msg, size_t n)
{
    for (int i = 0; i < 64; i++) if ((size_t)i >= n || sig[i] != (unsigned char)~((const unsigned char *)msg)[i]) return false;
    return key == sl_addon_test_key;
}
int sl_net_http_req(struct sl_net_req *r)
{
    char p[900], b[1500];
    bool first = true;
    assert(r->public_only && !r->any_cert && !strncmp(r->url, "https://", 8));
    snprintf(p, sizeof p, "%s/%s", web, strrchr(r->url, '/') + 1);
    FILE *f = fopen(p, "rb");
    if (!f) return 404;
    for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0; ) 
    {
        if (!r->sink(r->ctx, b, n)) { fclose(f); return -1; }
        if (first && slow) { hung = 1; while (slow) usleep(1000); hung = 0; }    /* deaf to stop, as a name being looked up is */
        first = false;
    }
    fclose(f);
    return 200;
}

/* a block whose table of lengths is all zeros, read in memory that was never cleared */
static uint32_t zeros_in(void *b, uint32_t n, void *ctx) { int *at = ctx; memset(b, 0, n); if (!*at) *(char *)b = 5; *at += 1; return *at > 4 ? 0 : n; }
static uint32_t zeros_out(const void *b, uint32_t n, void *ctx) { (void)b; (void)n; (void)ctx; return 0; }

static int finish(void)
{
    struct sl_addon_status s;
    do { usleep(200); sl_addon_status(&s); } while (s.busy);
    return s.why;
}
static int put(const char *pack) { assert(sl_addon_install(pack, false)); return finish(); }
int main(int argc, char **argv)
{
    assert(argc > 2);
    card = argv[1];
    const char *what = argv[2];
    if (!strcmp(what, "install"))
    {
        if (argc > 4) sl_addon_cut_after = atoi(argv[4]);
        printf("%d\n", put(argv[3]));
    }
    else if (!strcmp(what, "boot")) sl_addon_boot();
    else if (!strcmp(what, "nocodes"))
        for (int fill = 0; fill < 256; fill++)
        {
            int at = 0;
            void *m = malloc(inflate_size);
            memset(m, fill, inflate_size);
            assert(inflate(m, INFLATE_RAW, zeros_in, &at, zeros_out, NULL) == -29);
            free(m);
        }
    else if (!strcmp(what, "file")) { char p[800]; printf("%d\n", sl_addon_file(argv[3], argv[4], p, sizeof p)); }
    else if (!strcmp(what, "full")) { sl_addon_free_fake = 1 << 20; printf("%d\n", put(argv[3])); }
    else if (!strcmp(what, "fills")) { fills = 20000; printf("%d\n", put(argv[3])); }
    else if (!strcmp(what, "remove")) { assert(sl_addon_remove(argv[3])); printf("%d\n", finish()); }
    else if (!strcmp(what, "hold"))
    {
        assert(sl_addon_install(argv[3], false));
        sl_addon_hold(true);             /* back only once nothing is open on the card */
        struct sl_addon_status s;
        sl_addon_status(&s);
        assert(!s.busy && !sl_addon_install(argv[3], false));
        sl_addon_hold(false);
        printf("%d\n", s.why);
    }
    else if (!strcmp(what, "list"))
    {
        static struct sl_addon a[SL_ADDON_MAX];
        int n = sl_addon_list(a, SL_ADDON_MAX);
        for (int i = 0; i < n; i++)
        {
            char p[800];
            int k = 0;
            while (sl_addon_picture(a[i].id, k, p, sizeof p)) k++;
            printf("%s|%d|%s|%s|%s|%s|%u|%d|%d\n", a[i].id, a[i].kind, a[i].name, a[i].author, a[i].version, a[i].about, a[i].size, a[i].files, k);
        }
    }
    else if (!strcmp(what, "store"))
    {   /* <folder> <address or -> <key 0/1> [number to install] */
        static const unsigned char key[32] = { 1 };
        web = argv[3];
        sl_addon_test_key = argv[5][0] == '1' ? key : NULL;
        no_tls = argv[5][0] == 'n';
        if (!sl_store_open(strcmp(argv[4], "-") ? argv[4] : NULL)) { puts("address"); return 0; }
        int why = finish();
        printf("%d %d", why, sl_store_count());
        struct sl_addon a;
        for (int i = 0; sl_store_item(i, &a); i++) printf(" %s", a.id);
        if (argc > 6)
        {
            int k = atoi(argv[6]);
            char p[800];
            sl_store_picture_path(p, sizeof p);
            printf(" | %d", sl_store_get(k) ? finish() : -1);
            printf(" %d", sl_store_picture(k) ? finish() : -1);
            printf(" %d", access(p, R_OK) == 0);
        }
        sl_store_close();
        assert(!sl_store_count());
        puts("");
    }
    else if (!strcmp(what, "slow"))
    {   /* <folder>: a server that hangs. Its list is never taken for ours, and USB mode doesn't wait for it */
        static const unsigned char key[32] = { 1 };
        const char *s = "https://a.example/x", *half = "/.rockbox/gabagool/addons/.get-pack";
        char p[800];
        struct sl_addon_status st;
        web = argv[3]; sl_addon_test_key = key;
        assert(sl_store_open(NULL) && !finish() && sl_store_holds(NULL) && !sl_store_holds(s));
        slow = 1;
        assert(sl_store_open(s) && !sl_store_count() && !sl_store_holds(NULL));
        while (!hung) usleep(1000);
        assert(!sl_store_open(NULL) && !sl_store_holds(NULL));
        slow = 0; assert(!finish() && sl_store_count() > 0 && sl_store_holds(s) && !sl_store_holds(NULL));
        slow = 1; assert(sl_store_open(NULL) && !sl_store_count());
        while (!hung) usleep(1000);
        sl_addon_hold(true);             /* a list on its way: back at once, the job still there */
        sl_addon_status(&st); assert(st.busy); sl_addon_hold(false); slow = 0;
        finish(); assert(!sl_store_count() && !sl_store_holds(NULL));
        assert(sl_store_open(NULL) && !finish());
        slow = 1; assert(sl_store_get(0));
        while (!hung) usleep(1000);
        snprintf(p, sizeof p, "%s%s", card, half); assert(!access(p, F_OK));
        sl_addon_hold(true); sl_addon_status(&st); assert(st.busy && access(p, F_OK));   /* a pack on its way: its file gone before USB mode goes on */
        sl_addon_hold(false); slow = 0;
        assert(finish() == SL_ADDON_E_STOPPED && access(p, F_OK) && sl_store_get(0) && !finish());
        sl_store_close();
    }
    else if (!strcmp(what, "fuzzlist"))
    {
        FILE *f = fopen(argv[3], "rb");
        static char b[1 << 16], c[1 << 16];
        size_t n = fread(b, 1, sizeof b, f);
        fclose(f);
        char tmp[600];
        snprintf(tmp, sizeof tmp, "%s/index.json", card);
        web = card;
        srand(11);
        int whole = 0;
        for (int i = 0; i < atoi(argv[4]); i++)
        {
            memcpy(c, b, n);
            for (int k = rand() % 5; k >= 0; k--) c[(size_t)rand() % n] = rand() % 2 ? "\"{}[],:\\u0"[rand() % 10] : (char)rand();
            f = fopen(tmp, "wb");
            fwrite(c, 1, rand() % 6 ? n : (size_t)rand() % n, f);
            fclose(f);
            assert(sl_store_open("https://a.example/x"));
            whole += finish() == 0;
        }
        unlink(tmp);
        printf("%d\n", whole);
    }
    else if (!strcmp(what, "fuzz"))
    {   /* the pack with bytes changed, cut or doubled: any answer will do, but never a fault */
        FILE *f = fopen(argv[3], "rb");
        static unsigned char b[1 << 20], c[1 << 20];
        size_t n = fread(b, 1, sizeof b, f);
        fclose(f);
        assert(n > 0 && n < sizeof b);
        char tmp[600];
        snprintf(tmp, sizeof tmp, "%s/fuzz.gbaddon", card);
        int seen[16] = { 0 };
        srand(7);
        for (int i = 0; i < atoi(argv[4]); i++)
        {
            memcpy(c, b, n);
            size_t len = rand() % 8 ? n : (size_t)rand() % n;
            for (int k = rand() % 6; k >= 0; k--)
            {
                size_t man = 12u + (b[8] | (size_t)b[9] << 8), at = rand() % 3 ? (size_t)rand() % man : (size_t)rand() % n;
                if (rand() % 3 == 0) at = n - 1 - (size_t)rand() % (n < 400 ? n : 400);      /* the zip's list */
                c[at] = rand() % 2 ? (unsigned char)rand() : (unsigned char)(c[at] ^ 1 << rand() % 8);
            }
            f = fopen(tmp, "wb");
            fwrite(c, 1, len, f);
            fclose(f);
            int why = put(tmp);
            assert(why >= 0 && why < 16);
            seen[why]++;
        }
        unlink(tmp);
        for (int i = 0; i < 9; i++) printf("%d ", seen[i]);
        puts("");
    }
    return 0;
}
