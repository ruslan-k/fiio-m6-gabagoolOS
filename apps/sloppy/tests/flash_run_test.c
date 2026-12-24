/* cc -I firmware/target/hosted/hiby apps/sloppy/tests/flash_run_test.c -o /tmp/flash_run_test. The
 * player started from flash (flash-run.c), run in a folder: a start is never held up or lost, only
 * a whole and true copy runs, and a flash start that fails isn't tried again for that build. */
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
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
            f = f > used ? f - used : 0;
        }
        v->f_frsize = 1024; v->f_bavail = (fsblkcnt_t)(f / 1024);
    }
    return r;
}
#define FR_KEEP_KB 256                   /* a test-sized room for the stock player */
#define execv fake_execv
#define statvfs(p, v) fake_statvfs(p, v)
#include "flash-run.c"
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
    /* this time its screen never comes up (a crash, a bad page): the start after that stays in
     * /tmp, the copy is gone and that build is not tried from the flash again */
    flash_start(false);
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
    fake_packs = false; fake_free = ~0ull;

    /* no player on the card at all: nothing happens */
    unlink(prog);
    assert(flash_run_prepare(prog, dir) == 2);

    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", root); if (system(cmd)) {}
    printf("PASS: the player runs from the flash only as a whole, true copy of the build in /tmp; a start that fails is not tried again; a new build's first start makes the copy and runs it; an update's new player is copied before its restart.\n");
    return 0;
}
