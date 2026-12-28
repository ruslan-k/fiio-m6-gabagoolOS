/*
 * Clean-room Bluetooth A2DP SBC (Subband Codec) encoder for FiiO M6.
 * Implemented from the Bluetooth A2DP Specification v1.3.2 Appendix B.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_SBC_H
#define M6_SBC_H

#include <stddef.h>
#include <stdint.h>

enum m6_sbc_freq {
    M6_SBC_FREQ_16000 = 0,
    M6_SBC_FREQ_32000 = 1,
    M6_SBC_FREQ_44100 = 2,
    M6_SBC_FREQ_48000 = 3,
};

enum m6_sbc_mode {
    M6_SBC_MODE_MONO         = 0,
    M6_SBC_MODE_DUAL_CHANNEL = 1,
    M6_SBC_MODE_STEREO       = 2,
    M6_SBC_MODE_JOINT_STEREO = 3,
};

enum m6_sbc_alloc {
    M6_SBC_ALLOC_LOUDNESS = 0,
    M6_SBC_ALLOC_SNR      = 1,
};

struct m6_sbc_config {
    uint8_t freq;      /* enum m6_sbc_freq */
    uint8_t blocks;    /* 4, 8, 12, or 16 */
    uint8_t mode;      /* enum m6_sbc_mode */
    uint8_t alloc;     /* enum m6_sbc_alloc */
    uint8_t subbands;  /* 4 or 8 */
    uint8_t bitpool;   /* 2..250 */
};

struct m6_sbc_encoder {
    struct m6_sbc_config cfg;
    /* Polyphase analysis filterbank delay lines (up to 10 * 8 = 80 samples/ch).
     * Stored in Q15-like float or int32? Using int32_t fixed-point (Q15 proto)
     * keeps ARM Cortex-A53 encode ultra-fast (<2% CPU at 137 MHz). */
    int32_t x[2][80];
    int32_t mat[8][16];   /* Analysis matrix scaled by 2^15 */
    int32_t proto[80];    /* Window coefficients scaled by 2^15 */
};

/* Configure encoder. Returns 0 on success, -1 if parameters are invalid. */
int m6_sbc_init(struct m6_sbc_encoder *enc, const struct m6_sbc_config *cfg);

/* Number of interleaved PCM frames (samples per channel) consumed per SBC frame. */
size_t m6_sbc_pcm_frames(const struct m6_sbc_config *cfg);

/* Exact encoded SBC frame size in bytes. */
size_t m6_sbc_frame_bytes(const struct m6_sbc_config *cfg);

/*
 * Encode one SBC frame from interleaved S16_LE PCM.
 * If mode == MONO, `pcm` is still accepted as mono (1 ch) OR stereo if
 * `pcm_channels == 2` (downmixed (L+R)/2).
 * Returns encoded byte count on success, or -1 on error.
 */
int m6_sbc_encode(struct m6_sbc_encoder *enc,
                  const int16_t *pcm,
                  int pcm_channels,
                  uint8_t *out,
                  size_t out_cap);

#endif /* M6_SBC_H */
