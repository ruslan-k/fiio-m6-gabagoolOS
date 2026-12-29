/* GabagoolOS: a GIF read a frame at a time from an open file, for the start picture. GPLv2+.
 *
 * Header only, no LVGL and no firmware headers: read, lseek and the C library, so it builds and is
 * tested on a computer (tests/gif_test.c). GIF87a and GIF89a: global and local colour tables,
 * interlaced frames, transparency, the frame's place on the canvas, its delay, and what becomes
 * of it before the next ("leave it" and "clear it to the background"; "put back what was there"
 * is treated as "clear it", which needs no second canvas).
 *
 * The caller owns the memory: one struct sl_gif (about 21 KB: the LZW table and a read buffer)
 * and a canvas of width x height RGB565 pixels, which each frame is drawn over. Nothing is
 * allocated here and no frame is ever held whole in its compressed or indexed form, so a long
 * animation costs what its first frame does.
 *
 *     struct sl_gif *g = malloc(sizeof *g);
 *     if (sl_gif_open(g, fd) == 0 && g->w <= 480 && g->h <= 800) {
 *         uint16_t *canvas = calloc((size_t)g->w * g->h, 2);
 *         int ms;
 *         while ((ms = sl_gif_next(g, canvas)) >= 0) show(canvas, ms);
 *     }
 *
 * A damaged or cut file never reads or writes outside the canvas: a frame ends where its data
 * does, and what was drawn stays. */
#ifndef SLOPPY_GIF_H
#define SLOPPY_GIF_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define SL_GIF_MAX_SIDE 4096             /* a canvas larger than this each way is refused */
#define SL_GIF_END      (-1)             /* sl_gif_next: no more frames */
#define SL_GIF_BAD      (-2)             /* sl_gif_next: not a frame, and none was drawn yet */

/* where its bytes come from, for a program that has them in two places (tools/r1_patcher/start_picture.c) */
#ifndef SL_GIF_READ
#define SL_GIF_READ read
#define SL_GIF_SEEK lseek
#endif

struct sl_gif
{
    int fd;
    int w, h;                            /* the canvas */
    int frames;                          /* drawn so far, since open or rewind */
    uint16_t bg;                         /* what "clear it to the background" paints (RGB565); 0 unless set */
    bool animated_hint;                  /* a NETSCAPE loop block or a delay was seen */
    /* private */
    off_t first;                         /* where the blocks begin */
    uint8_t gct[768];
    int gct_n;
    int disp, dx, dy, dw, dh;            /* the last frame's disposal and place */
    uint8_t buf[4096];
    int pos, len;
    bool eof;
    uint16_t prefix[4096];
    uint8_t suffix[4096], stack[4097];
    uint16_t pal[256];
};

static inline int sl_gif_byte(struct sl_gif *g)
{
    if (g->pos >= g->len)
    {
        if (g->eof) return -1;
        ssize_t r = SL_GIF_READ(g->fd, g->buf, sizeof g->buf);
        if (r <= 0) { g->eof = true; return -1; }
        g->len = (int)r;
        g->pos = 0;
    }
    return g->buf[g->pos++];
}
static inline bool sl_gif_bytes(struct sl_gif *g, uint8_t *out, int n)
{
    for (int i = 0; i < n; i++)
    {
        int c = sl_gif_byte(g);
        if (c < 0) return false;
        if (out) out[i] = (uint8_t)c;
    }
    return true;
}
/* the data sub-blocks up to their terminator, unread */
static inline bool sl_gif_skip_blocks(struct sl_gif *g)
{
    for (;;)
    {
        int n = sl_gif_byte(g);
        if (n < 0) return false;
        if (n == 0) return true;
        if (!sl_gif_bytes(g, NULL, n)) return false;
    }
}
static inline uint16_t sl_gif_565(const uint8_t *rgb)
{
    return (uint16_t)((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | rgb[2] >> 3);
}

/* 0 when fd holds a GIF this can draw (its size is in g->w, g->h); -1 otherwise. The file is
 * left open and stays the caller's. */
static inline int sl_gif_open(struct sl_gif *g, int fd)
{
    memset(g, 0, sizeof *g);
    g->fd = fd;
    if (SL_GIF_SEEK(fd, 0, SEEK_SET) != 0) return -1;
    uint8_t h[13];
    if (!sl_gif_bytes(g, h, 13)) return -1;
    if (memcmp(h, "GIF87a", 6) && memcmp(h, "GIF89a", 6)) return -1;
    g->w = h[6] | h[7] << 8;
    g->h = h[8] | h[9] << 8;
    if (g->w < 1 || g->h < 1 || g->w > SL_GIF_MAX_SIDE || g->h > SL_GIF_MAX_SIDE) return -1;
    if (h[10] & 0x80)
    {
        g->gct_n = 2 << (h[10] & 7);
        if (!sl_gif_bytes(g, g->gct, g->gct_n * 3)) return -1;
    }
    g->first = 13 + (g->gct_n ? g->gct_n * 3 : 0);
    return 0;
}

/* back to the first frame; the canvas is the caller's to clear */
static inline bool sl_gif_rewind(struct sl_gif *g)
{
    if (SL_GIF_SEEK(g->fd, g->first, SEEK_SET) != g->first) return false;
    g->pos = g->len = 0;
    g->eof = false;
    g->frames = 0;
    g->disp = 0;
    return true;
}

/* one frame's pixels: LZW out of the sub-blocks, each index painted at its place */
static inline void sl_gif_image(struct sl_gif *g, uint16_t *canvas, int fx, int fy, int fw, int fh,
                                bool interlaced, int transparent)
{
    int min = sl_gif_byte(g);
    if (min < 2 || min > 8) { if (min >= 0) sl_gif_skip_blocks(g); return; }
    const int clear = 1 << min, eoi = clear + 1;
    int avail = clear + 2, size = min + 1, old = -1, first = 0;
    uint32_t bits = 0;
    int nbits = 0, left = 0;             /* left: bytes still in this sub-block */
    int x = 0, y = 0, pass = 0;
    static const uint8_t pass_start[4] = { 0, 4, 2, 1 }, pass_step[4] = { 8, 8, 4, 2 };
    bool done = false, ended = false;    /* done: every pixel placed; ended: the terminator was read */
    for (int i = 0; i < clear; i++) { g->prefix[i] = 0; g->suffix[i] = (uint8_t)i; }
    while (!done)
    {
        while (nbits < size)
        {
            if (left == 0)
            {
                left = sl_gif_byte(g);
                if (left <= 0) { ended = true; break; }   /* the terminator, or the file's end */
            }
            int c = sl_gif_byte(g);
            if (c < 0) { ended = true; break; }
            left--;
            bits |= (uint32_t)c << nbits;
            nbits += 8;
        }
        if (nbits < size) break;
        int code = (int)(bits & ((1u << size) - 1));
        bits >>= size;
        nbits -= size;
        if (code == clear) { avail = clear + 2; size = min + 1; old = -1; continue; }
        if (code == eoi) break;
        int sp = 0, in = code;
        if (old < 0)
        {
            if (code >= clear) break;    /* the first code after a clear is a colour */
            first = code;
            g->stack[sp++] = (uint8_t)code;
        }
        else
        {
            if (code > avail) break;     /* a code that was never made */
            if (code == avail) { g->stack[sp++] = (uint8_t)first; code = old; }
            while (code >= clear && sp < 4096) { g->stack[sp++] = g->suffix[code]; code = g->prefix[code]; }
            if (code >= clear) break;    /* a chain longer than the table: damaged */
            first = code;
            g->stack[sp++] = (uint8_t)code;
            if (avail < 4096)
            {
                g->prefix[avail] = (uint16_t)old;
                g->suffix[avail] = (uint8_t)first;
                avail++;
                if (avail == 1 << size && size < 12) size++;
            }
        }
        old = in;
        while (sp > 0 && !done)
        {
            int idx = g->stack[--sp];
            int cx = fx + x, cy = fy + y;
            if (idx != transparent && cx >= 0 && cy >= 0 && cx < g->w && cy < g->h)
                canvas[(size_t)cy * g->w + cx] = g->pal[idx];
            if (++x >= fw)
            {
                x = 0;
                if (!interlaced) { if (++y >= fh) done = true; }
                else
                {
                    y += pass_step[pass];
                    while (y >= fh && !done)
                    {
                        if (++pass > 3) done = true;
                        else y = pass_start[pass];
                    }
                }
            }
        }
    }
    /* whatever of this image's data is unread: the rest of the sub-block, then the blocks to the terminator */
    if (!ended)
    {
        if (left > 0 && !sl_gif_bytes(g, NULL, left)) return;
        sl_gif_skip_blocks(g);
    }
}

/* The next frame drawn over the canvas (g->w x g->h RGB565, what the frames before left on it).
 * Returns how long it shows in ms (100 when the file says none or under 20, as browsers do),
 * SL_GIF_END after the last frame, SL_GIF_BAD when the file has no frame at all. */
static inline int sl_gif_next(struct sl_gif *g, uint16_t *canvas)
{
    int delay = 0, transparent = -1, disposal = 0;
    for (;;)
    {
        int b = sl_gif_byte(g);
        if (b < 0 || b == 0x3b) return g->frames ? SL_GIF_END : SL_GIF_BAD;
        if (b == 0x21)
        {
            int label = sl_gif_byte(g);
            if (label < 0) return g->frames ? SL_GIF_END : SL_GIF_BAD;
            if (label == 0xf9)
            {
                uint8_t e[5];
                int n = sl_gif_byte(g);
                if (n == 4 && sl_gif_bytes(g, e, 4))
                {
                    disposal = e[0] >> 2 & 7;
                    delay = (e[1] | e[2] << 8) * 10;
                    transparent = e[0] & 1 ? e[3] : -1;
                    if (delay) g->animated_hint = true;
                }
                else if (n > 0 && !sl_gif_bytes(g, NULL, n)) return g->frames ? SL_GIF_END : SL_GIF_BAD;
                if (n != 0 && !sl_gif_skip_blocks(g)) return g->frames ? SL_GIF_END : SL_GIF_BAD;
            }
            else
            {
                if (label == 0xff) g->animated_hint = true;
                if (!sl_gif_skip_blocks(g)) return g->frames ? SL_GIF_END : SL_GIF_BAD;
            }
            continue;
        }
        if (b != 0x2c) return g->frames ? SL_GIF_END : SL_GIF_BAD;   /* not a block this format has */
        uint8_t d[9];
        if (!sl_gif_bytes(g, d, 9)) return g->frames ? SL_GIF_END : SL_GIF_BAD;
        int fx = d[0] | d[1] << 8, fy = d[2] | d[3] << 8, fw = d[4] | d[5] << 8, fh = d[6] | d[7] << 8;
        /* A frame has its place inside the picture; one far larger than the picture is no frame anybody
         * made to be seen, and walking the pixels it claims (65535 x 65535 fit in a small file) held a
         * player for minutes. One a little over its edges is clipped, as browsers do. */
        if ((long long)fw * fh > 4LL * g->w * g->h + 65536) return g->frames ? SL_GIF_END : SL_GIF_BAD;
        const uint8_t *table = g->gct;
        int colours = g->gct_n;
        uint8_t lct[768];
        if (d[8] & 0x80)
        {
            colours = 2 << (d[8] & 7);
            if (!sl_gif_bytes(g, lct, colours * 3)) return g->frames ? SL_GIF_END : SL_GIF_BAD;
            table = lct;
        }
        for (int i = 0; i < 256; i++) g->pal[i] = i < colours ? sl_gif_565(table + i * 3) : 0;
        /* what the frame before asked for, now that another follows it */
        if (g->frames && (g->disp == 2 || g->disp == 3))
        {
            int x0 = g->dx < 0 ? 0 : g->dx, y0 = g->dy < 0 ? 0 : g->dy;
            int x1 = g->dx + g->dw > g->w ? g->w : g->dx + g->dw, y1 = g->dy + g->dh > g->h ? g->h : g->dy + g->dh;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) canvas[(size_t)y * g->w + x] = g->bg;
        }
        if (fw > 0 && fh > 0) sl_gif_image(g, canvas, fx, fy, fw, fh, (d[8] & 0x40) != 0, transparent);
        else { int m = sl_gif_byte(g); if (m >= 0) sl_gif_skip_blocks(g); }
        g->disp = disposal; g->dx = fx; g->dy = fy; g->dw = fw; g->dh = fh;
        g->frames++;
        return delay < 20 ? 100 : delay;
    }
}

#endif /* SLOPPY_GIF_H */
