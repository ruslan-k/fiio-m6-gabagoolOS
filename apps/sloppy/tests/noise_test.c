#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../sloppy_noise_dsp.h"

struct stats {
    double rms_l, rms_r;
    double mean_l, mean_r;
    double corr_lr;
    double hf_ratio;   /* mean((x[n]-x[n-1])^2) / mean(x[n]^2): 2.0 for pure white, drops as spectrum gets darker */
    int peak;
};

static struct stats measure(struct nw_dsp *d, const struct nw_cfg *c, uint32_t fs)
{
    nw_dsp_start(d, fs, c);
    /* Warm up past 220 ms fade-in + deep filter settling (~0.75 s) */
    int16_t buf[1024 * 2];
    size_t warm = (fs * 3 / 4) / 1024 + 2;
    for (size_t k = 0; k < warm; k++) nw_dsp_render(d, buf, 1024);

    double sum_l = 0, sum_r = 0, sq_l = 0, sq_r = 0, prod = 0, diff_sq = 0;
    int16_t prev_l = 0;
    int peak = 0;
    const size_t blocks = 112;   /* ~2.6 s at 44.1 kHz */
    const double total = (double)(blocks * 1024);

    for (size_t k = 0; k < blocks; k++)
    {
        nw_dsp_render(d, buf, 1024);
        for (size_t i = 0; i < 1024; i++)
        {
            int16_t l = buf[i * 2], r = buf[i * 2 + 1];
            int al = abs(l), ar = abs(r);
            if (al > peak) peak = al;
            if (ar > peak) peak = ar;
            sum_l += l; sum_r += r;
            sq_l += (double)l * l;
            sq_r += (double)r * r;
            prod += (double)l * r;
            if (k > 0 || i > 0)
            {
                double dl = (double)l - (double)prev_l;
                diff_sq += dl * dl;
            }
            prev_l = l;
        }
    }
    struct stats s;
    s.mean_l = sum_l / total;
    s.mean_r = sum_r / total;
    s.rms_l = sqrt(sq_l / total);
    s.rms_r = sqrt(sq_r / total);
    s.corr_lr = prod / sqrt(sq_l * sq_r + 1.0);
    s.hf_ratio = diff_sq / (sq_l + 1.0);
    s.peak = peak;
    return s;
}

int main(void)
{
    /* 1. Config serialization round-trip, legacy backward compatibility, and robustness */
    struct nw_cfg c, c2;
    nw_cfg_defaults(&c);
    assert(!nw_cfg_all_zero(&c));
    assert(c.ch[NW_CH_PINK] == 55 && c.ch[NW_CH_BROWN] == 30);

    c.ch[NW_CH_WHITE] = 17; c.ch[NW_CH_GREY] = 29; c.ch[NW_CH_PINK] = 83;
    c.ch[NW_CH_GREEN] = 41; c.ch[NW_CH_BROWN] = 44; c.ch[NW_CH_RED] = 91; c.ch[NW_CH_BLACK] = 77;
    c.tone = 62; c.master = 80; c.timer = 3;
    char txt[256];
    int n = nw_cfg_format(txt, sizeof txt, &c);
    assert(n > 0);
    assert(nw_cfg_parse(txt, n, &c2));
    assert(memcmp(&c, &c2, sizeof c) == 0);

    /* Legacy 4-channel config still parses cleanly without leaking default Pink/Brown */
    const char *legacy = "SLN1\nwhite=0\npink=10\nbrown=55\nred=75\ntone=55\nmaster=75\ntimer=2\n";
    assert(nw_cfg_parse(legacy, (int)strlen(legacy), &c2));
    assert(c2.ch[NW_CH_PINK] == 10 && c2.ch[NW_CH_BROWN] == 55 && c2.ch[NW_CH_RED] == 75);
    assert(c2.ch[NW_CH_GREY] == 0 && c2.ch[NW_CH_GREEN] == 0 && c2.ch[NW_CH_BLACK] == 0);
    assert(c2.timer == 2);

    size_t small_cap = 8;
    volatile size_t *scp = &small_cap;
    assert(nw_cfg_format(txt, *scp, &c) < 0);   /* tiny buffer refused */
    assert(!nw_cfg_parse("BAD\nwhite=50\n", 13, &c2));
    assert(nw_cfg_parse("SLN1\nwhite=999\nblack=-5\ntimer=99\n", 34, &c2));
    assert(c2.ch[NW_CH_WHITE] == 100 && c2.ch[NW_CH_BLACK] == 0 && c2.timer == NW_TIMER_CHOICES - 1);
    assert(nw_timer_mins[NW_TIMER_CHOICES - 1] == 720 && nw_timer_mins[4] == 60 && nw_timer_mins[5] == 120);

    /* Preset matching */
    nw_cfg_defaults(&c);
    for (int i = 0; i < NW_CH_N; i++) c.ch[i] = nw_presets[2].ch[i];
    c.tone = nw_presets[2].tone;
    assert(nw_cfg_match_preset(&c) == 2 && c.ch[NW_CH_BLACK] == 75);

    /* 2. All 7 channels: loudness balance, near-zero DC, decorrelated stereo, spectral order */
    struct nw_dsp d;
    struct stats st[NW_CH_N];
    const char *names[NW_CH_N] = { "White", "Grey", "Pink", "Green", "Brown", "Red", "Black" };
    for (int ch = 0; ch < NW_CH_N; ch++)
    {
        nw_cfg_defaults(&c);
        memset(c.ch, 0, sizeof c.ch);
        c.ch[ch] = 100;
        c.tone = 100;
        c.master = 100;
        st[ch] = measure(&d, &c, 44100);
        printf("  %-5s: rms L=%.0f R=%.0f  mean=%.1f  corr=%.4f  hf=%.6f  peak=%d\n",
               names[ch], st[ch].rms_l, st[ch].rms_r, st[ch].mean_l,
               st[ch].corr_lr, st[ch].hf_ratio, st[ch].peak);
        double max_rms = (ch == NW_CH_BLACK) ? 16000.0 : 11000.0;
        assert(st[ch].rms_l > 2500.0 && st[ch].rms_l < max_rms);
        assert(st[ch].rms_r > 2500.0 && st[ch].rms_r < max_rms);
        if (ch == NW_CH_BLACK)
            assert(st[ch].rms_l > 9500.0 && st[ch].rms_r > 9500.0);   /* strong audible sub-bass loudness */
        assert(fabs(st[ch].mean_l) < 400.0 && fabs(st[ch].mean_r) < 400.0);
        assert(fabs(st[ch].corr_lr) < 0.25);
        assert(st[ch].peak <= 32767);
    }
    /* Strict spectral darkening along the classic ladder + Black even deeper than Red! */
    assert(st[NW_CH_WHITE].hf_ratio > 1.8);
    assert(st[NW_CH_GREY].hf_ratio < st[NW_CH_WHITE].hf_ratio * 0.55);    /* Grey has big bass weight */
    assert(st[NW_CH_PINK].hf_ratio < st[NW_CH_WHITE].hf_ratio * 0.65);
    assert(st[NW_CH_GREEN].hf_ratio < st[NW_CH_PINK].hf_ratio * 0.15);    /* Green rolls off above ~720 Hz */
    assert(st[NW_CH_BROWN].hf_ratio < st[NW_CH_PINK].hf_ratio * 0.25);
    assert(st[NW_CH_RED].hf_ratio < st[NW_CH_BROWN].hf_ratio * 0.35);
    assert(st[NW_CH_BLACK].hf_ratio < st[NW_CH_RED].hf_ratio * 0.35);     /* Black is ~3.7x deeper than Red (~34 Hz centroid) */

    /* 3. Tone filter clearly darkens white noise without blowing up */
    nw_cfg_defaults(&c);
    memset(c.ch, 0, sizeof c.ch);
    c.ch[NW_CH_WHITE] = 100;
    c.master = 100;
    c.tone = 0;
    struct stats dark_w = measure(&d, &c, 44100);
    printf("  White(tone=0): rms=%.0f hf=%.5f\n", dark_w.rms_l, dark_w.hf_ratio);
    assert(dark_w.hf_ratio < 0.12 && dark_w.rms_l > 200.0);

    /* 4. All 7 channels maxed + Master 100% stays strictly bounded (soft limiter) */
    nw_cfg_defaults(&c);
    for (int i = 0; i < NW_CH_N; i++) c.ch[i] = 100;
    c.tone = 100; c.master = 100;
    struct stats full = measure(&d, &c, 48000);
    printf("  Full 7-ch mix (48k): rms=%.0f peak=%d\n", full.rms_l, full.peak);
    assert(full.rms_l > 8000.0 && full.peak <= 32767);

    /* 5. High-rate stability (192 kHz) including Black + Green + Grey */
    nw_cfg_defaults(&c);
    memset(c.ch, 0, sizeof c.ch);
    c.ch[NW_CH_GREY] = 70; c.ch[NW_CH_GREEN] = 70; c.ch[NW_CH_BLACK] = 90;
    c.tone = 80; c.master = 100;
    struct stats hi = measure(&d, &c, 192000);
    printf("  192k Grey+Green+Black: rms=%.0f peak=%d\n", hi.rms_l, hi.peak);
    assert(hi.rms_l > 2500.0 && hi.peak <= 32767);

    /* 6. Clickless start (first sample near 0) and smooth fade-out to exact 0 */
    nw_cfg_defaults(&c);
    memset(c.ch, 0, sizeof c.ch);
    c.ch[NW_CH_BLACK] = 100; c.ch[NW_CH_WHITE] = 50; c.master = 100; c.tone = 100;
    nw_dsp_start(&d, 44100, &c);
    int16_t buf[1024 * 2];
    nw_dsp_render(&d, buf, 1024);
    assert(abs(buf[0]) < 16 && abs(buf[1]) < 16);   /* clickless fade-in start */
    for (int k = 0; k < 20; k++) nw_dsp_render(&d, buf, 1024);
    nw_dsp_fade(&d, false, 100);   /* 100 ms fade-out */
    for (int k = 0; k < 10; k++) nw_dsp_render(&d, buf, 1024);
    for (int i = 0; i < 1024 * 2; i++) assert(buf[i] == 0);   /* reached exact silence */

    puts("noise-test: ok (7 colors, config, spectrum, loudness, stereo, tone, limiter, 192k, fades)");
    return 0;
}
