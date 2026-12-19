/* A progressive JPEG at an eighth of its size, from its DC scans alone. GPLv2+.
 * stb_image needs about 9 bytes a pixel (81 MB for 3000 px) and the R1 has 15 to 25 MB
 * free; the DC planes take two bytes a block. NULL unless Huffman, 1 or 3 components. */
#ifndef SLOPPY_JPEG_DC_H
#define SLOPPY_JPEG_DC_H
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JDC_MAX_SIDE 16384

struct jdc_huff { int maxcode[18], valptr[17], mincode[17]; uint8_t sym[256]; bool set; };
struct jdc_comp { int id, h, v, tq; int gw, gh; int16_t *dc; int pred; };
struct jdc_bits { const uint8_t *p, *end; uint32_t acc; int n; bool marker; };

static void jdc_fill(struct jdc_bits *b)
{
    while (b->n <= 24)
    {
        uint32_t c = 0;
        if (!b->marker && b->p < b->end)
        {
            c = *b->p;
            if (c == 0xff)
            {
                uint8_t nx = b->p + 1 < b->end ? b->p[1] : 0xd9;
                if (nx == 0x00) b->p += 2;              /* a stuffed 0xFF */
                else { b->marker = true; c = 0; }       /* a marker: zeros from here */
            }
            else b->p++;
        }
        b->acc |= c << (24 - b->n);
        b->n += 8;
    }
}
static int jdc_bits(struct jdc_bits *b, int k)
{
    if (k <= 0) return 0;
    jdc_fill(b);
    int v = (int)(b->acc >> (32 - k));
    b->acc <<= k;
    b->n -= k;
    return v;
}
static int jdc_huff_decode(struct jdc_bits *b, const struct jdc_huff *h)
{
    int code = 0;
    for (int l = 1; l <= 16; l++)
    {
        code = (code << 1) | jdc_bits(b, 1);
        if (code <= h->maxcode[l])
        {
            int i = h->valptr[l] + code - h->mincode[l];
            return i >= 0 && i < 256 ? h->sym[i] : -1;
        }
    }
    return -1;                                         /* no such code: damaged */
}
static int jdc_extend(int v, int t) { return t && v < (1 << (t - 1)) ? v - (1 << t) + 1 : v; }

/* the next marker at or after p, not counting stuffed bytes and restarts */
static const uint8_t *jdc_next_marker(const uint8_t *p, const uint8_t *end)
{
    for (; p + 1 < end; p++)
        if (p[0] == 0xff && p[1] != 0x00 && p[1] != 0xff && !(p[1] >= 0xd0 && p[1] <= 0xd7))
            return p;
    return end;
}
static unsigned jdc_be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

/* whether a JPEG's frame is progressive Huffman (SOF2), from its markers */
static bool jdc_progressive(const uint8_t *in, long len)
{
    if (len < 4 || in[0] != 0xff || in[1] != 0xd8) return false;
    const uint8_t *p = in + 2, *end = in + len;
    while (p + 4 <= end)
    {
        if (p[0] != 0xff) return false;
        uint8_t m = p[1];
        if (m == 0xff) { p++; continue; }
        if (m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7)) { p += 2; continue; }
        if (m == 0xd9 || m == 0xda) return false;      /* a scan before any frame */
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) return m == 0xc2;
        p += 2 + jdc_be16(p + 2);
    }
    return false;
}

static void jdc_free_comps(struct jdc_comp *c, int n) { for (int i = 0; i < n; i++) free(c[i].dc); }

static unsigned char *jdc_decode(const uint8_t *in, long len, int *ow, int *oh)
{
    struct jdc_huff dc[4];
    struct jdc_comp comp[3];
    int qdc[4] = { 0, 0, 0, 0 }, nf = 0, width = 0, height = 0, hmax = 1, vmax = 1, ri = 0;
    bool frame = false, any_scan = false;
    memset(dc, 0, sizeof dc);
    memset(comp, 0, sizeof comp);
    if (len < 4 || in[0] != 0xff || in[1] != 0xd8) return NULL;
    const uint8_t *p = in + 2, *end = in + len;
    while (p + 2 <= end)
    {
        if (p[0] != 0xff) goto fail;
        uint8_t m = p[1];
        if (m == 0xff) { p++; continue; }
        if (m == 0xd8 || m == 0x01 || (m >= 0xd0 && m <= 0xd7)) { p += 2; continue; }
        if (m == 0xd9) break;
        if (p + 4 > end) goto fail;
        unsigned seg = jdc_be16(p + 2);
        const uint8_t *s = p + 4, *se = p + 2 + seg;
        if (seg < 2 || se > end) goto fail;
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc)
        {
            /* the frame: progressive Huffman, 8 bits, one or three components */
            if (m != 0xc2 || frame || se - s < 6 || s[0] != 8) goto fail;
            height = (int)jdc_be16(s + 1);
            width = (int)jdc_be16(s + 3);
            nf = s[5];
            if (width <= 0 || height <= 0 || width > JDC_MAX_SIDE || height > JDC_MAX_SIDE) goto fail;
            if ((nf != 1 && nf != 3) || se - s < 6 + 3 * nf) goto fail;
            for (int i = 0; i < nf; i++)
            {
                comp[i].id = s[6 + 3 * i];
                comp[i].h = s[7 + 3 * i] >> 4;
                comp[i].v = s[7 + 3 * i] & 15;
                comp[i].tq = s[8 + 3 * i];
                if (comp[i].h < 1 || comp[i].h > 4 || comp[i].v < 1 || comp[i].v > 4 || comp[i].tq > 3) goto fail;
                if (comp[i].h > hmax) hmax = comp[i].h;
                if (comp[i].v > vmax) vmax = comp[i].v;
            }
            int mcux = (width + 8 * hmax - 1) / (8 * hmax), mcuy = (height + 8 * vmax - 1) / (8 * vmax);
            for (int i = 0; i < nf; i++)
            {
                comp[i].gw = mcux * comp[i].h;
                comp[i].gh = mcuy * comp[i].v;
                comp[i].dc = calloc((size_t)comp[i].gw * comp[i].gh, sizeof(int16_t));
                if (!comp[i].dc) goto fail;
            }
            frame = true;
        }
        else if (m == 0xc4)
        {
            /* Huffman tables: the DC ones are kept, the AC ones are not needed */
            const uint8_t *t = s;
            while (t + 17 <= se)
            {
                int tc = t[0] >> 4, th = t[0] & 15, total = 0;
                for (int l = 0; l < 16; l++) total += t[1 + l];
                if (th > 3 || total > 256 || t + 17 + total > se) goto fail;
                if (tc == 0)
                {
                    struct jdc_huff *h = &dc[th];
                    int code = 0, k = 0;
                    for (int l = 1; l <= 16; l++)
                    {
                        int cnt = t[l];
                        h->valptr[l] = k;
                        h->mincode[l] = code;
                        code += cnt;
                        k += cnt;
                        h->maxcode[l] = cnt ? code - 1 : -1;
                        code <<= 1;
                    }
                    memcpy(h->sym, t + 17, (size_t)total);
                    h->set = true;
                }
                t += 17 + total;
            }
        }
        else if (m == 0xdb)
        {
            /* quantization: each table's first value scales the averages */
            const uint8_t *t = s;
            while (t < se)
            {
                int pq = t[0] >> 4, tq = t[0] & 15;
                int n = pq ? 129 : 65;
                if (tq > 3 || t + n > se) goto fail;
                qdc[tq] = pq ? (int)jdc_be16(t + 1) : t[1];
                t += n;
            }
        }
        else if (m == 0xdd)
        {
            if (se - s < 2) goto fail;
            ri = (int)jdc_be16(s);
        }
        else if (m == 0xda)
        {
            if (!frame || se - s < 1) goto fail;
            int ns = s[0];
            if (ns < 1 || ns > nf || se - s < 1 + 2 * ns + 3) goto fail;
            struct jdc_comp *sc[3];
            int td[3];
            for (int k = 0; k < ns; k++)
            {
                sc[k] = NULL;
                for (int i = 0; i < nf; i++) if (comp[i].id == s[1 + 2 * k]) sc[k] = &comp[i];
                td[k] = s[2 + 2 * k] >> 4;
                if (!sc[k] || td[k] > 3) goto fail;
            }
            int ss = s[1 + 2 * ns], ah = s[3 + 2 * ns] >> 4, al = s[3 + 2 * ns] & 15;
            const uint8_t *data = se;
            if (ss == 0)
            {
                /* a DC scan: the first (ah 0) or a refinement bit (ah > 0) */
                if (al > 13) goto fail;
                for (int k = 0; k < ns; k++) { sc[k]->pred = 0; if (!ah && !dc[td[k]].set) goto fail; }
                struct jdc_bits b = { data, end, 0, 0, false };
                int units, ux;
                if (ns == 1)
                {
                    struct jdc_comp *c = sc[0];
                    ux = (((width * c->h + hmax - 1) / hmax) + 7) / 8;
                    int uy = (((height * c->v + vmax - 1) / vmax) + 7) / 8;
                    units = ux * uy;
                }
                else
                {
                    ux = (width + 8 * hmax - 1) / (8 * hmax);
                    units = ux * ((height + 8 * vmax - 1) / (8 * vmax));
                }
                for (int u = 0; u < units; u++)
                {
                    if (ri && u && u % ri == 0)
                    {
                        /* a restart: the bits start again after its marker, the averages from zero */
                        const uint8_t *r = b.p;
                        while (r + 1 < end && !(r[0] == 0xff && r[1] >= 0xd0 && r[1] <= 0xd7)) r++;
                        if (r + 1 >= end) goto fail;
                        b.p = r + 2; b.acc = 0; b.n = 0; b.marker = false;
                        for (int k = 0; k < ns; k++) sc[k]->pred = 0;
                    }
                    int bx0 = u % ux, by0 = u / ux;
                    for (int k = 0; k < ns; k++)
                    {
                        struct jdc_comp *c = sc[k];
                        int hh = ns == 1 ? 1 : c->h, vv = ns == 1 ? 1 : c->v;
                        for (int y = 0; y < vv; y++)
                            for (int x = 0; x < hh; x++)
                            {
                                int bx = ns == 1 ? bx0 : bx0 * c->h + x, by = ns == 1 ? by0 : by0 * c->v + y;
                                if (bx >= c->gw || by >= c->gh) goto fail;
                                int16_t *d = &c->dc[by * c->gw + bx];
                                if (!ah)
                                {
                                    int t = jdc_huff_decode(&b, &dc[td[k]]);
                                    if (t < 0 || t > 11) goto fail;
                                    c->pred += jdc_extend(jdc_bits(&b, t), t);
                                    *d = (int16_t)(c->pred * (1 << al));
                                }
                                else if (jdc_bits(&b, 1)) *d = (int16_t)(*d | (1 << al));
                            }
                    }
                }
                any_scan = true;
                data = b.p;
            }
            p = jdc_next_marker(data, end);              /* an AC scan is stepped over whole */
            continue;
        }
        p = se;
    }
    if (!frame || !any_scan) goto fail;
    {
        int w8 = (width + 7) / 8, h8 = (height + 7) / 8;
        unsigned char *rgb = malloc((size_t)w8 * h8 * 3);
        if (!rgb) goto fail;
        for (int y = 0; y < h8; y++)
            for (int x = 0; x < w8; x++)
            {
                int v[3];
                for (int i = 0; i < nf; i++)
                {
                    const struct jdc_comp *c = &comp[i];
                    int a;
                    if (c->h == hmax && c->v == vmax)
                        a = c->dc[y * c->gw + x] * qdc[c->tq];          /* the block's average, times 8 */
                    else
                    {
                        /* a subsampled plane: between its four nearest blocks, as a full
                         * decode smooths it (in 1/256ths of a block) */
                        int fx = ((2 * x + 1) * c->h * 128) / hmax - 128, fy = ((2 * y + 1) * c->v * 128) / vmax - 128;
                        if (fx < 0) fx = 0;
                        if (fy < 0) fy = 0;
                        int x0 = fx >> 8, y0 = fy >> 8, ax = fx & 255, ay = fy & 255;
                        int x1 = x0 + 1 < c->gw ? x0 + 1 : x0, y1 = y0 + 1 < c->gh ? y0 + 1 : y0;
                        if (x0 >= c->gw) x0 = x1 = c->gw - 1;
                        if (y0 >= c->gh) y0 = y1 = c->gh - 1;
                        long top = (long)c->dc[y0 * c->gw + x0] * (256 - ax) + (long)c->dc[y0 * c->gw + x1] * ax;
                        long bot = (long)c->dc[y1 * c->gw + x0] * (256 - ax) + (long)c->dc[y1 * c->gw + x1] * ax;
                        long mix = top * (256 - ay) + bot * ay;
                        a = (int)((mix * qdc[c->tq] + (mix >= 0 ? 32768 : -32768)) / 65536);
                    }
                    a = (a >= 0 ? a + 4 : a - 4) / 8 + 128;
                    v[i] = a < 0 ? 0 : a > 255 ? 255 : a;
                }
                unsigned char *o = rgb + ((size_t)y * w8 + x) * 3;
                if (nf == 1) { o[0] = o[1] = o[2] = (unsigned char)v[0]; continue; }
                /* YCbCr to RGB, as JFIF has it, in whole numbers */
                int yy = v[0], cb = v[1] - 128, cr = v[2] - 128;
                int r = yy + ((91881 * cr + 32768) >> 16);
                int g = yy - ((22554 * cb + 46802 * cr + 32768) >> 16);
                int bl = yy + ((116130 * cb + 32768) >> 16);
                o[0] = (unsigned char)(r < 0 ? 0 : r > 255 ? 255 : r);
                o[1] = (unsigned char)(g < 0 ? 0 : g > 255 ? 255 : g);
                o[2] = (unsigned char)(bl < 0 ? 0 : bl > 255 ? 255 : bl);
            }
        jdc_free_comps(comp, 3);              /* all three: nf may be a damaged file's */
        *ow = w8;
        *oh = h8;
        return rgb;
    }
fail:
    jdc_free_comps(comp, 3);              /* all three: nf may be a damaged file's */
    return NULL;
}
#endif /* SLOPPY_JPEG_DC_H */
