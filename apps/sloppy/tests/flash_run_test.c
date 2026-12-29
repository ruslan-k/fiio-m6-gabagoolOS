/* cc -I firmware/target/hosted/hiby apps/sloppy/tests/flash_run_test.c -o /tmp/flash_run_test. The
 * player started from flash (flash-run.c), run in a folder: a start is never held up or lost, only
 * a whole and true copy runs, and a build whose flash starts fail twice isn't tried again. */
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

static jmp_buf ran;
static char ran_path[256];
static int exec_fails;
static int fake_execv(const char *path, char *const argv[])
{
    (void)argv;
    if (exec_fails) return -1;
    snprintf(ran_path, sizeof ran_path, "%s", path);
    longjmp(ran, 1);                     /* the real one does not come back */
}
static unsigned long long fake_free = ~0ull;
static bool fake_packs;                  /* the flash compresses: what is on it costs half its size */
static char fake_dir[256];
static long fake_on_flash(const char *name)
{
    char p[300]; struct stat st;
    snprintf(p, sizeof p, "%s/%s", fake_dir, name);
    return stat(p, &st) ? 0 : (long)st.st_size;
}
static int fake_statvfs(const char *path, struct statvfs *v)
{
    int r = statvfs(path, v);
    if (!r && fake_free != ~0ull)
    {
        unsigned long long f = fake_free;
        if (fake_packs)
        {
            unsigned long long used = (unsigned long long)(fake_on_flash("rockbox.r1") + fake_on_flash("rockbox.r1.new")) / 2;
            used += (unsigned long long)(fake_on_flash("start.gif") + fake_on_flash("start.pic") + fake_on_flash("start.gif.new") + fake_on_flash("start.pic.new"));   /* these don't pack */
            f = f > used ? f - used : 0;
        }
        v->f_frsize = 1024; v->f_bavail = (fsblkcnt_t)(f / 1024);
    }
    return r;
}
static long full_at = -1;                /* the flash runs out while it is written: after this many bytes more */
static ssize_t fake_write(int fd, const void *b, size_t n)
{
    if (full_at < 0 || n < 1000) return write(fd, b, n);
    if (!full_at) { errno = ENOSPC; return -1; }
    if ((long)n > full_at) n = (size_t)full_at;
    full_at -= (long)n;
    return write(fd, b, n);
}
#define FR_KEEP_KB 256                   /* a test-sized room for the stock player */
#define execv fake_execv
#define statvfs(p, v) fake_statvfs(p, v)
#define SP_KEEP_KB FR_KEEP_KB
#define SP_GIF_KEEP_KB (FR_KEEP_KB * 4 / 3)      /* 8 MB to its 6 */
#include "start-picture.c"
#define write(fd, b, n) fake_write(fd, b, n)
#include "flash-run.c"
#undef write
#undef statvfs
#undef execv

static char root[200], src[256], dir[256], dst[300], mark[300];
static void put(const char *path, const char *fill, size_t n)
{
    FILE *f = fopen(path, "wb"); assert(f);
    for (size_t i = 0; i < n; i++) fputc(fill[i % strlen(fill)] + (int)(i / 4096 % 7), f);
    fclose(f);
}
static long size_of(const char *path) { struct stat st; return stat(path, &st) ? -1 : (long)st.st_size; }
static bool same(const char *a, const char *b)
{
    FILE *x = fopen(a, "rb"), *y = fopen(b, "rb"); if (!x || !y) { if (x) fclose(x); if (y) fclose(y); return false; }
    int c, d; do { c = fgetc(x); d = fgetc(y); } while (c == d && c != EOF);
    fclose(x); fclose(y); return c == d;
}
/* one start of the player from /tmp: true when it went on to run the flash copy */
static bool start(void)
{
    unsetenv(FR_ENV);
    ran_path[0] = 0;
    if (setjmp(ran)) return true;
    flash_run_boot(src, dir);
    return false;
}
/* the flash copy's own start, and its screen coming up or not */
static void flash_start(bool screen_up)
{
    setenv(FR_ENV, "1", 1);
    flash_run_boot(src, dir);
    assert(flash_run_state() == FLASH_RUN_FLASH);
    if (screen_up) flash_run_ok(src, dir);
}

int main(void)
{
    snprintf(root, sizeof root, "%s/flash-run-test-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    mkdir(root, 0755);
    snprintf(src, sizeof src, "%s/rockbox.r1", root);
    snprintf(dir, sizeof dir, "%s/flash", root);
    snprintf(dst, sizeof dst, "%s/" FLASH_RUN_FILE, dir);
    snprintf(mark, sizeof mark, "%s/trying", dir);
    const size_t big = 300000;

    /* no player in /tmp at all: nothing happens */
    assert(!start() && flash_run_state() == FLASH_RUN_OFF && flash_run_copy(src, dir) == 1);

    /* a new build's first start makes the copy at once and runs it, marked as being tried */
    put(src, "build-one", big);
    assert(start() && !strcmp(ran_path, dst) && same(src, dst) && !access(mark, F_OK) && !access(src, F_OK));
    /* the copy comes up: the mark goes, and so does the one in RAM */
    flash_start(true);
    assert(access(mark, F_OK) && access(src, F_OK) && flash_run_copy(src, dir) == 1);
    /* the next start (the boot menu has copied it to /tmp again) runs it again */
    put(src, "build-one", big);
    assert(start() && !access(mark, F_OK));
    /* this time its screen never comes up: the battery, or Power held. The start after that stays in
     * /tmp, with nothing copied anew; the copy is kept, and the one after runs it again */
    flash_start(false);
    assert(!start() && flash_run_state() == FLASH_RUN_CUT && same(src, dst) && access(mark, F_OK) && !access(src, F_OK));
    assert(flash_run_copy(src, dir) == 1);
    assert(start() && !access(mark, F_OK));
    /* that one comes up, so the cut start is forgotten: the next one is a first again */
    flash_start(true);
    put(src, "build-one", big);
    assert(start()); flash_start(false);
    assert(!start() && flash_run_state() == FLASH_RUN_CUT);
    /* a start cut short, and then another build on the card: neither is blamed */
    assert(start()); flash_start(true); put(src, "build-one", big);
    assert(start()); flash_start(false);
    put(src, "build-other", big + 55);
    assert(start() && same(src, dst)); flash_start(true);
    put(src, "build-one", big);
    assert(start() && same(src, dst)); flash_start(true);
    put(src, "build-one", big);
    /* two in a row that never come up (a crash, a bad page), one start from /tmp between them: the
     * copy is gone and that build is not tried from the flash again */
    assert(start()); flash_start(false);
    assert(!start() && flash_run_state() == FLASH_RUN_CUT);
    assert(start()); flash_start(false);
    assert(!start() && flash_run_state() == FLASH_RUN_GAVE_UP && access(dst, F_OK) && access(mark, F_OK) && !access(src, F_OK));
    assert(flash_run_copy(src, dir) == 1);
    assert(!start() && flash_run_state() == FLASH_RUN_BAD && flash_run_copy(src, dir) == 1 && access(dst, F_OK));

    /* another build is a fresh try */
    put(src, "build-two", big + 777);
    assert(start() && same(src, dst));
    flash_start(true);
    /* a copy that is not this build's (an update put a new player in /tmp) is not run: it is replaced */
    put(src, "build-three", big);
    assert(!same(src, dst) && start() && same(src, dst));
    flash_start(true);
    /* a copy cut short on the flash (its size is wrong) is not run either: it is made again */
    put(src, "build-three", big);
    assert(truncate(dst, 1000) == 0);
    assert(start() && same(src, dst));
    flash_start(true);
    put(src, "build-three", big);

    /* the flash copy will not run at all: carry on in /tmp, and never again for this build */
    exec_fails = 1;
    assert(!start() && flash_run_state() == FLASH_RUN_EXEC && access(mark, F_OK) && access(dst, F_OK) && !access(src, F_OK) && !getenv(FR_ENV));
    exec_fails = 0;
    assert(!start() && flash_run_state() == FLASH_RUN_BAD);

    /* too little room on the flash: nothing is written, the stock player's space is left alone,
     * and the start carries on from /tmp */
    put(src, "build-four", big);
    fake_free = FR_KEEP_KB * 1024ull - 4096;   /* less than the stock player's room */
    assert(!start() && flash_run_state() == FLASH_RUN_NO_COPY && access(dst, F_OK));
    assert(flash_run_copy(src, dir) == 4 && access(dst, F_OK) && size_of(dst) < 0);
    fake_free = ~0ull;
    assert(flash_run_copy(src, dir) == 0 && same(src, dst));

    /* An update puts a new player on the card and restarts on it: its flash copy is made before
     * the restart (flash_run_prepare), so its very first start runs from the flash. Here the
     * player running is build four, from the flash; the card's new one is build five. */
    char prog[300]; snprintf(prog, sizeof prog, "%s/card-rockbox.r1", root);
    assert(start()); flash_start(true);
    put(prog, "build-five", big + 123);
    assert(flash_run_prepare(prog, dir) == 0 && same(prog, dst));
    /* the boot menu copies the card's player to /tmp: the first start of build five is the copy */
    put(src, "build-five", big + 123);
    assert(start() && !strcmp(ran_path, dst) && !access(mark, F_OK));
    flash_start(true);
    assert(access(mark, F_OK));
    /* asked again for the same build: there already, nothing written */
    struct stat a, b; assert(!stat(dst, &a));
    assert(flash_run_prepare(prog, dir) == 0 && !stat(dst, &b) && a.st_mtime == b.st_mtime && a.st_ino == b.st_ino);
    /* a build whose flash start failed before is not copied again */
    put(prog, "build-six", big);
    put(src, "build-six", big);
    assert(flash_run_prepare(prog, dir) == 0);
    assert(start()); flash_start(false);
    assert(!start() && flash_run_state() == FLASH_RUN_CUT && flash_run_prepare(prog, dir) == 0);
    assert(start()); flash_start(false);
    assert(!start() && flash_run_state() == FLASH_RUN_GAVE_UP);
    assert(flash_run_prepare(prog, dir) == 7 && access(dst, F_OK));
    /* no room: nothing is written, and the new build starts from /tmp as before */
    put(prog, "build-seven", big);
    fake_free = FR_KEEP_KB * 1024ull - 4096;   /* less than the stock player's room */
    assert(flash_run_prepare(prog, dir) == 4 && access(dst, F_OK));
    put(src, "build-seven", big);
    assert(!start() && flash_run_state() == FLASH_RUN_NO_COPY);
    fake_free = ~0ull;
    /* GB-37G5X: the flash compresses, so a player needing more than the room left before (its size
     * plus the stock player's room) still fits: made, and the room left after is checked */
    fake_packs = true; snprintf(fake_dir, sizeof fake_dir, "%s", dir);
    put(src, "build-eight", big);
    fake_free = big / 2 + FR_KEEP_KB * 1024ull + 64 * 1024;   /* less than big + the room: refused before */
    assert(start() && same(src, dst));
    flash_start(true);
    /* a copy that would leave the stock player too little: written, measured, taken away, and noted
     * so the next start doesn't write it again; the start carries on from /tmp */
    put(src, "build-nine", big + 999);
    fake_free = FR_KEEP_KB * 1024ull + 64 * 1024;   /* without our copies; build eight's goes first */
    assert(!start() && flash_run_state() == FLASH_RUN_NO_COPY && access(dst, F_OK));
    char room[300]; snprintf(room, sizeof room, "%s/room", dir);
    assert(!access(room, F_OK));
    struct stat r1; assert(!stat(room, &r1));
    sleep(1);
    assert(flash_run_copy(src, dir) == 4 && access(dst, F_OK));
    struct stat r2; assert(!stat(room, &r2) && r1.st_mtime == r2.st_mtime);   /* not tried again: the note stands */
    /* the owner makes room: tried again, and made */
    fake_free += big + 2048 * 1024ull;
    assert(flash_run_copy(src, dir) == 0 && same(src, dst) && access(room, F_OK));
    /* The start picture's copies in the same folder (a 24th of the real sizes: 15 and 20 MB free, a player of 14 that
     * packs to 7): the next build is larger and must still get its place, whatever they took; nothing else goes. */
    char gif[300], pic[300], own[300], card[300]; static uint16_t px[480 * 100];
    snprintf(gif, sizeof gif, "%s/start.gif", dir); snprintf(pic, sizeof pic, "%s/start.pic", dir); snprintf(own, sizeof own, "%s/settings.xml", dir); snprintf(card, sizeof card, "%s/card.gif", root);
    put(own, "the stock player's", 5000);
    for (int mb = 14; mb <= 24; mb++)
    {
        int given = 0;
        fake_free = mb * 1024ull * 1024 / 24;
        put(prog, "build-now", 14 * 1024 * 1024 / 24); sp_copy_remove(dir);
        if (flash_run_prepare(prog, dir)) { assert(mb == 14 - 1); continue; }
        assert(sp_copy_put(dir, px, 480, 34, 9) != SP_FAILED);
        size_t n = 6 * 1024 * 1024 / 24; int g = SP_NO_ROOM;
        for (; n > 1024 && g != SP_OK; n -= 1024) { put(card, "GIF89a", n); g = sp_gif_put(dir, card, 480, 34, 9); }   /* the largest that fits */
        put(prog, "build-next", 16 * 1024 * 1024 / 24);
        bool had = !access(gif, F_OK) || !access(pic, F_OK);
        int r = flash_run_prepare(prog, dir);
        given = had && access(gif, F_OK) && access(pic, F_OK);
        bool fits = mb * 1024 >= 8 * 1024 + 6 * 1024;       /* without any picture */
        if ((r == 0) != fits) { printf("%d MB free: %d\n", mb, r); assert(0); }
        assert(size_of(own) == 5000);
        if (!r) assert(same(prog, dst));
        if (mb == 20) assert(g == SP_OK);
        if (mb == 24) assert(!given);
    }
    /* a player that would not fit without them either: they go once, are made again, and are left alone from then on */
    sp_copy_remove(dir); fake_free = 20 * 1024ull * 1024 / 24; put(prog, "build-huge", 40 * 1024 * 1024 / 24);
    assert(sp_copy_put(dir, px, 480, 34, 9) == SP_OK && flash_run_prepare(prog, dir) == 4 && access(pic, F_OK));
    assert(sp_copy_put(dir, px, 480, 34, 9) == SP_OK);
    for (int k = 0; k < 3; k++) assert(flash_run_prepare(prog, dir) == 4 && !access(pic, F_OK) && size_of(own) == 5000);
    sp_copy_remove(dir); unlink(room);
    fake_packs = false; fake_free = ~0ull;

    /* it runs out in the middle of writing (statvfs said there was room): the pictures go and it is tried again; and
     * when it doesn't fit without them either, that is noted, and not written again at every start */
    unlink(room); put(prog, "build-full", big);
    assert(sp_copy_put(dir, px, 480, 34, 9) == SP_OK); full_at = 100000;
    assert(flash_run_prepare(prog, dir) == 4 && access(pic, F_OK) && access(dst, F_OK) && !access(room, F_OK));
    char half[310]; snprintf(half, sizeof half, "%s.new", dst); assert(access(half, F_OK));
    unlink(room); full_at = -1; assert(sp_copy_put(dir, px, 480, 34, 9) == SP_OK);
    assert(flash_run_prepare(prog, dir) == 0 && same(prog, dst) && !access(pic, F_OK));      /* with room: they stay */
    put(prog, "build-full-2", big); full_at = 100000;
    fake_free = 20 * 1024ull * 1024; assert(flash_run_prepare(prog, dir) == 4); full_at = 50000;
    assert(flash_run_prepare(prog, dir) == 4 && full_at == 50000);                            /* the note alone: nothing written */
    full_at = -1; fake_free = ~0ull; unlink(room); sp_copy_remove(dir);

    /* no player on the card at all: nothing happens */
    unlink(prog);
    assert(flash_run_prepare(prog, dir) == 2);

    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", root); if (system(cmd)) {}
    printf("PASS: the player runs from the flash only as a whole, true copy of the build in /tmp; one start cut short is forgiven, two in a row are not; a new build's first start makes the copy and runs it; an update's new player is copied before its restart.\n");
    return 0;
}
