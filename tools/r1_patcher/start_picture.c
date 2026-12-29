/* The start picture before anything else of ours runs. GPLv2+.
 *
 * Put into the player's system beside HiBy's start scripts, which call it
 * four times (start_picture_inject.sh adds the lines):
 *
 *   start_picture load     before the drivers: takes the picture and the
 *                          light's level out of the player's own storage
 *                          into /tmp. The storage is only looked at: mounted
 *                          read-only on a folder of its own, let go again.
 *   start_picture show     the screen is ready and HiBy's program has drawn
 *                          the logo, the light still off: the picture over it.
 *   start_picture play     a GIF, from when the light is on: plays until it is
 *                          told to stop (start-picture.c), somebody else has
 *                          drawn, or SP_PLAY_S are over. Its first frame is
 *                          what "show" put up: with anything wrong that stays.
 *   start_picture settle   before HiBy's script mounts the storage for the
 *                          rest of the start: nothing of "load" is left.
 *
 * HiBy's mount_ubifs.sh erases the storage when it can't attach or mount it,
 * so nothing here may be in its way:
 *  - "load" ends before the start goes on, so the two never run side by side
 *  - it never erases, never formats, never mounts for writing. A storage
 *    with nothing on it is not attached (attaching one formats it)
 *  - it is left attached: that script goes on from an attached one
 *  - it is mounted under the name HiBy's script looks for, and that script
 *    leaves a storage alone that it finds mounted
 *  - if the flash hangs under it, "settle" waits, and says 7 when it still
 *    hangs: then HiBy's script is not run on top
 * It is never let go lazily (MNT_DETACH): it would still be there read-only,
 * HiBy's script could not mount it for writing, and would erase it.
 * Anything unexpected ends it with nothing done, and the start goes on with
 * the logo. */
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include "start-picture.h"

static ssize_t gif_read(int fd, void *b, size_t n);
static off_t gif_seek(int fd, off_t at, int whence);
#define SL_GIF_READ gif_read
#define SL_GIF_SEEK gif_seek
#include "sloppy_gif.h"

#ifndef SP_PART
#define SP_PART "userdata"
#endif
#ifndef SP_FB
#define SP_FB "/dev/fb0"
#endif
#ifndef SP_HOOK
#define SP_HOOK(name) ((void)0)          /* the tests stop, crash or hang it here */
#endif
#define SP_UBI 1                         /* the number HiBy's script gives it */
#define SP_VOLUME "/dev/ubi1_0"          /* and the name it mounts and looks for */
#define SP_MOUNT SP_TMP "/storage"
#define SP_PID SP_TMP "/pid"
#define SP_LOAD_MS 1500
#define SP_SETTLE_MS 10000
#ifndef SP_PLAY_S
#define SP_PLAY_S 20
#endif

/* linux/ubi: <mtd/ubi-user.h> is not in every toolchain */
struct sp_attach { int32_t ubi_num, mtd_num, vid_hdr_offset; int16_t max_beb_per1024; int8_t padding[10]; };
#define SP_IOCATT _IOW('o', 64, struct sp_attach)

static void say(const char *what)
{
    int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    char b[160];
    int n = snprintf(b, sizeof b, "start picture: %s\n", what);
    if (fd >= 0) { if (write(fd, b, (size_t)n) < 0) { } close(fd); }
}
static void nap(int ms) { struct timespec t = { ms / 1000, ms % 1000 * 1000000L }; nanosleep(&t, NULL); }
static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000; }
static ssize_t slurp(const char *path, void *b, size_t n)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return -1;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); errno = EIO; return -1; }
    size_t got = 0;
    ssize_t r;
    while (got < n && (r = read(fd, (char *)b + got, n - got)) != 0)
    {
        if (r < 0) { if (errno == EINTR) continue; int e = errno; close(fd); errno = e; return -1; }
        got += (size_t)r;
    }
    close(fd);
    return (ssize_t)got;
}
static bool spill(const char *path, const void *b, size_t n)
{
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    bool ok = write(fd, b, n) == (ssize_t)n;
    if (close(fd)) ok = false;
    if (ok && !rename(tmp, path)) return true;
    unlink(tmp);
    return false;
}
static int number(const char *path)
{
    char b[24];
    ssize_t n = slurp(path, b, sizeof b - 1);
    if (n <= 0) return -1;
    b[n] = 0;
    return atoi(b);
}
/* a device by what the kernel says it is, in our own folder: /dev may not have it yet this early */
static bool node(const char *sys, const char *at, mode_t kind)
{
    char b[24];
    int ma, mi;
    ssize_t n = slurp(sys, b, sizeof b - 1);
    if (n <= 0) return false;
    b[n] = 0;
    if (sscanf(b, "%d:%d", &ma, &mi) != 2) return false;
    return !mknod(at, kind | 0600, makedev(ma, mi)) || errno == EEXIST;
}

/* The attached storage's two names, which HiBy's script waits for and mdev makes as well. The volume's first: with
 * the other there and this one not, that script would make a volume. */
static bool names(void)
{
    bool ok = node("/sys/class/ubi/ubi1_0/dev", SP_VOLUME, S_IFCHR);
    return node("/sys/class/ubi/ubi1/dev", "/dev/ubi1", S_IFCHR) && ok;
}
/* mounted anywhere under our name or on our folder? */
static bool is_mounted(void)
{
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return true;                 /* can't tell: as if it were */
    char line[512];
    bool yes = false;
    while (!yes && fgets(line, sizeof line, f)) yes = strstr(line, " " SP_MOUNT " ") != NULL;
    fclose(f);
    return yes;
}
static bool let_go(void)
{
    for (int k = 0; k < 20 && is_mounted(); k++)
    {
        if (umount2(SP_MOUNT, 0)) nap(10);
    }
    return !is_mounted();
}

/* the flash part by its name, and that there is a storage on it at all: attaching an empty one formats it */
static int part_find(void)
{
    FILE *f = fopen("/proc/mtd", "r");
    if (!f) return -1;
    char line[160], name[80];
    unsigned long size = 0, erase = 0;
    int mtd = -1, k;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "mtd%d: %lx %lx \"%79[^\"]\"", &k, &size, &erase, name) == 4 && !strcmp(name, SP_PART)) { mtd = k; break; }
    fclose(f);
    if (mtd < 0 || erase < 4096 || size < erase) return -1;
    char sys[64];
    snprintf(sys, sizeof sys, "/sys/class/mtd/mtd%dro/dev", mtd);
    if (!node(sys, SP_TMP "/part", S_IFCHR)) return -1;
    int fd = open(SP_TMP "/part", O_RDONLY | O_CLOEXEC);
    bool found = false;
    static unsigned char page[4096];
    for (unsigned long at = 0; fd >= 0 && !found && at < size; at += erase)
        found = pread(fd, page, 2048, (off_t)at) >= 4 && !memcmp(page, "UBI#", 4);
    if (fd >= 0) close(fd);
    unlink(SP_TMP "/part");
    return found ? mtd : -1;
}
/* a GIF of the same picture: as much of it as plays until the storage is mounted for good */
static void take_gif(const struct sp_head *pic)
{
    static unsigned char b[SP_HEAD + SP_GIF_HEAD];
    struct sp_head h;
    ssize_t n = slurp(SP_MOUNT "/gabagool/" SP_GIF, b, sizeof b);
    if (n < 0) { if (errno != ENOENT) spill(SP_TMP_BAD, "1\n", 2); return; }
    if (n <= SP_HEAD || !sp_head_read(b, &h) || !h.gif || h.src != pic->src || h.w != pic->w || h.h != pic->h ||
        (h.len <= SP_GIF_HEAD && ((size_t)n != SP_HEAD + (size_t)h.len || sp_crc(0, b + SP_HEAD, h.len) != h.px_crc)) ||
        (h.len > SP_GIF_HEAD && (size_t)n != sizeof b))
        { say("the GIF is not whole: its first frame"); spill(SP_TMP_BAD, "1\n", 2); return; }
    spill(SP_TMP_GIF, b, (size_t)n);
}
static void take(void)
{
    static unsigned char b[SP_HEAD + SP_W * SP_H * 2 + 1];
    struct sp_head h;
    ssize_t n = slurp(SP_MOUNT "/gabagool/" SP_LIGHT, b, 8);
    int light = n > 0 ? sp_light_read((char *)b, (size_t)n) : 0;
    if (light) spill(SP_TMP_LIGHT, b, (size_t)n);
    SP_HOOK("half");
    n = slurp(SP_MOUNT "/gabagool/" SP_FILE, b, sizeof b);
    if (n < 0 && errno != ENOENT) { say("the copy can't be read"); spill(SP_TMP_BAD, "1\n", 2); }
    else if (n < 0) say("none kept");
    else if (!sp_whole(b, (size_t)n, &h)) { say("the copy is not whole, left alone"); spill(SP_TMP_BAD, "1\n", 2); }
    else if (spill(SP_TMP_PIC, b, (size_t)n)) { say("taken"); take_gif(&h); }
}
/* all of it that touches the storage, in a process of its own */
static void load(void)
{
    char sys[64];
    int mtd = part_find();
    if (mtd < 0) { say("no storage on the flash yet"); return; }
    SP_HOOK("found");
    if (!access("/sys/class/ubi/ubi1", F_OK)) { say("the storage is in use already"); return; }
    if (!node("/sys/class/misc/ubi_ctrl/dev", SP_TMP "/ctrl", S_IFCHR)) return;
    int ctrl = open(SP_TMP "/ctrl", O_RDONLY | O_CLOEXEC);
    unlink(SP_TMP "/ctrl");
    if (ctrl < 0) return;
    struct sp_attach a = { .ubi_num = SP_UBI, .mtd_num = mtd };
    if (ioctl(ctrl, SP_IOCATT, &a) < 0) { say("the storage could not be attached"); close(ctrl); return; }
    SP_HOOK("attached");
    snprintf(sys, sizeof sys, "/sys/class/ubi/ubi%d_0/", SP_UBI);
    char p[96];
    snprintf(p, sizeof p, "%scorrupted", sys);
    bool good = number(p) == 0;
    snprintf(p, sizeof p, "%supd_marker", sys);
    good = good && number(p) == 0;
    good = names() && good;
    mkdir(SP_MOUNT, 0700);
    if (good && !mount(SP_VOLUME, SP_MOUNT, "ubifs", MS_RDONLY | MS_NOATIME | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL))
    {
        SP_HOOK("mounted");
        take();
        SP_HOOK("taken");
    }
    else say("the storage could not be read");
    let_go();
    SP_HOOK("let go");
    /* It stays attached, whatever happened: HiBy's script looks for that first and goes on from there.
     * Detached, its /dev names go away a moment later, and that script erases what it can't mount. */
    close(ctrl);
}
static bool gone(pid_t pid, int ms)
{
    for (long t0 = now_ms();; nap(5))
    {
        pid_t r = waitpid(pid, NULL, WNOHANG);
        if (r == pid || (r < 0 && errno == ECHILD && kill(pid, 0) && errno == ESRCH)) return true;
        if (now_ms() - t0 >= ms) return false;
    }
}
static int cmd_load(void)
{
    mkdir(SP_TMP, 0700);
    unlink(SP_TMP_PIC);
    unlink(SP_TMP_LIGHT);
    unlink(SP_TMP_BAD);
    unlink(SP_TMP_GIF);
    unlink(SP_TMP_LAST);
    pid_t pid = fork();
    if (pid < 0) return 1;
    if (!pid) { prctl(PR_SET_PDEATHSIG, SIGKILL); load(); _exit(0); }
    char b[16];
    int n = snprintf(b, sizeof b, "%d\n", (int)pid);
    spill(SP_PID, b, (size_t)n);         /* for "settle", should this one end first */
    if (!gone(pid, SP_LOAD_MS))
    {
        say("took too long, stopped");
        kill(pid, SIGKILL);
        if (!gone(pid, 200)) return 1;
    }
    unlink(SP_PID);
    return let_go() ? 0 : 1;
}
static int cmd_settle(void)
{
    int pid = number(SP_PID);
    if (pid > 1)
    {
        long t0 = now_ms();
        while (!kill(pid, 0) && now_ms() - t0 < SP_SETTLE_MS) nap(20);
        if (!kill(pid, 0)) { say("the flash hangs, the storage is not touched"); return 7; }
        unlink(SP_PID);
    }
    names();
    if (!let_go()) say("still mounted: HiBy's script will leave it alone");
    rmdir(SP_MOUNT);
    return 0;
}
static int cmd_show(void)
{
    static unsigned char b[SP_HEAD + SP_W * SP_H * 2 + 1];
    static uint16_t out[SP_W * SP_H];
    struct sp_head h;
    ssize_t n = slurp(SP_TMP_PIC, b, sizeof b);
    unlink(SP_TMP_PIC);                  /* memory: /tmp is RAM */
    if (n < 0 || !sp_whole(b, (size_t)n, &h)) { unlink(SP_TMP_GIF); return 1; }
    sp_render(out, b + SP_HEAD, h.w, h.h);
    SP_HOOK("rendered");
    int fd = open(SP_FB, O_RDWR | O_CLOEXEC);
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) return 1;
    if (v.xres != SP_W || v.yres != SP_H || v.bits_per_pixel != 16 || f.line_length != SP_W * 2 || f.smem_len < sizeof out) return 1;
    unsigned char *fb = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) return 1;
    /* every page the screen can be turned to: the boot menu and GabagoolOS open it at the first */
    for (size_t at = 0; at + sizeof out <= f.smem_len; at += sizeof out) memcpy(fb + at, out, sizeof out);
    ioctl(fd, FBIOPAN_DISPLAY, &v);
    say("shown");
    return 0;
}

/* ---- play: the GIF ---- */
static volatile sig_atomic_t told_stop, told_finish;
static void on_signal(int s) { if (s == SIGUSR1) told_finish = 1; else told_stop = 1; }
static struct { int head, whole; off_t at, len, first; struct sp_head h; } gif = { .head = -1, .whole = -1 };
/* The GIF itself behind the header: its first part out of /tmp, the rest from the player's storage once that is
 * mounted for the start (it is by the time the first part has played; waited for a little, the frame standing) */
static ssize_t gif_read(int fd, void *b, size_t n)
{
    (void)fd;
    if (gif.at >= gif.len) return 0;
    if ((off_t)n > gif.len - gif.at) n = (size_t)(gif.len - gif.at);
    ssize_t r;
    if (gif.at < gif.first)
    {
        if ((off_t)n > gif.first - gif.at) n = (size_t)(gif.first - gif.at);
        r = pread(gif.head, b, n, SP_HEAD + gif.at);
    }
    else
    {
        for (int k = 0; gif.whole < 0 && k < 150 && !told_stop && !told_finish; k++)
        {
            unsigned char hd[SP_HEAD];
            struct sp_head h;
            gif.whole = open(SP_DIR "/" SP_GIF, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            if (gif.whole < 0) { nap(20); continue; }
            if (pread(gif.whole, hd, sizeof hd, 0) != sizeof hd || !sp_head_read(hd, &h) || h.px_crc != gif.h.px_crc || h.len != gif.h.len)
                return -1;
        }
        r = gif.whole < 0 ? -1 : pread(gif.whole, b, n, SP_HEAD + gif.at);
    }
    if (r > 0) gif.at += r;
    return r;
}
static off_t gif_seek(int fd, off_t at, int whence) { (void)fd; (void)whence; return gif.at = at; }

#define SEEN_X 8
#define SEEN_Y 24
/* what we last put at some places of the screen: other pixels there are somebody else's */
static uint16_t seen[SEEN_Y][SEEN_X];
static size_t seen_at(int y, int x) { return (size_t)(SP_H / SEEN_Y * y + 13) * SP_W + SP_W / SEEN_X * x + 27; }
static bool still_ours(int fd, const volatile uint16_t *fb)
{
    struct fb_var_screeninfo v;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || v.yoffset) return false;
    for (int y = 0; y < SEEN_Y; y++)
        for (int x = 0; x < SEEN_X; x++)
            if (fb[seen_at(y, x)] != seen[y][x]) return false;
    return true;
}
/* Remembered from what we draw, never read off the screen: read back, the boot menu's own screen, drawn just
 * before, would pass for ours. row: the picture's part of screen row Y; NULL for the dark around it */
static void drew(int Y, const uint16_t *row, const struct sp_place *p)
{
    int y = (Y - 13) / (SP_H / SEEN_Y);
    if (Y < 13 || (Y - 13) % (SP_H / SEEN_Y) || y >= SEEN_Y) return;
    for (int x = 0; x < SEEN_X; x++)
    {
        int X = SP_W / SEEN_X * x + 27 - p->x0;
        seen[y][x] = row && X >= 0 && X < p->dw ? row[X] : SP_DARK;
    }
}
static int cmd_play(void)
{
    static struct sl_gif g;
    static uint16_t now[SP_W * SP_H], was[SP_W * SP_H], row[SP_W];
    unsigned char hd[SP_HEAD];
    char b[16];
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
    alarm(SP_PLAY_S);                    /* whatever happens, it is gone by then */
    int o = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (o >= 0) { if (write(o, "1000", 4) < 0) { } close(o); }
    if (nice(5) == -1) { }
    gif.head = open(SP_TMP_GIF, O_RDONLY | O_CLOEXEC);
    unlink(SP_TMP_GIF);
    if (gif.head < 0 || pread(gif.head, hd, sizeof hd, 0) != sizeof hd || !sp_head_read(hd, &gif.h) || !gif.h.gif) return 1;
    gif.len = gif.h.len;
    gif.first = gif.len < SP_GIF_HEAD ? gif.len : SP_GIF_HEAD;
    int w = gif.h.w, h = gif.h.h, ms;
    struct sp_place p = sp_place(w, h);
    if (sl_gif_open(&g, 0) || g.w != w || g.h != h || (ms = sl_gif_next(&g, now)) < 0) return 1;
    memcpy(was, now, (size_t)w * h * 2);
    int fd = open(SP_FB, O_RDWR | O_CLOEXEC);
    struct fb_fix_screeninfo f;
    if (fd < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &f) || f.line_length != SP_W * 2 || f.smem_len < SP_W * SP_H * 2) return 1;
    uint16_t *fb = mmap(NULL, SP_W * SP_H * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) return 1;
    int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
    /* what 'show' put up: this same first frame. Anything else there is somebody's, and nothing is drawn */
    for (int y = 0; y < SP_H; y++)
    {
        bool in = y >= p.y0 && y < p.y0 + p.dh;
        if (in) sp_render_row(row, (unsigned char *)now, &p, sp_place_row(&p, y - p.y0));
        drew(y, in ? row : NULL, &p);
    }
    if (!spill(SP_TMP_PLAYER, b, (size_t)n)) return 1;   /* nobody could stop it: not without */
    long due = now_ms() + ms, begun = now_ms(), finish = 0;
    int shown = 0, late = 0;
    bool ours = true, ended = false;
    while (!told_stop && !ended)
    {
        SP_HOOK("playing");
        if (told_finish && !finish) finish = now_ms() + SP_GIF_FINISH_MS;
        if (finish && now_ms() >= finish) break;
        long wait = due - now_ms();
        if (wait > 0) { nap(wait < 20 ? (int)wait : 20); continue; }
        /* the frame that is due; those whose time is over are read and passed over while that is quick */
        long t0 = now_ms();
        int passed = 0;
        do
        {
            if ((ms = sl_gif_next(&g, now)) < 0)
            {
                /* the pass is over: its last frame stays when that is what was asked, or it has only one */
                if (told_finish || g.frames < 2 || !sl_gif_rewind(&g)) { ended = true; break; }
                memset(now, 0, (size_t)w * h * 2);
                if ((ms = sl_gif_next(&g, now)) < 0) { ended = true; break; }
            }
            due += ms;
            passed++;
        } while (now_ms() >= due && now_ms() - t0 < 60 && !told_stop);
        late += passed > 1 ? passed - 1 : 0;
        if (now_ms() > due) due = now_ms();
        if (!still_ours(fd, fb)) { ours = false; break; }
        for (int y = 0, sy = -1, same = 0; y < p.dh; y++)
        {
            int s = sp_place_row(&p, y);
            if (s != sy) { sy = s; same = !memcmp(now + (size_t)s * w, was + (size_t)s * w, (size_t)w * 2); if (!same) sp_render_row(row, (unsigned char *)now, &p, s); }
            if (!same) { memcpy(fb + (size_t)(p.y0 + y) * SP_W + p.x0, row, (size_t)p.dw * 2); drew(p.y0 + y, row, &p); }
        }
        memcpy(was, now, (size_t)w * h * 2);
        shown++;
    }
    if (ours)
    {
        /* the frame it ends on, for GabagoolOS to go on from: what is on the screen, not one read after it */
        static unsigned char out[SP_HEAD + SP_W * SP_H * 2];
        struct sp_head l = { w, h, sp_crc(0, was, (size_t)w * h * 2), gif.h.src, (uint32_t)w * h * 2, false };
        sp_head_make(out, &l);
        memcpy(out + SP_HEAD, was, l.len);
        spill(SP_TMP_LAST, out, SP_HEAD + l.len);
    }
    char s[120];
    snprintf(s, sizeof s, "played %d frames in %ld ms, %d passed over, %s", shown, now_ms() - begun, late, ours ? "done" : "somebody else drew");
    say(s);
    unlink(SP_TMP_PLAYER);
    return 0;
}
int main(int argc, char **argv)
{
    const char *what = argc == 2 ? argv[1] : "";
    if (!strcmp(what, "load")) return cmd_load();
    if (!strcmp(what, "settle")) return cmd_settle();
    if (!strcmp(what, "show")) { alarm(3); return cmd_show(); }
    if (!strcmp(what, "play")) return cmd_play();
    fprintf(stderr, "usage: %s load|show|play|settle\n", argv[0]);
    return 2;
}
