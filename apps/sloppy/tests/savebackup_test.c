/* The copy of the saves at a new build's first start (sloppy_savebackup.h), run in a folder: made once a
 * build, with every save and none of the caches, the newest three kept, a half-made one cleared, and
 * nothing outside backups/ ever touched. Built by run-savebackup-test.sh. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../sloppy_savebackup.h"

static char root[256];
static const char *at(const char *rel) { static char p[2][600]; static int k; k ^= 1; snprintf(p[k], sizeof p[k], "%s/%s%s", root, rel[0] == '.' && !strncmp(rel, ".gabagool-backups", 17) ? "../" : "", rel); return p[k]; }
static void put(const char *rel, const char *text)
{
    char cmd[800];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\"", at(rel));
    assert(!system(cmd));
    FILE *f = fopen(at(rel), "w"); assert(f); fputs(text, f); fclose(f);
}
static bool all(const char *rel, const char *text)
{
    char b[256] = "";
    FILE *f = fopen(at(rel), "r");
    if (!f) return false;
    size_t n = fread(b, 1, sizeof b - 1, f); b[n] = '\0'; fclose(f);
    return !strcmp(b, text);
}
static bool there(const char *rel) { struct stat st; return !lstat(at(rel), &st); }
static int backups(void)
{
    DIR *d = opendir(at(".gabagool-backups")); int n = 0; struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] >= '0' && e->d_name[0] <= '9') n++;
    if (d) closedir(d);
    return n;
}

int main(void)
{
    snprintf(root, sizeof root, "%s/savebackup-test-%d/.rockbox", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    { char cmd[600]; snprintf(cmd, sizeof cmd, "mkdir -p '%s'", root); assert(!system(cmd)); }
    struct sl_savebackup r;
    (void)sl_cardmove;                   /* the header it borrows the cache list from */
    /* nothing saved yet: nothing to do */
    sl_savebackup(root, "1.6.4", &r);
    assert(r.why == 2 && !there("gabagool"));

    put("gabagool/plays.dat", "history");
    put("gabagool/ratings.txt", "4\t/Music/a.flac\n");
    put("gabagool/podcasts/shows.tsv", "PODS1\nshow\n");
    put("gabagool/thumbs/a.bin", "cover cache");
    put("gabagool/library.bin", "library cache");
    put("gabagool/sloppy.log", "log");
    put("gabagool/podcasts/art/x.bin", "art cache");
    put("gabagool/addons/some.theme/wall.jpg", "an add-on");
    put("gabagool/addon-data/some.app/score", "an app's");
    put("gabagool/addon-preview.rgb565", "a preview");
    put("outside.txt", "not ours");
    sl_savebackup(root, "1.6.4", &r);
    assert(r.why == 0 && r.files == 3 && !strcmp(r.name, "0001-1.6.4"));
    assert(all(".gabagool-backups/0001-1.6.4/gabagool/plays.dat", "history") && all(".gabagool-backups/0001-1.6.4/gabagool/ratings.txt", "4\t/Music/a.flac\n"));
    assert(all(".gabagool-backups/0001-1.6.4/gabagool/podcasts/shows.tsv", "PODS1\nshow\n"));
    assert(!there(".gabagool-backups/0001-1.6.4/gabagool/thumbs") && !there(".gabagool-backups/0001-1.6.4/gabagool/library.bin") &&
           !there(".gabagool-backups/0001-1.6.4/gabagool/sloppy.log") && !there(".gabagool-backups/0001-1.6.4/gabagool/podcasts/art") &&
           !there(".gabagool-backups/0001-1.6.4/gabagool/addons") && !there(".gabagool-backups/0001-1.6.4/gabagool/addon-data"));
    assert(all(".gabagool-backups/last-build", "1.6.4\n") && all("gabagool/plays.dat", "history") && all("outside.txt", "not ours"));
    /* the same build again: nothing made */
    sl_savebackup(root, "1.6.4", &r);
    assert(r.why == 1 && backups() == 1);
    /* "Restart to dual boot" left the old folder, empty or with its note: no save in it, no copy made */
    { char cmd[600]; snprintf(cmd, sizeof cmd, "mkdir -p '%s'", at("sloppy")); assert(!system(cmd)); }
    sl_savebackup(root, "1.6.4", &r);
    assert(r.why == 1 && backups() == 1);
    put("sloppy/boot-menu.once", "1");
    sl_savebackup(root, "1.6.4", &r);
    assert(r.why == 1 && backups() == 1);
    unlink(at("sloppy/boot-menu.once")); rmdir(at("sloppy"));
    /* new builds: one each, the backups themselves never copied, the newest three kept */
    put("gabagool/plays.dat", "history 2");
    sl_savebackup(root, "1.6.5", &r);
    assert(r.why == 0 && !strcmp(r.name, "0002-1.6.5") && all(".gabagool-backups/0002-1.6.5/gabagool/plays.dat", "history 2"));
    assert(!there(".gabagool-backups/0002-1.6.5/gabagool/backups"));
    sl_savebackup(root, "1.6.6", &r);
    sl_savebackup(root, "1.6.7", &r);
    assert(backups() == 3 && !there(".gabagool-backups/0001-1.6.4") && there(".gabagool-backups/0004-1.6.7"));
    /* going back to an older build is a new build too: its copy is made */
    sl_savebackup(root, "1.6.5", &r);
    assert(r.why == 0 && !strcmp(r.name, "0005-1.6.5") && backups() == 3);
    /* a copy a power cut stopped half way is cleared, and the next made whole */
    put(".gabagool-backups/0006-x.part/gabagool/plays.dat", "half");
    sl_savebackup(root, "1.6.8", &r);
    assert(r.why == 0 && !there(".gabagool-backups/0006-x.part") && there(".gabagool-backups/0006-1.6.8"));
    /* the remover never goes outside backups/ */
    assert(!sl_savebackup_rmtree(at("gabagool/podcasts")) && there("gabagool/podcasts/shows.tsv"));
    /* a file over 4 MB is left out, the rest copied */
    FILE *f = fopen(at("gabagool/big.dat"), "w"); assert(f); for (long i = 0; i < SL_SAVEBACKUP_FILE_MAX + 10; i++) fputc('x', f); fclose(f);
    sl_savebackup(root, "1.6.9", &r);
    assert(r.why == 0 && r.skipped == 1 && !strcmp(r.first_skipped, "big.dat") &&
           !there(".gabagool-backups/0007-1.6.9/gabagool/big.dat") && there(".gabagool-backups/0007-1.6.9/gabagool/plays.dat"));
    unlink(at("gabagool/big.dat"));
    /* the history and the lists are copied whatever their size, before anything else */
    f = fopen(at("gabagool/ratings.txt"), "w"); assert(f); for (long i = 0; i < SL_SAVEBACKUP_FILE_MAX + 10; i++) fputc(i % 40 ? 'r' : '\n', f); fclose(f);
    sl_savebackup(root, "1.6.10", &r);
    assert(r.why == 0 && !r.skipped && there(".gabagool-backups/0008-1.6.10/gabagool/ratings.txt"));
    { struct stat st; assert(!stat(at(".gabagool-backups/0008-1.6.10/gabagool/ratings.txt"), &st) && st.st_size == SL_SAVEBACKUP_FILE_MAX + 10); }

    /* a save the card can't read is left out and named: the others still get their copy. One of zeros is copied as it is */
    if (geteuid())
    {
        put("gabagool/broken.dat", "x"); assert(!chmod(at("gabagool/broken.dat"), 0));
        f = fopen(at("gabagool/taste.txt"), "wb"); assert(f); for (int i = 0; i < 5000; i++) fputc(0, f); fclose(f);
        put(".gabagool-backups/last-build", "");
        struct stat st;
        sl_savebackup(root, "1.6.10", &r);
        assert(r.why == 0 && r.skipped == 1 && !strcmp(r.first_skipped, "broken.dat") && all(".gabagool-backups/0009-1.6.10/gabagool/plays.dat", "history 2"));
        assert(!there(".gabagool-backups/0009-1.6.10/gabagool/broken.dat") && !stat(at(".gabagool-backups/0009-1.6.10/gabagool/taste.txt"), &st) && st.st_size == 5000);
        char cmd[1024]; snprintf(cmd, sizeof cmd, "rm -rf '%s/gabagool/broken.dat' '%s/gabagool/taste.txt' '%s/../.gabagool-backups/0009-1.6.10'", root, root, root); assert(!system(cmd));
    }

    /* an old build left saves in .rockbox/sloppy: copied too, even for a build that has its copy, before the move joins them */
    put("sloppy/plays.dat", "1.6.1's history");
    sl_savebackup(root, "1.6.9", &r);
    assert(r.why == 0 && all(".gabagool-backups/0009-1.6.9/sloppy/plays.dat", "1.6.1's history") &&
           there(".gabagool-backups/0009-1.6.9/gabagool/plays.dat") && all("sloppy/plays.dat", "1.6.1's history"));
    /* only .rockbox/sloppy (1.6.2 and older): the copy is made into a new .rockbox/gabagool */
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s/gabagool'", root); assert(!system(cmd));
    sl_savebackup(root, "1.6.4", &r);
    char got[120]; snprintf(got, sizeof got, ".gabagool-backups/%s/sloppy/plays.dat", r.name);
    assert(r.why == 0 && !strcmp(r.name, "0010-1.6.4") && all(got, "1.6.1's history") && backups() == 3);
    /* a .rockbox folder replaced on a computer: the copies beside it are still there */
    snprintf(cmd, sizeof cmd, "rm -rf '%s'/*", root); assert(!system(cmd));
    assert(all(got, "1.6.1's history"));

    /* a music server's covers, more than a copy may hold: none of them in it, and every save is */
    {
        static char big[52 * 1024];
        char n[96], c[160];
        memset(big, 'c', sizeof big - 1);
        for (int i = 0; i < 400; i++) { snprintf(n, sizeof n, "gabagool/subsonic/art/%08x-216.bin", i); put(n, big); }
        put("gabagool/abs/art/1-216.bin", "cover"); put("gabagool/books/art/1-216.bin", "cover");
        put("gabagool/cast-0.flac", "a sent song"); put("gabagool/cast-1", "another");
        put("gabagool/plays.dat", "history 3");
        put("gabagool/cast-731245.flac", "a third"); put("gabagool/cast-731245.part", "half of one");
        put("gabagool/cast-list.txt", "not one"); put("gabagool/cast-7x.txt", "not one"); put("gabagool/notes/cast-1.txt", "not one"); put("gabagool/abs/zz.tsv", "ABS\n"); put("gabagool/zz-last.tsv", "read last");
        sl_savebackup(root, "9.9.1", &r);
        assert(r.why == 0 && !r.skipped && r.bytes < 100000);
        #define C(f) (snprintf(c, sizeof c, ".gabagool-backups/%s/gabagool/" f, r.name), c)
        assert(!there(C("subsonic/art")) && !there(C("abs/art")) && !there(C("books/art")) && !there(C("cast-0.flac")) && !there(C("cast-1")) &&
               !there(C("cast-731245.flac")) && !there(C("cast-731245.part")));
        assert(there(C("cast-list.txt")) && there(C("cast-7x.txt")) && there(C("notes/cast-1.txt")) && there(C("abs/zz.tsv")) && there(C("zz-last.tsv")) && there(C("plays.dat")));
        #undef C
    }

    *strrchr(root, '/') = '\0';         /* the test's card, not just its .rockbox */
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root); if (system(cmd)) {}
    /* the themes' wallpaper pictures go in last: they can't push out a save; the small ones are made again */
    put("gabagool/themes/0000abcd.small", "small");
    for (int i = 0; i < 6; i++)
    {
        char name[60];
        snprintf(name, sizeof name, "gabagool/themes/0000000%d.rgb565", i); put(name, "");
        f = fopen(at(name), "w"); assert(f); for (long k = 0; k < 3L * 1024 * 1024; k++) fputc('p', f); fclose(f);
    }
    put("gabagool/zz-last.txt", "a save"); put("gabagool/plays.dat", "history 4");
    sl_savebackup(root, "1.7.0", &r);
    {
        char in[3][160];
        const char *const want[] = { "zz-last.txt", "plays.dat", "themes/0000abcd.small" };
        for (int i = 0; i < 3; i++) snprintf(in[i], sizeof in[i], ".gabagool-backups/%s/gabagool/%s", r.name, want[i]);
        assert(r.why == 0 && r.skipped >= 1 && !strncmp(r.first_skipped, "themes/", 7) && there(in[0]) && there(in[1]) && !there(in[2]));
    }
    puts("PASS: save backup: made once a build before anything opens the saves, every save and no cache, a build gone back to gets its own, the newest three kept, a half-made one cleared, a big file left out and named, but never the history or a list, nothing outside backups/ touched; saves an old build left in .rockbox/sloppy copied too; the copies sit beside .rockbox, so a .rockbox replaced on a computer leaves them");
    return 0;
}
