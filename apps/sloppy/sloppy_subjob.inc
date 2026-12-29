/* GabagoolOS and a music server: the worker, the files and the answers' reader (see
 * sloppy_subsonic.h), included after sloppy_podjob.inc, whose file helpers it uses. GPLv2+. One
 * lock guards everything; the network is never waited on under it. Subsonic requests carry
 * md5(password + salt) with a new salt, or the OpenSubsonic API key; the password is never logged
 * or sent, except over HTTPS to a server that takes no tokens. */
#include "sloppy_subsonic.h"
#include "sloppy_lastfm_state.h"           /* MD5 */
#include "sloppy_stream.h"

char sl_sub_folder[64] = "/Subsonic";
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
unsigned sl_sub_idle_ms = 30000;
#define SJ_IDLE_MS sl_sub_idle_ms
#else
#define SJ_IDLE_MS 30000u
#endif
#define SJ_JOBS 32
#define SJ_ANSWERS 6
#define SJ_ART_Q 48
#define SJ_POOL_CAP (768 * 1024)
#define SJ_ART_CAP (2 * 1024 * 1024)
#define SJ_SCROB_MAX 200
#define SJ_CACHE_MAX 8000
#define SJ_PIN_MAX 64
#define SJ_SERVERS SL_SUB_STATE "/servers.tsv"
#define SJ_PREFS SL_SUB_STATE "/prefs.txt"
#define SJ_CACHE SL_SUB_STATE "/cache.tsv"
#define SJ_PINS SL_SUB_STATE "/pins.tsv"
#define SJ_QUEUE SL_SUB_STATE "/queue.tsv"
#define SJ_SCROBS SL_SUB_STATE "/scrobbles.tsv"
#define SJ_SYNC_CFG SL_SUB_STATE "/sync.cfg"
#define SJ_SYNC_MANIFEST SL_SUB_STATE "/sync-manifest.tsv"
#define SJ_SYNC_INDEX SL_SUB_STATE "/sync-index.tsv"
#define SJ_SYNC_SEEN SL_SUB_STATE "/sync-seen.tsv"

static void sj_sync_on_online(bool up, bool was);
static void sj_sync_on_hold(bool hold);
static void sj_sync_tick(void);
static bool sj_sync_is_busy(void);

/* a song on the card, or coming: its words in one block */
enum { SF_ID, SF_ALBUM_ID, SF_COVER, SF_TITLE, SF_ARTIST, SF_ALBUM, SF_SUFFIX, SF_REL, SF_N };
struct sj_song {
    uint32_t server, size_kb, used, sess, dur;
    uint16_t track, disc;
    uint8_t pinned, starred;
    char *f[SF_N];                        /* f[0] is the block */
};
struct sj_dl { struct sj_song s; unsigned session; bool pin; uint32_t est_kb; int stream; };   /* stream: it can play while it comes */
struct sj_srv { struct sl_sub_server pub; char secret[160]; char uid[40], dev[20]; };   /* Jellyfin's and Emby's: the user's id, ours */
struct sj_pin { uint32_t server; uint8_t kind; char id[48], name[96]; int n; char *ids; };   /* ids: NUL separated */
struct sj_scrob { uint32_t server, when; bool sub; char id[48]; };
struct sj_job {
    int kind, what, offset;
    unsigned req;
    bool on, save;
    uint32_t id;
    char arg[200], url[192], user[64], secret[160];
};
static pthread_mutex_t sj_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sj_cond = PTHREAD_COND_INITIALIZER;
static struct {
    bool up, online, hold, stop_job;
    pthread_t thread;
    struct sj_job jobs[SJ_JOBS];
    int n_jobs;
    struct sl_sub_status st;
    unsigned req_next, session;
    /* servers */
    bool srv_read;
    struct sj_srv srv[SL_SUB_SERVERS];
    int n_srv;
    uint32_t active;
    /* settings */
    bool prefs_read;
    struct sl_sub_prefs prefs;
    /* the cache */
    bool cache_read, cache_dirty;
    struct sj_song *cache;
    int n_cache, cap_cache;
    uint32_t clock;
    long long used_kb;
    bool pins_read;
    struct sj_pin *pins;
    int n_pins;
    /* downloads */
    bool q_read;
    struct sj_dl *q;
    int n_q, cap_q;
    bool dl_on, dl_cover;                 /* dl_cover: its folder's cover has been seen to */
    struct sl_net_dl dl;
    uint32_t dl_from;
    unsigned dl_no;
    int dl_fails;
    uint32_t dl_retry_at;
    /* answers for the interface */
    struct sl_sub_list ans[SJ_ANSWERS];
    bool ans_ok[SJ_ANSWERS];
    unsigned forgot[8];
    /* covers wanted */
    char art_q[SJ_ART_Q][48];
    int n_art;
    /* plays to tell */
    bool scrob_read;
    struct sj_scrob *scrob;
    int n_scrob;
    uint32_t scrob_retry_at;
} sj;

static uint32_t sj_ms(void) { return lj_ms(); }

/* small things */
static void sj_hex(char *out, const unsigned char *b, size_t n)
{
    static const char x[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { out[2 * i] = x[b[i] >> 4]; out[2 * i + 1] = x[b[i] & 15]; }
    out[2 * n] = '\0';
}
static bool sj_unhex(char *out, size_t cap, const char *h)
{
    size_t n = strlen(h);
    if (n % 2 || n / 2 >= cap) return false;
    for (size_t i = 0; i < n / 2; i++)
    {
        unsigned v;
        if (sscanf(h + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (char)v;
    }
    out[n / 2] = '\0';
    return true;
}
/* a salt nobody can guess twice: the clock, a counter and the urandom the system has */
static void sj_salt(char out[17])
{
    static uint32_t x, k;
    if (!x)
    {
        int fd = open("/dev/urandom", O_RDONLY);
        if (fd >= 0) { if (read(fd, &x, sizeof x) != (ssize_t)sizeof x) x = 0; close(fd); }
        x ^= (uint32_t)time(NULL) ^ (sj_ms() << 12) ^ (uint32_t)getpid();
        if (!x) x = 0x9e3779b9u;
    }
    unsigned char b[8];
    for (int i = 0; i < 8; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; b[i] = (unsigned char)(x >> 8) ^ (unsigned char)(++k * 37); }
    sj_hex(out, b, 8);
}
/* a JSON string's inside: quotes, backslashes and control characters escaped */
static void sj_json_str(char *out, size_t n, const char *s)
{
    size_t k = 0;
    for (; s && *s && k + 7 < n; s++)
    {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { out[k++] = '\\'; out[k++] = (char)c; }
        else if (c < 32) k += (size_t)snprintf(out + k, n - k, "\\u%04x", c);
        else out[k++] = (char)c;
    }
    out[k] = '\0';
}
void sl_sub_token(const char *secret, const char *salt, char out[33])
{
    struct sl_md5 m;
    sl_md5_init(&m);
    sl_md5_add(&m, secret, strlen(secret));
    sl_md5_add(&m, salt, strlen(salt));
    sl_md5_hex(&m, out);
}
/* "music.example.com" -> https, "192.168.1.5:4533" -> http; no "/rest" or slash at the end */
bool sl_sub_url_fix(const char *in, char *out, size_t n)
{
    char b[192];
    size_t k = 0;
    for (; in && *in && k + 1 < sizeof b; in++) if ((unsigned char)*in > ' ') b[k++] = *in;
    b[k] = '\0';
    while (k && b[k - 1] == '/') b[--k] = '\0';
    if (k >= 5 && !strcasecmp(b + k - 5, "/rest")) { k -= 5; b[k] = '\0'; }
    while (k && b[k - 1] == '/') b[--k] = '\0';
    if (!k) return false;
    const char *host = b;
    bool scheme = !strncasecmp(b, "http://", 7) || !strncasecmp(b, "https://", 8);
    if (scheme) host = strstr(b, "://") + 3;
    else if (strstr(b, "://")) return false;   /* ftp:// and the like */
    if (!host[0] || host[0] == '/' || host[0] == ':') return false;
    for (const char *c = host; *c && *c != '/'; c++)
        if (!isalnum((unsigned char)*c) && !strchr(".-:[]_", *c)) return false;
    if (scheme) return snprintf(out, n, "%s", b) < (int)n;
    /* no scheme: a local address or a port is a home server, a name a proxied one */
    bool local = strchr(host, ':') || isdigit((unsigned char)host[0]) || strstr(host, ".local") || !strchr(host, '.');
    return snprintf(out, n, "%s://%s", local ? "http" : "https", b) < (int)n;
}
void sl_sub_file_name(char *out, size_t n, int disc, int track, const char *title, const char *ext)
{
    char t[120], num[16] = "";
    sl_pod_clean_name(t, sizeof t, title && title[0] ? title : "Track");
    if (track > 0 && disc > 1) snprintf(num, sizeof num, "%d-%02d ", disc, track);
    else if (track > 0) snprintf(num, sizeof num, "%02d ", track);
    snprintf(out, n, "%s%s.%s", num, t, sl_pod_clean_ext(ext, "mp3"));
}

/* the answers' reader: a JSON reader fed bytes as they come. It keeps its path (each container's
 * kind and key) and tells the builder (the Subsonic one below, or Audiobookshelf's in
 * sloppy_absjob.inc) of every container opened and closed and every value. */
#define SJ_DEPTH 20
struct sj_json {
    int d;                                /* containers open; the root object is 1 */
    struct { bool obj; char key[24], name[24]; } st[SJ_DEPTH + 1];
    bool in_str, esc, in_lit, str_key, expect_key, bad;
    int u_left;
    uint32_t u_val, u_hi;
    char buf[640];
    size_t bn;
    /* another builder (NULL: Subsonic's) */
    void *cb;
    void (*cb_open)(void *cb, struct sj_json *j);
    void (*cb_close)(void *cb, struct sj_json *j);
    void (*cb_value)(void *cb, struct sj_json *j, const char *v, bool quoted);
};
struct sj_build {
    struct sl_sub_list *l;                /* NULL: a ping, nothing to keep */
    bool resp, failed, open, ext_api;
    int code, item_d, head_d, err_d, ext_d;
    struct sl_sub_item cur;
    char msg[96], kind[24], version[16];
};
static void sjb_open(struct sj_build *b, struct sj_json *j);
static void sjb_close(struct sj_build *b, struct sj_json *j);
static void sjb_value(struct sj_build *b, struct sj_json *j, const char *v, bool quoted);
static void sj_buf_utf8(struct sj_json *j, uint32_t v)
{
    char u[4];
    int n = v < 0x80 ? 1 : v < 0x800 ? 2 : v < 0x10000 ? 3 : 4;
    if (n == 1) u[0] = (char)v;
    else if (n == 2) { u[0] = (char)(0xc0 | v >> 6); u[1] = (char)(0x80 | (v & 63)); }
    else if (n == 3) { u[0] = (char)(0xe0 | v >> 12); u[1] = (char)(0x80 | (v >> 6 & 63)); u[2] = (char)(0x80 | (v & 63)); }
    else { u[0] = (char)(0xf0 | v >> 18); u[1] = (char)(0x80 | (v >> 12 & 63)); u[2] = (char)(0x80 | (v >> 6 & 63)); u[3] = (char)(0x80 | (v & 63)); }
    if (j->bn + (size_t)n < sizeof j->buf) { memcpy(j->buf + j->bn, u, (size_t)n); j->bn += (size_t)n; }
}
static void sj_on_value(struct sj_json *j, struct sj_build *b, const char *v, bool quoted)
{
    if (j->cb_value) j->cb_value(j->cb, j, v, quoted); else sjb_value(b, j, v, quoted);
}
static void sj_lit_end(struct sj_json *j, struct sj_build *b)
{
    j->in_lit = false;
    j->buf[j->bn] = '\0';
    if (j->d >= 1) sj_on_value(j, b, j->buf, false);
}
static void sj_feed(struct sj_json *j, struct sj_build *b, const char *data, size_t n)
{
    for (size_t i = 0; i < n && !j->bad; i++)
    {
        char c = data[i];
        if (j->in_str)
        {
            if (j->u_left)
            {
                int h = isdigit((unsigned char)c) ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
                if (h < 0) { j->u_left = 0; continue; }
                j->u_val = j->u_val << 4 | (uint32_t)h;
                if (--j->u_left) continue;
                uint32_t v = j->u_val;
                if (v >= 0xd800 && v < 0xdc00) { j->u_hi = v; continue; }
                if (v >= 0xdc00 && v < 0xe000) { if (!j->u_hi) continue; v = 0x10000 + ((j->u_hi - 0xd800) << 10) + (v - 0xdc00); }
                j->u_hi = 0;
                sj_buf_utf8(j, v);
                continue;
            }
            if (j->esc)
            {
                j->esc = false;
                char o = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
                if (c == 'u') { j->u_left = 4; j->u_val = 0; continue; }
                if (j->bn + 1 < sizeof j->buf) j->buf[j->bn++] = o;
                continue;
            }
            if (c == '\\') { j->esc = true; continue; }
            if (c != '"') { if (j->bn + 1 < sizeof j->buf) j->buf[j->bn++] = c; continue; }
            j->in_str = false;
            j->buf[j->bn] = '\0';
            if (j->str_key) { snprintf(j->st[j->d].key, sizeof j->st[j->d].key, "%s", j->buf); j->expect_key = false; }
            else if (j->d >= 1) sj_on_value(j, b, j->buf, true);
            continue;
        }
        if (j->in_lit)
        {
            if (isalnum((unsigned char)c) || c == '.' || c == '-' || c == '+')
            {
                if (j->bn + 1 < sizeof j->buf) j->buf[j->bn++] = c;
                continue;
            }
            sj_lit_end(j, b);
        }
        switch (c)
        {
            case '{': case '[':
            {
                if (j->d >= SJ_DEPTH) { j->bad = true; break; }
                const char *name = j->d == 0 ? "" : j->st[j->d].obj ? j->st[j->d].key : j->st[j->d].name;
                j->d++;
                j->st[j->d].obj = c == '{';
                snprintf(j->st[j->d].name, sizeof j->st[j->d].name, "%s", name);
                j->st[j->d].key[0] = '\0';
                j->expect_key = c == '{';
                if (j->cb_open) j->cb_open(j->cb, j); else sjb_open(b, j);
                break;
            }
            case '}': case ']':
                if (j->d <= 0) { j->bad = true; break; }
                if (j->cb_close) j->cb_close(j->cb, j); else sjb_close(b, j);
                j->d--;
                j->expect_key = false;
                break;
            case '"':
                j->in_str = true;
                j->bn = 0;
                j->str_key = j->d >= 1 && j->st[j->d].obj && j->expect_key;
                break;
            case ':': j->expect_key = false; break;
            case ',': if (j->d >= 1 && j->st[j->d].obj) j->expect_key = true; break;
            case ' ': case '\t': case '\r': case '\n': break;
            default:
                j->in_lit = true;
                j->bn = 0;
                j->buf[j->bn++] = c;
                break;
        }
    }
}

/* the list's words, kept once in its pool */
static uint32_t sj_pool(struct sl_sub_list *l, const char *s)
{
    if (!s || !s[0]) return 0;
    size_t n = strlen(s) + 1;
    if (l->pool_n + n > l->pool_cap)
    {
        size_t want = l->pool_cap ? l->pool_cap * 2 : 4096;
        while (want < l->pool_n + n) want *= 2;
        if (want > SJ_POOL_CAP) return 0;
        char *p = realloc(l->pool, want);
        if (!p) return 0;
        if (!l->pool) p[0] = '\0', l->pool_n = 1;
        l->pool = p;
        l->pool_cap = want;
    }
    memcpy(l->pool + l->pool_n, s, n);
    uint32_t at = (uint32_t)l->pool_n;
    l->pool_n += n;
    return at;
}
static int sj_kind_of(const char *name)
{
    if (!strcmp(name, "artist")) return SL_SUB_ARTIST;
    if (!strcmp(name, "album")) return SL_SUB_ALBUM;
    if (!strcmp(name, "song") || !strcmp(name, "entry")) return SL_SUB_SONG;
    if (!strcmp(name, "playlist")) return SL_SUB_PLAYLIST;
    if (!strcmp(name, "genre")) return SL_SUB_GENRE;
    return 0;
}
static void sjb_open(struct sj_build *b, struct sj_json *j)
{
    int d = j->d;
    if (!j->st[d].obj) return;
    const char *name = j->st[d].name;
    bool in_arr = d > 1 && !j->st[d - 1].obj;
    if (d == 2 && !strcmp(name, "subsonic-response")) b->resp = true;
    if (d == 3 && !strcmp(name, "error")) b->err_d = d;
    if (d == 4 && in_arr && !strcmp(name, "openSubsonicExtensions")) b->ext_d = d;
    if (!b->l || b->item_d) return;
    int kind = sj_kind_of(name);
    if (!kind) return;
    if (in_arr) { b->item_d = d; memset(&b->cur, 0, sizeof b->cur); b->cur.kind = (uint8_t)kind; }
    else if (d == 3 && kind != SL_SUB_SONG && !b->head_d) { b->head_d = d; memset(&b->l->head, 0, sizeof b->l->head); b->l->head.kind = (uint8_t)kind; }
}
static void sjb_close(struct sj_build *b, struct sj_json *j)
{
    int d = j->d;
    if (d == b->err_d) b->err_d = 0;
    if (d == b->ext_d) b->ext_d = 0;
    if (d == b->head_d) b->head_d = 0;
    if (d != b->item_d || !b->l) return;
    b->item_d = 0;
    struct sl_sub_list *l = b->l;
    if (l->n >= SL_SUB_LIST_MAX) return;
    if (l->n == l->cap)
    {
        int want = l->cap ? l->cap * 2 : 64;
        if (want > SL_SUB_LIST_MAX) want = SL_SUB_LIST_MAX;
        struct sl_sub_item *it = realloc(l->it, (size_t)want * sizeof *it);
        if (!it) return;
        l->it = it;
        l->cap = want;
    }
    l->it[l->n++] = b->cur;
}
static void sjb_field(struct sl_sub_list *l, struct sl_sub_item *it, const char *k, const char *v)
{
    long num = atol(v);
    if (!strcmp(k, "id")) it->id = sj_pool(l, v);
    else if (!strcmp(k, "value") && it->kind == SL_SUB_GENRE) { it->title = sj_pool(l, v); it->id = it->title; }
    else if ((!strcmp(k, "name") || !strcmp(k, "title")) && !it->title) it->title = sj_pool(l, v);
    else if (!strcmp(k, "artist") || (!strcmp(k, "owner") && !it->artist)) it->artist = sj_pool(l, v);
    else if (!strcmp(k, "album")) it->album = sj_pool(l, v);
    else if (!strcmp(k, "albumId")) it->album_id = sj_pool(l, v);
    else if (!strcmp(k, "artistId")) it->artist_id = sj_pool(l, v);
    else if (!strcmp(k, "coverArt")) it->cover = sj_pool(l, v);
    else if (!strcmp(k, "suffix")) it->suffix = sj_pool(l, v);
    else if (!strcmp(k, "track")) it->track = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "discNumber")) it->disc = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "year")) it->year = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "duration")) it->dur = (uint32_t)(num > 0 ? num : 0);
    else if (!strcmp(k, "size")) it->size = (uint32_t)(num > 0 ? (num > 0x7fffffffL ? 0x7fffffffL : num) : 0);
    else if (!strcmp(k, "songCount") || (!strcmp(k, "albumCount") && it->kind != SL_SUB_GENRE)) it->count = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "starred")) it->starred = v[0] != '\0';
}
static void sjb_value(struct sj_build *b, struct sj_json *j, const char *v, bool quoted)
{
    int d = j->d;
    const char *k = j->st[d].obj ? j->st[d].key : j->st[d].name;
    if (d == 2 && b->resp)
    {
        if (!strcmp(k, "status")) b->failed = strcmp(v, "ok") != 0;
        else if (!strcmp(k, "type")) snprintf(b->kind, sizeof b->kind, "%s", v);
        else if (!strcmp(k, "serverVersion")) snprintf(b->version, sizeof b->version, "%s", v);
        else if (!strcmp(k, "version") && !b->version[0]) snprintf(b->version, sizeof b->version, "%s", v);
        else if (!strcmp(k, "openSubsonic")) b->open = !strcmp(v, "true");
        return;
    }
    if (b->err_d && d == b->err_d)
    {
        if (!strcmp(k, "code")) b->code = atoi(v);
        else if (!strcmp(k, "message")) snprintf(b->msg, sizeof b->msg, "%s", v);
        return;
    }
    if (b->ext_d && d == b->ext_d)
    {
        if (!strcmp(k, "name") && !strcmp(v, "apiKeyAuthentication")) b->ext_api = true;
        return;
    }
    if (!b->l || (!quoted && !strcmp(v, "null"))) return;
    if (b->item_d && d == b->item_d) sjb_field(b->l, &b->cur, k, v);
    else if (b->head_d && d == b->head_d && !b->item_d) sjb_field(b->l, &b->l->head, k, v);
}

/* servers */
static void sj_srv_load(void)
{
    if (sj.srv_read) return;
    sj.srv_read = true;
    sj.n_srv = 0;
    size_t len;
    char *b = pj_slurp(SJ_SERVERS, 64 * 1024, &len);
    if (!b) return;
    char *s = b, *line;
    bool first = true;
    while ((line = strsep(&s, "\n")))
    {
        if (first)
        {
            first = false;
            if (strncmp(line, "SUB1\t", 5)) break;
            sj.active = (uint32_t)strtoul(line + 5, NULL, 16);
            continue;
        }
        if (!line[0] || sj.n_srv >= SL_SUB_SERVERS) continue;
        char *f = line;
        struct sj_srv *v = &sj.srv[sj.n_srv];
        memset(v, 0, sizeof *v);
        v->pub.id = (uint32_t)strtoul(pj_next(&f), NULL, 16);
        snprintf(v->pub.url, sizeof v->pub.url, "%s", pj_next(&f));
        snprintf(v->pub.user, sizeof v->pub.user, "%s", pj_next(&f));
        int flags = atoi(pj_next(&f));
        v->pub.api_key = flags & 1; v->pub.plain = flags & 2; v->pub.open = flags & 4;
        v->pub.family = flags & 8 ? SL_SUB_JELLYFIN : flags & 16 ? SL_SUB_EMBY : SL_SUB_SUBSONIC;
        snprintf(v->pub.kind, sizeof v->pub.kind, "%s", pj_next(&f));
        snprintf(v->pub.version, sizeof v->pub.version, "%s", pj_next(&f));
        snprintf(v->pub.name, sizeof v->pub.name, "%s", pj_next(&f));
        const char *hex = pj_next(&f);
        snprintf(v->uid, sizeof v->uid, "%s", pj_next(&f));    /* an older line has neither: "" */
        snprintf(v->dev, sizeof v->dev, "%s", pj_next(&f));
        if (v->pub.id && v->pub.url[0] && sj_unhex(v->secret, sizeof v->secret, hex)) sj.n_srv++;
    }
    memset(b, 0, len);
    free(b);
    bool found = false;
    for (int i = 0; i < sj.n_srv; i++) found |= sj.srv[i].pub.id == sj.active;
    if (!found) sj.active = sj.n_srv ? sj.srv[0].pub.id : 0;
}
/* the servers file holds the passwords: the owner's only, written aside then put in place, the buffer wiped */
static bool sj_srv_save(void)
{
    if (sj.hold) return false;
    struct pj_buf o = { 0 };
    pj_add(&o, "SUB1\t%08x\n", (unsigned)sj.active);
    for (int i = 0; i < sj.n_srv; i++)
    {
        const struct sj_srv *v = &sj.srv[i];
        char a[4][200], hex[2 * sizeof v->secret + 1];
        sj_hex(hex, (const unsigned char *)v->secret, strlen(v->secret));
        pj_add(&o, "%08x\t%s\t%s\t%d\t%s\t%s\t%s\t%s\t%s\t%s\n", (unsigned)v->pub.id, v->pub.url, pj_f(v->pub.user, a[0], sizeof a[0]),
               (v->pub.api_key ? 1 : 0) | (v->pub.plain ? 2 : 0) | (v->pub.open ? 4 : 0) |
               (v->pub.family == SL_SUB_JELLYFIN ? 8 : v->pub.family == SL_SUB_EMBY ? 16 : 0), pj_f(v->pub.kind, a[1], 24),
               pj_f(v->pub.version, a[2], 16), pj_f(v->pub.name, a[3], sizeof a[3]), hex, v->uid, v->dev);
        memset(hex, 0, sizeof hex);
    }
    bool ok = false;
    char p[512], tmp[520];
    pj_mkdirs(SL_SUB_STATE);
    if (!o.bad && o.b && pj_real(p, sizeof p, SJ_SERVERS) && snprintf(tmp, sizeof tmp, "%s.new", p) < (int)sizeof tmp)
    {
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0)
        {
            ok = write(fd, o.b, o.n) == (ssize_t)o.n && fsync(fd) == 0;
            if (close(fd)) ok = false;
            if (ok) ok = rename(tmp, p) == 0;
            if (!ok) unlink(tmp);
        }
    }
    if (o.b) { memset(o.b, 0, o.cap); free(o.b); }
    sj.st.servers_seq++;
    sj.st.seq++;
    return ok;
}
static struct sj_srv *sj_srv_find(uint32_t id)
{
    sj_srv_load();
    if (!id) id = sj.active;
    for (int i = 0; i < sj.n_srv; i++) if (sj.srv[i].pub.id == id) return &sj.srv[i];
    return NULL;
}

/* settings */
static void sj_prefs_load(void)
{
    if (sj.prefs_read) return;
    sj.prefs_read = true;
    sj.prefs.quality = SL_SUB_Q_ORIGINAL;
    sj.prefs.limit_gb = 2;
    char *b = pj_slurp(SJ_PREFS, 256, NULL);
    int q, g;
    if (b && sscanf(b, "SUBP %d %d", &q, &g) == 2 && q >= 0 && q <= 2 && g >= 0 && g <= 1024) { sj.prefs.quality = q; sj.prefs.limit_gb = g; }
    free(b);
}

/* the cache */
static void sj_song_free(struct sj_song *s) { free(s->f[0]); memset(s, 0, sizeof *s); }
static bool sj_song_set(struct sj_song *s, const char *const v[SF_N])
{
    size_t n = 0;
    for (int i = 0; i < SF_N; i++) n += strlen(v[i] ? v[i] : "") + 1;
    char *b = malloc(n), *w = b;
    if (!b) return false;
    for (int i = 0; i < SF_N; i++) { s->f[i] = w; w = pj_put(w, v[i] ? v[i] : ""); }
    return true;
}
static void sj_cache_load(void)
{
    if (sj.cache_read) return;
    sj.cache_read = true;
    size_t len;
    char *b = pj_slurp(SJ_CACHE, 8 * 1024 * 1024, &len);
    if (!b) return;
    char *s = b, *line;
    bool first = true;
    while ((line = strsep(&s, "\n")))
    {
        if (first) { first = false; if (strncmp(line, "SUBC\t", 5)) break; sj.clock = (uint32_t)strtoul(line + 5, NULL, 10); continue; }
        if (!line[0] || sj.n_cache >= SJ_CACHE_MAX) continue;
        if (sj.n_cache == sj.cap_cache)
        {
            int want = sj.cap_cache ? sj.cap_cache * 2 : 32;
            struct sj_song *c = realloc(sj.cache, (size_t)want * sizeof *c);
            if (!c) break;
            sj.cache = c;
            sj.cap_cache = want;
        }
        char *f = line;
        struct sj_song e;
        memset(&e, 0, sizeof e);
        e.server = (uint32_t)strtoul(pj_next(&f), NULL, 16);
        e.size_kb = (uint32_t)strtoul(pj_next(&f), NULL, 10);
        e.used = (uint32_t)strtoul(pj_next(&f), NULL, 10);
        e.pinned = (uint8_t)atoi(pj_next(&f));
        e.track = (uint16_t)atoi(pj_next(&f));
        e.disc = (uint16_t)atoi(pj_next(&f));
        e.dur = (uint32_t)strtoul(pj_next(&f), NULL, 10);
        e.starred = (uint8_t)atoi(pj_next(&f));
        const char *v[SF_N];
        for (int i = 0; i < SF_N; i++) v[i] = pj_next(&f);
        if (!v[SF_ID][0] || !v[SF_REL][0] || !sj_song_set(&e, v)) continue;
        sj.cache[sj.n_cache++] = e;
        sj.used_kb += e.size_kb;
    }
    free(b);
}
static void sj_cache_save(void)
{
    if (sj.hold) { sj.cache_dirty = true; return; }
    struct pj_buf o = { 0 };
    pj_add(&o, "SUBC\t%u\n", (unsigned)sj.clock);
    for (int i = 0; i < sj.n_cache; i++)
    {
        const struct sj_song *e = &sj.cache[i];
        pj_add(&o, "%08x\t%u\t%u\t%d\t%d\t%d\t%u\t%d", (unsigned)e->server, (unsigned)e->size_kb, (unsigned)e->used, e->pinned,
               e->track, e->disc, (unsigned)e->dur, e->starred);
        for (int k = 0; k < SF_N; k++) { char f[400]; pj_add(&o, "\t%s", pj_f(e->f[k], f, sizeof f)); }
        pj_add(&o, "\n");
    }
    pj_mkdirs(SL_SUB_STATE);
    sj.cache_dirty = o.bad || !o.b || !pj_write(SJ_CACHE, o.b, o.n);
    free(o.b);
}
static struct sj_song *sj_cache_find(uint32_t server, const char *id)
{
    sj_cache_load();
    for (int i = 0; i < sj.n_cache; i++)
        if (sj.cache[i].server == server && !strcmp(sj.cache[i].f[SF_ID], id)) return &sj.cache[i];
    return NULL;
}
static struct sj_song *sj_cache_rel(const char *rel)
{
    sj_cache_load();
    for (int i = 0; i < sj.n_cache; i++) if (!strcmp(sj.cache[i].f[SF_REL], rel)) return &sj.cache[i];
    return NULL;
}
static bool sj_rb_path(char *out, size_t n, const char *rel) { return snprintf(out, n, "%s/%s", sl_sub_folder, rel) < (int)n; }
/* a song's file and the folders it leaves empty (an album's cover.jpg with them) */
static void sj_cache_drop(int i)
{
    struct sj_song *e = &sj.cache[i];
    char rb[600], real[700];
    if (sj_rb_path(rb, sizeof rb, e->f[SF_REL]) && pj_real(real, sizeof real, rb))
    {
        unlink(real);
        char *sl = strrchr(real, '/');
        if (sl)
        {
            /* the album's folder: anything of ours still in it? */
            *sl = '\0';
            bool other = false;
            size_t dl = strlen(e->f[SF_REL]) - strlen(strrchr(e->f[SF_REL], '/') ? strrchr(e->f[SF_REL], '/') : "");
            for (int k = 0; k < sj.n_cache && !other; k++)
                if (k != i && !strncmp(sj.cache[k].f[SF_REL], e->f[SF_REL], dl) && sj.cache[k].f[SF_REL][dl] == '/') other = true;
            if (!other)
            {
                char cov[720];
                snprintf(cov, sizeof cov, "%s/cover.jpg", real);
                unlink(cov);
                rmdir(real);
                if ((sl = strrchr(real, '/'))) { *sl = '\0'; rmdir(real); }   /* the artist's, when it was the last */
            }
        }
    }
    sj.used_kb -= e->size_kb;
    if (sj.used_kb < 0) sj.used_kb = 0;
    sj_song_free(e);
    sj.cache[i] = sj.cache[--sj.n_cache];
}
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
unsigned sl_sub_test_limit_kb;
#endif
static long long sj_limit_kb(void)
{
    sj_prefs_load();
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
    if (sl_sub_test_limit_kb) return sl_sub_test_limit_kb;
#endif
    if (sj.prefs.limit_gb <= 0) return 0; /* 0 = no limit (bounded only by free card space) */
    return (long long)sj.prefs.limit_gb * 1024 * 1024;
}
/* room for need_kb more: the least recently played go, never one kept offline or the play's own */
static bool sj_make_room(uint32_t need_kb)
{
    long long lim = sj_limit_kb();
    if (lim <= 0)
    {
        const char *root = sl_net_card_root();
        struct statvfs sv;
        if (!root || statvfs(root, &sv) != 0) return true;
        uint64_t avail_kb = ((uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize) / 1024u;
        return avail_kb >= (uint64_t)need_kb + (256u * 1024u);
    }
    /* what could go, first: when even all of it is not room enough, nothing goes */
    uint64_t could = 0;
    for (int i = 0; i < sj.n_cache; i++)
        if (!sj.cache[i].pinned && !(sj.session && sj.cache[i].sess == sj.session)) could += sj.cache[i].size_kb;
    if ((uint64_t)sj.used_kb + need_kb > (uint64_t)lim + could) return false;
    bool gone = false;
    while (sj.used_kb + need_kb > lim)
    {
        int best = -1;
        for (int i = 0; i < sj.n_cache; i++)
        {
            const struct sj_song *e = &sj.cache[i];
            if (e->pinned || (sj.session && e->sess == sj.session)) continue;
            if (best < 0 || e->used < sj.cache[best].used) best = i;
        }
        if (best < 0) break;
        sj_cache_drop(best);
        gone = true;
    }
    if (gone) { sj_cache_save(); sj.st.cache_seq++; sj.st.seq++; }
    return sj.used_kb + need_kb <= lim;
}

/* the song of a file under our folder, here or on its way */
static struct sj_song *sj_song_rel(const char *rel)
{
    struct sj_song *e = sj_cache_rel(rel);
    for (int i = 0; i < sj.n_q && !e; i++) if (!strcmp(sj.q[i].s.f[SF_REL], rel)) e = &sj.q[i].s;
    return e;
}

/* kept offline */
static void sj_pins_load(void)
{
    if (sj.pins_read) return;
    sj.pins_read = true;
    size_t len;
    char *b = pj_slurp(SJ_PINS, 2 * 1024 * 1024, &len);
    if (!b) return;
    sj.pins = calloc(SJ_PIN_MAX, sizeof *sj.pins);
    char *s = b, *line;
    while (sj.pins && (line = strsep(&s, "\n")))
    {
        if (!line[0] || sj.n_pins >= SJ_PIN_MAX) continue;
        char *f = line;
        struct sj_pin *p = &sj.pins[sj.n_pins];
        p->server = (uint32_t)strtoul(pj_next(&f), NULL, 16);
        p->kind = (uint8_t)atoi(pj_next(&f));
        snprintf(p->id, sizeof p->id, "%s", pj_next(&f));
        snprintf(p->name, sizeof p->name, "%s", pj_next(&f));
        char *ids = pj_next(&f);
        size_t n = strlen(ids);
        p->ids = malloc(n + 2);
        if (!p->ids || !p->id[0]) { free(p->ids); p->ids = NULL; continue; }
        p->n = 0;
        char *w = p->ids, *id;
        while ((id = strsep(&ids, ",")))
            if (id[0]) { w = pj_put(w, id); p->n++; }
        *w = '\0';
        sj.n_pins++;
    }
    free(b);
}
static void sj_pins_save(void)
{
    if (sj.hold) return;
    struct pj_buf o = { 0 };
    for (int i = 0; i < sj.n_pins; i++)
    {
        const struct sj_pin *p = &sj.pins[i];
        char nm[100];
        pj_add(&o, "%08x\t%d\t%s\t%s\t", (unsigned)p->server, p->kind, p->id, pj_f(p->name, nm, sizeof nm));
        const char *id = p->ids;
        for (int k = 0; k < p->n; k++, id += strlen(id) + 1) pj_add(&o, "%s%s", k ? "," : "", id);
        pj_add(&o, "\n");
    }
    pj_mkdirs(SL_SUB_STATE);
    if (!o.b) { char p[512]; if (pj_real(p, sizeof p, SJ_PINS)) unlink(p); }
    else if (!o.bad) pj_write(SJ_PINS, o.b, o.n);
    free(o.b);
}
static struct sj_pin *sj_pin_find(uint32_t server, int kind, const char *id)
{
    sj_pins_load();
    for (int i = 0; i < sj.n_pins; i++)
        if (sj.pins[i].server == server && sj.pins[i].kind == kind && !strcmp(sj.pins[i].id, id)) return &sj.pins[i];
    return NULL;
}
static bool sj_pinned_song(uint32_t server, const char *id)
{
    sj_pins_load();
    for (int i = 0; i < sj.n_pins; i++)
    {
        if (sj.pins[i].server != server) continue;
        const char *s = sj.pins[i].ids;
        for (int k = 0; k < sj.pins[i].n; k++, s += strlen(s) + 1) if (!strcmp(s, id)) return true;
    }
    return false;
}

/* Jellyfin and Emby: one API, two names for its headers. Lists ask /Items (or /Artists,
 * /Playlists/<id>/Items), read as they come into the same sl_sub_list. The key goes in a header; a
 * wget download, which takes no header, carries it in its address. Pictures need no key. */
#define SJ_JF_VER "1.1"
#define SJ_JF_F "&Fields=ChildCount&EnableImageTypes=Primary&ImageTypeLimit=1&EnableUserData=true"
enum { SJF_NONE, SJF_INFO, SJF_AUTH, SJF_LIST };
struct sj_jfb {
    struct sl_sub_list *l;
    int mode, kind;                       /* kind: what a list's items are when they don't say */
    bool head, got_head;                  /* the first item is the list's head (an album's, a playlist's) */
    int item_d;                           /* the item open: its depth */
    struct sl_sub_item cur;
    bool aa, aa_id, prim, al_prim;        /* the item's album artist seen, by name and id; its own picture; its album's */
    long total;
    char product[32], version[16], id[40];   /* /System/Info/Public */
    char token[160], uid[40];             /* a sign-in's */
    char raw[96];                         /* an error's words */
    size_t rawn;
};
struct sj_jf_sink { struct sj_json j; struct sj_jfb b; };
static bool sj_list_room(struct sl_sub_list *l);
static void sjf_open(void *cb, struct sj_json *j)
{
    struct sj_jfb *b = cb;
    int d = j->d;
    if (b->mode != SJF_LIST || b->item_d || d != 3 || !j->st[d].obj || j->st[d - 1].obj || strcmp(j->st[d].name, "Items")) return;
    b->item_d = d;
    memset(&b->cur, 0, sizeof b->cur);
    b->cur.kind = (uint8_t)b->kind;
    b->aa = b->aa_id = b->prim = b->al_prim = false;
}
static void sjf_close(void *cb, struct sj_json *j)
{
    struct sj_jfb *b = cb;
    if (!b->item_d || j->d != b->item_d) return;
    b->item_d = 0;
    struct sl_sub_item *it = &b->cur;
    struct sl_sub_list *l = b->l;
    /* its picture: a song's is its album's when the album has one (one cover, not one a song) */
    if (b->al_prim && it->album_id && (it->kind == SL_SUB_SONG || !b->prim)) it->cover = it->album_id;
    else if (b->prim) it->cover = it->id;
    if (!it->kind || !it->id) return;
    if (b->head) { if (!b->got_head) { l->head = *it; b->got_head = true; } return; }
    if (l->n >= SL_SUB_LIST_MAX || !sj_list_room(l)) return;
    l->it[l->n++] = *it;
}
/* "mov,mp4,m4a,m4b,3gp" is an m4a; else the first */
static void sjf_suffix(char *out, size_t n, const char *v)
{
    char b[64];
    snprintf(b, sizeof b, ",%s,", v);
    if (strstr(b, ",m4a,")) { snprintf(out, n, "m4a"); return; }
    snprintf(out, n, "%.*s", (int)strcspn(v, ","), v);
}
static void sjf_field(struct sj_jfb *b, const char *k, const char *v)
{
    struct sl_sub_list *l = b->l;
    struct sl_sub_item *it = &b->cur;
    long num = atol(v);
    if (!strcmp(k, "Id")) it->id = sj_pool(l, v);
    else if (!strcmp(k, "Name")) it->title = sj_pool(l, v);
    else if (!strcmp(k, "Type"))
        it->kind = (uint8_t)(!strcmp(v, "Audio") ? SL_SUB_SONG : !strcmp(v, "MusicAlbum") ? SL_SUB_ALBUM :
                             !strcmp(v, "MusicArtist") ? SL_SUB_ARTIST : !strcmp(v, "Playlist") ? SL_SUB_PLAYLIST : 0);
    else if (!strcmp(k, "AlbumArtist")) { it->artist = sj_pool(l, v); b->aa = true; }
    else if (!strcmp(k, "Album")) it->album = sj_pool(l, v);
    else if (!strcmp(k, "AlbumId")) it->album_id = sj_pool(l, v);
    else if (!strcmp(k, "AlbumPrimaryImageTag")) b->al_prim = v[0] != '\0';
    else if (!strcmp(k, "IndexNumber")) it->track = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "ParentIndexNumber")) it->disc = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "ProductionYear")) it->year = (uint16_t)(num > 0 && num < 65535 ? num : 0);
    else if (!strcmp(k, "RunTimeTicks"))
    {
        /* ten million a second, past 2^31 for a song of four minutes: long long, and no floats */
        long long t = strtoll(v, NULL, 10) / 10000000LL;
        it->dur = (uint32_t)(t > 0 && t < 0x7fffffffLL ? t : 0);
    }
    else if (!strcmp(k, "ChildCount") || !strcmp(k, "AlbumCount") || !strcmp(k, "SongCount"))
    { if (num > 0) it->count = (uint16_t)(num < 65535 ? num : 65535); }
    else if (!strcmp(k, "Container")) { char x[24]; sjf_suffix(x, sizeof x, v); it->suffix = sj_pool(l, x); }
}
/* a key or an id from the server goes into headers, paths and our file: only what such a thing is made of */
static bool sjf_clean(const char *v) { for (; *v; v++) if (!isalnum((unsigned char)*v) && !strchr("-_.", *v)) return false; return true; }
static void sjf_value(void *cb, struct sj_json *j, const char *v, bool quoted)
{
    struct sj_jfb *b = cb;
    int d = j->d;
    const char *k = j->st[d].obj ? j->st[d].key : j->st[d].name;
    if (!quoted && !strcmp(v, "null")) return;
    if (d == 1)
    {
        if (b->mode == SJF_INFO && !strcmp(k, "ProductName")) snprintf(b->product, sizeof b->product, "%s", v);
        else if (b->mode == SJF_INFO && !strcmp(k, "Version")) snprintf(b->version, sizeof b->version, "%s", v);
        else if (b->mode == SJF_INFO && !strcmp(k, "Id")) snprintf(b->id, sizeof b->id, "%s", v);
        else if (b->mode == SJF_AUTH && !strcmp(k, "AccessToken") && sjf_clean(v)) snprintf(b->token, sizeof b->token, "%s", v);
        else if (!strcmp(k, "TotalRecordCount")) b->total = atol(v);
        return;
    }
    if (b->mode == SJF_AUTH && d == 2 && j->st[d].obj && !strcmp(j->st[d].name, "User") && !strcmp(k, "Id") && sjf_clean(v))
        snprintf(b->uid, sizeof b->uid, "%s", v);
    if (!b->item_d || d < b->item_d) return;
    struct sl_sub_item *it = &b->cur;
    const char *in = j->st[d].name;
    if (d == b->item_d) sjf_field(b, k, v);
    else if (d == b->item_d + 1 && j->st[d].obj && !strcmp(in, "UserData") && !strcmp(k, "IsFavorite")) it->starred = !strcmp(v, "true");
    else if (d == b->item_d + 1 && j->st[d].obj && !strcmp(in, "ImageTags") && !strcmp(k, "Primary")) b->prim = v[0] != '\0';
    else if (d == b->item_d + 1 && !j->st[d].obj && !strcmp(in, "Artists") && !b->aa && !it->artist) it->artist = sj_pool(b->l, v);
    else if (d == b->item_d + 2 && j->st[d].obj && !strcmp(k, "Id"))
    {
        /* the artist to open from it: the first album artist, else the first of the song's own */
        if (!strcmp(in, "AlbumArtists") && !b->aa_id) { it->artist_id = sj_pool(b->l, v); b->aa_id = true; }
        else if (!strcmp(in, "ArtistItems") && !it->artist_id) it->artist_id = sj_pool(b->l, v);
    }
}
static bool sjf_sink(void *ctx, const char *data, size_t n)
{
    struct sj_jf_sink *m = ctx;
    if (m->b.rawn + 1 < sizeof m->b.raw)
    {
        size_t k = n < sizeof m->b.raw - 1 - m->b.rawn ? n : sizeof m->b.raw - 1 - m->b.rawn;
        memcpy(m->b.raw + m->b.rawn, data, k);
        m->b.rawn += k;
        m->b.raw[m->b.rawn] = '\0';
    }
    sj_feed(&m->j, NULL, data, n);
    return !m->j.bad;
}
/* who we are, and the key when there is one: Jellyfin's header, or Emby's two */
static void sj_jf_auth(char *out, size_t n, const struct sj_srv *s, bool key)
{
    bool emby = s->pub.family == SL_SUB_EMBY;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    snprintf(out, n, "%s: %s Client=\"GabagoolOS\", Device=\"FiiO M6\", DeviceId=\"%s\", Version=\"" SJ_JF_VER "\"%s%s%s\r\n%s%s%s",
#else
    snprintf(out, n, "%s: %s Client=\"GabagoolOS\", Device=\"HiBy R1\", DeviceId=\"%s\", Version=\"" SJ_JF_VER "\"%s%s%s\r\n%s%s%s",
#endif
             emby ? "X-Emby-Authorization" : "Authorization", emby ? "Emby" : "MediaBrowser", s->dev,
             key && !emby ? ", Token=\"" : "", key && !emby ? s->secret : "", key && !emby ? "\"" : "",
             key && emby ? "X-Emby-Token: " : "", key && emby ? s->secret : "", key && emby ? "\r\n" : "");
}
/* one request, read as it comes into *b; the error. why: the server's words when it refused */
static int sj_jf_call(const struct sj_srv *s, const char *method, const char *path, const char *body, bool key, struct sj_jfb *b,
                      char *why, size_t wn)
{
    char url[1200], hdr[600];
    if (snprintf(url, sizeof url, "%s%s", s->pub.url, path) >= (int)sizeof url) return SL_SUB_E_ADDRESS;
    struct sj_jf_sink *m = calloc(1, sizeof *m);
    if (!m) return SL_SUB_E_NOMEM;
    sj_jf_auth(hdr, sizeof hdr, s, key);
    m->b = *b;
    m->j.cb = &m->b;
    m->j.cb_open = sjf_open;
    m->j.cb_close = sjf_close;
    m->j.cb_value = sjf_value;
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    r.method = method; r.url = url; r.ua = SL_SUB_UA; r.headers = hdr; r.body = body;
    r.timeout_ms = 20000; r.stop = &sj.stop_job; r.sink = sjf_sink; r.ctx = m;
    r.allow_tailscale = true; r.has_creds = true;
    int status = sl_net_http_req(&r);
    memset(hdr, 0, sizeof hdr);
    memset(url, 0, sizeof url);
    if (m->j.in_lit) sj_lit_end(&m->j, NULL);
    int err = status >= 200 && status < 300 ? SL_SUB_OK : status == 401 || status == 403 ? SL_SUB_E_AUTH :
              status == 404 ? SL_SUB_E_NOTFOUND : r.cert_bad ? SL_SUB_E_UNPROVEN : status < 0 ? SL_SUB_E_NET : SL_SUB_E_SERVER;
    if (why && wn)
    {
        /* a line of plain words, not a page or JSON, cut back to a whole letter */
        const char *t = m->b.raw;
        while (*t == ' ' || *t == '\r' || *t == '\n') t++;
        size_t k = err == SL_SUB_E_SERVER && *t != '{' && *t != '<' ? strcspn(t, "\r\n") : 0;
        if (k >= wn) k = wn - 1;
        while (k && ((unsigned char)t[k] & 0xc0) == 0x80) k--;
        snprintf(why, wn, "%.*s", (int)k, t);
    }
    *b = m->b;
    memset(m, 0, sizeof *m);              /* a sign-in's answer holds the key */
    free(m);
    return err;
}
/* Jellyfin 10.9 moved the user's id from the path to the query; the old paths may go */
static bool sj_jf_new(const struct sj_srv *s)
{
    int a = 0, b = 0;
    return s->pub.family == SL_SUB_JELLYFIN && sscanf(s->pub.version, "%d.%d", &a, &b) == 2 && (a > 10 || (a == 10 && b >= 9));
}
/* who it is: /System/Info/Public, at the address or under /emby (Emby behind its own path); false: neither */
static bool sj_jf_probe(struct sj_srv *t, int *err)
{
    for (int pass = 0; pass < 2; pass++)
    {
        struct sj_jfb b;
        memset(&b, 0, sizeof b);
        b.mode = SJF_INFO;
        *err = sj_jf_call(t, "GET", pass ? "/emby/System/Info/Public" : "/System/Info/Public", NULL, false, &b, NULL, 0);
        if (*err == SL_SUB_E_NET || *err == SL_SUB_E_UNPROVEN) return false;
        if (*err || !b.version[0] || !b.id[0]) continue;
        size_t ul = strlen(t->pub.url);
        if (pass && snprintf(t->pub.url + ul, sizeof t->pub.url - ul, "/emby") >= (int)(sizeof t->pub.url - ul)) { *err = SL_SUB_E_ADDRESS; return false; }
        bool jf = strstr(b.product, "Jellyfin") != NULL;
        t->pub.open = false;
        t->pub.family = jf ? SL_SUB_JELLYFIN : SL_SUB_EMBY;
        snprintf(t->pub.kind, sizeof t->pub.kind, "%s", jf ? "Jellyfin" : "Emby");
        snprintf(t->pub.version, sizeof t->pub.version, "%s", b.version);
        return true;
    }
    *err = SL_SUB_E_NOTSUB;
    return false;
}
/* signed in: with the password (typed, or moved from a Subsonic server) the server's key comes
 * back; with none, the saved key is tried. The password is wiped; keep saves the key. A sign-in
 * ends that device's older keys, so an unkept one (Test connection) signs in as its own device and
 * signs out. */
static int sj_jf_signin(struct sj_srv *t, bool typed, bool keep)
{
    int err;
    if (typed && !keep) memset(t->dev, 0, sizeof t->dev);
    if (!t->dev[0]) sj_salt(t->dev);      /* our device id, kept for good: two players on one account stay two */
    if (!sj_jf_probe(t, &err)) return err;
    if (!typed)
    {
        if (!t->uid[0] || !t->secret[0]) return SL_SUB_E_AUTH;
        char p[120], u[100];
        lj_enc(u, sizeof u, t->uid);
        snprintf(p, sizeof p, "/Users/%s", u);
        struct sj_jfb b;
        memset(&b, 0, sizeof b);
        return sj_jf_call(t, "GET", p, NULL, true, &b, NULL, 0) == SL_SUB_OK ? SL_SUB_OK : SL_SUB_E_AUTH;
    }
    char u[200], pw[400], body[700];
    sj_json_str(u, sizeof u, t->pub.user);
    sj_json_str(pw, sizeof pw, t->secret);
    snprintf(body, sizeof body, "{\"Username\":\"%s\",\"Pw\":\"%s\"}", u, pw);
    memset(pw, 0, sizeof pw);
    memset(t->secret, 0, sizeof t->secret);
    struct sj_jfb *b = calloc(1, sizeof *b);
    if (!b) { memset(body, 0, sizeof body); return SL_SUB_E_NOMEM; }
    b->mode = SJF_AUTH;
    err = sj_jf_call(t, "POST", "/Users/AuthenticateByName", body, false, b, NULL, 0);
    memset(body, 0, sizeof body);
    if (!err && (!b->token[0] || !b->uid[0])) err = SL_SUB_E_SERVER;
    if (!err)
    {
        snprintf(t->secret, sizeof t->secret, "%s", b->token);
        snprintf(t->uid, sizeof t->uid, "%s", b->uid);
    }
    memset(b, 0, sizeof *b);
    if (!err && !keep) sj_jf_call(t, "POST", "/Sessions/Logout", "", true, b, NULL, 0);
    free(b);
    return err;
}
/* a list call into l: a page of items, or (head) the first as the list's own */
static int sj_jf_items(const struct sj_srv *s, const char *path, int kind, bool head, struct sl_sub_list *l, long *total)
{
    struct sj_jfb *b = calloc(1, sizeof *b);
    if (!b) return SL_SUB_E_NOMEM;
    b->l = l;
    b->mode = SJF_LIST;
    b->kind = kind;
    b->head = head;
    int err = sj_jf_call(s, "GET", path, NULL, true, b, l->why, sizeof l->why);
    if (!err && head && !b->got_head) err = SL_SUB_E_NOTFOUND;
    if (total) *total = b->total;
    free(b);
    return err;
}
/* Recently played: the songs played last, folded into their albums in that order */
static int sj_jf_recent(const struct sj_srv *s, const char *u, struct sl_sub_list *l)
{
    char p[600];
    snprintf(p, sizeof p, "/Items?UserId=%s&IncludeItemTypes=Audio&Recursive=true&Filters=IsPlayed&SortBy=DatePlayed"
             "&SortOrder=Descending&Limit=200" SJ_JF_F, u);
    struct sl_sub_list *t = calloc(1, sizeof *t);
    if (!t) return SL_SUB_E_NOMEM;
    int err = sj_jf_items(s, p, SL_SUB_SONG, false, t, NULL);
    for (int i = 0; !err && i < t->n && l->n < SL_SUB_PAGE_N; i++)
    {
        const struct sl_sub_item *x = &t->it[i];
        const char *al = sl_sub_s(t, x->album_id);
        bool seen = !al[0];
        for (int k = 0; k < l->n && !seen; k++) seen = !strcmp(sl_sub_s(l, l->it[k].id), al);
        if (seen || !sj_list_room(l)) continue;
        struct sl_sub_item *it = &l->it[l->n++];
        memset(it, 0, sizeof *it);
        it->kind = SL_SUB_ALBUM;
        it->id = sj_pool(l, al);
        it->title = sj_pool(l, sl_sub_s(t, x->album));
        it->artist = sj_pool(l, sl_sub_s(t, x->artist));
        it->artist_id = sj_pool(l, sl_sub_s(t, x->artist_id));
        it->cover = x->cover ? sj_pool(l, sl_sub_s(t, x->cover)) : 0;
        it->year = x->year;
    }
    sl_sub_list_free(t);
    free(t);
    return err;
}
/* the job's list from a Jellyfin or Emby server (Subsonic's: sj_call) */
static int sj_jf_list(const struct sj_srv *s, const struct sj_job *j, struct sl_sub_list *l)
{
    char p[900], a[300], u[100];
    lj_enc(a, sizeof a, j->arg);
    lj_enc(u, sizeof u, s->uid);
    long total = 0;
    int err = SL_SUB_E_SERVER;
    switch (j->what)
    {
        case SL_SUB_Q_ARTISTS:
            snprintf(p, sizeof p, "/Artists/AlbumArtists?UserId=%s&SortBy=SortName&Limit=%d" SJ_JF_F, u, SL_SUB_LIST_MAX);
            return sj_jf_items(s, p, SL_SUB_ARTIST, false, l, NULL);
        case SL_SUB_Q_ARTIST: case SL_SUB_Q_ALBUM: case SL_SUB_Q_PLAYLIST:
            /* the head first (its name, cover, year), then what is in it */
            snprintf(p, sizeof p, "/Items?UserId=%s&Ids=%s" SJ_JF_F, u, a);
            if ((err = sj_jf_items(s, p, 0, true, l, NULL))) return err;
            if (j->what == SL_SUB_Q_ARTIST)
                snprintf(p, sizeof p, "/Items?UserId=%s&AlbumArtistIds=%s&IncludeItemTypes=MusicAlbum&Recursive=true"
                         "&SortBy=ProductionYear,SortName" SJ_JF_F, u, a);
            else if (j->what == SL_SUB_Q_ALBUM)
                snprintf(p, sizeof p, "/Items?UserId=%s&ParentId=%s&IncludeItemTypes=Audio&Recursive=true"
                         "&SortBy=ParentIndexNumber,IndexNumber,SortName&Limit=%d" SJ_JF_F, u, a, SL_SUB_LIST_MAX);
            else snprintf(p, sizeof p, "/Playlists/%s/Items?UserId=%s&Limit=%d" SJ_JF_F, a, u, SL_SUB_LIST_MAX);
            err = sj_jf_items(s, p, j->what == SL_SUB_Q_ARTIST ? SL_SUB_ALBUM : SL_SUB_SONG, false, l, NULL);
            if (!err && j->what != SL_SUB_Q_ARTIST && !l->head.count) l->head.count = (uint16_t)l->n;
            return err;
        case SL_SUB_Q_ALBUMS:
        {
            if (!strcmp(j->arg, "recent")) return j->offset ? SL_SUB_OK : sj_jf_recent(s, u, l);
            const char *by = !strcmp(j->arg, "newest") ? "&SortBy=DateCreated,SortName&SortOrder=Descending" :
                             !strcmp(j->arg, "random") ? "&SortBy=Random" :
                             !strcmp(j->arg, "starred") ? "&Filters=IsFavorite&SortBy=SortName" : "&SortBy=SortName";
            snprintf(p, sizeof p, "/Items?UserId=%s&IncludeItemTypes=MusicAlbum&Recursive=true%s&StartIndex=%d&Limit=%d" SJ_JF_F,
                     u, by, j->offset, SL_SUB_PAGE_N);
            err = sj_jf_items(s, p, SL_SUB_ALBUM, false, l, &total);
            l->more = !err && (long)j->offset + l->n < total && l->n > 0;
            return err;
        }
        case SL_SUB_Q_PLAYLISTS:
            snprintf(p, sizeof p, "/Items?UserId=%s&IncludeItemTypes=Playlist&MediaTypes=Audio&Recursive=true&SortBy=SortName" SJ_JF_F, u);
            return sj_jf_items(s, p, SL_SUB_PLAYLIST, false, l, NULL);
        case SL_SUB_Q_SIMILAR:
            snprintf(p, sizeof p, "/Items/%s/InstantMix?UserId=%s&Limit=50" SJ_JF_F, a, u);
            return sj_jf_items(s, p, SL_SUB_SONG, false, l, NULL);
        case SL_SUB_Q_GENRES:
            snprintf(p, sizeof p, "/MusicGenres?UserId=%s&SortBy=SortName&Limit=300", u);
            return sj_jf_items(s, p, SL_SUB_GENRE, false, l, NULL);
        case SL_SUB_Q_RADIO:
            if (a[0] && strncasecmp(j->arg, "Mood:", 5))
                snprintf(p, sizeof p, "/Items?UserId=%s&IncludeItemTypes=Audio&Recursive=true&SortBy=Random&Limit=50&Genres=%s" SJ_JF_F, u, a);
            else
                snprintf(p, sizeof p, "/Items?UserId=%s&IncludeItemTypes=Audio&Recursive=true&SortBy=Random&Limit=50" SJ_JF_F, u);
            return sj_jf_items(s, p, SL_SUB_SONG, false, l, NULL);
        case SL_SUB_Q_SEARCH: case SL_SUB_Q_STARRED:
        {
            /* artists, albums, songs: as many as Subsonic's search3 gives (starred: all) */
            bool fav = j->what == SL_SUB_Q_STARRED;
            char q[360];
            snprintf(q, sizeof q, fav ? "Filters=IsFavorite" : "SearchTerm=%s", a);
            snprintf(p, sizeof p, "/Artists?UserId=%s&%s&Limit=%d" SJ_JF_F, u, q, fav ? 500 : 10);
            if ((err = sj_jf_items(s, p, SL_SUB_ARTIST, false, l, NULL))) return err;
            snprintf(p, sizeof p, "/Items?UserId=%s&%s&IncludeItemTypes=MusicAlbum&Recursive=true&Limit=%d" SJ_JF_F, u, q, fav ? 500 : 20);
            if ((err = sj_jf_items(s, p, SL_SUB_ALBUM, false, l, NULL))) return err;
            snprintf(p, sizeof p, "/Items?UserId=%s&%s&IncludeItemTypes=Audio&Recursive=true&Limit=%d" SJ_JF_F, u, q, fav ? 500 : 40);
            return sj_jf_items(s, p, SL_SUB_SONG, false, l, NULL);
        }
    }
    return err;
}
/* the formats Rockbox plays as they are; another comes made into an MP3 */
static bool sj_jf_playable(const char *ext)
{
    static const char *const ok[] = { "flac", "mp3", "ogg", "oga", "opus", "m4a", "m4b", "aac", "wav", "aif", "aiff", "ape", "wv",
                                      "mpc", "wma", "dsf", "dff" };
    for (size_t i = 0; ext && i < sizeof ok / sizeof ok[0]; i++) if (!strcasecmp(ext, ok[i])) return true;
    return false;
}
/* a song's address, from the file it is to become (its name was chosen by the quality when it was
 * asked for): the server's own file when that is it, else the "universal" one, which sends it as it
 * is when it fits and makes it smaller (an MP3 or an Opus) when not. suffix: the server's file's */
static bool sj_jf_dl_url(char *out, size_t n, const struct sj_srv *s, const char *id, const char *suffix, const char *rel)
{
    char i[160], k[400];
    lj_enc(i, sizeof i, id);
    lj_enc(k, sizeof k, s->secret);
    const char *key = s->pub.family == SL_SUB_EMBY ? "api_key" : "ApiKey", *ext = strrchr(rel, '.');
    ext = ext ? ext + 1 : "";
    int r;
    if (!strcasecmp(ext, suffix) && sj_jf_playable(suffix))
        r = snprintf(out, n, "%s/Audio/%s/stream?static=true&%s=%s", s->pub.url, i, key, k);
    else
    {
        bool opus = !strcasecmp(ext, "opus");
        r = snprintf(out, n, "%s/Audio/%s/universal?Container=%s&AudioCodec=%s&TranscodingContainer=%s&TranscodingProtocol=http"
                     "&MaxStreamingBitrate=%d&%s=%s", s->pub.url, i, opus ? "opus" : "mp3", opus ? "opus" : "mp3",
                     opus ? "ogg" : "mp3", opus ? 128000 : 320000, key, k);
    }
    memset(k, 0, sizeof k);
    return r > 0 && r < (int)n;
}
/* a song's file's ending, as it will come: what the server makes, or the file's own */
static const char *sj_jf_ext(const char *suffix, int quality)
{
    if (quality == SL_SUB_Q_OPUS) return "opus";
    if (quality == SL_SUB_Q_MP3 || !sj_jf_playable(suffix)) return "mp3";
    return suffix;
}
/* a star on or off; a play counted (Jellyfin takes the time as ISO 8601, Emby as yyyyMMddHHmmss) */
static int sj_jf_star(const struct sj_srv *s, const char *id, bool on)
{
    char p[300], i[160], u[100];
    lj_enc(i, sizeof i, id);
    lj_enc(u, sizeof u, s->uid);
    if (sj_jf_new(s)) snprintf(p, sizeof p, "/UserFavoriteItems/%s?UserId=%s", i, u);
    else snprintf(p, sizeof p, "/Users/%s/FavoriteItems/%s", u, i);
    struct sj_jfb b;
    memset(&b, 0, sizeof b);
    return sj_jf_call(s, on ? "POST" : "DELETE", p, on ? "" : NULL, true, &b, NULL, 0);
}
static int sj_jf_played(const struct sj_srv *s, const char *id, uint32_t when)
{
    char p[340], i[160], u[100], d[32];
    lj_enc(i, sizeof i, id);
    lj_enc(u, sizeof u, s->uid);
    time_t w = (time_t)when;
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    gmtime_r(&w, &tm);
    snprintf(d, sizeof d, s->pub.family == SL_SUB_EMBY ? "%04d%02d%02d%02d%02d%02d" : "%04d-%02d-%02dT%02d%%3A%02d%%3A%02dZ",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (sj_jf_new(s)) snprintf(p, sizeof p, "/UserPlayedItems/%s?UserId=%s&DatePlayed=%s", i, u, d);
    else snprintf(p, sizeof p, "/Users/%s/PlayedItems/%s?DatePlayed=%s", u, i, d);
    struct sj_jfb b;
    memset(&b, 0, sizeof b);
    return sj_jf_call(s, "POST", p, "", true, &b, NULL, 0);
}

/* downloads */
static void sj_q_drop(int k)
{
    sl_stream_let_go(sj.q[k].stream);
    sj_song_free(&sj.q[k].s);
    memmove(&sj.q[k], &sj.q[k + 1], (size_t)(sj.n_q - k - 1) * sizeof *sj.q);
    sj.n_q--;
}
static void sj_queue_save(void)
{
    if (sj.hold) return;
    struct pj_buf o = { 0 };
    for (int i = 0; i < sj.n_q; i++)
    {
        const struct sj_dl *q = &sj.q[i];
        if (!q->pin) continue;
        pj_add(&o, "%08x\t%u\t%d\t%d\t%u", (unsigned)q->s.server, (unsigned)q->est_kb, q->s.track, q->s.disc, (unsigned)q->s.dur);
        for (int k = 0; k < SF_N; k++) { char f[400]; pj_add(&o, "\t%s", pj_f(q->s.f[k], f, sizeof f)); }
        pj_add(&o, "\n");
    }
    char p[512];
    if (!o.b) { if (pj_real(p, sizeof p, SJ_QUEUE)) unlink(p); }
    else if (!o.bad) { pj_mkdirs(SL_SUB_STATE); pj_write(SJ_QUEUE, o.b, o.n); }
    free(o.b);
}
static bool sj_q_room(void)
{
    if (sj.n_q < sj.cap_q) return true;
    int want = sj.cap_q ? sj.cap_q * 2 : 16;
    struct sj_dl *q = realloc(sj.q, (size_t)want * sizeof *q);
    if (!q) return false;
    sj.q = q;
    sj.cap_q = want;
    return true;
}
static void sj_queue_load(void)
{
    if (sj.q_read) return;
    sj.q_read = true;
    char *b = pj_slurp(SJ_QUEUE, 2 * 1024 * 1024, NULL);
    char *s = b, *line;
    while (b && (line = strsep(&s, "\n")))
    {
        if (!line[0] || !sj_q_room()) continue;
        char *f = line;
        struct sj_dl q;
        memset(&q, 0, sizeof q);
        q.pin = true;
        q.s.server = (uint32_t)strtoul(pj_next(&f), NULL, 16);
        q.est_kb = (uint32_t)strtoul(pj_next(&f), NULL, 10);
        q.s.track = (uint16_t)atoi(pj_next(&f));
        q.s.disc = (uint16_t)atoi(pj_next(&f));
        q.s.dur = (uint32_t)strtoul(pj_next(&f), NULL, 10);
        const char *v[SF_N];
        for (int i = 0; i < SF_N; i++) v[i] = pj_next(&f);
        q.s.pinned = 1;
        if (v[SF_ID][0] && v[SF_REL][0] && sj_song_set(&q.s, v)) sj.q[sj.n_q++] = q;
    }
    free(b);
    sj.st.queued = sj.n_q;
}
static bool sj_dest_real(const char *rel, char *out, size_t n, bool part)
{
    char rb[600];
    return sj_rb_path(rb, sizeof rb, rel) && pj_real(out, n, rb) && (!part || strlen(out) + 6 < n) && (!part || strcat(out, ".part"));
}
static void sj_dl_end(bool keep_part)
{
    if (!sj.dl_on) return;
    sl_net_dl_stop(&sj.dl);
    if (!keep_part) unlink(sj.dl.path);
    sj.dl_on = false;
    sj.st.dl_server = 0;
    sj.st.dl_id[0] = sj.st.dl_title[0] = '\0';
    sj.st.dl_got = sj.st.dl_total = 0;
    sj.st.seq++;
}
/* a request's address: the method, our sign-in, the rest; false when it would not fit */
static bool sj_url(char *out, size_t n, const struct sj_srv *s, const char *method, const char *params, bool anon)
{
    char auth[400], salt[17], tok[33], u[200];
    lj_enc(u, sizeof u, s->pub.user);
    if (anon) auth[0] = '\0';
    else if (s->pub.api_key)
    {
        char k[400];
        lj_enc(k, sizeof k, s->secret);
        snprintf(auth, sizeof auth, "apiKey=%s&", k);
        memset(k, 0, sizeof k);
    }
    else if (s->pub.plain)
    {
        char hex[2 * sizeof s->secret + 1];
        sj_hex(hex, (const unsigned char *)s->secret, strlen(s->secret));
        snprintf(auth, sizeof auth, "u=%s&p=enc:%s&", u, hex);
        memset(hex, 0, sizeof hex);
    }
    else
    {
        sj_salt(salt);
        sl_sub_token(s->secret, salt, tok);
        snprintf(auth, sizeof auth, "u=%s&t=%s&s=%s&", u, tok, salt);
    }
    int k = snprintf(out, n, "%s/rest/%s?%sv=" SL_SUB_API "&c=GabagoolOS&f=json%s%s", s->pub.url, method, auth,
                     params && params[0] ? "&" : "", params ? params : "");
    memset(auth, 0, sizeof auth);
    return k > 0 && k < (int)n;
}
/* a cover's address, px wide at most: Jellyfin's and Emby's need no key */
static bool sj_art_url(char *out, size_t n, const struct sj_srv *s, const char *cover, int px)
{
    char params[200], id[160];
    lj_enc(id, sizeof id, cover);
    if (s->pub.family)
    {
        int k = snprintf(out, n, "%s/Items/%s/Images/Primary?maxWidth=%d&maxHeight=%d&format=Jpg", s->pub.url, id, px, px);
        return k > 0 && k < (int)n;
    }
    snprintf(params, sizeof params, "id=%s&size=%d", id, px);
    return sj_url(out, n, s, "getCoverArt", params, false);
}
static void sj_dl_start_next(void)
{
    if (sj.dl_on || !sj.n_q || sj.hold || !sj.online || (sj.dl_retry_at && (int32_t)(sj_ms() - sj.dl_retry_at) < 0)) return;
    struct sj_dl *q = &sj.q[0];
    struct sj_srv *s = sj_srv_find(q->s.server);
    if (!s) { sj_q_drop(0); sj_queue_save(); sj.st.queued = sj.n_q; sj.st.seq++; return; }
    if (sj_cache_find(q->s.server, q->s.f[SF_ID])) { sj_q_drop(0); sj_queue_save(); sj.st.queued = sj.n_q; sj.st.cache_seq++; sj.st.seq++; return; }
    if (!sj_make_room(q->est_kb))
    {
        /* everything there is kept offline, or this play's own: it does not come */
        sj.st.dl_err = SL_SUB_E_FULL;
        sj.st.dl_seq++;
        sj_q_drop(0);
        sj_queue_save();
        sj.st.queued = sj.n_q;
        sj.st.seq++;
        return;
    }
    char params[200], id[160], url[1024], part[700], rb[600];
    lj_enc(id, sizeof id, q->s.f[SF_ID]);
    sj_prefs_load();
    if (sj.prefs.quality == SL_SUB_Q_MP3) snprintf(params, sizeof params, "id=%s&format=mp3&maxBitRate=320", id);
    else if (sj.prefs.quality == SL_SUB_Q_OPUS) snprintf(params, sizeof params, "id=%s&format=opus&maxBitRate=128", id);
    else snprintf(params, sizeof params, "id=%s&format=raw", id);
    bool addr = s->pub.family ? sj_jf_dl_url(url, sizeof url, s, q->s.f[SF_ID], q->s.f[SF_SUFFIX], q->s.f[SF_REL]) :
                                sj_url(url, sizeof url, s, "stream", params, false);
    if (!addr || !sj_dest_real(q->s.f[SF_REL], part, sizeof part, true))
    { sj_q_drop(0); return; }
    snprintf(rb, sizeof rb, "%s/%s", sl_sub_folder, q->s.f[SF_REL]);
    char *sl = strrchr(rb, '/');
    if (sl) { *sl = '\0'; pj_mkdirs(rb); }
    /* it may play while it comes. A length that is not told: the server's own file is as long as
     * its list said, one it makes smaller for us can be a good deal shorter than reckoned */
    char song[600], rpart[620];
    snprintf(song, sizeof song, "%s/%s", sl_sub_folder, q->s.f[SF_REL]);
    snprintf(rpart, sizeof rpart, "%s.part", song);
    const char *ext = strrchr(song, '.');
    long long est = (long long)q->est_kb * 1024;
    bool own = s->pub.family ? ext && !strcasecmp(ext + 1, q->s.f[SF_SUFFIX]) : sj.prefs.quality == SL_SUB_Q_ORIGINAL;
    struct sl_stream_words w = { q->s.f[SF_TITLE], q->s.f[SF_ARTIST], q->s.f[SF_ALBUM] };
    q->stream = sl_stream_begin(song, part, rpart, -1, est, q->s.dur * 1000, &w);
    struct sl_net_song how = { .id = q->stream, .least = own ? est / 10 * 9 : est / 4, .allow_tailscale = true, .has_creds = true };
    bool started = q->stream ? sl_net_dl_start_song(&sj.dl, url, SL_SUB_UA, part, &how) : sl_net_dl_start_checked(&sj.dl, url, SL_SUB_UA, part);
    memset(url, 0, sizeof url);
    if (!started) { sj.dl_fails++; sj.dl_retry_at = sj_ms() + 30000; return; }
    sj.dl_on = true;
    sj.dl_cover = false;
    sj.dl_from = sj_ms();
    sj.dl_no++;
    sj.st.dl_server = q->s.server;
    snprintf(sj.st.dl_id, sizeof sj.st.dl_id, "%s", q->s.f[SF_ID]);
    snprintf(sj.st.dl_title, sizeof sj.st.dl_title, "%s", q->s.f[SF_TITLE]);
    sj.st.dl_total = (long long)q->est_kb * 1024;
    sj.st.dl_got = 0;
    sj.st.queued = sj.n_q - 1;
    sj.st.seq++;
}
/* a picture into memory: one larger than there is room for ends the request, and that isn't an error to it */
struct sj_pic { struct pj_mem m; bool over; };
static bool sj_pic_sink(void *ctx, const char *data, size_t n)
{
    struct sj_pic *p = ctx;
    p->over = p->over || !pj_mem_sink(&p->m, data, n);
    return !p->over;
}
/* the album's cover beside its songs, for Now Playing and Files: once, small, never in the way */
static void sj_folder_cover(const struct sj_srv *s, const char *rel, const char *cover)
{
    if (!cover[0]) return;
    char rb[600], real[700], url[1024];
    snprintf(rb, sizeof rb, "%s/%s", sl_sub_folder, rel);
    char *sl = strrchr(rb, '/');
    if (!sl) return;
    snprintf(sl, sizeof rb - (size_t)(sl - rb), "/cover.jpg");
    struct stat st;
    if (!pj_real(real, sizeof real, rb) || !stat(real, &st)) return;
    /* into memory, then onto the card while it is ours: USB mode can start at any time during the download */
    if (!sj_art_url(url, sizeof url, s, cover, 500)) return;
    sj.stop_job = sj.hold;
    pthread_mutex_unlock(&sj_lock);
    struct sj_pic p = { { malloc(SJ_ART_CAP), 0, SJ_ART_CAP }, false };
    int status = p.m.b ? sl_net_http_stream_checked(url, SL_SUB_UA, 15000, sj_pic_sink, &p, &sj.stop_job) : -1;
    pthread_mutex_lock(&sj_lock);
    memset(url, 0, sizeof url);
    /* a picture, all of it, and not an error answer (a server says "not found" with a 200 and some JSON) */
    bool pic = status == 200 && !p.over && p.m.n > 100 && ((p.m.b[0] == 0xff && p.m.b[1] == 0xd8) || !memcmp(p.m.b, "\x89PNG", 4));
    if (pic && !sj.hold) pj_write(rb, (char *)p.m.b, p.m.n);
    free(p.m.b);
}
/* the file a download made is Subsonic's error answer, not audio */
static bool sj_is_answer(const char *path)
{
    struct stat st;
    if (stat(path, &st) || st.st_size <= 0 || st.st_size > 16384) return false;
    char b[256];
    int fd = open(path, O_RDONLY);
    ssize_t n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    if (n <= 0) return false;
    b[n] = '\0';
    const char *p = b;
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    return (*p == '{' || *p == '<') && (strstr(b, "subsonic-response") || strstr(b, "\"error\""));
}
/* the album's cover beside its songs, from the server the song is from. The lock is let go meanwhile */
static void sj_song_cover(const struct sj_song *e)
{
    struct sj_srv *sv = sj_srv_find(e->server);
    if (!sv) return;
    struct sj_srv s = *sv;                /* copies: the lists may move */
    char rel[400], cover[48];
    snprintf(rel, sizeof rel, "%s", e->f[SF_REL]);
    snprintf(cover, sizeof cover, "%s", e->f[SF_COVER]);
    sj_folder_cover(&s, rel, cover);
    memset(&s, 0, sizeof s);
}
static void sj_dl_step(void)
{
    if (!sj.dl_on) return;
    if (!sj.dl_cover)
    {
        /* while its first bytes come: Now Playing looks for it when the song starts */
        unsigned no = sj.dl_no;
        sj_song_cover(&sj.q[0].s);
        if (!sj.dl_on || sj.dl_no != no) return;
        sj.dl_cover = true;
        sj.st.seq++;
    }
    struct stat st;
    if (!stat(sj.dl.path, &st) && (long long)st.st_size != sj.st.dl_got)
    {
        sj.st.dl_got = (long long)st.st_size;
        long long all = sl_stream_known(sj.q[0].stream);
        if (all > 0) sj.st.dl_total = all;
        if (sj.st.dl_total < sj.st.dl_got) sj.st.dl_total = 0;
        sj.st.seq++;
    }
    int r = sl_net_dl_poll(&sj.dl);
    if (r == 0) return;
    struct sj_dl q = sj.q[0];
    bool whole = r == 200 || r == 206;
    char part[700], fin[700];
    sj_dest_real(q.s.f[SF_REL], part, sizeof part, true);
    sj_dest_real(q.s.f[SF_REL], fin, sizeof fin, false);
    /* Subsonic says "not found" or "can't transcode" with a 200 and a small
     * JSON or XML answer: that is no song, and must not be kept as one */
    if (whole && sj_is_answer(part)) r = 404;
    whole = r == 200 || r == 206;
    sj.dl_on = false;
    sj.st.dl_server = 0;
    sj.st.dl_id[0] = sj.st.dl_title[0] = '\0';
    sj.st.dl_got = sj.st.dl_total = 0;
    if (whole && !sj.hold) sl_stream_end(q.stream, true);   /* before its file takes its own name */
    if (whole && !sj.hold && !stat(part, &st) && st.st_size > 0 && !rename(part, fin))
    {
        memmove(&sj.q[0], &sj.q[1], (size_t)(sj.n_q - 1) * sizeof *sj.q);
        sj.n_q--;
        struct sj_song e = q.s;           /* its block moves to the cache */
        e.size_kb = (uint32_t)((st.st_size + 1023) / 1024);
        e.used = ++sj.clock;
        e.sess = q.session;
        e.pinned = q.pin || sj_pinned_song(e.server, e.f[SF_ID]);
        bool room = sj.n_cache < sj.cap_cache;
        if (!room && sj.n_cache < SJ_CACHE_MAX)
        {
            int want = sj.cap_cache ? sj.cap_cache * 2 : 32;
            struct sj_song *c = realloc(sj.cache, (size_t)want * sizeof *c);
            if (c) { sj.cache = c; sj.cap_cache = want; room = true; }
        }
        if (room)
        {
            sj.cache[sj.n_cache++] = e;
            sj.used_kb += e.size_kb;
            sj_cache_save();
            sj_song_cover(&e);
        }
        else { unlink(fin); sj_song_free(&e); }
        sj.dl_fails = 0;
        sj.st.dl_err = room ? SL_SUB_OK : SL_SUB_E_NOMEM;
        sj.st.cache_seq++;
    }
    else if (sj.dl.full)
    {
        /* what is here plays to its end; it takes no more of the card */
        sl_stream_end(q.stream, false);
        unlink(part);
        sj_q_drop(0);
        sj.st.dl_err = SL_SUB_E_CARD;
    }
    else if (r == 404 || r == 410 || r == 403 || r == 401)
    {
        sl_stream_end(q.stream, false);
        unlink(part);
        sj_q_drop(0);
        sj.st.dl_err = r == 401 || r == 403 ? SL_SUB_E_AUTH : SL_SUB_E_NOTFOUND;
    }
    else if (!sj.hold)
    {
        /* cut off: its part stays, it carries on soon. Not the part of a song that is another one now */
        if (sj.dl.changed) { sl_stream_end(q.stream, false); unlink(part); }
        sj.dl_fails++;
        sj.dl_retry_at = sj_ms() + (sj.dl_fails < 3 ? 3000u : 30000u);
        sj.st.dl_err = SL_SUB_E_NET;
        if (sj.dl_fails >= 6)
        {
            struct sj_dl t = sj.q[0];
            memmove(&sj.q[0], &sj.q[1], (size_t)(sj.n_q - 1) * sizeof *sj.q);
            sj.q[sj.n_q - 1] = t;
            sj.dl_fails = 0;
        }
    }
    sj_queue_save();
    sj.st.queued = sj.n_q;
    sj.st.dl_seq++;
    sj.st.seq++;
}

/* a request */
struct sj_mem_sink { struct sj_json j; struct sj_build b; };
static bool sj_json_sink(void *ctx, const char *data, size_t n)
{
    struct sj_mem_sink *m = ctx;
    sj_feed(&m->j, &m->b, data, n);
    return !m->j.bad;
}
/* one call, read as it comes; the error, SL_SUB_OK when it said ok */
static int sj_call(const struct sj_srv *s, const char *method, const char *params, bool anon, struct sl_sub_list *l, struct sj_build *out)
{
    char url[1400];
    if (!sj_url(url, sizeof url, s, method, params, anon)) return SL_SUB_E_ADDRESS;
    struct sj_mem_sink *m = calloc(1, sizeof *m);
    if (!m) return SL_SUB_E_NOMEM;
    m->b.l = l;
    int status = sl_net_http_stream_checked(url, SL_SUB_UA, 20000, sj_json_sink, m, &sj.stop_job);
    memset(url, 0, sizeof url);
    if (m->j.in_lit) sj_lit_end(&m->j, &m->b);
    int err;
    if (status == 401 || status == 403) err = SL_SUB_E_AUTH;
    else if (status == 404) err = SL_SUB_E_NOTSUB;
    else if (status == SL_NET_UNPROVEN) err = SL_SUB_E_UNPROVEN;
    else if (status < 0) err = SL_SUB_E_NET;
    else if (status != 200) err = m->b.resp ? SL_SUB_E_SERVER : SL_SUB_E_NOTSUB;
    else if (!m->b.resp) err = SL_SUB_E_NOTSUB;
    else if (!m->b.failed) err = SL_SUB_OK;
    else if (m->b.code == 40 || m->b.code == 44) err = SL_SUB_E_AUTH;
    else if (m->b.code == 41 || m->b.code == 42) err = SL_SUB_E_TOKEN;
    else if (m->b.code == 70) err = SL_SUB_E_NOTFOUND;
    else err = SL_SUB_E_SERVER;
    if (out) *out = m->b;
    if (l && err == SL_SUB_E_SERVER) snprintf(l->why, sizeof l->why, "%s", m->b.msg);
    free(m);
    return err;
}

/* the jobs */
static void sj_signin(struct sj_job *j)
{
    struct sj_srv t;
    memset(&t, 0, sizeof t);
    int err = SL_SUB_OK;
    pthread_mutex_lock(&sj_lock);
    struct sj_srv *old = j->id ? sj_srv_find(j->id) : NULL;
    bool typed = j->secret[0] != '\0', keep = j->save && !sj.hold;
    if (!j->secret[0] && old) snprintf(j->secret, sizeof j->secret, "%s", old->secret);
    if (old) { t.pub = old->pub; memcpy(t.uid, old->uid, sizeof t.uid); memcpy(t.dev, old->dev, sizeof t.dev); }
    /* its id, kept: the lock is let go for the pings, and a server removed meanwhile moves the list under old */
    uint32_t old_id = old ? old->pub.id : 0;
    bool had_old = old != NULL;
    old = NULL;
    pthread_mutex_unlock(&sj_lock);
    if (!sl_sub_url_fix(j->url, t.pub.url, sizeof t.pub.url)) err = SL_SUB_E_ADDRESS;
    snprintf(t.pub.user, sizeof t.pub.user, "%s", j->user);
    snprintf(t.secret, sizeof t.secret, "%s", j->secret);
    memset(j->secret, 0, sizeof j->secret);
    t.pub.api_key = t.pub.plain = false;
    struct sj_build b;
    memset(&b, 0, sizeof b);
    /* a Jellyfin or Emby server saved: its own way. Else Subsonic's ping, as ever, and theirs only
     * when something answers that is not Subsonic (a password typed, or a Subsonic one's) */
    bool jf = t.pub.family != SL_SUB_SUBSONIC;
    if (!err && jf) err = sj_jf_signin(&t, typed, keep);
    else if (!err) err = sj_call(&t, "ping", NULL, false, NULL, &b);
    /* an OpenSubsonic server may take an API key where the password goes: tried when it refuses tokens
     * for this user, or after a wrong password (a key is long). What was typed travels as it is, and it
     * may be the password: over HTTPS alone */
    if (!jf && !strncasecmp(t.pub.url, "https://", 8) && sl_net_tls_checked() &&
        (err == SL_SUB_E_TOKEN || (err == SL_SUB_E_AUTH && strlen(t.secret) >= 16)))
    {
        struct sj_build x;
        memset(&x, 0, sizeof x);
        if (sj_call(&t, "getOpenSubsonicExtensions", NULL, true, NULL, &x) == SL_SUB_OK && x.ext_api)
        {
            t.pub.api_key = true;
            int e2 = sj_call(&t, "ping", NULL, false, NULL, &b);
            if (e2 == SL_SUB_OK) err = SL_SUB_OK;
            else t.pub.api_key = false;
        }
    }
    if (!jf && err == SL_SUB_E_TOKEN && !strncasecmp(t.pub.url, "https://", 8) && sl_net_tls_checked())
    {
        /* no tokens (an LDAP account): the old way, the password itself, only ever over HTTPS that
         * checks who the server is: otherwise anyone in the way could answer "no tokens" to get it */
        t.pub.plain = true;
        if (sj_call(&t, "ping", NULL, false, NULL, &b) == SL_SUB_OK) err = SL_SUB_OK;
        else t.pub.plain = false;
    }
    if (!err && !jf)
    {
        snprintf(t.pub.kind, sizeof t.pub.kind, "%s", b.kind);
        snprintf(t.pub.version, sizeof t.pub.version, "%s", b.version);
        t.pub.open = b.open;
    }
    else if (!jf && err == SL_SUB_E_NOTSUB) err = sj_jf_signin(&t, true, keep);
    pthread_mutex_lock(&sj_lock);
    sj.st.test_err = err;
    sj.st.test_family = t.pub.family;
    sj.st.test_api_key = t.pub.api_key;
    sj.st.test_plain = t.pub.plain;
    sj.st.test_open = t.pub.open;
    snprintf(sj.st.test_kind, sizeof sj.st.test_kind, "%s", t.pub.kind);
    snprintf(sj.st.test_version, sizeof sj.st.test_version, "%s", t.pub.version);
    snprintf(sj.st.test_why, sizeof sj.st.test_why, "%s", err == SL_SUB_E_SERVER ? b.msg : "");
    sj.st.test_saved = 0;
    if (!err && j->save && !sj.hold)
    {
        char key[300];
        snprintf(key, sizeof key, "%s\n%s", t.pub.url, t.pub.user);
        t.pub.id = pj_fnv(key);
        /* its name: what it is, or where */
        if (!t.pub.name[0] || (had_old && old_id != t.pub.id))
        {
            const char *host = strstr(t.pub.url, "://");
            host = host ? host + 3 : t.pub.url;
            if (t.pub.kind[0] && strcasecmp(t.pub.kind, "subsonic"))
            {
                snprintf(t.pub.name, sizeof t.pub.name, "%s", t.pub.kind);
                t.pub.name[0] = (char)toupper((unsigned char)t.pub.name[0]);
            }
            else snprintf(t.pub.name, sizeof t.pub.name, "%.*s", (int)strcspn(host, "/:"), host);
        }
        int at = -1;
        for (int i = 0; i < sj.n_srv; i++) if (sj.srv[i].pub.id == t.pub.id || (had_old && sj.srv[i].pub.id == old_id)) at = i;
        if (at < 0 && sj.n_srv < SL_SUB_SERVERS) at = sj.n_srv++;
        if (at >= 0)
        {
            sj.srv[at] = t;
            sj.active = t.pub.id;
            if (sj_srv_save()) sj.st.test_saved = t.pub.id;
        }
        else sj.st.test_err = SL_SUB_E_FULL;
    }
    memset(&t, 0, sizeof t);
    sj.st.test_seq++;
    sj.st.seq++;
    pthread_mutex_unlock(&sj_lock);
}
/* songs and albums say whether they are on the card, and kept */
static void sj_mark(struct sl_sub_list *l)
{
    for (int i = -1; i < l->n; i++)
    {
        struct sl_sub_item *it = i < 0 ? &l->head : &l->it[i];
        const char *id = sl_sub_s(l, it->id);
        if (!id[0]) continue;
        if (it->kind == SL_SUB_SONG)
        {
            struct sj_song *e = sj_cache_find(l->server, id);
            it->cached = e != NULL;
            it->pinned = e && e->pinned;
        }
        else if (it->kind == SL_SUB_ALBUM)
        {
            it->cached = 0;
            for (int k = 0; k < sj.n_cache && !it->cached; k++)
                it->cached = sj.cache[k].server == l->server && !strcmp(sj.cache[k].f[SF_ALBUM_ID], id);
            it->pinned = sj_pin_find(l->server, SL_SUB_ALBUM, id) != NULL;
        }
        else if (it->kind == SL_SUB_PLAYLIST) it->pinned = sj_pin_find(l->server, SL_SUB_PLAYLIST, id) != NULL;
    }
}
static int sj_song_cmp(const void *a, const void *b)
{
    const struct sl_sub_item *x = a, *y = b;
    if (x->disc != y->disc) return x->disc - y->disc;
    return x->track - y->track;
}
static void sj_item_from(struct sl_sub_list *l, struct sl_sub_item *it, const struct sj_song *e)
{
    memset(it, 0, sizeof *it);
    it->kind = SL_SUB_SONG;
    it->cached = 1;
    it->pinned = e->pinned;
    it->starred = e->starred;
    it->track = e->track;
    it->disc = e->disc;
    it->dur = e->dur;
    it->size = e->size_kb > 0x1fffff ? 0x7fffffff : e->size_kb * 1024;
    it->id = sj_pool(l, e->f[SF_ID]);
    it->album_id = sj_pool(l, e->f[SF_ALBUM_ID]);
    it->cover = sj_pool(l, e->f[SF_COVER]);
    it->title = sj_pool(l, e->f[SF_TITLE]);
    it->artist = sj_pool(l, e->f[SF_ARTIST]);
    it->album = sj_pool(l, e->f[SF_ALBUM]);
    it->suffix = sj_pool(l, e->f[SF_SUFFIX]);
}
static bool sj_list_room(struct sl_sub_list *l)
{
    if (l->n < l->cap) return true;
    if (l->cap >= SL_SUB_LIST_MAX) return false;
    int want = l->cap ? l->cap * 2 : 32;
    struct sl_sub_item *it = realloc(l->it, (size_t)want * sizeof *it);
    if (!it) return false;
    l->it = it;
    l->cap = want;
    return true;
}
/* what is on the card, as the server would have said it: locked */
static int sj_from_cache(int what, const char *arg, struct sl_sub_list *l)
{
    sj_cache_load();
    sj_pins_load();
    l->offline = true;
    if (what == SL_SUB_Q_OFFLINE)
    {
        /* the albums, the latest played first */
        uint32_t *last = NULL;
        for (int i = 0; i < sj.n_cache; i++)
        {
            const struct sj_song *e = &sj.cache[i];
            if (e->server != l->server) continue;
            int at = -1;
            for (int k = 0; k < l->n && at < 0; k++) if (!strcmp(sl_sub_s(l, l->it[k].id), e->f[SF_ALBUM_ID])) at = k;
            if (at < 0)
            {
                if (!sj_list_room(l)) break;
                uint32_t *nl = realloc(last, (size_t)l->cap * sizeof *nl);
                if (!nl) break;
                last = nl;
                struct sl_sub_item *it = &l->it[l->n];
                memset(it, 0, sizeof *it);
                it->kind = SL_SUB_ALBUM;
                it->cached = 1;
                it->id = sj_pool(l, e->f[SF_ALBUM_ID]);
                it->title = sj_pool(l, e->f[SF_ALBUM]);
                it->artist = sj_pool(l, e->f[SF_ARTIST]);
                it->cover = sj_pool(l, e->f[SF_COVER]);
                it->pinned = sj_pin_find(l->server, SL_SUB_ALBUM, e->f[SF_ALBUM_ID]) != NULL;
                last[l->n] = 0;
                at = l->n++;
            }
            l->it[at].count++;
            l->it[at].dur += e->dur;
            l->it[at].size += e->size_kb > 0x1fffff ? 0x7fffffff : e->size_kb * 1024;
            if (e->used > last[at]) last[at] = e->used;
        }
        /* the latest first: a few hundred albums at most, sorted in place */
        for (int a = 1; a < l->n; a++)
            for (int b = a; b > 0 && last[b] > last[b - 1]; b--)
            {
                struct sl_sub_item t = l->it[b]; l->it[b] = l->it[b - 1]; l->it[b - 1] = t;
                uint32_t u = last[b]; last[b] = last[b - 1]; last[b - 1] = u;
            }
        free(last);
        return SL_SUB_OK;
    }
    if (what == SL_SUB_Q_ALBUM)
    {
        for (int i = 0; i < sj.n_cache; i++)
        {
            const struct sj_song *e = &sj.cache[i];
            if (e->server != l->server || strcmp(e->f[SF_ALBUM_ID], arg) || !sj_list_room(l)) continue;
            sj_item_from(l, &l->it[l->n++], e);
        }
        if (!l->n) return SL_SUB_E_OFFLINE;
        qsort(l->it, (size_t)l->n, sizeof *l->it, sj_song_cmp);
        struct sl_sub_item *h = &l->head;
        h->kind = SL_SUB_ALBUM;
        h->id = sj_pool(l, arg);
        h->title = l->it[0].album;
        h->artist = l->it[0].artist;
        h->cover = l->it[0].cover;
        h->count = (uint16_t)l->n;
        for (int i = 0; i < l->n; i++) h->dur += l->it[i].dur;
        h->cached = 1;
        h->pinned = sj_pin_find(l->server, SL_SUB_ALBUM, arg) != NULL;
        return SL_SUB_OK;
    }
    if (what == SL_SUB_Q_PLAYLIST)
    {
        const struct sj_pin *p = sj_pin_find(l->server, SL_SUB_PLAYLIST, arg);
        if (!p) return SL_SUB_E_OFFLINE;
        const char *id = p->ids;
        for (int k = 0; k < p->n; k++, id += strlen(id) + 1)
        {
            const struct sj_song *e = sj_cache_find(l->server, id);
            if (e && sj_list_room(l)) sj_item_from(l, &l->it[l->n++], e);
        }
        struct sl_sub_item *h = &l->head;
        h->kind = SL_SUB_PLAYLIST;
        h->id = sj_pool(l, arg);
        h->title = sj_pool(l, p->name);
        h->count = (uint16_t)l->n;
        h->pinned = 1;
        if (l->n) h->cover = l->it[0].cover;
        return SL_SUB_OK;
    }
    return SL_SUB_E_OFFLINE;
}
static void sj_answer(const struct sl_sub_list *l)
{
    int at = -1;
    for (int i = 0; i < SJ_ANSWERS && at < 0; i++) if (!sj.ans_ok[i]) at = i;
    if (at < 0)
    {
        /* the oldest goes */
        at = 0;
        for (int i = 1; i < SJ_ANSWERS; i++) if (sj.ans[i].req < sj.ans[at].req) at = i;
        sl_sub_list_free(&sj.ans[at]);
    }
    sj.ans[at] = *l;
    sj.ans_ok[at] = true;
    sj.st.list_seq++;
    sj.st.seq++;
}
static bool sj_forgotten(unsigned req)
{
    for (int i = 0; i < 8; i++) if (sj.forgot[i] == req) return true;
    return false;
}
static bool sj_sync_radio_catalog(const struct sj_srv *srv, volatile bool *stop_flag);
static void sj_list(struct sj_job *j)
{
    struct sl_sub_list l;
    memset(&l, 0, sizeof l);
    l.req = j->req;
    l.what = j->what;
    l.offset = j->offset;
    pthread_mutex_lock(&sj_lock);
    struct sj_srv *sv = sj_srv_find(0), s;
    if (sv) s = *sv;
    bool online = sj.online;
    l.server = sv ? s.pub.id : 0;
    pthread_mutex_unlock(&sj_lock);
    if (!sv) { l.err = SL_SUB_E_NOSERVER; goto done; }
    if (j->what == SL_SUB_Q_OFFLINE || !online)
    {
        pthread_mutex_lock(&sj_lock);
        l.err = sj_from_cache(j->what, j->arg, &l);
        pthread_mutex_unlock(&sj_lock);
        goto done;
    }
    char p[400], a[300];
    lj_enc(a, sizeof a, j->arg);
    const char *method = NULL;
    p[0] = '\0';
    switch (s.pub.family ? 0 : j->what)
    {
        case SL_SUB_Q_ARTISTS: method = "getArtists"; break;
        case SL_SUB_Q_ARTIST: method = "getArtist"; snprintf(p, sizeof p, "id=%s", a); break;
        case SL_SUB_Q_ALBUMS: method = "getAlbumList2"; snprintf(p, sizeof p, "type=%s&size=%d&offset=%d", a, SL_SUB_PAGE_N, j->offset); break;
        case SL_SUB_Q_ALBUM: method = "getAlbum"; snprintf(p, sizeof p, "id=%s", a); break;
        case SL_SUB_Q_PLAYLISTS: method = "getPlaylists"; break;
        case SL_SUB_Q_PLAYLIST: method = "getPlaylist"; snprintf(p, sizeof p, "id=%s", a); break;
        case SL_SUB_Q_SEARCH: method = "search3"; snprintf(p, sizeof p, "query=%s&artistCount=10&albumCount=20&songCount=40", a); break;
        case SL_SUB_Q_STARRED: method = "getStarred2"; break;
        case SL_SUB_Q_SIMILAR: method = "getSimilarSongs2"; snprintf(p, sizeof p, "id=%s&count=50", a); break;
        case SL_SUB_Q_GENRES: method = "getGenres"; break;
        case SL_SUB_Q_RADIO:
            method = "getRandomSongs";
            if (a[0]) snprintf(p, sizeof p, "size=50&genre=%s", a);
            else snprintf(p, sizeof p, "size=50");
            break;
    }
    bool paged = s.pub.family != SL_SUB_SUBSONIC;      /* Jellyfin's and Emby's say how many there are */
    if (!paged && j->what == SL_SUB_Q_GENRES)
        (void)sj_sync_radio_catalog(&s, &sj.stop_job);
    if (paged) l.err = sj_jf_list(&s, j, &l);
    else l.err = method ? sj_call(&s, method, p, false, &l, NULL) : SL_SUB_E_SERVER;
    memset(&s, 0, sizeof s);
    if ((l.err == SL_SUB_E_NET || l.err == SL_SUB_E_UNPROVEN) && (j->what == SL_SUB_Q_ALBUM || j->what == SL_SUB_Q_PLAYLIST))
    {
        /* the server is gone: what of it is on the card */
        int gone = l.err;
        sl_sub_list_free(&l);
        l.req = j->req; l.what = j->what;
        pthread_mutex_lock(&sj_lock);
        l.server = sj.active;
        int e = sj_from_cache(j->what, j->arg, &l);
        pthread_mutex_unlock(&sj_lock);
        l.err = e ? gone : SL_SUB_OK;
    }
    if (!l.err && j->what == SL_SUB_Q_ALBUMS && !paged) l.more = l.n >= SL_SUB_PAGE_N;
done:
    pthread_mutex_lock(&sj_lock);
    if (!l.err) sj_mark(&l);
    if (sj_forgotten(l.req)) sl_sub_list_free(&l);
    else sj_answer(&l);
    pthread_mutex_unlock(&sj_lock);
}
void sl_sub_art_name(char *out, size_t n, uint32_t server, const char *cover, int px)
{
    char k[120];
    snprintf(k, sizeof k, "%08x/%s", (unsigned)server, cover ? cover : "");
    snprintf(out, n, SL_SUB_STATE "/art/%08x-%d.bin", (unsigned)pj_fnv(k), px);
}
static void sj_art(const char *cover)
{
    pthread_mutex_lock(&sj_lock);
    struct sj_srv *sv = sj_srv_find(0), s;
    uint32_t sid = sv ? sv->pub.id : 0;
    if (sv) s = *sv;
    pthread_mutex_unlock(&sj_lock);
    if (!sv || !cover[0]) return;
    char url[1400];
    bool ok = sj_art_url(url, sizeof url, &s, cover, 300);
    memset(&s, 0, sizeof s);
    if (!ok) return;
    struct pj_mem m = { malloc(SJ_ART_CAP), 0, SJ_ART_CAP };
    if (!m.b) return;
    int status = sl_net_http_stream_checked(url, SL_SUB_UA, 20000, pj_mem_sink, &m, &sj.stop_job);
    memset(url, 0, sizeof url);
    int w = 0, h = 0;
    unsigned char *rgb = status == 200 && m.n ? sl_art_rgb_load(m.b, (int)m.n, &w, &h) : NULL;
    free(m.b);
    if (!rgb) return;
    char big[96], row[96];
    sl_sub_art_name(big, sizeof big, sid, cover, SL_SUB_ART_BIG);
    sl_sub_art_name(row, sizeof row, sid, cover, SL_SUB_ART_ROW);
    bool hold_now;
    pthread_mutex_lock(&sj_lock);
    hold_now = sj.hold;
    pthread_mutex_unlock(&sj_lock);
    bool art_ok = !hold_now &&
                  pj_art_square(big, SL_SUB_STATE "/art", rgb, w, h, SL_SUB_ART_BIG, NULL) &&
                  pj_art_square(row, SL_SUB_STATE "/art", rgb, w, h, SL_SUB_ART_ROW, NULL);
    if (art_ok)
    {
        pthread_mutex_lock(&sj_lock);
        if (!sj.hold) { sj.st.art_seq++; sj.st.seq++; }
        pthread_mutex_unlock(&sj_lock);
    }
    sl_art_rgb_free(rgb);
}
static void sj_star(struct sj_job *j)
{
    pthread_mutex_lock(&sj_lock);
    struct sj_srv *sv = sj_srv_find(0), s;
    if (sv) s = *sv;
    pthread_mutex_unlock(&sj_lock);
    int err = SL_SUB_E_NOSERVER;
    if (sv)
    {
        char p[200], a[160];
        lj_enc(a, sizeof a, j->arg);
        snprintf(p, sizeof p, "%s=%s", j->what == SL_SUB_ALBUM ? "albumId" : j->what == SL_SUB_ARTIST ? "artistId" : "id", a);
        if (s.pub.family) err = sj_jf_star(&s, j->arg, j->on);
        else err = sj_call(&s, j->on ? "star" : "unstar", p, false, NULL, NULL);
        memset(&s, 0, sizeof s);
    }
    pthread_mutex_lock(&sj_lock);
    if (!err && j->what == SL_SUB_SONG)
    {
        struct sj_song *e = sj_cache_find(sj.active, j->arg);
        if (e && e->starred != j->on) { e->starred = j->on; sj_cache_save(); }
    }
    sj.st.star_err = err;
    sj.st.star_seq++;
    sj.st.seq++;
    pthread_mutex_unlock(&sj_lock);
}
/* plays waiting to be told: on the card, so a power cut loses none */
static void sj_scrob_load(void)
{
    if (sj.scrob_read) return;
    sj.scrob_read = true;
    char *b = pj_slurp(SJ_SCROBS, 64 * 1024, NULL);
    char *s = b, *line;
    if (b) sj.scrob = calloc(SJ_SCROB_MAX, sizeof *sj.scrob);
    while (sj.scrob && (line = strsep(&s, "\n")))
    {
        if (!line[0] || sj.n_scrob >= SJ_SCROB_MAX) continue;
        char *f = line;
        struct sj_scrob *c = &sj.scrob[sj.n_scrob];
        c->server = (uint32_t)strtoul(pj_next(&f), NULL, 16);
        c->when = (uint32_t)strtoul(pj_next(&f), NULL, 10);
        c->sub = true;
        snprintf(c->id, sizeof c->id, "%s", pj_next(&f));
        if (c->id[0]) sj.n_scrob++;
    }
    free(b);
    sj.st.scrobbles = sj.n_scrob;
}
static void sj_scrob_save(void)
{
    if (sj.hold) return;
    struct pj_buf o = { 0 };
    for (int i = 0; i < sj.n_scrob; i++)
        if (sj.scrob[i].sub) pj_add(&o, "%08x\t%u\t%s\n", (unsigned)sj.scrob[i].server, (unsigned)sj.scrob[i].when, sj.scrob[i].id);
    char p[512];
    if (!o.b) { if (pj_real(p, sizeof p, SJ_SCROBS)) unlink(p); }
    else if (!o.bad) { pj_mkdirs(SL_SUB_STATE); pj_write(SJ_SCROBS, o.b, o.n); }
    free(o.b);
    sj.st.scrobbles = sj.n_scrob;
}
/* the oldest play waiting, told; locked, the lock let go meanwhile */
static bool sj_scrob_send(void)
{
    if (!sj.n_scrob || !sj.online || sj.hold) return false;
    struct sj_scrob c = sj.scrob[0];
    struct sj_srv *sv = sj_srv_find(c.server), s;
    if (!sv)
    {
        memmove(&sj.scrob[0], &sj.scrob[1], (size_t)--sj.n_scrob * sizeof *sj.scrob);
        sj_scrob_save();
        return true;
    }
    s = *sv;
    pthread_mutex_unlock(&sj_lock);
    char p[240], a[160];
    lj_enc(a, sizeof a, c.id);
    snprintf(p, sizeof p, "id=%s&time=%llu000&submission=%s", a, (unsigned long long)c.when, c.sub ? "true" : "false");
    /* Jellyfin and Emby: a play counted marks it played, then; "playing now" is not theirs to hear this way */
    int err = !s.pub.family ? sj_call(&s, "scrobble", p, false, NULL, NULL) : c.sub ? sj_jf_played(&s, c.id, c.when) : SL_SUB_OK;
    memset(&s, 0, sizeof s);
    pthread_mutex_lock(&sj_lock);
    if (err == SL_SUB_E_NET || err == SL_SUB_E_UNPROVEN) { sj.scrob_retry_at = sj_ms() + 60000; return false; }
    /* told, or refused for good: either way, not again */
    for (int i = 0; i < sj.n_scrob; i++)
        if (sj.scrob[i].when == c.when && !strcmp(sj.scrob[i].id, c.id) && sj.scrob[i].sub == c.sub)
        {
            memmove(&sj.scrob[i], &sj.scrob[i + 1], (size_t)(sj.n_scrob - i - 1) * sizeof *sj.scrob);
            sj.n_scrob--;
            break;
        }
    if (c.sub) sj_scrob_save();
    sj.st.scrobbles = sj.n_scrob;
    sj.st.seq++;
    return true;
}
static void sj_radio_meta_job(void)
{
    struct sj_srv srv;
    bool have = false, online = false, hold = false;
    pthread_mutex_lock(&sj_lock);
    online = sj.online;
    hold = sj.hold;
    struct sj_srv *sv = sj_srv_find(0);
    if (sv) { srv = *sv; have = true; }
    pthread_mutex_unlock(&sj_lock);
    if (have && online && !hold && srv.pub.family == SL_SUB_SUBSONIC)
        (void)sj_sync_radio_catalog(&srv, &sj.stop_job);
    memset(&srv, 0, sizeof srv);
}
static void sj_run(struct sj_job *j)
{
    switch (j->kind)
    {
        case SL_SUB_JOB_SIGNIN: sj_signin(j); break;
        case SL_SUB_JOB_LIST: sj_list(j); break;
        case SL_SUB_JOB_STAR: sj_star(j); break;
        case SL_SUB_JOB_RADIO_META: sj_radio_meta_job(); break;
    }
}
static void *sj_loop(void *unused)
{
    (void)unused;
    uint32_t idle_from = sj_ms();
    pthread_mutex_lock(&sj_lock);
    sj_queue_load();
    sj_scrob_load();
    for (;;)
    {
        sj_dl_start_next();
        sj_dl_step();
        if (sj.n_jobs && !sj.hold)
        {
            struct sj_job j = sj.jobs[0];
            memset(sj.jobs[0].secret, 0, sizeof sj.jobs[0].secret);
            memmove(&sj.jobs[0], &sj.jobs[1], (size_t)--sj.n_jobs * sizeof *sj.jobs);
            sj.st.job = j.kind;
            sj.st.jobs = sj.n_jobs;
            sj.stop_job = false;
            sj.st.seq++;
            pthread_mutex_unlock(&sj_lock);
            sj_run(&j);
            memset(&j, 0, sizeof j);
            pthread_mutex_lock(&sj_lock);
            sj.st.job = SL_SUB_JOB_NONE;
            sj.st.seq++;
            idle_from = sj_ms();
            continue;
        }
        if (sj.n_art && !sj.hold && sj.online)
        {
            /* the latest asked for first: the covers on screen now */
            char cover[48];
            snprintf(cover, sizeof cover, "%s", sj.art_q[--sj.n_art]);
            sj.st.job = SL_SUB_JOB_ART;
            sj.stop_job = false;
            pthread_mutex_unlock(&sj_lock);
            sj_art(cover);
            pthread_mutex_lock(&sj_lock);
            sj.st.job = SL_SUB_JOB_NONE;
            idle_from = sj_ms();
            continue;
        }
        if (sj.n_scrob && sj.online && !sj.hold && (!sj.scrob_retry_at || (int32_t)(sj_ms() - sj.scrob_retry_at) >= 0))
        {
            sj.st.job = SL_SUB_JOB_SCROBBLE;
            bool sent = sj_scrob_send();
            sj.st.job = SL_SUB_JOB_NONE;
            idle_from = sj_ms();
            if (sent) continue;
        }
        bool waiting = sj.dl_on || (sj.n_q && sj.online && !sj.hold);
        if (waiting) idle_from = sj_ms();
        if (!sj.n_jobs && !waiting && (int32_t)(sj_ms() - idle_from) >= (int32_t)SJ_IDLE_MS) break;
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 200 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        pthread_cond_timedwait(&sj_cond, &sj_lock, &ts);
    }
    sj.up = false;
    if (sj.cache_dirty) sj_cache_save();
    pthread_mutex_unlock(&sj_lock);
    return NULL;
}
static bool sj_start(void)
{
    if (sj.up) { pthread_cond_broadcast(&sj_cond); return true; }
    if (sj.thread) pthread_join(sj.thread, NULL);
    sj.thread = 0;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 128 * 1024);
    sj.up = pthread_create(&sj.thread, &a, sj_loop, NULL) == 0;
    pthread_attr_destroy(&a);
    if (!sj.up) sj.thread = 0;
    return sj.up;
}
static bool sj_job_add(const struct sj_job *in)
{
    if (sj.n_jobs >= SJ_JOBS) return false;
    sj.jobs[sj.n_jobs++] = *in;
    sj.st.jobs = sj.n_jobs;
    sj.st.seq++;
    if (!sj_start()) { sj.n_jobs--; return false; }
    return true;
}

/* the interface's calls */
unsigned sl_sub_ask(int what, const char *arg, int offset)
{
    struct sj_job j;
    memset(&j, 0, sizeof j);
    j.kind = SL_SUB_JOB_LIST;
    j.what = what;
    j.offset = offset;
    snprintf(j.arg, sizeof j.arg, "%s", arg ? arg : "");
    pthread_mutex_lock(&sj_lock);
    j.req = ++sj.req_next;
    if (!j.req) j.req = ++sj.req_next;
    unsigned r = sj_job_add(&j) ? j.req : 0;
    pthread_mutex_unlock(&sj_lock);
    return r;
}
bool sl_sub_take(unsigned req, struct sl_sub_list *out)
{
    bool ok = false;
    pthread_mutex_lock(&sj_lock);
    for (int i = 0; i < SJ_ANSWERS && !ok; i++)
        if (sj.ans_ok[i] && sj.ans[i].req == req)
        {
            *out = sj.ans[i];
            memset(&sj.ans[i], 0, sizeof sj.ans[i]);
            sj.ans_ok[i] = false;
            ok = true;
        }
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
void sl_sub_forget_req(unsigned req)
{
    if (!req) return;
    pthread_mutex_lock(&sj_lock);
    static int k;
    sj.forgot[k++ & 7] = req;
    for (int i = 0; i < SJ_ANSWERS; i++)
        if (sj.ans_ok[i] && sj.ans[i].req == req) { sl_sub_list_free(&sj.ans[i]); sj.ans_ok[i] = false; }
    pthread_mutex_unlock(&sj_lock);
}
void sl_sub_list_free(struct sl_sub_list *l)
{
    if (!l) return;
    free(l->it);
    free(l->pool);
    memset(l, 0, sizeof *l);
}
bool sl_sub_list_dup(const struct sl_sub_list *l, struct sl_sub_list *out)
{
    *out = *l;
    out->it = NULL; out->pool = NULL; out->cap = 0; out->pool_cap = 0;
    if (l->n)
    {
        out->it = malloc((size_t)l->n * sizeof *out->it);
        if (!out->it) { memset(out, 0, sizeof *out); return false; }
        memcpy(out->it, l->it, (size_t)l->n * sizeof *out->it);
        out->cap = l->n;
    }
    if (l->pool_n)
    {
        out->pool = malloc(l->pool_n);
        if (!out->pool) { free(out->it); memset(out, 0, sizeof *out); return false; }
        memcpy(out->pool, l->pool, l->pool_n);
        out->pool_cap = l->pool_n;
    }
    return true;
}
void sl_sub_online(bool up)
{
    pthread_mutex_lock(&sj_lock);
    bool was = sj.online;
    sj.online = up;
    sj.st.online = up;
    sj.st.seq++;
    if (up && !was)
    {
        char real[512];
        struct stat st;
        if (sj.n_q || sj.n_scrob || (pj_real(real, sizeof real, SJ_QUEUE) && !stat(real, &st)) ||
            (pj_real(real, sizeof real, SJ_SCROBS) && !stat(real, &st)))
        { sj.dl_retry_at = sj.scrob_retry_at = 0; sj_start(); }
    }
    if (!up && sj.dl_on) sj_dl_end(true);
    pthread_cond_broadcast(&sj_cond);
    pthread_mutex_unlock(&sj_lock);
    sj_sync_on_online(up, was);
}
void sl_sub_hold(bool hold)
{
    if (hold) sj_sync_on_hold(true);
    pthread_mutex_lock(&sj_lock);
    if (hold)
    {
        if (sj.cache_dirty) sj_cache_save();
        sj_dl_end(true);                  /* its file is let go of now */
        sl_stream_drop_all();
        sj.stop_job = true;
    }
    sj.hold = hold;
    sj.st.hold = hold;
    sj.st.seq++;
    if (!hold && (sj.n_q || sj.cache_dirty) && sj.online) { sj.dl_retry_at = 0; sj_start(); }
    pthread_cond_broadcast(&sj_cond);
    pthread_mutex_unlock(&sj_lock);
    if (!hold) sj_sync_on_hold(false);
}
void sl_sub_status(struct sl_sub_status *s)
{
    pthread_mutex_lock(&sj_lock);
    *s = sj.st;
    pthread_mutex_unlock(&sj_lock);
}
bool sl_sub_busy(void)
{
    return __atomic_load_n(&sj.up, __ATOMIC_ACQUIRE) || sj_sync_is_busy();
}
void sl_sub_poll(void)
{
    if (!__atomic_load_n(&sj.up, __ATOMIC_ACQUIRE))
    {
        pthread_mutex_lock(&sj_lock);
        if (!sj.up && !sj.hold && sj.online && (sj.n_q || sj.n_art || (sj.n_scrob && (!sj.scrob_retry_at || (int32_t)(sj_ms() - sj.scrob_retry_at) >= 0))))
            sj_start();
        pthread_mutex_unlock(&sj_lock);
    }
    sj_sync_tick();
}
int sl_sub_servers(struct sl_sub_server *out, int max)
{
    pthread_mutex_lock(&sj_lock);
    sj_srv_load();
    int n = sj.n_srv < max ? sj.n_srv : max;
    for (int i = 0; i < n; i++) out[i] = sj.srv[i].pub;
    pthread_mutex_unlock(&sj_lock);
    return n;
}
uint32_t sl_sub_active(void)
{
    pthread_mutex_lock(&sj_lock);
    sj_srv_load();
    uint32_t a = sj.active;
    pthread_mutex_unlock(&sj_lock);
    return a;
}
bool sl_sub_server(uint32_t id, struct sl_sub_server *out)
{
    pthread_mutex_lock(&sj_lock);
    struct sj_srv *s = sj_srv_find(id);
    if (s && out) *out = s->pub;
    pthread_mutex_unlock(&sj_lock);
    return s != NULL;
}
bool sl_sub_url_https(uint32_t id)
{
    struct sl_sub_server s;
    return sl_sub_server(id, &s) && !strncasecmp(s.url, "https://", 8);
}
bool sl_sub_use(uint32_t id)
{
    pthread_mutex_lock(&sj_lock);
    bool ok = sj_srv_find(id) && !sj.hold;
    if (ok && sj.active != id)
    {
        sj.active = id;
        for (int i = 0; i < sj.n_q; ) if (!sj.q[i].pin && !(sj.dl_on && i == 0)) sj_q_drop(i); else i++;
        ok = sj_srv_save();
    }
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
static void sj_tls_forget(const char *url);   /* sloppy_absjob.inc: it asks both workers, under neither's lock */
bool sl_sub_remove(uint32_t id)
{
    char url[sizeof ((struct sl_sub_server *)0)->url] = "";
    pthread_mutex_lock(&sj_lock);
    struct sj_srv *s = sj_srv_find(id);
    bool ok = s && !sj.hold;
    if (ok)
    {
        int at = (int)(s - sj.srv);
        if (sj.dl_on && sj.st.dl_server == id) sj_dl_end(false);
        for (int i = 0; i < sj.n_q; ) if (sj.q[i].s.server == id) sj_q_drop(i); else i++;
        sj_queue_save();
        snprintf(url, sizeof url, "%s", s->pub.url);
        memset(s, 0, sizeof *s);
        memmove(&sj.srv[at], &sj.srv[at + 1], (size_t)(sj.n_srv - at - 1) * sizeof *sj.srv);
        sj.n_srv--;
        if (sj.active == id) sj.active = sj.n_srv ? sj.srv[0].pub.id : 0;
        if (sj.n_srv) ok = sj_srv_save();
        else
        {
            char p[512];
            if (pj_real(p, sizeof p, SJ_SERVERS)) unlink(p);
            sj.st.servers_seq++;
        }
        if (ok) pj_keys_gone(SL_KEYS_MUSIC);
        sj.st.queued = sj.n_q;
        sj.st.seq++;
    }
    pthread_mutex_unlock(&sj_lock);
    if (url[0]) sj_tls_forget(url);
    return ok;
}
bool sl_sub_signin(const char *url, const char *user, const char *secret, uint32_t id, bool save)
{
    struct sj_job j;
    memset(&j, 0, sizeof j);
    j.kind = SL_SUB_JOB_SIGNIN;
    j.id = id;
    j.save = save;
    snprintf(j.url, sizeof j.url, "%s", url ? url : "");
    snprintf(j.user, sizeof j.user, "%s", user ? user : "");
    snprintf(j.secret, sizeof j.secret, "%s", secret ? secret : "");
    pthread_mutex_lock(&sj_lock);
    bool ok = sj_job_add(&j);
    pthread_mutex_unlock(&sj_lock);
    memset(&j, 0, sizeof j);
    return ok;
}
void sl_sub_prefs(struct sl_sub_prefs *p)
{
    pthread_mutex_lock(&sj_lock);
    sj_prefs_load();
    *p = sj.prefs;
    pthread_mutex_unlock(&sj_lock);
}
bool sl_sub_prefs_set(const struct sl_sub_prefs *p)
{
    pthread_mutex_lock(&sj_lock);
    sj_prefs_load();
    bool ok = !sj.hold;
    if (ok)
    {
        sj.prefs = *p;
        char b[64];
        int n = snprintf(b, sizeof b, "SUBP %d %d\n", p->quality, p->limit_gb);
        pj_mkdirs(SL_SUB_STATE);
        ok = pj_write(SJ_PREFS, b, (size_t)n);
        /* a smaller limit: room made now */
        sj_cache_load();
        unsigned s0 = sj.session;
        sj.session = 0;
        sj_make_room(0);
        sj.session = s0;
    }
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
unsigned sl_sub_session_new(void)
{
    pthread_mutex_lock(&sj_lock);
    sj_queue_load();
    unsigned s = ++sj.session;
    /* the last play's songs still to come: not now (a part stays for when they are asked again) */
    for (int i = 0; i < sj.n_q; )
    {
        if (sj.q[i].pin) { i++; continue; }
        if (i == 0 && sj.dl_on) sj_dl_end(true);
        sj_q_drop(i);
    }
    sj.st.queued = sj.n_q;
    sj.st.seq++;
    pthread_mutex_unlock(&sj_lock);
    return s;
}
/* a list's song as the cache keeps it; its folder from the album's artist when the list is an album */
static bool sj_song_of(const struct sl_sub_list *l, int i, struct sj_song *e, int quality)
{
    const struct sl_sub_item *it = &l->it[i];
    if (it->kind != SL_SUB_SONG || !it->id) return false;
    const char *ext = quality == SL_SUB_Q_MP3 ? "mp3" : quality == SL_SUB_Q_OPUS ? "opus" : sl_sub_s(l, it->suffix);
    /* Jellyfin's and Emby's: what the server will send (a file Rockbox can't play comes as an MP3); the
     * cache keeps the server's own kind of file beside it, which says how to ask for it */
    const struct sj_srv *sv = sj_srv_find(l->server);
    bool jf = sv && sv->pub.family;
    if (jf) ext = sj_jf_ext(sl_sub_s(l, it->suffix), quality);
    char a[100], al[100], fn[160], rel[400];
    const char *artist = l->head.kind == SL_SUB_ALBUM && l->head.artist ? sl_sub_s(l, l->head.artist) : sl_sub_s(l, it->artist);
    sl_pod_clean_name(a, sizeof a, artist[0] ? artist : "Unknown artist");
    sl_pod_clean_name(al, sizeof al, it->album ? sl_sub_s(l, it->album) : "Unknown album");
    sl_sub_file_name(fn, sizeof fn, it->disc, it->track, sl_sub_s(l, it->title), ext[0] ? ext : "mp3");
    snprintf(rel, sizeof rel, "%s/%s/%s", a, al, fn);
    /* another song's name already: this one's id makes it its own */
    const struct sj_song *o = sj_cache_rel(rel);
    if (o && (o->server != l->server || strcmp(o->f[SF_ID], sl_sub_s(l, it->id))))
    {
        char *dot = strrchr(fn, '.');
        if (dot) *dot = '\0';
        snprintf(rel, sizeof rel, "%s/%s/%s %.8s.%s", a, al, fn, sl_sub_s(l, it->id), ext[0] ? ext : "mp3");
    }
    const char *v[SF_N] = { sl_sub_s(l, it->id), sl_sub_s(l, it->album_id), sl_sub_s(l, it->cover), sl_sub_s(l, it->title),
                            sl_sub_s(l, it->artist), sl_sub_s(l, it->album), jf ? sl_sub_s(l, it->suffix) : ext, rel };
    memset(e, 0, sizeof *e);
    e->server = l->server;
    e->track = it->track;
    e->disc = it->disc;
    e->dur = it->dur;
    e->starred = it->starred;
    return sj_song_set(e, v);
}
static uint32_t sj_est_kb(const struct sl_sub_item *it, int quality)
{
    uint32_t dur = it->dur ? it->dur : 240;
    if (quality == SL_SUB_Q_MP3) return dur * 40 + 64;         /* 320 kbit/s */
    if (quality == SL_SUB_Q_OPUS) return dur * 16 + 64;        /* 128 */
    return it->size ? it->size / 1024 + 1 : dur * 120;         /* a FLAC's, about */
}
int sl_sub_fetch(const struct sl_sub_list *l, const int *idx, int n, unsigned session)
{
    int queued = 0;
    pthread_mutex_lock(&sj_lock);
    sj_prefs_load();
    sj_cache_load();
    sj_queue_load();
    for (int k = 0; k < n; k++)
    {
        if (idx[k] < 0 || idx[k] >= l->n) continue;
        const struct sl_sub_item *it = &l->it[idx[k]];
        struct sj_song *have = sj_cache_find(l->server, sl_sub_s(l, it->id));
        if (have) { have->sess = session; continue; }   /* this play's: not given up for room */
        bool waiting = false;
        for (int i = 0; i < sj.n_q && !waiting; i++)
            if (sj.q[i].s.server == l->server && !strcmp(sj.q[i].s.f[SF_ID], sl_sub_s(l, it->id)))
            {
                waiting = true;
                sj.q[i].session = session;
                /* a kept one already on its way, wanted now: to the front (after what is coming down) */
                int to = sj.dl_on ? 1 : 0;
                if (i > to) { struct sj_dl t = sj.q[i]; memmove(&sj.q[to + 1], &sj.q[to], (size_t)(i - to) * sizeof *sj.q); sj.q[to] = t; }
            }
        if (waiting || !sj_q_room()) continue;
        struct sj_dl q;
        memset(&q, 0, sizeof q);
        if (!sj_song_of(l, idx[k], &q.s, sj.prefs.quality)) continue;
        q.session = session;
        q.est_kb = sj_est_kb(it, sj.prefs.quality);
        /* a play's songs before the ones kept offline, in the play's order */
        int at = sj.dl_on ? 1 : 0;
        while (at < sj.n_q && !sj.q[at].pin) at++;
        memmove(&sj.q[at + 1], &sj.q[at], (size_t)(sj.n_q - at) * sizeof *sj.q);
        sj.q[at] = q;
        sj.n_q++;
        queued++;
    }
    sj.st.queued = sj.n_q - (sj.dl_on ? 1 : 0);
    sj.st.seq++;
    if (queued) { sj.dl_retry_at = 0; sj_start(); }
    pthread_mutex_unlock(&sj_lock);
    return queued;
}
bool sl_sub_cached(uint32_t server, const char *id, char *path, size_t n)
{
    pthread_mutex_lock(&sj_lock);
    const struct sj_song *e = sj_cache_find(server, id);
    bool ok = e && (!path || sj_rb_path(path, n, e->f[SF_REL]));
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
bool sl_sub_playable(uint32_t server, const char *id, char *path, size_t n)
{
    if (sl_sub_cached(server, id, path, n)) return true;
    pthread_mutex_lock(&sj_lock);
    const struct sj_dl *q = sj.n_q ? &sj.q[0] : NULL;
    bool ok = q && q->stream && q->s.server == server && !strcmp(q->s.f[SF_ID], id) && sl_stream_ready(q->stream) &&
              (sj.dl_cover || sj_ms() - sj.dl_from > 1500) && (!path || sj_rb_path(path, n, q->s.f[SF_REL]));
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
void sl_sub_hurry(uint32_t server, const char *id)
{
    pthread_mutex_lock(&sj_lock);
    for (int i = 1; i < sj.n_q; i++)
        if (sj.q[i].s.server == server && !strcmp(sj.q[i].s.f[SF_ID], id))
        {
            if (sj.dl_on) sj_dl_end(true);
            struct sj_dl t = sj.q[i];
            memmove(&sj.q[1], &sj.q[0], (size_t)i * sizeof *sj.q);
            sj.q[0] = t;
            if (sj.q[1].pin && !t.pin)    /* one kept offline waits behind the play's own */
            {
                int k = 1;
                t = sj.q[1];
                while (k + 1 < sj.n_q && !sj.q[k + 1].pin) { sj.q[k] = sj.q[k + 1]; k++; }
                sj.q[k] = t;
            }
            sj.dl_fails = 0;
            sj.dl_retry_at = 0;
            sj_start();
            break;
        }
    pthread_mutex_unlock(&sj_lock);
}
bool sl_sub_is_cached_path(const char *path)
{
    size_t n = strlen(sl_sub_folder);
    return path && n > 1 && !strncasecmp(path, sl_sub_folder, n) && path[n] == '/';
}
bool sl_sub_which(const char *path, uint32_t *server, char *id, size_t n)
{
    if (!sl_sub_is_cached_path(path)) return false;
    pthread_mutex_lock(&sj_lock);
    const struct sj_song *e = sj_song_rel(path + strlen(sl_sub_folder) + 1);
    if (e) { if (server) *server = e->server; if (id) snprintf(id, n, "%s", e->f[SF_ID]); }
    pthread_mutex_unlock(&sj_lock);
    return e != NULL;
}
void sl_sub_touch(const char *path)
{
    if (!sl_sub_is_cached_path(path)) return;
    pthread_mutex_lock(&sj_lock);
    struct sj_song *e = sj_cache_rel(path + strlen(sl_sub_folder) + 1);
    if (e) { e->used = ++sj.clock; sj.cache_dirty = true; if (!sj.hold && !sj.up) sj_cache_save(); else sj_start(); }
    pthread_mutex_unlock(&sj_lock);
}
static void sj_repin(uint32_t server)
{
    for (int i = 0; i < sj.n_cache; i++)
        if (sj.cache[i].server == server) sj.cache[i].pinned = sj_pinned_song(server, sj.cache[i].f[SF_ID]);
}
bool sl_sub_pin(const struct sl_sub_list *l, bool on)
{
    int kind = l->head.kind;
    const char *id = sl_sub_s(l, l->head.id);
    if ((kind != SL_SUB_ALBUM && kind != SL_SUB_PLAYLIST) || !id[0]) return false;
    pthread_mutex_lock(&sj_lock);
    sj_cache_load();
    sj_pins_load();
    sj_queue_load();
    sj_prefs_load();
    bool ok = !sj.hold;
    struct sj_pin *p = sj_pin_find(l->server, kind, id);
    if (ok && on && !p)
    {
        if (!sj.pins) sj.pins = calloc(SJ_PIN_MAX, sizeof *sj.pins);
        size_t need = 1;
        for (int i = 0; i < l->n; i++) need += strlen(sl_sub_s(l, l->it[i].id)) + 1;
        ok = sj.pins && sj.n_pins < SJ_PIN_MAX;
        char *ids = ok ? malloc(need) : NULL;
        ok = ids != NULL;
        if (ok)
        {
            p = &sj.pins[sj.n_pins++];
            memset(p, 0, sizeof *p);
            p->server = l->server;
            p->kind = (uint8_t)kind;
            snprintf(p->id, sizeof p->id, "%s", id);
            snprintf(p->name, sizeof p->name, "%s", sl_sub_s(l, l->head.title));
            p->ids = ids;
            char *w = ids;
            for (int i = 0; i < l->n; i++) if (l->it[i].kind == SL_SUB_SONG && l->it[i].id) { w = pj_put(w, sl_sub_s(l, l->it[i].id)); p->n++; }
            *w = '\0';
            /* what is here is kept; the rest comes, after what is playing */
            for (int i = 0; i < l->n; i++)
            {
                const struct sl_sub_item *it = &l->it[i];
                if (it->kind != SL_SUB_SONG) continue;
                struct sj_song *e = sj_cache_find(l->server, sl_sub_s(l, it->id));
                if (e) { e->pinned = 1; continue; }
                bool waiting = false;
                for (int k = 0; k < sj.n_q && !waiting; k++)
                    if (sj.q[k].s.server == l->server && !strcmp(sj.q[k].s.f[SF_ID], sl_sub_s(l, it->id))) { waiting = true; sj.q[k].pin = true; }
                if (waiting || !sj_q_room()) continue;
                struct sj_dl q;
                memset(&q, 0, sizeof q);
                if (!sj_song_of(l, i, &q.s, sj.prefs.quality)) continue;
                q.pin = true;
                q.s.pinned = 1;
                q.est_kb = sj_est_kb(it, sj.prefs.quality);
                sj.q[sj.n_q++] = q;
            }
            sj_pins_save();
            sj_cache_save();
            sj_queue_save();
            sj.dl_retry_at = 0;
            sj_start();
        }
    }
    else if (ok && !on && p)
    {
        free(p->ids);
        *p = sj.pins[--sj.n_pins];
        sj_repin(l->server);
        for (int k = 0; k < sj.n_q; )
            if (sj.q[k].s.server == l->server && sj.q[k].pin && !sj.q[k].session && !sj_pinned_song(l->server, sj.q[k].s.f[SF_ID]))
            { if (k == 0 && sj.dl_on) sj_dl_end(false); sj_q_drop(k); }
            else k++;
        sj_pins_save();
        sj_cache_save();
        sj_queue_save();
    }
    sj.st.queued = sj.n_q - (sj.dl_on ? 1 : 0);
    sj.st.cache_seq++;
    sj.st.seq++;
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
bool sl_sub_pinned(int kind, const char *id)
{
    pthread_mutex_lock(&sj_lock);
    sj_srv_load();
    bool p = id && sj_pin_find(sj.active, kind, id) != NULL;
    pthread_mutex_unlock(&sj_lock);
    return p;
}
bool sl_sub_forget(const char *album_id)
{
    pthread_mutex_lock(&sj_lock);
    sj_srv_load();
    sj_cache_load();
    sj_pins_load();
    bool ok = !sj.hold && album_id;
    if (ok)
    {
        struct sj_pin *p = sj_pin_find(sj.active, SL_SUB_ALBUM, album_id);
        if (p) { free(p->ids); *p = sj.pins[--sj.n_pins]; sj_pins_save(); sj_repin(sj.active); }
        for (int i = sj.n_cache - 1; i >= 0; i--)
            if (sj.cache[i].server == sj.active && !strcmp(sj.cache[i].f[SF_ALBUM_ID], album_id) && !sj.cache[i].pinned) sj_cache_drop(i);
        sj_cache_save();
        sj.st.cache_seq++;
        sj.st.seq++;
    }
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
bool sl_sub_clear(void)
{
    pthread_mutex_lock(&sj_lock);
    sj_cache_load();
    bool ok = !sj.hold;
    if (ok)
    {
        for (int i = sj.n_cache - 1; i >= 0; i--) if (!sj.cache[i].pinned) sj_cache_drop(i);
        sj_cache_save();
        sj.st.cache_seq++;
        sj.st.seq++;
    }
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
void sl_sub_usage(long long *used, long long *limit, int *songs, int *albums)
{
    pthread_mutex_lock(&sj_lock);
    sj_cache_load();
    if (used) *used = sj.used_kb * 1024;
    if (limit) *limit = sj_limit_kb() * 1024;
    if (songs) *songs = sj.n_cache;
    if (albums)
    {
        int a = 0;
        for (int i = 0; i < sj.n_cache; i++)
        {
            bool seen = false;
            for (int k = 0; k < i && !seen; k++)
                seen = sj.cache[k].server == sj.cache[i].server && !strcmp(sj.cache[k].f[SF_ALBUM_ID], sj.cache[i].f[SF_ALBUM_ID]);
            a += !seen;
        }
        *albums = a;
    }
    pthread_mutex_unlock(&sj_lock);
}
bool sl_sub_art_have(const char *cover)
{
    char rb[120], real[600];
    struct stat st;
    sl_sub_art_name(rb, sizeof rb, sl_sub_active(), cover, SL_SUB_ART_ROW);
    return cover && cover[0] && pj_real(real, sizeof real, rb) && !stat(real, &st);
}
bool sl_sub_art_want(const char *cover)
{
    if (!cover || !cover[0] || strlen(cover) >= sizeof sj.art_q[0]) return false;
    pthread_mutex_lock(&sj_lock);
    int at = -1;
    for (int i = 0; i < sj.n_art && at < 0; i++) if (!strcmp(sj.art_q[i], cover)) at = i;
    if (at >= 0) memmove(&sj.art_q[at], &sj.art_q[at + 1], (size_t)(sj.n_art - at - 1) * sizeof sj.art_q[0]), sj.n_art--;
    if (sj.n_art == SJ_ART_Q) { memmove(&sj.art_q[0], &sj.art_q[1], (size_t)(SJ_ART_Q - 1) * sizeof sj.art_q[0]); sj.n_art--; }
    snprintf(sj.art_q[sj.n_art++], sizeof sj.art_q[0], "%s", cover);
    bool ok = !sj.online || sj_start();
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
bool sl_sub_scrobble(const char *path, uint32_t when, bool submission)
{
    if (!sl_sub_is_cached_path(path)) return false;
    pthread_mutex_lock(&sj_lock);
    sj_scrob_load();
    const struct sj_song *e = sj_song_rel(path + strlen(sl_sub_folder) + 1);
    const struct sj_srv *sv = e ? sj_srv_find(e->server) : NULL;
    if (!sj.scrob) sj.scrob = calloc(SJ_SCROB_MAX, sizeof *sj.scrob);
    bool ok = e && sj.scrob;
    bool told = submission || !sv || !sv->pub.family;     /* Jellyfin and Emby hear only plays counted */
    if (ok && told)
    {
        /* a "playing now" is worth nothing later: only the latest waits */
        if (!submission)
        {
            for (int i = 0; i < sj.n_scrob; )
            {
                if (!sj.scrob[i].sub) { memmove(&sj.scrob[i], &sj.scrob[i + 1], (size_t)(sj.n_scrob - i - 1) * sizeof *sj.scrob); sj.n_scrob--; }
                else i++;
            }
        }
        if (sj.n_scrob == SJ_SCROB_MAX) { memmove(&sj.scrob[0], &sj.scrob[1], (size_t)(SJ_SCROB_MAX - 1) * sizeof *sj.scrob); sj.n_scrob--; }
        struct sj_scrob *c = &sj.scrob[sj.n_scrob++];
        c->server = e->server;
        c->when = when;
        c->sub = submission;
        snprintf(c->id, sizeof c->id, "%s", e->f[SF_ID]);
        if (submission) sj_scrob_save();
        sj.st.scrobbles = sj.n_scrob;
        sj.st.seq++;
        if (sj.online) sj_start();
    }
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
bool sl_sub_star(int kind, const char *id, bool on)
{
    struct sj_job j;
    memset(&j, 0, sizeof j);
    j.kind = SL_SUB_JOB_STAR;
    j.what = kind;
    j.on = on;
    snprintf(j.arg, sizeof j.arg, "%s", id ? id : "");
    pthread_mutex_lock(&sj_lock);
    bool ok = j.arg[0] && sj_job_add(&j);
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
/* ---- full library sync (KorraOS OpenSubsonic -> local SD folder, no 16 GB cache cap) ---- */
static pthread_mutex_t sj_sync_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool sj_sync_stop_flag;
static struct {
    struct sl_sub_sync_cfg cfg;
    struct sl_sub_sync_status st;
    bool cfg_read, running, has_thread, auto_run;
    pthread_t thread;
    uint32_t auto_due_ms, last_done_ms;
    int battery_pct;
    bool charging, power_known;
} sj_sync = { .battery_pct = -1 };

static void sj_sync_norm_dest(const char *in, char *out, size_t cap)
{
    char tmp[128];
    const char *s = in ? in : "";
    while (*s == ' ' || *s == '\t') s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '/')) len--;
    size_t w = 0;
    tmp[w++] = '/';
    bool bad = false;
    for (size_t i = 0; i < len && w + 1 < sizeof tmp; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') { bad = true; break; }
        if (c == '/' && tmp[w - 1] == '/') continue;
        tmp[w++] = (char)c;
    }
    while (w > 1 && tmp[w - 1] == '/') w--;
    tmp[w] = '\0';
    for (const char *p = tmp; *p; p++)
        if (p[0] == '.' && p[1] == '.' && (p == tmp || p[-1] == '/') && (p[2] == '\0' || p[2] == '/'))
            bad = true;
    if (bad || w <= 1) snprintf(out, cap, "/Music");
    else snprintf(out, cap, "%s", tmp);
}
static void sj_sync_norm_remote(const char *in, char *out, size_t cap)
{
    const char *s = in ? in : "";
    while (*s == ' ' || *s == '\t' || *s == '/') s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '/')) len--;
    size_t w = 0;
    bool bad = false;
    for (size_t i = 0; i < len && w + 1 < cap; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f || c == '\\') { bad = true; break; }
        if (c == '/' && w > 0 && out[w - 1] == '/') continue;
        out[w++] = (char)c;
    }
    out[w] = '\0';
    for (const char *p = out; *p; p++)
        if (p[0] == '.' && p[1] == '.' && (p == out || p[-1] == '/') && (p[2] == '\0' || p[2] == '/'))
            bad = true;
    if (bad) out[0] = '\0';
}
static bool sj_sync_card_is_fat(void)
{
#ifdef __linux__
    const char *root = sl_net_card_root();
    struct statfs fs;
    if (root && statfs(root, &fs) == 0)
        return fs.f_type == 0x4d44L /* MSDOS_SUPER_MAGIC */ || fs.f_type == 0x2011BAB0L /* EXFAT */;
#endif
    return true;
}
static bool sj_sync_sanitize_rel(const char *in, char *out, size_t cap, bool fat_fs)
{
    if (!in || !in[0] || cap < 4) return false;
    size_t w = 0;
    const char *p = in;
    while (*p)
    {
        while (*p == '/') p++;
        if (!*p) break;
        const char *sl = strchr(p, '/');
        size_t slen = sl ? (size_t)(sl - p) : strlen(p);
        if ((slen == 1 && p[0] == '.') || (slen == 2 && p[0] == '.' && p[1] == '.')) return false;
        char seg[256];
        if (slen >= sizeof seg) slen = sizeof seg - 1;
        for (size_t i = 0; i < slen; i++)
        {
            unsigned char c = (unsigned char)p[i];
            if (c < 0x20 || c == 0x7f || c == '\\')
                seg[i] = '_';
            else if (fat_fs && (c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|'))
                seg[i] = '_';
            else seg[i] = (char)c;
        }
        /* FAT32/exFAT forbid trailing dots or spaces on path components; ext4 allows them verbatim */
        if (fat_fs)
        {
            while (slen > 0 && (seg[slen - 1] == ' ' || seg[slen - 1] == '.')) slen--;
            if (slen == 0) { seg[0] = '_'; slen = 1; }
        }
        seg[slen] = '\0';
        if (w > 0)
        {
            if (w + 1 >= cap) return false;
            out[w++] = '/';
        }
        if (w + slen >= cap) return false;
        memcpy(out + w, seg, slen);
        w += slen;
        if (!sl) break;
        p = sl + 1;
    }
    out[w] = '\0';
    return w > 0;
}
static void sj_sync_cfg_load_locked(void)
{
    if (sj_sync.cfg_read) return;
    sj_sync.cfg_read = true;
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
    sj_sync.cfg.mode = SL_SUB_SYNC_OFF;
#else
    sj_sync.cfg.mode = SL_SUB_SYNC_WIFI;
#endif
    sj_sync.cfg.delete_missing = false;
    snprintf(sj_sync.cfg.dest, sizeof sj_sync.cfg.dest, "/Music");
    snprintf(sj_sync.cfg.remote, sizeof sj_sync.cfg.remote, "Music");
    char *b = pj_slurp(SJ_SYNC_CFG, 4096, NULL);
    if (!b) return;
    char *s = b, *line;
    while ((line = strsep(&s, "\n")))
    {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ')) line[--l] = '\0';
        if (!strncmp(line, "mode=", 5))
        {
            int m = atoi(line + 5);
            if (m >= SL_SUB_SYNC_OFF && m <= SL_SUB_SYNC_CHARGE) sj_sync.cfg.mode = m;
        }
        else if (!strncmp(line, "delete=", 7)) sj_sync.cfg.delete_missing = atoi(line + 7) != 0;
        else if (!strncmp(line, "dest=", 5)) sj_sync_norm_dest(line + 5, sj_sync.cfg.dest, sizeof sj_sync.cfg.dest);
        else if (!strncmp(line, "remote=", 7)) sj_sync_norm_remote(line + 7, sj_sync.cfg.remote, sizeof sj_sync.cfg.remote);
    }
    free(b);
}
static bool sj_sync_mkdirs_real(const char *dir)
{
    char tmp[768];
    if (snprintf(tmp, sizeof tmp, "%s", dir) >= (int)sizeof tmp) return false;
    for (char *p = tmp + 1; *p; p++)
    {
        if (*p == '/')
        {
            *p = '\0';
            (void)mkdir(tmp, 0777);
            *p = '/';
        }
    }
    return mkdir(tmp, 0777) == 0 || errno == EEXIST;
}
static bool sj_sync_have_space(uint64_t need_bytes)
{
    const char *root = sl_net_card_root();
    struct statvfs sv;
    if (!root || statvfs(root, &sv) != 0) return true;
    uint64_t avail = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
    return avail >= need_bytes + (256ULL << 20);
}
static bool sj_sync_power_ok_locked(bool is_auto)
{
    if (!sj_sync.power_known || sj_sync.charging) return true;
    if (is_auto && sj_sync.cfg.mode == SL_SUB_SYNC_CHARGE) return false;
    if (sj_sync.battery_pct >= 0 && sj_sync.battery_pct < (is_auto ? 15 : 5)) return false;
    return true;
}
struct sj_sync_sink_ctx {
    struct sl_net_req *req;
    const char *part_path;
    int fd;
    bool opened, io_err, append_ok;
    long long have, written, base_done, last_report;
};
static bool sj_sync_file_sink(void *ctx, const char *data, size_t n)
{
    struct sj_sync_sink_ctx *c = (struct sj_sync_sink_ctx *)ctx;
    if (sj_sync_stop_flag) return false;
    if (!c->opened)
    {
        c->opened = true;
        int st = c->req->status;
        if (st != 200 && st != 206) return false;
        if (st == 206 && c->have > 0)
        {
            c->fd = open(c->part_path, O_WRONLY | O_APPEND);
            c->append_ok = true;
            c->written = c->have;
        }
        else
        {
            c->fd = open(c->part_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            c->append_ok = false;
            c->written = 0;
        }
        if (c->fd < 0) { c->io_err = true; return false; }
    }
    size_t off = 0;
    while (off < n)
    {
        ssize_t w = write(c->fd, data + off, n - off);
        if (w < 0) { if (errno == EINTR) continue; c->io_err = true; return false; }
        off += (size_t)w;
    }
    c->written += (long long)n;
    if (c->written - c->last_report >= 65536)
    {
        c->last_report = c->written;
        pthread_mutex_lock(&sj_sync_lock);
        sj_sync.st.done_bytes = c->base_done + c->written;
        sj_sync.st.seq++;
        pthread_mutex_unlock(&sj_sync_lock);
    }
    return true;
}
struct sj_cat_sink_ctx {
    const struct sl_net_req *req;
    const char *part_path;
    int fd;
    long long written;
    bool io_err;
};
static bool sj_cat_sink(void *ctx, const char *data, size_t n)
{
    struct sj_cat_sink_ctx *c = ctx;
    if (c->req->status != 200) return true;
    if (c->fd < 0)
    {
        c->fd = open(c->part_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (c->fd < 0) { c->io_err = true; return false; }
    }
    size_t off = 0;
    while (off < n)
    {
        ssize_t w = write(c->fd, data + off, n - off);
        if (w <= 0) { c->io_err = true; return false; }
        off += (size_t)w;
    }
    c->written += (long long)n;
    return true;
}
static bool sj_sync_radio_catalog(const struct sj_srv *srv, volatile bool *stop_flag)
{
    if (!srv || srv->pub.family != SL_SUB_SUBSONIC) return false;
    char cat_real[600], cat_part[612];
    pj_mkdirs(SL_SUB_STATE);
    if (!pj_real(cat_real, sizeof cat_real, SL_SUB_RADIO_CATALOG) ||
        snprintf(cat_part, sizeof cat_part, "%s.part", cat_real) >= (int)sizeof cat_part)
        return false;

    /* Read existing version token so unchanged catalog costs 0 SD writes */
    char cur_ver[48] = "";
    FILE *ef = fopen(cat_real, "r");
    if (ef)
    {
        char hdr[128];
        if (fgets(hdr, sizeof hdr, ef) && !strncmp(hdr, "KRC1\t", 5))
        {
            char *p = hdr + 5, *t = strchr(p, '\t');
            if (t) *t = '\0';
            p[strcspn(p, "\r\n")] = '\0';
            if (p[0] && strcmp(p, "UNCHANGED")) snprintf(cur_ver, sizeof cur_ver, "%.47s", p);
        }
        fclose(ef);
    }

    char qparam[96] = "", url[1024];
    if (cur_ver[0]) snprintf(qparam, sizeof qparam, "since=%s", cur_ver);
    if (!sj_url(url, sizeof url, srv, "korraRadioCatalog.view", qparam, false)) return false;

    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    struct sj_cat_sink_ctx sc;
    memset(&sc, 0, sizeof sc);
    sc.req = &r; sc.part_path = cat_part; sc.fd = -1;
    r.method = "GET"; r.url = url; r.ua = SL_SUB_UA; r.timeout_ms = 20000;
    r.stop = stop_flag; r.sink = sj_cat_sink; r.ctx = &sc;
    r.allow_tailscale = true; r.has_creds = true;
    int code = sl_net_http_req(&r);
    memset(url, 0, sizeof url);
    if (sc.fd >= 0) close(sc.fd);
    if (code != 200 || sc.io_err)
    {
        unlink(cat_part);
        return false;
    }

    char hdr[128] = "";
    FILE *pf = fopen(cat_part, "r");
    if (pf) { if (!fgets(hdr, sizeof hdr, pf)) hdr[0] = '\0'; fclose(pf); }
    if (!strncmp(hdr, "KRC1\tUNCHANGED", 14))
    {
        unlink(cat_part);
        return true;
    }
    if (strncmp(hdr, "KRC1\t", 5) != 0 || rename(cat_part, cat_real) != 0)
    {
        unlink(cat_part);
        return false;
    }

    pthread_mutex_lock(&sj_lock);
    sj.st.radio_meta_seq++;
    sj.st.seq++;
    pthread_mutex_unlock(&sj_lock);
    sl_log("subsync: radio catalog updated (%lld bytes)", (long long)sc.written);
    return true;
}
static void sj_sync_cover_once(const struct sj_srv *srv, const char *real_dir,
                               const char *cover_id, const char *cover_ext)
{
    if (!cover_id || !cover_id[0] || sj_sync_stop_flag) return;
    const char *ext = (cover_ext && !strcasecmp(cover_ext, "png")) ? "png" : "jpg";
    char dest[768], part[780];
    if (snprintf(dest, sizeof dest, "%s/cover.%s", real_dir, ext) >= (int)sizeof dest) return;
    struct stat st;
    if (stat(dest, &st) == 0 && st.st_size > 100) return;
    if (snprintf(part, sizeof part, "%s.part", dest) >= (int)sizeof part) return;

    char url[1024];
    if (!sj_art_url(url, sizeof url, srv, cover_id, 600)) return;
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    struct sj_sync_sink_ctx sc;
    memset(&sc, 0, sizeof sc);
    sc.req = &r; sc.part_path = part; sc.fd = -1;
    r.method = "GET"; r.url = url; r.ua = SL_SUB_UA; r.timeout_ms = 15000;
    r.stop = &sj_sync_stop_flag; r.sink = sj_sync_file_sink; r.ctx = &sc;
    r.allow_tailscale = true; r.has_creds = true;
    int code = sl_net_http_req(&r);
    memset(url, 0, sizeof url);
    if (sc.fd >= 0) close(sc.fd);
    if (code == 200 && !sc.io_err && stat(part, &st) == 0 && st.st_size > 100)
    {
        unsigned char sig[4] = { 0 };
        int fd = open(part, O_RDONLY);
        ssize_t rn = fd >= 0 ? read(fd, sig, sizeof sig) : -1;
        if (fd >= 0) close(fd);
        bool pic = rn == 4 && ((sig[0] == 0xFF && sig[1] == 0xD8) || !memcmp(sig, "\x89PNG", 4));
        if (pic && rename(part, dest) == 0) return;
    }
    unlink(part);
}
static uint64_t sj_sync_fnv64(const char *s)
{
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        h = (h ^ (uint64_t)*p) * 1099511628211ULL;
    return h;
}
static int sj_sync_u64_cmp(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
static int sj_sync_mirror_delete(const char *dest_real, const char *old_idx_path, const char *seen_path)
{
    FILE *fs = fopen(seen_path, "r");
    if (!fs) return 0;
    size_t n = 0, cap = 256;
    uint64_t *hashes = malloc(cap * sizeof *hashes);
    if (!hashes) { fclose(fs); return 0; }
    char line[600];
    while (fgets(line, sizeof line, fs))
    {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) continue;
        if (n == cap)
        {
            size_t nc = cap * 2;
            uint64_t *nh = realloc(hashes, nc * sizeof *hashes);
            if (!nh) { free(hashes); fclose(fs); return 0; }
            hashes = nh; cap = nc;
        }
        hashes[n++] = sj_sync_fnv64(line);
    }
    fclose(fs);
    if (n > 1) qsort(hashes, n, sizeof *hashes, sj_sync_u64_cmp);

    FILE *fo = fopen(old_idx_path, "r");
    if (!fo) { free(hashes); return 0; }
    int deleted = 0;
    size_t dlen = strlen(dest_real);
    while (fgets(line, sizeof line, fo))
    {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0] || strstr(line, "..")) continue;
        uint64_t h = sj_sync_fnv64(line);
        if (n && bsearch(&h, hashes, n, sizeof *hashes, sj_sync_u64_cmp)) continue;
        char full[768];
        if (snprintf(full, sizeof full, "%s/%s", dest_real, line) >= (int)sizeof full) continue;
        if (unlink(full) == 0)
        {
            deleted++;
            /* Prune empty parent folders strictly inside dest_real */
            for (;;)
            {
                char *sl = strrchr(full, '/');
                if (!sl || (size_t)(sl - full) <= dlen) break;
                *sl = '\0';
                if (rmdir(full) != 0) break;
            }
        }
    }
    fclose(fo);
    free(hashes);
    return deleted;
}
static void *sj_sync_worker(void *unused)
{
    (void)unused;
    struct sj_srv srv;
    bool have_srv = false, online = false, hold = false;
    pthread_mutex_lock(&sj_lock);
    online = sj.online;
    hold = sj.hold;
    struct sj_srv *sv = sj_srv_find(0);
    if (sv) { srv = *sv; have_srv = true; }
    pthread_mutex_unlock(&sj_lock);

    struct sl_sub_sync_cfg cfg;
    bool is_auto = false;
    pthread_mutex_lock(&sj_sync_lock);
    sj_sync_cfg_load_locked();
    cfg = sj_sync.cfg;
    is_auto = sj_sync.auto_run;
    sj_sync.st.total_files = sj_sync.st.done_files = sj_sync.st.downloaded = 0;
    sj_sync.st.skipped = sj_sync.st.deleted = sj_sync.st.errors = 0;
    sj_sync.st.total_bytes = sj_sync.st.done_bytes = 0;
    sj_sync.st.cur[0] = '\0';
    snprintf(sj_sync.st.msg, sizeof sj_sync.st.msg, "Checking server...");
    sj_sync.st.seq++;
    pthread_mutex_unlock(&sj_sync_lock);

    char final_msg[96] = "";
    bool ok_pass = false;

    if (!have_srv) snprintf(final_msg, sizeof final_msg, "Add a server first");
    else if (srv.pub.family != SL_SUB_SUBSONIC) snprintf(final_msg, sizeof final_msg, "Requires KorraOS Subsonic server");
    else if (hold) snprintf(final_msg, sizeof final_msg, "Paused (USB mode)");
    else if (!online) snprintf(final_msg, sizeof final_msg, "Waiting for Wi-Fi");
    else
    {
        char man_real[600], man_part[612], idx_real[600], seen_real[600], dest_real[600];
        pj_mkdirs(SL_SUB_STATE);
        pj_mkdirs(cfg.dest);
        if (!pj_real(man_real, sizeof man_real, SJ_SYNC_MANIFEST) ||
            !pj_real(idx_real, sizeof idx_real, SJ_SYNC_INDEX) ||
            !pj_real(seen_real, sizeof seen_real, SJ_SYNC_SEEN) ||
            !pj_real(dest_real, sizeof dest_real, cfg.dest) ||
            snprintf(man_part, sizeof man_part, "%s.part", man_real) >= (int)sizeof man_part)
        {
            snprintf(final_msg, sizeof final_msg, "SD card unavailable");
        }
        else
        {
            /* 1. Fetch KorraOS sync manifest in a single HTTPS request */
            char rparam[240] = "", renc[200] = "", url[1024];
            if (cfg.remote[0])
            {
                lj_enc(renc, sizeof renc, cfg.remote);
                snprintf(rparam, sizeof rparam, "path=%s", renc);
            }
            if (!sj_url(url, sizeof url, &srv, "korraSyncManifest.view", rparam, false))
            {
                snprintf(final_msg, sizeof final_msg, "Server address too long");
            }
            else
            {
                struct sl_net_req mr;
                memset(&mr, 0, sizeof mr);
                struct sj_sync_sink_ctx msc;
                memset(&msc, 0, sizeof msc);
                msc.req = &mr; msc.part_path = man_part; msc.fd = -1;
                mr.method = "GET"; mr.url = url; mr.ua = SL_SUB_UA; mr.timeout_ms = 30000;
                mr.stop = &sj_sync_stop_flag; mr.sink = sj_sync_file_sink; mr.ctx = &msc;
                mr.allow_tailscale = true; mr.has_creds = true;
                int mcode = sl_net_http_req(&mr);
                memset(url, 0, sizeof url);
                if (msc.fd >= 0) close(msc.fd);
                if (mcode != 200 || msc.io_err || rename(man_part, man_real) != 0)
                {
                    unlink(man_part);
                    if (sj_sync_stop_flag) snprintf(final_msg, sizeof final_msg, "Stopped");
                    else if (mr.cert_bad) snprintf(final_msg, sizeof final_msg, "TLS certificate mismatch");
                    else if (mcode == 404) snprintf(final_msg, sizeof final_msg, "Requires KorraOS server");
                    else snprintf(final_msg, sizeof final_msg, "Server unreachable");
                }
                else
                {
                    FILE *mf = fopen(man_real, "r");
                    char line[1024];
                    int total_f = 0;
                    long long total_b = 0;
                    bool hdr_ok = mf && fgets(line, sizeof line, mf) && !strncmp(line, "KSM1\t", 5);
                    if (hdr_ok)
                    {
                        unsigned long long tf = 0, tb = 0;
                        if (sscanf(line + 5, "%llu\t%llu", &tf, &tb) == 2)
                        {
                            total_f = (int)tf;
                            total_b = (long long)tb;
                        }
                        else hdr_ok = false;
                    }
                    if (!hdr_ok)
                    {
                        if (mf) fclose(mf);
                        snprintf(final_msg, sizeof final_msg, "Requires KorraOS server");
                    }
                    else
                    {
                        pthread_mutex_lock(&sj_sync_lock);
                        sj_sync.st.total_files = total_f;
                        sj_sync.st.total_bytes = total_b;
                        snprintf(sj_sync.st.msg, sizeof sj_sync.st.msg, "Syncing %d tracks...", total_f);
                        sj_sync.st.seq++;
                        pthread_mutex_unlock(&sj_sync_lock);
                        sl_log("subsync: manifest %d files (%lld MB) -> %s",
                               total_f, total_b / (1024 * 1024), cfg.dest);

                        FILE *sf = fopen(seen_real, "w");
                        char last_dir[768] = "";
                        bool fat_fs = sj_sync_card_is_fat();
                        int done_f = 0, downloaded = 0, skipped = 0, errors = 0, lib_batch = 0;
                        long long done_b = 0;
                        bool low_batt = false, disk_full = false;

                        while (!sj_sync_stop_flag && fgets(line, sizeof line, mf))
                        {
                            pthread_mutex_lock(&sj_sync_lock);
                            bool p_ok = sj_sync_power_ok_locked(is_auto);
                            pthread_mutex_unlock(&sj_sync_lock);
                            if (!p_ok) { low_batt = true; break; }

                            line[strcspn(line, "\r\n")] = '\0';
                            if (!line[0]) continue;
                            char *p = line;
                            char *f_id = strsep(&p, "\t");
                            char *f_sz = strsep(&p, "\t");
                            char *f_mt = strsep(&p, "\t");
                            char *f_cid = strsep(&p, "\t");
                            char *f_cext = strsep(&p, "\t");
                            char *f_rel = p;
                            if (!f_id || !f_sz || !f_mt || !f_cid || !f_cext || !f_rel || !f_rel[0]) continue;

                            uint64_t want_sz = strtoull(f_sz, NULL, 10);
                            int64_t want_mt = strtoll(f_mt, NULL, 10);
                            char srel[540];
                            if (!sj_sync_sanitize_rel(f_rel, srel, sizeof srel, fat_fs)) { errors++; continue; }

                            char full[768], dir[768], part[780];
                            if (snprintf(full, sizeof full, "%s/%s", dest_real, srel) >= (int)sizeof full ||
                                snprintf(part, sizeof part, "%s.part", full) >= (int)sizeof part)
                            { errors++; continue; }
                            snprintf(dir, sizeof dir, "%s", full);
                            char *sl = strrchr(dir, '/');
                            if (sl) *sl = '\0';

                            if (sf) fprintf(sf, "%s\n", srel);

                            struct stat st;
                            if (stat(full, &st) == 0 && S_ISREG(st.st_mode) &&
                                (uint64_t)st.st_size == want_sz &&
                                (want_mt <= 0 || (int64_t)st.st_mtime + 2 >= want_mt))
                            {
                                skipped++;
                                done_f++;
                                done_b += (long long)want_sz;
                                if (f_cid[0] && strcmp(dir, last_dir) != 0)
                                {
                                    snprintf(last_dir, sizeof last_dir, "%s", dir);
                                    sj_sync_cover_once(&srv, dir, f_cid, f_cext);
                                }
                                if ((done_f & 63) == 0)
                                {
                                    pthread_mutex_lock(&sj_sync_lock);
                                    sj_sync.st.done_files = done_f;
                                    sj_sync.st.skipped = skipped;
                                    sj_sync.st.done_bytes = done_b;
                                    sj_sync.st.seq++;
                                    pthread_mutex_unlock(&sj_sync_lock);
                                }
                                continue;
                            }

                            /* Download needed */
                            if (!sj_sync_have_space(want_sz)) { disk_full = true; break; }
                            if (!sj_sync_mkdirs_real(dir)) { errors++; continue; }

                            const char *base = strrchr(srel, '/');
                            base = base ? base + 1 : srel;
                            pthread_mutex_lock(&sj_sync_lock);
                            sj_sync.st.done_files = done_f;
                            sj_sync.st.done_bytes = done_b;
                            snprintf(sj_sync.st.cur, sizeof sj_sync.st.cur, "%s", base);
                            sj_sync.st.seq++;
                            pthread_mutex_unlock(&sj_sync_lock);

                            long long have = 0;
                            if (stat(part, &st) == 0 && S_ISREG(st.st_mode))
                            {
                                if (want_sz > 0 && (uint64_t)st.st_size == want_sz && !sj_is_answer(part))
                                    have = (long long)want_sz; /* already finished prior to rename */
                                else if ((uint64_t)st.st_size < want_sz)
                                    have = (long long)st.st_size;
                                else
                                    unlink(part);
                            }

                            bool file_ok = false;
                            if (have > 0 && (uint64_t)have == want_sz)
                            {
                                file_ok = true;
                            }
                            else
                            {
                                char id_enc[96], dparams[128], durl[1024], rhdr[64] = "";
                                lj_enc(id_enc, sizeof id_enc, f_id);
                                snprintf(dparams, sizeof dparams, "id=%s", id_enc);
                                if (have > 0) snprintf(rhdr, sizeof rhdr, "Range: bytes=%lld-\r\n", have);
                                if (sj_url(durl, sizeof durl, &srv, "download.view", dparams, false))
                                {
                                    struct sl_net_req dr;
                                    memset(&dr, 0, sizeof dr);
                                    struct sj_sync_sink_ctx dsc;
                                    memset(&dsc, 0, sizeof dsc);
                                    dsc.req = &dr; dsc.part_path = part; dsc.fd = -1;
                                    dsc.have = have; dsc.base_done = done_b; dsc.last_report = have;
                                    dr.method = "GET"; dr.url = durl; dr.ua = SL_SUB_UA;
                                    dr.headers = rhdr[0] ? rhdr : NULL;
                                    dr.timeout_ms = 30000;
                                    dr.stop = &sj_sync_stop_flag;
                                    dr.sink = sj_sync_file_sink; dr.ctx = &dsc;
                                    dr.allow_tailscale = true; dr.has_creds = true;
                                    int dcode = sl_net_http_req(&dr);
                                    memset(durl, 0, sizeof durl);
                                    if (dsc.fd >= 0) close(dsc.fd);
                                    if ((dcode == 200 || dcode == 206) && !dsc.io_err &&
                                        stat(part, &st) == 0 && (uint64_t)st.st_size == want_sz &&
                                        !sj_is_answer(part))
                                    {
                                        file_ok = true;
                                    }
                                    else if (dcode == 404 || dcode == 410 || dcode == 403 || dcode == 401)
                                    {
                                        unlink(part);
                                    }
                                }
                            }

                            if (file_ok && rename(part, full) == 0)
                            {
                                if (want_mt > 0)
                                {
                                    struct utimbuf ut = { (time_t)want_mt, (time_t)want_mt };
                                    (void)utime(full, &ut);
                                }
                                downloaded++;
                                lib_batch++;
                                done_f++;
                                done_b += (long long)want_sz;
                                if (f_cid[0] && strcmp(dir, last_dir) != 0)
                                {
                                    snprintf(last_dir, sizeof last_dir, "%s", dir);
                                    sj_sync_cover_once(&srv, dir, f_cid, f_cext);
                                }
                                pthread_mutex_lock(&sj_sync_lock);
                                sj_sync.st.done_files = done_f;
                                sj_sync.st.downloaded = downloaded;
                                sj_sync.st.done_bytes = done_b;
                                if (lib_batch >= 50) { sj_sync.st.lib_seq++; lib_batch = 0; }
                                sj_sync.st.seq++;
                                pthread_mutex_unlock(&sj_sync_lock);
                            }
                            else
                            {
                                errors++;
                                pthread_mutex_lock(&sj_sync_lock);
                                sj_sync.st.errors = errors;
                                sj_sync.st.seq++;
                                pthread_mutex_unlock(&sj_sync_lock);
                                if (errors >= 8) break; /* network probably dropped */
                            }
                        }
                        if (mf) fclose(mf);
                        if (sf) fclose(sf);

                        int deleted = 0;
                        if (!sj_sync_stop_flag && !low_batt && !disk_full && errors == 0)
                        {
                            ok_pass = true;
                            if (cfg.delete_missing)
                                deleted = sj_sync_mirror_delete(dest_real, idx_real, seen_real);
                            (void)rename(seen_real, idx_real);
                            (void)sj_sync_radio_catalog(&srv, &sj_sync_stop_flag);
                            if (downloaded > 0 || deleted > 0)
                                snprintf(final_msg, sizeof final_msg, "Synced %d new%s",
                                         downloaded, deleted ? " (cleaned old)" : "");
                            else
                                snprintf(final_msg, sizeof final_msg, "Up to date (%d tracks)", skipped);
                        }
                        else
                        {
                            unlink(seen_real);
                            if (disk_full) snprintf(final_msg, sizeof final_msg, "SD card almost full");
                            else if (low_batt) snprintf(final_msg, sizeof final_msg,
                                                        cfg.mode == SL_SUB_SYNC_CHARGE ? "Paused (unplugged)" : "Paused (low battery)");
                            else if (sj_sync_stop_flag) snprintf(final_msg, sizeof final_msg, "Stopped");
                            else snprintf(final_msg, sizeof final_msg, "Paused (%d errors)", errors);
                        }
                        pthread_mutex_lock(&sj_sync_lock);
                        sj_sync.st.done_files = done_f;
                        sj_sync.st.downloaded = downloaded;
                        sj_sync.st.skipped = skipped;
                        sj_sync.st.deleted = deleted;
                        sj_sync.st.errors = errors;
                        sj_sync.st.done_bytes = done_b;
                        if (downloaded > 0 || deleted > 0) sj_sync.st.lib_seq++;
                        pthread_mutex_unlock(&sj_sync_lock);
                        sl_log("subsync: done ok=%d dl=%d skip=%d del=%d err=%d (%s)",
                               ok_pass, downloaded, skipped, deleted, errors, final_msg);
                    }
                }
            }
        }
    }
    memset(&srv, 0, sizeof srv);

    pthread_mutex_lock(&sj_sync_lock);
    sj_sync.running = false;
    sj_sync.st.running = false;
    sj_sync.st.stopping = false;
    sj_sync.st.cur[0] = '\0';
    snprintf(sj_sync.st.msg, sizeof sj_sync.st.msg, "%s", final_msg);
    if (ok_pass) sj_sync.st.last_ok_ts = (long long)time(NULL);
    sj_sync.last_done_ms = sj_ms();
    sj_sync.auto_due_ms = ok_pass ? 0 : (sj_ms() + 600000u); /* retry failed auto pass in 10 min */
    sj_sync.st.seq++;
    pthread_mutex_unlock(&sj_sync_lock);
    return NULL;
}
static bool sj_sync_start_internal(bool is_auto)
{
    pthread_mutex_lock(&sj_sync_lock);
    sj_sync_cfg_load_locked();
    if (sj_sync.running) { pthread_mutex_unlock(&sj_sync_lock); return true; }
    if (is_auto && (sj_sync.cfg.mode == SL_SUB_SYNC_OFF || !sj_sync_power_ok_locked(true)))
    { pthread_mutex_unlock(&sj_sync_lock); return false; }
    if (sj_sync.has_thread)
    {
        pthread_t old = sj_sync.thread;
        sj_sync.has_thread = false;
        pthread_mutex_unlock(&sj_sync_lock);
        pthread_join(old, NULL);
        pthread_mutex_lock(&sj_sync_lock);
        if (sj_sync.running) { pthread_mutex_unlock(&sj_sync_lock); return true; }
    }
    sj_sync_stop_flag = false;
    sj_sync.auto_run = is_auto;
    sj_sync.running = true;
    sj_sync.st.running = true;
    sj_sync.st.stopping = false;
    sj_sync.auto_due_ms = 0;
    sj_sync.st.seq++;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 128 * 1024);
    bool ok = pthread_create(&sj_sync.thread, &a, sj_sync_worker, NULL) == 0;
    pthread_attr_destroy(&a);
    if (ok) sj_sync.has_thread = true;
    else { sj_sync.running = false; sj_sync.st.running = false; }
    pthread_mutex_unlock(&sj_sync_lock);
    return ok;
}
static void sj_sync_on_online(bool up, bool was)
{
    if (!up) { sl_sub_sync_stop(); return; }
    if (up && !was)
    {
        pthread_mutex_lock(&sj_sync_lock);
        sj_sync_cfg_load_locked();
        if (sj_sync.cfg.mode != SL_SUB_SYNC_OFF && !sj_sync.running)
            sj_sync.auto_due_ms = sj_ms() + 5000u;
        pthread_mutex_unlock(&sj_sync_lock);
    }
}
static void sj_sync_on_hold(bool hold)
{
    if (hold)
    {
        sl_sub_sync_stop();
        pthread_mutex_lock(&sj_sync_lock);
        bool has = sj_sync.has_thread;
        pthread_t th = sj_sync.thread;
        if (has) sj_sync.has_thread = false;
        pthread_mutex_unlock(&sj_sync_lock);
        if (has) pthread_join(th, NULL);
    }
}
static void sj_sync_tick(void)
{
    bool online = false, hold = false, have_srv = false;
    pthread_mutex_lock(&sj_lock);
    online = sj.online; hold = sj.hold;
    if (online && !hold) have_srv = sj_srv_find(0) != NULL;
    pthread_mutex_unlock(&sj_lock);
    if (!online || hold || !have_srv) return;

    bool should_start = false;
    uint32_t now = sj_ms();
    pthread_mutex_lock(&sj_sync_lock);
    sj_sync_cfg_load_locked();
    if (!sj_sync.running && sj_sync.cfg.mode != SL_SUB_SYNC_OFF && sj_sync_power_ok_locked(true))
    {
        if (sj_sync.auto_due_ms && (int32_t)(now - sj_sync.auto_due_ms) >= 0)
            should_start = true;
        else if (sj_sync.last_done_ms && (uint32_t)(now - sj_sync.last_done_ms) >= 1800000u)
            should_start = true;
    }
    pthread_mutex_unlock(&sj_sync_lock);
    if (should_start) sj_sync_start_internal(true);
}
static bool sj_sync_is_busy(void)
{
    return __atomic_load_n(&sj_sync.running, __ATOMIC_ACQUIRE);
}
void sl_sub_sync_cfg_get(struct sl_sub_sync_cfg *out)
{
    pthread_mutex_lock(&sj_sync_lock);
    sj_sync_cfg_load_locked();
    if (out) *out = sj_sync.cfg;
    pthread_mutex_unlock(&sj_sync_lock);
}
bool sl_sub_sync_cfg_set(const struct sl_sub_sync_cfg *cfg)
{
    if (!cfg) return false;
    struct sl_sub_sync_cfg clean;
    memset(&clean, 0, sizeof clean);
    clean.mode = (cfg->mode >= SL_SUB_SYNC_OFF && cfg->mode <= SL_SUB_SYNC_CHARGE) ? cfg->mode : SL_SUB_SYNC_OFF;
    clean.delete_missing = cfg->delete_missing;
    sj_sync_norm_dest(cfg->dest, clean.dest, sizeof clean.dest);
    sj_sync_norm_remote(cfg->remote, clean.remote, sizeof clean.remote);

    char buf[512];
    int n = snprintf(buf, sizeof buf, "mode=%d\ndelete=%d\ndest=%s\nremote=%s\n",
                     clean.mode, clean.delete_missing ? 1 : 0, clean.dest, clean.remote);
    if (n <= 0 || n >= (int)sizeof buf) return false;

    pthread_mutex_lock(&sj_lock);
    bool hold = sj.hold;
    pthread_mutex_unlock(&sj_lock);
    if (hold) return false;

    pj_mkdirs(SL_SUB_STATE);
    if (!pj_write(SJ_SYNC_CFG, buf, (size_t)n)) return false;

    pthread_mutex_lock(&sj_sync_lock);
    sj_sync.cfg = clean;
    sj_sync.cfg_read = true;
    if (clean.mode != SL_SUB_SYNC_OFF && !sj_sync.running)
        sj_sync.auto_due_ms = sj_ms() + 3000u;
    sj_sync.st.seq++;
    pthread_mutex_unlock(&sj_sync_lock);
    return true;
}
void sl_sub_sync_status(struct sl_sub_sync_status *out)
{
    pthread_mutex_lock(&sj_sync_lock);
    if (out) *out = sj_sync.st;
    pthread_mutex_unlock(&sj_sync_lock);
}
bool sl_sub_sync_start(void) { return sj_sync_start_internal(false); }
void sl_sub_sync_stop(void)
{
    sj_sync_stop_flag = true;
    pthread_mutex_lock(&sj_sync_lock);
    if (sj_sync.running && !sj_sync.st.stopping)
    {
        sj_sync.st.stopping = true;
        sj_sync.st.seq++;
    }
    pthread_mutex_unlock(&sj_sync_lock);
}
void sl_sub_sync_power(int battery_pct, bool charging)
{
    pthread_mutex_lock(&sj_sync_lock);
    bool was_chg = sj_sync.charging;
    sj_sync.battery_pct = battery_pct;
    sj_sync.charging = charging;
    sj_sync.power_known = true;
    if (charging && !was_chg && sj_sync.cfg_read &&
        sj_sync.cfg.mode != SL_SUB_SYNC_OFF && !sj_sync.running)
    {
        sj_sync.auto_due_ms = sj_ms() + 3000u;
    }
    pthread_mutex_unlock(&sj_sync_lock);
}
bool sl_sub_radio_meta_refresh(void)
{
    struct sj_job j;
    memset(&j, 0, sizeof j);
    j.kind = SL_SUB_JOB_RADIO_META;
    pthread_mutex_lock(&sj_lock);
    bool ok = sj.online && !sj.hold && sj_srv_find(0) != NULL && sj_job_add(&j);
    pthread_mutex_unlock(&sj_lock);
    return ok;
}
unsigned sl_sub_radio_meta_seq(void)
{
    pthread_mutex_lock(&sj_lock);
    unsigned s = sj.st.radio_meta_seq;
    pthread_mutex_unlock(&sj_lock);
    return s;
}

#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
void sl_sub_test_forget(void)
{
    sj_sync_on_hold(true);
    pthread_mutex_lock(&sj_sync_lock);
    sj_sync.cfg_read = false;
    sj_sync.auto_due_ms = sj_sync.last_done_ms = 0;
    memset(&sj_sync.st, 0, sizeof sj_sync.st);
    pthread_mutex_unlock(&sj_sync_lock);
    pthread_mutex_lock(&sj_lock);
    for (int tries = 0; sj.up && tries < 400; tries++)
    {
        sj.stop_job = true;
        pthread_cond_broadcast(&sj_cond);
        if (!sj.n_jobs && !sj.dl_on && !sj.n_q && !sj.n_art && !sj.n_scrob) break;
        pthread_mutex_unlock(&sj_lock);
        struct timespec ts = { 0, 20000000L };
        nanosleep(&ts, NULL);
        pthread_mutex_lock(&sj_lock);
    }
    sj_dl_end(true);
    for (int i = 0; i < sj.n_q; i++) sj_song_free(&sj.q[i].s);
    free(sj.q); sj.q = NULL; sj.n_q = sj.cap_q = 0; sj.q_read = false;
    for (int i = 0; i < sj.n_cache; i++) sj_song_free(&sj.cache[i]);
    free(sj.cache); sj.cache = NULL; sj.n_cache = sj.cap_cache = 0; sj.cache_read = false; sj.used_kb = 0; sj.cache_dirty = false;
    for (int i = 0; i < sj.n_pins; i++) free(sj.pins[i].ids);
    free(sj.pins); sj.pins = NULL; sj.n_pins = 0; sj.pins_read = false;
    free(sj.scrob); sj.scrob = NULL; sj.n_scrob = 0; sj.scrob_read = false; sj.scrob_retry_at = 0;
    for (int i = 0; i < SJ_ANSWERS; i++) if (sj.ans_ok[i]) { sl_sub_list_free(&sj.ans[i]); sj.ans_ok[i] = false; }
    memset(sj.srv, 0, sizeof sj.srv); sj.n_srv = 0; sj.srv_read = false; sj.active = 0;
    sj.prefs_read = false; sj.n_art = 0; sj.n_jobs = 0;
    sj.dl_fails = 0; sj.dl_retry_at = 0;
    sj.st.queued = 0; sj.st.scrobbles = 0;
    pthread_mutex_unlock(&sj_lock);
}
size_t sl_sub_test_static_bytes(void) { return sizeof sj; }
int sl_sub_test_parse(const char *json, size_t slice, int what, struct sl_sub_list *out)
{
    memset(out, 0, sizeof *out);
    out->what = what;
    struct sj_mem_sink *m = calloc(1, sizeof *m);
    if (!m) return -1;
    m->b.l = out;
    size_t n = strlen(json);
    for (size_t at = 0; at < n; at += slice) sj_feed(&m->j, &m->b, json + at, n - at < slice ? n - at : slice);
    if (m->j.in_lit) sj_lit_end(&m->j, &m->b);
    int r = !m->b.resp ? SL_SUB_E_NOTSUB : m->b.failed ? m->b.code : 0;
    free(m);
    return r;
}
int sl_sub_test_jf_parse(const char *json, size_t slice, int kind, struct sl_sub_list *out)
{
    memset(out, 0, sizeof *out);
    struct sj_jf_sink *m = calloc(1, sizeof *m);
    if (!m) return -1;
    m->b.l = out;
    m->b.mode = SJF_LIST;
    m->b.kind = kind;
    m->j.cb = &m->b;
    m->j.cb_open = sjf_open;
    m->j.cb_close = sjf_close;
    m->j.cb_value = sjf_value;
    size_t n = strlen(json);
    for (size_t at = 0; at < n; at += slice) sjf_sink(m, json + at, n - at < slice ? n - at : slice);
    if (m->j.in_lit) sj_lit_end(&m->j, NULL);
    int r = m->j.bad ? -1 : (int)m->b.total;
    free(m);
    return r;
}
#endif
