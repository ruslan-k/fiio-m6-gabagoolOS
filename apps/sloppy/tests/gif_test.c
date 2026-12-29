/* sloppy_gif.h: GIFs made here by a real LZW encoder (and, when given, one made by another
 * program) come out pixel for pixel; cut and damaged files never touch memory outside the
 * canvas. Run by tests/run-gif-test.sh. */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include "../sloppy_gif.h"

static unsigned char out[1 << 20];
static size_t on;
static void put(int c) { assert(on < sizeof out); out[on++] = (unsigned char)c; }
static void put16(int v) { put(v & 255); put(v >> 8 & 255); }

/* LZW as an encoder writes it: a growing table, codes packed low bit first, in sub-blocks */
static unsigned char blk[255];
static int blk_n;
static unsigned bitbuf;
static int bitn;
static void bits_out(int code, int size)
{
    bitbuf |= (unsigned)code << bitn;
    bitn += size;
    while (bitn >= 8)
    {
        blk[blk_n++] = bitbuf & 255;
        bitbuf >>= 8;
        bitn -= 8;
        if (blk_n == 255) { put(255); for (int i = 0; i < 255; i++) put(blk[i]); blk_n = 0; }
    }
}
static void lzw(const unsigned char *px, int n, int min)
{
    static short next[4096][256];
    const int clear = 1 << min, eoi = clear + 1;
    int avail = clear + 2, size = min + 1;
    put(min);
    blk_n = 0; bitbuf = 0; bitn = 0;
    memset(next, -1, sizeof next);
    bits_out(clear, size);
    int cur = px[0];
    for (int i = 1; i < n; i++)
    {
        int c = px[i];
        if (next[cur][c] >= 0) { cur = next[cur][c]; continue; }
        bits_out(cur, size);
        if (avail < 4096)
        {
            next[cur][c] = (short)avail++;
            if (avail > 1 << size && size < 12) size++;
        }
        else
        {
            bits_out(clear, size);
            memset(next, -1, sizeof next);
            avail = clear + 2;
            size = min + 1;
        }
        cur = c;
    }
    bits_out(cur, size);
    bits_out(eoi, size);
    if (bitn) { blk[blk_n++] = bitbuf & 255; }
    if (blk_n) { put(blk_n); for (int i = 0; i < blk_n; i++) put(blk[i]); }
    put(0);
}
static void header(int w, int h, const unsigned char *pal, int bits)
{
    on = 0;
    memcpy(out, "GIF89a", 6); on = 6;
    put16(w); put16(h);
    put(pal ? 0x80 | (bits - 1) : 0); put(0); put(0);
    if (pal) for (int i = 0; i < 3 << bits; i++) put(pal[i]);
}
static void gce(int disposal, int delay_cs, int transparent)
{
    put(0x21); put(0xf9); put(4);
    put(disposal << 2 | (transparent >= 0)); put16(delay_cs); put(transparent >= 0 ? transparent : 0); put(0);
}
/* px in drawing order: row by row, or the four interlace passes */
static void image(int x, int y, int w, int h, const unsigned char *px, int min, bool interlaced, const unsigned char *lpal, int lbits)
{
    static unsigned char tmp[512 * 512];
    put(0x2c); put16(x); put16(y); put16(w); put16(h);
    put((interlaced ? 0x40 : 0) | (lpal ? 0x80 | (lbits - 1) : 0));
    if (lpal) for (int i = 0; i < 3 << lbits; i++) put(lpal[i]);
    if (interlaced)
    {
        static const int st[4] = { 0, 4, 2, 1 }, sp[4] = { 8, 8, 4, 2 };
        int k = 0;
        for (int p = 0; p < 4; p++)
            for (int r = st[p]; r < h; r += sp[p]) { memcpy(tmp + k * w, px + r * w, (size_t)w); k++; }
        px = tmp;
    }
    lzw(px, w * h, min);
}
static char path[1024];
static int save(void)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0 && write(fd, out, on) == (ssize_t)on);
    return fd;
}
static uint16_t c565(const unsigned char *p) { return (uint16_t)((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3); }

int main(int argc, char **argv)
{
    snprintf(path, sizeof path, "%s/sloppy-gif-test.gif", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    static struct sl_gif g;
    static uint16_t canvas[512 * 512 + 64];
    static unsigned char px[512 * 512], pal[768];
    for (int i = 0; i < 256; i++) { pal[i * 3] = (unsigned char)(i * 7); pal[i * 3 + 1] = (unsigned char)(255 - i); pal[i * 3 + 2] = (unsigned char)(i * 13 + 5); }
    unsigned s = 12345;
#define RND() (s = s * 1103515245u + 12345u, (s >> 16) & 0x7fff)

    /* a frame that claims far more than the picture is refused at once, not walked; one a little over its edges is clipped */
    {
        memset(px, 1, 64);
        header(8, 8, pal, 2);
        size_t at = on;
        image(0, 0, 8, 8, px, 2, 0, NULL, 0);
        memset(out + at + 5, 0xff, 4);           /* 65535 x 65535 */
        put(0x3b);
        int fd = save();
        assert(sl_gif_open(&g, fd) == 0);
        assert(sl_gif_next(&g, canvas) == SL_GIF_BAD);
        close(fd);
        memset(px, 1, 100);
        header(8, 8, pal, 2);
        image(0, 0, 10, 10, px, 2, 0, NULL, 0);
        put(0x3b);
        fd = save();
        memset(canvas, 0xaa, sizeof canvas);
        assert(sl_gif_open(&g, fd) == 0 && sl_gif_next(&g, canvas) == 100 && canvas[63] == c565(pal + 3) && canvas[64] == 0xaaaa);
        close(fd);
        printf("a frame far larger than its picture: refused\n");
    }

    /* stills of every colour depth, plain and interlaced, smooth and noisy (the table fills and clears) */
    for (int bits = 1; bits <= 8; bits++)
        for (int kind = 0; kind < 4; kind++)
        {
            int w = 37 + bits * 11 + kind, h = 29 + bits * 13, n = 1 << bits, min = bits < 2 ? 2 : bits;
            if (kind == 3) { w = 300; h = 260; }
            for (int i = 0; i < w * h; i++)
                px[i] = (unsigned char)(kind == 0 ? (i % w + i / w) * n / (w + h) : kind == 1 ? (int)(RND() % (unsigned)n) : kind == 2 ? ((i / 7) % n) : (int)(RND() % (unsigned)n));
            header(w, h, pal, bits);
            image(0, 0, w, h, px, min, kind & 1, NULL, 0);
            put(0x3b);
            int fd = save();
            assert(sl_gif_open(&g, fd) == 0 && g.w == w && g.h == h);
            memset(canvas, 0xaa, sizeof canvas);
            assert(sl_gif_next(&g, canvas) == 100 && g.frames == 1);
            for (int i = 0; i < w * h; i++) assert(canvas[i] == c565(pal + px[i] * 3));
            assert(canvas[w * h] == 0xaaaa);
            assert(sl_gif_next(&g, canvas) == SL_GIF_END);
            close(fd);
        }

    /* an animation: a full first frame, then small frames at a place, with a clear colour, their own
     * colour table, delays, "clear to the background" and a loop block; rewound, it plays the same again */
    {
        int w = 64, h = 48;
        unsigned char lpal[12] = { 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255 };
        for (int i = 0; i < w * h; i++) px[i] = (unsigned char)(i % 5);
        header(w, h, pal, 3);
        put(0x21); put(0xff); put(11); memcpy(out + on, "NETSCAPE2.0", 11); on += 11; put(3); put(1); put16(0); put(0);
        put(0x21); put(0xfe); put(5); memcpy(out + on, "hello", 5); on += 5; put(0);   /* a comment, stepped over */
        gce(1, 7, -1);
        image(0, 0, w, h, px, 3, false, NULL, 0);
        unsigned char f2[20 * 10];
        for (int i = 0; i < 200; i++) f2[i] = (unsigned char)(i % 3 == 0 ? 2 : i % 4);   /* 2 is clear */
        gce(2, 25, 2);
        image(10, 8, 20, 10, f2, 2, false, lpal, 2);
        unsigned char f3[8 * 8];
        memset(f3, 1, sizeof f3);
        gce(0, 0, -1);
        image(60, 44, 8, 8, f3, 3, true, NULL, 0);   /* hangs over the canvas's corner: clipped */
        put(0x3b);
        int fd = save();
        assert(sl_gif_open(&g, fd) == 0);
        g.bg = 0x1234;
        for (int round = 0; round < 2; round++)
        {
            memset(canvas, 0, sizeof canvas);
            canvas[w * h] = 0xbeef;
            assert(sl_gif_next(&g, canvas) == 70);
            for (int i = 0; i < w * h; i++) assert(canvas[i] == c565(pal + px[i] * 3));
            assert(sl_gif_next(&g, canvas) == 250 && g.animated_hint);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    bool in = x >= 10 && x < 30 && y >= 8 && y < 18;
                    int v = in ? f2[(y - 8) * 20 + x - 10] : -1;
                    uint16_t want = in && v != 2 ? c565(lpal + v * 3) : c565(pal + px[y * w + x] * 3);
                    assert(canvas[y * w + x] == want);
                }
            assert(sl_gif_next(&g, canvas) == 100 && g.frames == 3);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    uint16_t want = x >= 60 && y >= 44 ? c565(pal + 3) : x >= 10 && x < 30 && y >= 8 && y < 18 ? 0x1234 : c565(pal + px[y * w + x] * 3);
                    assert(canvas[y * w + x] == want);
                }
            assert(canvas[w * h] == 0xbeef);
            assert(sl_gif_next(&g, canvas) == SL_GIF_END);
            assert(sl_gif_rewind(&g));
        }
        close(fd);

        /* cut anywhere: what was read is drawn, nothing outside the canvas is touched, and it ends */
        size_t whole = on;
        for (size_t cut = 0; cut < whole; cut += cut < 80 ? 1 : 7)
        {
            on = cut;
            fd = save();
            memset(canvas, 0, sizeof canvas);
            canvas[w * h] = 0xbeef;
            if (sl_gif_open(&g, fd) == 0)
            {
                int r, frames = 0;
                while ((r = sl_gif_next(&g, canvas)) >= 0) assert(++frames <= 3);
                assert(r == SL_GIF_END || (r == SL_GIF_BAD && frames == 0));
            }
            assert(canvas[w * h] == 0xbeef);
            close(fd);
        }
        on = whole;
        /* damaged: any bytes changed, thousands of ways */
        static unsigned char good[1 << 16];
        assert(whole < sizeof good);
        memcpy(good, out, whole);
        for (int round = 0; round < 8000; round++)
        {
            memcpy(out, good, whole);
            on = whole;
            int hits = 1 + RND() % 6;
            for (int k = 0; k < hits; k++) { size_t at = RND() % whole; out[at] = (unsigned char)RND(); }
            if (round % 5 == 0) on = 1 + RND() % whole;
            fd = save();
            canvas[512 * 512] = 0xbeef;
            if (sl_gif_open(&g, fd) == 0 && g.w <= 512 && g.h <= 512)
            {
                int frames = 0;
                while (sl_gif_next(&g, canvas) >= 0) assert(++frames < 20000);
            }
            assert(canvas[512 * 512] == 0xbeef);
            close(fd);
        }
    }
    /* not a GIF, an empty one, one too big, one with no frames */
    {
        on = 0; memcpy(out, "GIF90a\1\0\1\0\0\0\0", 13); on = 13;
        int fd = save(); assert(sl_gif_open(&g, fd) == -1); close(fd);
        on = 3; fd = save(); assert(sl_gif_open(&g, fd) == -1); close(fd);
        header(5000, 10, NULL, 0); fd = save(); assert(sl_gif_open(&g, fd) == -1); close(fd);
        header(0, 10, NULL, 0); fd = save(); assert(sl_gif_open(&g, fd) == -1); close(fd);
        header(4, 4, pal, 2); put(0x3b); fd = save();
        assert(sl_gif_open(&g, fd) == 0 && sl_gif_next(&g, canvas) == SL_GIF_BAD); close(fd);
    }
    /* a GIF another program made, beside the same picture as plain pixels (P6): the same to 5-6-5 */
    if (argc == 3)
    {
        int fd = open(argv[1], O_RDONLY);
        FILE *f = fopen(argv[2], "rb");
        int w = 0, h = 0, max = 0;
        assert(fd >= 0 && f && fscanf(f, "P6 %d %d %d", &w, &h, &max) == 3 && max == 255 && fgetc(f) != EOF);
        assert(sl_gif_open(&g, fd) == 0 && g.w == w && g.h == h && w * h <= 512 * 512);
        assert(sl_gif_next(&g, canvas) >= 0);
        for (int i = 0; i < w * h; i++)
        {
            unsigned char rgb[3];
            assert(fread(rgb, 1, 3, f) == 3);
            assert(canvas[i] == c565(rgb));
        }
        fclose(f); close(fd);
        printf("gif: another program's file read pixel for pixel (%d x %d)\n", w, h);
    }
    unlink(path);
    puts("gif: PASS");
    return 0;
}
