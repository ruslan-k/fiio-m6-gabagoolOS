/* The start picture's copy in the player's own storage: written, asked about
 * and thrown away (start-picture.h says what it is). GPLv2+.
 *
 * A file is written beside the one it replaces, synced, read back and only
 * then moved over it: power lost at any moment leaves the old one or the new
 * one, and a leftover ".new" is never read. */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include "start-picture.h"

#ifndef SP_STEP
#define SP_STEP(name) ((void)0)          /* the tests cut the power here */
#endif

static void sp_path(char *out, size_t n, const char *dir, const char *name) { snprintf(out, n, "%s/%s", dir, name); }
static ssize_t sp_read_all(const char *path, unsigned char *b, size_t n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    size_t got = 0;
    ssize_t r;
    while (got < n && (r = read(fd, b + got, n - got)) != 0)
    {
        if (r < 0) { if (errno == EINTR) continue; close(fd); return -1; }
        got += (size_t)r;
    }
    close(fd);
    return (ssize_t)got;
}
static bool sp_write_all(int fd, const void *data, size_t n)
{
    const unsigned char *p = data;
    while (n)
    {
        size_t k = n < 65536 ? n : 65536;
        ssize_t r = write(fd, p, k);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        p += r;
        n -= (size_t)r;
        SP_STEP("written");
    }
    return true;
}
static void sp_sync_dir(const char *dir)
{
    int fd = open(dir, O_RDONLY);
    if (fd >= 0) { fsync(fd); close(fd); }
}
/* a then b as the file `name`, whole or not at all */
static bool sp_put(const char *dir, const char *name, const void *a, size_t an, const void *b, size_t bn)
{
    char to[256], tmp[264];
    sp_path(to, sizeof to, dir, name);
    snprintf(tmp, sizeof tmp, "%s.new", to);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    SP_STEP("opened");
    bool ok = sp_write_all(fd, a, an) && (!bn || sp_write_all(fd, b, bn));
    if (fsync(fd)) ok = false;
    SP_STEP("synced");
    if (close(fd)) ok = false;
    unsigned char *back = ok ? malloc(an + bn + 1) : NULL;
    ok = back && sp_read_all(tmp, back, an + bn + 1) == (ssize_t)(an + bn) && !memcmp(back, a, an) && (!bn || !memcmp(back + an, b, bn));
    free(back);
    SP_STEP("read back");
    if (!ok || rename(tmp, to)) { unlink(tmp); return false; }
    SP_STEP("moved");
    sp_sync_dir(dir);
    return true;
}
/* room for n more bytes with keep_kb left over; only a storage of its own (/usr/data unmounted is
 * the read-only system) */
static bool sp_room(const char *dir, size_t n, int keep_kb)
{
    struct statvfs v;
    if (statvfs(dir, &v) || (v.f_flag & ST_RDONLY)) return false;
    return (unsigned long long)v.f_bavail * v.f_frsize / 1024 >= (unsigned long long)keep_kb + n / 1024 + 1;
}

uint32_t sp_source(const char *note) { return sp_crc(0, note, strlen(note)); }
static bool sp_file_is(const char *dir, const char *name, uint32_t src)
{
    char p[256];
    unsigned char b[SP_HEAD];
    struct sp_head h;
    struct stat st;
    sp_path(p, sizeof p, dir, name);
    return !stat(p, &st) && sp_read_all(p, b, sizeof b) == SP_HEAD && sp_head_read(b, &h) && h.src == src &&
           st.st_size == SP_HEAD + (long)h.len;
}
bool sp_copy_is(const char *dir, uint32_t src) { return sp_file_is(dir, SP_FILE, src); }
bool sp_gif_is(const char *dir, uint32_t src) { return sp_file_is(dir, SP_GIF, src); }
static void sp_remove(const char *dir, const char *name)
{
    char p[256], tmp[264];
    sp_path(p, sizeof p, dir, name);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    unlink(tmp);
    if (!unlink(p)) sp_sync_dir(dir);
}
void sp_gif_remove(const char *dir) { sp_remove(dir, SP_GIF); }
void sp_copy_remove(const char *dir) { sp_remove(dir, SP_GIF); sp_remove(dir, SP_FILE); }
/* the one there is this one in every byte (one gone bad is written again) */
static bool sp_copy_same(const char *dir, const unsigned char head[SP_HEAD], const void *px, size_t n)
{
    char p[256];
    sp_path(p, sizeof p, dir, SP_FILE);
    unsigned char *b = malloc(SP_HEAD + n + 1);
    bool same = b && sp_read_all(p, b, SP_HEAD + n + 1) == (ssize_t)(SP_HEAD + n) && !memcmp(b, head, SP_HEAD) && !memcmp(b + SP_HEAD, px, n);
    free(b);
    return same;
}
int sp_copy_put(const char *dir, const void *px, int w, int h, uint32_t src)
{
    if (w < 1 || h < 1 || w > SP_W || h > SP_H) return SP_FAILED;
    size_t n = (size_t)w * h * 2;
    struct sp_head hd = { w, h, sp_crc(0, px, n), src, (uint32_t)n, false };
    unsigned char b[SP_HEAD];
    sp_head_make(b, &hd);
    if (sp_copy_same(dir, b, px, n)) return SP_SAME;
    mkdir(dir, 0755);
    int r = !sp_room(dir, n, SP_KEEP_KB) ? SP_NO_ROOM : sp_put(dir, SP_FILE, b, sizeof b, px, n) ? SP_OK : SP_FAILED;
    if (r != SP_OK) sp_copy_remove(dir);         /* the one there is another picture's: none is better */
    return r;
}
/* The GIF, a piece at a time: it can be some MB, and nothing here may hold that much. Synced on the way, so
 * the music never waits for all of it at once. */
int sp_gif_put(const char *dir, const char *file, int w, int h, uint32_t src)
{
    if (w < 1 || h < 1 || w > SP_W || h > SP_H) return SP_FAILED;
    if (sp_file_is(dir, SP_GIF, src)) return SP_SAME;
    sp_gif_remove(dir);
    struct stat st;
    int in = open(file, O_RDONLY), out = -1, r = SP_FAILED;
    unsigned char *b = malloc(65536);
    char to[256], tmp[264];
    sp_path(to, sizeof to, dir, SP_GIF);
    snprintf(tmp, sizeof tmp, "%s.new", to);
    if (in < 0 || !b || fstat(in, &st) || st.st_size <= 13) goto done;
    if (st.st_size > SP_GIF_MOST) { r = SP_NO_ROOM; goto done; }
    mkdir(dir, 0755);
    if (!sp_room(dir, (size_t)st.st_size, SP_GIF_KEEP_KB)) { r = SP_NO_ROOM; goto done; }
    if ((out = open(tmp, O_RDWR | O_CREAT | O_TRUNC, 0644)) < 0) goto done;
    SP_STEP("gif opened");
    struct sp_head hd = { w, h, 0, src, (uint32_t)st.st_size, true };
    memset(b, 0, SP_HEAD);
    if (!sp_write_all(out, b, SP_HEAD)) goto done;      /* no header until the rest is there */
    uint32_t crc = 0, back = 0, got = 0, n = 0;
    ssize_t k;
    while (got < hd.len && (k = read(in, b, hd.len - got < 65536 ? hd.len - got : 65536)) > 0)
    {
        crc = sp_crc(crc, b, (size_t)k);
        got += (uint32_t)k;
        if (!sp_write_all(out, b, (size_t)k)) goto done;
        if (got % (512 * 1024) < 65536) fsync(out);
    }
    if (got != hd.len || fsync(out) || lseek(out, SP_HEAD, SEEK_SET) != SP_HEAD) goto done;
    SP_STEP("gif written");
    while ((k = read(out, b, 65536)) > 0) { back = sp_crc(back, b, (size_t)k); n += (uint32_t)k; }
    if (n != hd.len || back != crc) goto done;
    hd.px_crc = crc;
    sp_head_make(b, &hd);
    if (lseek(out, 0, SEEK_SET) || !sp_write_all(out, b, SP_HEAD) || fsync(out)) goto done;
    SP_STEP("gif synced");
    if (rename(tmp, to)) goto done;
    SP_STEP("gif moved");
    sp_sync_dir(dir);
    r = SP_OK;
done:
    if (in >= 0) close(in);
    if (out >= 0) close(out);
    if (r != SP_OK) unlink(tmp);
    free(b);
    return r;
}
int sp_light_put(const char *dir, int level)
{
    char p[256], b[8], was[8];
    if (level < 1 || level > SP_LIGHT_MAX) return SP_FAILED;
    int n = snprintf(b, sizeof b, "%d\n", level);
    sp_path(p, sizeof p, dir, SP_LIGHT);
    if (sp_read_all(p, (unsigned char *)was, sizeof was) == n && !memcmp(was, b, (size_t)n)) return SP_SAME;
    mkdir(dir, 0755);
    if (!sp_room(dir, 0, SP_KEEP_KB)) return SP_NO_ROOM;
    return sp_put(dir, SP_LIGHT, b, (size_t)n, NULL, 0) ? SP_OK : SP_FAILED;
}
int sp_light_held(void)
{
    char b[8];
    ssize_t n = sp_read_all(SP_TMP_LIGHT, (unsigned char *)b, sizeof b);
    return n > 0 ? sp_light_read(b, (size_t)n) : 0;
}
void sp_bad_done(void) { unlink(SP_TMP_BAD); }
void sp_light_done(void) { unlink(SP_TMP_LIGHT); }

static void sp_nap(int ms) { struct timespec t = { ms / 1000, ms % 1000 * 1000000L }; nanosleep(&t, NULL); }
/* its process, by the note it left and by what the system says runs under that number now */
static int sp_player_pid(void)
{
    char b[64], p[48];
    ssize_t n = sp_read_all(SP_TMP_PLAYER, (unsigned char *)b, 15);
    if (n <= 0) return 0;
    b[n] = 0;
    int pid = atoi(b);
    if (pid <= 1) return 0;
    snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    n = sp_read_all(p, (unsigned char *)b, sizeof b);
    static const char is[] = SP_TOOL "\0play";
    return n >= (ssize_t)sizeof is && !memcmp(b, is, sizeof is) ? pid : 0;
}
bool sp_player_running(void) { return sp_player_pid() != 0; }
void sp_player_finish(void) { int pid = sp_player_pid(); if (pid) kill(pid, SIGUSR1); }
void sp_player_stop(void)
{
    int pid = sp_player_pid();
    if (!pid) return;
    kill(pid, SIGTERM);
    for (int k = 0; k < 60; k++) { if (!sp_player_pid()) return; sp_nap(5); }
    kill(pid, SIGKILL);                  /* it hangs: a killed process draws nothing more */
    for (int k = 0; k < 60 && sp_player_pid(); k++) sp_nap(5);
}
void sp_last_done(void) { unlink(SP_TMP_LAST); unlink(SP_TMP_LAST ".new"); }
uint16_t *sp_player_last(int *w, int *h)
{
    struct sp_head hd;
    size_t most = SP_HEAD + SP_W * SP_H * 2 + 1;
    unsigned char *b = malloc(most);
    ssize_t n = b ? sp_read_all(SP_TMP_LAST, b, most) : -1;
    unlink(SP_TMP_LAST);
    if (n < 0 || !sp_whole(b, (size_t)n, &hd)) { free(b); return NULL; }
    memmove(b, b + SP_HEAD, hd.len);
    *w = hd.w; *h = hd.h;
    return (uint16_t *)b;
}
bool sp_start_keep(const char *dir, bool chosen, uint32_t src)
{
    if (chosen && sp_copy_is(dir, src)) return sp_player_running();
    sp_player_stop();
    sp_last_done();
    sp_copy_remove(dir);
    return false;
}
static long sp_size(const char *dir, const char *name)
{
    char p[256];
    struct stat st;
    sp_path(p, sizeof p, dir, name);
    return stat(p, &st) ? -1 : (long)st.st_size;
}
long sp_room_held(const char *dir)
{
    static const char *const names[] = { SP_FILE, SP_GIF, SP_FILE ".new", SP_GIF ".new" };
    long all = 0;
    for (int k = 0; k < 4; k++) { long n = sp_size(dir, names[k]); if (n > 0) all += n; }
    return (all + 1023) / 1024;
}
bool sp_give_room(const char *dir)
{
    if (!sp_room_held(dir)) return false;
    sp_player_stop();
    sp_last_done();
    sp_copy_remove(dir);
    sync();
    return true;
}
