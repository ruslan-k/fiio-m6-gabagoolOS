/* sloppy_jpeg_dc.h DC scans against stb_image averaged per 8x8 block, then cut and damaged bytes
 * (run under ASan). Files named "base*" are baseline and must be refused.
 *   cc -fsanitize=address,undefined -I.. jpeg_dc_test.c -o jdc && ./jdc a.jpg ... */
#include <stdio.h>
#include <string.h>
#include "../sloppy_jpeg_dc.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#include "../../../lib/stb/stb_image.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

static unsigned char *slurp(const char *p, long *n)
{
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc((size_t)*n);
    if (b && fread(b, 1, (size_t)*n, f) != (size_t)*n) { free(b); b = NULL; }
    fclose(f); return b;
}
int main(int argc, char **argv)
{
    unsigned seed = 12345;
    for (int a = 1; a < argc; a++)
    {
        long n; unsigned char *b = slurp(argv[a], &n);
        CHECK(b);
        const char *base = strrchr(argv[a], '/'); base = base ? base + 1 : argv[a];
        int w8, h8;
        unsigned char *dc = jdc_decode(b, n, &w8, &h8);
        if (!strncmp(base, "base", 4))
        {
            CHECK(!jdc_progressive(b, n) && !dc);
            printf("  %s: baseline, left to the other decoders\n", base);
            free(b); continue;
        }
        CHECK(jdc_progressive(b, n) && dc);
        int w, h, comp;
        unsigned char *full = stbi_load_from_memory(b, (int)n, &w, &h, &comp, 3);
        CHECK(full && w8 == (w + 7) / 8 && h8 == (h + 7) / 8);
        double sum = 0; int worst = 0; long cnt = 0;
        for (int y = 0; y < h / 8; y++)
            for (int x = 0; x < w / 8; x++)
                for (int c = 0; c < 3; c++)
                {
                    int acc = 0;
                    for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) acc += full[((size_t)(y * 8 + yy) * w + x * 8 + xx) * 3 + c];
                    int d = abs(acc / 64 - dc[((size_t)y * w8 + x) * 3 + c]);
                    sum += d; cnt++; if (d > worst) worst = d;
                }
        double mean = sum / cnt;
        printf("  %s: %dx%d -> %dx%d, off by %.2f on average (of 255), %d at most\n", base, w, h, w8, h8, mean, worst);
        /* the same picture: off by under 1.5% (colour finer than an eighth of the picture is not in its
         * DC scans; the brightness is exact: a grey cover is within 1) */
        CHECK(mean < 4.0 && (comp != 1 || mean < 1.0));
        stbi_image_free(full); free(dc);
        /* cut short anywhere, and bytes changed: a picture or NULL, nothing else */
        for (long cut = 0; cut < n; cut += n / 97 + 1)
        {
            unsigned char *t = malloc((size_t)cut + 1); memcpy(t, b, (size_t)cut);
            unsigned char *r = jdc_decode(t, cut, &w8, &h8); free(r); free(t);
        }
        for (int k = 0; k < 300; k++)
        {
            unsigned char *t = malloc((size_t)n); memcpy(t, b, (size_t)n);
            for (int j = 0; j < 8; j++) { seed = seed * 1103515245u + 12345u; t[(seed >> 8) % (unsigned long)(n < 4000 ? n : 4000)] ^= (unsigned char)(seed >> 3); }
            unsigned char *r = jdc_decode(t, n, &w8, &h8); free(r); free(t);
        }
        free(b);
    }
    printf("PASS: progressive JPEGs at an eighth of their size from their DC scans, the same picture as a full decode averaged; cut or damaged bytes never crash\n");
    return 0;
}
