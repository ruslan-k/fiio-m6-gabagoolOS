/* The move of the card's folder from .rockbox/sloppy to .rockbox/gabagool (sloppy_cardmove.h), on a
 * made-up card in a temporary folder. Run: apps/sloppy/tests/run-cardmove-test.sh */
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/time.h>
#include "../sloppy_cardmove.h"
#include "../sloppy_history_state.h"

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
    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s/.rockbox'", root, root);
    assert(!system(cmd));
}

/* n plays from song number `song` on, one every 200 s from t0; `half`: a power cut mid-record */
static void put_plays(const char *rel, int n, uint32_t t0, uint32_t song, long age_s, bool half)
{
    put(rel, "", 0);
    FILE *f = fopen(at(rel), "wb");
    uint32_t magic = SL_HIST_MAGIC;
    assert(f && fwrite(&magic, sizeof magic, 1, f) == 1);
    for (int i = 0; i < n; i++)
    {
        struct sl_play p = { t0 + 200u * (uint32_t)i, song + (uint32_t)i, 180000 };
        assert(fwrite(&p, sizeof p, 1, f) == 1);
    }
    if (half) fputs("half", f);
    fclose(f);
    struct timeval tv[2];
    gettimeofday(&tv[0], NULL);
    tv[0].tv_sec -= age_s;
    tv[1] = tv[0];
    assert(!utimes(at(rel), tv));
}
static int plays(const char *rel, struct sl_play *p, int max)
{
    uint32_t magic = 0;
    FILE *f = fopen(at(rel), "rb");
    if (!f) return -1;
    assert(fread(&magic, sizeof magic, 1, f) == 1 && magic == SL_HIST_MAGIC);
    int n = (int)fread(p, sizeof *p, (size_t)max, f);
    assert(fgetc(f) == EOF);
    fclose(f);
    return n;
}
static bool all(const char *rel, const char *text)
{
    char b[512];
    FILE *f = fopen(at(rel), "r");
    if (!f) return false;
    b[fread(b, 1, sizeof b - 1, f)] = '\0';
    fclose(f);
    return !strcmp(b, text);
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

    /* back to 1.6.1 and updated again: the old build began new saves in the old folder. Whichever is
     * newer, the history has every play, by time, and the lists every line */
    static struct sl_play p[6000];
    assert(sizeof(struct sl_cardmove_play) == sizeof(struct sl_play) && SL_CARDMOVE_PLAYS == SL_HIST_MAGIC);
    for (int newer = 0; newer < 2; newer++)
    {
        fresh();
        put_plays(".rockbox/gabagool/plays.dat", 5000, 1760000000, 1, newer ? 9000 : 10, true);
        put_plays(".rockbox/sloppy/plays.dat", 12, 1766000000, 9001, newer ? 10 : 9000, false);
        assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy") && !r.left);
        assert(plays(".rockbox/gabagool/plays.dat", p, 6000) == 5012);
        for (int i = 1; i < 5012; i++) assert(p[i].when >= p[i - 1].when);
        assert(p[0].path_hash == 1 && p[4999].path_hash == 5000 && p[5011].path_hash == 9012);
        assert(plays(".rockbox/gabagool/plays.dat.older1", p, 6000) == 12);   /* the old copy, kept */
        /* stopped after the joined file was in place, the old one still there: nothing twice */
        put_plays(".rockbox/sloppy/plays.dat", 12, 1766000000, 9001, 10, false);
        assert(sl_cardmove(at(".rockbox"), &r) && plays(".rockbox/gabagool/plays.dat", p, 6000) == 5012);
    }
    /* times that overlap, and a clock that was unset (when goes back) */
    fresh();
    put_plays(".rockbox/gabagool/plays.dat", 50, 1760000000, 1, 100, false);
    put_plays(".rockbox/sloppy/plays.dat", 50, 1760000100, 101, 10, false);
    assert(sl_cardmove(at(".rockbox"), &r) && plays(".rockbox/gabagool/plays.dat", p, 6000) == 100);
    assert(p[0].path_hash == 1 && p[1].path_hash == 101 && p[2].path_hash == 2);
    put_plays(".rockbox/sloppy/plays.dat", 5, 1000, 201, 10, false);
    assert(sl_cardmove(at(".rockbox"), &r) && plays(".rockbox/gabagool/plays.dat", p, 6000) == 105);
    put_plays(".rockbox/sloppy/plays.dat", 5, 1000, 201, 10, false);
    assert(sl_cardmove(at(".rockbox"), &r) && plays(".rockbox/gabagool/plays.dat", p, 6000) == 105);
    /* a history that isn't one gives way, but is kept */
    fresh();
    put_plays(".rockbox/gabagool/plays.dat", 50, 1760000000, 1, 100, false);
    put(".rockbox/sloppy/plays.dat", "junk", 1000);
    assert(sl_cardmove(at(".rockbox"), &r) && plays(".rockbox/gabagool/plays.dat", p, 6000) == 50);
    assert(has(".rockbox/gabagool/plays.dat.older1", "junk"));

    fresh();
    put(".rockbox/gabagool/ratings.txt", "4\t/Music/a.flac\n5\t/Music/b.flac\n", 9000);
    put(".rockbox/sloppy/ratings.txt", "2\t/Music/b.flac\n3\t/Music/c.flac\n", 10);
    put(".rockbox/gabagool/taste.txt", "+/Music/a.flac\n*/Music/b.flac", 10);
    put(".rockbox/sloppy/taste.txt", "-/Music/a.flac\n+/Music/c.flac\n", 9000);
    put(".rockbox/gabagool/favourite_albums.txt", "A\tOne\nB\tTwo\n", 9000);
    put(".rockbox/sloppy/favourite_albums.txt", "A\tOne\nC\tThree\n", 10);
    put(".rockbox/gabagool/2048.txt", "high score", 9000);
    put(".rockbox/sloppy/2048.txt", "low score", 10);
    put(".rockbox/gabagool/pet.dat", "pet", 10);
    put(".rockbox/sloppy/pet.dat", "egg", 9000);
    assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy") && !r.left);
    assert(all(".rockbox/gabagool/ratings.txt", "4\t/Music/a.flac\n2\t/Music/b.flac\n3\t/Music/c.flac\n"));
    assert(all(".rockbox/gabagool/taste.txt", "+/Music/c.flac\n+/Music/a.flac\n*/Music/b.flac"));
    assert(all(".rockbox/gabagool/favourite_albums.txt", "B\tTwo\nA\tOne\nC\tThree\n"));
    assert(has(".rockbox/gabagool/2048.txt", "low score") && has(".rockbox/gabagool/2048.txt.older1", "high score"));
    assert(has(".rockbox/gabagool/pet.dat", "pet") && has(".rockbox/gabagool/pet.dat.older1", "egg"));
    /* a joined save's old copy is kept beside it, never deleted: what a recovery may still want */
    assert(!there(".rockbox/gabagool/ratings.txt.join") && all(".rockbox/gabagool/ratings.txt.older1", "2\t/Music/b.flac\n3\t/Music/c.flac\n"));
    assert(all(".rockbox/gabagool/taste.txt.older1", "-/Music/a.flac\n+/Music/c.flac\n"));

    /* the release check's finds (23 Dec): followed shows, places in episodes and waiting scrobbles are
     * joined; a save in a folder, or of any kind, is never deleted; only what the player makes again
     * (covers, waves) or the same bytes twice may give way */
    fresh();
    put(".rockbox/gabagool/podcasts/shows.tsv", "PODS1\n000000a1\t1\t2\tA\n000000b2\t1\t2\tB\n", 9000);
    put(".rockbox/sloppy/podcasts/shows.tsv", "PODS1\n000000b2\t5\t6\tB new\n000000c3\t1\t2\tC\n", 10);
    put(".rockbox/gabagool/podcasts/progress.tsv", "PODP1\n000000a1\t00000001\t1200\n", 9000);
    put(".rockbox/sloppy/podcasts/progress.tsv", "PODP1\n000000a1\t00000001\t3000\n000000c3\t00000009\t10\n", 10);
    put(".rockbox/gabagool/lastfm.tsv", "scrobble one\n", 9000);
    put(".rockbox/sloppy/lastfm.tsv", "scrobble two\n", 10);
    put(".rockbox/gabagool/podcasts/a1.eps", "episodes then", 9000);
    put(".rockbox/sloppy/podcasts/a1.eps", "episodes now", 10);
    put(".rockbox/gabagool/podcasts/queue.tsv", "same", 9000);
    put(".rockbox/sloppy/podcasts/queue.tsv", "same", 10);
    put(".rockbox/gabagool/waves/x.wav", "new wave", 10);
    put(".rockbox/sloppy/waves/x.wav", "old wave", 9000);
    assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy") && !r.left);
    assert(all(".rockbox/gabagool/podcasts/shows.tsv", "PODS1\n000000b2\t5\t6\tB new\n000000c3\t1\t2\tC\n000000a1\t1\t2\tA\n"));
    assert(all(".rockbox/gabagool/podcasts/progress.tsv", "PODP1\n000000a1\t00000001\t3000\n000000c3\t00000009\t10\n"));
    assert(all(".rockbox/gabagool/lastfm.tsv", "scrobble one\nscrobble two\n"));
    assert(all(".rockbox/gabagool/podcasts/shows.tsv.older1", "PODS1\n000000b2\t5\t6\tB new\n000000c3\t1\t2\tC\n"));
    assert(all(".rockbox/gabagool/lastfm.tsv.older1", "scrobble two\n"));
    assert(all(".rockbox/gabagool/podcasts/a1.eps", "episodes now") && all(".rockbox/gabagool/podcasts/a1.eps.older1", "episodes then"));
    assert(all(".rockbox/gabagool/podcasts/queue.tsv", "same") && !there(".rockbox/gabagool/podcasts/queue.tsv.older1"));
    assert(all(".rockbox/gabagool/waves/x.wav", "new wave") && !there(".rockbox/gabagool/waves/x.wav.older1"));
    /* a second start: nothing changes, nothing twice */
    assert(!sl_cardmove(at(".rockbox"), &r));
    assert(all(".rockbox/gabagool/lastfm.tsv", "scrobble one\nscrobble two\n"));

    /* a card with no room for the joined copy (writes past a size fail): both stay as they are, and the
     * next start with room joins them */
    fresh();
    put_plays(".rockbox/gabagool/plays.dat", 5000, 1760000000, 1, 9000, false);
    put_plays(".rockbox/sloppy/plays.dat", 12, 1766000000, 9001, 10, false);
    put(".rockbox/gabagool/podcasts/shows.tsv", "PODS1\n000000a1\t1\t2\tA\n", 9000);
    put(".rockbox/sloppy/podcasts/shows.tsv", "PODS2\n000000b2\t1\t2\tB\n", 10);
    struct rlimit all_of_it, little;
    assert(!getrlimit(RLIMIT_FSIZE, &all_of_it));
    little = all_of_it;
    little.rlim_cur = 20000;
    signal(SIGXFSZ, SIG_IGN);
    assert(!setrlimit(RLIMIT_FSIZE, &little));
    for (int start = 0; start < 2; start++)
    {
        assert(sl_cardmove(at(".rockbox"), &r) && r.left == 1);
        assert(plays(".rockbox/gabagool/plays.dat", p, 6000) == 5000 && plays(".rockbox/sloppy/plays.dat", p, 6000) == 12);
        assert(!there(".rockbox/gabagool/plays.dat.join") && !there(".rockbox/gabagool/plays.dat.older1"));
    }
    assert(all(".rockbox/gabagool/podcasts/shows.tsv", "PODS1\n000000a1\t1\t2\tA\n") && all(".rockbox/gabagool/podcasts/shows.tsv.older1", "PODS2\n000000b2\t1\t2\tB\n"));   /* not two of a kind: the one the player reads */
    assert(!setrlimit(RLIMIT_FSIZE, &all_of_it));
    assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy") && plays(".rockbox/gabagool/plays.dat", p, 6000) == 5012);

    /* an empty or a damaged history never wins over a whole one, whichever is newer and wherever it is */
    for (int k = 0; k < 8; k++)
    {
        const char *whole = k & 1 ? ".rockbox/sloppy/plays.dat" : ".rockbox/gabagool/plays.dat";
        const char *bad = k & 1 ? ".rockbox/gabagool/plays.dat" : ".rockbox/sloppy/plays.dat";
        fresh();
        put_plays(whole, 5000, 1760000000, 1, k & 2 ? 9000 : 10, false);
        put(bad, k & 4 ? "junk, not plays" : "", k & 2 ? 10 : 9000);
        assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy"));
        assert(plays(".rockbox/gabagool/plays.dat", p, 6000) == 5000 && all(".rockbox/gabagool/plays.dat.older1", k & 4 ? "junk, not plays" : ""));
    }

    /* What a power cut leaves of a list or a save, on either side, newer or older: the start goes on, every
     * line of the good copy is in view, what the player wrote after the zeros too, and the damaged copy is
     * still on the card, byte for byte. A second start changes nothing */
    static const struct { const char *rel, *good, *last; } save[] = {
        { "taste.txt", "+/Music/a.flac\n-/Music/b.flac\n", "+/Music/z.flac\n" },
        { "ratings.txt", "4\t/Music/a.flac\n5\t/Music/b.flac\n", "2\t/Music/z.flac\n" },
        { "favourite_albums.txt", "A\tOne\nB\tTwo\n", "Z\tLast\n" },
        { "hidden-artists.txt", "One\nTwo\n", "Last\n" },
        { "keep_together.txt", "One\nTwo\n", "Last\n" },
        { "podcasts/shows.tsv", "PODS1\n000000a1\t1\t2\tA\n000000b2\t1\t2\tB\n", "000000ff\t1\t2\tZ\n" },
        { "podcasts/progress.tsv", "PODP1\n000000a1\t00000001\t1200\n", "000000ff\t00000009\t10\n" },
        { "lastfm.tsv", "scrobble one\n", "scrobble last\n" },
        { "scrobble.tsv", "scrobble one\n", "scrobble last\n" },
        { "2048.txt", "high score\n", NULL }, { "podcasts/a1.eps", "episodes\n", NULL }, { "pet.dat", "pet", NULL },
    };
    static char good[3 << 20], bad[3 << 20], got[3 << 20];
    enum { ZEROS, ZEROS_AFTER, ZEROS_BETWEEN, EMPTY, NO_END, LONG_LINE, HOWS };
    for (size_t s = 0; s < sizeof save / sizeof save[0]; s++)
        for (int how = 0; how < HOWS; how++)
            for (int side = 0; side < 4; side++)
            {
                size_t ng = strlen(save[s].good), nb = 0;
                memcpy(good, save[s].good, ng);
                if (how == ZEROS || how == ZEROS_AFTER || how == ZEROS_BETWEEN)
                {
                    if (how != ZEROS) { memcpy(bad, good, ng); nb = ng; }
                    memset(bad + nb, 0, 9000);
                    nb += 9000;
                    if (how == ZEROS_BETWEEN && save[s].last) { strcpy(bad + nb, save[s].last); nb += strlen(save[s].last); }
                }
                else if (how == NO_END) { memcpy(bad, good, ng - 1); nb = ng - 1; }
                else if (how == LONG_LINE)
                {
                    if (save[s].last == NULL) continue;          /* a list's matter: two million letters on one line */
                    memset(bad, 'x', 2000000); nb = 2000000;
                }
                if (!save[s].last && how != ZEROS && how != EMPTY) continue;   /* nothing tells which of two is whole */
                char gname[80], bname[80], in_place[80], aside[100];
                snprintf(gname, sizeof gname, ".rockbox/%s/%s", side & 1 ? "sloppy" : "gabagool", save[s].rel);
                snprintf(bname, sizeof bname, ".rockbox/%s/%s", side & 1 ? "gabagool" : "sloppy", save[s].rel);
                snprintf(in_place, sizeof in_place, ".rockbox/gabagool/%s", save[s].rel);
                fresh();
                for (int k = 0; k < 2; k++)
                {
                    const char *name = k ? bname : gname;
                    put(name, "", 0);
                    FILE *f = fopen(at(name), "wb");
                    assert(f && fwrite(k ? bad : good, 1, k ? nb : ng, f) == (k ? nb : ng));
                    fclose(f);
                    struct timeval tv[2];
                    gettimeofday(&tv[0], NULL);
                    if (k == !(side & 2)) tv[0].tv_sec -= 9000;
                    tv[1] = tv[0];
                    assert(!utimes(at(name), tv));
                }
                assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy") && !r.left);
                FILE *f = fopen(at(in_place), "rb");
                size_t n = fread(got, 1, sizeof got - 1, f);
                fclose(f);
                got[n] = '\0';
                if (how != LONG_LINE && how != EMPTY && n != strlen(got)) { printf("%s, damage %d, side %d: zeros in view\n", save[s].rel, how, side); return 1; }
                for (const char *l = save[s].good; *l; l += strcspn(l, "\n"), l += *l == '\n')
                {
                    char line[80];
                    snprintf(line, sizeof line, "%.*s", (int)strcspn(l, "\n"), l);
                    const char *hit = strstr(got, line);
                    if (!hit || (l == save[s].good && hit != got && strchr("P", *l))) { printf("%s, damage %d, side %d: '%s' is gone\n", save[s].rel, how, side, line); return 1; }
                }
                assert(how != ZEROS_BETWEEN || strstr(got, save[s].last));
                bool kept = !nb;
                for (int i = 0; i < 4 && !kept; i++)
                {
                    snprintf(aside, sizeof aside, i ? "%s.older%d" : "%s", in_place, i);
                    f = fopen(at(aside), "rb");
                    if (!f) continue;
                    kept = fread(got, 1, sizeof got, f) == nb && !memcmp(got, bad, nb);
                    fclose(f);
                }
                if (!kept && how != NO_END && how != LONG_LINE) { printf("%s, damage %d, side %d: the damaged copy is gone\n", save[s].rel, how, side); return 1; }
                assert(!sl_cardmove(at(".rockbox"), &r));
            }
    /* zeros in the middle of a history cost only themselves */
    fresh();
    put_plays(".rockbox/gabagool/plays.dat", 40, 1760000000, 1, 10, false);
    { FILE *f = fopen(at(".rockbox/gabagool/plays.dat"), "ab"); struct sl_play more = { 1760900000, 77, 180000 }; for (int i = 0; i < 1200; i++) fputc(0, f); assert(fwrite(&more, sizeof more, 1, f) == 1); fclose(f); }
    put_plays(".rockbox/sloppy/plays.dat", 12, 1766000000, 9001, 10, false);
    assert(sl_cardmove(at(".rockbox"), &r) && plays(".rockbox/gabagool/plays.dat", p, 6000) == 53);
    assert(p[0].path_hash == 1 && p[40].path_hash == 77 && p[41].path_hash == 9001);
    /* a copy that can't be read (a bad card) gives way, and stays */
    if (geteuid())
        for (int side = 0; side < 2; side++)
            for (int list = 0; list < 2; list++)
            {
                const char *rel = list ? "ratings.txt" : "2048.txt";
                char gname[80], bname[80];
                snprintf(gname, sizeof gname, ".rockbox/%s/%s", side ? "sloppy" : "gabagool", rel);
                snprintf(bname, sizeof bname, ".rockbox/%s/%s", side ? "gabagool" : "sloppy", rel);
                fresh();
                put(gname, "4\tgood", 9000);
                put(bname, "3\tnot to be read", 10);
                assert(!chmod(at(bname), 0));
                assert(sl_cardmove(at(".rockbox"), &r) && !there(".rockbox/sloppy"));
                snprintf(gname, sizeof gname, ".rockbox/gabagool/%s", rel);
                snprintf(bname, sizeof bname, ".rockbox/gabagool/%s.older1", rel);
                assert(all(gname, "4\tgood") && there(bname));
            }

    /* your wallpaper: from 1.6.2's folder whole; one made after going back there is the one kept, 1.6.6's stays beside it,
     * and the lock screen's own (1.6.6) is left as it is */
    fresh();
    put(".rockbox/sloppy/wallpaper.rgb565", "from 1.6.2", 100);
    assert(sl_cardmove(at(".rockbox"), &r) && all(".rockbox/gabagool/wallpaper.rgb565", "from 1.6.2") && !there(".rockbox/sloppy"));
    put(".rockbox/gabagool/wallpaper.rgb565", "from 1.6.6", 9000);
    put(".rockbox/gabagool/wallpaper-lock.rgb565", "lock, 1.6.6", 9000);
    put(".rockbox/sloppy/wallpaper.rgb565", "made there since", 10);
    assert(sl_cardmove(at(".rockbox"), &r) && all(".rockbox/gabagool/wallpaper.rgb565", "made there since") && all(".rockbox/gabagool/wallpaper.rgb565.older1", "from 1.6.6") && all(".rockbox/gabagool/wallpaper-lock.rgb565", "lock, 1.6.6"));

    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    system(cmd);
    puts("PASS: card folder move: old only renamed whole; both merged, newer copy kept, saves never lost; Erase's set-aside folders follow; 300 files in one pass; a clash stays put; after going back to 1.6.1 the history and lists are joined and every old copy is kept beside them, other saves keep both copies; followed shows, places and waiting scrobbles joined; nothing of anyone's deleted at any depth; a full card leaves both histories for the next start; an empty or damaged one never wins; a save with zeros in it, empty, cut or one endless line never stops the start, loses nobody's lines and is kept");
    return 0;
}
