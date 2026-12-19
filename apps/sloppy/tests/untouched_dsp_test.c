/* Untouched on the Mac: the real DSP (lib/rbcodec/dsp/dsp_core.c, input, output, PGA, EQ, channel
 * stage, resampler) with every effect on, held back by dsp_set_untouched(). Stages not built here
 * are empty entries the hold skips by id all the same. Run by run-untouched-test.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "platform.h"
#include "dsp_core.h"
#include "dsp_proc_entry.h"
#include "dsp_misc.h"
#include "eq.h"
#include "pga.h"
#include "channel_mode.h"
#include "sound.h"
#include "fixedpoint.h"

/* ---- what the DSP calls that is not built here */
int find_first_set_bit(uint32_t v) { return v ? __builtin_ctz(v) : 32; }
volatile long current_tick;
void yield(void) {}
/* lib/rbcodec/metadata/replaygain.c's, as it is there */
#define FP_BITS (12)
#define FP_ONE (1 << FP_BITS)
#define FP_MIN (-48 * FP_ONE)
#define FP_MAX (17 * FP_ONE)
long get_replaygain_int(long int_gain)
{
    long gain = int_gain * FP_ONE / 100;
    gain = gain < FP_MIN ? FP_MIN : gain > FP_MAX ? FP_MAX : gain;
    return fp_factor(gain, FP_BITS) << (24 - FP_BITS);
}
static intptr_t empty_configure(struct dsp_proc_entry *this, struct dsp_config *dsp, unsigned int setting, intptr_t value)
{
    (void)this; (void)dsp; (void)setting; (void)value;
    return 0;
}
#ifdef HAVE_PITCHCONTROL
void dsp_timestretch_init(struct dsp_config *dsp, unsigned int dsp_id) { (void)dsp; (void)dsp_id; }
void tdspeed_move(int i, void *current, void *new) { (void)i; (void)current; (void)new; }
DSP_PROC_DB_ENTRY(TIMESTRETCH, empty_configure)
#endif
DSP_PROC_DB_ENTRY(CROSSFEED, empty_configure)
DSP_PROC_DB_ENTRY(CONVOLVER, empty_configure)
#ifdef HAVE_SW_TONE_CONTROLS
DSP_PROC_DB_ENTRY(TONE_CONTROLS, empty_configure)
#endif
DSP_PROC_DB_ENTRY(PBE, empty_configure)
DSP_PROC_DB_ENTRY(AFR, empty_configure)
DSP_PROC_DB_ENTRY(SURROUND, empty_configure)
DSP_PROC_DB_ENTRY(COMPRESSOR, empty_configure)

/* ---- the test */
#define N 4096
static int fails;
static void check(bool ok, const char *what)
{
    printf("%s: untouched: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) fails++;
}
static uint64_t rng = 0x9e3779b97f4a7c15ull;
static int32_t rnd(int bits)                /* a full-scale signed sample of that many bits */
{
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (int32_t)((int64_t)rng >> (64 - bits));
}
/* all of src through the DSP; returns the frames that came out */
static int run(struct dsp_config *dsp, const void *in, int frames, int16_t *out, int cap)
{
    struct dsp_buffer src, dst;
    memset(&src, 0, sizeof src);
    memset(&dst, 0, sizeof dst);
    src.remcount = frames; src.pin[0] = src.pin[1] = in; src.proc_mask = 0;
    dst.remcount = 0; dst.p16out = out; dst.bufcount = cap;
    for (int guard = 0; guard < 100000; guard++)
    {
        int s0 = src.remcount, d0 = dst.remcount;
        dsp_process(dsp, &src, &dst, false);
        if (src.remcount == s0 && dst.remcount == d0) break;
    }
    return dst.remcount;
}
static void input(struct dsp_config *dsp, int rate, int depth)
{
    dsp_configure(dsp, DSP_SET_FREQUENCY, rate);
    dsp_configure(dsp, DSP_SET_SAMPLE_DEPTH, depth);
    dsp_configure(dsp, DSP_SET_STEREO_MODE, STEREO_INTERLEAVED);
}
/* every effect on, as a listener might have them */
static void effects_on(struct dsp_config *dsp)
{
    dsp_eq_enable(true);
    for (int b = 0; b < EQ_NUM_BANDS; b++)
    {
        struct eq_band_setting s = { 1000, 10, b == 3 ? 60 : 0, 0 };   /* +6 dB at 1 kHz */
        dsp_set_eq_coefs(b, &s);
    }
    struct replaygain_settings rs = { false, REPLAYGAIN_TRACK, 0 };
    dsp_replaygain_set_settings(&rs);
    struct dsp_replay_gains g = { get_replaygain_int(-300), 0, 0, 0 };   /* -3 dB */
    dsp_configure(dsp, REPLAYGAIN_SET_GAINS, (intptr_t)&g);
    channel_mode_set_config(SOUND_CHAN_MONO);
    channel_mode_set_swap(1);
    dsp_dither_enable(true);
}

static int16_t in16[2 * N], out[2 * N + 4096], ref[2 * N + 4096];
static int32_t in24[2 * N];

int main(void)
{
    dsp_init();
    struct dsp_config *dsp = dsp_get_config(CODEC_IDX_AUDIO);
    dsp_set_all_output_frequency(44100);
    input(dsp, 44100, 16);
    for (int i = 0; i < 2 * N; i++)          /* a sweep, left and right apart, near full scale */
        in16[i] = (int16_t)((i & 1 ? -1 : 1) * (int)(30000.0 * ((i / 2) % 97) / 97.0) + (rnd(16) >> 6));
    effects_on(dsp);
    dsp_configure(dsp, DSP_FLUSH, 0);

    /* (a) and (b): held, 16-bit comes out as it went in; let go, it does not */
    dsp_set_untouched(true);
    int n = run(dsp, in16, N, out, N + 2048);
    check(n == N && !memcmp(out, in16, sizeof in16), "16-bit stereo with EQ +6 dB, ReplayGain -3 dB, mono, swap and dither on comes out bit for bit");
    dsp_set_untouched(false);
    n = run(dsp, in16, N, out, N + 2048);
    int diff = 0;
    for (int i = 0; i < 2 * N; i++) diff += out[i] != in16[i];
    check(n == N && diff > N, "let go, the same input comes out changed: the stages really run");
    int same_lr = 0;
    for (int i = 0; i < N; i++) same_lr += abs(out[2 * i] - out[2 * i + 1]) <= 2;
    check(same_lr > N * 9 / 10, "let go, mono is heard again (left and right the same)");

    /* (c) 24-bit: rounded to the nearest 16-bit value, no dither noise */
    input(dsp, 44100, 23);                  /* a codec's 24-bit: 23 fraction bits, as flac.c gives them */
    for (int i = 0; i < 2 * N; i++) in24[i] = rnd(24);
    dsp_set_untouched(true);
    n = run(dsp, in24, N, out, N + 2048);
    int bad = 0;
    for (int i = 0; i < 2 * N; i++)
    {
        int32_t want = (in24[i] + 128) >> 8;
        if (want > 32767) want = 32767;
        bad += out[i] != want;
    }
    check(n == N && !bad, "24-bit is rounded to the nearest 16-bit value, without dither");
    dsp_set_untouched(false);
    channel_mode_set_config(SOUND_CHAN_STEREO); channel_mode_set_swap(0);
    dsp_eq_enable(false);
    struct replaygain_settings off = { false, REPLAYGAIN_OFF, 0 };
    dsp_replaygain_set_settings(&off);
    dsp_configure(dsp, DSP_FLUSH, 0);
    n = run(dsp, in24, N, out, N + 2048);
    bad = 0;
    for (int i = 0; i < 2 * N; i++) bad += out[i] != ((in24[i] + 128) >> 8);
    check(n == N && bad > N / 4, "with nothing else on, dither alone still changes 24-bit (so the hold is what stops it)");
    effects_on(dsp);

    /* (d) let go mid-song: no tail from before the hold; the first block is a flushed DSP's */
    input(dsp, 44100, 16);
    run(dsp, in16, N, out, N + 2048);        /* the EQ's history, the dither's */
    dsp_set_untouched(true);
    run(dsp, in16 + N, N / 2, out, N + 2048);
    dsp_set_untouched(false);
    n = run(dsp, in16, N, out, N + 2048);
    dsp_configure(dsp, DSP_FLUSH, 0);
    int m = run(dsp, in16, N, ref, N + 2048);
    check(n == N && m == N && !memcmp(out, ref, sizeof in16), "let go mid-song, the held stages start clean: the same as a flushed DSP");
    run(dsp, in16 + N, N / 2, out, N + 2048);   /* and without the flush, the history would show */
    m = run(dsp, in16, N, out, N + 2048);
    check(memcmp(out, ref, sizeof in16) != 0, "without a flush the history shows (so the check above means something)");

    /* (e) the resampler still runs above 192 kHz */
    dsp_set_all_output_frequency(192000);
    input(dsp, 352800, 16);
    dsp_configure(dsp, DSP_FLUSH, 0);
    dsp_set_untouched(true);
    n = run(dsp, in16, N, out, N + 2048);
    int want = (int)((int64_t)N * 192000 / 352800);
    check(n >= want - 4 && n <= want + 4, "352.8 kHz is still resampled to 192 kHz while held");
    dsp_set_untouched(false);

    printf(fails ? "FAIL: untouched: %d checks failed\n" : "PASS: untouched: all checks\n", fails);
    return fails != 0;
}
