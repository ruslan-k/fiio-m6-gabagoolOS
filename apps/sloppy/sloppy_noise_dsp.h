/* Noise Wall real-time procedural stereo noise synthesizer & config codec.
 * Pure C fixed-point per-sample synthesis (zero allocations, zero floats in the
 * inner loop) across 7 colored noise channels: White, Grey, Pink, Green, Brown,
 * Red, and Black (-12 dB/oct sub-bass cabin rumble). Unused channels at 0% are
 * skipped completely so CPU stays minimal on a single core while screen is off.
 * Kept standalone so it has its own host unit test. */
#ifndef SLOPPY_NOISE_DSP_H
#define SLOPPY_NOISE_DSP_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Ordered spectrally from brightest/broadest down to deepest sub-bass */
enum {
    NW_CH_WHITE = 0,   /* 0 dB/oct flat broadband */
    NW_CH_GREY,        /* Psychoacoustically flat (inverse equal-loudness: warm bass, scooped 2-5 kHz) */
    NW_CH_PINK,        /* -3 dB/oct (1/f, Paul Kellet 7-pole) */
    NW_CH_GREEN,       /* Mid-low nature band (~350-500 Hz warm center, smooth roll-off) */
    NW_CH_BROWN,       /* -6 dB/oct (1/f^2, warm waterfall rumble) */
    NW_CH_RED,         /* -6 -> -12 dB/oct (~260 Hz LPF, deep velvet sleep warmth) */
    NW_CH_BLACK,       /* -12 -> -18 dB/oct (25-110 Hz ultra-deep airplane-cabin sub-rumble) */
    NW_CH_N
};

#define NW_TIMER_CHOICES 16
static const int nw_timer_mins[NW_TIMER_CHOICES] = {
    0, 15, 30, 45, 60, 120, 180, 240, 300, 360, 420, 480, 540, 600, 660, 720
};

struct nw_cfg {
    uint8_t ch[NW_CH_N];   /* 0..100 per channel */
    uint8_t tone;          /* 0..100: 0 = dark (~350 Hz LPF), 100 = open */
    uint8_t master;        /* 0..100 output level */
    uint8_t timer;         /* 0..NW_TIMER_CHOICES-1 */
};

struct nw_preset {
    const char *name;
    uint8_t ch[NW_CH_N];   /* { White, Grey, Pink, Green, Brown, Red, Black } */
    uint8_t tone;
};

#define NW_PRESET_N 4
static const struct nw_preset nw_presets[NW_PRESET_N] = {
    { "Focus", {  0, 15, 50, 30,  0,  0,  0 }, 85 },
    { "Relax", {  0,  0, 20, 40, 50,  0, 25 }, 75 },
    { "Sleep", {  0,  0,  0,  0, 35, 50, 75 }, 60 },
    { "Mask",  { 40, 50, 35,  0, 15,  0,  0 }, 90 },
};

static inline void nw_cfg_defaults(struct nw_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->ch[NW_CH_PINK]  = 55;
    c->ch[NW_CH_BROWN] = 30;
    c->tone   = 85;
    c->master = 75;
    c->timer  = 0;
}

static inline uint8_t nw_clamp_u8(long v, int lo, int hi)
{
    if (v < lo) return (uint8_t)lo;
    if (v > hi) return (uint8_t)hi;
    return (uint8_t)v;
}

static inline bool nw_cfg_all_zero(const struct nw_cfg *c)
{
    for (int i = 0; i < NW_CH_N; i++)
        if (c->ch[i] > 0) return false;
    return true;
}

static inline int nw_cfg_match_preset(const struct nw_cfg *c)
{
    for (int p = 0; p < NW_PRESET_N; p++)
    {
        bool same = c->tone == nw_presets[p].tone;
        for (int i = 0; i < NW_CH_N && same; i++)
            if (c->ch[i] != nw_presets[p].ch[i]) same = false;
        if (same) return p;
    }
    return -1;
}

static inline bool nw_cfg_parse(const char *buf, int len, struct nw_cfg *out)
{
    if (!buf || len < 5 || strncmp(buf, "SLN1\n", 5) != 0)
        return false;
    nw_cfg_defaults(out);
    /* Start channels at 0 so older files without green/grey/black don't keep defaults
     * mixed in over saved settings (legacy white/pink/brown/red still restore verbatim). */
    memset(out->ch, 0, sizeof out->ch);
    bool any_ch = false;
    const char *p = buf + 5, *end = buf + len;
    while (p < end)
    {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t ll = nl ? (size_t)(nl - p) : (size_t)(end - p);
        const char *eq = memchr(p, '=', ll);
        if (eq && eq > p && eq + 1 < p + ll)
        {
            size_t kl = (size_t)(eq - p);
            char vbuf[16];
            size_t vl = (size_t)((p + ll) - (eq + 1));
            if (vl >= sizeof vbuf) vl = sizeof vbuf - 1;
            memcpy(vbuf, eq + 1, vl);
            vbuf[vl] = '\0';
            char *ve = NULL;
            long v = strtol(vbuf, &ve, 10);
            if (ve != vbuf)
            {
                if (kl == 5 && !memcmp(p, "white", 5))      { out->ch[NW_CH_WHITE] = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 4 && !memcmp(p, "grey", 4))  { out->ch[NW_CH_GREY]  = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 4 && !memcmp(p, "pink", 4))  { out->ch[NW_CH_PINK]  = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 5 && !memcmp(p, "green", 5)) { out->ch[NW_CH_GREEN] = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 5 && !memcmp(p, "brown", 5)) { out->ch[NW_CH_BROWN] = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 3 && !memcmp(p, "red", 3))   { out->ch[NW_CH_RED]   = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 5 && !memcmp(p, "black", 5)) { out->ch[NW_CH_BLACK] = nw_clamp_u8(v, 0, 100); any_ch = true; }
                else if (kl == 4 && !memcmp(p, "tone", 4))   out->tone = nw_clamp_u8(v, 0, 100);
                else if (kl == 6 && !memcmp(p, "master", 6)) out->master = nw_clamp_u8(v, 0, 100);
                else if (kl == 5 && !memcmp(p, "timer", 5))  out->timer = nw_clamp_u8(v, 0, NW_TIMER_CHOICES - 1);
            }
        }
        p = nl ? nl + 1 : end;
    }
    if (!any_ch)
    {
        out->ch[NW_CH_PINK] = 55;
        out->ch[NW_CH_BROWN] = 30;
    }
    return true;
}

static inline int nw_cfg_format(char *buf, size_t cap, const struct nw_cfg *c)
{
    int n = snprintf(buf, cap,
                     "SLN1\nwhite=%u\ngrey=%u\npink=%u\ngreen=%u\nbrown=%u\nred=%u\nblack=%u\n"
                     "tone=%u\nmaster=%u\ntimer=%u\n",
                     (unsigned)c->ch[NW_CH_WHITE], (unsigned)c->ch[NW_CH_GREY],
                     (unsigned)c->ch[NW_CH_PINK],  (unsigned)c->ch[NW_CH_GREEN],
                     (unsigned)c->ch[NW_CH_BROWN], (unsigned)c->ch[NW_CH_RED],
                     (unsigned)c->ch[NW_CH_BLACK],
                     (unsigned)c->tone, (unsigned)c->master, (unsigned)c->timer);
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

/* Smooth perceptual volume curve: 0..100 -> Q15 (0..32768).
 * Fine control near 0, natural loudness swell through mid-range. */
static inline int32_t nw_slider_gain_q15(int pct)
{
    if (pct <= 0) return 0;
    if (pct >= 100) return 32768;
    int32_t num = pct * pct * 2 + pct * 100;   /* 0..30000 */
    return (num * 32768 + 15000) / 30000;
}

struct nw_chan_state {
    uint32_t rng;
    int32_t gy_lo, gy_dc, gy_hi;          /* Grey inverse-A-weighting low/DC/air */
    int32_t p0, p1, p2, p3, p4, p5, p6;   /* Paul Kellet 7-pole pink state */
    int32_t pk_dc;                        /* Pink 12 Hz DC blocker (x16) */
    int32_t gr_hp, gr1, gr2;              /* Green mid-low band (~220-750 Hz) */
    int32_t br, br_dc;                    /* Brown leaky integrator & DC blocker (x16) */
    int32_t rd1, rd2, rd_dc;              /* Red Brownian + 260 Hz LPF + DC blocker (x16) */
    int32_t bk1, bk2, bk3, bk_dc;         /* Black 3-pole sub-rumble (25-110 Hz) + 20 Hz HPF (x16) */
    int32_t tone_y;                       /* Global 1-pole tone LPF */
};

struct nw_dsp {
    uint32_t rate;
    /* Precomputed Q15 coefficients (updated once on sample rate change) */
    int32_t gy_lo_b, gy_hi_b, gy_lo_g, gy_mid_g, gy_hi_g;
    int32_t pk_a[6];       /* Paul Kellet pole feedbacks (Q15) */
    int32_t pk_g[7];       /* Paul Kellet input gains (Q15) */
    int32_t pk_w;          /* Paul Kellet direct white term (Q15) */
    int32_t gr_hp_b, gr_lp_b, gr_g;
    int32_t br_a, br_g;    /* Brown leaky integrator pole & gain (Q15) */
    int32_t rd1_a, rd1_g;  /* Red stage-1 Brownian pole & gain (Q15) */
    int32_t rd2_b;         /* Red stage-2 260 Hz LPF 1-alpha (Q15) */
    int32_t bk1_a, bk1_g, bk2_b, bk3_b, bk_hp_b;   /* Black -12..-18 dB/oct sub-rumble */
    int32_t dc_b;          /* 12 Hz DC blocker 1-alpha (Q15) */
    uint16_t tone_b[101];  /* Tone 0..100 -> 1-alpha (Q15), 100 = 32768 bypass */
    int32_t slew_step;     /* Per-sample parameter slew step in Q15 (~35 ms) */

    /* Target controls (written atomically from UI thread, read per block on audio thread) */
    uint32_t tgt_ch[NW_CH_N];   /* 0..100 */
    uint32_t tgt_tone;          /* 0..100 */
    uint32_t tgt_master;        /* 0..100 */
    uint32_t env_tgt;           /* 0..(32768<<8) */
    uint32_t env_step;          /* Q23 envelope increment per sample */

    /* Audio-thread-only smoothed state */
    int32_t cur_ch_q15[NW_CH_N];
    int32_t cur_master_q15;
    int32_t cur_tone_b;
    int32_t env_q23;            /* 0..(32768<<8): high-res ramp for 15-30 s fades */
    struct nw_chan_state st[2]; /* Independent L and R decorrelated generators */
};

static inline uint32_t nw_xorshift32(uint32_t *s)
{
    uint32_t x = *s;
    if (!x) x = 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* Soft-knee rational limiter: 100% linear up to +-24576, smooth C1 roll-off to +-32767. */
static inline int16_t nw_soft_clip(int32_t x)
{
    int32_t ax = x < 0 ? -x : x;
    if (ax <= 24576) return (int16_t)x;
    int32_t over = ax - 24576;
    int32_t out = 24576 + (int32_t)(((int64_t)8191 * over) / ((int64_t)over + 8192));
    if (out > 32767) out = 32767;
    return (int16_t)(x < 0 ? -out : out);
}

/* Magnitude squared of a 1-pole LPF y[n] = a*y[n-1] + (1-a)*x[n] at angle w. */
static inline double nw_lp_mag2(double a, double cw)
{
    double b = 1.0 - a;
    return (b * b) / (1.0 + a * a - 2.0 * a * cw);
}

/* Magnitude squared of a 1-pole HPF y[n] = x[n] - lp(a, x[n]) at angle w. */
static inline double nw_hp_mag2(double a, double cw)
{
    return (2.0 * a * a * (1.0 - cw)) / (1.0 + a * a - 2.0 * a * cw);
}

static inline void nw_dsp_set_rate(struct nw_dsp *d, uint32_t fs)
{
    if (fs < 8000) fs = 44100;
    if (fs > 384000) fs = 384000;
    d->rate = fs;
    const double two_pi = 6.283185307179586;
    const double pi = 3.141592653589793;
    const double scale = 44100.0 / (double)fs;

    /* 12 Hz DC blocker */
    double a_dc = exp(-two_pi * 12.0 / (double)fs);
    d->dc_b = (int32_t)llround((1.0 - a_dc) * 32768.0);
    if (d->dc_b < 1) d->dc_b = 1;

    /* Grey noise: psychoacoustically equal-loudness (U-shaped inverse A-weighting:
     * lush warm bass below 160 Hz + calm scooped 2-5 kHz ear-canal band + gentle >7.5 kHz air). */
    double a_gylo = exp(-two_pi * 160.0 / (double)fs);
    double a_gyhi = exp(-two_pi * 7500.0 / (double)fs);
    d->gy_lo_b = (int32_t)llround((1.0 - a_gylo) * 32768.0);
    d->gy_hi_b = (int32_t)llround((1.0 - a_gyhi) * 32768.0);
    if (d->gy_lo_b < 1) d->gy_lo_b = 1;
    if (d->gy_hi_b < 1) d->gy_hi_b = 1;
    /* Normalize Grey low/mid/air branches to ~4900 RMS with strong warm bass (~75% energy)
     * and gentle airy highs (~20%) while scooping 1.5-5 kHz ear-canal fatigue zone. */
    double gy_lo_rms = sqrt((1.0 - a_gylo) / (1.0 + a_gylo));
    double gy_hi_rms = sqrt(2.0 * a_gyhi * a_gyhi / (1.0 + a_gyhi));
    d->gy_lo_g  = (int32_t)llround((4400.0 / (18918.0 * gy_lo_rms)) * 32768.0);
    d->gy_mid_g = (int32_t)llround((1150.0 / 18918.0) * 32768.0);
    d->gy_hi_g  = (int32_t)llround((1700.0 / (18918.0 * gy_hi_rms)) * 32768.0);

    /* Paul Kellet refined 7-stage pink filter, pole-scaled cleanly for any fs >= 44.1 kHz */
    static const double pa[6] = { 0.99886, 0.99332, 0.96900, 0.86650, 0.55000, -0.7616 };
    static const double pg[7] = { 0.0555179, 0.0750759, 0.1538520, 0.3104856, 0.5329522, -0.0168980, 0.115926 };
    for (int i = 0; i < 5; i++)
    {
        double a = pow(pa[i], scale);
        double g = pg[i] * sqrt((1.0 - a * a) / (1.0 - pa[i] * pa[i]));
        d->pk_a[i] = (int32_t)llround(a * 32768.0);
        d->pk_g[i] = (int32_t)llround(g * 32768.0);
    }
    d->pk_a[5] = (int32_t)llround(pa[5] * 32768.0);
    d->pk_g[5] = (int32_t)llround(pg[5] * 32768.0);
    d->pk_g[6] = (int32_t)llround(pg[6] * 32768.0);
    d->pk_w    = (int32_t)llround(0.5362 * 32768.0);

    /* Green noise: warm mid-low nature band (220 Hz HPF + 2-pole 720 Hz LPF -> ~400 Hz center).
     * Exact white-noise RMS gain computed by 512-point Parseval integration across [0, pi]. */
    double a_grhp = exp(-two_pi * 220.0 / (double)fs);
    double a_grlp = exp(-two_pi * 720.0 / (double)fs);
    double gr_p = 0.0;
    for (int k = 0; k < 512; k++)
    {
        double cw = cos(pi * (k + 0.5) / 512.0);
        double lp = nw_lp_mag2(a_grlp, cw);
        gr_p += nw_hp_mag2(a_grhp, cw) * lp * lp;
    }
    double gr_rms = sqrt(gr_p / 512.0);
    d->gr_hp_b = (int32_t)llround((1.0 - a_grhp) * 32768.0);
    d->gr_lp_b = (int32_t)llround((1.0 - a_grlp) * 32768.0);
    if (d->gr_hp_b < 1) d->gr_hp_b = 1;
    if (d->gr_lp_b < 1) d->gr_lp_b = 1;
    d->gr_g = (int32_t)llround((4500.0 / (18918.0 * gr_rms)) * 32768.0);

    /* Brown: -6 dB/oct leaky integrator (fc = 24 Hz), scaled x16 internally for Q15 headroom.
     * Target RMS at 100% ~ 5500 (-15.5 dBFS, warm full-bodied waterfall). */
    double a_br = exp(-two_pi * 24.0 / (double)fs);
    double g_br = (6800.0 / 18918.0) * 16.0 * sqrt(1.0 - a_br * a_br);
    d->br_a = (int32_t)llround(a_br * 32768.0);
    d->br_g = (int32_t)llround(g_br * 32768.0);

    /* Red: deep sleep warmth (-6 dB/oct fc = 18 Hz + 260 Hz warmth LPF -> -12 dB/oct highs).
     * Target RMS at 100% ~ 5600 (-15.3 dBFS, velvety deep low-end blanket). */
    double a_r1 = exp(-two_pi * 18.0 / (double)fs);
    double a_r2 = exp(-two_pi * 260.0 / (double)fs);
    double casc_rms = sqrt(((1.0 - a_r2) * (1.0 - a_r2) * (1.0 + a_r1 * a_r2)) /
                           ((1.0 - a_r1 * a_r1) * (1.0 - a_r2 * a_r2) * (1.0 - a_r1 * a_r2)));
    double g_r1 = (7400.0 / 18918.0) * 16.0 / casc_rms;
    d->rd1_a = (int32_t)llround(a_r1 * 32768.0);
    d->rd1_g = (int32_t)llround(g_r1 * 32768.0);
    d->rd2_b = (int32_t)llround((1.0 - a_r2) * 32768.0);

    /* Black: ultra-deep airplane-cabin sub-rumble (25-110 Hz, -12..-18 dB/oct above 100 Hz).
     * 3-pole cascade (22 Hz Brownian + 95 Hz LPF + 115 Hz LPF) + 20 Hz sub-sonic HPF.
     * Calibrated via 512-point Parseval integration to ~6200 RMS (-14.5 dBFS). */
    double a_bk1 = exp(-two_pi * 22.0 / (double)fs);
    double a_bk2 = exp(-two_pi * 95.0 / (double)fs);
    double a_bk3 = exp(-two_pi * 115.0 / (double)fs);
    double a_bkhp = exp(-two_pi * 20.0 / (double)fs);
    double bk_p = 0.0;
    for (int k = 0; k < 512; k++)
    {
        double cw = cos(pi * (k + 0.5) / 512.0);
        double h1 = 1.0 / (1.0 + a_bk1 * a_bk1 - 2.0 * a_bk1 * cw);   /* unit input gain into bk1 */
        bk_p += h1 * nw_lp_mag2(a_bk2, cw) * nw_lp_mag2(a_bk3, cw) * nw_hp_mag2(a_bkhp, cw);
    }
    /* Target ~13600 raw (~+6 dB over previous 6800) to match Fletcher-Munson
     * loudness at 30-90 Hz on IEMs/headphones without changing spectral shape. */
    double bk_rms = sqrt(bk_p / 512.0);
    double g_bk1 = (13600.0 / (18918.0 * bk_rms)) * 16.0;
    d->bk1_a = (int32_t)llround(a_bk1 * 32768.0);
    d->bk1_g = (int32_t)llround(g_bk1 * 32768.0);
    d->bk2_b = (int32_t)llround((1.0 - a_bk2) * 32768.0);
    d->bk3_b = (int32_t)llround((1.0 - a_bk3) * 32768.0);
    d->bk_hp_b = (int32_t)llround((1.0 - a_bkhp) * 32768.0);
    if (d->bk2_b < 1) d->bk2_b = 1;
    if (d->bk3_b < 1) d->bk3_b = 1;
    if (d->bk_hp_b < 1) d->bk_hp_b = 1;

    /* Tone 1-pole LPF lookup: 0 -> 350 Hz (dark), 99 -> 16 kHz, 100 -> bypass (32768) */
    for (int i = 0; i < 100; i++)
    {
        double fc = 350.0 * pow(16000.0 / 350.0, (double)i / 99.0);
        double b = 1.0 - exp(-two_pi * fc / (double)fs);
        if (b > 1.0) b = 1.0;
        int32_t q = (int32_t)llround(b * 32768.0);
        if (q < 1) q = 1;
        if (q > 32768) q = 32768;
        d->tone_b[i] = (uint16_t)q;
    }
    d->tone_b[100] = 32768;

    /* Parameter slew: ~35 ms full swing at any sample rate */
    int32_t step = (int32_t)(32768u / (fs / 30u + 1u));
    d->slew_step = step < 1 ? 1 : step;
}

static inline void nw_dsp_apply_cfg(struct nw_dsp *d, const struct nw_cfg *c)
{
    for (int i = 0; i < NW_CH_N; i++)
        __atomic_store_n(&d->tgt_ch[i], (uint32_t)c->ch[i], __ATOMIC_RELAXED);
    __atomic_store_n(&d->tgt_tone, (uint32_t)c->tone, __ATOMIC_RELAXED);
    __atomic_store_n(&d->tgt_master, (uint32_t)c->master, __ATOMIC_RELAXED);
}

static inline void nw_dsp_init(struct nw_dsp *d, uint32_t fs, const struct nw_cfg *c)
{
    memset(d, 0, sizeof *d);
    d->st[0].rng = 0x243f6a88u;   /* distinct non-zero L/R seeds */
    d->st[1].rng = 0x9e3779b9u;
    nw_dsp_set_rate(d, fs);
    nw_dsp_apply_cfg(d, c);
    for (int i = 0; i < NW_CH_N; i++)
        d->cur_ch_q15[i] = nw_slider_gain_q15(c->ch[i]);
    d->cur_master_q15 = nw_slider_gain_q15(c->master);
    d->cur_tone_b = d->tone_b[c->tone <= 100 ? c->tone : 100];
    d->env_q23 = 0;
    d->env_tgt = 0;
    d->env_step = 1;
}

/* Arm a smooth clickless fade-in or fade-out over ms milliseconds. */
static inline void nw_dsp_fade(struct nw_dsp *d, bool up, uint32_t ms)
{
    uint32_t fs = d->rate ? d->rate : 44100;
    uint64_t samples = ((uint64_t)fs * (ms ? ms : 1)) / 1000u;
    if (samples < 1) samples = 1;
    uint32_t step = (uint32_t)(((uint64_t)(32768u << 8) + samples - 1) / samples);
    if (step < 1) step = 1;
    __atomic_store_n(&d->env_step, step, __ATOMIC_RELAXED);
    __atomic_store_n(&d->env_tgt, up ? (32768u << 8) : 0u, __ATOMIC_RELAXED);
}

static inline void nw_dsp_start(struct nw_dsp *d, uint32_t fs, const struct nw_cfg *c)
{
    /* Clear filter memories so restart is clickless, keep distinct decorrelated PRNG seeds */
    uint32_t r0 = d->st[0].rng ? d->st[0].rng : 0x243f6a88u;
    uint32_t r1 = d->st[1].rng ? d->st[1].rng : 0x9e3779b9u;
    memset(d->st, 0, sizeof d->st);
    d->st[0].rng = r0;
    d->st[1].rng = r1;
    nw_dsp_set_rate(d, fs);
    nw_dsp_apply_cfg(d, c);
    for (int i = 0; i < NW_CH_N; i++)
        d->cur_ch_q15[i] = nw_slider_gain_q15(c->ch[i]);
    d->cur_master_q15 = nw_slider_gain_q15(c->master);
    d->cur_tone_b = d->tone_b[c->tone <= 100 ? c->tone : 100];
    d->env_q23 = 0;
    nw_dsp_fade(d, true, 220);   /* 220 ms smooth clickless fade-in */
}

static inline int32_t nw_slew(int32_t cur, int32_t tgt, int32_t step)
{
    if (cur < tgt) { cur += step; if (cur > tgt) cur = tgt; }
    else if (cur > tgt) { cur -= step; if (cur < tgt) cur = tgt; }
    return cur;
}

/* Render `frames` interleaved stereo int16_t samples into `out` (length >= frames * 2). */
static inline void nw_dsp_render(struct nw_dsp *d, int16_t *out, size_t frames)
{
    int32_t tg_ch[NW_CH_N];
    for (int i = 0; i < NW_CH_N; i++)
        tg_ch[i] = nw_slider_gain_q15((int)__atomic_load_n(&d->tgt_ch[i], __ATOMIC_RELAXED));
    uint32_t ti = __atomic_load_n(&d->tgt_tone, __ATOMIC_RELAXED);
    if (ti > 100) ti = 100;
    int32_t tg_tone = (int32_t)d->tone_b[ti];
    int32_t tg_master = nw_slider_gain_q15((int)__atomic_load_n(&d->tgt_master, __ATOMIC_RELAXED));
    int32_t env_tgt = (int32_t)__atomic_load_n(&d->env_tgt, __ATOMIC_RELAXED);
    int32_t env_step = (int32_t)__atomic_load_n(&d->env_step, __ATOMIC_RELAXED);
    if (env_step < 1) env_step = 1;

    int32_t g_wh = d->cur_ch_q15[NW_CH_WHITE];
    int32_t g_gy = d->cur_ch_q15[NW_CH_GREY];
    int32_t g_pk = d->cur_ch_q15[NW_CH_PINK];
    int32_t g_gr = d->cur_ch_q15[NW_CH_GREEN];
    int32_t g_br = d->cur_ch_q15[NW_CH_BROWN];
    int32_t g_rd = d->cur_ch_q15[NW_CH_RED];
    int32_t g_bk = d->cur_ch_q15[NW_CH_BLACK];
    int32_t gm   = d->cur_master_q15;
    int32_t tb   = d->cur_tone_b;
    int32_t env  = d->env_q23;
    const int32_t slew = d->slew_step;

    const int32_t gylob = d->gy_lo_b, gyhib = d->gy_hi_b;
    const int32_t gylog = d->gy_lo_g, gymidg = d->gy_mid_g, gyhig = d->gy_hi_g;
    const int32_t pa0 = d->pk_a[0], pa1 = d->pk_a[1], pa2 = d->pk_a[2];
    const int32_t pa3 = d->pk_a[3], pa4 = d->pk_a[4], pa5 = d->pk_a[5];
    const int32_t pg0 = d->pk_g[0], pg1 = d->pk_g[1], pg2 = d->pk_g[2];
    const int32_t pg3 = d->pk_g[3], pg4 = d->pk_g[4], pg5 = d->pk_g[5], pg6 = d->pk_g[6];
    const int32_t pw  = d->pk_w;
    const int32_t grhpb = d->gr_hp_b, grlpb = d->gr_lp_b, grg = d->gr_g;
    const int32_t bra = d->br_a, brg = d->br_g;
    const int32_t r1a = d->rd1_a, r1g = d->rd1_g, r2b = d->rd2_b;
    const int32_t bk1a = d->bk1_a, bk1g = d->bk1_g, bk2b = d->bk2_b, bk3b = d->bk3_b, bkhpb = d->bk_hp_b;
    const int32_t dcb = d->dc_b;

    /* Skip unused channels completely when both current and target gains are 0 */
    const bool need_grey  = (g_gy | tg_ch[NW_CH_GREY])  != 0;
    const bool need_pink  = (g_pk | tg_ch[NW_CH_PINK])  != 0;
    const bool need_green = (g_gr | tg_ch[NW_CH_GREEN]) != 0;
    const bool need_brown = (g_br | tg_ch[NW_CH_BROWN]) != 0;
    const bool need_red   = (g_rd | tg_ch[NW_CH_RED])   != 0;
    const bool need_black = (g_bk | tg_ch[NW_CH_BLACK]) != 0;

    for (size_t n = 0; n < frames; n++)
    {
        g_wh = nw_slew(g_wh, tg_ch[NW_CH_WHITE], slew);
        g_gy = nw_slew(g_gy, tg_ch[NW_CH_GREY],  slew);
        g_pk = nw_slew(g_pk, tg_ch[NW_CH_PINK],  slew);
        g_gr = nw_slew(g_gr, tg_ch[NW_CH_GREEN], slew);
        g_br = nw_slew(g_br, tg_ch[NW_CH_BROWN], slew);
        g_rd = nw_slew(g_rd, tg_ch[NW_CH_RED],   slew);
        g_bk = nw_slew(g_bk, tg_ch[NW_CH_BLACK], slew);
        gm   = nw_slew(gm, tg_master, slew);
        tb   = nw_slew(tb, tg_tone, slew);
        env  = nw_slew(env, env_tgt, env_step);

        int32_t out_gain = (int32_t)(((int64_t)gm * (env >> 8)) >> 15);

        for (int ch = 0; ch < 2; ch++)
        {
            struct nw_chan_state *s = &d->st[ch];
            int32_t w = (int32_t)nw_xorshift32(&s->rng) >> 16;   /* [-32768, 32767], RMS ~18918 */
            int32_t mix = 0;

            if (g_wh)
            {
                /* White calibrated ~3800 RMS (-18.7 dBFS) at 100% */
                int32_t wh = (int32_t)(((int64_t)w * 6586) >> 15);
                mix += (int32_t)(((int64_t)wh * g_wh) >> 15);
            }
            if (need_grey)
            {
                /* Inverse equal-loudness bathtub: strong <160 Hz bass + calm mid + gentle >7.5 kHz air */
                int32_t w16 = w << 4;
                s->gy_lo += (int32_t)(((int64_t)(w16 - s->gy_lo) * gylob) >> 15);
                s->gy_dc += (int32_t)(((int64_t)(s->gy_lo - s->gy_dc) * dcb) >> 15);
                int32_t lo = (s->gy_lo - s->gy_dc) >> 4;
                s->gy_hi += (int32_t)(((int64_t)(w - s->gy_hi) * gyhib) >> 15);
                int32_t hi = w - s->gy_hi;
                int32_t gy = (int32_t)(((int64_t)lo * gylog + (int64_t)w * gymidg + (int64_t)hi * gyhig) >> 15);
                mix += (int32_t)(((int64_t)gy * g_gy) >> 15);
            }
            if (need_pink)
            {
                s->p0 = (int32_t)(((int64_t)s->p0 * pa0 + (int64_t)w * pg0) >> 15);
                s->p1 = (int32_t)(((int64_t)s->p1 * pa1 + (int64_t)w * pg1) >> 15);
                s->p2 = (int32_t)(((int64_t)s->p2 * pa2 + (int64_t)w * pg2) >> 15);
                s->p3 = (int32_t)(((int64_t)s->p3 * pa3 + (int64_t)w * pg3) >> 15);
                s->p4 = (int32_t)(((int64_t)s->p4 * pa4 + (int64_t)w * pg4) >> 15);
                s->p5 = (int32_t)(((int64_t)s->p5 * pa5 + (int64_t)w * pg5) >> 15);
                int32_t pk = s->p0 + s->p1 + s->p2 + s->p3 + s->p4 + s->p5 + s->p6
                           + (int32_t)(((int64_t)w * pw) >> 15);
                s->p6 = (int32_t)(((int64_t)w * pg6) >> 15);
                /* Calibrated ~4850 RMS (-16.6 dBFS) at 100%, x16 precision 12 Hz DC blocker */
                int32_t pk16 = (int32_t)(((int64_t)pk * (3050 * 16)) >> 15);
                s->pk_dc += (int32_t)(((int64_t)(pk16 - s->pk_dc) * dcb) >> 15);
                int32_t pk_out = (pk16 - s->pk_dc) >> 4;
                mix += (int32_t)(((int64_t)pk_out * g_pk) >> 15);
            }
            if (need_green)
            {
                /* Mid-low nature band: 220 Hz HPF + 2-pole 720 Hz LPF (~400 Hz center), x16 precision */
                int32_t w16 = w << 4;
                s->gr_hp += (int32_t)(((int64_t)(w16 - s->gr_hp) * grhpb) >> 15);
                int32_t hp = w16 - s->gr_hp;
                s->gr1 += (int32_t)(((int64_t)(hp - s->gr1) * grlpb) >> 15);
                s->gr2 += (int32_t)(((int64_t)(s->gr1 - s->gr2) * grlpb) >> 15);
                int32_t gr = (int32_t)(((int64_t)(s->gr2 >> 4) * grg) >> 15);
                mix += (int32_t)(((int64_t)gr * g_gr) >> 15);
            }
            if (need_brown)
            {
                s->br = (int32_t)(((int64_t)s->br * bra + (int64_t)w * brg) >> 15);
                s->br_dc += (int32_t)(((int64_t)(s->br - s->br_dc) * dcb) >> 15);
                int32_t br = (s->br - s->br_dc) >> 4;
                mix += (int32_t)(((int64_t)br * g_br) >> 15);
            }
            if (need_red)
            {
                s->rd1 = (int32_t)(((int64_t)s->rd1 * r1a + (int64_t)w * r1g) >> 15);
                s->rd2 += (int32_t)(((int64_t)(s->rd1 - s->rd2) * r2b) >> 15);
                s->rd_dc += (int32_t)(((int64_t)(s->rd2 - s->rd_dc) * dcb) >> 15);
                int32_t rd = (s->rd2 - s->rd_dc) >> 4;
                mix += (int32_t)(((int64_t)rd * g_rd) >> 15);
            }
            if (need_black)
            {
                /* Ultra-deep sub-rumble: 22 Hz Brownian + 95 Hz LPF + 115 Hz LPF + 20 Hz HPF */
                s->bk1 = (int32_t)(((int64_t)s->bk1 * bk1a + (int64_t)w * bk1g) >> 15);
                s->bk2 += (int32_t)(((int64_t)(s->bk1 - s->bk2) * bk2b) >> 15);
                s->bk3 += (int32_t)(((int64_t)(s->bk2 - s->bk3) * bk3b) >> 15);
                s->bk_dc += (int32_t)(((int64_t)(s->bk3 - s->bk_dc) * bkhpb) >> 15);
                int32_t bk = (s->bk3 - s->bk_dc) >> 4;
                mix += (int32_t)(((int64_t)bk * g_bk) >> 15);
            }

            /* Global Tone 1-pole low-pass (32768 = bypass) */
            if (tb >= 32768)
                s->tone_y = mix;
            else
                s->tone_y += (int32_t)(((int64_t)(mix - s->tone_y) * tb) >> 15);

            int32_t y = (int32_t)(((int64_t)s->tone_y * out_gain) >> 15);
            out[n * 2 + (size_t)ch] = nw_soft_clip(y);
        }
    }

    d->cur_ch_q15[NW_CH_WHITE] = g_wh;
    d->cur_ch_q15[NW_CH_GREY]  = g_gy;
    d->cur_ch_q15[NW_CH_PINK]  = g_pk;
    d->cur_ch_q15[NW_CH_GREEN] = g_gr;
    d->cur_ch_q15[NW_CH_BROWN] = g_br;
    d->cur_ch_q15[NW_CH_RED]   = g_rd;
    d->cur_ch_q15[NW_CH_BLACK] = g_bk;
    d->cur_master_q15 = gm;
    d->cur_tone_b = tb;
    d->env_q23 = env;
}

#endif
