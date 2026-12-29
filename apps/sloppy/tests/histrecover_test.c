/* The listening history put back (sloppy_histrecover.h, sloppy_recall_state.h). Run: run-histrecover-test.sh */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
/* a card with no room left, from the nth time something is put on it */
static int full_at;
/* and the power going at the nth thing done to the card, half of what was being written on it */
static int cut_at;
static bool cut_now(void) { return cut_at && !--cut_at; }
static int card_sync(int fd) { if (cut_now()) _exit(77); if (full_at && !--full_at) { full_at = 1; errno = ENOSPC; return -1; } return fsync(fd); }
static size_t card_write(const void *p, size_t size, size_t n, FILE *f)
{
    if (cut_now()) { fwrite(p, 1, size * n / 2, f); fflush(f); _exit(77); }
    return fwrite(p, size, n, f);
}
static int card_rename(const char *a, const char *b) { if (cut_now()) _exit(77); int r = rename(a, b); if (cut_now()) _exit(77); return r; }
static int card_unlink(const char *a) { if (cut_now()) _exit(77); return unlink(a); }
#define fsync card_sync
#define fwrite card_write
#define rename card_rename
#define unlink card_unlink
#include "../sloppy_histrecover.h"
#undef fsync
#undef fwrite
#undef rename
#undef unlink
#include "../sloppy_cardmove.h"

/* The card, all in one go: the histories set aside and the log */
static int wrote;
static struct sl_hr_result sl_hr_recover(const char *log, const char *hist, struct sl_hr_song *songs, int n_songs, uint32_t now)
{
    struct sl_hr_look l;
    if (sl_hr_begin(&l, hist, songs, n_songs, now)) { sl_hr_older(&l, hist); sl_hr_log(&l, log); }
    if (sl_hr_found(&l))
    {
        int n = wrote = sl_hr_write(&l, hist, NULL);
        if (n < 0) l.r.failed = true;
        else l.r.added = n;
    }
    sl_hr_end(&l);
    return l.r;
}

#define LOG "scrobbler.log"
#define HIST "plays.dat"
#define NOW 1796500000u
#define T0 1790000000u

static struct sl_hr_song songs[200];
static void library(void)
{
    char t[32];
    for (int i = 0; i < 200; i++)
    {
        snprintf(t, sizeof t, "Song %d", i);
        songs[i] = sl_hr_song("Artist", t, "Album", 1000u + (uint32_t)i, 210000);
    }
    songs[198] = sl_hr_song("Twice", "Same", "Studio", 5001, 180000);
    songs[199] = sl_hr_song("Twice", "Same", "Live", 5002, 190000);
}
static FILE *log_new(const char *header) { FILE *f = fopen(LOG, "wb"); assert(f); fputs(header, f); return f; }
static void log_song(FILE *f, int song, uint32_t when)       /* the player's own writer */
{
    struct sl_listen l = { .when = when, .secs = 200, .track = 1, .artist = "Artist", .album = "Album" };
    char b[600];
    snprintf(l.title, sizeof l.title, "Song %d", song);
    assert(sl_scrob_log_line(b, sizeof b, &l));
    fputs(b, f);
}
static void hist_put(const struct sl_play *p, int n, const char *tail)
{
    uint32_t m = SL_HIST_MAGIC;
    FILE *f = fopen(HIST, "wb");
    assert(f && fwrite(&m, 4, 1, f) == 1 && (int)fwrite(p, sizeof *p, (size_t)n, f) == n);
    fputs(tail, f);
    fclose(f);
}
static void older_put(int slot, const struct sl_play *p, int n)
{
    char to[40];
    rename(HIST, "keep");
    hist_put(p, n, "");
    snprintf(to, sizeof to, HIST ".older%d", slot);
    assert(!rename(HIST, to));
    rename("keep", HIST);
}
static void older_none(void) { assert(!system("rm -f " HIST ".older*")); }
static struct sl_play got[7000];
static int hist_get(void) { struct sl_play *p; int n; assert(sl_hr_read(HIST, &p, &n) && n <= 7000); memcpy(got, p, (size_t)n * sizeof *p); free(p); return n; }

/* a song played while the look's plays were being written: at the end of the file by the time of the lock */
static bool began_again;
static void lock_and_play(bool on)
{
    if (!on) return;
    if (began_again) { hist_put(NULL, 0, ""); return; }
    struct sl_play late = { NOW - 5, 4242, 60000 };
    FILE *f = fopen(HIST, "ab");
    assert(f && fwrite(&late, sizeof late, 1, f) == 1);
    fclose(f);
}

static struct sl_recall_page seen[8];
static int n_seen;
static void see(void *ctx, const struct sl_recall_page *p) { (void)ctx; assert(n_seen < 8); seen[n_seen++] = *p; }
static void answer(struct sl_recall_page *p, bool lastfm, const char *json, size_t slice)
{
    n_seen = 0;
    sl_recall_page_begin(p, lastfm, see, NULL);
    for (size_t n = strlen(json), i = 0; i < n; i += slice) sl_js_feed(&p->js, json + i, n - i < slice ? n - i : slice);
}
static void services(void)
{
    static const char lb[] = "{\"payload\":{\"count\":3,\"latest_listen_ts\":1790000300,\"listens\":["
        "{\"listened_at\":1790000300,\"recording_msid\":\"x\",\"track_metadata\":{\"artist_name\":\"Bj\\u00f6rk\",\"track_name\":\"A \\\"B\\\" \\ud83d\\ude00\","
        "\"release_name\":\"Al\\/bum\",\"additional_info\":{\"artist_mbids\":[\"a\",\"b\"],\"submission_client\":\"GabagoolOS\",\"duration_ms\":201000},"
        "\"mbid_mapping\":{\"recording_name\":\"no\",\"artists\":[{\"artist_credit_name\":\"no\",\"join_phrase\":\"\"}]}},\"user_name\":\"u\"},\n"
        " { \"track_metadata\" : { \"track_name\":\"Two\", \"artist_name\":\"\xd7\x90\", \"release_name\":null, \"additional_info\":{\"media_player\":\"Other\"}}, \"listened_at\" : 1790000200 },"
        "{\"listened_at\":1790000250,\"track_metadata\":{\"artist_name\":\"C\",\"track_name\":\"D\\ud83dE\"}}],\"user_id\":\"u\"}}";
    static const char fm[] = "{\"recenttracks\":{\"track\":[{\"artist\":{\"mbid\":\"\",\"#text\":\"Now\"},\"@attr\":{\"nowplaying\":\"true\"},\"name\":\"Playing\",\"album\":{\"#text\":\"\"}},"
        "{\"artist\":{\"#text\":\"Artist\"},\"image\":[{\"size\":\"small\",\"#text\":\"http\"}],\"album\":{\"#text\":\"Album\"},\"name\":\"Song 1\",\"date\":{\"uts\":\"1790000100\",\"#text\":\"x\"}}],"
        "\"@attr\":{\"user\":\"u\",\"totalPages\":\"3\",\"page\":\"1\",\"total\":\"401\"}}}";
    static const char one[] = "{\"recenttracks\":{\"@attr\":{\"totalPages\":\"1\"},\"track\":{\"artist\":{\"name\":\"Artist\"},\"name\":\"Song 2\",\"album\":{\"#text\":\"Album\"},\"date\":{\"uts\":\"1790000100\"}}}}";
    struct sl_recall_page p;
    for (size_t slice = 1; slice < sizeof lb; slice += slice < 40 ? 1 : 97)
    {
        answer(&p, false, lb, slice);
        assert(p.js.done && !p.js.bad && p.listens == 3 && n_seen == 3 && p.oldest == 1790000200);
        assert(!strcmp(seen[0].artist, "Bj\xc3\xb6rk") && !strcmp(seen[0].title, "A \"B\" \xf0\x9f\x98\x80") && !strcmp(seen[0].album, "Al/bum"));
        assert(seen[0].when == 1790000300 && seen[0].ms == 201000 && seen[0].ours);
        assert(!seen[1].ours && !strcmp(seen[1].title, "Two") && seen[1].when == 1790000200 && !strcmp(seen[1].artist, "\xd7\x90"));
        assert(!strcmp(seen[2].title, "D\xef\xbf\xbd" "E") && !seen[2].album[0] && !seen[2].ms && !seen[2].ours);
        answer(&p, true, fm, slice);
        assert(p.js.done && p.pages == 3 && p.listens == 1 && n_seen == 1 && !strcmp(seen[0].artist, "Artist") && !strcmp(seen[0].title, "Song 1") &&
               !strcmp(seen[0].album, "Album") && seen[0].when == 1790000100);
        answer(&p, true, one, slice);          /* a page of one is no list */
        assert(p.js.done && p.pages == 1 && n_seen == 1 && !strcmp(seen[0].title, "Song 2") && !strcmp(seen[0].artist, "Artist"));
    }
    answer(&p, true, "{\"message\":\"Invalid session key\",\"error\":9}", 5);
    assert(p.js.done && p.error == 9 && !n_seen);
    answer(&p, false, "<html>Sign in to this Wi-Fi</html>", 5);
    assert(p.js.bad && !n_seen);
    answer(&p, false, "{\"payload\":{\"listens\":[{\"listened_at\":17", 5);      /* cut off */
    assert(!p.js.done && !n_seen);
    char deep[200];
    memset(deep, '[', sizeof deep - 1); deep[0] = '{'; deep[sizeof deep - 1] = '\0';
    answer(&p, false, deep, 7);
    assert(p.js.bad);
    unsigned r = 1;                                    /* any bytes at all: no crash */
    for (int i = 0; i < 20000; i++)
    {
        char b[sizeof lb];
        memcpy(b, i & 1 ? lb : fm, i & 1 ? sizeof lb : sizeof fm);
        for (int k = 0; k < 4; k++) { r = r * 1103515245u + 12345u; b[(r >> 8) % (sizeof fm - 1)] = "\"{}[],:\\u0"[(r >> 24) % 10]; }
        answer(&p, !(i & 1), b, 1 + r % 60);
    }
}

/* the histories the card move set aside */
static void older(void)
{
    static struct sl_play p[5100], q[5100];
    struct sl_hr_result r;
    unlink(LOG); unlink(HIST); unlink(HIST ".before");
    for (int i = 0; i < 5000; i++) p[i] = (struct sl_play){ T0 + 300u * (uint32_t)i, 90000u + (uint32_t)i % 700, 31000u + (uint32_t)i };   /* songs long gone from the library */
    for (int i = 0; i < 12; i++) q[i] = (struct sl_play){ 1796000000u + 300u * (uint32_t)i, 1000u + (uint32_t)i, 150000 };
    /* a clock that was unset, and began again: twice the same second, twice the same song close by. A short song on repeat */
    p[100] = (struct sl_play){ 5, 7001, 40000 }; p[101] = (struct sl_play){ 5, 7001, 41000 }; p[102] = (struct sl_play){ 9, 7001, 40000 }; p[103] = (struct sl_play){ 9, 7002, 40000 };
    p[200] = (struct sl_play){ T0 + 60000, 7003, 12000 }; p[201] = (struct sl_play){ T0 + 60013, 7003, 12000 };

    /* 1.6.4 on a full card: 12 plays in the history, the 5000 beside it. All of them back, each as it was */
    hist_put(q, 12, ""); older_put(1, p, 5000);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.failed && !r.no_log && r.older == 1 && r.lines == 5000 && r.added == 5000 && !r.unknown && !r.already && !r.refused);
    assert(hist_get() == 5012);
    qsort(p, 5000, sizeof *p, sl_hr_play_cmp);
    assert(!memcmp(got, p, 5000 * sizeof *p) && !memcmp(got + 5000, q, 12 * sizeof *q));
    assert(!access(HIST ".older1", F_OK));
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);            /* again: nothing */
    assert(!r.failed && !r.added && r.already == 5000 && hist_get() == 5012);

    /* the same plays in the log, some seconds off, and a second copy of them: once, as they really were.
     * What only the log has comes too */
    hist_put(q, 12, ""); older_put(1, p, 3000); older_put(4, p + 2000, 3000);
    FILE *f = log_new(SL_SCROB_LOG_HEADER);
    struct sl_play one = { T0 + 5000000, 1005, 77000 };
    older_put(9, &one, 1);
    log_song(f, 5, T0 + 5000004); log_song(f, 6, T0 + 5000400);
    for (int i = 0; i < 12; i++) log_song(f, i, q[i].when);
    fclose(f);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(r.older == 3 && r.added == 5002 && r.already == 1000 + 1 + 12 && hist_get() == 5014);
    assert(got[5000].when == one.when && got[5000].ms == 77000 && got[5001].path_hash == 1006 && got[5001].ms == 200000);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.added && hist_get() == 5014);

    /* the plain join: the copy it leaves has nothing the history lacks, unset clocks included */
    older_none(); unlink(LOG); unlink(HIST ".before");
    struct sl_cardmove m;
    struct sl_play *all;
    int n;
    assert(!system("rm -rf rb && mkdir -p rb/sloppy rb/gabagool"));
    p[4000].when = 3; hist_put(p, 5000, ""); assert(!rename(HIST, "rb/sloppy/plays.dat"));
    hist_put(q, 12, ""); assert(!rename(HIST, "rb/gabagool/plays.dat"));
    assert(sl_cardmove("rb", &m) && !access("rb/gabagool/plays.dat.older1", F_OK));
    r = sl_hr_recover(LOG, "rb/gabagool/plays.dat", songs, 200, NOW);
    assert(!r.failed && r.older == 1 && !r.added && r.already == 5000);
    assert(sl_hr_read("rb/gabagool/plays.dat", &all, &n) && n == 5012 && access("rb/gabagool/plays.dat.before", F_OK));
    free(all);

    /* no history, an empty one or a text put aside: passed over. A torn end and a sector of nothing cost only themselves */
    hist_put(q, 12, ""); older_put(1, q, 0);
    f = fopen(HIST ".older2", "wb"); fputs("not a history at all", f); fclose(f);
    f = fopen(HIST ".older3", "wb"); fclose(f);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.failed && r.no_log && !r.older && !r.added && hist_get() == 12);
    p[0] = (struct sl_play){ T0, 1, 60000 }; p[1] = (struct sl_play){ 0, 0, 0 }; p[2] = (struct sl_play){ T0 + 500, 2, 0xffffffffu };
    p[3] = (struct sl_play){ NOW + 90000, 3, 60000 }; p[4] = (struct sl_play){ T0 + 900, 4, 60000 };
    rename(HIST, "kept"); hist_put(p, 5, "torn"); rename(HIST, HIST ".older5"); rename("kept", HIST);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.failed && r.older == 1 && r.refused == 3 && r.added == 2 && hist_get() == 14 && got[0].path_hash == 1 && got[1].path_hash == 4);

    /* the card still full, as the copy or the new history is put on it: said so, nothing changed; then with room */
    older_none(); unlink(HIST ".before");
    hist_put(q, 12, ""); older_put(1, p, 1);
    for (int at = 1; at <= 2; at++)
    {
        full_at = at;
        r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
        assert(r.failed && !r.added && wrote == SL_HR_FULL && hist_get() == 12 && !memcmp(got, q, 12 * sizeof *q));
        assert(access(HIST ".recover", F_OK) && !access(HIST ".older1", F_OK));
    }
    full_at = 0;
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.failed && r.added == 1 && hist_get() == 13);
    older_none();
}

/* what was added goes out again, and nothing else */
static void take_out(void)
{
    struct sl_play own[12], late = { NOW - 5, 4242, 60000 }, was[2] = { { 7, 7001, 40000 }, { T0 + 40, 7002, 31000 } };
    struct sl_hr_result r;
    assert(!system("rm -f " HIST "* " LOG));
    for (int i = 0; i < 12; i++) own[i] = (struct sl_play){ 1766000000u + 300u * (uint32_t)i, 1000u + (uint32_t)i, 150000 };
    hist_put(own, 12, "");
    assert(sl_hr_undo(HIST, NULL) == 0 && hist_get() == 12 && access(HIST ".added", F_OK));      /* nothing added yet */
    /* in two goes: the log, then a history set aside with an unset clock in it; a song is played after */
    FILE *f = log_new(SL_SCROB_LOG_HEADER); log_song(f, 5, T0 + 1000); log_song(f, 6, T0 + 2000); fclose(f);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW); assert(r.added == 2);
    older_put(1, was, 2);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW); assert(r.added == 2 && hist_get() == 16);
    struct sl_play *in;
    int n;
    assert(sl_hr_read(HIST ".added", &in, &n) && n == 4); free(in);
    f = fopen(HIST, "ab"); assert(f && fwrite(&late, sizeof late, 1, f) == 1); fclose(f);
    /* a full card: nothing goes, and it can be done later */
    full_at = 1;
    assert(sl_hr_undo(HIST, NULL) == SL_HR_FAILED && hist_get() == 17 && !access(HIST ".added", F_OK) && access(HIST ".recover", F_OK));
    full_at = 0;
    assert(sl_hr_undo(HIST, lock_and_play) == 4);             /* one more is played meanwhile */
    assert(hist_get() == 14 && !memcmp(got, own, sizeof own) && got[12].when == late.when && got[13].when == late.when);
    assert(access(HIST ".added", F_OK) && sl_hr_undo(HIST, NULL) == 0 && hist_get() == 14);
    /* and back in once more: the same four, listed again. An add that fails leaves the list as it was */
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW); assert(r.added == 4 && hist_get() == 18);
    f = log_new(SL_SCROB_LOG_HEADER); log_song(f, 7, T0 + 3000); fclose(f);
    for (int at = 1; at <= 2; at++)
    {
        full_at = at;
        r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
        assert(r.failed && wrote == SL_HR_FULL && hist_get() == 18 && sl_hr_read(HIST ".added", &in, &n) && n == 4);
        free(in);
        full_at = 0;
    }
    /* the power went before the list got its name: it still counts */
    assert(!rename(HIST ".added", HIST ".added.new"));
    assert(sl_hr_undo(HIST, NULL) == 4 && hist_get() == 14 && access(HIST ".added.new", F_OK));
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW); assert(r.added == 3 && hist_get() == 17);
    /* a list that is none takes nothing out */
    f = fopen(HIST ".added", "wb"); fputs("not a list", f); fclose(f);
    assert(sl_hr_undo(HIST, NULL) == SL_HR_FAILED && hist_get() == 17);
    assert(!system("rm -f " HIST "* " LOG));
}

/* The undo against a model, whatever happens in between: own is every play that came another way than an add.
 * Always: all of own is in the history, once, and nothing no one offered. After an undo: own and nothing else. */
#define CARD "rb/gabagool/plays.dat"
static struct sl_play own[9000], h[9000];
static int n_own;
static uint32_t seed;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 12) % n; }
static void own_put(struct sl_play p)                         /* as hist_append */
{
    struct sl_play *a;
    int n;
    assert(sl_hr_read(CARD, &a, &n));
    free(a);
    FILE *f = fopen(CARD, "r+b");
    assert(f && !fseek(f, 4 + 12l * n, SEEK_SET) && fwrite(&p, sizeof p, 1, f) == 1 && !fclose(f));
    own[n_own++] = p;
}
static int see_card(void)                                     /* the plays there that own has not */
{
    struct sl_play *a;
    int n, more = 0, mine = 0;
    assert(sl_hr_read(CARD, &a, &n) && n < 9000);
    memcpy(h, a, (size_t)n * sizeof *a);
    free(a);
    qsort(h, (size_t)n, sizeof *h, sl_hr_play_cmp);
    qsort(own, (size_t)n_own, sizeof *own, sl_hr_play_cmp);
    for (int i = 0; i < n; i++)
    {
        assert(!i || memcmp(&h[i], &h[i - 1], sizeof *h));
        if (sl_hr_in(own, n_own, &h[i])) { mine++; continue; }
        more++;
        assert((h[i].when >= T0 && h[i].when < T0 + 9000000 && h[i].path_hash >= 1000 && h[i].path_hash < 1200) || h[i].path_hash >= 7000000);
    }
    assert(mine == n_own);
    return more;
}
static int card_add(int what)                                 /* 0 the card, else a service */
{
    struct sl_hr_look l;
    char t[32];
    assert(sl_hr_begin(&l, CARD, songs, 200, NOW));
    if (!what) { sl_hr_older(&l, CARD); sl_hr_log(&l, LOG); }
    else for (int i = 0; i < 60; i++)
    {
        int s = (i * 7 + what) % 190;
        snprintf(t, sizeof t, "Song %d", s);
        sl_hr_play(&l, "Artist", t, "Album", T0 + (uint32_t)what * 777777u + 611u * (uint32_t)i, 0);
    }
    int n = sl_hr_found(&l) ? sl_hr_write(&l, CARD, NULL) : 0;
    sl_hr_end(&l);
    return n;
}
/* it done in a process of its own whose power goes at the nth thing it does to the card; false: it was over before */
static bool cut(int (*what)(int), int arg, int n)
{
    fflush(NULL);
    pid_t p = fork();
    assert(p >= 0);
    if (!p) { cut_at = n; what(arg); _exit(0); }
    int st;
    assert(waitpid(p, &st, 0) == p && WIFEXITED(st) && (!WEXITSTATUS(st) || WEXITSTATUS(st) == 77));
    return WEXITSTATUS(st) == 77;
}
static int card_undo(int unused) { (void)unused; return sl_hr_undo(CARD, NULL); }
static void card_new(int plays)
{
    assert(!system("rm -rf rb " LOG " && mkdir -p rb/gabagool"));
    n_own = 0;
    hist_put(NULL, 0, "");
    assert(!rename(HIST, CARD));
    for (int i = 0; i < plays; i++) own_put((struct sl_play){ i == 3 ? 9 : T0 + 5000000u + 300u * (uint32_t)i, 3000u + (uint32_t)i, 150000 });
    struct sl_play aside[40];
    for (int i = 0; i < 40; i++) aside[i] = (struct sl_play){ i < 3 ? 5u + (uint32_t)i : T0 + 6000000u + 400u * (uint32_t)i, 7000000u + (uint32_t)i, 31000 };
    aside[10] = own[plays - 1];                               /* one the history has */
    hist_put(aside, 40, "");
    assert(!rename(HIST, CARD ".older1"));
    FILE *f = log_new(SL_SCROB_LOG_HEADER);
    for (int i = 0; i < 100; i++) log_song(f, i, T0 + 500u * (uint32_t)i);
    fclose(f);
}
static void hard(void)
{
    int cuts = 0, undone = 0;
    /* the power goes at each step of a second add, then of taking out */
    for (int full = 0; full < 2; full++) for (int n = 1; ; n++)
    {
        card_new(12);
        assert(card_add(0) == 139);
        own_put((struct sl_play){ NOW - 900, 4242, 60000 });
        bool went = cut(card_add, 1, n);
        int in = see_card();
        assert(in == 139 || in == 199);                       /* all of it or none */
        assert(sl_hr_added_n(CARD) == in);
        own_put((struct sl_play){ NOW - 500, 4243, 60000 });
        if (full) { full_at = 1; assert(card_add(2) == SL_HR_FULL); full_at = 0; assert(see_card() == in && sl_hr_added_n(CARD) == in); }
        assert(sl_hr_undo(CARD, NULL) == in && !see_card() && !sl_hr_added_n(CARD));
        assert(access(CARD ".added", F_OK) && access(CARD ".added.new", F_OK));
        if (!went) break;
        cuts++;
    }
    for (int n = 1; ; n++)
    {
        card_new(12);
        assert(card_add(0) == 139 && card_add(1) == 60);
        own_put((struct sl_play){ NOW - 900, 4242, 60000 });
        bool went = cut(card_undo, 0, n);
        int in = see_card();
        assert((in == 199 || !in) && sl_hr_added_n(CARD) == in);
        if (n & 1) { int more = card_add(3); assert(more == 60 && sl_hr_added_n(CARD) == in + 60); in += 60; }
        assert(sl_hr_undo(CARD, NULL) == in && !see_card());
        if (!went) break;
        cuts++;
    }
    /* anything after anything: adds, songs played, a full card, power cuts, an older version's folder joined, taking out */
    for (int run = 0; run < 250; run++)
    {
        seed = 77u + (uint32_t)run * 7919u;
        card_new(6 + (int)rnd(20));
        uint32_t clock = NOW - 400000;
        for (int step = 0; step < 14; step++)
        {
            int before = see_card();
            assert(sl_hr_added_n(CARD) == before);            /* always known, always all of them */
            switch (rnd(8))
            {
                case 0: case 1: { int n = card_add((int)rnd(5)); assert(n >= 0 && see_card() == before + n); break; }
                case 2: case 3: own_put((struct sl_play){ clock += 200 + rnd(900), rnd(2) ? 1000 + rnd(190) : 5000, 60000 }); break;
                case 4: full_at = 1 + (int)rnd(3); { int n = card_add((int)rnd(5)); assert(see_card() == before + (n > 0 ? n : 0)); } full_at = 0; break;
                case 5: cuts += cut(rnd(3) ? card_add : card_undo, (int)rnd(5), 1 + (int)rnd(40)); break;
                case 6:                                       /* back to an old version, which begins its own, and forward */
                {
                    struct sl_play p[5];
                    struct sl_cardmove m;
                    for (int i = 0; i < 5; i++) own[n_own++] = p[i] = (struct sl_play){ clock += 300, 6000u + rnd(500), 90000 };
                    hist_put(p, 5, "");
                    assert(!system("mkdir -p rb/sloppy") && !rename(HIST, "rb/sloppy/plays.dat"));
                    assert(sl_cardmove("rb", &m) && see_card() == before);
                    break;
                }
                case 7: full_at = rnd(2); { int n = sl_hr_undo(CARD, NULL); assert(before && full_at ? n == SL_HR_FAILED && see_card() == before : n == before && !see_card()); } full_at = 0; undone++; break;
            }
        }
        int in = see_card();
        assert(sl_hr_undo(CARD, NULL) == in && !see_card());
    }
    assert(cuts > 60 && undone > 200);
    printf("PASS: take them out again: %d power cuts and 250 runs of adds, songs played, full cards and older versions in between; what was not added always stays, what was always goes\n", cuts);
    assert(!system("rm -rf rb " LOG));
}

int main(void)
{
    struct sl_hr_result r;
    static struct sl_play p[5100];
    library();
    older();
    take_out();
    library();
    hard();
    library();
    unlink(HIST ".before");

    /* no log: said so, nothing made */
    unlink(LOG); unlink(HIST);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(r.no_log && !r.added && access(HIST, F_OK));

    /* 5000 plays logged, then the history replaced by 12 newer ones, themselves in the log too */
    FILE *f = log_new(SL_SCROB_LOG_HEADER);
    for (int i = 0; i < 5000; i++) log_song(f, i % 198, T0 + 300u * (uint32_t)i);
    for (int i = 0; i < 12; i++) { log_song(f, i, 1796000000u + 300u * (uint32_t)i); p[i] = (struct sl_play){ 1796000000u + 300u * (uint32_t)i, 1000u + (uint32_t)i, 150000 }; }
    fclose(f);
    hist_put(p, 12, "torn");
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.failed && r.lines == 5012 && r.added == 5000 && r.already == 12 && !r.unknown && !r.refused);
    assert(hist_get() == 5012 && got[0].when == T0 && got[0].path_hash == 1000 && got[0].ms == 200000);
    for (int i = 1; i < 5012; i++) assert(got[i].when > got[i - 1].when);
    assert(got[5011].ms == 150000);                       /* what was there is as it was */
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);        /* again: nothing */
    assert(!r.added && r.already == 5012 && hist_get() == 5012);

    /* lines that don't count; the album decides between two of a name; a gone song; doubles */
    f = log_new(SL_SCROB_LOG_HEADER);
    fprintf(f, "Twice\tLive\tSame\t1\t200\tL\t%u\t\r\n", T0);
    fprintf(f, "Twice\tElsewhere\tSame\t1\t200\tL\t%u\t\n", T0 + 1000);
    fprintf(f, "Twice\tLive\tSame\t1\t200\tL\t%u\t\n", T0 + 10);       /* the first again */
    fprintf(f, "Twice\tLive\tSame\t1\t200\tS\t%u\t\n", T0 + 2000);     /* skipped */
    fprintf(f, "Gone\tLive\tSong\t1\t200\tL\t%u\t\n", T0 + 3000);
    fprintf(f, "Artist\tAlbum\tSong 1\t1\t200\tL\t12345\t\n");          /* clock not set */
    fprintf(f, "Artist\tAlbum\tSong 1\t1\t200\tL\t%u\t\n", NOW + 5);   /* to come */
    log_song(f, 1, SL_HIST_FIRST - 1);                                 /* another player's: there was no GabagoolOS yet */
    fprintf(f, "Artist\tAlbum\tSong 1\t1\tx\tL\t%u\t\n", T0);
    fprintf(f, "junk\n");
    for (int i = 0; i < 3000; i++) fputc('x', f);
    fprintf(f, "\nArtist\tAlbum\tSong 2\t1\t200\tL\t%u", T0 + 4000);   /* a last line cut short */
    fclose(f);
    unlink(HIST);                                          /* and no history at all */
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(!r.failed && r.added == 2 && r.already == 1 && r.unknown == 1 && r.refused == 8);
    assert(hist_get() == 2 && got[0].path_hash == 5002 && (got[1].path_hash == 5001 || got[1].path_hash == 5002));

    /* a clock that was unset keeps its place in the history */
    f = log_new(SL_SCROB_LOG_HEADER);
    log_song(f, 5, T0 + 500);
    fclose(f);
    p[0] = (struct sl_play){ T0, 1, 1 }; p[1] = (struct sl_play){ 77, 2, 1 }; p[2] = (struct sl_play){ T0 + 1000, 3, 1 };
    hist_put(p, 3, "");
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(r.added == 1 && hist_get() == 4 && got[1].when == 77 && got[2].path_hash == 1005);

    /* another player's local times: not taken. A history that isn't one: not touched */
    f = log_new("#AUDIOSCROBBLER/1.1\n#TZ/UNKNOWN\n#CLIENT/Rockbox\n");
    log_song(f, 5, T0);
    fclose(f);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    assert(r.not_utc && !r.added && hist_get() == 4);
    f = log_new(SL_SCROB_LOG_HEADER); log_song(f, 5, T0); fclose(f);
    f = fopen(HIST, "wb"); fputs("not a history", f); fclose(f);
    r = sl_hr_recover(LOG, HIST, songs, 200, NOW);
    char b[32] = "";
    f = fopen(HIST, "rb"); assert(fgets(b, sizeof b, f)); fclose(f);
    assert(r.failed && !r.added && !strcmp(b, "not a history") && access(HIST ".recover", F_OK));

    /* a look writes nothing; what was played meanwhile is kept, and isn't added twice */
    struct sl_hr_look l;
    f = log_new(SL_SCROB_LOG_HEADER);
    for (int i = 0; i < 700; i++) log_song(f, i % 198, T0 + 300u * (uint32_t)i);
    fclose(f);
    p[0] = (struct sl_play){ SL_HIST_FIRST - 900000, 1, 1 };
    hist_put(p, 1, "");
    assert(sl_hr_begin(&l, HIST, songs, 200, NOW) && l.first == NOW);      /* that play is older than any history of ours */
    sl_hr_log(&l, LOG);
    assert(sl_hr_found(&l) == 700 && hist_get() == 1);
    p[1] = (struct sl_play){ T0 + 300, 1001, 1000 };                       /* one of them arrives another way */
    hist_put(p, 2, "");
    assert(sl_hr_write(&l, HIST, lock_and_play) == 699);
    assert(hist_get() == 702 && got[701].path_hash == 4242 && got[701].when == NOW - 5);
    sl_hr_end(&l);

    /* the history begun again while it was written: that stays, nothing is put over it */
    f = log_new(SL_SCROB_LOG_HEADER); log_song(f, 7, T0 + 5000000); fclose(f);
    assert(sl_hr_begin(&l, HIST, songs, 200, NOW));
    sl_hr_log(&l, LOG);
    assert(sl_hr_found(&l) == 1);
    began_again = true;
    assert(sl_hr_write(&l, HIST, lock_and_play) == -1 && hist_get() == 0 && access(HIST ".recover", F_OK));
    sl_hr_end(&l);

    /* a listen with no length has the library's; the oldest play since GabagoolOS bounds a service's look */
    p[0] = (struct sl_play){ 77, 1, 1 }; p[1] = (struct sl_play){ SL_HIST_FIRST + 500, 1, 1 }; p[2] = (struct sl_play){ SL_HIST_FIRST + 100, 1, 1 };
    hist_put(p, 3, "");
    assert(sl_hr_begin(&l, HIST, songs, 200, SL_HIST_FIRST + 900) && l.first == SL_HIST_FIRST + 100);
    sl_hr_play(&l, "Artist", "Song 3", "Album", SL_HIST_FIRST + 50, 0);
    assert(sl_hr_found(&l) == 1 && l.add[0].ms == 210000 && l.add[0].path_hash == 1003);
    sl_hr_end(&l);

    /* the log gives September back, then a service is still asked up to where the history began: the gap
     * between is found. The history from before the first of them is kept, as it was, by both */
    unlink(HIST ".before");
    struct sl_play own[2] = { { SL_HIST_FIRST + 900000, 1001, 5000 }, { SL_HIST_FIRST + 900300, 1002, 5000 } };
    hist_put(own, 2, "");
    f = log_new(SL_SCROB_LOG_HEADER); log_song(f, 5, SL_HIST_FIRST + 1000); fclose(f);
    r = sl_hr_recover(LOG, HIST, songs, 200, SL_HIST_FIRST + 990000);
    assert(r.added == 1 && hist_get() == 3);
    for (int again = 0; again < 2; again++)
    {
        assert(sl_hr_begin(&l, HIST, songs, 200, SL_HIST_FIRST + 990000) && l.first == SL_HIST_FIRST + 900000);
        sl_hr_play(&l, "Artist", "Song 3", "Album", SL_HIST_FIRST + 5000, 0);
        sl_hr_play(&l, "Artist", "Song 5", "Album", SL_HIST_FIRST + 1000, 0);
        assert(sl_hr_found(&l) == !again && sl_hr_write(&l, HIST, NULL) == !again && hist_get() == 4);
        sl_hr_end(&l);
    }
    struct sl_play *kept;
    int n_kept;
    assert(sl_hr_read(HIST ".before", &kept, &n_kept) && n_kept == 2 && !memcmp(kept, own, sizeof own));
    free(kept);
    /* erased and begun again: the old copy bounds nothing, and the new history's takes its place */
    own[0] = (struct sl_play){ SL_HIST_FIRST + 950000, 1009, 5000 };
    hist_put(own, 1, "");
    assert(sl_hr_begin(&l, HIST, songs, 200, SL_HIST_FIRST + 990000) && l.first == SL_HIST_FIRST + 950000);
    sl_hr_play(&l, "Artist", "Song 3", "Album", SL_HIST_FIRST + 5000, 0);
    assert(sl_hr_found(&l) == 1 && sl_hr_write(&l, HIST, NULL) == 1);
    sl_hr_end(&l);
    assert(sl_hr_read(HIST ".before", &kept, &n_kept) && n_kept == 1 && kept[0].path_hash == 1009);
    free(kept);
    /* the copy can't be kept (a folder is in its place): nothing is added, the history stays */
    unlink(HIST ".before");
    hist_put(own, 1, "");
    assert(!system("mkdir -p " HIST ".before/x"));
    r = sl_hr_recover(LOG, HIST, songs, 200, SL_HIST_FIRST + 990000);
    assert(r.failed && !r.added && hist_get() == 1 && access(HIST ".recover", F_OK));
    assert(!system("rm -r " HIST ".before"));
    /* a history of no bytes (the power went as it was made) holds nothing up */
    fclose(fopen(HIST, "wb"));
    r = sl_hr_recover(LOG, HIST, songs, 200, SL_HIST_FIRST + 990000);
    assert(!r.failed && r.added == 1 && hist_get() == 1);

    services();

    puts("PASS: lost plays: 5000 back from .scrobbler.log beside 12 kept, a second run adds nothing, bad lines and local times refused, a damaged "
         "history left alone; a look writes nothing, a song played meanwhile stays; the history from before is kept, and a second place fills the gaps; Last.fm's and ListenBrainz's answers read in any slices");
    return 0;
}
