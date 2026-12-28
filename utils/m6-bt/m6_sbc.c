/*
 * Clean-room Bluetooth A2DP SBC (Subband Codec) encoder for FiiO M6.
 * Implemented from the Bluetooth A2DP Specification v1.3.2 Appendix B.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_sbc.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/*
 * Prototype filterbank window coefficients from Bluetooth A2DP Spec v1.3.2
 * Appendix B Tables B.1 (4 subbands, 40 taps) and B.2 (8 subbands, 80 taps).
 * Exact double values scaled to Q15 fixed-point at init time.
 */
static const double sbc_proto_4[40] = {
     0.00000000e+00,  5.36548976e-04,  1.49188357e-03,  2.73370904e-03,
     3.83720193e-03,  3.89205149e-03,  1.86581691e-03, -3.06012286e-03,
     1.09137620e-02,  2.04385087e-02,  2.88757392e-02,  3.21939290e-02,
     2.58767811e-02,  6.13245186e-03, -2.88217274e-02, -7.76463494e-02,
     1.35593274e-01,  1.94987841e-01,  2.46636662e-01,  2.81828203e-01,
     2.94315332e-01,  2.81828203e-01,  2.46636662e-01,  1.94987841e-01,
    -1.35593274e-01, -7.76463494e-02, -2.88217274e-02,  6.13245186e-03,
     2.58767811e-02,  3.21939290e-02,  2.88757392e-02,  2.04385087e-02,
    -1.09137620e-02, -3.06012286e-03,  1.86581691e-03,  3.89205149e-03,
     3.83720193e-03,  2.73370904e-03,  1.49188357e-03,  5.36548976e-04,
};

static const double sbc_proto_8[80] = {
     0.00000000e+00,  1.56575398e-04,  3.43256425e-04,  5.54620202e-04,
     8.23919506e-04,  1.13992507e-03,  1.47640169e-03,  1.78371725e-03,
     2.01182542e-03,  2.10371989e-03,  1.99454554e-03,  1.61656283e-03,
     9.02154502e-04, -1.78805361e-04, -1.64973098e-03, -3.49717454e-03,
     5.65949473e-03,  8.02941163e-03,  1.04584443e-02,  1.27472335e-02,
     1.46525263e-02,  1.59045603e-02,  1.62208471e-02,  1.53184106e-02,
     1.29371806e-02,  8.85757540e-03,  2.92408442e-03, -4.91578024e-03,
    -1.46404076e-02, -2.61098752e-02, -3.90751381e-02, -5.31873032e-02,
     6.79989431e-02,  8.29847578e-02,  9.75753918e-02,  1.11196689e-01,
     1.23264548e-01,  1.33264415e-01,  1.40753505e-01,  1.45389847e-01,
     1.46955068e-01,  1.45389847e-01,  1.40753505e-01,  1.33264415e-01,
     1.23264548e-01,  1.11196689e-01,  9.75753918e-02,  8.29847578e-02,
    -6.79989431e-02, -5.31873032e-02, -3.90751381e-02, -2.61098752e-02,
    -1.46404076e-02, -4.91578024e-03,  2.92408442e-03,  8.85757540e-03,
     1.29371806e-02,  1.53184106e-02,  1.62208471e-02,  1.59045603e-02,
     1.46525263e-02,  1.27472335e-02,  1.04584443e-02,  8.02941163e-03,
    -5.65949473e-03, -3.49717454e-03, -1.64973098e-03, -1.78805361e-04,
     9.02154502e-04,  1.61656283e-03,  1.99454554e-03,  2.10371989e-03,
     2.01182542e-03,  1.78371725e-03,  1.47640169e-03,  1.13992507e-03,
     8.23919506e-04,  5.54620202e-04,  3.43256425e-04,  1.56575398e-04,
};

/* Loudness offset tables (A2DP Spec v1.3.2 Tables 12.17 & 12.18) */
static const int8_t sbc_offset_4[4][4] = {
    { -1, 0, 0, 0 },
    { -2, 0, 0, 1 },
    { -2, 0, 0, 1 },
    { -2, 0, 0, 1 },
};

static const int8_t sbc_offset_8[4][8] = {
    { -2, 0, 0, 0, 0, 0, 0, 1 },
    { -3, 0, 0, 0, 0, 0, 1, 2 },
    { -4, 0, 0, 0, 0, 0, 1, 2 },
    { -4, 0, 0, 0, 0, 0, 1, 2 },
};

/* CRC-8 lookup table for polynomial 0x1D (x^8 + x^4 + x^3 + x^2 + 1) */
static uint8_t sbc_crc8_bits(const uint8_t *data, size_t nbits)
{
    uint8_t crc = 0x0F;
    size_t full_bytes = nbits / 8;
    for (size_t i = 0; i < full_bytes; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x1D) : (uint8_t)(crc << 1);
    }
    size_t rem = nbits & 7;
    if (rem) {
        uint8_t v = data[full_bytes];
        for (size_t b = 0; b < rem; b++) {
            uint8_t msb = (uint8_t)((crc ^ v) & 0x80);
            crc = (uint8_t)(crc << 1);
            if (msb)
                crc ^= 0x1D;
            v = (uint8_t)(v << 1);
        }
    }
    return crc;
}

int m6_sbc_init(struct m6_sbc_encoder *enc, const struct m6_sbc_config *cfg)
{
    if (!enc || !cfg)
        return -1;
    if (cfg->freq > M6_SBC_FREQ_48000 || cfg->mode > M6_SBC_MODE_JOINT_STEREO ||
        cfg->alloc > M6_SBC_ALLOC_SNR)
        return -1;
    if (cfg->blocks != 4 && cfg->blocks != 8 && cfg->blocks != 12 && cfg->blocks != 16)
        return -1;
    if (cfg->subbands != 4 && cfg->subbands != 8)
        return -1;
    if (cfg->bitpool < 2 || cfg->bitpool > 250)
        return -1;

    memset(enc, 0, sizeof *enc);
    enc->cfg = *cfg;

    int M = cfg->subbands;
    const double *pt = (M == 4) ? sbc_proto_4 : sbc_proto_8;
    /* Scale prototype coefficients by 2^15 (Q15). */
    for (int i = 0; i < 10 * M; i++)
        enc->proto[i] = (int32_t)llround(pt[i] * 32768.0);

    /* Analysis cosine matrix M[i][k] = cos((i + 0.5) * (k - M/2) * pi / M), Q15. */
    for (int i = 0; i < M; i++) {
        for (int k = 0; k < 2 * M; k++) {
            double ang = ((double)i + 0.5) * ((double)k - (double)M * 0.5) * M_PI / (double)M;
            enc->mat[i][k] = (int32_t)llround(cos(ang) * 32768.0);
        }
    }
    return 0;
}

size_t m6_sbc_pcm_frames(const struct m6_sbc_config *cfg)
{
    if (!cfg)
        return 0;
    return (size_t)cfg->blocks * (size_t)cfg->subbands;
}

size_t m6_sbc_frame_bytes(const struct m6_sbc_config *cfg)
{
    if (!cfg)
        return 0;
    unsigned ch = (cfg->mode == M6_SBC_MODE_MONO) ? 1u : 2u;
    unsigned sb = cfg->subbands;
    unsigned blk = cfg->blocks;
    unsigned bp = cfg->bitpool;
    unsigned payload_bits;

    if (cfg->mode == M6_SBC_MODE_MONO || cfg->mode == M6_SBC_MODE_DUAL_CHANNEL)
        payload_bits = blk * ch * bp;
    else if (cfg->mode == M6_SBC_MODE_STEREO)
        payload_bits = blk * bp;
    else /* JOINT_STEREO */
        payload_bits = sb + blk * bp;

    return 4u + (4u * sb * ch) / 8u + (payload_bits + 7u) / 8u;
}

/* Compute exact scale factor (0..15) for Q15 subband samples (where full-scale
 * 16-bit PCM +-32768 maps to Q15 +-32768*32768, i.e. 1.0 in Q0 = 1<<15). */
static uint8_t calc_scalefactor(const int32_t *samples, int blocks)
{
    uint32_t max_abs = 0;
    for (int blk = 0; blk < blocks; blk++) {
        int32_t v = samples[blk];
        uint32_t a = (v < 0) ? (uint32_t)(-(int64_t)v) : (uint32_t)v;
        if (a > max_abs)
            max_abs = a;
    }
    /* Subband samples are stored in Q15 (integer part = v >> 15).
     * Spec requires 2^(sf+1) > max(|sample| in unscaled PCM units).
     * That is (1ULL << (sf + 16)) > max_abs, so shift right by 16 first. */
    uint32_t scaled = max_abs >> 15;
    uint8_t sf = 0;
    while (sf < 15 && (1u << (sf + 1)) <= scaled)
        sf++;
    return sf;
}

/* Polyphase analysis for one channel, one block of M PCM samples.
 * Output subband samples are in Q15 (1.0 PCM unit = 32768). */
static void analyze_block(struct m6_sbc_encoder *enc, int ch,
                          const int32_t *in_samples, int32_t *sb_out)
{
    int M = enc->cfg.subbands;
    int N = 10 * M;
    int32_t *X = enc->x[ch];

    /* Shift delay line down by M */
    memmove(&X[M], &X[0], (size_t)(N - M) * sizeof(int32_t));
    /* Load M new samples in reverse order: X[M-1] = sample[0], ..., X[0] = sample[M-1] */
    for (int i = 0; i < M; i++)
        X[M - 1 - i] = in_samples[i];

    /* Window & partial sum into Y[0..2M-1] (in Q15) */
    int32_t Y[16];
    int M2 = 2 * M;
    for (int i = 0; i < M2; i++) {
        int64_t acc = 0;
        for (int j = 0; j < 5; j++) {
            int idx = i + j * M2;
            acc += (int64_t)enc->proto[idx] * (int64_t)X[idx];
        }
        Y[i] = (int32_t)(acc >> 0); /* Q15 * Q0 = Q15; fits in 32-bit (< 2^30) */
    }

    /* Matrixing: S[k] = sum_i M[k][i] * Y[i], keeping Q15 output */
    for (int k = 0; k < M; k++) {
        int64_t acc = 0;
        for (int i = 0; i < M2; i++)
            acc += (int64_t)enc->mat[k][i] * (int64_t)Y[i];
        sb_out[k] = (int32_t)(acc >> 15); /* (Q15 * Q15) >> 15 = Q15 */
    }
}

/* Exact A2DP Spec §12.6.3.1 bit allocation for 1 channel (MONO/DUAL) or 2 channels (STEREO/JOINT). */
static void compute_bits_group(const struct m6_sbc_config *cfg,
                               const uint8_t sf[2][8],
                               int ch_start, int ch_count,
                               uint8_t bits[2][8])
{
    int M = cfg->subbands;
    int bitneed[2][8];
    int max_bitneed = 0;

    for (int c = ch_start; c < ch_start + ch_count; c++) {
        for (int sb = 0; sb < M; sb++) {
            int bn;
            if (cfg->alloc == M6_SBC_ALLOC_SNR) {
                bn = sf[c][sb];
            } else {
                if (sf[c][sb] == 0) {
                    bn = -5;
                } else {
                    int off = (M == 4) ? sbc_offset_4[cfg->freq][sb]
                                       : sbc_offset_8[cfg->freq][sb];
                    int loud = (int)sf[c][sb] - off;
                    bn = (loud > 0) ? (loud / 2) : loud;
                }
            }
            bitneed[c][sb] = bn;
            if (bn > max_bitneed)
                max_bitneed = bn;
        }
    }

    int bitcount = 0;
    int slicecount = 0;
    int bitslice = max_bitneed + 1;
    do {
        bitslice--;
        bitcount += slicecount;
        slicecount = 0;
        for (int c = ch_start; c < ch_start + ch_count; c++) {
            for (int sb = 0; sb < M; sb++) {
                if (bitneed[c][sb] > bitslice + 1 && bitneed[c][sb] < bitslice + 16)
                    slicecount++;
                else if (bitneed[c][sb] == bitslice + 1)
                    slicecount += 2;
            }
        }
    } while (bitcount + slicecount < (int)cfg->bitpool);

    if (bitcount + slicecount == (int)cfg->bitpool) {
        bitcount += slicecount;
        bitslice--;
    }

    for (int c = ch_start; c < ch_start + ch_count; c++) {
        for (int sb = 0; sb < M; sb++) {
            if (bitneed[c][sb] < bitslice + 2) {
                bits[c][sb] = 0;
            } else {
                int b = bitneed[c][sb] - bitslice;
                bits[c][sb] = (uint8_t)(b > 16 ? 16 : b);
            }
        }
    }

    /* Distribute remaining bits (first pass: give 1 to >=2 or 2 to ==1) */
    int c = ch_start;
    int sb = 0;
    while (bitcount < (int)cfg->bitpool && sb < M) {
        if (bits[c][sb] >= 2 && bits[c][sb] < 16) {
            bits[c][sb]++;
            bitcount++;
        } else if (bitneed[c][sb] == bitslice + 1 && (int)cfg->bitpool > bitcount + 1) {
            bits[c][sb] = 2;
            bitcount += 2;
        }
        if (ch_count == 2) {
            if (c == ch_start) {
                c = ch_start + 1;
            } else {
                c = ch_start;
                sb++;
            }
        } else {
            sb++;
        }
    }

    /* Second pass: any remaining single bits go to subbands with < 16 bits */
    c = ch_start;
    sb = 0;
    while (bitcount < (int)cfg->bitpool && sb < M) {
        if (bits[c][sb] < 16) {
            bits[c][sb]++;
            bitcount++;
        }
        if (ch_count == 2) {
            if (c == ch_start) {
                c = ch_start + 1;
            } else {
                c = ch_start;
                sb++;
            }
        } else {
            sb++;
        }
    }
}

struct bitwriter {
    uint8_t *buf;
    size_t bitpos;
};

static inline void bw_put(struct bitwriter *bw, uint32_t val, int nbits)
{
    for (int i = nbits - 1; i >= 0; i--) {
        size_t byte_idx = bw->bitpos >> 3;
        int bit_idx = 7 - (int)(bw->bitpos & 7);
        if ((val >> i) & 1u)
            bw->buf[byte_idx] |= (uint8_t)(1u << bit_idx);
        bw->bitpos++;
    }
}

int m6_sbc_encode(struct m6_sbc_encoder *enc,
                  const int16_t *pcm,
                  int pcm_channels,
                  uint8_t *out,
                  size_t out_cap)
{
    if (!enc || !pcm || !out)
        return -1;
    const struct m6_sbc_config *cfg = &enc->cfg;
    size_t frame_len = m6_sbc_frame_bytes(cfg);
    if (out_cap < frame_len)
        return -1;

    int M = cfg->subbands;
    int B = cfg->blocks;
    int ch_count = (cfg->mode == M6_SBC_MODE_MONO) ? 1 : 2;

    /* sb_samples[ch][sb][blk] in Q15 */
    int32_t sb_samples[2][8][16];
    for (int blk = 0; blk < B; blk++) {
        for (int ch = 0; ch < ch_count; ch++) {
            int32_t in_blk[8];
            for (int i = 0; i < M; i++) {
                size_t sidx = (size_t)blk * (size_t)M + (size_t)i;
                if (pcm_channels == 1) {
                    in_blk[i] = pcm[sidx];
                } else if (ch_count == 1) {
                    in_blk[i] = ((int32_t)pcm[sidx * 2] + (int32_t)pcm[sidx * 2 + 1]) / 2;
                } else {
                    in_blk[i] = pcm[sidx * 2 + (size_t)ch];
                }
            }
            int32_t sb_blk[8];
            analyze_block(enc, ch, in_blk, sb_blk);
            for (int sb = 0; sb < M; sb++)
                sb_samples[ch][sb][blk] = sb_blk[sb];
        }
    }

    /* Scale factors */
    uint8_t sf[2][8];
    for (int ch = 0; ch < ch_count; ch++)
        for (int sb = 0; sb < M; sb++)
            sf[ch][sb] = calc_scalefactor(sb_samples[ch][sb], B);

    /* Joint stereo decision per subband 0 .. M-2 (highest subband never joined) */
    uint8_t join_mask = 0;
    if (cfg->mode == M6_SBC_MODE_JOINT_STEREO) {
        for (int sb = 0; sb < M - 1; sb++) {
            int32_t m_buf[16], d_buf[16];
            for (int blk = 0; blk < B; blk++) {
                int32_t l = sb_samples[0][sb][blk];
                int32_t r = sb_samples[1][sb][blk];
                m_buf[blk] = (l + r) >> 1;
                d_buf[blk] = (l - r) >> 1;
            }
            uint8_t sf_m = calc_scalefactor(m_buf, B);
            uint8_t sf_d = calc_scalefactor(d_buf, B);
            if ((int)sf[0][sb] + (int)sf[1][sb] > (int)sf_m + (int)sf_d) {
                join_mask |= (uint8_t)(1u << (M - 1 - sb));
                memcpy(sb_samples[0][sb], m_buf, (size_t)B * sizeof(int32_t));
                memcpy(sb_samples[1][sb], d_buf, (size_t)B * sizeof(int32_t));
                sf[0][sb] = sf_m;
                sf[1][sb] = sf_d;
            }
        }
    }

    /* Bit allocation */
    uint8_t bits[2][8];
    memset(bits, 0, sizeof bits);
    if (cfg->mode == M6_SBC_MODE_MONO) {
        compute_bits_group(cfg, sf, 0, 1, bits);
    } else if (cfg->mode == M6_SBC_MODE_DUAL_CHANNEL) {
        compute_bits_group(cfg, sf, 0, 1, bits);
        compute_bits_group(cfg, sf, 1, 1, bits);
    } else {
        compute_bits_group(cfg, sf, 0, 2, bits);
    }

    /* Pack frame */
    memset(out, 0, frame_len);
    uint8_t blk_code = (uint8_t)((cfg->blocks / 4) - 1);
    uint8_t sb_code  = (cfg->subbands == 8) ? 1u : 0u;
    out[0] = 0x9C;
    out[1] = (uint8_t)((cfg->freq << 6) | (blk_code << 4) | (cfg->mode << 2) |
                       (cfg->alloc << 1) | sb_code);
    out[2] = cfg->bitpool;
    out[3] = 0; /* CRC filled after packing join + scale factors */

    struct bitwriter bw = { .buf = out, .bitpos = 32 };

    /* Joint stereo flags (M bits, LSB = RFA = 0) */
    if (cfg->mode == M6_SBC_MODE_JOINT_STEREO)
        bw_put(&bw, join_mask, M);

    /* Scale factors: 4 bits each, channel-major */
    for (int ch = 0; ch < ch_count; ch++)
        for (int sb = 0; sb < M; sb++)
            bw_put(&bw, sf[ch][sb] & 0x0Fu, 4);

    /* Compute CRC-8 over header bytes 1..2 + join/scale_factor bits */
    uint8_t crc_buf[16];
    crc_buf[0] = out[1];
    crc_buf[1] = out[2];
    size_t sf_bits = bw.bitpos - 32;
    size_t sf_bytes = (sf_bits + 7) / 8;
    memcpy(&crc_buf[2], &out[4], sf_bytes);
    out[3] = sbc_crc8_bits(crc_buf, 16 + sf_bits);

    /* Quantize and pack audio samples: block -> channel -> subband */
    for (int blk = 0; blk < B; blk++) {
        for (int ch = 0; ch < ch_count; ch++) {
            for (int sb = 0; sb < M; sb++) {
                uint8_t b = bits[ch][sb];
                if (b == 0)
                    continue;
                uint32_t levels = (1u << b) - 1u;
                /* sb_sample is in Q15; scale = 2^(sf + 1) in Q0 = 2^(sf + 16) in Q15.
                 * q = floor(((sb_sample / scale + 1) * levels) / 2)
                 *   = floor(((sb_sample + scale) * levels) / (2 * scale)) */
                int64_t scale = (int64_t)1 << (sf[ch][sb] + 16);
                int64_t num = ((int64_t)sb_samples[ch][sb][blk] + scale) * (int64_t)levels;
                int64_t q;
                if (num <= 0)
                    q = 0;
                else
                    q = num >> (sf[ch][sb] + 17);
                if (q >= (int64_t)levels)
                    q = (int64_t)levels - 1;
                bw_put(&bw, (uint32_t)q, b);
            }
        }
    }

    return (int)frame_len;
}
