/* The radio's FLAC decoder (apps/sloppy/flac) on what a station might send: good frames as before, and no
 * read past the data and the room kept after it, whatever the frame claims. Built by run-flac-radio-test.sh,
 * under ASan: each frame lies in memory of its own exact size. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../flac/decoder.h"

static FLACContext fc;
static int32_t dec[FLAC_MAX_CHANNELS][MAX_BLOCKSIZE];
static void rest(void) {}
static unsigned char crc8(const unsigned char *b, int n)
{
    unsigned c = 0;
    for (int i = 0; i < n; i++) { c ^= b[i]; for (int k = 0; k < 8; k++) c = c & 0x80 ? (c << 1 ^ 7) & 0xff : c << 1; }
    return (unsigned char)c;
}
/* the frame in a block of its own, the rest of the room poisoned by ASan */
static int decode(const unsigned char *b, int n)
{
    unsigned char *m = malloc((size_t)n + FLAC_IN_PAD);
    assert(m);
    memcpy(m, b, (size_t)n);
    memset(m + n, 0xff, FLAC_IN_PAD);
    int r = flac_decode_frame(&fc, m, n, rest);
    free(m);
    return r;
}
int main(int argc, char **argv)
{
    assert(argc > 1);
    for (int i = 0; i < FLAC_MAX_CHANNELS; i++) fc.decoded[i] = dec[i];
    FILE *f = fopen(argv[1], "rb"); assert(f);
    static unsigned char file[4 << 20];
    int n = (int)fread(file, 1, sizeof file, f), at = 4;
    fclose(f);
    for (bool last = false; !last && at + 4 < n; )
    {
        last = file[at] & 0x80;
        const unsigned char *b = file + at + 4;
        if (!(file[at] & 0x7f))
        {
            fc.min_blocksize = b[0] << 8 | b[1]; fc.max_blocksize = b[2] << 8 | b[3];
            fc.samplerate = b[10] << 12 | b[11] << 4 | b[12] >> 4;
            fc.channels = (b[12] >> 1 & 7) + 1; fc.bps = ((b[12] & 1) << 4 | b[13] >> 4) + 1;
        }
        at += 4 + (file[at + 1] << 16 | file[at + 2] << 8 | file[at + 3]);
    }
    /* a good file: every frame, one after the other, with nothing behind the last but the kept room */
    FLACContext good = fc;
    int first = at, frames = 0, longest = 0;
    static int start[4096];
    while (n - at >= MIN_FRAME_SIZE)
    {
        int r = decode(file + at, n - at);
        if (r < 0) { printf("FAIL: frame %d: %d\n", frames, r); return 1; }
        if (frames < 4096) start[frames] = at;
        frames++;
        if (fc.framesize > longest) longest = fc.framesize;
        at += fc.framesize;
    }
    assert(frames > 3 && at == n);
    /* made up: a true head, then ones to the end of the data: 15 bits a sample, 4096 samples, 200 bytes of them */
    static const unsigned char types[] = { 0x02, 0x10, 0x18, 0x40, 0x7e, 0x11, 0x03 };   /* verbatim, fixed 0 and 4, lpc 1 and 32, wasted bits */
    for (unsigned t = 0; t < sizeof types; t++)
        for (int len = MIN_FRAME_SIZE; len < 260; len++)
            for (int fill = 0; fill < 3; fill++)
            {
                unsigned char b[300];
                memset(b, fill == 0 ? 0xff : fill == 1 ? 0 : 0xa5, sizeof b);
                b[0] = 0xff; b[1] = 0xf8; b[2] = 0xc9; b[3] = 0x18; b[4] = 0; b[5] = crc8(b, 5);
                b[6] = types[t];
                if (fill != 1) b[7] = 0x03;
                fc = good; fc.min_blocksize = fc.max_blocksize = MAX_BLOCKSIZE; fc.bps = 24; fc.channels = 2;
                int r = decode(b, len);
                if (r >= 0 && fc.framesize > len + FLAC_IN_PAD) { printf("FAIL: a frame of %d bytes said to be %d\n", len, fc.framesize); return 1; }
            }
    /* real frames cut and changed anywhere but the head */
    srand(5);
    for (int k = 0; k < 60000; k++)
    {
        static unsigned char b[1 << 16];
        int s = start[rand() % (frames < 4096 ? frames : 4096)], len = n - s < longest ? n - s : longest;
        memcpy(b, file + s, (size_t)len);
        for (int m = rand() % 8; m >= 0; m--) b[6 + rand() % (len - 6)] = (unsigned char)(rand() % 3 ? rand() : 0xff);
        fc = good;
        decode(b, MIN_FRAME_SIZE + rand() % (len - MIN_FRAME_SIZE));
    }
    printf("PASS: radio FLAC: %d frames of a good file, made-up and damaged ones never read past their data and the room after it\n", frames);
    return first < 0;
}
