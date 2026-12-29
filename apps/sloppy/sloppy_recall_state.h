/* Reading the answers of Last.fm and ListenBrainz for "Bring back lost plays": a page of a thousand
 * listens is megabytes, so it is read as it comes and only its plays are kept. No I/O. GPLv2+. */
#ifndef SLOPPY_RECALL_STATE_H
#define SLOPPY_RECALL_STATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sloppy_scrobble_state.h"

/* one per library song, filled by the caller with sl_hr_song(); packed: 20 bytes, not 24, for 70,000 of them */
struct __attribute__((packed, aligned(4))) sl_hr_song { uint64_t key; uint32_t album, hash, ms; };

static inline uint64_t sl_hr_fnv(uint64_t h, const char *s)
{
    char c[SL_SCROB_TEXT];             /* cut and cleaned as the log's writer does it */
    sl_scrob_clean(c, sizeof c, s);
    for (const char *p = c; ; p++)
    {
        h = (h ^ (unsigned char)*p) * 1099511628211ull;
        if (!*p) return h;
    }
}
static inline uint64_t sl_hr_key(const char *artist, const char *title)
{
    return sl_hr_fnv(sl_hr_fnv(14695981039346656037ull, artist), title);
}
static inline uint32_t sl_hr_album(const char *album) { return (uint32_t)sl_hr_fnv(14695981039346656037ull, album); }

/* path_hash: sl_track_hist_hash() of the song; ms: its length */
static inline struct sl_hr_song sl_hr_song(const char *artist, const char *title, const char *album, uint32_t path_hash, uint32_t ms)
{
    return (struct sl_hr_song){ sl_hr_key(artist, title), sl_hr_album(album), path_hash, ms };
}

/* JSON a slice at a time. on() hears each value with the names that lead to it (key[0..depth-1]; a list
 * adds none, so its members share its name) and the end of each object (val NULL). */
#define SL_JS_DEPTH 6                   /* names kept; deeper values are read past */
#define SL_JS_NEST  32
struct sl_js {
    void (*on)(void *ctx, const struct sl_js *j, const char *val);
    void *ctx;
    char key[SL_JS_DEPTH][24], val[512];
    int depth, nest, len, uni;          /* depth: objects open; nest: objects and lists */
    uint32_t objs, hex, high;           /* objs: a bit for each open object */
    enum { SL_JS_ANY, SL_JS_TEXT, SL_JS_ESC, SL_JS_BARE } at;
    bool is_key, bad, done;
};

static inline void sl_js_put(struct sl_js *j, char c) { if (j->len < (int)sizeof j->val - 1) j->val[j->len++] = c; }
static inline void sl_js_utf8(struct sl_js *j, uint32_t u)
{
    if (j->len > (int)sizeof j->val - 5) return;       /* never half a letter */
    if (u < 0x80) sl_js_put(j, u ? (char)u : ' ');
    else if (u < 0x800) { sl_js_put(j, (char)(0xc0 | u >> 6)); sl_js_put(j, (char)(0x80 | (u & 63))); }
    else if (u < 0x10000) { sl_js_put(j, (char)(0xe0 | u >> 12)); sl_js_put(j, (char)(0x80 | (u >> 6 & 63))); sl_js_put(j, (char)(0x80 | (u & 63))); }
    else { sl_js_put(j, (char)(0xf0 | u >> 18)); sl_js_put(j, (char)(0x80 | (u >> 12 & 63))); sl_js_put(j, (char)(0x80 | (u >> 6 & 63))); sl_js_put(j, (char)(0x80 | (u & 63))); }
}
static inline void sl_js_value(struct sl_js *j)
{
    j->val[j->len] = '\0';
    if (j->is_key)
    {
        if (j->depth <= SL_JS_DEPTH)
        {
            char *k = j->key[j->depth - 1];
            size_t n = (size_t)j->len < sizeof j->key[0] ? (size_t)j->len : 0;    /* too long to be one of ours */
            memcpy(k, j->val, n);
            k[n] = '\0';
        }
    }
    else if (j->depth <= SL_JS_DEPTH) j->on(j->ctx, j, j->val);
    j->len = 0;
}
static inline void sl_js_feed(struct sl_js *j, const char *s, size_t n)
{
    for (; n && !j->bad && !j->done; s++, n--)
    {
        char c = *s;
        if (j->at == SL_JS_TEXT)
        {
            if (j->high && c != '\\') { sl_js_utf8(j, 0xfffd); j->high = 0; }
            if (c == '"') { j->at = SL_JS_ANY; sl_js_value(j); }
            else if (c == '\\') { j->at = SL_JS_ESC; j->uni = 0; }
            else sl_js_put(j, c);
            continue;
        }
        if (j->at == SL_JS_ESC)
        {
            if (!j->uni && c == 'u') { j->uni = 4; j->hex = 0; continue; }
            if (!j->uni)
            {
                if (j->high) { sl_js_utf8(j, 0xfffd); j->high = 0; }
                sl_js_put(j, c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' || c == 'f' ? ' ' : c);
                j->at = SL_JS_TEXT;
                continue;
            }
            int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0) { j->bad = true; break; }
            j->hex = j->hex << 4 | (uint32_t)d;
            if (--j->uni) continue;
            j->at = SL_JS_TEXT;
            bool low = j->hex >= 0xdc00 && j->hex < 0xe000;
            if (j->high && low) { sl_js_utf8(j, 0x10000 + ((j->high - 0xd800) << 10) + (j->hex - 0xdc00)); j->high = 0; continue; }
            if (j->high) { sl_js_utf8(j, 0xfffd); j->high = 0; }
            if (j->hex >= 0xd800 && j->hex < 0xdc00) j->high = j->hex;
            else sl_js_utf8(j, low ? 0xfffd : j->hex);
            continue;
        }
        bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (j->at == SL_JS_BARE)                       /* a number, true, false or null */
        {
            if (!space && c != ',' && c != ']' && c != '}') { sl_js_put(j, c); continue; }
            j->at = SL_JS_ANY;
            sl_js_value(j);
        }
        if (space || c == ':') { if (c == ':') j->is_key = false; continue; }
        if (c == ',') { j->is_key = j->nest && (j->objs >> (j->nest - 1) & 1); continue; }
        if (c == '{' || c == '[')
        {
            if (j->nest == SL_JS_NEST) { j->bad = true; break; }
            uint32_t bit = 1u << j->nest++;
            if (c == '{') { j->objs |= bit; if (++j->depth <= SL_JS_DEPTH) j->key[j->depth - 1][0] = '\0'; }
            else j->objs &= ~bit;
            j->is_key = c == '{';
            continue;
        }
        if (c == '}' || c == ']')
        {
            if (!j->nest || (j->objs >> (j->nest - 1) & 1) != (c == '}')) { j->bad = true; break; }
            j->nest--;
            if (c == '}') { if (--j->depth < SL_JS_DEPTH) j->on(j->ctx, j, NULL); }
            j->is_key = false;
            j->done = !j->nest;
            continue;
        }
        if (!j->nest) { j->bad = true; break; }        /* not an answer in JSON: a login page, say */
        if (c == '"') j->at = SL_JS_TEXT;
        else { j->at = SL_JS_BARE; sl_js_put(j, c); }
    }
}

/* One page of listens, from either service */
struct sl_recall_page {
    struct sl_js js;
    void (*play)(void *ctx, const struct sl_recall_page *p);   /* a listen, whole */
    void *ctx;
    bool lastfm;
    /* the listen being read */
    char artist[256], title[256], album[256];
    uint32_t when, ms;
    bool ours, playing;                 /* ours: this player sent it (ListenBrainz says who did) */
    /* the page */
    int listens, pages, error;          /* pages: Last.fm's count; error: its code */
    uint32_t oldest;
};

static inline void sl_recall_text(char *out, size_t n, const char *v)
{
    size_t k = strlen(v);
    if (k >= n) for (k = n - 1; k && ((unsigned char)v[k] & 0xc0) == 0x80; k--) { }
    memcpy(out, v, k);
    out[k] = '\0';
}
static inline void sl_recall_on(void *ctx, const struct sl_js *j, const char *v)
{
    struct sl_recall_page *p = ctx;
    const char *list = p->lastfm ? "track" : "listens", *root = p->lastfm ? "recenttracks" : "payload";
    int d = j->depth;
#define K(i, s) (!strcmp(j->key[i], s))
    if (p->lastfm && v && d == 1 && K(0, "error")) p->error = atoi(v);
    if (d < 2 || !K(0, root)) return;
    if (p->lastfm && v && d == 3 && K(1, "@attr") && K(2, "totalPages")) p->pages = atoi(v);
    if (!K(1, list)) return;
    if (!v)
    {
        if (d != 2) return;                            /* the listen itself has ended */
        if (p->when && !p->playing)
        {
            p->listens++;
            if (!p->oldest || p->when < p->oldest) p->oldest = p->when;
            p->play(p->ctx, p);
        }
        p->artist[0] = p->title[0] = p->album[0] = '\0';
        p->when = p->ms = 0;
        p->ours = p->playing = false;
        return;
    }
    if (p->lastfm)
    {
        if (d == 3 && K(2, "name")) sl_recall_text(p->title, sizeof p->title, v);
        else if (d == 4 && K(2, "artist") && (K(3, "#text") || K(3, "name"))) sl_recall_text(p->artist, sizeof p->artist, v);
        else if (d == 4 && K(2, "album") && K(3, "#text")) sl_recall_text(p->album, sizeof p->album, v);
        else if (d == 4 && K(2, "date") && K(3, "uts")) p->when = (uint32_t)strtoul(v, NULL, 10);
        else if (d == 4 && K(2, "@attr") && K(3, "nowplaying")) p->playing = !strcmp(v, "true");
        return;
    }
    if (d == 3 && K(2, "listened_at")) p->when = (uint32_t)strtoul(v, NULL, 10);
    if (d < 4 || !K(2, "track_metadata")) return;
    if (d == 4 && K(3, "artist_name")) sl_recall_text(p->artist, sizeof p->artist, v);
    else if (d == 4 && K(3, "track_name")) sl_recall_text(p->title, sizeof p->title, v);
    else if (d == 4 && K(3, "release_name")) sl_recall_text(p->album, sizeof p->album, v);
    else if (d == 5 && K(3, "additional_info"))
    {
        if (K(4, "submission_client") || K(4, "media_player")) p->ours |= !strncmp(v, "GabagoolOS", 10);
        else if (K(4, "duration_ms")) p->ms = (uint32_t)strtoul(v, NULL, 10);
        else if (K(4, "duration")) p->ms = (uint32_t)strtoul(v, NULL, 10) * 1000u;
    }
#undef K
}
static inline void sl_recall_page_begin(struct sl_recall_page *p, bool lastfm, void (*play)(void *, const struct sl_recall_page *), void *ctx)
{
    memset(p, 0, sizeof *p);
    p->lastfm = lastfm;
    p->play = play;
    p->ctx = ctx;
    p->js.on = sl_recall_on;
    p->js.ctx = p;
}
#endif
