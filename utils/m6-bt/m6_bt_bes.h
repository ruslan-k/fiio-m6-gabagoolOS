/*
 * Clean-room Soundcore Sleep A20 / Sleep A30 BES local audio container builder
 * (0x36363131 + CRC-16/XMODEM + mono 16 kHz SBC) and BES RFCOMM uploader
 * (UUID 66666666-6666-6666-6666-666666666666) driven directly from Noise Wall DSP.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_BES_H
#define M6_BT_BES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define M6_BES_HEADER_SIZE   256u
#define M6_BES_MAX_SBC_BYTES 1024000u
#define M6_BES_SEG_SIZE      32768u

enum m6_bes_state {
    BES_ST_IDLE = 0,
    BES_ST_WAIT_DLC,
    BES_ST_WAIT_9A,
    BES_ST_WAIT_98,
    BES_ST_WAIT_91,
    BES_ST_WAIT_8D,
    BES_ST_WAIT_81,
    BES_ST_WAIT_87,
    BES_ST_SENDING_DATA,
    BES_ST_WAIT_83,
    BES_ST_WAIT_84,
    BES_ST_WAIT_93,
    BES_ST_DONE,
    BES_ST_ERROR,
};

struct m6_bes_nw_params {
    uint8_t ch[7];    /* White, Grey, Pink, Green, Brown, Red, Black (0..100) */
    uint8_t tone;     /* 0..100 */
    uint8_t master;   /* 0..100 */
    uint8_t dur_s;    /* 5..60 seconds (0 -> default 60) */
    uint8_t slot;     /* 0..1 device slot */
};

typedef int  (*m6_bes_send_fn)(const uint8_t *data, size_t len, void *ud);
typedef bool (*m6_bes_can_send_fn)(size_t len, void *ud);
typedef void (*m6_bes_progress_fn)(enum m6_bes_state st, int pct, const char *err, void *ud);

struct m6_bes_uploader {
    enum m6_bes_state state;
    uint8_t  *file_buf;
    size_t    file_len;
    uint32_t  file_crc32;
    uint8_t   slot;

    uint16_t  peer_pkt_size;
    size_t    seg_start;
    size_t    send_pos;
    int       seg_retries;
    int       last_pct;
    bool      proto_retried;
    uint64_t  last_tx_ms;
    uint64_t  state_since_ms;
    char      err[64];

    /* RX reassembly buffer for BES framed responses */
    uint8_t   rx_buf[512];
    size_t    rx_len;

    m6_bes_send_fn     send_cb;
    m6_bes_can_send_fn can_send_cb;
    m6_bes_progress_fn prog_cb;
    void              *ud;
};

void m6_bes_init(struct m6_bes_uploader *u, m6_bes_send_fn send_cb,
                 m6_bes_progress_fn prog_cb, void *ud);
void m6_bes_set_can_send_cb(struct m6_bes_uploader *u, m6_bes_can_send_fn can_send_cb);
void m6_bes_reset(struct m6_bes_uploader *u);

/*
 * Synthesize a seamless looped Noise Wall clip using sloppy_noise_dsp.h,
 * encode mono 16 kHz SBC (128 kbps bp=60, auto-fallback 72 kbps bp=32 if
 * payload > 1,024,000 B), and wrap in a CRC-16 verified 0x36363131 container.
 * Caller owns *out_buf (free() when done). Returns 0 on success, -1 on error.
 */
int m6_bes_build_noisewall_container(const struct m6_bes_nw_params *p,
                                     const char *name,
                                     uint64_t media_id,
                                     uint8_t **out_buf,
                                     size_t *out_len);

/* Begin an upload session (prepares container, waits for DLC open if needed). */
int m6_bes_start_noisewall(struct m6_bes_uploader *u,
                           const struct m6_bes_nw_params *p,
                           const char *name,
                           bool dlc_already_open,
                           uint64_t now_ms);

/* Start upload with a pre-built container buffer (takes ownership on success). */
int m6_bes_start_buffer(struct m6_bes_uploader *u,
                        uint8_t *buf, size_t len, uint8_t slot,
                        bool dlc_already_open, uint64_t now_ms);

void m6_bes_cancel(struct m6_bes_uploader *u);
void m6_bes_on_dlc_open(struct m6_bes_uploader *u, uint64_t now_ms);
void m6_bes_on_dlc_closed(struct m6_bes_uploader *u);
void m6_bes_on_rx(struct m6_bes_uploader *u, const uint8_t *data, size_t len, uint64_t now_ms);
void m6_bes_tick(struct m6_bes_uploader *u, uint64_t now_ms);

bool m6_bes_is_active(const struct m6_bes_uploader *u);
const char *m6_bes_state_str(enum m6_bes_state st);
const char *m6_bes_step_str(enum m6_bes_state st);

/* Validate a 0x36363131 container header & payload CRC-16 (useful in unit tests). */
bool m6_bes_verify_container(const uint8_t *buf, size_t len);

#endif /* M6_BT_BES_H */
