/*
 * get_flac_metadata()'s block walk, on the host: STREAMINFO length, a broken
 * PICTURE between good blocks, and a cover larger than the read buffer.
 * The files are built in memory with a 4-byte FLAC-style block header.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdarg.h>

#define HAVE_ALBUMART
#define HAVE_ALBUMART_INDEX 1
#define sizeof_field(t, f) (sizeof(((t *)0)->f))
#define ARRAYLEN(a) (sizeof(a) / sizeof((a)[0]))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX_PATH 1024
enum mp3_aa_type { AA_TYPE_UNKNOWN, AA_TYPE_JPG, AA_TYPE_PNG };
enum { ID3V2_MAX_PATH = 512 };

struct mp3entry
{
    char path[512];
    int frequency;
    long length;
    long bitrate;
    long filesize;
    unsigned char id3v2buf[1024];
    unsigned char id3v1buf[1024];
    struct { enum mp3_aa_type type; off_t pos; long size; } albumart;
    bool has_embedded_albumart;
    int codectype;
    bool vbr;
};
#define MP3OFFSET_NOT_SET
static void dbg(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); fputc(10, stderr); va_end(a); }
#define logf(f, ...) dbg(f)
#define DEBUGF(f, ...) dbg(f)
#define get_long_be(b) ((int32_t)(((uint32_t)(b)[0] << 24) | ((uint32_t)(b)[1] << 16) \
                                | ((uint32_t)(b)[2] << 8) | (uint32_t)(b)[3]))
static long sl_meta_filesize(int fd) { struct stat st; fstat(fd, &st); return st.st_size; }
/* Not reached by these files: they carry no ID3v2 tag and no VORBIS_COMMENT. */
static bool skip_id3v2(int fd, struct mp3entry *id3) { (void)fd; (void)id3; return true; }
static long read_vorbis_tags(int fd, struct mp3entry *id3, int n) { (void)fd; (void)id3; (void)n; return 0; }

#include "flac_meta.inc"
/* the wrapper is inside the file's HAVE_ALBUMART/SIMULATOR guard */
#ifdef SIMULATOR
#else
#endif

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d %s\n", __LINE__, #c); failed++; } } while (0)
#define DIE(c) do { if (!(c)) { perror("test"); exit(2); } } while (0)

/* a FLAC block header: last flag, type, 24-bit length */
static void hdr(unsigned char *p, int last, int type, int len)
{ p[0] = (last ? 0x80 : 0) | type; p[1] = len >> 16; p[2] = len >> 8; p[3] = len; }

int main(void)
{
    char tmpl[] = "/tmp/flacmetaXXXXXX";
    int fd = mkstemp(tmpl);
    DIE(fd >= 0);

    /* STREAMINFO: 44.1 kHz, non-zero samples, then a PICTURE and a COMMENT. */
    unsigned char si[34];
    memset(si, 0, sizeof si);
    si[10] = 44100 >> 12; si[11] = (44100 >> 4) & 0xff; si[12] = (44100 & 0xf) << 4;
    si[14] = 0; si[15] = 0; si[16] = 0x10; si[17] = 0;   /* 4096 samples */
    unsigned char buf[300];
    int n = 0;
    memcpy(buf, "fLaC", 4); n = 4;              /* the stream marker */
    hdr(buf + n, 0, 0, 34); memcpy(buf + n + 4, si, 34); n += 38;
    /* PICTURE with an absurd MIME length: unparsable, cover skipped. */
    hdr(buf + n, 0, 6, 40);
    memset(buf + n + 4, 0, 40);
    buf[n + 4 + 3] = 0x7f; buf[n + 4 + 4] = 0; buf[n + 4 + 5] = 0; buf[n + 4 + 6] = 0;
    n += 44;
    /* last block: VORBIS_COMMENT, zero comments */
    hdr(buf + n, 1, 4, 8);
    memset(buf + n + 4, 0, 8);
    n += 12;
    DIE(write(fd, buf, n) == n);
    lseek(fd, 0, SEEK_SET);

    struct mp3entry id3;
    memset(&id3, 0, sizeof id3);
    bool rc = get_flac_metadata(fd, &id3);
    CHECK(rc == true);                        /* the track parsed */
    CHECK(id3.frequency == 44100);
    CHECK(id3.has_embedded_albumart == false); /* the bad cover cost only the cover */

    /* A STREAMINFO that is not 34 bytes must not be trusted. */
    lseek(fd, 0, SEEK_SET);
    DIE(ftruncate(fd, 0) == 0);
    memcpy(buf, "fLaC", 4);
    hdr(buf + 4, 1, 0, 10);
    memset(buf + 8, 0, 10);
    DIE(write(fd, buf, 18) == 18);
    lseek(fd, 0, SEEK_SET);
    memset(&id3, 0, sizeof id3);
    CHECK(get_flac_metadata(fd, &id3) == false);

    /* A cover bigger than the read buffer: no art, but the track parses. */
    lseek(fd, 0, SEEK_SET);
    DIE(ftruncate(fd, 0) == 0);
    memcpy(buf, "fLaC", 4); n = 4;
    hdr(buf + n, 0, 0, 34); memcpy(buf + n + 4, si, 34); n += 38;
    int pic_len = sizeof(id3.path) + 500;      /* picture larger than the buffer */
    int body = 4 + 10 + 4 + 16 + 4;            /* the picture header, no description */
    hdr(buf + n, 0, 6, body + pic_len);        /* the block: header + picture */
    unsigned char *p = buf + n + 4;
    memset(p, 0, body);
    p[4] = 0; p[5] = 0; p[6] = 0; p[7] = 10;   /* mime length */
    memcpy(p + 8, "image/jpeg", 10);
    unsigned char *sz = p + body - 4;            /* the picture's declared size */
    sz[0] = pic_len >> 24; sz[1] = pic_len >> 16; sz[2] = pic_len >> 8; sz[3] = pic_len;
    DIE(write(fd, buf, n + 4 + body) == n + 4 + body);
    /* the rest as sparse padding: the parser only needs the size field */
    unsigned char fill[65536];
    memset(fill, 0, sizeof fill);
    for (int left = pic_len - 4; left > 0; )
    {
        int chunk = left < (int)sizeof fill ? left : (int)sizeof fill;
        DIE(write(fd, fill, chunk) == chunk);
        left -= chunk;
    }
    unsigned char last[12];
    hdr(last, 1, 4, 8);
    memset(last + 4, 0, 8);
    DIE(write(fd, last, 12) == 12);
    lseek(fd, 0, SEEK_SET);
    memset(&id3, 0, sizeof id3);
    rc = get_flac_metadata(fd, &id3);
    CHECK(rc == true);
    CHECK(id3.has_embedded_albumart == false);   /* no art, never a bad offset */
    CHECK(id3.albumart.size == 0);

    close(fd);
    unlink(tmpl);
    printf(failed ? "FAILED %d\n" : "ok\n", failed);
    return failed != 0;
}
