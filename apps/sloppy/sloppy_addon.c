/* Add-ons: reading, checking and installing packs. See sloppy_addon.h.
 * Plain POSIX plus the firmware's inflate. GPLv2+. */
#define _GNU_SOURCE 1
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
#include <unistd.h>
#include "inflate.h"
#include "sloppy_net.h"
#include "sloppy_addon.h"
#include "sloppy_addon_key.h"
#include "sloppy_ota.h"

void sl_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define AD_MAGIC "GBADDON1"
#define AD_HEAD 12                       /* the mark and the manifest's length */
#define AD_MAN_MAX (32 * 1024)
#define AD_BUF (16 * 1024)
#define AD_MARGIN (4ull << 20)           /* kept free on the card on top of what is written */
#define AD_GROW 200u                     /* a file grows by no more than this, past its first 64 KB */
#define AD_NEW ".new-"                   /* being unpacked */
#define AD_OLD ".old-"                   /* the one being replaced */
#define AD_GET ".get-pack"               /* coming down from a store */
#define AD_PIC ".get-picture"
#define ST_LIST_MAX (256 * 1024)         /* a store's list */
#define ST_PIC_MAX (1024 * 1024)

struct ad_file { char name[SL_ADDON_NAME + 1]; uint32_t size; uint8_t sha[32]; };
struct ad_man { struct sl_addon a; struct ad_file f[SL_ADDON_FILES]; };
struct st_item { struct sl_addon a; char file[SL_ADDON_NAME + 1], pic[SL_ADDON_NAME + 1]; uint8_t sha[32], psha[32]; };

static pthread_mutex_t ad_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ad_cond = PTHREAD_COND_INITIALIZER;
static struct {
    struct sl_addon_status st;
    volatile bool stop;
    bool hold, remove_after;
    bool net;                            /* the job waits on the network, the card left alone but for the file at fd */
    int fd;                              /* that file, -1 for none; USB mode takes it */
    char file[800];                      /* the pack to install, the picture to copy */
    char copied[80];
    /* the store: its list, where that is from (or is coming from), and what a job is about */
    char url[220];
    struct st_item *list;
    int n;
    struct st_item it;
} ad;
static const unsigned char ad_key_slot[32] = SL_ADDON_KEY;
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
const unsigned char *sl_addon_test_key;  /* the tests' own pair, never ours */
static const unsigned char *ad_key(void) { return SL_ADDON_KEY_SET && !sl_addon_test_key ? ad_key_slot : sl_addon_test_key; }
#else
static const unsigned char *ad_key(void) { return SL_ADDON_KEY_SET ? ad_key_slot : NULL; }
#endif
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
long long sl_addon_free_fake = -1;       /* the tests: a full card, a power cut after n steps */
int sl_addon_cut_after, sl_addon_steps;
static bool ad_step(void) { return sl_addon_cut_after && ++sl_addon_steps >= sl_addon_cut_after; }
#else
static bool ad_step(void) { return false; }
#endif

static const char *ad_root(void) { const char *r = sl_net_card_root(); return r ? r : ""; }
static void ad_dir(char *b, size_t n, const char *mark, const char *id) { snprintf(b, n, "%s" SL_ADDON_DIR "/%s%s", ad_root(), mark, id); }
static bool ad_stopping(void)
{
    pthread_mutex_lock(&ad_lock);
    bool s = ad.stop || ad.hold;
    pthread_mutex_unlock(&ad_lock);
    return s;
}

/* SHA-256 (FIPS 180-4): its own, so a player without OpenSSL installs packs too */
struct ad_sha { uint32_t h[8]; uint64_t n; uint8_t b[64]; };
static uint32_t rr(uint32_t x, int k) { return x >> k | x << (32 - k); }
static void ad_sha_block(uint32_t h[8], const uint8_t *p)
{
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t w[64], s[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (rr(w[i - 15], 7) ^ rr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rr(w[i - 2], 17) ^ rr(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(s, h, sizeof s);
    for (int i = 0; i < 64; i++)
    {
        uint32_t a = s[7] + (rr(s[4], 6) ^ rr(s[4], 11) ^ rr(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
        uint32_t b = (rr(s[0], 2) ^ rr(s[0], 13) ^ rr(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        memmove(s + 1, s, 7 * sizeof *s);
        s[4] += a;
        s[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h[i] += s[i];
}
static void ad_sha_begin(struct ad_sha *s)
{
    static const uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, h, sizeof h);
    s->n = 0;
}
static void ad_sha_add(struct ad_sha *s, const void *v, size_t n)
{
    const uint8_t *p = v;
    size_t at = s->n & 63;
    s->n += n;
    if (at)
    {
        size_t k = 64 - at < n ? 64 - at : n;
        memcpy(s->b + at, p, k);
        p += k; n -= k;
        if (at + k < 64) return;
        ad_sha_block(s->h, s->b);
    }
    for (; n >= 64; p += 64, n -= 64) ad_sha_block(s->h, p);
    memcpy(s->b, p, n);
}
static void ad_sha_end(struct ad_sha *s, uint8_t out[32])
{
    uint64_t bits = s->n * 8;
    uint8_t pad[72] = { 0x80 };
    size_t n = 64 - ((s->n + 8) & 63);
    for (int i = 0; i < 8; i++) pad[n + i] = (uint8_t)(bits >> (56 - 8 * i));
    ad_sha_add(s, pad, n + 8);
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i & 3)));
}

/* small things */
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static bool read_at(int fd, void *b, size_t n, off_t at)
{
    for (char *p = b; n; )
    {
        ssize_t r = pread(fd, p, n, at);
        if (r <= 0) return false;
        p += r; n -= (size_t)r; at += r;
    }
    return true;
}
static bool write_all(int fd, const void *b, size_t n)
{
    for (const char *p = b; n; )
    {
        ssize_t w = write(fd, p, n);
        if (w <= 0) return false;
        p += w; n -= (size_t)w;
    }
    return true;
}
static void sync_dir(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd >= 0) { fsync(fd); close(fd); }
}
static bool there(const char *p) { struct stat st; return !lstat(p, &st); }
/* an add-on's folder and the plain files in it, nothing deeper: it never has any */
static void ad_wipe(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char b[900];
    while ((e = readdir(d)))
    {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(b, sizeof b, "%s/%s", dir, e->d_name);
        unlink(b);
    }
    closedir(d);
    rmdir(dir);
}
int sl_ver_cmp(const char *a, const char *b)
{
    while (*a || *b)
    {
        char *ea, *eb;
        unsigned long x = strtoul(a, &ea, 10), y = strtoul(b, &eb, 10);
        if (x != y) return x < y ? -1 : 1;
        if ((ea == a && *a) || (eb == b && *b)) return 0;   /* no number there: nothing to go by */
        a = *ea == '.' ? ea + 1 : ea;
        b = *eb == '.' ? eb + 1 : eb;
    }
    return 0;
}
static bool ver_ok(const char *v)
{
    if (!*v || *v == '.') return false;
    for (const char *p = v; *p; p++) if (!isdigit((unsigned char)*p) && !(*p == '.' && p[1] && p[1] != '.')) return false;
    return true;
}
/* a folder's name: letters, digits, dots and hyphens, starting with a letter or digit */
static bool id_ok(const char *s)
{
    size_t n = strlen(s);
    if (n < 3 || n > 40 || !isalnum((unsigned char)s[0]) || !isalnum((unsigned char)s[n - 1])) return false;
    for (; *s; s++) if (!(*s >= 'a' && *s <= 'z') && !(*s >= '0' && *s <= '9') && *s != '-' && !(*s == '.' && s[1] != '.')) return false;
    return true;
}
/* a file's name: no folders, nothing hidden, an ending its kind of pack may have */
static bool name_ok(const char *s)
{
    size_t n = strlen(s);
    if (n < 5 || n > SL_ADDON_NAME || !isalnum((unsigned char)s[0]) || !isalnum((unsigned char)s[n - 1])) return false;
    for (const char *c = s; *c; c++) if (!isalnum((unsigned char)*c) && !strchr("._- ", *c)) return false;
    return strrchr(s, '.') != NULL;
}
static bool file_ok(const char *s, int kind)
{
    if (!name_ok(s) || !strcasecmp(s, "addon.json")) return false;
    const char *dot = strrchr(s, '.');
    if (kind == SL_ADDON_THEME && !strcmp(s, "theme.txt")) return true;
    if (kind == SL_ADDON_APP) { if (!strcmp(s, "main.lua")) return true; if (strncmp(s, "preview.", 8)) return false; }
    if (!strcasecmp(dot, ".gif")) return kind == SL_ADDON_STARTS;
    return !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg") || !strcasecmp(dot, ".png");
}
/* words from a stranger, to be shown: no control characters, none that turn the line's direction,
 * none from the private range our symbols live in, nothing cut in the middle of a letter */
static void plain(char *s)
{
    unsigned char *r = (unsigned char *)s, *w = r;
    while (*r)
    {
        int n = *r < 0x80 ? 1 : *r >= 0xc2 && *r < 0xe0 ? 2 : *r >= 0xe0 && *r < 0xf0 ? 3 : *r >= 0xf0 && *r < 0xf5 ? 4 : 0;
        uint32_t c = n == 1 ? *r : n ? *r & (0xff >> (n + 1)) : 0;
        bool ok = n > 0;
        for (int i = 1; ok && i < n; i++) { if ((r[i] & 0xc0) != 0x80) ok = false; else c = c << 6 | (r[i] & 63); }
        if (!ok) { r++; continue; }
        if ((n == 3 && c < 0x800) || (n == 4 && c < 0x10000)) { r += n; continue; }
        if (c == '\n' || c == '\t') { *w++ = ' '; r += n; continue; }
        if (c < 0x20 || (c >= 0x7f && c < 0xa0) || (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) ||
            (c >= 0x2060 && c <= 0x206f) || (c >= 0xe000 && c <= 0xf8ff) || c == 0xfeff || c >= 0xf0000) { r += n; continue; }
        memmove(w, r, (size_t)n);
        w += n; r += n;
    }
    *w = '\0';
}

/* the manifest */
struct js { const char *p, *e; bool bad; };
static bool js_is(struct js *j, char c)
{
    while (j->p < j->e && isspace((unsigned char)*j->p)) j->p++;
    if (j->p < j->e && *j->p == c) { j->p++; return true; }
    return false;
}
/* a string into out, cut at cap; NULL skips it */
static bool js_str(struct js *j, char *out, size_t cap)
{
    size_t n = 0;
    if (!js_is(j, '"')) return j->bad = true, false;
    while (j->p < j->e && *j->p != '"')
    {
        unsigned c = (unsigned char)*j->p++;
        char t[4];
        int k = 1;
        if (c < 0x20) return j->bad = true, false;
        t[0] = (char)c;
        if (c == '\\')
        {
            if (j->p >= j->e) break;
            char x = *j->p++;
            t[0] = x == 'n' ? '\n' : x == 't' ? '\t' : x == 'r' || x == 'b' || x == 'f' ? ' ' : x;
            if (x == 'u')
            {
                unsigned v = 0;
                for (int i = 0; i < 4; i++) { int h = j->p < j->e ? hexv(*j->p++) : -1; if (h < 0) return j->bad = true, false; v = v << 4 | (unsigned)h; }
                if (!v) return j->bad = true, false;
                if (v < 0x20 || (v >= 0xd800 && v < 0xe000)) continue;   /* written plainly, or left out */
                k = v < 0x80 ? 1 : v < 0x800 ? 2 : 3;
                t[0] = (char)(k == 1 ? v : k == 2 ? 0xc0 | v >> 6 : 0xe0 | v >> 12);
                t[1] = (char)(0x80 | (k == 2 ? v & 63 : v >> 6 & 63));
                t[2] = (char)(0x80 | (v & 63));
            }
        }
        if (out && n + (size_t)k < cap) { memcpy(out + n, t, (size_t)k); n += (size_t)k; }
    }
    if (out) out[n] = '\0';
    if (j->p >= j->e) return j->bad = true, false;
    j->p++;
    return true;
}
static bool js_u32(struct js *j, uint32_t *v)
{
    uint64_t x = 0;
    js_is(j, '\0');                      /* the spaces before it */
    if (j->p >= j->e || !isdigit((unsigned char)*j->p)) return j->bad = true, false;
    while (j->p < j->e && isdigit((unsigned char)*j->p)) if ((x = x * 10 + (uint64_t)(*j->p++ - '0')) > UINT32_MAX) return j->bad = true, false;
    *v = (uint32_t)x;
    return true;
}
static void js_skip(struct js *j, int depth)
{
    js_is(j, '\0');
    if (depth > 8 || j->p >= j->e) { j->bad = true; return; }
    char c = *j->p;
    if (c == '"') { js_str(j, NULL, 0); return; }
    if (c == '{' || c == '[')
    {
        char end = c == '{' ? '}' : ']';
        j->p++;
        if (js_is(j, end)) return;
        do
        {
            if (c == '{') { js_str(j, NULL, 0); if (!js_is(j, ':')) j->bad = true; }
            if (!j->bad) js_skip(j, depth + 1);
        } while (!j->bad && js_is(j, ','));
        if (!js_is(j, end)) j->bad = true;
        return;
    }
    const char *was = j->p;
    while (j->p < j->e && (isalnum((unsigned char)*j->p) || strchr("+-.", *j->p))) j->p++;
    if (j->p == was) j->bad = true;
}
static bool unhex32(const char *hex, uint8_t out[32])
{
    if (strlen(hex) != 64) return false;
    for (int i = 0; i < 32; i++)
    {
        int x = hexv(hex[2 * i]), y = hexv(hex[2 * i + 1]);
        if (x < 0 || y < 0) return false;
        out[i] = (uint8_t)(x << 4 | y);
    }
    return true;
}
/* a name, or nothing when it is longer than one may be */
static void js_name(struct js *j, char out[SL_ADDON_NAME + 1])
{
    char nm[SL_ADDON_NAME + 8];
    js_str(j, nm, sizeof nm);
    out[0] = '\0';
    if (!j->bad && strlen(nm) <= SL_ADDON_NAME) strcpy(out, nm);
}
/* the words a manifest and a store's list have in common; false: another key */
static bool js_addon(struct js *j, const char *key, struct sl_addon *a, char type[24])
{
    if (!strcmp(key, "id"))
    {
        char id[48];                     /* room to see one too long */
        js_str(j, id, sizeof id);
        if (!j->bad && id_ok(id)) strcpy(a->id, id);
    }
    else if (!strcmp(key, "type")) js_str(j, type, 24);
    else if (!strcmp(key, "name")) js_str(j, a->name, sizeof a->name);
    else if (!strcmp(key, "author")) js_str(j, a->author, sizeof a->author);
    else if (!strcmp(key, "version")) js_str(j, a->version, sizeof a->version);
    else if (!strcmp(key, "about")) js_str(j, a->about, sizeof a->about);
    else if (!strcmp(key, "permissions"))
    {
        static const char *const may[] = { "music-read", "music-control", "library", "notify" };   /* SL_MAY_*, in order */
        if (!js_is(j, '[')) { j->bad = true; return true; }
        if (js_is(j, ']')) return true;
        do
        {
            char s[24];
            unsigned k = 0;
            js_str(j, s, sizeof s);
            while (k < 4 && strcmp(s, may[k])) k++;
            a->may |= 1u << k;           /* the fifth: one to come, which ad_made turns away */
        } while (!j->bad && js_is(j, ','));
        if (!js_is(j, ']')) j->bad = true;
    }
    else return false;
    return true;
}
/* what they make: 0, or what is wrong */
static int ad_made(struct sl_addon *a, const char *type)
{
    static const char *const kinds[SL_ADDON_KINDS] = { "theme", "wallpapers", "start-pictures",
#if SL_APPS
        "app",
#endif
    };
    plain(a->name); plain(a->author); plain(a->about);
    if (!id_ok(a->id) || !a->name[strspn(a->name, " ")] || !ver_ok(a->version)) return SL_ADDON_E_NOTONE;
    for (a->kind = 0; a->kind < SL_ADDON_KINDS; a->kind++) if (!strcmp(type, kinds[a->kind])) return a->kind == SL_ADDON_APP ? a->may >> 4 ? SL_ADDON_E_KIND : SL_ADDON_OK : a->may ? SL_ADDON_E_FILES : SL_ADDON_OK;
    return SL_ADDON_E_KIND;
}
static int man_read(const char *b, size_t n, struct ad_man *m)
{
    struct js j = { b, b + n, false };
    char key[24], type[24] = "";
    bool files = false;
    uint64_t sum = 0;
    int why = SL_ADDON_OK;
    memset(m, 0, sizeof *m);
    if (!js_is(&j, '{')) return SL_ADDON_E_NOTONE;
    do
    {
        if (!js_str(&j, key, sizeof key) || !js_is(&j, ':')) return SL_ADDON_E_NOTONE;
        if (js_addon(&j, key, &m->a, type)) continue;
        if (!strcmp(key, "files") && !files)
        {
            files = true;
            if (!js_is(&j, '[')) return SL_ADDON_E_NOTONE;
            do
            {
                struct ad_file f = { .size = 0 };
                char hex[72] = "";
                bool sized = false;
                if (!js_is(&j, '{')) return SL_ADDON_E_NOTONE;
                do
                {
                    if (!js_str(&j, key, sizeof key) || !js_is(&j, ':')) return SL_ADDON_E_NOTONE;
                    if (!strcmp(key, "name")) js_name(&j, f.name);
                    else if (!strcmp(key, "size")) sized = js_u32(&j, &f.size);
                    else if (!strcmp(key, "sha256")) js_str(&j, hex, sizeof hex);
                    else js_skip(&j, 1);
                } while (!j.bad && js_is(&j, ','));
                if (j.bad || !js_is(&j, '}')) return SL_ADDON_E_NOTONE;
                if (!sized || !unhex32(hex, f.sha) || !f.size || f.size > SL_ADDON_FILE_CAP || (sum += f.size) > SL_ADDON_PACK_CAP ||
                    m->a.files == SL_ADDON_FILES) why = SL_ADDON_E_FILES;
                for (int i = 0; i < m->a.files; i++) if (!strcasecmp(m->f[i].name, f.name)) why = SL_ADDON_E_FILES;   /* one file to the card */
                if (!why) m->f[m->a.files++] = f;
            } while (js_is(&j, ','));
            if (!js_is(&j, ']')) return SL_ADDON_E_NOTONE;
        }
        else js_skip(&j, 0);
    } while (!j.bad && js_is(&j, ','));
    if (j.bad || !js_is(&j, '}')) return SL_ADDON_E_NOTONE;
    int made = ad_made(&m->a, type);
    if (made) return made;
    if (why || !m->a.files) return SL_ADDON_E_FILES;
    bool core = false;                   /* what makes it that kind of pack: a theme, or a picture that isn't its preview */
    for (int i = 0; i < m->a.files; i++)
    {
        if (!file_ok(m->f[i].name, m->a.kind)) return SL_ADDON_E_FILES;
        if (m->a.kind == SL_ADDON_THEME ? !strcmp(m->f[i].name, "theme.txt") : m->a.kind == SL_ADDON_APP ? !strcmp(m->f[i].name, "main.lua") : strncasecmp(m->f[i].name, "preview.", 8) != 0) core = true;
        if (!strcmp(m->f[i].name, "theme.txt") && m->f[i].size > 4096) return SL_ADDON_E_FILES;
        if (!strcmp(m->f[i].name, "main.lua") && m->f[i].size > SL_SCRIPT_SRC) return SL_ADDON_E_FILES;
    }
    m->a.size = (uint32_t)sum;
    return core ? SL_ADDON_OK : SL_ADDON_E_FILES;
}

/* the pack */
struct ad_zent { char name[SL_ADDON_NAME + 1]; uint32_t csize, usize, at, method; };
struct ad_pack { int fd; off_t zip, zlen; char *man; uint32_t mlen; struct ad_zent *z; int nz; };
static void pack_close(struct ad_pack *p)
{
    if (p->fd >= 0) close(p->fd);
    free(p->man);
    free(p->z);
    memset(p, 0, sizeof *p);
    p->fd = -1;
}
static int pack_open(struct ad_pack *p, const char *file, struct ad_man *m)
{
    uint8_t h[AD_HEAD];
    struct stat st;
    memset(p, 0, sizeof *p);
    p->fd = open(file, O_RDONLY);
    if (p->fd < 0) return SL_ADDON_E_CARD;
    if (fstat(p->fd, &st) || !S_ISREG(st.st_mode) || !read_at(p->fd, h, sizeof h, 0) || memcmp(h, AD_MAGIC, 8)) return SL_ADDON_E_NOTONE;
    p->mlen = le32(h + 8);
    if (!p->mlen || p->mlen > AD_MAN_MAX) return SL_ADDON_E_NOTONE;
    if (st.st_size > (off_t)SL_ADDON_PACK_CAP) return SL_ADDON_E_FILES;
    p->zip = AD_HEAD + (off_t)p->mlen;
    p->zlen = st.st_size - p->zip;
    if (p->zlen < 22) return SL_ADDON_E_DAMAGED;
    if (!(p->man = malloc(p->mlen))) return SL_ADDON_E_CARD;
    if (!read_at(p->fd, p->man, p->mlen, AD_HEAD)) return SL_ADDON_E_DAMAGED;
    return man_read(p->man, p->mlen, m);
}
/* the zip's list of files: exactly the manifest's, no more. No comment at its end, no folders,
 * nothing encrypted: make-addon.py writes it so */
static int pack_zip(struct ad_pack *p, const struct ad_man *m)
{
    uint8_t t[22], c[46];
    if (!read_at(p->fd, t, sizeof t, p->zip + p->zlen - 22) || le32(t) != 0x06054b50) return SL_ADDON_E_DAMAGED;
    uint32_t n = le16(t + 10), len = le32(t + 12), at = le32(t + 16);
    if (n != (uint32_t)m->a.files || (uint64_t)at + len > (uint64_t)p->zlen - 22) return SL_ADDON_E_DAMAGED;
    if (!(p->z = calloc(n, sizeof *p->z))) return SL_ADDON_E_CARD;
    for (uint32_t q = 0; p->nz < (int)n; )
    {
        struct ad_zent *e = &p->z[p->nz];
        if (q + 46 > len || !read_at(p->fd, c, sizeof c, p->zip + at + q) || le32(c) != 0x02014b50) return SL_ADDON_E_DAMAGED;
        uint32_t nl = le16(c + 28);
        if ((le16(c + 8) & 1) || !nl || nl > SL_ADDON_NAME || q + 46 + nl > len ||
            !read_at(p->fd, e->name, nl, p->zip + at + q + 46)) return SL_ADDON_E_DAMAGED;
        e->method = le16(c + 10); e->csize = le32(c + 20); e->usize = le32(c + 24); e->at = le32(c + 42);
        if (e->method != 0 && e->method != 8) return SL_ADDON_E_DAMAGED;
        if (e->usize > 65536u && (e->usize - 65536u) / AD_GROW > e->csize) return SL_ADDON_E_DAMAGED;
        p->nz++;
        q += 46 + nl + le16(c + 30) + le16(c + 32);
    }
    for (int i = 0; i < m->a.files; i++)
    {
        int k = 0;
        while (k < p->nz && strcmp(p->z[k].name, m->f[i].name)) k++;
        if (k == p->nz || p->z[k].usize != m->f[i].size) return SL_ADDON_E_DAMAGED;
    }
    return SL_ADDON_OK;
}
struct ad_in { int fd; off_t at; uint32_t left, pad; bool stop; };
struct ad_out { int fd; struct ad_sha h; uint32_t n, cap; bool bad, over, full; };
static uint32_t ad_in_cb(void *b, uint32_t size, void *ctx)
{
    struct ad_in *r = ctx;
    if (!r->left)                        /* past its end: a few zeros, as inflate takes in a whole code's width */
    {
        uint32_t n = r->pad < size ? r->pad : size;
        memset(b, 0, n);
        r->pad -= n;
        return n;
    }
    if (ad_stopping()) { r->stop = true; return 0; }
    uint32_t n = r->left < size ? r->left : size;
    ssize_t g = pread(r->fd, b, n, r->at);
    if (g <= 0) return 0;
    r->at += g; r->left -= (uint32_t)g;
    return (uint32_t)g;
}
static uint32_t ad_out_cb(const void *b, uint32_t size, void *ctx)
{
    struct ad_out *w = ctx;
    if (size > w->cap - w->n) { w->over = true; return 0; }
    errno = 0;
    if (!write_all(w->fd, b, size)) { w->bad = true; w->full = errno == ENOSPC; return 0; }
    ad_sha_add(&w->h, b, size);
    w->n += size;
    pthread_mutex_lock(&ad_lock);
    ad.st.done += size;
    ad.st.seq++;
    pthread_mutex_unlock(&ad_lock);
    return size;
}
static int pack_file(struct ad_pack *p, const struct ad_file *f, const char *dir, char *buf, void *inf)
{
    uint8_t lh[30], sha[32];
    char path[800];
    struct ad_zent *e = p->z;
    while (strcmp(e->name, f->name)) e++;        /* there: pack_zip looked */
    if ((uint64_t)e->at + 30 > (uint64_t)p->zlen || !read_at(p->fd, lh, 30, p->zip + e->at) || le32(lh) != 0x04034b50) return SL_ADDON_E_DAMAGED;
    uint64_t at = (uint64_t)e->at + 30 + le16(lh + 26) + le16(lh + 28);
    if (at + e->csize > (uint64_t)p->zlen) return SL_ADDON_E_DAMAGED;
    snprintf(path, sizeof path, "%s/%s", dir, f->name);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return errno == ENOSPC ? SL_ADDON_E_SPACE : SL_ADDON_E_CARD;
    struct ad_in r = { p->fd, p->zip + (off_t)at, e->csize, 0, false };
    struct ad_out w = { .fd = fd, .cap = f->size };
    ad_sha_begin(&w.h);
    int rc = 0;
    if (e->method == 0) { for (uint32_t g; (g = ad_in_cb(buf, AD_BUF, &r)) > 0; ) if (ad_out_cb(buf, g, &w) != g) break; }
    else { r.pad = 4; rc = inflate(inf, INFLATE_RAW, ad_in_cb, &r, ad_out_cb, &w); }
    ad_sha_end(&w.h, sha);
    int why = r.stop ? SL_ADDON_E_STOPPED : w.full ? SL_ADDON_E_SPACE : w.bad ? SL_ADDON_E_CARD
            : w.over || rc || w.n != f->size || memcmp(sha, f->sha, 32) ? SL_ADDON_E_DAMAGED : SL_ADDON_OK;
    if (fsync(fd) && !why) why = errno == ENOSPC ? SL_ADDON_E_SPACE : SL_ADDON_E_CARD;
    if (close(fd) && !why) why = SL_ADDON_E_CARD;
    return why;
}
static int ad_count(void)
{
    char dir[600];
    ad_dir(dir, sizeof dir, "", "");
    DIR *d = opendir(dir);
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d))) if (id_ok(e->d_name)) n++;
    if (d) closedir(d);
    return n;
}
static void ad_folders(void)
{
    static const char *const up[] = { SL_RB_DIR, SL_RB_DIR "/gabagool", SL_ADDON_DIR };
    char b[600];
    for (int i = 0; i < 3; i++) { snprintf(b, sizeof b, "%s%s", ad_root(), up[i]); mkdir(b, 0777); }
}
/* free on the card, less what the ends of so many files waste: each takes whole clusters, and those are
 * up to 128 KB or more */
static uint64_t ad_room(int files)
{
#if defined(SIMULATOR) || defined(SLOPPY_NET_TEST)
    if (sl_addon_free_fake >= 0) return (uint64_t)sl_addon_free_fake;
#endif
    struct statvfs v;
    char b[600];
    snprintf(b, sizeof b, "%s" SL_ADDON_DIR, ad_root());
    if (statvfs(b, &v)) return 0;
    uint64_t room = (uint64_t)v.f_bavail * v.f_frsize, ends = (uint64_t)files * v.f_frsize;
    return room > ends ? room - ends : 0;
}
static int ad_install(const char *file)
{
    struct ad_pack p = { .fd = -1 };
    struct ad_man *m = malloc(sizeof *m);
    char new[700], old[700], dir[700], top[600], path[800];
    if (!m) return SL_ADDON_E_CARD;
    int why = pack_open(&p, file, m);
    if (!why) why = pack_zip(&p, m);
    if (why) { pack_close(&p); free(m); return why; }
    ad_dir(new, sizeof new, AD_NEW, m->a.id);
    ad_dir(old, sizeof old, AD_OLD, m->a.id);
    ad_dir(dir, sizeof dir, "", m->a.id);
    pthread_mutex_lock(&ad_lock);
    ad.st.total = m->a.size;
    strcpy(ad.st.id, m->a.id);
    ad.st.seq++;
    pthread_mutex_unlock(&ad_lock);
    ad_folders();
    snprintf(top, sizeof top, "%s" SL_ADDON_DIR, ad_root());
    if (ad_room(m->a.files + 2) < m->a.size + AD_MARGIN) why = SL_ADDON_E_SPACE;
    else if (!there(dir) && ad_count() >= SL_ADDON_MAX) why = SL_ADDON_E_MANY;
    ad_wipe(new);
    if (!why && mkdir(new, 0777)) why = SL_ADDON_E_CARD;
    char *buf = malloc(AD_BUF);
    void *inf = inflate_align <= 8 ? malloc(inflate_size) : NULL;
    if (!why && (!buf || !inf)) why = SL_ADDON_E_CARD;
    for (int i = 0; !why && i < m->a.files; i++) why = pack_file(&p, &m->f[i], new, buf, inf);
    free(buf);
    free(inf);
    if (!why)                            /* the manifest last: a folder without one is not an add-on */
    {
        snprintf(path, sizeof path, "%s/addon.json", new);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        bool ok = fd >= 0 && write_all(fd, p.man, p.mlen) && !fsync(fd);
        if (fd >= 0 && close(fd)) ok = false;
        if (!ok) why = SL_ADDON_E_CARD;
    }
    if (!why && ad_stopping()) why = SL_ADDON_E_STOPPED;
    if (why) ad_wipe(new);
    else
    {   /* the old one aside, the new one in its place; sl_addon_boot finishes this after a power cut */
        sync_dir(new);
        ad_wipe(old);
        if (ad_step()) goto out;
        if (there(dir) && rename(dir, old)) why = SL_ADDON_E_CARD;
        if (ad_step()) goto out;
        if (!why && rename(new, dir)) { why = SL_ADDON_E_CARD; rename(old, dir); }
        if (ad_step()) goto out;
        ad_wipe(why ? new : old);
        sync_dir(top);
    }
    sl_log("add-ons: %s %s: %d", m->a.id, m->a.version, why);
out:
    pack_close(&p);
    free(m);
    return why;
}

/* the store */
bool sl_store_ours_open(void) { return ad_key() != NULL; }
bool sl_store_url_ok(const char *url)
{
    size_t n = strlen(url);
    if (n < 12 || n > 200 || strncmp(url, "https://", 8)) return false;
    const char *h = url + 8, *e = h + strcspn(h, "/");
    if (e == h || *h == '.' || *h == '-') return false;
    for (const char *c = h; c < e; c++) if (!isalnum((unsigned char)*c) && !strchr(".-:", *c)) return false;
    for (const char *c = e; *c; c++) if (!isalnum((unsigned char)*c) && !strchr("/._~%-", *c)) return false;
    return !strstr(e, "..");
}
struct st_sink { struct ad_sha h; char *b; int fd; uint32_t n, cap, synced; bool over, bad; };
static bool st_sink_cb(void *ctx, const char *d, size_t n)
{
    struct st_sink *k = ctx;
    if (n > k->cap - k->n) { k->over = true; return false; }     /* counted as it comes, whatever the server says */
    if (k->b) memcpy(k->b + k->n, d, n);
    else
    {
        pthread_mutex_lock(&ad_lock);
        bool gone = ad.stop || ad.hold || ad.fd < 0;
        if (!gone) ad.net = false;       /* USB mode waits for this piece */
        pthread_mutex_unlock(&ad_lock);
        if (gone) return false;
        bool ok = write_all(k->fd, d, n);
        if (ok && k->n + (uint32_t)n - k->synced >= (256u << 10))
        {
            k->synced = k->n + (uint32_t)n;
            (void)fdatasync(k->fd);
#ifdef __linux__
            (void)posix_fadvise(k->fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
        }
        pthread_mutex_lock(&ad_lock);
        ad.net = true;
        pthread_cond_broadcast(&ad_cond);
        pthread_mutex_unlock(&ad_lock);
        if (!ok) { k->bad = true; return false; }
    }
    ad_sha_add(&k->h, d, n);
    k->n += (uint32_t)n;
    pthread_mutex_lock(&ad_lock);
    ad.st.done = k->n;
    ad.st.seq++;
    pthread_mutex_unlock(&ad_lock);
    return true;
}
/* a file beside the list, into b or the file open at *fd, no more than cap. *fd is -1 after when USB mode
 * took the file: closed and gone, and the card no longer ours */
static int st_fetch(const char *name, char *b, int *fd, uint32_t cap, uint32_t *got, uint8_t sha[32])
{
    char url[500];
    int n = snprintf(url, sizeof url, "%s", ad.url);
    for (const char *c = name; *c; c++) n += snprintf(url + n, sizeof url - (size_t)n, *c == ' ' ? "%%20" : "%c", *c);
    if (!sl_net_tls_checked()) return SL_ADDON_E_TLS;
    struct st_sink k = { .b = b, .fd = fd ? *fd : -1, .cap = cap };
    ad_sha_begin(&k.h);
    struct sl_net_req r;
    memset(&r, 0, sizeof r);
    r.method = "GET"; r.url = url; r.ua = "GabagoolOS/" SL_VERSION; r.timeout_ms = 20000; r.stop = &ad.stop;
    r.sink = st_sink_cb; r.ctx = &k;
    r.any_host = r.public_only = r.https_only = true;
    pthread_mutex_lock(&ad_lock);
    bool go = !ad.stop && !ad.hold;
    ad.net = go;
    ad.fd = k.fd;
    pthread_cond_broadcast(&ad_cond);
    pthread_mutex_unlock(&ad_lock);
    int status = go ? sl_net_http_req(&r) : -1;
    pthread_mutex_lock(&ad_lock);
    ad.net = false;
    if (fd) *fd = ad.fd;
    pthread_mutex_unlock(&ad_lock);
    if (sha) ad_sha_end(&k.h, sha);
    *got = k.n;
    if (ad_stopping()) return SL_ADDON_E_STOPPED;
    if (k.bad) return SL_ADDON_E_CARD;
    if (k.over) return SL_ADDON_E_LIST;
    if (status != 200) { sl_log("add-ons: the answer was %d", status); return SL_ADDON_E_NET; }
    return SL_ADDON_OK;
}
/* the list: {"addons":[{a manifest's words, "file", "size", "sha256", "preview", "preview_sha256"}, ...]}.
 * One that makes no sense, or of a kind to come, is left out; the others stay */
static int st_read(const char *b, size_t n, struct st_item **out, int *count)
{
    struct js j = { b, b + n, false };
    char key[24];
    struct st_item *list = NULL;
    int have = 0;
    bool any = false;
    if (!js_is(&j, '{')) return SL_ADDON_E_LIST;
    do
    {
        if (!js_str(&j, key, sizeof key) || !js_is(&j, ':')) break;
        if (strcmp(key, "addons") || any || !js_is(&j, '[')) { js_skip(&j, 0); continue; }
        any = true;
        if (js_is(&j, ']')) continue;
        do
        {
            struct st_item it;
            char type[24] = "", hex[72] = "", phex[72] = "";
            memset(&it, 0, sizeof it);
            if (!js_is(&j, '{')) { j.bad = true; break; }
            do
            {
                if (!js_str(&j, key, sizeof key) || !js_is(&j, ':')) { j.bad = true; break; }
                if (js_addon(&j, key, &it.a, type)) continue;
                if (!strcmp(key, "file")) js_name(&j, it.file);
                else if (!strcmp(key, "preview")) js_name(&j, it.pic);
                else if (!strcmp(key, "size")) js_u32(&j, &it.a.size);
                else if (!strcmp(key, "sha256")) js_str(&j, hex, sizeof hex);
                else if (!strcmp(key, "preview_sha256")) js_str(&j, phex, sizeof phex);
                else js_skip(&j, 1);
            } while (!j.bad && js_is(&j, ','));
            if (j.bad || !js_is(&j, '}')) { j.bad = true; break; }
            const char *dot = strrchr(it.file, '.');
            bool ok = !ad_made(&it.a, type) && name_ok(it.file) && !strcasecmp(dot, SL_ADDON_EXT) &&
                      it.a.size && it.a.size <= SL_ADDON_PACK_CAP && unhex32(hex, it.sha) && have < SL_STORE_MAX;
            for (int i = 0; ok && i < have; i++) if (!strcmp(list[i].a.id, it.a.id)) ok = false;
            if (!ok) continue;
            if (it.pic[0] && (!file_ok(it.pic, SL_ADDON_WALLS) || !unhex32(phex, it.psha))) it.pic[0] = '\0';
            if (have % 16 == 0)
            {
                struct st_item *more = realloc(list, (size_t)(have + 16) * sizeof *list);
                if (!more) { free(list); return SL_ADDON_E_CARD; }
                list = more;
            }
            list[have++] = it;
        } while (js_is(&j, ','));
        if (j.bad || !js_is(&j, ']')) { j.bad = true; break; }
    } while (!j.bad && js_is(&j, ','));
    if (j.bad || !js_is(&j, '}') || !any) { free(list); return SL_ADDON_E_LIST; }
    *out = list;
    *count = have;
    return SL_ADDON_OK;
}
static int st_list(void)
{
    bool ours = !strcmp(ad.url, SL_STORE_URL);
    if (ours && !ad_key()) return SL_ADDON_E_LATER;
    char *b = malloc(ST_LIST_MAX);
    if (!b) return SL_ADDON_E_CARD;
    uint32_t n = 0, sn = 0;
    char sig[64];
    struct st_item *list = NULL;
    int count = 0, why = st_fetch("index.json", b, NULL, ST_LIST_MAX, &n, NULL);
    if (!why && ours)
    {
        why = st_fetch("index.json.sig", sig, NULL, sizeof sig, &sn, NULL);
        if (why == SL_ADDON_E_LIST || (!why && (sn != 64 || !sl_ota_signed(ad_key(), (const unsigned char *)sig, b, n)))) why = SL_ADDON_E_SIGN;
    }
    if (!why) why = st_read(b, n, &list, &count);
    free(b);
    sl_log("add-ons: a list of %d: %d", count, why);
    pthread_mutex_lock(&ad_lock);
    if (ad.stop) { free(list); list = NULL; count = 0; }        /* its page is gone */
    free(ad.list);
    ad.list = list;
    ad.n = count;
    pthread_mutex_unlock(&ad_lock);
    return why;
}
/* a file of the store's into the add-ons folder under a name of ours, its hash the list's */
static int st_file(const char *name, const char *as, uint32_t cap, uint32_t size, const uint8_t want[32], char *path, size_t pn)
{
    uint8_t sha[32];
    uint32_t got = 0;
    ad_folders();
    snprintf(path, pn, "%s" SL_ADDON_DIR "/%s", ad_root(), as);
    if (ad_room(1) < (uint64_t)cap + AD_MARGIN) return SL_ADDON_E_SPACE;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return SL_ADDON_E_CARD;
    int why = st_fetch(name, NULL, &fd, cap, &got, sha);
    if (fd < 0) return SL_ADDON_E_STOPPED;
    if (close(fd) && !why) why = SL_ADDON_E_CARD;
    if (why == SL_ADDON_E_LIST || (!why && ((size && got != size) || memcmp(sha, want, 32)))) why = SL_ADDON_E_DAMAGED;
    if (why) unlink(path);
    return why;
}
static int st_get(void)
{
    char path[720];
    struct sl_addon a;
    int why = st_file(ad.it.file, AD_GET, ad.it.a.size, ad.it.a.size, ad.it.sha, path, sizeof path);
    if (why) return why;
    why = sl_addon_peek(path, &a);
    /* the pack is the one the list spoke of */
    if (!why && (strcmp(a.id, ad.it.a.id) || a.kind != ad.it.a.kind || a.may != ad.it.a.may || strcmp(a.version, ad.it.a.version))) why = SL_ADDON_E_DAMAGED;
    if (!why)
    {
        pthread_mutex_lock(&ad_lock);
        ad.st.done = 0;
        pthread_mutex_unlock(&ad_lock);
        why = ad_install(path);
    }
    unlink(path);
    return why;
}
static int st_picture(void)
{
    char path[720];
    if (!ad.it.pic[0]) return SL_ADDON_E_NET;
    return st_file(ad.it.pic, AD_PIC, ST_PIC_MAX, 0, ad.it.psha, path, sizeof path);
}
static bool ad_hash(const char *path, char *buf, uint8_t sha[32])
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    struct ad_sha h;
    ad_sha_begin(&h);
    ssize_t n;
    while ((n = read(fd, buf, AD_BUF)) > 0) ad_sha_add(&h, buf, (size_t)n);
    close(fd);
    ad_sha_end(&h, sha);
    return n == 0;
}
/* ad.file into your picture folder; ad.copied: its name there */
static int ad_copy(void)
{
    char to[800], tmp[800], dir[600];
    uint8_t a[32], b[32];
    const char *name = strrchr(ad.file, '/') + 1;
    char *buf = malloc(AD_BUF);
    int why = buf && ad_hash(ad.file, buf, a) ? SL_ADDON_OK : SL_ADDON_E_CARD;
    snprintf(dir, sizeof dir, "%s/" SL_PIC_FOLDER, ad_root());
    mkdir(dir, 0777);
    snprintf(tmp, sizeof tmp, "%s/.new-picture", dir);
    for (int i = 1; !why; i++)
    {
        if (i == 1) snprintf(ad.copied, sizeof ad.copied, "%s", name);
        else snprintf(ad.copied, sizeof ad.copied, "%d %s", i, name);
        snprintf(to, sizeof to, "%s/%s", dir, ad.copied);
        if (there(to))
        {
            if (ad_hash(to, buf, b) && !memcmp(a, b, 32)) break;       /* there already */
            if (i == 99) why = SL_ADDON_E_CARD;
            continue;
        }
        if (ad_room(1) < SL_ADDON_FILE_CAP + AD_MARGIN) { why = SL_ADDON_E_SPACE; break; }
        int in = open(ad.file, O_RDONLY), out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        ssize_t n = -1;
        while (in >= 0 && out >= 0 && !ad_stopping() && (n = read(in, buf, AD_BUF)) > 0) if (!write_all(out, buf, (size_t)n)) { n = -1; break; }
        if (in >= 0) close(in);
        if (out >= 0) { if (fsync(out)) n = -1; if (close(out)) n = -1; }
        if (n || rename(tmp, to)) { unlink(tmp); why = ad_stopping() ? SL_ADDON_E_STOPPED : SL_ADDON_E_CARD; }
        break;
    }
    free(buf);
    return why;
}
static void *ad_job(void *arg)
{
    (void)arg;
#if defined(FIIO_M6_LINUX) && !defined(SIMULATOR)
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#ifdef SYS_ioprio_set
    (void)syscall(SYS_ioprio_set, 1, 0, (3 << 13)); /* IOPRIO_CLASS_IDLE for CFQ */
#endif
#endif
    int why = SL_ADDON_OK;
    if (ad.st.job == SL_ADDON_JOB_LIST) why = st_list();
    else if (ad.st.job == SL_ADDON_JOB_GET) why = st_get();
    else if (ad.st.job == SL_ADDON_JOB_PICTURE) why = st_picture();
    else if (ad.st.job == SL_ADDON_JOB_COPY) why = ad_copy();
    else if (ad.st.job == SL_ADDON_JOB_REMOVE)
    {   /* out of its place first: half gone, it is no add-on any more */
        char dir[700], old[700];
        ad_dir(dir, sizeof dir, "", ad.st.id);
        ad_dir(old, sizeof old, AD_NEW "gone-", ad.st.id);   /* as a half unpacked one: the next start finishes it */
        ad_wipe(old);
        if (rename(dir, old)) why = SL_ADDON_E_CARD;
        else ad_wipe(old);
        sl_log("add-ons: %s removed: %d", ad.st.id, why);
    }
    else
    {
        why = ad_install(ad.file);
        if (!why && ad.remove_after) unlink(ad.file);
    }
    pthread_mutex_lock(&ad_lock);
    ad.st.busy = false;
    ad.st.why = why;
    ad.st.seq++;
    pthread_cond_broadcast(&ad_cond);
    pthread_mutex_unlock(&ad_lock);
    return NULL;
}
static bool ad_start(int job, const char *what, bool remove_after, const struct st_item *it)
{
    pthread_t th;
    pthread_attr_t a;
    pthread_mutex_lock(&ad_lock);
    bool ok = !ad.st.busy && !ad.hold && !pthread_attr_init(&a);
    if (ok)
    {
        ad.st.job = job;
        if (it) ad.it = *it;
        if (job == SL_ADDON_JOB_LIST)    /* the list in hand is always ad.url's: the one before goes now */
        {
            snprintf(ad.url, sizeof ad.url, "%s", what);
            free(ad.list);
            ad.list = NULL;
            ad.n = 0;
        }
        ad.remove_after = remove_after;
        ad.stop = false;
        ad.st.done = 0;
        ad.st.total = job == SL_ADDON_JOB_GET ? it->a.size : 0;
        ad.st.why = SL_ADDON_OK;
        snprintf(ad.file, sizeof ad.file, "%s", job == SL_ADDON_JOB_INSTALL || job == SL_ADDON_JOB_COPY ? what : "");
        snprintf(ad.st.id, sizeof ad.st.id, "%s", job == SL_ADDON_JOB_REMOVE ? what : it ? it->a.id : "");
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&a, 128 * 1024);
        ad.st.busy = ok = pthread_create(&th, &a, ad_job, NULL) == 0;
        pthread_attr_destroy(&a);
        ad.st.seq++;
    }
    pthread_mutex_unlock(&ad_lock);
    return ok;
}
bool sl_addon_install(const char *file, bool remove_after) { return ad_start(SL_ADDON_JOB_INSTALL, file, remove_after, NULL); }
bool sl_addon_remove(const char *id) { return id_ok(id) && ad_start(SL_ADDON_JOB_REMOVE, id, false, NULL); }
static bool st_url(const char *url, char *u, size_t cap)
{
    if (!url) url = SL_STORE_URL;
    if (!sl_store_url_ok(url)) return false;
    size_t n = strlen(url);
    if (n > 11 && !strcmp(url + n - 11, "/index.json")) n -= 10;
    snprintf(u, cap, "%.*s%s", (int)n, url, url[n - 1] == '/' ? "" : "/");
    return true;
}
bool sl_store_holds(const char *url)
{
    char u[220];
    if (!st_url(url, u, sizeof u)) return false;
    pthread_mutex_lock(&ad_lock);
    bool is = ad.n > 0 && !strcmp(ad.url, u);
    pthread_mutex_unlock(&ad_lock);
    return is;
}
bool sl_store_open(const char *url)
{
    char u[220];
    return st_url(url, u, sizeof u) && ad_start(SL_ADDON_JOB_LIST, u, false, NULL);
}
int sl_store_count(void)
{
    pthread_mutex_lock(&ad_lock);
    int n = ad.n;
    pthread_mutex_unlock(&ad_lock);
    return n;
}
static bool st_at(int k, struct st_item *it)
{
    pthread_mutex_lock(&ad_lock);
    bool ok = k >= 0 && k < ad.n;
    if (ok) *it = ad.list[k];
    pthread_mutex_unlock(&ad_lock);
    return ok;
}
bool sl_store_item(int k, struct sl_addon *a)
{
    struct st_item it;
    if (!st_at(k, &it)) return false;
    *a = it.a;
    a->pic = it.pic[0] != '\0';
    return true;
}
bool sl_store_get(int k) { struct st_item it; return st_at(k, &it) && ad_start(SL_ADDON_JOB_GET, NULL, false, &it); }
bool sl_store_picture(int k) { struct st_item it; return st_at(k, &it) && it.pic[0] && ad_start(SL_ADDON_JOB_PICTURE, NULL, false, &it); }
#if SL_APPS
bool sl_addon_data(const char *id, char *path, size_t n)
{
    if (!id_ok(id)) return false;
    snprintf(path, n, "%s" SL_ADDON_DATA, ad_root());
    mkdir(path, 0777);
    if ((size_t)snprintf(path, n, "%s" SL_ADDON_DATA "/%s", ad_root(), id) >= n) return false;
    struct stat st;
    return !mkdir(path, 0777) || (!stat(path, &st) && S_ISDIR(st.st_mode));
}
int sl_addon_tries(const char *id, int set)
{
    char p[700];
    char c = 0;
    snprintf(p, sizeof p, "%s" SL_ADDON_DATA "/%s/.tries", ad_root(), id);   /* a name no app can write */
    if (!set) { unlink(p); return 0; }
    int fd = open(p, set > 0 ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY, 0666);
    if (fd < 0) return 0;
    if (set > 0) { c = (char)('0' + set); if (write(fd, &c, 1) == 1) fsync(fd); }
    else if (read(fd, &c, 1) != 1) c = 0;
    close(fd);
    return c >= '1' && c <= '9' ? c - '0' : 0;
}
#endif
void sl_store_picture_path(char *path, size_t n) { snprintf(path, n, "%s" SL_ADDON_DIR "/" AD_PIC, ad_root()); }
void sl_store_close(void)
{
    pthread_mutex_lock(&ad_lock);
    if (ad.st.busy && ad.st.job >= SL_ADDON_JOB_LIST) ad.stop = true;   /* heard within a second */
    free(ad.list);
    ad.list = NULL;
    ad.n = 0;
    pthread_mutex_unlock(&ad_lock);
}
void sl_addon_cancel(void)
{
    pthread_mutex_lock(&ad_lock);
    ad.stop = true;
    pthread_mutex_unlock(&ad_lock);
}
void sl_addon_status(struct sl_addon_status *s)
{
    pthread_mutex_lock(&ad_lock);
    *s = ad.st;
    pthread_mutex_unlock(&ad_lock);
}
void sl_addon_hold(bool hold)
{
    pthread_mutex_lock(&ad_lock);
    ad.hold = hold;
    if (hold) ad.stop = true;            /* a request hears this one */
    while (hold && ad.st.busy && !ad.net) pthread_cond_wait(&ad_cond, &ad_lock);   /* a file's next piece at most */
    if (hold && ad.st.busy && ad.fd >= 0)
    {   /* a server may keep it waiting for long: its file goes now, and it ends by itself off the card */
        char half[600];
        close(ad.fd);
        ad.fd = -1;
        ad_dir(half, sizeof half, AD_GET, ""); unlink(half);
        ad_dir(half, sizeof half, AD_PIC, ""); unlink(half);
    }
    pthread_mutex_unlock(&ad_lock);
}

int sl_addon_peek(const char *file, struct sl_addon *a)
{
    struct ad_pack p;
    struct ad_man *m = malloc(sizeof *m);
    if (!m) return SL_ADDON_E_CARD;
    int why = pack_open(&p, file, m);
    if (!why) *a = m->a;
    pack_close(&p);
    free(m);
    return why;
}
static bool ad_read(const char *id, struct ad_man *m)
{
    char path[720];
    if (!sl_addon_file(id, "addon.json", path, sizeof path)) return false;
    int fd = open(path, O_RDONLY);
    char *b = fd >= 0 ? malloc(AD_MAN_MAX) : NULL;
    ssize_t n = b ? read(fd, b, AD_MAN_MAX) : -1;
    if (fd >= 0) close(fd);
    bool ok = n > 0 && man_read(b, (size_t)n, m) == SL_ADDON_OK && !strcmp(m->a.id, id);
    free(b);
    return ok;
}
bool sl_addon_get(const char *id, struct sl_addon *a)
{
    struct ad_man *m = malloc(sizeof *m);
    bool ok = m && ad_read(id, m);
    if (ok) *a = m->a;
    free(m);
    return ok;
}
static int by_name(const void *a, const void *b)
{
    const struct sl_addon *x = a, *y = b;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->id, y->id);
}
int sl_addon_list(struct sl_addon *out, int max)
{
    char dir[600];
    ad_dir(dir, sizeof dir, "", "");
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(d))) if (id_ok(e->d_name) && sl_addon_get(e->d_name, &out[n])) n++;
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}
bool sl_addon_file(const char *id, const char *name, char *path, size_t n)
{
    if (!id_ok(id) || !name_ok(name)) return false;
    snprintf(path, n, "%s" SL_ADDON_DIR "/%s/%s", ad_root(), id, name);
    return there(path);
}
bool sl_addon_picture(const char *id, int k, char *path, size_t n)
{
    struct ad_man *m = malloc(sizeof *m);
    bool ok = false;
    if (m && ad_read(id, m))
        for (int i = 0; !ok && i < m->a.files; i++)
        {
            if (!strcmp(m->f[i].name, "theme.txt") || !strncasecmp(m->f[i].name, "preview.", 8) || k--) continue;
            ok = sl_addon_file(id, m->f[i].name, path, n);
        }
    free(m);
    return ok;
}
int sl_addon_text(const char *id, const char *name, char *b, size_t n)
{
    char path[720];
    int fd = sl_addon_file(id, name, path, sizeof path) ? open(path, O_RDONLY) : -1;
    ssize_t got = fd >= 0 ? read(fd, b, n - 1) : -1;
    if (fd >= 0) close(fd);
    b[got > 0 ? got : 0] = '\0';
    return (int)got;
}
bool sl_addon_to_bootlogo(const char *id, int k)
{
    char path[720];
    return sl_addon_picture(id, k, path, sizeof path) && ad_start(SL_ADDON_JOB_COPY, path, false, NULL);
}
void sl_addon_copied(char *name, size_t n) { snprintf(name, n, "%s", ad.copied); }
bool sl_addon_on_card(int k, char *path, size_t n)
{
    char dir[600];
    snprintf(dir, sizeof dir, "%s/", ad_root());
    DIR *d = opendir(dir);
    bool ok = false;
    struct dirent *e;
    while (d && !ok && (e = readdir(d)))
    {
        const char *dot = strrchr(e->d_name, '.');
        if (e->d_name[0] == '.' || !dot || strcasecmp(dot, SL_ADDON_EXT) || k--) continue;
        ok = snprintf(path, n, "%s%s", dir, e->d_name) < (int)n;
    }
    if (d) closedir(d);
    return ok;
}

/* at start: a folder half unpacked goes; one moved aside comes back when nothing took its place */
void sl_addon_boot(void)
{
    char dir[600], a[900], b[900];
    ad_dir(dir, sizeof dir, AD_GET, ""); unlink(dir);
    ad_dir(dir, sizeof dir, AD_PIC, ""); unlink(dir);
    ad_dir(dir, sizeof dir, "", "");
    enum { MOST = 2 * SL_ADDON_MAX };
    char (*left)[80] = malloc(MOST * sizeof *left);
    DIR *d = left ? opendir(dir) : NULL;
    int n = 0;
    struct dirent *e;
    while (d && n < MOST && (e = readdir(d)))
        if ((!strncmp(e->d_name, AD_NEW, 5) || !strncmp(e->d_name, AD_OLD, 5)) && strlen(e->d_name) < sizeof *left) strcpy(left[n++], e->d_name);
    if (d) closedir(d);
    for (int i = 0; i < n; i++)          /* one that won't go doesn't keep the others from coming back */
    {
        snprintf(a, sizeof a, "%s%s", dir, left[i]);
        snprintf(b, sizeof b, "%s%s", dir, left[i] + 5);
        if (!strncmp(left[i], AD_OLD, 5) && id_ok(left[i] + 5) && !there(b) && !rename(a, b)) sl_log("add-ons: %s put back", left[i] + 5);
        else ad_wipe(a);
    }
    free(left);
}
