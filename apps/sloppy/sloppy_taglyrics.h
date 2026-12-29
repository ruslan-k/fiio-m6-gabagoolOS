/* GabagoolOS lyrics carried inside a song, no LVGL or Rockbox. GPLv2+.
 * Reads an ID3v2 USLT frame (ULT in v2.2), a FLAC, Ogg Vorbis or Opus LYRICS=/UNSYNCEDLYRICS=
 * comment, an MP4 (c)lyr atom or an APEv2 Lyrics item, seeking past the rest (the cover often among
 * them); the text goes to sl_lrc_to_utf8 and may be timed LRC. */
#ifndef SLOPPY_TAGLYRICS_H
#define SLOPPY_TAGLYRICS_H
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define SL_TAG_LYRICS_MAX (256 * 1024)   /* a frame bigger than this is not lyrics */

static inline uint32_t sl_tag_be(const unsigned char *p, int n, bool syncsafe)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v = syncsafe ? v << 7 | (p[i] & 0x7f) : v << 8 | p[i];
    return v;
}
static inline bool sl_tag_at(int fd, uint32_t at, unsigned char *buf, size_t n)
{
    return lseek(fd, (off_t)at, SEEK_SET) == (off_t)at && read(fd, buf, n) == (ssize_t)n;
}
/* the key of a "KEY=value" comment, any case */
static inline bool sl_tag_key(const unsigned char *s, size_t len, const char *key)
{
    size_t k = strlen(key);
    if (len <= k) return false;
    for (size_t i = 0; i < k; i++)
        if ((s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]) != (unsigned char)key[i]) return false;
    return true;
}

static inline size_t sl_tag_id3(int fd, const unsigned char *h, unsigned char *out, size_t cap)
{
    int ver = h[3], idn = ver == 2 ? 3 : 4, hn = ver == 2 ? 6 : 10;
    uint32_t end = 10 + sl_tag_be(h + 6, 4, true), at = 10;
    if ((h[5] & 0x40) && ver >= 3)       /* an extended header first */
    {
        unsigned char e[4];
        if (!sl_tag_at(fd, 10, e, 4)) return 0;
        at += ver == 4 ? sl_tag_be(e, 4, true) : 4 + sl_tag_be(e, 4, false);
    }
    while (at + (uint32_t)hn <= end)
    {
        unsigned char f[10];
        if (!sl_tag_at(fd, at, f, (size_t)hn) || !f[0]) return 0;   /* padding: no more frames */
        uint32_t size = sl_tag_be(f + idn, ver == 2 ? 3 : 4, ver == 4);
        at += (uint32_t)hn;
        if (size > end - at) return 0;
        if (!memcmp(f, ver == 2 ? "ULT" : "USLT", (size_t)idn) && size > 5 && size <= SL_TAG_LYRICS_MAX)
        {
            unsigned char *b = malloc(size);
            size_t n = 0;
            if (b && sl_tag_at(fd, at, b, size))
            {
                /* encoding, language, a description ended by a zero, then the words */
                int enc = b[0];
                bool wide = enc == 1 || enc == 2;
                uint32_t p = 4;
                if (wide) { while (p + 1 < size && (b[p] || b[p + 1])) p += 2; p += 2; }
                else { while (p < size && b[p]) p++; p++; }
                if (enc == 2 && cap > 2) { out[0] = 0xfe; out[1] = 0xff; n = 2; }   /* big-endian, no mark */
                if (p < size)
                {
                    size_t take = size - p < cap - 1 - n ? size - p : cap - 1 - n;
                    if (wide) take &= ~(size_t)1;
                    memcpy(out + n, b + p, take);
                    n += take;
                }
            }
            free(b);
            if (n > 2 || (n && !(out[0] == 0xfe && out[1] == 0xff))) return n;
            return 0;
        }
        at += size;
    }
    return 0;
}

static inline size_t sl_tag_flac(int fd, unsigned char *out, size_t cap)
{
    uint32_t at = 4;
    for (int blocks = 0; blocks < 64; blocks++)
    {
        unsigned char bh[4];
        if (!sl_tag_at(fd, at, bh, 4)) return 0;
        uint32_t len = sl_tag_be(bh + 1, 3, false);
        at += 4;
        if ((bh[0] & 0x7f) == 4 && len >= 8 && len <= 4 * SL_TAG_LYRICS_MAX)   /* the Vorbis comments */
        {
            unsigned char *b = malloc(len);
            size_t n = 0;
            if (b && sl_tag_at(fd, at, b, len))
            {
                #define LE32(q) ((uint32_t)(q)[0] | (uint32_t)(q)[1] << 8 | (uint32_t)(q)[2] << 16 | (uint32_t)(q)[3] << 24)
                if (LE32(b) > len - 8) { free(b); return 0; }   /* a vendor length past the block: not a comment block we trust */
                uint32_t p = 4 + LE32(b);              /* past the vendor string */
                uint32_t count = p + 4 <= len ? LE32(b + p) : 0;
                for (p += 4; count-- && p + 4 <= len; )
                {
                    uint32_t l = LE32(b + p);
                    p += 4;
                    if (l > len - p) break;
                    size_t skip = sl_tag_key(b + p, l, "LYRICS=") ? 7 : sl_tag_key(b + p, l, "UNSYNCEDLYRICS=") ? 15 : 0;
                    if (skip)
                    {
                        n = l - skip < cap - 1 ? l - skip : cap - 1;
                        memcpy(out, b + p + skip, n);
                        break;
                    }
                    p += l;
                }
                #undef LE32
            }
            free(b);
            return n;
        }
        if (bh[0] & 0x80) return 0;          /* the last block */
        at += len;
    }
    return 0;
}

/* ---- MP4 (.m4a, .m4b): moov > udta > meta > ilst > (c)lyr > data */
static inline bool sl_tag_mp4_child(int fd, uint32_t at, uint32_t end, const char *type, uint32_t *body, uint32_t *body_end)
{
    for (int atoms = 0; atoms < 4096 && at + 8 <= end && at + 8 > at; atoms++)
    {
        unsigned char h[16];
        if (!sl_tag_at(fd, at, h, 8)) return false;
        uint32_t size = sl_tag_be(h, 4, false), head = 8;
        if (size == 1)                       /* a 64-bit size: only its low half can be ours */
        {
            if (!sl_tag_at(fd, at + 8, h + 8, 8) || sl_tag_be(h + 8, 4, false)) return false;
            size = sl_tag_be(h + 12, 4, false);
            head = 16;
        }
        else if (size == 0) size = end - at;  /* runs to the end */
        if (size < head || size > end - at) return false;
        if (!memcmp(h + 4, type, 4)) { *body = at + head; *body_end = at + size; return true; }
        at += size;
    }
    return false;
}
static inline size_t sl_tag_mp4(int fd, unsigned char *out, size_t cap)
{
    off_t len = lseek(fd, 0, SEEK_END);
    if (len <= 0 || len > (off_t)0xfffffff0u) return 0;   /* past 4 GB: not looked into */
    uint32_t a = 0, e = (uint32_t)len;
    if (!sl_tag_mp4_child(fd, a, e, "moov", &a, &e) || !sl_tag_mp4_child(fd, a, e, "udta", &a, &e) ||
        !sl_tag_mp4_child(fd, a, e, "meta", &a, &e)) return 0;
    unsigned char m[8];
    if (e - a >= 8 && sl_tag_at(fd, a, m, 8) && memcmp(m + 4, "hdlr", 4)) a += 4;   /* version and flags, unless QuickTime left them out */
    if (!sl_tag_mp4_child(fd, a, e, "ilst", &a, &e) || !sl_tag_mp4_child(fd, a, e, "\251lyr", &a, &e) ||
        !sl_tag_mp4_child(fd, a, e, "data", &a, &e) || e - a <= 8) return 0;
    size_t n = e - a - 8;                    /* past the type and the locale */
    if (n > SL_TAG_LYRICS_MAX) return 0;
    if (n > cap - 1) n = cap - 1;
    return sl_tag_at(fd, a + 8, out, n) ? n : 0;
}

/* ---- Ogg (Vorbis, Opus, FLAC in Ogg): the comments are the second packet of the first stream,
 * read through its pages a piece at a time, so a cover in the comments is stepped over, not held */
struct sl_tag_ogg { int fd; uint32_t at, left; unsigned char lace[255]; int nlace, ilace, packet; uint32_t serial; bool ended; };
static inline bool sl_tag_ogg_page(struct sl_tag_ogg *o)
{
    for (int pages = 0; pages < 20000; pages++)
    {
        unsigned char h[27];
        if (!sl_tag_at(o->fd, o->at, h, 27) || memcmp(h, "OggS", 4)) return false;
        int n = h[26];
        if (!sl_tag_at(o->fd, o->at + 27, o->lace, (size_t)n)) return false;
        uint32_t serial = (uint32_t)h[14] | (uint32_t)h[15] << 8 | (uint32_t)h[16] << 16 | (uint32_t)h[17] << 24, body = 0;
        for (int i = 0; i < n; i++) body += o->lace[i];
        if (pages == 0 && o->packet == 0 && o->at == 0) o->serial = serial;
        o->at += 27 + (uint32_t)n;
        if (serial != o->serial) { o->at += body; continue; }   /* another stream's page */
        o->nlace = n; o->ilace = 0; o->left = 0;
        return true;
    }
    return false;
}
/* n bytes of packet 1 into buf (NULL: stepped over); false when the packet ends first */
static inline bool sl_tag_ogg_read(struct sl_tag_ogg *o, unsigned char *buf, uint32_t n)
{
    while (n)
    {
        if (!o->left)
        {
            if (o->ended) { o->packet++; o->ended = false; }
            if (o->packet > 1) return false;
            if (o->ilace >= o->nlace && !sl_tag_ogg_page(o)) return false;
            if (o->ilace >= o->nlace) continue;                   /* a page with no pieces */
            o->left = o->lace[o->ilace++];
            o->ended = o->left < 255;
            if (o->packet < 1) { o->at += o->left; o->left = 0; continue; }   /* the first packet: not ours */
            if (!o->left) continue;
        }
        uint32_t take = n < o->left ? n : o->left;
        if (buf) { if (!sl_tag_at(o->fd, o->at, buf, take)) return false; buf += take; }
        o->at += take; o->left -= take; n -= take;
    }
    return true;
}
static inline size_t sl_tag_ogg(int fd, unsigned char *out, size_t cap)
{
    struct sl_tag_ogg o = { .fd = fd };
    unsigned char b[16];
    #define LE32(q) ((uint32_t)(q)[0] | (uint32_t)(q)[1] << 8 | (uint32_t)(q)[2] << 16 | (uint32_t)(q)[3] << 24)
    if (!sl_tag_ogg_read(&o, b, 4)) return 0;
    if (!memcmp(b, "Opus", 4)) { if (!sl_tag_ogg_read(&o, b, 4) || memcmp(b, "Tags", 4)) return 0; }
    else if (!memcmp(b, "\003vor", 4)) { if (!sl_tag_ogg_read(&o, b, 3) || memcmp(b, "bis", 3)) return 0; }
    else if ((b[0] & 0x7f) != 4) return 0;   /* FLAC in Ogg: a comment block's 4-byte head, just read */
    if (!sl_tag_ogg_read(&o, b, 4) || !sl_tag_ogg_read(&o, NULL, LE32(b)) || !sl_tag_ogg_read(&o, b, 4)) return 0;
    for (uint32_t count = LE32(b); count--; )
    {
        if (!sl_tag_ogg_read(&o, b, 4)) return 0;
        uint32_t l = LE32(b), k = l < 16 ? l : 16;
        if (!sl_tag_ogg_read(&o, b, k)) return 0;
        uint32_t skip = sl_tag_key(b, k, "LYRICS=") ? 7 : sl_tag_key(b, k, "UNSYNCEDLYRICS=") ? 15 :
                        sl_tag_key(b, k, "SYNCEDLYRICS=") ? 13 : 0;
        if (skip && l - skip <= SL_TAG_LYRICS_MAX)
        {
            size_t n = l - skip < cap - 1 ? l - skip : cap - 1, have = k - skip < n ? k - skip : n;
            memcpy(out, b + skip, have);
            return sl_tag_ogg_read(&o, out + have, (uint32_t)(n - have)) ? n : 0;
        }
        if (!sl_tag_ogg_read(&o, NULL, l - k)) return 0;
    }
    #undef LE32
    return 0;
}

/* ---- APEv2 (.ape, .wv, .mpc, and some MP3s): a footer at the end, before an ID3v1 tag if there is one */
static inline size_t sl_tag_ape(int fd, unsigned char *out, size_t cap)
{
    off_t len = lseek(fd, 0, SEEK_END);
    if (len < 64 || len > (off_t)0xfffffff0u) return 0;
    #define LE32(q) ((uint32_t)(q)[0] | (uint32_t)(q)[1] << 8 | (uint32_t)(q)[2] << 16 | (uint32_t)(q)[3] << 24)
    unsigned char f[32];
    uint32_t end = (uint32_t)len;
    for (int tries = 0; ; tries++)
    {
        if (!sl_tag_at(fd, end - 32, f, 32)) return 0;
        if (!memcmp(f, "APETAGEX", 8)) break;
        if (tries || end < 160 || !sl_tag_at(fd, end - 128, f, 3) || memcmp(f, "TAG", 3)) return 0;
        end -= 128;                          /* an ID3v1 tag sits after it */
    }
    uint32_t size = LE32(f + 12), count = LE32(f + 16);   /* the items and this footer */
    if (size < 32 || size > end || size > 16u * 1024 * 1024) return 0;
    uint32_t at = end - size, stop = end - 32;
    while (count-- && at + 9 <= stop)
    {
        unsigned char h[8 + 32];
        uint32_t room = stop - at < sizeof h ? stop - at : (uint32_t)sizeof h;
        if (!sl_tag_at(fd, at, h, room)) return 0;
        uint32_t vlen = LE32(h), k = 8;
        while (k < room && h[k]) k++;
        if (k >= room) return 0;             /* a key longer than any we want, or a broken tag */
        uint32_t klen = k - 8, val = at + k + 1;
        if (vlen > stop - val) return 0;
        const char *key = (const char *)h + 8;
        if ((klen == 6 && !strcasecmp(key, "Lyrics")) || (klen == 14 && !strcasecmp(key, "UNSYNCEDLYRICS")))
        {
            if (vlen > SL_TAG_LYRICS_MAX) return 0;
            size_t n = vlen < cap - 1 ? vlen : cap - 1;
            return sl_tag_at(fd, val, out, n) ? n : 0;
        }
        at = val + vlen;
    }
    #undef LE32
    return 0;
}

/* The lyrics in the song open on fd, into out; their length, 0 for none. */
static inline size_t sl_tag_lyrics(int fd, unsigned char *out, size_t cap)
{
    unsigned char h[10];
    if (cap < 8 || !sl_tag_at(fd, 0, h, 10)) return 0;
    size_t n = 0;
    if (!memcmp(h, "ID3", 3) && h[3] >= 2 && h[3] <= 4) n = sl_tag_id3(fd, h, out, cap);
    else if (!memcmp(h, "fLaC", 4)) return sl_tag_flac(fd, out, cap);
    else if (!memcmp(h, "OggS", 4)) return sl_tag_ogg(fd, out, cap);
    else if (!memcmp(h + 4, "ftyp", 4)) return sl_tag_mp4(fd, out, cap);
    return n ? n : sl_tag_ape(fd, out, cap);   /* an MP3 may carry its words in an APE tag at the end */
}
#endif
