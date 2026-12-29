/* GabagoolOS: songs that play while they come down (sloppy_stream.h). GPLv2+. */
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "sloppy_stream.h"

#define ST_PATH 512
#define ST_K 1024LL
#define ST_BODY (64 * ST_K)              /* of the music itself, for the tag readers that look at some of it */
#define ST_WHOLE (1LL << 62)             /* this one starts only once it is all here */

enum { ST_FREE, ST_COMING, ST_WHOLE_NOW, ST_FAILED };

static struct st_one {
    int id, state;
    bool reckoned, told, used, lost, dry_before;    /* told: said to be ready; used: the player opened it */
    char path[ST_PATH], real[ST_PATH], part[ST_PATH];
    char word[3][96];
    long long total, est, have, need, head;   /* need: bytes before the head can be looked at again; head: where it ends, -1 not yet */
    long long rate_b;                         /* the speed: bytes at rate_t, and bytes a second */
    long rate;
    uint64_t rate_t, moved, dry_t0, dry_t;
    uint32_t ms;
} st_v[SL_STREAMS];
static int st_ids;
static pthread_mutex_t st_lock = PTHREAD_MUTEX_INITIALIZER;

static uint64_t st_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

static void st_copy(char *d, const char *s, size_t n)
{
    if (snprintf(d, n, "%s", s ? s : "") < (int)n) return;
    size_t i = n - 1;                        /* cut short: at a whole letter */
    while (i && (s[i] & 0xc0) == 0x80) i--;
    d[i] = '\0';
}

static struct st_one *st_get(int id)
{
    for (int i = 0; id > 0 && i < SL_STREAMS; i++)
        if (st_v[i].id == id && st_v[i].state != ST_FREE) return &st_v[i];
    return NULL;
}

/* ---- the head: what a song's tag reader and codec look at before the music ---- */

static long long be(const unsigned char *p, int n) { long long v = 0; while (n--) v = v << 8 | *p++; return v; }
static long long le(const unsigned char *p, int n) { long long v = 0; while (n--) v = v << 8 | p[n]; return v; }

static bool st_at(int fd, long long at, void *b, size_t n) { return pread(fd, b, n, (off_t)at) == (ssize_t)n; }

static long long st_id3(int fd)          /* bytes of an ID3 tag at the start, 0 none */
{
    unsigned char b[10];
    if (!st_at(fd, 0, b, 10) || memcmp(b, "ID3", 3)) return 0;
    return 10 + ((long long)(b[6] & 0x7f) << 21 | (b[7] & 0x7f) << 14 | (b[8] & 0x7f) << 7 | (b[9] & 0x7f)) +
           (b[5] & 0x10 ? 10 : 0);
}

/* how much of the file has to be here: more than have when it cannot be told
 * yet. head: where the music starts, once the answer is within have */
static long long st_probe(int fd, const char *ext, bool words, long long have, long long *head)
{
    unsigned char b[32];
    long long p = 0;
    int reads = 0;                       /* a song has a few; one made of empty parts is not looked through at every piece */
    if (have < 64) return 64;
#define ST_READ(at, n) do { if (++reads > 1000) return ST_WHOLE; if ((at) + (n) > have) return (at) + (n); if (!st_at(fd, at, b, n)) return ST_WHOLE; } while (0)
    if (!strcasecmp(ext, "mp3") || !strcasecmp(ext, "mp2") || !strcasecmp(ext, "mpa") || !strcasecmp(ext, "aac")) p = st_id3(fd);
    else if (!strcasecmp(ext, "flac") || !strcasecmp(ext, "fla")) {
        p = st_id3(fd);
        ST_READ(p, 4);
        if (memcmp(b, "fLaC", 4)) return ST_WHOLE;
        for (p += 4;;) {
            ST_READ(p, 4);
            bool last = b[0] & 0x80;
            p += 4 + be(b + 1, 3);
            if (last) break;
        }
    } else if (!strcasecmp(ext, "ogg") || !strcasecmp(ext, "oga") || !strcasecmp(ext, "opus") || !strcasecmp(ext, "spx")) {
        for (;;) {                       /* the pages of the headers say 0 for the time, or nothing */
            unsigned char seg[255];
            ST_READ(p, 27);
            if (memcmp(b, "OggS", 4)) return ST_WHOLE;
            if (le(b + 6, 8) != 0 && le(b + 6, 8) != -1) break;
            int n = b[26];
            if (p + 27 + n > have) return p + 27 + n;
            if (!st_at(fd, p + 27, seg, (size_t)n)) return ST_WHOLE;
            p += 27 + n;
            for (int i = 0; i < n; i++) p += seg[i];
        }
    } else if (!strcasecmp(ext, "wav") || !strcasecmp(ext, "aif") || !strcasecmp(ext, "aiff")) {
        bool aif = (ext[0] | 32) == 'a', comm = false;
        ST_READ(0, 12);
        if (memcmp(b, aif ? "FORM" : "RIFF", 4)) return ST_WHOLE;
        for (p = 12;;) {
            ST_READ(p, 8);
            if (!memcmp(b, aif ? "COMM" : "fmt ", 4)) comm = true;
            if (!memcmp(b, aif ? "SSND" : "data", 4)) break;
            long long n = aif ? be(b + 4, 4) : le(b + 4, 4);
            p += 8 + n + (n & 1);
        }
        if (!comm) return ST_WHOLE;
    } else if (!strcasecmp(ext, "wma") || !strcasecmp(ext, "asf")) {
        ST_READ(0, 24);
        if (be(b, 4) != 0x3026b275) return ST_WHOLE;
        p = le(b + 16, 6);
    } else if (!strcasecmp(ext, "m4a") || !strcasecmp(ext, "m4b") || !strcasecmp(ext, "mp4")) {
        for (bool moov = false;;) {      /* its index is ahead of the music, or all of it has to come */
            ST_READ(p, 16);
            if (!memcmp(b + 4, "mdat", 4)) { if (!moov) return ST_WHOLE; break; }
            if (!memcmp(b + 4, "moov", 4)) moov = true;
            long long n = be(b, 4);
            if (n == 1) n = be(b + 8, 8);
            if (n < 8 || n > (1LL << 40)) return ST_WHOLE;
            p += n;
        }
    } else if (words && (!strcasecmp(ext, "dsf") || !strcasecmp(ext, "dff"))) p = 0;   /* tags at the end */
    else return ST_WHOLE;                /* tags and gain at the end (.ape .wv .mpc .tta), or read in one go */
#undef ST_READ
    if (p + ST_BODY <= have) *head = p;
    return p + ST_BODY;
}

static void st_look(int id)
{
    char real[ST_PATH], ext[8];
    long long have, need, head = -1;
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool look = s && s->state == ST_COMING && s->head < 0 && s->have >= s->need;
    if (look) {
        st_copy(real, s->real, sizeof real);
        const char *dot = strrchr(s->path, '.');
        st_copy(ext, dot ? dot + 1 : "", sizeof ext);
        have = s->have;
    }
    bool words = s && s->word[0][0];
    pthread_mutex_unlock(&st_lock);
    if (!look) return;
    int fd = open(real, O_RDONLY);
    if (fd < 0) return;
    need = st_probe(fd, ext, words, have, &head);
    close(fd);
    pthread_mutex_lock(&st_lock);
    if ((s = st_get(id))) { s->need = need; s->head = head; }
    pthread_mutex_unlock(&st_lock);
}

/* ---- enough to go on: what is here, against how fast it comes and how fast it plays ---- */

static long long st_len(const struct st_one *s) { return s->total >= 0 ? s->total : s->est; }

static bool st_go(struct st_one *s, long long at)
{
    if (s->state != ST_COMING) return true;
    long long all = st_len(s), rest = all > at ? all - at : 0, want = 512 * ST_K, here = s->have - at;
    if (s->ms && all > 0) {
        double play = (double)all * 1000 / s->ms;        /* bytes a second */
        want = (long long)(play * 2);
        if (want < ST_BODY) want = ST_BODY;
        if (want > 2048 * ST_K) want = 2048 * ST_K;
        double t = (st_now() - s->rate_t) / 1000.0, in = s->rate;
        if (!s->rate && t > 0.2) in = (s->have - s->rate_b) / t;
        if (in > 0 && in < play * 1.3) {                 /* too slow to keep up: so much more that it plays through */
            double more = rest - rest * (in / (play * 1.1)), most = play * (s->dry_before ? 60 : 15);
            if (more > most) more = most;
            if (more > want) want = (long long)more;
        }
    }
    if (s->total >= 0 && want > rest) want = rest;
    return here >= want;
}

/* ---- the download's side ---- */

int sl_stream_begin(const char *path, const char *real, const char *part, long long total, long long est, uint32_t ms,
                    const struct sl_stream_words *w)
{
    if (!path || !real || !part || strlen(path) >= ST_PATH || strlen(real) >= ST_PATH || strlen(part) >= ST_PATH) return 0;
    pthread_mutex_lock(&st_lock);
    struct st_one *s = NULL;
    for (int i = 0; i < SL_STREAMS && !s; i++)
        if (st_v[i].state == ST_COMING && !strcmp(st_v[i].path, path)) s = &st_v[i];   /* a given up one ends as it is */
    if (!s) {
        for (int i = 0; i < SL_STREAMS; i++)             /* a free one, else the one that ended first */
            if (st_v[i].state != ST_COMING &&
                (!s || (s->state != ST_FREE && (st_v[i].state == ST_FREE || st_v[i].id < s->id)))) s = &st_v[i];
        if (s) {
            memset(s, 0, sizeof *s);
            s->id = ++st_ids;
            s->head = -1;
            st_copy(s->path, path, ST_PATH);
        }
    }
    int id = 0;
    if (s) {
        id = s->id;
        s->state = ST_COMING;
        st_copy(s->real, real, ST_PATH);
        st_copy(s->part, part, ST_PATH);
        for (int i = 0; i < 3; i++)
            st_copy(s->word[i], !w ? "" : i == 0 ? w->title : i == 1 ? w->artist : w->album, sizeof s->word[i]);
        if (total >= 0 || !s->have) s->total = total;
        s->est = est;
        s->ms = ms;
        s->moved = s->rate_t = st_now();
        s->rate_b = s->have;
        s->rate = 0;
    }
    pthread_mutex_unlock(&st_lock);
    return id;
}

void sl_stream_name(int id, const char *path)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && s->state == ST_COMING && !s->used && !s->told && strlen(path) < ST_PATH) {
        st_copy(s->path, path, ST_PATH);
        s->need = 0;
        s->head = -1;
    }
    pthread_mutex_unlock(&st_lock);
    st_look(id);
}

void sl_stream_total(int id, long long total)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && s->state == ST_COMING) s->total = total;
    pthread_mutex_unlock(&st_lock);
}

void sl_stream_have(int id, long long have)
{
    bool look = false;
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && have != s->have) {
        uint64_t now = st_now();
        if (!s->have || have < s->have) {   /* what was on the card already is no speed, nor is a server's thinking */
            s->rate_b = have;
            s->rate_t = now;
        }
        s->have = have;
        s->moved = now;
        if (now - s->rate_t >= 3000) {
            long r = (long)((have - s->rate_b) * 1000 / (long long)(now - s->rate_t));
            s->rate = s->rate ? (s->rate + r) / 2 : r;
            if (s->rate < 1) s->rate = 1;
            s->rate_t = now;
            s->rate_b = have;
        }
        look = s->state == ST_COMING && s->head < 0 && have >= s->need;
    }
    pthread_mutex_unlock(&st_lock);
    if (look) st_look(id);
}

void sl_stream_end(int id, bool whole)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && s->state != ST_FREE) {
        if (whole) {
            s->state = ST_WHOLE_NOW;
            s->total = s->have;
        } else if (s->state == ST_COMING) {
            s->state = ST_FAILED;
            s->lost = s->used;
        }
    }
    pthread_mutex_unlock(&st_lock);
}

void sl_stream_let_go(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && s->state == ST_COMING) s->state = ST_FAILED;
    pthread_mutex_unlock(&st_lock);
}

long long sl_stream_known(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    long long n = s ? s->total : -1;
    pthread_mutex_unlock(&st_lock);
    return n;
}

int sl_stream_of(const char *path)
{
    int id = 0;
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS; i++)
        if (st_v[i].state == ST_COMING && !strcmp(st_v[i].path, path)) id = st_v[i].id;
    pthread_mutex_unlock(&st_lock);
    return id;
}

int sl_stream_was(const char *path)
{
    int id = 0;
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS; i++)
        if (st_v[i].state == ST_WHOLE_NOW && !strcmp(st_v[i].path, path) && st_v[i].id > id) id = st_v[i].id;
    pthread_mutex_unlock(&st_lock);
    return id;
}

bool sl_stream_ready(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool ok = s && (s->state == ST_WHOLE_NOW || (s->state == ST_COMING && s->head >= 0 && (s->told || st_go(s, s->head))));
    if (ok) s->told = true;
    pthread_mutex_unlock(&st_lock);
    return ok;
}

bool sl_stream_over(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool ok = !s || !(s->used || s->told);
    if (s && ok) { s->have = s->need = 0; s->head = -1; }
    pthread_mutex_unlock(&st_lock);
    return ok;
}

bool sl_stream_lost(char *title, size_t n)
{
    bool any = false;
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS && !any; i++)
        if (st_v[i].lost) {
            any = true;
            st_v[i].lost = false;
            if (title) st_copy(title, st_v[i].word[0], n);
        }
    pthread_mutex_unlock(&st_lock);
    return any;
}

bool sl_stream_waits(void)
{
    bool any = false;
    uint64_t now = st_now();
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS; i++)
        if (st_v[i].state == ST_COMING && st_v[i].dry_t && now - st_v[i].dry_t < 500 && now - st_v[i].dry_t0 >= 1000) any = true;
    pthread_mutex_unlock(&st_lock);
    return any;
}

void sl_stream_drop_all(void)
{
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS; i++)
        if (st_v[i].state == ST_COMING) { st_v[i].state = ST_FAILED; st_v[i].lost = false; }
    pthread_mutex_unlock(&st_lock);
}

/* ---- the player's side ---- */

bool sl_stream_where(const char *path, char *part, size_t n)
{
    bool any = false;
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS && path; i++) {
        struct st_one *s = &st_v[i];
        if ((s->state != ST_COMING && s->state != ST_WHOLE_NOW) || strcmp(s->path, path)) continue;
        s->used = any = true;
        st_copy(part, s->part, n);
        if (s->state == ST_COMING) break;
    }
    pthread_mutex_unlock(&st_lock);
    return any;
}

long long sl_stream_size(int id, long long real)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && s->state == ST_WHOLE_NOW) real = s->total;
    if (s && s->state == ST_COMING) {
        if (s->total >= 0) real = s->total;
        else {
            real = (s->est > 0 ? s->est + s->est / 4 : 64 * ST_K * ST_K) + 256 * ST_K;
            if (real < s->have + ST_K * ST_K) real = s->have + ST_K * ST_K;
        }
    }
    pthread_mutex_unlock(&st_lock);
    return real;
}

bool sl_stream_guess(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool g = s && s->state == ST_COMING && s->total < 0;
    pthread_mutex_unlock(&st_lock);
    return g;
}

void sl_stream_tagged(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s) s->reckoned = s->state != ST_WHOLE_NOW && s->total < 0;
    pthread_mutex_unlock(&st_lock);
}

bool sl_stream_reckoned(const char *path)
{
    const struct st_one *s = NULL;
    pthread_mutex_lock(&st_lock);
    for (int i = 0; i < SL_STREAMS; i++)
        if (st_v[i].state != ST_FREE && !strcmp(st_v[i].path, path) && (!s || st_v[i].id > s->id)) s = &st_v[i];
    bool r = s && s->reckoned;
    pthread_mutex_unlock(&st_lock);
    return r;
}

long long sl_stream_room(int id, long long at)
{
    long long r = SL_STREAM_ALL;
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    if (s && s->state != ST_WHOLE_NOW) {
        r = s->have > at ? s->have - at : 0;
        if (!r && s->state == ST_FAILED) r = SL_STREAM_END;
    }
    pthread_mutex_unlock(&st_lock);
    return r;
}

bool sl_stream_go(int id, long long at)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool ok = !s || st_go(s, at);
    if (s && ok && s->dry_t) { s->dry_t = 0; s->dry_before = true; }
    pthread_mutex_unlock(&st_lock);
    return ok;
}

bool sl_stream_starved(int id, bool paused)
{
    uint64_t now = st_now();
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool ok = s && s->state != ST_FAILED;
    if (ok && s->state == ST_COMING) {
        if (!s->dry_t || paused || now - s->dry_t > 1000) s->dry_t0 = now;
        s->dry_t = now;
        uint64_t from = s->moved > s->dry_t0 ? s->moved : s->dry_t0;
        if (now > from && now - from > SL_STREAM_QUIET_MS) {
            s->state = ST_FAILED;
            s->lost = true;
            ok = false;
        }
    }
    pthread_mutex_unlock(&st_lock);
    return ok;
}

uint32_t sl_stream_ms(int id)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    uint32_t ms = s ? s->ms : 0;
    pthread_mutex_unlock(&st_lock);
    return ms;
}

bool sl_stream_word(int id, int which, char *out, size_t n)
{
    pthread_mutex_lock(&st_lock);
    struct st_one *s = st_get(id);
    bool ok = s && which >= 0 && which < 3 && s->word[which][0];
    if (ok) st_copy(out, s->word[which], n);
    pthread_mutex_unlock(&st_lock);
    return ok;
}
