/* The move of the card's folder from .rockbox/sloppy to .rockbox/gabagool (sloppy_cardmove.h), on a
 * made-up card in a temporary folder. Run: apps/sloppy/tests/run-cardmove-test.sh */
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/time.h>
#include "../sloppy_cardmove.h"

static char root[256];

static const char *at(const char *rel)
{
    static char b[4][512];
    static int k;
    k = (k + 1) % 4;
    snprintf(b[k], sizeof b[k], "%s/%s", root, rel);
    return b[k];
}
static void put(const char *rel, const char *text, long age_s)
{
    char cmd[700];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\"", at(rel));
    assert(!system(cmd));
    FILE *f = fopen(at(rel), "w");
    assert(f);
    fputs(text, f);
    fclose(f);
    struct timeval tv[2];
    gettimeofday(&tv[0], NULL);
    tv[0].tv_sec -= age_s;
    tv[1] = tv[0];
    assert(!utimes(at(rel), tv));
}
static bool has(const char *rel, const char *text)
{
    char b[64] = "";
    FILE *f = fopen(at(rel), "r");
    if (!f) return false;
    if (!fgets(b, sizeof b, f)) b[0] = '\0';
    fclose(f);
    return !strcmp(b, text);
}
static bool there(const char *rel) { struct stat st; return !lstat(at(rel), &st); }
static void fresh(void)
{
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s/.rockbox'", root, root);
    assert(!system(cmd));
}

int main(void)
{
    snprintf(root, sizeof root, "%s/cardmove-test-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    struct sl_cardmove r;

    /* nothing old: nothing done */
    fresh();
    assert(!sl_cardmove(at(".rockbox"), &r));

    /* only the old folder (an update over the air, or a card that never had the new one): one rename */
    fresh();
    put(".rockbox/sloppy/themes.txt", "my themes", 100);
    put(".rockbox/sloppy/thumbs/g0001/1.bin", "px", 100);
    put(".rockbox/sloppy/gabagool.wav", "ova", 100);
    assert(sl_cardmove(at(".rockbox"), &r) && r.moved == 1 && !r.left);
    assert(!there(".rockbox/sloppy"));
    assert(has(".rockbox/gabagool/themes.txt", "my themes") && has(".rockbox/gabagool/thumbs/g0001/1.bin", "px"));
    assert(has(".rockbox/gabagool/gabagool.wav", "ova"));
    assert(!sl_cardmove(at(".rockbox"), &r));         /* a second start: nothing to do */

    /* both: the release zip copied over a card with the old folder */
    fresh();
    put(".rockbox/sloppy/config-like.txt", "saved", 3000);       /* only old: moves */
    put(".rockbox/sloppy/thumbs/g0001/1.bin", "px", 3000);       /* a folder only old: moves whole */
    put(".rockbox/sloppy/fonts/cjk16.slf", "old font", 5000);    /* both, the release's newer: old dropped */
    put(".rockbox/gabagool/fonts/cjk16.slf", "new font", 10);
    put(".rockbox/sloppy/fonts/mine.slf", "extra font", 5000);   /* inside a folder in both, only old: moves */
    put(".rockbox/sloppy/tape/shell.raw", "old shell", 5000);
    put(".rockbox/gabagool/tape/shell.raw", "new shell", 10);
    put(".rockbox/sloppy/coin.txt", "newer save", 10);           /* both, the old one newer: it wins */
    put(".rockbox/gabagool/coin.txt", "older save", 4000);
    put(".rockbox/sloppy-erased0/taste.txt", "erased", 100);     /* set aside by Erase: still cleared */
    put(".rockbox/gabagool-erased0/x", "taken", 100);
    put(".rockbox/sloppy-erase", "1", 100);
    assert(sl_cardmove(at(".rockbox"), &r));
    assert(!there(".rockbox/sloppy") && !r.left);
    assert(has(".rockbox/gabagool/config-like.txt", "saved") && has(".rockbox/gabagool/thumbs/g0001/1.bin", "px"));
    assert(has(".rockbox/gabagool/fonts/cjk16.slf", "new font") && has(".rockbox/gabagool/fonts/mine.slf", "extra font"));
    assert(has(".rockbox/gabagool/tape/shell.raw", "new shell"));
    assert(has(".rockbox/gabagool/coin.txt", "newer save"));
    assert(r.replaced == 1 && r.dropped == 2);
    assert(!there(".rockbox/sloppy-erased0") && has(".rockbox/gabagool-erased1/taste.txt", "erased"));
    assert(!there(".rockbox/sloppy-erase") && has(".rockbox/gabagool-erase", "1"));

    /* many files in one folder in both (renames while it is read) */
    fresh();
    char rel[64];
    for (int i = 0; i < 300; i++)
    {
        snprintf(rel, sizeof rel, ".rockbox/sloppy/podcasts/e%03d.mp3", i);
        put(rel, "ep", 100);
    }
    put(".rockbox/gabagool/podcasts/keep", "k", 10);
    assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy") && r.moved == 300);
    for (int i = 0; i < 300; i++)
    {
        snprintf(rel, sizeof rel, ".rockbox/gabagool/podcasts/e%03d.mp3", i);
        assert(has(rel, "ep"));
    }

    /* what can't move stays in the old folder, nothing is lost */
    fresh();
    put(".rockbox/sloppy/a.txt", "a", 100);
    put(".rockbox/gabagool/a.txt/inside", "x", 10);              /* a folder where the old has a file */
    assert(sl_cardmove(at(".rockbox"), &r) && r.left == 1 && has(".rockbox/sloppy/a.txt", "a"));

    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    system(cmd);
    puts("PASS: card folder move: old only renamed whole; both merged, newer copy kept, saves never lost; Erase's set-aside folders follow; 300 files in one pass; a clash stays put");
    return 0;
}
