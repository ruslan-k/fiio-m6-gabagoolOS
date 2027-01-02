/* Online PICO-8 catalog backend (Lexaloffle BBS). See sloppy_p8cat.h.
 * Plain POSIX on purpose: uses sl_net_http_req() with strict HTTPS validation
 * against www.lexaloffle.com and writes verified 160x205 .p8.png carts into
 * <card_root>/Games/PICO8/. GPLv2+. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sloppy_net.h"
#include "sloppy_p8cat.h"

#ifndef SL_RB_DIR
#ifdef ROCKBOX_DIR
#define SL_RB_DIR ROCKBOX_DIR
#else
#define SL_RB_DIR "/.rockbox"
#endif
#endif

#define P8CAT_HOST "https://www.lexaloffle.com"
#define P8CAT_DIR_RB "/Games/PICO8"
#define P8CAT_THUMB_RB SL_RB_DIR "/gabagool/p8-thumb.png"

static pthread_mutex_t pc_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  pc_cond = PTHREAD_COND_INITIALIZER;
static pthread_t       pc_thread;
static bool            pc_started;
static bool            pc_running;
static bool            pc_hold;
static volatile bool   pc_stop;
static int             pc_active_fd = -1;
static struct sl_p8cat_status pc_st;
static struct sl_p8cat_item   pc_items[SL_P8CAT_MAX];
static int             pc_nitems;
static char            pc_query[80];
static char            pc_req_url[512];
static char            pc_req_title[96];
static char            pc_req_lid[68];
static char            pc_thumb_lid[68];
static int             pc_req_job;
static int             pc_req_mode;
static int             pc_req_page = 1;

static const char *pc_root(void)
{
    const char *r = sl_net_card_root();
    return r ? r : "";
}

static bool pc_lid_ok(const char *s)
{
    if (!s || !s[0]) return false;
    size_t n = 0;
    for (const char *p = s; *p; p++, n++)
    {
        unsigned char c = (unsigned char)*p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return n >= 1 && n <= 64;
}

static bool pc_thumb_name_ok(const char *s)
{
    if (!s || !s[0]) return false;
    size_t n = strlen(s);
    if (n < 5 || n > 78 || strcasecmp(s + n - 4, ".png") != 0) return false;
    if (strstr(s, "..") != NULL) return false;
    for (size_t i = 0; i < n; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
    }
    return true;
}

static bool pc_png_ok(const uint8_t *buf, size_t n, unsigned need_w, unsigned need_h)
{
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    if (!buf || n < 33) return false;
    if (memcmp(buf, sig, 8) != 0 || memcmp(buf + 12, "IHDR", 4) != 0) return false;
    unsigned w = ((unsigned)buf[16] << 24) | ((unsigned)buf[17] << 16) |
                 ((unsigned)buf[18] << 8)  | (unsigned)buf[19];
    unsigned h = ((unsigned)buf[20] << 24) | ((unsigned)buf[21] << 16) |
                 ((unsigned)buf[22] << 8)  | (unsigned)buf[23];
    if (!w || !h || w > 2048 || h > 2048) return false;
    if (need_w && w != need_w) return false;
    if (need_h && h != need_h) return false;
    return true;
}

static void pc_html_unescape(const char *in, char *out, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; in[i] && w + 1 < cap; )
    {
        unsigned char c = (unsigned char)in[i];
        if (c == '&')
        {
            const char *semi = strchr(in + i, ';');
            if (semi && (semi - (in + i)) <= 10)
            {
                size_t el = (size_t)(semi - (in + i) + 1);
                if (el == 5 && !strncmp(in + i, "&amp;", 5)) { out[w++] = '&'; i += el; continue; }
                if (el == 4 && !strncmp(in + i, "&lt;", 4))  { out[w++] = '<'; i += el; continue; }
                if (el == 4 && !strncmp(in + i, "&gt;", 4))  { out[w++] = '>'; i += el; continue; }
                if (el == 6 && !strncmp(in + i, "&quot;", 6)) { out[w++] = '"'; i += el; continue; }
                if (el == 5 && !strncmp(in + i, "&#39;", 5)) { out[w++] = '\''; i += el; continue; }
                if (el == 6 && !strncasecmp(in + i, "&#x27;", 6)) { out[w++] = '\''; i += el; continue; }
                if (in[i + 1] == '#')
                {
                    unsigned long cp = 0;
                    if (in[i + 2] == 'x' || in[i + 2] == 'X')
                        cp = strtoul(in + i + 3, NULL, 16);
                    else
                        cp = strtoul(in + i + 2, NULL, 10);
                    if (cp >= 32 && cp <= 126) { out[w++] = (char)cp; i += el; continue; }
                    if (cp >= 0x80 && cp <= 0x7ff && w + 2 < cap)
                    {
                        out[w++] = (char)(0xc0 | (cp >> 6));
                        out[w++] = (char)(0x80 | (cp & 0x3f));
                        i += el;
                        continue;
                    }
                    if (cp >= 0x800 && cp <= 0xffff && w + 3 < cap)
                    {
                        out[w++] = (char)(0xe0 | (cp >> 12));
                        out[w++] = (char)(0x80 | ((cp >> 6) & 0x3f));
                        out[w++] = (char)(0x80 | (cp & 0x3f));
                        i += el;
                        continue;
                    }
                }
            }
        }
        if (c < 32 || c == 127) { i++; continue; }
        out[w++] = (char)c;
        i++;
    }
    while (w > 0 && out[w - 1] == ' ') w--;
    out[w] = '\0';
}

static void pc_clean_filename(const char *title, char *out, size_t cap)
{
    size_t w = 0;
    for (size_t i = 0; title[i] && w + 1 < cap && w < 48; i++)
    {
        unsigned char c = (unsigned char)title[i];
        if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':' ||
            c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|' || c == '[' || c == ']')
            continue;
        if (c == ' ' && (w == 0 || out[w - 1] == ' ')) continue;
        out[w++] = (char)c;
    }
    while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '.')) w--;
    out[w] = '\0';
    if (!out[0]) snprintf(out, cap, "pico8_cart");
}

static void pc_urlencode(const char *in, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t w = 0;
    for (size_t i = 0; in[i] && i < 64 && w + 4 < cap; i++)
    {
        unsigned char c = (unsigned char)in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out[w++] = (char)c;
        else
        {
            out[w++] = '%';
            out[w++] = hex[c >> 4];
            out[w++] = hex[c & 0x0f];
        }
    }
    out[w] = '\0';
}

static void pc_skip_ws(const char **pp, const char *end)
{
    while (*pp < end && (**pp == ' ' || **pp == '\t' || **pp == '\r' || **pp == '\n'))
        (*pp)++;
}

static bool pc_read_field(const char **pp, const char *end, char *out, size_t cap)
{
    const char *p = *pp;
    pc_skip_ws(&p, end);
    if (p >= end || *p == ']') return false;
    if (out && cap) out[0] = '\0';

    char q = *p;
    if (q == '"' || q == '\'' || q == '`')
    {
        p++;
        size_t w = 0;
        while (p < end)
        {
            if (*p == '\\' && p + 1 < end)
            {
                p++;
                char ch = *p++;
                if (ch == 'n' || ch == 'r' || ch == 't') ch = ' ';
                if (out && w + 1 < cap) out[w++] = ch;
                continue;
            }
            if (*p == q) { p++; break; }
            if (out && w + 1 < cap) out[w++] = *p;
            p++;
        }
        if (out && cap) out[w] = '\0';
    }
    else if (q == '[')
    {
        int depth = 0;
        while (p < end)
        {
            if (*p == '"' || *p == '\'' || *p == '`')
            {
                char iq = *p++;
                while (p < end && *p != iq)
                {
                    if (*p == '\\' && p + 1 < end) p++;
                    p++;
                }
                if (p < end) p++;
                continue;
            }
            if (*p == '[') depth++;
            else if (*p == ']') { depth--; if (depth == 0) { p++; break; } }
            p++;
        }
    }
    else
    {
        size_t w = 0;
        while (p < end && *p != ',' && *p != ']')
        {
            if (out && w + 1 < cap) out[w++] = *p;
            p++;
        }
        if (out && cap)
        {
            while (w > 0 && (out[w - 1] == ' ' || out[w - 1] == '\t')) w--;
            out[w] = '\0';
        }
    }
    pc_skip_ws(&p, end);
    if (p < end && *p == ',') p++;
    *pp = p;
    return true;
}

static bool pc_extract_lid_thumb(const char *thumb_path, char *lid, size_t lid_cap, char *thumb, size_t thumb_cap)
{
    static const char pfx[] = "/bbs/thumbs/";
    if (strncmp(thumb_path, pfx, sizeof(pfx) - 1) != 0) return false;
    const char *base = thumb_path + sizeof(pfx) - 1;
    if (!pc_thumb_name_ok(base)) return false;

    const char *stem = base;
    if (!strncmp(base, "pico8_", 6)) stem = base + 6;
    else if (!strncmp(base, "pico", 4)) stem = base + 4;
    else return false;

    size_t slen = strlen(stem);
    if (slen <= 4 || strcasecmp(stem + slen - 4, ".png") != 0) return false;
    size_t llen = slen - 4;
    if (llen >= lid_cap) return false;
    memcpy(lid, stem, llen);
    lid[llen] = '\0';
    if (!pc_lid_ok(lid)) return false;
    snprintf(thumb, thumb_cap, "%.78s", base);
    return true;
}

int sl_p8cat_parse_html(const char *html, size_t len, struct sl_p8cat_item *out, int max, bool *has_more)
{
    if (has_more) *has_more = false;
    if (!html || !out || max <= 0) return 0;

    const char *end = html + len;
    const char *p = NULL;
    for (const char *s = html; s + 6 < end; s++)
    {
        if (!memcmp(s, "pdat=[", 6)) { p = s + 6; break; }
    }
    if (!p) return 0;

    int count = 0;
    while (p < end && count < max)
    {
        pc_skip_ws(&p, end);
        if (p >= end || *p == ']') break;
        if (*p == ',') { p++; continue; }
        if (*p != '[') break;
        p++;

        char raw_title[128] = "", raw_thumb[160] = "", raw_author[96] = "", raw_stars[32] = "";
        int field = 0;
        while (p < end)
        {
            pc_skip_ws(&p, end);
            if (p >= end) break;
            if (*p == ']') { p++; break; }
            char *dst = NULL;
            size_t cap = 0;
            if (field == 2)      { dst = raw_title;  cap = sizeof(raw_title); }
            else if (field == 3) { dst = raw_thumb;  cap = sizeof(raw_thumb); }
            else if (field == 8) { dst = raw_author; cap = sizeof(raw_author); }
            else if (field == 12){ dst = raw_stars;  cap = sizeof(raw_stars); }
            if (!pc_read_field(&p, end, dst, cap)) break;
            field++;
        }

        struct sl_p8cat_item it;
        memset(&it, 0, sizeof(it));
        if (field >= 13 && pc_extract_lid_thumb(raw_thumb, it.lid, sizeof(it.lid), it.thumb, sizeof(it.thumb)))
        {
            pc_html_unescape(raw_title, it.title, sizeof(it.title));
            pc_html_unescape(raw_author, it.author, sizeof(it.author));
            if (!it.title[0]) snprintf(it.title, sizeof(it.title), "%s", it.lid);
            it.stars = (int)strtol(raw_stars, NULL, 10);
            if (it.stars < 0) it.stars = 0;
            out[count++] = it;
        }
    }

    if (has_more) *has_more = (count >= 30);
    return count;
}

static void pc_mark_installed_locked(void)
{
    const char *root = pc_root();
    if (!root || !root[0] || pc_nitems <= 0) return;

    char dir_path[SL_P8CAT_PATH_MAX + 64];
    snprintf(dir_path, sizeof(dir_path), "%s" P8CAT_DIR_RB, root);
    DIR *d = opendir(dir_path);
    for (int i = 0; i < pc_nitems; i++)
    {
        pc_items[i].installed = false;
        pc_items[i].local_path[0] = '\0';
    }
    if (!d) return;

    struct dirent *e;
    while ((e = readdir(d)) != NULL)
    {
        const char *nm = e->d_name;
        if (nm[0] == '.') continue;
        size_t nl = strlen(nm);
        if (nl > 240) continue;
        bool is_p8 = (nl > 7 && !strcasecmp(nm + nl - 7, ".p8.png")) ||
                     (nl > 3 && !strcasecmp(nm + nl - 3, ".p8"));
        if (!is_p8) continue;

        for (int i = 0; i < pc_nitems; i++)
        {
            if (pc_items[i].installed) continue;
            char bracket[80], exact_lid[80], clean[64], exact_clean[76];
            snprintf(bracket, sizeof(bracket), "[%.64s].p8.png", pc_items[i].lid);
            snprintf(exact_lid, sizeof(exact_lid), "%.64s.p8.png", pc_items[i].lid);
            pc_clean_filename(pc_items[i].title, clean, sizeof(clean));
            snprintf(exact_clean, sizeof(exact_clean), "%s.p8.png", clean);

            bool match = !strcasecmp(nm, exact_lid) || !strcasecmp(nm, exact_clean);
            if (!match && nl >= strlen(bracket) && !strcasecmp(nm + nl - strlen(bracket), bracket))
                match = true;
            if (match)
            {
                pc_items[i].installed = true;
                snprintf(pc_items[i].local_path, sizeof(pc_items[i].local_path), P8CAT_DIR_RB "/%.240s", nm);
            }
        }
    }
    closedir(d);
}

void sl_p8cat_refresh_installed(void)
{
    pthread_mutex_lock(&pc_lock);
    pc_mark_installed_locked();
    pthread_mutex_unlock(&pc_lock);
}

struct pc_sink {
    uint8_t *buf;
    size_t len, cap;
    bool over;
};

static bool pc_sink_cb(void *ctx, const char *data, size_t n)
{
    struct pc_sink *s = (struct pc_sink *)ctx;
    if (pc_stop) return false;
    if (s->len + n > s->cap)
    {
        s->over = true;
        return false;
    }
    memcpy(s->buf + s->len, data, n);
    s->len += n;
    pthread_mutex_lock(&pc_lock);
    pc_st.done = (uint32_t)s->len;
    pc_st.seq++;
    pthread_mutex_unlock(&pc_lock);
    return true;
}

static bool pc_mkdirs(const char *root)
{
    char p[SL_P8CAT_PATH_MAX + 64];
    snprintf(p, sizeof(p), "%s/Games", root);
    if (mkdir(p, 0777) < 0 && errno != EEXIST) return false;
    snprintf(p, sizeof(p), "%s" P8CAT_DIR_RB, root);
    if (mkdir(p, 0777) < 0 && errno != EEXIST) return false;
    return true;
}

static bool pc_write_atomic(const char *dst, const uint8_t *buf, size_t len, int *err_out)
{
    char tmp[SL_P8CAT_PATH_MAX + 80];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", dst) >= (int)sizeof(tmp))
    {
        *err_out = SL_P8CAT_E_CARD;
        return false;
    }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
    {
        *err_out = (errno == ENOSPC) ? SL_P8CAT_E_SPACE : SL_P8CAT_E_CARD;
        return false;
    }
    pthread_mutex_lock(&pc_lock);
    pc_active_fd = fd;
    pthread_mutex_unlock(&pc_lock);

    size_t off = 0;
    int werr = 0;
    while (off < len && !pc_stop)
    {
        ssize_t w = write(fd, buf + off, len - off);
        if (w <= 0) { werr = errno ? errno : EIO; break; }
        off += (size_t)w;
    }
    if (!werr && off == len)
        if (fsync(fd) < 0) werr = errno;

    pthread_mutex_lock(&pc_lock);
    if (pc_active_fd == fd) pc_active_fd = -1;
    pthread_mutex_unlock(&pc_lock);
    if (close(fd) < 0 && !werr) werr = errno;

    if (pc_stop)
    {
        unlink(tmp);
        *err_out = SL_P8CAT_E_STOPPED;
        return false;
    }
    if (werr || off != len || rename(tmp, dst) < 0)
    {
        int re = werr ? werr : errno;
        unlink(tmp);
        *err_out = (re == ENOSPC) ? SL_P8CAT_E_SPACE : SL_P8CAT_E_CARD;
        return false;
    }
    return true;
}

static int pc_fetch_buf(const char *url, size_t cap, uint8_t **out_buf, size_t *out_len)
{
    *out_buf = NULL;
    *out_len = 0;
    if (!sl_net_tls_checked()) return SL_P8CAT_E_TLS;
    uint8_t *buf = malloc(cap + 1);
    if (!buf) return SL_P8CAT_E_SPACE;

    struct pc_sink sink = { .buf = buf, .len = 0, .cap = cap, .over = false };
    struct sl_net_req r;
    memset(&r, 0, sizeof(r));
    r.method = "GET";
    r.url = url;
    r.ua = "GabagoolOS";
    r.timeout_ms = 20000;
    r.stop = &pc_stop;
    r.sink = pc_sink_cb;
    r.ctx = &sink;
    r.https_only = true;
    r.public_only = true;
    r.any_host = false;

    int status = sl_net_http_req(&r);
    if (pc_stop) { free(buf); return SL_P8CAT_E_STOPPED; }
    if (sink.over) { free(buf); return SL_P8CAT_E_BAD_CART; }
    if (status != 200 || sink.len == 0)
    {
        free(buf);
        return r.cert_bad ? SL_P8CAT_E_TLS : SL_P8CAT_E_NET;
    }
    buf[sink.len] = '\0';
    *out_buf = buf;
    *out_len = sink.len;
    return SL_P8CAT_OK;
}

static void *pc_worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&pc_lock);
    for (;;)
    {
        while (pc_req_job == SL_P8CAT_JOB_NONE || pc_hold)
            pthread_cond_wait(&pc_cond, &pc_lock);

        int job = pc_req_job;
        int mode = pc_req_mode;
        int page = pc_req_page;
        char url[512], title[96], lid[68];
        snprintf(url, sizeof(url), "%s", pc_req_url);
        snprintf(title, sizeof(title), "%s", pc_req_title);
        snprintf(lid, sizeof(lid), "%s", pc_req_lid);
        pc_req_job = SL_P8CAT_JOB_NONE;
        pc_running = true;
        pc_stop = false;

        pc_st.busy = true;
        pc_st.job = job;
        pc_st.why = SL_P8CAT_OK;
        pc_st.done = 0;
        pc_st.total = 0;
        pc_st.saved_path[0] = '\0';
        snprintf(pc_st.lid, sizeof(pc_st.lid), "%s", lid);
        pc_st.seq++;
        pthread_mutex_unlock(&pc_lock);

        uint8_t *buf = NULL;
        size_t len = 0;
        int why = SL_P8CAT_OK;

        if (job == SL_P8CAT_JOB_LIST)
        {
            why = pc_fetch_buf(url, SL_P8CAT_HTML_CAP, &buf, &len);
            if (why == SL_P8CAT_OK)
            {
                struct sl_p8cat_item tmp[SL_P8CAT_MAX];
                bool more = false;
                int n = sl_p8cat_parse_html((const char *)buf, len, tmp, SL_P8CAT_MAX, &more);
                if (mode == SL_P8CAT_RANDOM) more = false;
                free(buf);
                buf = NULL;

                pthread_mutex_lock(&pc_lock);
                memcpy(pc_items, tmp, (size_t)n * sizeof(tmp[0]));
                pc_nitems = n;
                pc_st.mode = mode;
                pc_st.page = page;
                pc_st.has_more = more;
                pc_mark_installed_locked();
                pthread_mutex_unlock(&pc_lock);
            }
        }
        else if (job == SL_P8CAT_JOB_THUMB)
        {
            why = pc_fetch_buf(url, SL_P8CAT_THUMB_CAP, &buf, &len);
            if (why == SL_P8CAT_OK)
            {
                if (!pc_png_ok(buf, len, 0, 0))
                    why = SL_P8CAT_E_BAD_CART;
                else
                {
                    const char *root = pc_root();
                    if (!root || !root[0]) why = SL_P8CAT_E_CARD;
                    else
                    {
                        char d1[SL_P8CAT_PATH_MAX + 64], dst[SL_P8CAT_PATH_MAX + 64];
                        snprintf(d1, sizeof(d1), "%s" SL_RB_DIR "/gabagool", root);
                        mkdir(d1, 0777);
                        snprintf(dst, sizeof(dst), "%s" P8CAT_THUMB_RB, root);
                        if (pc_write_atomic(dst, buf, len, &why))
                        {
                            pthread_mutex_lock(&pc_lock);
                            snprintf(pc_thumb_lid, sizeof(pc_thumb_lid), "%s", lid);
                            pthread_mutex_unlock(&pc_lock);
                        }
                    }
                }
            }
        }
        else if (job == SL_P8CAT_JOB_GET)
        {
            why = pc_fetch_buf(url, SL_P8CAT_CART_CAP, &buf, &len);
            if (why == SL_P8CAT_OK)
            {
                if (!pc_png_ok(buf, len, 160, 205))
                    why = SL_P8CAT_E_BAD_CART;
                else
                {
                    const char *root = pc_root();
                    if (!root || !root[0] || !pc_mkdirs(root))
                        why = SL_P8CAT_E_CARD;
                    else
                    {
                        char clean[64], rb[SL_P8CAT_PATH_MAX], dst[SL_P8CAT_PATH_MAX + 64];
                        pc_clean_filename(title, clean, sizeof(clean));
                        snprintf(rb, sizeof(rb), P8CAT_DIR_RB "/%s [%s].p8.png", clean, lid);
                        snprintf(dst, sizeof(dst), "%s%s", root, rb);
                        if (pc_write_atomic(dst, buf, len, &why))
                        {
                            pthread_mutex_lock(&pc_lock);
                            snprintf(pc_st.saved_path, sizeof(pc_st.saved_path), "%s", rb);
                            pc_mark_installed_locked();
                            pthread_mutex_unlock(&pc_lock);
                        }
                    }
                }
            }
        }
        free(buf);

        pthread_mutex_lock(&pc_lock);
        pc_running = false;
        pc_st.busy = false;
        pc_st.why = why;
        pc_st.seq++;
        pthread_cond_broadcast(&pc_cond);
    }
    return NULL;
}

static bool pc_ensure_thread_locked(void)
{
    if (pc_started) return true;
    if (pthread_create(&pc_thread, NULL, pc_worker, NULL) != 0)
        return false;
    pc_started = true;
    return true;
}

bool sl_p8cat_list(int mode, const char *query, int page)
{
    if (page < 1) page = 1;
    if (page > 500) page = 500;
    pthread_mutex_lock(&pc_lock);
    if (pc_hold || pc_st.busy || pc_req_job != SL_P8CAT_JOB_NONE || !pc_ensure_thread_locked())
    {
        pthread_mutex_unlock(&pc_lock);
        return false;
    }
    if (mode == SL_P8CAT_SEARCH && query && query[0])
    {
        char enc[200];
        pc_urlencode(query, enc, sizeof(enc));
        snprintf(pc_query, sizeof(pc_query), "%s", query);
        snprintf(pc_req_url, sizeof(pc_req_url),
                 P8CAT_HOST "/bbs/lister.php?use_hurl=1&cat=7&sub=2&mode=carts&search=%s&page=%d", enc, page);
    }
    else if (mode == SL_P8CAT_NEW)
    {
        pc_query[0] = '\0';
        snprintf(pc_req_url, sizeof(pc_req_url),
                 P8CAT_HOST "/bbs/lister.php?use_hurl=1&cat=7&sub=2&mode=carts&orderby=ts&page=%d", page);
    }
    else if (mode == SL_P8CAT_RANDOM)
    {
        pc_query[0] = '\0';
        snprintf(pc_req_url, sizeof(pc_req_url),
                 P8CAT_HOST "/bbs/lister.php?use_hurl=1&cat=7&sub=2&mode=carts&orderby=lucky&page=1");
    }
    else
    {
        mode = SL_P8CAT_FEATURED;
        pc_query[0] = '\0';
        snprintf(pc_req_url, sizeof(pc_req_url),
                 P8CAT_HOST "/bbs/lister.php?use_hurl=1&cat=7&sub=2&mode=carts&orderby=featured&page=%d", page);
    }
    pc_req_mode = mode;
    pc_req_page = page;
    pc_req_lid[0] = '\0';
    pc_req_title[0] = '\0';
    pc_req_job = SL_P8CAT_JOB_LIST;
    pc_st.busy = true;
    pc_st.job = SL_P8CAT_JOB_LIST;
    pc_st.seq++;
    pthread_cond_broadcast(&pc_cond);
    pthread_mutex_unlock(&pc_lock);
    return true;
}

bool sl_p8cat_thumb(int idx)
{
    pthread_mutex_lock(&pc_lock);
    if (pc_hold || pc_st.busy || pc_req_job != SL_P8CAT_JOB_NONE ||
        idx < 0 || idx >= pc_nitems || !pc_thumb_name_ok(pc_items[idx].thumb) ||
        !pc_ensure_thread_locked())
    {
        pthread_mutex_unlock(&pc_lock);
        return false;
    }
    snprintf(pc_req_url, sizeof(pc_req_url), P8CAT_HOST "/bbs/thumbs/%s", pc_items[idx].thumb);
    snprintf(pc_req_lid, sizeof(pc_req_lid), "%s", pc_items[idx].lid);
    pc_req_title[0] = '\0';
    pc_req_job = SL_P8CAT_JOB_THUMB;
    pc_st.busy = true;
    pc_st.job = SL_P8CAT_JOB_THUMB;
    pc_st.seq++;
    pthread_cond_broadcast(&pc_cond);
    pthread_mutex_unlock(&pc_lock);
    return true;
}

bool sl_p8cat_download(int idx)
{
    pthread_mutex_lock(&pc_lock);
    if (pc_hold || pc_st.busy || pc_req_job != SL_P8CAT_JOB_NONE ||
        idx < 0 || idx >= pc_nitems || !pc_lid_ok(pc_items[idx].lid) ||
        !pc_ensure_thread_locked())
    {
        pthread_mutex_unlock(&pc_lock);
        return false;
    }
    snprintf(pc_req_url, sizeof(pc_req_url), P8CAT_HOST "/bbs/get_cart.php?cat=7&lid=%s", pc_items[idx].lid);
    snprintf(pc_req_lid, sizeof(pc_req_lid), "%s", pc_items[idx].lid);
    snprintf(pc_req_title, sizeof(pc_req_title), "%s", pc_items[idx].title);
    pc_req_job = SL_P8CAT_JOB_GET;
    pc_st.busy = true;
    pc_st.job = SL_P8CAT_JOB_GET;
    pc_st.seq++;
    pthread_cond_broadcast(&pc_cond);
    pthread_mutex_unlock(&pc_lock);
    return true;
}

bool sl_p8cat_remove(const char *local_path)
{
    static const char pfx[] = P8CAT_DIR_RB "/";
    if (!local_path || strncmp(local_path, pfx, sizeof(pfx) - 1) != 0) return false;
    const char *nm = local_path + sizeof(pfx) - 1;
    if (!nm[0] || strchr(nm, '/') != NULL || strstr(nm, "..") != NULL) return false;
    size_t nl = strlen(nm);
    if (!((nl > 7 && !strcasecmp(nm + nl - 7, ".p8.png")) ||
          (nl > 3 && !strcasecmp(nm + nl - 3, ".p8"))))
        return false;
    const char *root = pc_root();
    if (!root || !root[0]) return false;
    char full[SL_P8CAT_PATH_MAX + 64];
    snprintf(full, sizeof(full), "%s%s", root, local_path);
    if (unlink(full) != 0) return false;
    sl_p8cat_refresh_installed();
    return true;
}

void sl_p8cat_cancel(void)
{
    pthread_mutex_lock(&pc_lock);
    pc_stop = true;
    pthread_cond_broadcast(&pc_cond);
    pthread_mutex_unlock(&pc_lock);
}

void sl_p8cat_hold(bool on)
{
    pthread_mutex_lock(&pc_lock);
    pc_hold = on;
    if (on)
    {
        pc_stop = true;
        if (pc_req_job != SL_P8CAT_JOB_NONE)
        {
            pc_req_job = SL_P8CAT_JOB_NONE;
            if (!pc_running)
            {
                pc_st.busy = false;
                pc_st.why = SL_P8CAT_E_STOPPED;
                pc_st.seq++;
            }
        }
        while (pc_running)
            pthread_cond_wait(&pc_cond, &pc_lock);
    }
    pthread_cond_broadcast(&pc_cond);
    pthread_mutex_unlock(&pc_lock);
}

void sl_p8cat_status(struct sl_p8cat_status *out)
{
    if (!out) return;
    pthread_mutex_lock(&pc_lock);
    *out = pc_st;
    pthread_mutex_unlock(&pc_lock);
}

int sl_p8cat_items(struct sl_p8cat_item *out, int max)
{
    if (!out || max <= 0) return 0;
    pthread_mutex_lock(&pc_lock);
    int n = pc_nitems < max ? pc_nitems : max;
    memcpy(out, pc_items, (size_t)n * sizeof(out[0]));
    pthread_mutex_unlock(&pc_lock);
    return n;
}

bool sl_p8cat_thumb_path(char *out, size_t n)
{
    if (!out || !n) return false;
    snprintf(out, n, "%s", P8CAT_THUMB_RB);
    return true;
}
