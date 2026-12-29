/* Lyrics in MP4, Ogg and APE tags: cc -fsanitize=address,undefined taglyrics_more_test.c */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include "../sloppy_taglyrics.h"

static unsigned char file[3 * 1024 * 1024], out[8192];
static size_t flen;
static const char *path;

static void put(const void *p, size_t n) { assert(flen + n <= sizeof file); memcpy(file + flen, p, n); flen += n; }
static void be32(uint32_t v) { unsigned char b[4] = { v >> 24, v >> 16, v >> 8, v }; put(b, 4); }
static void le32(uint32_t v) { unsigned char b[4] = { v, v >> 8, v >> 16, v >> 24 }; put(b, 4); }
static size_t run(void)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(file, 1, flen, f) == flen);
    fclose(f);
    int fd = open(path, O_RDONLY);
    memset(out, 0, sizeof out);
    size_t n = sl_tag_lyrics(fd, out, sizeof out);
    close(fd);
    remove(path);
    return n;
}
/* an atom around what cb writes */
static size_t atom_open(const char *type) { size_t at = flen; be32(0); put(type, 4); return at; }
static void atom_close(size_t at) { uint32_t s = (uint32_t)(flen - at); file[at] = s >> 24; file[at + 1] = s >> 16; file[at + 2] = s >> 8; file[at + 3] = s; }

static void mp4(bool meta_version, bool moov_last, const char *words)
{
    flen = 0;
    size_t a = atom_open("ftyp"); put("M4A \0\0\0\0", 8); atom_close(a);
    if (moov_last) { a = atom_open("mdat"); for (int i = 0; i < 5000; i++) put("\0", 1); atom_close(a); }
    size_t moov = atom_open("moov");
    a = atom_open("mvhd"); for (int i = 0; i < 100; i++) put("\0", 1); atom_close(a);
    size_t udta = atom_open("udta"), meta = atom_open("meta");
    if (meta_version) be32(0);
    a = atom_open("hdlr"); for (int i = 0; i < 25; i++) put("\0", 1); atom_close(a);
    size_t ilst = atom_open("ilst");
    a = atom_open("covr"); size_t d = atom_open("data"); be32(13); be32(0); for (int i = 0; i < 70000; i++) put("\xff", 1); atom_close(d); atom_close(a);
    a = atom_open("\251nam"); d = atom_open("data"); be32(1); be32(0); put("Title", 5); atom_close(d); atom_close(a);
    if (words) { a = atom_open("\251lyr"); d = atom_open("data"); be32(1); be32(0); put(words, strlen(words)); atom_close(d); atom_close(a); }
    atom_close(ilst); atom_close(meta); atom_close(udta); atom_close(moov);
    if (!moov_last) { a = atom_open("mdat"); for (int i = 0; i < 5000; i++) put("\0", 1); atom_close(a); }
}

/* Ogg pages holding these packets for one stream, each page at most max_segs pieces */
static void ogg_pages(uint32_t serial, const unsigned char **pk, const size_t *len, int npk, int max_segs)
{
    unsigned char lace[255]; int nl = 0; size_t body = flen;   /* body bytes gathered in a side buffer */
    static unsigned char side[3 * 1024 * 1024]; size_t sl = 0;
    (void)body;
    #define FLUSH() do { put("OggS\0\0", 6); for (int z = 0; z < 8; z++) put("\0", 1); le32(serial); le32(0); le32(0); \
        unsigned char c = (unsigned char)nl; put(&c, 1); put(lace, (size_t)nl); put(side, sl); nl = 0; sl = 0; } while (0)
    for (int p = 0; p < npk; p++)
    {
        size_t left = len[p], at = 0;
        for (;;)
        {
            size_t take = left < 255 ? left : 255;
            lace[nl++] = (unsigned char)take;
            memcpy(side + sl, pk[p] + at, take); sl += take; at += take; left -= take;
            bool last = take < 255;
            if (nl == max_segs || (last && p == 0)) FLUSH();   /* the first packet has a page to itself */
            if (last) break;
        }
    }
    if (nl) FLUSH();
    #undef FLUSH
}
static size_t comments(unsigned char *b, const char *magic, size_t mlen, size_t cover, const char *key, const char *words)
{
    size_t n = 0;
    #define L32(v) do { uint32_t x = (uint32_t)(v); b[n++] = x; b[n++] = x >> 8; b[n++] = x >> 16; b[n++] = x >> 24; } while (0)
    memcpy(b, magic, mlen); n = mlen;
    L32(6); memcpy(b + n, "vendor", 6); n += 6;
    L32(words ? 4 : 3);
    L32(11); memcpy(b + n, "TITLE=Hello", 11); n += 11;
    L32(23 + cover); memcpy(b + n, "METADATA_BLOCK_PICTURE=", 23); n += 23; memset(b + n, 'A', cover); n += cover;
    L32(2); memcpy(b + n, "A=", 2); n += 2;                  /* shorter than any key we look for */
    if (words) { size_t k = strlen(key), w = strlen(words); L32(k + w); memcpy(b + n, key, k); n += k; memcpy(b + n, words, w); n += w; }
    #undef L32
    return n;
}
static void ogg(const char *first, size_t flen1, const char *magic, size_t mlen, size_t cover, const char *key, const char *words, int max_segs, bool other_stream)
{
    static unsigned char c[2 * 1024 * 1024], audio[600];
    size_t cn = comments(c, magic, mlen, cover, key, words);
    memset(audio, 0x55, sizeof audio);
    const unsigned char *pk[3] = { (const unsigned char *)first, c, audio };
    size_t len[3] = { flen1, cn, sizeof audio };
    flen = 0;
    ogg_pages(7, pk, len, 1, max_segs);
    if (other_stream) { const unsigned char *o[1] = { audio }; size_t ol[1] = { 300 }; ogg_pages(9, o, ol, 1, max_segs); }
    ogg_pages(7, pk + 1, len + 1, 2, max_segs);
}

static void ape(bool id3v1, bool id3v2_first, const char *key, const char *words)
{
    flen = 0;
    if (id3v2_first)                         /* an ID3v2 tag with a title only */
    {
        put("ID3\x03\x00\x00\x00\x00\x00\x0f", 10); put("TIT2\x00\x00\x00\x05\x00\x00\x00" "Song", 15);
    }
    for (int i = 0; i < 3000; i++) put("\xaa", 1);            /* the music */
    size_t items = flen;
    le32(5); le32(0); put("Title\0Hello", 11);
    if (words) { le32((uint32_t)strlen(words)); le32(0); put(key, strlen(key) + 1); put(words, strlen(words)); }
    le32(4); le32(0); put("Year\0" "1999", 9);
    uint32_t size = (uint32_t)(flen - items) + 32;
    put("APETAGEX", 8); le32(2000); le32(size); le32(words ? 3 : 2); le32(0); for (int i = 0; i < 8; i++) put("\0", 1);
    if (id3v1) { put("TAG", 3); for (int i = 0; i < 125; i++) put("\0", 1); }
}

int main(void)
{
    static char p[1024];
    snprintf(p, sizeof p, "%s/sloppy-taglyrics-more.bin", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    path = p;
    const char *w = "[00:12.50]caf\xc3\xa9\n[00:15.00]second line";

    /* MP4: the usual shape, a cover before the words */
    mp4(true, false, w); assert(run() == strlen(w) && !strcmp((char *)out, w));
    /* the tags after the music, and QuickTime's meta with no version */
    mp4(true, true, w); assert(run() == strlen(w) && !strcmp((char *)out, w));
    mp4(false, true, w); assert(run() == strlen(w) && !strcmp((char *)out, w));
    /* none */
    mp4(true, false, NULL); assert(run() == 0);
    /* cut short inside the tags: nothing, and no read past the end */
    mp4(true, false, w); flen -= 5020; assert(run() == 0);
    /* an atom size that points past the file */
    mp4(true, false, w); file[0] = 0x7f; assert(run() == 0);

    /* Opus: a 900 KB cover in the comments ahead of the words, pages of every size */
    for (int segs = 1; segs <= 255; segs += segs < 4 ? 1 : 83)
    {
        ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, 900000, "LYRICS=", w, segs, false);
        assert(run() == strlen(w) && !strcmp((char *)out, w));
    }
    /* Vorbis, any case of the key, another stream's page between ours */
    ogg("\001vorbis.......................", 30, "\003vorbis", 7, 40000, "UnsyncedLyrics=", w, 17, true);
    assert(run() == strlen(w) && !strcmp((char *)out, w));
    ogg("\001vorbis.......................", 30, "\003vorbis", 7, 0, "SYNCEDLYRICS=", w, 255, false);
    assert(run() == strlen(w) && !strcmp((char *)out, w));
    /* comments that end exactly on a 255-byte piece */
    for (size_t pad = 0; pad < 300; pad += 7)
    {
        ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, pad, "LYRICS=", w, 255, false);
        assert(run() == strlen(w) && !strcmp((char *)out, w));
    }
    /* no words; and a comment count that lies */
    ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, 5000, NULL, NULL, 255, false); assert(run() == 0);
    ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, 5000, NULL, NULL, 255, false);
    { size_t at = 0; while (memcmp(file + at, "OpusTags", 8)) at++; file[at + 8 + 4 + 6] = 0xff; file[at + 8 + 4 + 7] = 0xff; }
    assert(run() == 0);
    /* cut in the middle of the comments */
    ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, 900000, "LYRICS=", w, 255, false); flen = 400000; assert(run() == 0);
    /* words longer than the room given: cut to it, no overrun */
    { static char big[20000]; memset(big, 'x', sizeof big - 1);
      ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, 10, "LYRICS=", big, 255, false);
      assert(run() == sizeof out - 1 && out[sizeof out - 2] == 'x'); }

    /* APE: at the very end, before an ID3v1 tag, and behind an MP3's ID3v2 that has no words */
    ape(false, false, "Lyrics", w); assert(run() == strlen(w) && !strcmp((char *)out, w));
    ape(true, false, "LYRICS", w); assert(run() == strlen(w) && !strcmp((char *)out, w));
    ape(true, true, "UnsyncedLyrics", w); assert(run() == strlen(w) && !strcmp((char *)out, w));
    ape(true, true, "Lyrics", NULL); assert(run() == 0);
    /* an item length that runs past the tag */
    ape(false, false, "Lyrics", w); { size_t at = flen - 32 - 9 - strlen(w) - 7 - 8; file[at + 2] = 0x7f; } assert(run() == 0);
    /* a tiny file, an empty file */
    flen = 20; memset(file, 0, 20); assert(run() == 0);
    flen = 0; assert(run() == 0);
    /* fuzz: flipped bytes and cut files of each kind must never read out of bounds or hang */
    srand(7);
    for (int round = 0; round < 6000; round++)
    {
        switch (round % 3)
        {
            case 0: mp4(round & 4, round & 8, w); break;
            case 1: ogg("OpusHead\1\2\0\0\0\0\0\0\0\0\0", 19, "OpusTags", 8, (size_t)(rand() % 3000), "LYRICS=", w, 1 + rand() % 255, round & 16); break;
            default: ape(round & 4, round & 8, "Lyrics", w); break;
        }
        for (int k = rand() % 6; k >= 0; k--) file[(size_t)rand() % flen] = (unsigned char)rand();
        if (round % 5 == 0) flen = (size_t)rand() % flen;
        size_t n = run();
        assert(n < sizeof out);
    }
    puts("taglyrics more: PASS");
    return 0;
}
