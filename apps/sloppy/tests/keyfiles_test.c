/* The sign-in files and their copies (sloppy_keyfiles.h), run in a folder: left out of the copies of the
 * saves, cleared once from the ones older builds made and at each sign-out, never the one in use, and no
 * second one kept by the card's move. Built by run-keyfiles-test.sh. Every key here is made up.
 * On the headers of an older build (OLD=<folder of them>) the start and the sign-out do what they did:
 * nothing to the copies. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <utime.h>
#include "sloppy_savebackup.h"
#ifndef SLOPPY_KEYFILES_H
enum { SL_KEYS_LISTENBRAINZ = 1, SL_KEYS_LASTFM = 2, SL_KEYS_MUSIC = 4, SL_KEYS_ABS = 8, SL_KEYS_ALL = 15 };
static bool sl_keyfiles_start(const char *r, const char *b, bool c) { (void)r; (void)b; (void)c; return true; }
static bool sl_keyfiles_signed_out(const char *r, int w) { (void)r; (void)w; return true; }
#endif

static char card[256], root[300], cmd[2000];
static int failed;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", part, __LINE__, #x); failed++; } } while (0)
static const char *part = "";

#define LB "listenbrainz.token"
#define LFM "lastfm.session"
#define SUB "subsonic/servers.tsv"
#define ABS "abs/server.tsv"
static const char *const keys[] = { LB, LFM, SUB, ABS };
static const int whose[] = { SL_KEYS_LISTENBRAINZ, SL_KEYS_LASTFM, SL_KEYS_MUSIC, SL_KEYS_ABS };
static const char *const good[] = { "made-up-token-1\n", "someone\tmadeupsession1\n", "SUB1\t00000001\n00000001\thttp://a.example\tme\t0\t\t\tA\t6162\t\t\n", "ABS1\nhttp://b.example\tme\t0\t2\tB\t6364\t\t\n" };

static const char *at(const char *rel) { static char p[4][700]; static int k; k = (k + 1) % 4; snprintf(p[k], sizeof p[k], "%s/%s", card, rel); return p[k]; }
#define G ".rockbox/gabagool/"
#define O ".rockbox/sloppy/"
#define B ".gabagool-backups/"
static const char *j(const char *a, const char *b) { static char p[8][400]; static int k; k = (k + 1) % 8; snprintf(p[k], sizeof p[k], "%s%s", a, b); return p[k]; }
static void put_n(const char *rel, const void *b, size_t n)
{
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\"", at(rel)); assert(!system(cmd));
    FILE *f = fopen(at(rel), "wb"); assert(f); assert(fwrite(b, 1, n, f) == n); fclose(f);
}
static void put(const char *rel, const char *text) { put_n(rel, text, strlen(text)); }
static void old(const char *rel, int hours) { struct utimbuf t; t.actime = t.modtime = time(NULL) - hours * 3600; assert(!utime(at(rel), &t)); }
static bool there(const char *rel) { struct stat st; return !lstat(at(rel), &st); }
static bool is(const char *rel, const char *text)
{
    char b[512] = "";
    FILE *f = fopen(at(rel), "r");
    if (!f) return false;
    size_t n = fread(b, 1, sizeof b - 1, f); b[n] = '\0'; fclose(f);
    return !strcmp(b, text);
}
static bool any(const char *where, const char *name)          /* a file of that name anywhere under it */
{
    snprintf(cmd, sizeof cmd, "find '%s' -type f -name '%s*' 2>/dev/null | grep -q .", at(where), name);
    return !system(cmd);
}
static void fresh(const char *name)
{
    part = name;
    snprintf(cmd, sizeof cmd, "chmod -R u+w '%s' 2>/dev/null; rm -rf '%s'; mkdir -p '%s'", card, card, root); assert(!system(cmd));
}
static struct sl_savebackup bk;
static struct sl_cardmove mv;
/* a start of the player: main()'s three calls */
static bool start(const char *build)
{
    sl_savebackup(root, build, &bk);
    sl_cardmove(root, &mv);
    return sl_keyfiles_start(root, build, bk.why != 1);
}
static void live(void) { for (int i = 0; i < 4; i++) put(j(G, keys[i]), good[i]); put(G "plays.dat", "history"); }
/* a copy as 1.6.4 and 1.6.5 made them, keys in; what else is in it has names close to the keys' */
static const char *const others[] = { "plays.dat", "radio.txt", "podcasts/shows.tsv", "lastfm.tsv", "scrobble.tsv", "listenbrainz.token.bak",
                                      "my-listenbrainz.token", "lastfm.session.older10", "subsonic/prefs.txt", "subsonic/queue.tsv", "abs/progress.tsv", "abs/servers.tsv",
                                      "server.tsv", "subsonic/server.tsv", "notes/listenbrainz.token" };
static void copy_165(const char *folder)
{
    for (int i = 0; i < 4; i++) put(j(folder, keys[i]), good[i]);
    put(j(folder, LB ".older1"), "made-up-token-0\n"); put(j(folder, LFM ".tmp"), good[1]); put(j(folder, SUB ".new"), good[2]);
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) put(j(folder, others[i]), "as it was");
}
static bool others_there(const char *folder)
{
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) if (!is(j(folder, others[i]), "as it was")) { printf("     gone: %s\n", others[i]); return false; }
    return true;
}
static bool live_there(void) { for (int i = 0; i < 4; i++) if (!is(j(G, keys[i]), good[i])) return false; return true; }
static bool keys_in(const char *where) { return any(where, "listenbrainz.token") || any(where, "lastfm.session") || any(where, "servers.tsv") || any(where, "server.tsv"); }

int main(void)
{
    snprintf(card, sizeof card, "%s/keyfiles-test-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    snprintf(root, sizeof root, "%s/.rockbox", card);

    fresh("1 a new copy");
    live(); put(G LB ".tmp", good[0]); put(G LFM ".older1", good[1]);
    put_n(G "keys.bin", "GBK1\x00\x01\x02\x03\x04\x05\x06\x07", 12);
    put(G "remote-phones", "deadbeef0123456789abcdef01234567\n");
    put(G "transfer-devices", "cafebabe0123456789abcdef01234567\n");
    put(G "tls-pins", "example.local 0123456789abcdef\n");
    put_n(G "lock.auth", "GLK1\x01\x01\x04\x01\x00\x20\x00\x00", 12);
    put(G "radio.txt", "stations"); put(G "podcasts/shows.tsv", "PODS1\nshow\n"); put(G "subsonic/prefs.txt", "SUBP 0 2"); put(G "abs/progress.tsv", "places");
    start("1.6.6");
    CHECK(bk.why == 0 && !keys_in(B) && live_there());
    CHECK(!there(B "0001-1.6.6/gabagool/keys.bin") && !there(B "0001-1.6.6/gabagool/remote-phones") &&
          !there(B "0001-1.6.6/gabagool/transfer-devices") && !there(B "0001-1.6.6/gabagool/tls-pins") &&
          !there(B "0001-1.6.6/gabagool/lock.auth"));
    CHECK(there(G "keys.bin") && there(G "remote-phones") && there(G "transfer-devices") && there(G "tls-pins") &&
          there(G "lock.auth"));
    CHECK(is(B "0001-1.6.6/gabagool/plays.dat", "history") && is(B "0001-1.6.6/gabagool/radio.txt", "stations") &&
          is(B "0001-1.6.6/gabagool/podcasts/shows.tsv", "PODS1\nshow\n") && is(B "0001-1.6.6/gabagool/subsonic/prefs.txt", "SUBP 0 2") && is(B "0001-1.6.6/gabagool/abs/progress.tsv", "places"));
    CHECK(!there(G LB ".tmp") && !there(G LFM ".older1"));
    /* Old backups containing keys.bin / remote-phones / transfer-devices / tls-pins must also be scrubbed */
    put_n(B "0001-1.6.5/gabagool/keys.bin", "GBK1\x00\x01\x02\x03", 8);
    put(B "0001-1.6.5/gabagool/remote-phones", "oldtok\n");
    put(B "0001-1.6.5/gabagool/transfer-devices", "olddev\n");
    put(B "0001-1.6.5/gabagool/tls-pins", "oldpin\n");
    put_n(B "0001-1.6.5/gabagool/lock.auth", "GLK1\x01\x02\x04\x01", 8);
    put(B "last-build", "1.6.5\n");
    CHECK(start("1.6.6"));
    CHECK(!there(B "0001-1.6.5/gabagool/keys.bin") && !there(B "0001-1.6.5/gabagool/remote-phones") &&
          !there(B "0001-1.6.5/gabagool/transfer-devices") && !there(B "0001-1.6.5/gabagool/tls-pins") &&
          !there(B "0001-1.6.5/gabagool/lock.auth"));
    CHECK(there(G "keys.bin") && there(G "remote-phones") && there(G "transfer-devices") && there(G "tls-pins") &&
          there(G "lock.auth"));

    fresh("2 copies of 1.6.4 and 1.6.5");
    live(); copy_165(B "0001-1.6.4/gabagool/"); copy_165(B "0002-1.6.5/gabagool/"); copy_165(B "0002-1.6.5/sloppy/"); copy_165("my own/gabagool/"); copy_165(B "mine/gabagool/");
    CHECK(start("1.6.6"));
    for (int i = 0; i < 4; i++)
        CHECK(!there(j(B "0001-1.6.4/gabagool/", keys[i])) && !there(j(B "0002-1.6.5/gabagool/", keys[i])) && !there(j(B "0002-1.6.5/sloppy/", keys[i])));
    CHECK(!there(B "0001-1.6.4/gabagool/" LB ".older1") && !there(B "0002-1.6.5/gabagool/" LFM ".tmp") && !there(B "0002-1.6.5/sloppy/" SUB ".new"));
    CHECK(others_there(B "0001-1.6.4/gabagool/") && others_there(B "0002-1.6.5/gabagool/") && others_there(B "0002-1.6.5/sloppy/"));
    CHECK(live_there());
    CHECK(is("my own/gabagool/" LB, good[0]) && is(B "mine/gabagool/" SUB, good[2]));    /* not our copies */
    /* once: a key put into a copy by hand after it is the owner's business */
    put(B "0001-1.6.4/gabagool/" LB, good[0]); start("1.6.6"); CHECK(is(B "0001-1.6.4/gabagool/" LB, good[0]));
    /* 1.6.5 again makes one with the keys in; the next start of this build clears it */
    copy_165(B "0004-1.6.5/gabagool/"); put(B "last-build", "1.6.5\n"); start("1.6.6");
    CHECK(!there(B "0004-1.6.5/gabagool/" LB) && !there(B "0004-1.6.5/gabagool/" ABS) && others_there(B "0004-1.6.5/gabagool/") && live_there());

    fresh("2 signing out of each");
    for (int i = 0; i < 4; i++)
    {
        live(); copy_165(B "0001-1.6.5/gabagool/"); put(j(O, keys[i]), good[i]); put(j(G, j(keys[i], ".older1")), good[i]);
        unlink(at(j(G, keys[i])));                      /* as the sign-out does */
        CHECK(sl_keyfiles_signed_out(root, whose[i]));
        CHECK(!there(j(B "0001-1.6.5/gabagool/", keys[i])) && !there(j(O, keys[i])) && !there(j(G, j(keys[i], ".older1"))));
        for (int k = 0; k < 4; k++) if (k != i) CHECK(is(j(B "0001-1.6.5/gabagool/", keys[k]), good[k]) && is(j(G, keys[k]), good[k]));
        CHECK(others_there(B "0001-1.6.5/gabagool/"));
        start("1.6.6"); CHECK(!there(j(G, keys[i])));    /* and the next start doesn't sign it in again */
    }
    /* one music server of two: the file in use stays as it was saved, no copy does */
    fresh("2 one music server of two");
    live(); copy_165(B "0001-1.6.5/gabagool/");
    CHECK(sl_keyfiles_signed_out(root, SL_KEYS_MUSIC) && live_there() && !there(B "0001-1.6.5/gabagool/" SUB) && !there(B "0001-1.6.5/gabagool/" SUB ".new"));

    fresh("2 the one in use is damaged");
    static const char zeros[300];
    for (int how = 0; how < 4; how++)
        for (int i = 0; i < 4; i++)
        {
            if (how == 3 && !geteuid()) continue;
            fresh("2 the one in use is damaged");
            live(); copy_165(B "0001-1.6.5/gabagool/"); put(j(G, j(keys[i], ".older1")), good[i]);
            if (how == 0) put_n(j(G, keys[i]), zeros, sizeof zeros);
            else if (how == 1) put(j(G, keys[i]), "");
            else if (how == 2) { char half[400] = ""; memcpy(half, good[i], strlen(good[i]) / 2); put_n(j(G, keys[i]), half, strlen(good[i])); }
            else assert(!chmod(at(j(G, keys[i])), 0));
            start("1.6.6"); start("1.6.6");
            CHECK(is(j(B "0001-1.6.5/gabagool/", keys[i]), good[i]) && is(j(G, j(keys[i], ".older1")), good[i]) && there(j(G, keys[i])));
            for (int k = 0; k < 4; k++) if (k != i) CHECK(!there(j(B "0001-1.6.5/gabagool/", keys[k])));
            /* signed in again: the start after it clears them */
            assert(!chmod(at(j(G, keys[i])), 0600)); put(j(G, keys[i]), good[i]);
            CHECK(start("1.6.6") && !there(j(B "0001-1.6.5/gabagool/", keys[i])) && !there(j(G, j(keys[i], ".older1"))) && live_there());
        }
    /* ... or signed out */
    fresh("2 damaged, then signed out");
    live(); copy_165(B "0001-1.6.5/gabagool/"); put(G LB, ""); start("1.6.6"); unlink(at(G LB));
    CHECK(sl_keyfiles_signed_out(root, SL_KEYS_LISTENBRAINZ) && !there(B "0001-1.6.5/gabagool/" LB));

    /* the card's move: only in the old folder, it comes over and stays signed in, alone or beside a new folder */
    for (int two = 0; two < 2; two++)
    {
        fresh("3 only in the old folder");
        if (two) put(G "notes.txt", "a new folder");
        for (int i = 0; i < 4; i++) put(j(O, keys[i]), good[i]);
        CHECK(start("1.6.6") && live_there() && !there(".rockbox/sloppy") && !keys_in(B));
    }
    /* in both: the newer works on, and no second one is kept */
    for (int newer = 0; newer < 2; newer++)
    {
        fresh("3 in both folders");
        for (int i = 0; i < 4; i++)
        {
            char other[200]; snprintf(other, sizeof other, "%s", good[i]); other[strlen(other) - 2] = 'Z';
            put(j(O, keys[i]), newer ? good[i] : other); put(j(G, keys[i]), newer ? other : good[i]);
            old(j(newer ? G : O, keys[i]), 5);
        }
        sl_cardmove(root, &mv);
        CHECK(live_there());
        for (int i = 0; i < 4; i++) CHECK(!there(j(G, j(keys[i], ".older1"))) && !there(j(O, keys[i])));
    }
    /* the newer is damaged: the whole one works on; both damaged: neither is deleted */
    fresh("3 the newer one is damaged");
    for (int i = 0; i < 4; i++) { put(j(O, keys[i]), good[i]); old(j(O, keys[i]), 5); put_n(j(G, keys[i]), zeros, sizeof zeros); }
    CHECK(start("1.6.6") && live_there());
    fresh("3 both damaged");
    put(O LB, ""); put_n(G LB, zeros, 20); start("1.6.6");
    CHECK(there(G LB) && there(G LB ".older1"));

    fresh("4 put back by hand from a copy");
    live(); start("1.6.6");
    put(G "plays.dat", "damaged"); unlink(at(G LFM)); sl_keyfiles_signed_out(root, SL_KEYS_LASTFM);
    snprintf(cmd, sizeof cmd, "cp -R '%s/.' '%s'", at(B "0001-1.6.6/gabagool"), at(".rockbox/gabagool")); assert(!system(cmd));
    CHECK(start("1.6.6") && is(G "plays.dat", "history") && is(G LB, good[0]) && is(G SUB, good[2]) && is(G ABS, good[3]) && !there(G LFM));

    if (geteuid())
    {
        fresh("5 a card that can't be written");
        live(); copy_165(B "0001-1.6.5/gabagool/"); put(B "last-build", "1.6.6\n");
        assert(!chmod(at(B "0001-1.6.5/gabagool"), 0555));
        CHECK(!start("1.6.6") && live_there() && there(B "0001-1.6.5/gabagool/" LB) && !there(B "0001-1.6.5/gabagool/" SUB));
        assert(!chmod(at(B "0001-1.6.5/gabagool"), 0755));
        CHECK(start("1.6.6") && !keys_in(B "0001-1.6.5/gabagool/abs/server.tsv") && !there(B "0001-1.6.5/gabagool/" LB) && others_there(B "0001-1.6.5/gabagool/"));
        /* signing out when a copy won't go: the next start does it */
        put(B "0001-1.6.5/gabagool/" LB, good[0]); unlink(at(G LB)); assert(!chmod(at(B "0001-1.6.5/gabagool"), 0555));
        CHECK(!sl_keyfiles_signed_out(root, SL_KEYS_LISTENBRAINZ));
        assert(!chmod(at(B "0001-1.6.5/gabagool"), 0755));
        CHECK(start("1.6.6") && !there(B "0001-1.6.5/gabagool/" LB));
    }
    fresh("a card with no copies"); CHECK(start("1.6.6") && sl_keyfiles_signed_out(root, SL_KEYS_ALL));

    snprintf(cmd, sizeof cmd, "rm -rf '%s'", card); if (system(cmd)) {}
    if (failed) { printf("%d checks failed\n", failed); return 1; }
    puts("PASS: sign-ins: in no copy of the saves; cleared once from the copies older builds made, and of one service when it is signed out, everything else in them as it was; a damaged one in use leaves its copies alone until it is good or signed out; the card's move brings one over and keeps no second; a copy put back leaves who is signed in as it is; a card that can't be written is tried again");
    return 0;
}
