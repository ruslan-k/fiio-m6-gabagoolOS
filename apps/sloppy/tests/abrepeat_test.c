/* Rockbox's A-B repeat (apps/abrepeat.c) with the R1's config as Now Playing's seek bar uses
 * it, and playback.c's hooks cut out as they are: the codec turns back to A once it has decoded
 * B, so playback runs from B into A with no seek or gap. Run by run-abrepeat-test.sh. */
#include <stdio.h>
#include <stdlib.h>
#include "config.h"
#include "abrepeat.c"

#if !defined(AB_REPEAT_ENABLE)
#error "the R1's config has no AB_REPEAT_ENABLE"
#endif

struct user_settings global_settings;
static int t_status = AUDIO_STATUS_PLAY, t_seeks;
static long t_seek_to = -1;
int audio_status(void) { return t_status; }
void audio_ff_rewind(long ms) { t_seeks++; t_seek_to = ms; }

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (%d %d %d %ld)\n", __LINE__, #c, tp.backs, tp.bad, tp.restarts, tp.hi); fails++; } } while (0)

/* what playback.c's hooks reach: the two positions, the audio queue */
#include <string.h>
#include <sys/types.h>
#include "audio_thread.h"
#include "codec_thread.h"
enum { PLAYING_ID3, CODEC_ID3 };
static struct mp3entry t_id3[2];
static struct mp3entry *id3_get(int i) { return &t_id3[i]; }
static unsigned int position_key = 1;
static int t_completes;
void audio_queue_post(long id, intptr_t data) { (void)data; if (id == Q_AUDIO_CODEC_COMPLETE) t_completes++; }
#define LOGFQUEUE(...)
#include PB_HOOKS

/* The codec decoding into a PCM buffer lead ms deep while it plays, for ms of play from c in a
 * song len ms long, taking playback.c's turns before each frame as get_command does and
 * repeating at the end (REPEAT_AB). Counts each jump back to A in what is played. */
#define T_FRAME 26
static long t_turn = -1;
void codec_ab_turn(unsigned long time) { t_turn = time; }
static struct { int backs, bad, restarts; long hi; } tp;
static void t_decode(long c, long len, long ms, long lead)
{
    static long buf[512];
    int n = 0, r = 0, w = 0;
    long played, last = -1, b = ab_B_marker ? (long)ab_B_marker : len;
    memset(&tp, 0, sizeof tp);
    t_seeks = 0; t_completes = 0; t_turn = -1;
    id3_get(CODEC_ID3)->elapsed = c;
    for (played = 0; played < ms; played += T_FRAME)
    {
        while (n * T_FRAME < lead)
        {
            if (t_turn >= 0)                           /* the codec seeks on its own */
            {
                c = t_turn; t_turn = -1;
                audio_codec_update_elapsed(c);
            }
            if (c >= len)                              /* the end: the song again */
            {
                struct mp3entry next;
                memset(&next, 0, sizeof next);
                strcpy(next.path, t_id3[PLAYING_ID3].path);
                audio_codec_complete(0);
                ab_start_at_A_marker(&next);
                c = next.elapsed;
                id3_get(CODEC_ID3)->elapsed = c;
                tp.restarts++;
                continue;
            }
            buf[w] = c; w = (w + 1) % 512; n++;
            c += T_FRAME;
            audio_codec_update_elapsed(c);
        }
        long p = buf[r]; r = (r + 1) % 512; n--;
        audio_pcmbuf_position_callback(p, 0, position_key);   /* what is played */
        if (last >= 0 && p != last + T_FRAME)
        {
            if (p == (long)ab_A_marker && last < b && last + T_FRAME >= (b < len ? b : len))
                tp.backs++;
            else
                tp.bad++;
        }
        if (p > tp.hi) tp.hi = p;
        last = p;
    }
}

int main(void)
{
    unsigned a, b;
    CHECK(REPEAT_AB == NUM_REPEAT_MODES - 1 && REPEAT_AB > REPEAT_SHUFFLE);   /* "ab", the setting's fifth value */
    global_settings.repeat_mode = REPEAT_AB;
    CHECK(ab_repeat_mode_enabled());

    ab_set_A_marker(10000);
    CHECK(ab_get_A_marker(&a) && a == 9800);
    CHECK(!ab_get_B_marker(&b));
    ab_set_B_marker(20000);
    CHECK(ab_get_B_marker(&b) && b == 19800);
    CHECK(ab_get_A_marker(&a) && a == 9800);

    /* just past B, playing: back to A, once */
    ab_position_report(19800 + 50);
    CHECK(t_seeks == 1 && t_seek_to == 9800);
    /* paused at the same place: nothing */
    t_status = AUDIO_STATUS_PLAY | AUDIO_STATUS_PAUSE;
    ab_position_report(19800 + 50);
    CHECK(t_seeks == 1);
    /* playing, but well past B (a drag-seek beyond it): nothing */
    t_status = AUDIO_STATUS_PLAY;
    ab_position_report(19800 + 500);
    CHECK(t_seeks == 1);
    /* before B: nothing */
    ab_position_report(15000);
    CHECK(t_seeks == 1);
    /* another repeat mode: nothing, even right at B */
    global_settings.repeat_mode = REPEAT_ALL;
    ab_position_report(19800 + 50);
    CHECK(t_seeks == 1);
    global_settings.repeat_mode = REPEAT_AB;

    /* with both set, the song's end leaves it to the playlist (the same song again) */
    ab_end_of_track_report();
    CHECK(t_seeks == 1);
    /* only A: the end goes back to A */
    ab_reset_markers();
    CHECK(!ab_get_A_marker(&a) && !ab_get_B_marker(&b));
    ab_set_A_marker(30000);
    ab_end_of_track_report();
    CHECK(t_seeks == 2 && t_seek_to == 29800);

    /* out of order: an A past B clears B, a B before A clears A */
    ab_reset_markers();
    ab_set_A_marker(10000);
    ab_set_B_marker(20000);
    ab_set_A_marker(25000);
    CHECK(ab_get_A_marker(&a) && a == 24800 && !ab_get_B_marker(&b));
    ab_set_B_marker(5000);
    CHECK(ab_get_B_marker(&b) && b == 4800 && !ab_get_A_marker(&a));

    /* under the allowance: the very start, which reads as no marker */
    ab_reset_markers();
    ab_set_A_marker(150);
    CHECK(!ab_get_A_marker(&a) && a == 0);

    ab_reset_markers();
    CHECK(!ab_get_A_marker(&a) && !ab_get_B_marker(&b));

    /* playback.c: the codec turns back to A itself when it has decoded B,
       with nothing flushed, so what is played runs from B straight into A:
       a loop of 1:00 to 1:20 with the buffer 3 s deep, a minute of it */
    {
        unsigned long was;
        strcpy(t_id3[PLAYING_ID3].path, "/Music/a.flac");
        ab_set_A_marker(60000 + 200);
        ab_set_B_marker(80000 + 200);
        t_decode(60000, 240000, 61000, 3000);
        CHECK(tp.backs == 3 && tp.bad == 0 && tp.hi < 80000 && tp.hi >= 80000 - T_FRAME);
        CHECK(t_seeks == 0 && t_completes == 0 && tp.restarts == 0);
        /* the shortest loop, a second: each pass plays its second */
        ab_reset_markers();
        ab_set_A_marker(60000 + 200);
        ab_set_B_marker(61000 + 200);
        t_decode(60000, 240000, 10000, 3000);
        CHECK(tp.backs >= 9 && tp.backs <= 10 && tp.bad == 0 && tp.hi < 61000 && t_seeks == 0);
        /* B a second before the end of a 2:00 song, where the codec is
           done with the song seconds before B is played: B all the same */
        ab_reset_markers();
        ab_set_A_marker(100000 + 200);
        ab_set_B_marker(119000 + 200);
        t_decode(100000, 120000, 60000, 3000);
        CHECK(tp.backs == 3 && tp.bad == 0 && tp.hi < 119000 && t_seeks == 0 && t_completes == 0);
        /* B at the very end, or past it (held as the song ended, or a
           length read a little short): the end plays out and the song comes
           round from A, three passes of 20 s in a minute and a second */
        ab_reset_markers();
        ab_set_A_marker(100000 + 200);
        ab_set_B_marker(120000 + 200);
        t_decode(100000, 120000, 61000, 3000);
        CHECK(tp.backs == 3 && tp.bad == 0 && t_seeks == 0);
        ab_reset_markers();
        ab_set_A_marker(100000 + 200);
        ab_set_B_marker(120000 + 150 + 200);
        t_decode(100000, 120000, 61000, 3000);
        CHECK(tp.backs == 3 && tp.bad == 0 && t_seeks == 0 && tp.restarts >= 3);

        /* a seek a second or more past B plays on, as upstream's window let
           it; a frame across B turns; nothing turns in another mode, or
           with only A */
        ab_reset_markers();
        ab_set_A_marker(60000 + 200);
        ab_set_B_marker(80000 + 200);
        t_turn = -1;
        id3_get(CODEC_ID3)->elapsed = 79000;
        audio_codec_update_elapsed(81500);
        CHECK(t_turn < 0);
        audio_codec_update_elapsed(90000);
        CHECK(t_turn < 0);
        id3_get(CODEC_ID3)->elapsed = 80000 - 10;
        audio_codec_update_elapsed(80000 + 16);
        CHECK(t_turn == 60000);
        t_turn = -1;
        global_settings.repeat_mode = REPEAT_ALL;
        id3_get(CODEC_ID3)->elapsed = 80000 - 10;
        audio_codec_update_elapsed(80000 + 16);
        CHECK(t_turn < 0);
        global_settings.repeat_mode = REPEAT_AB;
        ab_reset_markers();
        ab_set_A_marker(60000 + 200);
        id3_get(CODEC_ID3)->elapsed = 80000 - 10;
        audio_codec_update_elapsed(80000 + 16);
        CHECK(t_turn < 0);
        /* and what is played never seeks, however it lines up with B */
        ab_set_B_marker(80000 + 200);
        t_id3[PLAYING_ID3].elapsed = 80000 + 20;
        id3_get(CODEC_ID3)->elapsed = 83000;
        t_seeks = 0;
        audio_codec_update_elapsed(83000 + 26);
        CHECK(t_seeks == 0);

        /* only A, at 1:00 of a 2:00 song: the codec finishing it 3 s early
           goes nowhere, the end plays out and it goes on from A, no gap */
        struct mp3entry next;
        ab_reset_markers();
        ab_set_A_marker(60000 + 200);
        t_decode(110000, 120000, 20000, 3000);
        CHECK(tp.backs == 1 && tp.bad == 0 && t_seeks == 0 && t_completes == 1);
        was = t_id3[PLAYING_ID3].elapsed;
        CHECK(was >= 60000 && was < 120000);
        /* another song, or another repeat mode: from its start */
        memset(&next, 0, sizeof next);
        strcpy(next.path, "/Music/b.flac");
        ab_start_at_A_marker(&next);
        CHECK(next.elapsed == 0 && !next.skip_resume_adjustments);
        strcpy(next.path, "/Music/a.flac");
        global_settings.repeat_mode = REPEAT_ALL;
        ab_start_at_A_marker(&next);
        CHECK(next.elapsed == 0);
        global_settings.repeat_mode = REPEAT_AB;
        ab_start_at_A_marker(&next);
        CHECK(next.elapsed == 60000 && next.offset == 0 && next.skip_resume_adjustments);
        ab_reset_markers();
    }
    if (fails) { fprintf(stderr, "abrepeat: %d failed\n", fails); return 1; }
    printf("abrepeat: PASS\n");
    return 0;
}
