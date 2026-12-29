/* GabagoolOS chapter marks carried inside one file, no LVGL or Rockbox. GPLv2+.
 * MP4 (.m4b, .m4a): the QuickTime chapter track a "chap" reference names, else Nero's chpl list.
 * MP3: ID3v2.3/2.4 CHAP frames with their TIT2 titles. Everything is read by seeking; nothing
 * bigger than one title is held. */
#ifndef SLOPPY_CHAPTERS_H
#define SLOPPY_CHAPTERS_H
#include "sloppy_taglyrics.h"

#define SL_CHAPTER_TITLE 96
struct sl_chapter { uint32_t start_ms; char title[SL_CHAPTER_TITLE]; };

/* text of this encoding (0 Latin-1, 1 UTF-16 with a mark, 2 UTF-16 big-endian, 3 UTF-8) into a UTF-8 title, cut on a whole letter */
static inline void sl_chapter_text(const unsigned char *s, size_t n, int enc, char *out)
{
    size_t at = 0;
    bool wide = enc == 1 || enc == 2, le = false;
    if (wide && n >= 2 && ((s[0] == 0xff && s[1] == 0xfe) || (s[0] == 0xfe && s[1] == 0xff))) { le = s[0] == 0xff; s += 2; n -= 2; }
    for (size_t i = 0; i < n; )
    {
        uint32_t u;
        if (wide)
        {
            if (i + 1 >= n) break;
            u = le ? (uint32_t)(s[i] | s[i + 1] << 8) : (uint32_t)(s[i] << 8 | s[i + 1]);
            i += 2;
            if (u >= 0xd800 && u < 0xdc00 && i + 1 < n)
            {
                uint32_t lo = le ? (uint32_t)(s[i] | s[i + 1] << 8) : (uint32_t)(s[i] << 8 | s[i + 1]);
                if (lo >= 0xdc00 && lo < 0xe000) { u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00); i += 2; }
            }
        }
        else if (enc == 3)                   /* UTF-8 already: copy a whole sequence or stop */
        {
            unsigned char c = s[i];
            size_t len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
            if (!c || !len || i + len > n || at + len >= SL_CHAPTER_TITLE) break;
            memcpy(out + at, s + i, len); at += len; i += len;
            continue;
        }
        else u = s[i++];
        if (!u) break;
        size_t len = u < 0x80 ? 1 : u < 0x800 ? 2 : u < 0x10000 ? 3 : 4;
        if (at + len >= SL_CHAPTER_TITLE) break;
        if (len == 1) out[at++] = (char)u;
        else if (len == 2) { out[at++] = (char)(0xc0 | u >> 6); out[at++] = (char)(0x80 | (u & 0x3f)); }
        else if (len == 3) { out[at++] = (char)(0xe0 | u >> 12); out[at++] = (char)(0x80 | (u >> 6 & 0x3f)); out[at++] = (char)(0x80 | (u & 0x3f)); }
        else { out[at++] = (char)(0xf0 | u >> 18); out[at++] = (char)(0x80 | (u >> 12 & 0x3f)); out[at++] = (char)(0x80 | (u >> 6 & 0x3f)); out[at++] = (char)(0x80 | (u & 0x3f)); }
    }
    out[at] = 0;
}

/* ---- MP4: Nero's list, moov > udta > chpl */
static inline int sl_chapters_chpl(int fd, uint32_t a, uint32_t e, struct sl_chapter *out, int max)
{
    unsigned char h[9], t[256];
    if (!sl_tag_mp4_child(fd, a, e, "udta", &a, &e) || !sl_tag_mp4_child(fd, a, e, "chpl", &a, &e)) return 0;
    if (e - a < 5 || !sl_tag_at(fd, a, h, 4)) return 0;
    a += h[0] ? 8 : 4;                       /* version 1 has four more bytes before the count */
    if (a >= e || !sl_tag_at(fd, a, h, 1)) return 0;
    int count = h[0], n = 0;
    a++;
    while (n < count && n < max && e - a >= 9 && sl_tag_at(fd, a, h, 9))
    {
        uint64_t start = (uint64_t)sl_tag_be(h, 4, false) << 32 | sl_tag_be(h + 4, 4, false);   /* in 100 ns */
        uint32_t len = h[8];
        if (len > e - a - 9 || !sl_tag_at(fd, a + 9, t, len)) break;
        start /= 10000;
        out[n].start_ms = start > 0xffffffffu ? 0xffffffffu : (uint32_t)start;
        sl_chapter_text(t, len, 3, out[n].title);
        n++;
        a += 9 + len;
    }
    return n;
}

/* Entries looked at in one file, chapters or not: a damaged or crafted one can hold a million that are
 * none, and the book's page waits for this */
#define SL_CHAPTERS_LOOK 4096

/* ---- MP4: the QuickTime chapter track */
struct sl_chapters_trak { uint32_t id, chap, timescale, stts, stts_end, stsc, stsc_end, stsz, stsz_end, stco, stco_end; bool co64; };
static inline bool sl_chapters_trak(int fd, uint32_t a, uint32_t e, struct sl_chapters_trak *t)
{
    unsigned char b[32];
    uint32_t x, xe, y, ye;
    memset(t, 0, sizeof *t);
    if (!sl_tag_mp4_child(fd, a, e, "tkhd", &x, &xe) || xe - x < 24 || !sl_tag_at(fd, x, b, 24)) return false;
    t->id = sl_tag_be(b + (b[0] ? 20 : 12), 4, false);
    if (sl_tag_mp4_child(fd, a, e, "tref", &x, &xe) && sl_tag_mp4_child(fd, x, xe, "chap", &y, &ye) && ye - y >= 4 && sl_tag_at(fd, y, b, 4))
        t->chap = sl_tag_be(b, 4, false);
    if (!sl_tag_mp4_child(fd, a, e, "mdia", &a, &e)) return true;
    if (sl_tag_mp4_child(fd, a, e, "mdhd", &x, &xe) && xe - x >= 16 && sl_tag_at(fd, x, b, 16) &&
        (!b[0] || (xe - x >= 24 && sl_tag_at(fd, x, b, 24))))
        t->timescale = sl_tag_be(b + (b[0] ? 20 : 12), 4, false);
    if (!sl_tag_mp4_child(fd, a, e, "minf", &a, &e) || !sl_tag_mp4_child(fd, a, e, "stbl", &a, &e)) return true;
    sl_tag_mp4_child(fd, a, e, "stts", &t->stts, &t->stts_end);
    sl_tag_mp4_child(fd, a, e, "stsc", &t->stsc, &t->stsc_end);
    sl_tag_mp4_child(fd, a, e, "stsz", &t->stsz, &t->stsz_end);
    if (!sl_tag_mp4_child(fd, a, e, "stco", &t->stco, &t->stco_end))
        t->co64 = sl_tag_mp4_child(fd, a, e, "co64", &t->stco, &t->stco_end);
    return true;
}
/* the at-th 4-byte number of a table, after head bytes of it */
static inline bool sl_chapters_u32(int fd, uint32_t table, uint32_t end, uint32_t head, uint32_t at, uint32_t *v)
{
    unsigned char b[4];
    if (!table || end <= table || end - table < head + 4 || at > (end - table - head) / 4 - 1) return false;
    if (!sl_tag_at(fd, table + head + at * 4, b, 4)) return false;
    *v = sl_tag_be(b, 4, false);
    return true;
}
static inline int sl_chapters_track(int fd, uint32_t moov, uint32_t moov_end, uint32_t file_end, struct sl_chapter *out, int max)
{
    struct sl_chapters_trak t, text;
    uint32_t want = 0, at = moov;
    bool found = false;
    for (int pass = 0; pass < 2 && !found; pass++)       /* who is named as the chapters, then that track */
    {
        at = moov;
        for (int traks = 0; traks < 64; traks++)
        {
            unsigned char h[8];
            if (at + 8 > moov_end || at + 8 < at || !sl_tag_at(fd, at, h, 8)) break;
            uint32_t size = sl_tag_be(h, 4, false);
            if (size < 8 || size > moov_end - at) break;
            if (!memcmp(h + 4, "trak", 4) && sl_chapters_trak(fd, at + 8, at + size, &t))
            {
                if (pass == 0 && t.chap) { want = t.chap; break; }
                if (pass == 1 && t.id == want) { text = t; found = true; break; }
            }
            at += size;
        }
        if (!want) return 0;
    }
    if (!found || !text.timescale || !text.stts || !text.stsc || !text.stsz || !text.stco) return 0;

    uint32_t fixed, nsamples, nchunks, nstsc, nstts;
    if (!sl_chapters_u32(fd, text.stsz, text.stsz_end, 4, 0, &fixed) || !sl_chapters_u32(fd, text.stsz, text.stsz_end, 4, 1, &nsamples) ||
        !sl_chapters_u32(fd, text.stco, text.stco_end, 4, 0, &nchunks) || !sl_chapters_u32(fd, text.stsc, text.stsc_end, 4, 0, &nstsc) ||
        !sl_chapters_u32(fd, text.stts, text.stts_end, 4, 0, &nstts)) return 0;
    int n = 0;
    uint32_t sample = 0, stsc_i = 1, per = 0, first = 0, next_first = 0xffffffffu, stts_i = 0, stts_left = 0, delta = 0;
    uint64_t ticks = 0;
    int looked = 0;
    if (!nstsc || !sl_chapters_u32(fd, text.stsc, text.stsc_end, 8, 0, &first) || first != 1 ||
        !sl_chapters_u32(fd, text.stsc, text.stsc_end, 8, 1, &per)) return 0;
    if (nstsc > 1 && !sl_chapters_u32(fd, text.stsc, text.stsc_end, 8, 3, &next_first)) return 0;
    for (uint32_t chunk = 0; chunk < nchunks && sample < nsamples && n < max; chunk++)
    {
        while (chunk + 1 >= next_first)      /* the run of chunks this one is in */
        {
            if (!sl_chapters_u32(fd, text.stsc, text.stsc_end, 8, stsc_i * 3 + 1, &per)) return n;
            stsc_i++;
            next_first = 0xffffffffu;
            if (stsc_i < nstsc && (!sl_chapters_u32(fd, text.stsc, text.stsc_end, 8, stsc_i * 3, &next_first) || next_first <= chunk + 1)) return n;
        }
        if (!per || per > 4096) return n;
        uint32_t off, hi = 0;
        if (text.co64) { if (!sl_chapters_u32(fd, text.stco, text.stco_end, 8, chunk * 2, &hi) || !sl_chapters_u32(fd, text.stco, text.stco_end, 8, chunk * 2 + 1, &off) || hi) return n; }
        else if (!sl_chapters_u32(fd, text.stco, text.stco_end, 8, chunk, &off)) return n;
        for (uint32_t k = 0; k < per && sample < nsamples && n < max; k++, sample++)
        {
            if (++looked > SL_CHAPTERS_LOOK) return n;
            uint32_t size = fixed;
            if (!fixed && !sl_chapters_u32(fd, text.stsz, text.stsz_end, 12, sample, &size)) return n;
            unsigned char b[2 + 255];
            if (size >= 2 && off < file_end && size <= file_end - off)
            {
                uint32_t take = size < sizeof b ? size : (uint32_t)sizeof b;
                if (!sl_tag_at(fd, off, b, take)) return n;
                uint32_t len = sl_tag_be(b, 2, false);
                if (len > take - 2) len = take - 2;
                uint64_t ms = ticks * 1000 / text.timescale;
                out[n].start_ms = ms > 0xffffffffu ? 0xffffffffu : (uint32_t)ms;
                bool wide = len >= 2 && ((b[2] == 0xfe && b[3] == 0xff) || (b[2] == 0xff && b[3] == 0xfe));
                sl_chapter_text(b + 2, len, wide ? 1 : 3, out[n].title);
                n++;
            }
            off += size;
            while (!stts_left && stts_i < nstts)             /* how long this one lasts */
            {
                if (++looked > SL_CHAPTERS_LOOK) return n;
                if (!sl_chapters_u32(fd, text.stts, text.stts_end, 8, stts_i * 2, &stts_left) || !sl_chapters_u32(fd, text.stts, text.stts_end, 8, stts_i * 2 + 1, &delta)) return n;
                stts_i++;
            }
            if (!stts_left) return n;
            stts_left--;
            ticks += delta;
        }
    }
    return n;
}
static inline int sl_chapters_mp4(int fd, struct sl_chapter *out, int max)
{
    off_t len = lseek(fd, 0, SEEK_END);
    uint32_t a, e;
    if (len <= 0 || len > (off_t)0xfffffff0u || !sl_tag_mp4_child(fd, 0, (uint32_t)len, "moov", &a, &e)) return 0;
    int n = sl_chapters_track(fd, a, e, (uint32_t)len, out, max);
    return n ? n : sl_chapters_chpl(fd, a, e, out, max);
}

/* ---- MP3: ID3v2.3/2.4 CHAP frames */
static inline int sl_chapters_id3(int fd, const unsigned char *h, struct sl_chapter *out, int max)
{
    int ver = h[3], n = 0;
    uint32_t end = 10 + sl_tag_be(h + 6, 4, true), at = 10;
    if (ver < 3) return 0;
    if (h[5] & 0x40)
    {
        unsigned char x[4];
        if (!sl_tag_at(fd, 10, x, 4)) return 0;
        at += ver == 4 ? sl_tag_be(x, 4, true) : 4 + sl_tag_be(x, 4, false);
    }
    for (int looked = 0; at + 10 <= end && n < max && looked < SL_CHAPTERS_LOOK; looked++)
    {
        unsigned char f[10], b[512];
        if (!sl_tag_at(fd, at, f, 10) || !f[0]) break;
        uint32_t size = sl_tag_be(f + 4, 4, ver == 4);
        at += 10;
        if (size > end - at) break;
        if (!memcmp(f, "CHAP", 4) && size >= 18)
        {
            uint32_t take = size < sizeof b ? size : (uint32_t)sizeof b, p = 0;
            if (!sl_tag_at(fd, at, b, take)) break;
            while (p < take && b[p]) p++;    /* its name for itself */
            p++;
            if (p + 16 <= take)
            {
                out[n].start_ms = sl_tag_be(b + p, 4, false);
                out[n].title[0] = 0;
                p += 16;
                while (p + 11 <= take)       /* the frames inside it: the title is the one we want */
                {
                    uint32_t fs = sl_tag_be(b + p + 4, 4, ver == 4);
                    if (!b[p] || fs > take - p - 10) break;
                    if (!memcmp(b + p, "TIT2", 4) && fs > 1) { sl_chapter_text(b + p + 11, fs - 1, b[p + 10], out[n].title); break; }
                    p += 10 + fs;
                }
                n++;
            }
        }
        at += size;
    }
    for (int i = 1; i < n; i++)              /* frames may come in any order: by start */
        for (int k = i; k > 0 && out[k].start_ms < out[k - 1].start_ms; k--)
        { struct sl_chapter t = out[k]; out[k] = out[k - 1]; out[k - 1] = t; }
    return n;
}

/* The chapters in the file open on fd; how many (0: none, or one file that is one chapter). */
static inline int sl_chapters_read(int fd, struct sl_chapter *out, int max)
{
    unsigned char h[10];
    if (max <= 0 || !sl_tag_at(fd, 0, h, 10)) return 0;
    if (!memcmp(h, "ID3", 3) && h[3] >= 2 && h[3] <= 4) return sl_chapters_id3(fd, h, out, max);
    if (!memcmp(h + 4, "ftyp", 4)) return sl_chapters_mp4(fd, out, max);
    return 0;
}
#endif
