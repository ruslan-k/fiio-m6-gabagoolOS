/* A cover kept as base64 in an Ogg comment (an .opus with METADATA_BLOCK_PICTURE), through the
 * player's own readers: the tags (vorbis.c), then png_load.c's clip_png_ogg_fd or jpeg_load.c.
 * A PNG must come out as its plain file does; then damaged copies, for a crash or a hang.
 * Built and run by run-meta-fuzz.sh:  ogg-cover-test <mutants> file.opus ...  (gen_ogg_cover.py's;
 * png<w>-*.opus has its png<w>.png beside it). -1: files that once crashed or hung it, only read. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#include "config.h"
#include "metadata.h"
#include "jpeg_load.h"
#include "png_load.h"
#include "lcd.h"
#include "bmp.h"
#include "resize.h"

volatile long current_tick;
unsigned int thread_self(void) { return 1; }
void yield(void) {}
const unsigned char dither_table[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
void output_row_8_native(uint32_t row, void *row_in, struct scaler_context *ctx) { (void)row; (void)row_in; (void)ctx; }

#define FMT (FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT)
static unsigned char work[4 << 20], plain[4 << 20];
static struct mp3entry id3;
static const char *doing = "";
static int at_copy = -1;                 /* the damaged copy being read, for a crash's last line */
extern void __asan_set_death_callback(void (*)(void)) __attribute__((weak));
static void say_copy(void) { if (at_copy >= 0) fprintf(stderr, "stopped on %s, damaged copy %d (fz.opus)\n", doing, at_copy); }
static void on_alarm(int s)
{
    void *at[32];
    (void)s;
    fprintf(stderr, "HANG on %s (the damaged copy is fz.opus), in:\n", doing);
    backtrace_symbols_fd(at, backtrace(at, 32), 2);
    _exit(3);
}

/* the cover of an Ogg file at 160 px: the decoder's answer, 0 when the tags name no picture */
static int cover(const char *path, struct bitmap *bm, unsigned char *buf, size_t size, bool *png)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    memset(&id3, 0, sizeof id3);
    int rc = 0;
    memset(bm, 0, sizeof *bm);
    bm->width = bm->height = 160; bm->data = buf;
    if (get_metadata(&id3, fd, path) && id3.has_embedded_albumart)
    {
        *png = (id3.albumart.type & AA_CLEAR_FLAGS_MASK) == AA_TYPE_PNG;
        if (*png) rc = clip_png_ogg_fd(fd, id3.albumart.pos, bm, (int)size, FMT);
        else
        {
            lseek(fd, id3.albumart.pos, SEEK_SET);
            rc = clip_jpeg_fd(fd, id3.albumart.type, id3.albumart.size, bm, (int)size, FMT, NULL, NULL);
        }
    }
    close(fd);
    return rc;
}

int main(int argc, char **argv)
{
    int mutants = atoi(argv[1]), bad = 0, from = getenv("OGG_COVER_FROM") ? atoi(getenv("OGG_COVER_FROM")) : 0;
    if (__asan_set_death_callback) __asan_set_death_callback(say_copy);
    signal(SIGALRM, on_alarm);
    for (int a = 2; a < argc; a++)
    {
        struct bitmap bm, pb;
        bool png = false;
        doing = argv[a];
        alarm(20);
        int rc = cover(argv[a], &bm, work, sizeof work, &png);
        if (mutants < 0) { printf("ok  %s: read (%d)\n", argv[a], rc); continue; }   /* one that crashed or hung once */
        if (rc <= 0 || bm.width != 160) { printf("FAIL %s: no cover (%d)\n", argv[a], rc); bad++; continue; }
        if (png)
        {
            char file[512];
            snprintf(file, sizeof file, "%s", argv[a]);
            char *dash = strrchr(file, '-');
            if (dash) strcpy(dash, ".png");
            int fd = open(file, O_RDONLY);
            memset(&pb, 0, sizeof pb);
            pb.width = pb.height = 160; pb.data = plain;
            int prc = fd >= 0 ? read_png_fd(fd, &pb, sizeof plain, FMT) : -1;
            if (fd >= 0) close(fd);
            if (prc != rc || pb.width != bm.width || pb.height != bm.height || memcmp(plain, work, (size_t)rc))
            { printf("FAIL %s: not the picture its plain file gives (%d, %d)\n", argv[a], rc, prc); bad++; continue; }
        }
        /* damaged copies: one to eight bytes changed, or cut short */
        FILE *f = fopen(argv[a], "rb");
        fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
        unsigned char *seed = malloc((size_t)n), *m = malloc((size_t)n);
        if (fread(seed, 1, (size_t)n, f) != (size_t)n) { fclose(f); bad++; continue; }
        fclose(f);
        unsigned rs = 12345u + (unsigned)a;
        for (int it = 0; it < mutants; it++)
        {
            long len = n;
            memcpy(m, seed, (size_t)n);
            for (int k = 1 + (int)((rs = rs * 1664525u + 1013904223u) >> 16) % 8; k > 0; k--)
            {
                long at = (long)(((rs = rs * 1664525u + 1013904223u) >> 8) % (unsigned long)(it % 3 ? 600 : n));
                if (at < n) m[at] = (unsigned char)((rs = rs * 1664525u + 1013904223u) >> 24);
            }
            if (it % 7 == 0) len = (long)(((rs = rs * 1664525u + 1013904223u) >> 4) % (unsigned long)n) + 1;
            if (it < from) continue;                 /* OGG_COVER_FROM=n: straight to damaged copy n */
            at_copy = it;
            int fd = open("fz.opus", O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (write(fd, m, (size_t)len) != len) { close(fd); bad++; break; }
            close(fd);
            alarm(20);
            cover("fz.opus", &bm, work, sizeof work, &png);
        }
        alarm(0);
        at_copy = -1;
        free(seed); free(m);
        printf("ok  %s: its cover%s, %d damaged copies read\n", argv[a], png ? " as its plain PNG gives it" : "", mutants);
    }
    return bad != 0;
}
