/* M6 has no GabagoolOS update format or rollback path. Never run the
 * R1 updater: its hard-coded .rockbox/rockbox.r1 is not this target.
 * sl_ota_signed() is still provided via dlopen'd OpenSSL for Add-on store
 * list signature verification (sloppy_addon.c). */
#include <dlfcn.h>
#include <pthread.h>
#include <string.h>
#include "sloppy_ota.h"

#define M6_OTA_ED25519 1087 /* EVP_PKEY_ED25519 */
static struct {
    bool tried, ok;
    void *(*ctx_new)(void);
    void (*ctx_free)(void *);
    void *(*raw_pub)(int, void *, const unsigned char *, size_t);
    void (*pkey_free)(void *);
    int (*dv_init)(void *, void **, const void *, void *, void *);
    int (*dv)(void *, const unsigned char *, size_t, const unsigned char *, size_t);
} m6_cr;
static pthread_mutex_t m6_cr_lock = PTHREAD_MUTEX_INITIALIZER;

static bool m6_cr_load(void)
{
    pthread_mutex_lock(&m6_cr_lock);
    if (!m6_cr.tried)
    {
        static const char *const libs[] = { "libcrypto.so.3", "libcrypto.so.1.1", "libcrypto.so" };
        m6_cr.tried = true;
        void *c = NULL;
        for (size_t i = 0; i < sizeof(libs) / sizeof(libs[0]) && !c; i++)
            c = dlopen(libs[i], RTLD_NOW | RTLD_GLOBAL);
        if (c)
        {
            *(void **)&m6_cr.ctx_new = dlsym(c, "EVP_MD_CTX_new");
            *(void **)&m6_cr.ctx_free = dlsym(c, "EVP_MD_CTX_free");
            *(void **)&m6_cr.raw_pub = dlsym(c, "EVP_PKEY_new_raw_public_key");
            *(void **)&m6_cr.pkey_free = dlsym(c, "EVP_PKEY_free");
            *(void **)&m6_cr.dv_init = dlsym(c, "EVP_DigestVerifyInit");
            *(void **)&m6_cr.dv = dlsym(c, "EVP_DigestVerify");
            m6_cr.ok = m6_cr.ctx_new && m6_cr.ctx_free && m6_cr.raw_pub &&
                       m6_cr.pkey_free && m6_cr.dv_init && m6_cr.dv;
        }
    }
    bool ok = m6_cr.ok;
    pthread_mutex_unlock(&m6_cr_lock);
    return ok;
}

bool sl_ota_signed(const unsigned char *key, const unsigned char *sig, const void *msg, size_t n)
{
    if (!m6_cr_load() || !key || !sig) return false;
    void *pk = m6_cr.raw_pub(M6_OTA_ED25519, NULL, key, 32);
    void *ctx = pk ? m6_cr.ctx_new() : NULL;
    bool ok = ctx && m6_cr.dv_init(ctx, NULL, NULL, NULL, pk) == 1 &&
              m6_cr.dv(ctx, sig, 64, msg, n) == 1;
    if (ctx) m6_cr.ctx_free(ctx);
    if (pk) m6_cr.pkey_free(pk);
    return ok;
}

void sl_ota_boot(void) { }
void sl_ota_lang(const char *code) { (void)code; }
void sl_ota_scan(void) { }
bool sl_ota_install(void) { return false; }
void sl_ota_cancel(void) { }
void sl_ota_status(struct sl_ota_status *s)
{
    memset(s, 0, sizeof *s);
    s->why = SL_OTA_E_NOKEY;
}
void sl_ota_hold(bool hold) { (void)hold; }
bool sl_ota_busy(void) { return false; }
void sl_ota_healthy(void) { }
void sl_ota_seen(void) { }
int sl_ota_swap(void) { return SL_OTA_E_NOKEY; }
int sl_ota_revert(void) { return SL_OTA_E_NOKEY; }
int sl_ota_upload_begin(uint64_t len) { (void)len; return 403; }
bool sl_ota_upload_write(const void *b, size_t n) { (void)b; (void)n; return false; }
void sl_ota_upload_end(bool complete) { (void)complete; }
void sl_ota_check_online(void) { }
bool sl_ota_download(void) { return false; }
void sl_ota_net_cancel(void) { }
int sl_ota_bootmenu_go(void) { return SL_OTA_E_NOKEY; }
bool sl_ota_feed_notes(const char *t, const char *lang, char *out, size_t n)
{
    (void)t; (void)lang;
    if (out && n) out[0] = '\0';
    return false;
}
bool sl_ota_feed_parse(const char *t, char *ver, size_t vn, char *file, size_t fn, uint64_t *size)
{
    (void)t; (void)ver; (void)vn; (void)file; (void)fn; (void)size;
    return false;
}
