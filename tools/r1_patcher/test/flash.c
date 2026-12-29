/* The flash as the start picture's tests need it, on Linux with nandsim. GPLv2+.
 *   flash dump <mtdN> <file>      every page as it is now: what a power cut would leave
 *   flash put <mtdN> <file>       the flash erased and those pages written again (empty ones left empty)
 *   flash fill <mtdN>             every page random: a flash with something else on it
 *   flash hurt <mtdN> <n> <seed>  n used blocks after the first two overwritten with junk
 * and, by the name it is run under, the four mtd-utils HiBy's mount_ubifs.sh calls, doing what those do:
 *   ubiattach -m N -d N, ubidetach -m N, ubimkvol /dev/ubiN -N name -m, flash_erase /dev/mtdN 0 0
 * flash_erase says so in $ERASE_LOG: no test may find a line there that a start without the picture has not. */
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <mtd/mtd-user.h>

struct attach { int32_t ubi_num, mtd_num, vid_hdr_offset; int16_t max_beb_per1024; int8_t padding[10]; };
struct mkvol { int32_t vol_id, alignment; int64_t bytes; int8_t vol_type; uint8_t flags; int16_t name_len; int8_t padding2[4]; char name[128]; } __attribute__((packed));
#define ATT _IOW('o', 64, struct attach)
#define DET _IOW('o', 65, int32_t)
#define MKV _IOW('o', 0, struct mkvol)

static void die(const char *s) { perror(s); exit(1); }
static struct mtd_info_user mi;
static int part(const char *n)
{
    char p[80];
    snprintf(p, sizeof p, "%s%s", n[0] == '/' ? "" : "/dev/", n);
    int fd = open(p, O_RDWR);
    if (fd < 0 || ioctl(fd, MEMGETINFO, &mi)) die(p);
    return fd;
}
static void erase(int fd, uint32_t at)
{
    struct erase_info_user e = { at, mi.erasesize };
    if (ioctl(fd, MEMERASE, &e)) die("erase");
}
static int num(int argc, char **argv, const char *o) { for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], o)) return atoi(argv[i + 1]); return -1; }
static long sysnum(const char *p) { FILE *f = fopen(p, "r"); long v = -1; if (f) { if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); } return v; }
int main(int argc, char **argv)
{
    const char *me = basename(argv[0]);
    if (!strcmp(me, "ubiattach"))
    {
        int fd = open("/dev/ubi_ctrl", O_RDONLY);
        struct attach a = { .ubi_num = num(argc, argv, "-d"), .mtd_num = num(argc, argv, "-m") };
        if (fd < 0 || ioctl(fd, ATT, &a) < 0) die("ubiattach");
        return 0;
    }
    if (!strcmp(me, "ubidetach"))
    {
        int fd = open("/dev/ubi_ctrl", O_RDONLY), m = num(argc, argv, "-m");
        for (int32_t u = 0; u < 8; u++)
        {
            char p[64];
            snprintf(p, sizeof p, "/sys/class/ubi/ubi%d/mtd_num", u);
            if (sysnum(p) == m) { if (ioctl(fd, DET, &u) < 0) die("ubidetach"); return 0; }
        }
        return 1;
    }
    if (!strcmp(me, "ubimkvol"))
    {
        int fd = open(argv[1], O_RDONLY);
        char p[96];
        snprintf(p, sizeof p, "/sys/class/ubi/%s/avail_eraseblocks", basename(argv[1]));
        long n = sysnum(p);
        snprintf(p, sizeof p, "/sys/class/ubi/%s/eraseblock_size", basename(argv[1]));
        struct mkvol v = { .vol_id = -1, .alignment = 1, .bytes = n * sysnum(p), .vol_type = 3, .name_len = 9, .name = "user_data" };
        if (fd < 0 || ioctl(fd, MKV, &v) < 0) die("ubimkvol");
        return 0;
    }
    if (!strcmp(me, "flash_erase"))
    {
        FILE *l = fopen(getenv("ERASE_LOG"), "a");
        fprintf(l, "flash_erase %s\n", argv[1]);
        fclose(l);
        int fd = part(argv[1]);
        for (uint32_t at = 0; at < mi.size; at += mi.erasesize) erase(fd, at);
        return 0;
    }
    if (argc < 3) return 2;
    int fd = part(argv[2]);
    unsigned char b[4096];
    if (!strcmp(argv[1], "dump"))
    {
        FILE *f = fopen(argv[3], "wb");
        for (uint32_t at = 0; at < mi.size; at += mi.writesize)
        {
            if (pread(fd, b, mi.writesize, at) != (ssize_t)mi.writesize && errno != EUCLEAN && errno != EBADMSG) die("read");
            if (fwrite(b, 1, mi.writesize, f) != mi.writesize) die("dump");
        }
        return fclose(f) != 0;
    }
    if (!strcmp(argv[1], "put") || !strcmp(argv[1], "fill"))
    {
        FILE *f = argv[1][0] == 'p' ? fopen(argv[3], "rb") : fopen("/dev/urandom", "rb");
        if (!f) die("file");
        for (uint32_t at = 0; at < mi.size; at += mi.erasesize) erase(fd, at);
        for (uint32_t at = 0; at < mi.size; at += mi.writesize)
        {
            if (fread(b, 1, mi.writesize, f) != mi.writesize) die("short");
            uint32_t i = 0;
            while (i < mi.writesize && b[i] == 0xff) i++;
            if (i < mi.writesize && pwrite(fd, b, mi.writesize, at) != (ssize_t)mi.writesize) die("write");
        }
        return 0;
    }
    if (!strcmp(argv[1], "hurt"))
    {
        int n = atoi(argv[3]);
        srand((unsigned)atoi(argv[4]));
        for (int k = 0; k < n * 50 && n; k++)
        {
            uint32_t at = (2 + (uint32_t)rand() % (mi.size / mi.erasesize - 2)) * mi.erasesize;
            if (pread(fd, b, mi.writesize, at + 2 * mi.writesize) != (ssize_t)mi.writesize || b[0] == 0xff) continue;
            erase(fd, at);
            for (uint32_t i = 0; i < mi.writesize; i++) b[i] = (unsigned char)rand();
            for (int q = 0; q < 8; q++) if (pwrite(fd, b, mi.writesize, at + (uint32_t)q * mi.writesize) < 0) die("hurt");
            n--;
        }
        return 0;
    }
    return 2;
}
