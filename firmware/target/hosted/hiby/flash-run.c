/* The player started from the R1's own flash, not from RAM. GPLv2+.
 *
 * The boot menu copies the player (13 MB) to /tmp and starts it there, so
 * the card can be handed to a computer in USB mode. /tmp is RAM, and RAM
 * that is never given back: a quarter of the R1's 57 MB, all of it held
 * whether the player uses those pages or not. With Bluetooth on that left
 * 5 to 6 MB, where the card's cache runs cold and the stalls and dropouts
 * came from (test R1 logs, November). Started from a file on the flash
 * (/usr/data: ubifs, 34 MB free on both test R1s), the kernel keeps only
 * the pages in use and reads the others back when they are wanted.
 *
 * Nothing here may ever keep the player from starting:
 *  - a new build's first start makes the copy before anything opens (4 to
 *    6 s, once), reads it back and compares it before it is trusted; if it
 *    can't be made, the player runs from /tmp and a thread tries again later
 *  - a start from the flash leaves a mark that the player takes away once
 *    its screen is up. A mark still there at the next start means that
 *    start never got that far. Once can be the battery or Power held during
 *    a long start: the player starts from /tmp and the flash is tried again
 *    the time after. Twice with no good start from the flash between: the
 *    copy goes and that build is not tried from the flash again
 *  - whatever cannot be read, written or run leaves things as they were
 *
 * The paths are arguments so the test can run it all in a folder. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include "flash-run.h"
#include "start-picture.h"

#ifndef ST_NOEXEC
#define ST_NOEXEC 0                  /* not everywhere the test is built */
#endif
#define FR_ENV      "GABAGOOL_FROM_FLASH"
/* Left free on the flash for the stock player's own files, measured after the copy is written: the
 * flash (ubifs) compresses, so the 14 MB player takes about half that, and a check against its whole
 * size plus 8 MB refused every start on players with 15 MB free (GB-37G5X and seven more reports from
 * one owner, GB-4XJVT: "no flash copy made (4)" each start, every session in /tmp, 2 to 8 MB free, then
 * freezes and resets) */
#ifndef FR_KEEP_KB
#define FR_KEEP_KB  6144
#endif
#define FR_CUT_NOTE "cut"                 /* the build whose last start from the flash did not come up */
#define FR_ROOM_NOTE "room"               /* a copy that didn't leave room: free KiB then, and the size */

static int fr_state = FLASH_RUN_OFF;
int flash_run_state(void) { return fr_state; }
const char *flash_run_says(void)
{
    switch (fr_state)
    {
    case FLASH_RUN_FLASH:      return "from the flash copy (the copy in /tmp is gone, its memory free)";
    case FLASH_RUN_NO_COPY:    return "from /tmp: no flash copy of this build yet, one is made for the next start";
    case FLASH_RUN_GAVE_UP:    return "from /tmp: two starts from the flash did not come up, so this build stays here";
    case FLASH_RUN_CUT:        return "from /tmp: the last start from the flash was cut short; the next one tries it again";
    case FLASH_RUN_BAD:        return "from /tmp: this build's flash copy failed before";
    case FLASH_RUN_EXEC:       return "from /tmp: the flash copy would not run";
    default:                   return "from /tmp";
    }
}

static void fr_path(char *out, size_t n, const char *dir, const char *name) { snprintf(out, n, "%s/%s", dir, name); }

/* a file's size and a sum of its bytes; false if it cannot be read whole */
static bool fr_sum(const char *path, unsigned long *size, uint32_t *sum)
{
    static unsigned char buf[32768];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    uint32_t h = 2166136261u;
    unsigned long total = 0;
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0)
    {
        for (ssize_t i = 0; i < n; i++) h = (h ^ buf[i]) * 16777619u;
        total += (unsigned long)n;
    }
    close(fd);
    if (n < 0) return false;
    *size = total; *sum = h;
    return true;
}
/* "size sum" in a small file, written whole or not at all */
static bool fr_note_is(const char *dir, const char *name, unsigned long size, uint32_t sum)
{
    char p[256], b[48] = "", want[48];
    fr_path(p, sizeof p, dir, name);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return false;
    b[n] = '\0';
    snprintf(want, sizeof want, "%lu %08lx\n", size, (unsigned long)sum);
    return !strcmp(b, want);
}
static bool fr_note_write(const char *dir, const char *name, unsigned long size, uint32_t sum)
{
    char p[256], t[260], b[48];
    fr_path(p, sizeof p, dir, name);
    snprintf(t, sizeof t, "%s.new", p);
    int n = snprintf(b, sizeof b, "%lu %08lx\n", size, (unsigned long)sum);
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    bool ok = write(fd, b, (size_t)n) == n;
    if (fsync(fd)) ok = false;
    if (close(fd)) ok = false;
    if (!ok || rename(t, p)) { unlink(t); return false; }
    return true;
}
static void fr_forget(const char *dir)
{
    char p[256];
    fr_path(p, sizeof p, dir, FLASH_RUN_FILE); unlink(p);
    fr_path(p, sizeof p, dir, FLASH_RUN_FILE ".new"); unlink(p);
    fr_path(p, sizeof p, dir, "sum"); unlink(p);
}

static int fr_make(const char *src, const char *dir, bool gentle);

/* At the very start, before anything is opened. Returns only when the
 * player is to carry on where it is. */
void flash_run_boot(const char *src, const char *dir)
{
    char dst[256], mark[256], cut[256];
    fr_path(dst, sizeof dst, dir, FLASH_RUN_FILE);
    fr_path(mark, sizeof mark, dir, "trying");
    fr_path(cut, sizeof cut, dir, FR_CUT_NOTE);
    if (getenv(FR_ENV)) { fr_state = FLASH_RUN_FLASH; return; }
    unsigned long size = 0;
    uint32_t sum = 0;
    fr_state = FLASH_RUN_OFF;
    if (!fr_sum(src, &size, &sum) || !size) return;
    if (!access(mark, F_OK))
    {
        /* the start before this one went to the flash copy and never said its screen was up. The mark is only
         * made for the build "sum" names: with another in /tmp now, this one is not to blame */
        if (fr_note_is(dir, "sum", size, sum))
        {
            /* the note before the mark goes: a cut in between counts twice, never not at all */
            if (!fr_note_is(dir, FR_CUT_NOTE, size, sum) && fr_note_write(dir, FR_CUT_NOTE, size, sum))
                fr_state = FLASH_RUN_CUT;
            else
            {
                fr_forget(dir);
                fr_note_write(dir, "bad", size, sum);
                unlink(cut);
                fr_state = FLASH_RUN_GAVE_UP;
            }
            unlink(mark);
            return;
        }
        unlink(mark);
    }
    if (fr_note_is(dir, "bad", size, sum)) { fr_state = FLASH_RUN_BAD; return; }
    struct stat st;
    if (!fr_note_is(dir, "sum", size, sum) || stat(dst, &st) || (unsigned long)st.st_size != size)
    {
        /* made now, not later: run from /tmp, a whole first session had 13 MB less and froze on it */
        if (fr_make(src, dir, false)) { fr_state = FLASH_RUN_NO_COPY; return; }
    }
    int fd = open(mark, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { fr_state = FLASH_RUN_NO_COPY; return; }
    fsync(fd);
    close(fd);
    setenv(FR_ENV, "1", 1);
    char *argv[] = { dst, NULL };
    chmod(dst, 0755);
    execv(dst, argv);
    /* still here: it would not run. Never again for this build. */
    unsetenv(FR_ENV);
    unlink(mark);
    fr_forget(dir);
    fr_note_write(dir, "bad", size, sum);
    fr_state = FLASH_RUN_EXEC;
}

/* the screen is up: the start from the flash worked */
void flash_run_ok(const char *src, const char *dir)
{
    char p[256];
    if (fr_state != FLASH_RUN_FLASH) return;
    fr_path(p, sizeof p, dir, FR_CUT_NOTE);
    unlink(p);
    fr_path(p, sizeof p, dir, "trying");
    unlink(p);
    int fd = open(dir, O_RDONLY);        /* gone on the flash too: a cut right after this is not a failed start */
    if (fd >= 0) { fsync(fd); close(fd); }
    unlink(src);                         /* the copy in RAM: nothing runs from it now */
}

static bool fr_noted;                    /* refused by the room note alone */
/* The copy itself: src to the flash, read back and compared, its "sum"
 * note last. gentle: a pause after each block, for the music and the screen. */
static int fr_make_once(const char *src, const char *dir, bool gentle)
{
    char dst[256], tmp[260];
    fr_noted = false;
    unsigned long size = 0, back = 0;
    uint32_t sum = 0, sum_back = 0;
    if (!fr_sum(src, &size, &sum) || !size) return 2;
    mkdir(dir, 0755);
    fr_path(dst, sizeof dst, dir, FLASH_RUN_FILE);
    snprintf(tmp, sizeof tmp, "%s.new", dst);
    fr_forget(dir);                      /* another build's: its room is ours */
    struct statvfs v;
    if (statvfs(dir, &v) || (v.f_flag & (ST_RDONLY | ST_NOEXEC))) return 3;
    unsigned long long free_kb = (unsigned long long)v.f_bavail * v.f_frsize / 1024;
    if (free_kb < FR_KEEP_KB) return 4;
    /* tried with no more room than then, and no smaller a player: not written again (14 MB a start) */
    {
        char p[256], b[64] = "";
        fr_path(p, sizeof p, dir, FR_ROOM_NOTE);
        int fd = open(p, O_RDONLY);
        if (fd >= 0)
        {
            ssize_t n = read(fd, b, sizeof b - 1);
            close(fd);
            unsigned long long was_kb = 0;
            unsigned long was_size = 0;
            if (n > 0 && sscanf(b, "%llu %lu", &was_kb, &was_size) == 2 &&
                free_kb + (unsigned long)sp_room_held(dir) < was_kb + 1024 && size >= was_size)
                { fr_noted = true; return 4; }
        }
    }
    int in = open(src, O_RDONLY), out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    bool ok = in >= 0 && out >= 0, full = false;
    static unsigned char buf[32768];
    ssize_t n = 0;
    while (ok && (n = read(in, buf, sizeof buf)) > 0)
    {
        errno = 0;
        ssize_t w = write(out, buf, (size_t)n);
        ok = w == n;
        full = w >= 0 ? !ok : errno == ENOSPC;
        if (gentle) usleep(2000);        /* the music and the screen first */
    }
    if (n < 0) ok = false;
    if (in >= 0) close(in);
    if (out >= 0) { if (fsync(out)) { ok = false; if (errno == ENOSPC) full = true; } if (close(out)) ok = false; }
    /* read back from the flash and compared: only a whole, true copy is kept */
    if (ok) ok = fr_sum(tmp, &back, &sum_back) && back == size && sum_back == sum;
    if (!ok && !full) { unlink(tmp); return 5; }
    /* what it really took: the room left must still be the stock player's */
    if (full || (!statvfs(dir, &v) && (unsigned long long)v.f_bavail * v.f_frsize / 1024 < FR_KEEP_KB))
    {
        unlink(tmp);
        char p[256], t[260], b[64];
        fr_path(p, sizeof p, dir, FR_ROOM_NOTE);
        snprintf(t, sizeof t, "%s.new", p);
        int len = snprintf(b, sizeof b, "%llu %lu\n", free_kb, size);
        int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
        {
            bool w = write(fd, b, (size_t)len) == len;
            close(fd);
            if (!w || rename(t, p)) unlink(t);
        }
        return 4;
    }
    if (rename(tmp, dst)) { unlink(tmp); return 5; }
    {
        char p[256];
        fr_path(p, sizeof p, dir, FR_ROOM_NOTE);
        unlink(p);
    }
    if (!fr_note_write(dir, "sum", size, sum)) { fr_forget(dir); return 6; }
    return 0;
}

/* The start picture's copies share this folder and are only a nicety: made again from the card when there is
 * room. When the player does not fit, both go and it is tried once more (not one by one: a try writes all of
 * the player, 4 to 6 s). Nobody else's file is ever touched. The room note is measured with both gone, and asked counting both as room (above): so
 * they are not thrown out at every start for a player that would not fit without them either. */
static int fr_make(const char *src, const char *dir, bool gentle)
{
    int r = fr_make_once(src, dir, gentle);
    if (r == 4 && !fr_noted && sp_give_room(dir))
    {
        char p[256];
        fr_path(p, sizeof p, dir, FR_ROOM_NOTE);
        unlink(p);                       /* it was measured with them there */
        r = fr_make_once(src, dir, gentle);
    }
    return r;
}

/* Make the flash copy of the build that is running from src: for the next
 * start. Slow (the flash is written through, a few seconds), so on a thread
 * of its own. 0: made, or there already; otherwise why not. */
int flash_run_copy(const char *src, const char *dir)
{
    if (fr_state != FLASH_RUN_NO_COPY) return 1;
    return fr_make(src, dir, true);
}

/* An update has just put a new player on the card (prog), and the player
 * restarts on it: its flash copy is made now, so that the first start of
 * the new build runs from the flash too. Started from /tmp it had a quarter
 * of the memory less, the whole first session after every update (4 MB free
 * while playing, covers 7 to 40 s, an R1, 18 Dec). The start checks the copy
 * against the player the boot menu put in /tmp, as always, and one that
 * does not come up is not tried again. 4 to 6 s on an R1; nothing plays.
 * 0: made; otherwise why not, and the start is from /tmp as before. */
int flash_run_prepare(const char *prog, const char *dir)
{
    unsigned long size = 0;
    uint32_t sum = 0;
    if (!fr_sum(prog, &size, &sum) || !size) return 2;
    if (fr_note_is(dir, "bad", size, sum)) return 7;     /* this build did not come up from the flash before */
    if (fr_note_is(dir, "sum", size, sum)) return 0;     /* its copy is there already */
    return fr_make(prog, dir, false);
}
