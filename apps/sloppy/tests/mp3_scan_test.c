/* The search for an MP3's first frame (lib/rbcodec/metadata/mp3data.c) reads the file a block at a time:
 * a second tag, a cover or padding between the tag and the music cost a system call a byte, seconds of
 * the database scan with the screen held. Here: the same answer and the same place in the file as a
 * search byte by byte, and few reads. Built by run-mp3-scan-test.sh; with an older mp3data.c as its
 * argument it is compared with that one on every file too. */
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "config.h"
#include "metadata/mp3data.h"

#define must(x) do { if (!(x)) { printf("FAIL: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int64_t old_get_mp3file_info(int fd, struct mp3info *info) __attribute__((weak));
static long reads;
ssize_t scan_read(int fd, void *b, size_t n) { reads++; return read(fd, b, n); }
off_t scan_lseek(int fd, off_t o, int w) { reads++; return lseek(fd, o, w); }

static unsigned char f[3 << 20];
static size_t n;
static char path[300];
static void frames(int count, int every)      /* 128 kbit/s, 44.1 kHz: 417 bytes a frame, 418 when padded */
{
    for (int i = 0; i < count; i++)
    {
        int pad = every && i % every == 0;
        unsigned char h[4] = { 0xff, 0xfb, (unsigned char)(0x90 | (pad ? 2 : 0)), 0x44 };
        memcpy(f + n, h, 4); memset(f + n + 4, 0x55, 414); n += 417 + pad;
    }
}
static void junk(size_t k, int kind)          /* 0: zeroes, 1: anything, 2: full of what looks like a frame */
{
    for (size_t i = 0; i < k; i++)
        f[n + i] = kind == 0 ? 0 : kind == 1 ? (unsigned char)rand() : (unsigned char)(i % 7 == 0 ? 0xff : i % 7 == 1 ? 0xfb : i % 7 == 2 ? 0x90 : rand());
    n += k;
}
static int64_t ask(int64_t (*get)(int, struct mp3info *), struct mp3info *info, off_t *at, size_t from)
{
    int fd = open(path, O_RDONLY); must(fd >= 0);
    lseek(fd, (off_t)from, SEEK_SET);
    int64_t r = get(fd, info);
    *at = lseek(fd, 0, SEEK_CUR);
    close(fd);
    return r;
}
static int compared;
static int64_t check(size_t from, long most)
{
    FILE *o = fopen(path, "wb"); must(o && fwrite(f, 1, n, o) == n); fclose(o);
    struct mp3info a, b;
    off_t pa, pb;
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    reads = 0;
    int64_t r = ask(get_mp3file_info, &a, &pa, from);
    if (most && reads > most) { printf("FAIL: %ld reads and seeks, %ld at most\n", reads, most); exit(1); }
    if (old_get_mp3file_info)
    {
        int64_t q = ask(old_get_mp3file_info, &b, &pb, from);
        if (r != q || (r >= 0 && (pa != pb || memcmp(&a, &b, sizeof a))))
        { printf("FAIL: %lld at %lld, before %lld at %lld\n", (long long)r, (long long)pa, (long long)q, (long long)pb); exit(1); }
        compared++;
    }
    return r;
}
int main(void)
{
    snprintf(path, sizeof path, "%s/scan.mp3", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    srand(7);
    /* music at once, as nearly every file: no dearer than before */
    n = 0; frames(40, 3); must(check(0, 16) == 0);
    /* a cover's worth of zeroes and of anything before it, under the megabyte that is searched */
    static const size_t gap[] = { 1, 3, 60, 63, 64, 65, 1023, 1087, 1088, 1089, 5000, 140000, 900000 };
    for (unsigned i = 0; i < sizeof gap / sizeof *gap; i++)
    {
        n = 0; junk(gap[i], 0); frames(40, 3);
        must(check(0, 40 + 4 * (long)(gap[i] / 1024)) == (int64_t)gap[i]);
        n = 0; junk(gap[i], 1); frames(40, 0); check(0, 0);
        n = 0; junk(gap[i], 2); frames(40, 5); check(0, 0);
    }
    /* past the megabyte: not an MP3, and said without reading it a byte at a time */
    n = 0; junk(0x100000 + 5000, 0); frames(40, 0); must(check(0, 1100) < 0);
    /* cut anywhere: no frame, half a header, one frame and no second */
    for (size_t cut = 0; cut < 900; cut += 7) { n = 0; junk(70, 0); frames(3, 0); n = cut; check(0, 0); }
    /* from a place in the file, as after a tag; files of every kind of rubbish */
    for (int i = 0; i < 400; i++)
    {
        n = 0; junk((size_t)(rand() % 3000), rand() % 3); size_t from = (size_t)(rand() % 200) % (n + 1);
        if (rand() % 3) frames(rand() % 6, rand() % 3);
        junk((size_t)(rand() % 3000), rand() % 3); if (rand() % 2) frames(rand() % 30, 2);
        check(from, 0);
    }
    unlink(path);
    printf("PASS: an MP3's first frame is found a block at a time, the file left where a search byte by byte left it%s", "");
    if (compared) printf(" (%d files the same as the older reader's)", compared);
    printf("\n");
    return 0;
}
