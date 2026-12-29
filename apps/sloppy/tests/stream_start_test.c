/* When a song that still comes down may start (sloppy_stream.c), by a clock of
 * the test's own: run-stream-start-test.sh */
#include <time.h>
static long long clock_ms = 1000000;
static int test_clock(clockid_t c, struct timespec *t)
{
    (void)c;
    t->tv_sec = clock_ms / 1000;
    t->tv_nsec = clock_ms % 1000 * 1000000;
    return 0;
}
#define clock_gettime test_clock
#include "../sloppy_stream.c"
#include <stdio.h>

static int bad;
static void check(bool ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "BAD ", what);
    bad += !ok;
}
/* a song of 10 s and 1.5 MB: the ms its server thinks, then bytes a second.
 * The ms from the first byte to its start */
static long long start(int thinks, long rate)
{
    struct sl_stream_words w = { "a", "b", "c" };
    int id = sl_stream_begin("/song.flac", "/song.part", "/song.part", 1500000, 1500000, 10000, &w);
    st_get(id)->head = 0;                    /* as if its tags were read: there is no file here */
    clock_ms += thinks;
    long long t0 = clock_ms, have = 8192;
    for (; have < 1500000; have += rate / 20, clock_ms += 50)
    {
        sl_stream_have(id, have);
        if (sl_stream_ready(id)) break;
    }
    long long t = clock_ms - t0;
    sl_stream_end(id, false);
    return t;
}
int main(void)
{
    long long quick = start(0, 600000), late = start(8000, 600000), slow = start(0, 100000), both = start(8000, 100000);
    printf("  started after %lld, %lld, %lld, %lld ms\n", quick, late, slow, both);
    check(quick < 1000, "a quick link: two seconds of the song, then it plays");
    check(late == quick, "a server that thinks first is no slow link");
    check(slow > 3 * quick, "a slow link: enough that it plays through");
    check(both == slow, "and so after it has thought");
    printf("stream start test: %d bad\n", bad);
    return bad != 0;
}
