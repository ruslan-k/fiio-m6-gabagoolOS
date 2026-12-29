/* Chapter marks in MP4 and MP3: cc -fsanitize=address,undefined chapters_test.c [real files...] */
#include <time.h>
#include <assert.h>
#include <stdio.h>
#include <fcntl.h>
#include "../sloppy_chapters.h"

static unsigned char file[400000];
static size_t flen;
static const char *path;
static struct sl_chapter ch[64];

static void put(const void *p, size_t n) { assert(flen + n <= sizeof file); memcpy(file + flen, p, n); flen += n; }
static void zeros(size_t n) { assert(flen + n <= sizeof file); memset(file + flen, 0, n); flen += n; }
static void be32(uint32_t v) { unsigned char b[4] = { v >> 24, v >> 16, v >> 8, v }; put(b, 4); }
static void be16(uint32_t v) { unsigned char b[2] = { v >> 8, v }; put(b, 2); }
static size_t open_(const char *t) { size_t at = flen; be32(0); put(t, 4); return at; }
static void close_(size_t at) { uint32_t s = (uint32_t)(flen - at); file[at] = s >> 24; file[at + 1] = s >> 16; file[at + 2] = s >> 8; file[at + 3] = s; }
static void poke32(size_t at, uint32_t v) { file[at] = v >> 24; file[at + 1] = v >> 16; file[at + 2] = v >> 8; file[at + 3] = v; }
static int run(int max)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(file, 1, flen, f) == flen);
    fclose(f);
    int fd = open(path, O_RDONLY);
    memset(ch, 0x7e, sizeof ch);
    int n = sl_chapters_read(fd, ch, max);
    close(fd);
    remove(path);
    return n;
}

static const char *const titles[5] = { "Opening", "Chapter 1", "Caf\xc3\xa9 scene", "", "The End" };
static const uint32_t starts[5] = { 0, 61500, 3600000, 7200250, 36000000 };   /* the last at ten hours */

/* mode: samples a chunk (0: a mix), wide: UTF-16 titles, v1: 64-bit times in the heads, chpl too, no_track */
static void mp4(int per_chunk, bool wide, bool v1, bool chpl, bool track)
{
    flen = 0;
    size_t a = open_("ftyp"); put("M4B \0\0\0\0", 8); close_(a);
    size_t mdat = open_("mdat"); zeros(1000);
    uint32_t off[5], size[5];
    for (int i = 0; i < 5; i++)
    {
        off[i] = (uint32_t)flen;
        if (wide) { size_t n = strlen(titles[i]); size_t at = flen; be16(0); put("\xfe\xff", 2);
                    for (size_t k = 0; k < n; k++) { unsigned char u = (unsigned char)titles[i][k]; if (u == 0xc3) u = (unsigned char)(0xc0 | (titles[i][++k] & 0x3f)); unsigned char c[2] = { 0, u }; put(c, 2); }
                    file[at] = (unsigned char)((flen - at - 2) >> 8); file[at + 1] = (unsigned char)(flen - at - 2); }
        else { be16((uint32_t)strlen(titles[i])); put(titles[i], strlen(titles[i])); }
        put("\0\0\0\x0c" "encd" "\0\0\1\0", 12);          /* the atom players add after the words */
        size[i] = (uint32_t)flen - off[i];
        if (per_chunk == 1 || (per_chunk == 0 && i != 1 && i != 2)) zeros(37);   /* chunks apart, except where they share one */
    }
    close_(mdat);
    size_t moov = open_("moov");
    for (int tr = 0; tr < 2; tr++)           /* the sound, naming track 2 as its chapters; then the chapter text */
    {
        if (tr == 1 && !track) break;
        size_t trak = open_("trak"), x = open_("tkhd");
        be32(v1 ? 0x01000000 : 0); zeros(v1 ? 16 : 8); be32(tr + 1); zeros(60); close_(x);
        if (tr == 0 && track) { x = open_("tref"); size_t y = open_("chap"); be32(2); close_(y); close_(x); }
        size_t mdia = open_("mdia");
        x = open_("mdhd"); be32(v1 ? 0x01000000 : 0); zeros(v1 ? 16 : 8); be32(1000); zeros(v1 ? 12 : 8); close_(x);
        size_t minf = open_("minf"), stbl = open_("stbl");
        if (tr == 1)
        {
            x = open_("stts"); be32(0); be32(4);
            for (int i = 0; i < 4; i++) { be32(1); be32(starts[i + 1] - starts[i]); } close_(x);
            x = open_("stsc"); be32(0);
            if (per_chunk == 1) { be32(1); be32(1); be32(1); be32(1); }
            else if (per_chunk == 5) { be32(1); be32(1); be32(5); be32(1); }
            else { be32(3); be32(1); be32(1); be32(1); be32(2); be32(2); be32(1); be32(3); be32(1); be32(1); }   /* 1, then 2 together, then 1 each */
            close_(x);
            x = open_("stsz"); be32(0); be32(0); be32(5); for (int i = 0; i < 5; i++) be32(size[i]); close_(x);
            x = open_("stco"); be32(0);
            if (per_chunk == 1) { be32(5); for (int i = 0; i < 5; i++) be32(off[i]); }
            else if (per_chunk == 5) { be32(1); be32(off[0]); }
            else { be32(4); be32(off[0]); be32(off[1]); be32(off[3]); be32(off[4]); }
            close_(x);
        }
        else { x = open_("stts"); be32(0); be32(1); be32(100); be32(1024); close_(x); }
        close_(stbl); close_(minf); close_(mdia); close_(trak);
    }
    if (chpl)
    {
        size_t udta = open_("udta"), x = open_("chpl");
        be32(0x01000000); be32(0); put("\3", 1);
        for (int i = 0; i < 3; i++) { uint64_t t = (uint64_t)starts[i] * 10000; be32((uint32_t)(t >> 32)); be32((uint32_t)t); unsigned char l = (unsigned char)(strlen(titles[i]) + 2); put(&l, 1); put("N:", 2); put(titles[i], strlen(titles[i])); }
        close_(x); close_(udta);
    }
    close_(moov);
}
/* a chapter track that claims two thousand million entries, none of them a chapter: of a byte each, or
 * after 45000 that last no time */
static void crafted(bool notime)
{
    flen = 0;
    size_t a = open_("ftyp"); put("M4B \0\0\0\0", 8); close_(a);
    size_t moov = open_("moov");
    for (int tr = 0; tr < 2; tr++)
    {
        size_t trak = open_("trak"), x = open_("tkhd"); be32(0); zeros(8); be32(tr + 1); zeros(60); close_(x);
        if (!tr) { x = open_("tref"); size_t y = open_("chap"); be32(2); close_(y); close_(x); }
        size_t mdia = open_("mdia"); x = open_("mdhd"); be32(0); zeros(8); be32(1000); zeros(8); close_(x);
        size_t minf = open_("minf"), stbl = open_("stbl");
        if (tr)
        {
            x = open_("stts"); be32(0);
            if (notime) { be32(45000); zeros(45000 * 8); } else { be32(1); be32(0x7fffffff); be32(1); }
            close_(x);
            x = open_("stsc"); be32(0); be32(1); be32(1); be32(4096); be32(1); close_(x);
            x = open_("stsz"); be32(0); be32(1); be32(0x7fffffff); close_(x);
            x = open_("stco"); be32(0); be32(notime ? 1 : 90000); zeros(notime ? 4 : 90000 * 4); close_(x);
        }
        close_(stbl); close_(minf); close_(mdia); close_(trak);
    }
    close_(moov);
}
static void check_track(void)
{
    assert(run(64) == 5);
    for (int i = 0; i < 5; i++)
    {
        if (ch[i].start_ms != starts[i] || strcmp(ch[i].title, titles[i])) printf("chapter %d: %u ms '%s', wanted %u ms '%s'\n", i, (unsigned)ch[i].start_ms, ch[i].title, (unsigned)starts[i], titles[i]);
        assert(ch[i].start_ms == starts[i] && !strcmp(ch[i].title, titles[i]));
    }
}

static void id3(int ver)
{
    static const int order[4] = { 2, 0, 3, 1 };
    flen = 0; put("ID3", 3); unsigned char v[3] = { (unsigned char)ver, 0, 0 }; put(v, 3); be32(0);
    put("TIT2", 4); be32(6); be16(0); put("\0Album", 6);
    for (int k = 0; k < 4; k++)
    {
        int i = order[k];
        size_t f = flen; put("CHAP", 4); be32(0); be16(0);
        char id[8]; snprintf(id, sizeof id, "ch%d", i); put(id, strlen(id) + 1);
        be32(starts[i]); be32(starts[i] + 5); be32(0xffffffffu); be32(0xffffffffu);
        if (i == 3) { put("TIT3", 4); be32(4); be16(0); put("\0sub", 4); }      /* another frame first */
        if (i == 2) { put("TIT2", 4); be32(1 + 2 + 8); be16(0); put("\1\xff\xfe" "C\0" "a\0" "f\0" "\xe9\0", 11); }
        else { put("TIT2", 4); be32((uint32_t)strlen(titles[i]) + 1); be16(0); put("\3", 1); put(titles[i], strlen(titles[i])); }
        uint32_t s = (uint32_t)(flen - f - 10);
        if (ver == 4) { file[f + 4] = s >> 21 & 0x7f; file[f + 5] = s >> 14 & 0x7f; file[f + 6] = s >> 7 & 0x7f; file[f + 7] = s & 0x7f; } else poke32(f + 4, s);
    }
    zeros(50);
    uint32_t s = (uint32_t)flen - 10; file[6] = s >> 21 & 0x7f; file[7] = s >> 14 & 0x7f; file[8] = s >> 7 & 0x7f; file[9] = s & 0x7f;
    put("\xff\xfb music", 8);
}

int main(int argc, char **argv)
{
    static char p[1024];
    snprintf(p, sizeof p, "%s/sloppy-chapters-test.bin", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    path = p;
    for (int i = 1; i < argc; i++)           /* real files: say what is in them */
    {
        int fd = open(argv[i], O_RDONLY), n = fd >= 0 ? sl_chapters_read(fd, ch, 64) : -1;
        if (fd >= 0) close(fd);
        printf("%s: %d\n", argv[i], n);
        for (int k = 0; k < n; k++) printf("  %u ms  %s\n", (unsigned)ch[k].start_ms, ch[k].title);
    }
    /* the chapter track: one to a chunk, all in one chunk, a mix; plain and UTF-16; both head versions */
    for (int v1 = 0; v1 < 2; v1++)
        for (int wide = 0; wide < 2; wide++)
        {
            mp4(1, wide, v1, false, true); check_track();
            mp4(5, wide, v1, false, true); check_track();
            mp4(0, wide, v1, true, true); check_track();       /* the track wins over the list */
        }
    /* only as many as there is room for */
    mp4(1, false, false, false, true); assert(run(3) == 3 && ch[2].start_ms == starts[2] && (unsigned char)ch[3].title[0] == 0x7e);
    /* Nero's list alone */
    mp4(1, false, false, true, false);
    assert(run(64) == 3 && ch[1].start_ms == starts[1] && !strcmp(ch[2].title, "N:Caf\xc3\xa9 scene"));
    /* no chapters at all */
    mp4(1, false, false, false, false); assert(run(64) == 0);
    /* MP3: frames out of order, a UTF-16 title, another frame before the title, both versions */
    for (int ver = 3; ver <= 4; ver++)
    {
        id3(ver);
        assert(run(64) == 4);
        for (int i = 0; i < 4; i++) assert(ch[i].start_ms == starts[i]);
        assert(!strcmp(ch[0].title, "Opening") && !strcmp(ch[2].title, "Caf\xc3\xa9") && !strcmp(ch[3].title, ""));
    }
    /* a title longer than the room is cut on a whole letter */
    { unsigned char longt[400]; for (int i = 0; i < 400; i += 2) { longt[i] = 0xc3; longt[i + 1] = 0xa9; }
      char o[SL_CHAPTER_TITLE]; sl_chapter_text(longt, sizeof longt, 3, o);
      size_t l = strlen(o); assert(l < SL_CHAPTER_TITLE && l % 2 == 0 && l >= SL_CHAPTER_TITLE - 3); }
    for (int k = 0; k < 2; k++)              /* and the page that waits for it doesn't wait long */
    {
        crafted(k);
        clock_t t0 = clock();
        int n = run(64);
        double ms = (double)(clock() - t0) * 1000 / CLOCKS_PER_SEC;
        if (n || ms > 60) { printf("chapters: FAIL: a crafted file gave %d chapters in %.0f ms\n", n, ms); return 1; }
    }
    /* an MP3's tag full of empty frames, the same */
    flen = 0; put("ID3\3\0\0", 6); { uint32_t l = 390000; unsigned char z[4] = { l >> 21 & 127, l >> 14 & 127, l >> 7 & 127, l & 127 }; put(z, 4); }
    while (flen + 10 <= 390000) put("TXXX\0\0\0\0\0\0", 10);
    { clock_t t0 = clock(); int n = run(64); double ms = (double)(clock() - t0) * 1000 / CLOCKS_PER_SEC;
      if (n || ms > 60) { printf("chapters: FAIL: empty frames gave %d chapters in %.0f ms\n", n, ms); return 1; } }
    /* fuzz: flipped bytes and cut files never read out of bounds, hang or claim more than there is room for */
    srand(11);
    for (int round = 0; round < 8000; round++)
    {
        if (round % 3 == 2) id3(3 + (round & 1)); else mp4(round % 5 == 0 ? 5 : round & 1, round & 2, round & 4, round & 8, !(round & 16));
        for (int k = rand() % 6; k >= 0; k--) file[(size_t)rand() % flen] = (unsigned char)rand();
        if (round % 5 == 0) flen = 1 + (size_t)rand() % flen;
        int n = run(7);
        assert(n >= 0 && n <= 7);
        for (int i = 0; i < n; i++) assert(strlen(ch[i].title) < SL_CHAPTER_TITLE);
    }
    puts("chapters: PASS");
    return 0;
}
