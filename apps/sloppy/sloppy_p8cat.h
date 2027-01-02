/* Online PICO-8 catalog backend (Lexaloffle BBS).
 * Plain POSIX, no Rockbox headers: all network and SD writes run on one
 * background pthread, matching sloppy_addon.c. GPLv2+. */
#ifndef SLOPPY_P8CAT_H
#define SLOPPY_P8CAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SL_P8CAT_MAX 40
#define SL_P8CAT_PATH_MAX 260
#define SL_P8CAT_CART_CAP (256 * 1024)
#define SL_P8CAT_THUMB_CAP (128 * 1024)
#define SL_P8CAT_HTML_CAP (256 * 1024)

enum { SL_P8CAT_FEATURED = 0, SL_P8CAT_NEW, SL_P8CAT_RANDOM, SL_P8CAT_SEARCH };

enum { SL_P8CAT_JOB_NONE = 0, SL_P8CAT_JOB_LIST, SL_P8CAT_JOB_THUMB, SL_P8CAT_JOB_GET };

enum {
    SL_P8CAT_OK = 0,
    SL_P8CAT_E_NET,
    SL_P8CAT_E_TLS,
    SL_P8CAT_E_PARSE,
    SL_P8CAT_E_BAD_CART,
    SL_P8CAT_E_SPACE,
    SL_P8CAT_E_CARD,
    SL_P8CAT_E_STOPPED,
};

struct sl_p8cat_item {
    char lid[68];
    char title[96];
    char author[48];
    char thumb[80];
    int stars;
    bool installed;
    char local_path[SL_P8CAT_PATH_MAX];
};

struct sl_p8cat_status {
    bool busy;
    int job, why, mode, page;
    bool has_more;
    uint32_t done, total;
    unsigned seq;
    char lid[68];
    char saved_path[SL_P8CAT_PATH_MAX];
};

bool sl_p8cat_list(int mode, const char *query, int page);
bool sl_p8cat_thumb(int idx);
bool sl_p8cat_download(int idx);
bool sl_p8cat_remove(const char *local_path);
void sl_p8cat_cancel(void);
void sl_p8cat_hold(bool on);
void sl_p8cat_status(struct sl_p8cat_status *out);
int  sl_p8cat_items(struct sl_p8cat_item *out, int max);
bool sl_p8cat_thumb_path(char *out, size_t n);
void sl_p8cat_refresh_installed(void);

/* Pure HTML parser exported for host tests */
int  sl_p8cat_parse_html(const char *html, size_t len, struct sl_p8cat_item *out, int max, bool *has_more);

#endif
