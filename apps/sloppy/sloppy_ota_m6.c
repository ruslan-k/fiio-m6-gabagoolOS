/* M6 has no GabagoolOS update format or rollback path. Never run the
 * R1 updater: its hard-coded .rockbox/rockbox.r1 is not this target. */
#include <string.h>
#include "sloppy_ota.h"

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
