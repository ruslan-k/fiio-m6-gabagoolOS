/*
 * Clean-room Soundcore Sleep A20 / Sleep A30 BES local audio container builder
 * and RFCOMM uploader driven directly from GabagoolOS Noise Wall DSP.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_bes.h"
#include "m6_bt_ctl.h"
#include "m6_sbc.h"
#include "../../apps/sloppy/sloppy_noise_dsp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BES_MAGIC_U32 0x36363131u
#define BES_STEP_TIMEOUT_MS 15000ULL
#define BES_PROTO_RETRY_MS   2500ULL
#define BES_CHUNK_PACE_MS      20ULL
#define BES_MAX_SEG_RETRIES     3

static inline void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void put_le64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++)
        p[i] = (uint8_t)((v >> (8 * i)) & 0xFFu);
}

static inline uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void bes_notify(struct m6_bes_uploader *u)
{
    if (!u->prog_cb)
        return;
    int pct = 0;
    if (u->state == BES_ST_DONE)
        pct = 100;
    else if (u->file_len > 0 && u->send_pos > 0) {
        pct = (int)((u->send_pos * 100u) / u->file_len);
        if (pct > 99) pct = 99;
    }
    u->last_pct = pct;
    const char *msg = (u->state == BES_ST_ERROR) ? u->err
                    : (m6_bes_is_active(u) ? m6_bes_step_str(u->state) : "");
    u->prog_cb(u->state, pct, msg, u->ud);
}

static void bes_fail(struct m6_bes_uploader *u, const char *reason)
{
    snprintf(u->err, sizeof u->err, "%s", reason ? reason : "Upload failed");
    u->state = BES_ST_ERROR;
    free(u->file_buf);
    u->file_buf = NULL;
    u->file_len = 0;
    printf("BES: error: %s\n", u->err);
    fflush(stdout);
    bes_notify(u);
}

static int bes_send_raw(struct m6_bes_uploader *u, const uint8_t *data, size_t len)
{
    if (!u->send_cb)
        return -1;
    return u->send_cb(data, len, u->ud);
}

static int bes_send_msg(struct m6_bes_uploader *u, uint8_t op,
                        const uint8_t *payload, size_t plen)
{
    uint8_t buf[600];
    if (5u + plen > sizeof buf)
        return -1;
    buf[0] = op;
    put_le32(&buf[1], (uint32_t)plen);
    if (plen && payload)
        memcpy(&buf[5], payload, plen);
    if (op != 0x85u) {
        printf("BES: TX op=0x%02x plen=%zu\n", (unsigned)op, plen);
        fflush(stdout);
    }
    return bes_send_raw(u, buf, 5u + plen);
}

static void bes_enter_state(struct m6_bes_uploader *u, enum m6_bes_state st, uint64_t now_ms)
{
    u->state = st;
    u->state_since_ms = now_ms;
}

static void bes_send_proto_query(struct m6_bes_uploader *u, uint64_t now_ms)
{
    /* Initial unframed protocol query: 99 00 00 00 01 */
    static const uint8_t q[5] = { 0x99u, 0x00u, 0x00u, 0x00u, 0x01u };
    printf("BES: TX proto query (99 00 00 00 01)\n");
    fflush(stdout);
    bes_enter_state(u, BES_ST_WAIT_9A, now_ms);
    if (bes_send_raw(u, q, sizeof q) != 0)
        bes_fail(u, "BES RFCOMM write failed");
}

static void bes_send_config(struct m6_bes_uploader *u, uint64_t now_ms)
{
    if (!u->file_buf || u->file_len < 4u) {
        bes_fail(u, "Invalid upload buffer");
        return;
    }
    uint8_t body[92];
    memset(body, 0, sizeof body);
    put_le32(&body[0], 88u);
    body[4] = u->file_buf[u->file_len - 4u];
    body[5] = u->file_buf[u->file_len - 3u];
    body[6] = u->file_buf[u->file_len - 2u];
    uint32_t crc = m6_bt_crc32_ieee(body, 88u);
    put_le32(&body[88], crc);
    bes_enter_state(u, BES_ST_WAIT_87, now_ms);
    if (bes_send_msg(u, 0x86u, body, sizeof body) != 0)
        bes_fail(u, "BES config send failed");
}

/* ============================================================================
 * Noise Wall DSP -> 16 kHz Mono Seamless Loop SBC -> 0x36363131 Container
 * ============================================================================ */

bool m6_bes_verify_container(const uint8_t *buf, size_t len)
{
    if (!buf || len <= M6_BES_HEADER_SIZE)
        return false;
    if (get_le32(buf) != BES_MAGIC_U32)
        return false;
    uint32_t hdr_sz = get_le32(buf + 104);
    uint32_t pay_len = get_le32(buf + 88);
    if (hdr_sz < 112u || hdr_sz > len || (size_t)hdr_sz + (size_t)pay_len != len)
        return false;
    uint16_t want_pay_crc = get_le16(buf + 108);
    uint16_t want_hdr_crc = get_le16(buf + 110);
    if (m6_bt_crc16_xmodem(buf + hdr_sz, pay_len) != want_pay_crc)
        return false;
    if (m6_bt_crc16_xmodem(buf, 110u) != want_hdr_crc)
        return false;
    return true;
}

int m6_bes_build_noisewall_container(const struct m6_bes_nw_params *p,
                                     const char *name,
                                     uint64_t media_id,
                                     uint8_t **out_buf,
                                     size_t *out_len)
{
    if (!p || !out_buf || !out_len)
        return -1;
    *out_buf = NULL;
    *out_len = 0;

    unsigned dur_s = p->dur_s;
    if (dur_s == 0u) dur_s = 60u;
    if (dur_s < 5u) dur_s = 5u;
    if (dur_s > 60u) dur_s = 60u;

    struct nw_cfg cfg;
    nw_cfg_defaults(&cfg);
    bool any = false;
    for (int i = 0; i < NW_CH_N; i++) {
        cfg.ch[i] = (p->ch[i] > 100u) ? 100u : p->ch[i];
        if (cfg.ch[i] > 0u) any = true;
    }
    if (!any) {
        cfg.ch[NW_CH_BROWN] = 45;
        cfg.ch[NW_CH_BLACK] = 65;
    }
    cfg.tone = (p->tone > 100u) ? 100u : p->tone;
    cfg.master = (p->master == 0u) ? 75u : (p->master > 100u ? 100u : p->master);

    /* Render at 32 kHz and 2:1 box-downsample to 16 kHz mono so all 7 noise
     * channels (including Grey/Pink high-band filters) remain alias-free. */
    struct nw_dsp dsp;
    nw_dsp_init(&dsp, 32000u, &cfg);
    dsp.env_q23 = (32768 << 8);
    dsp.env_tgt = (32768u << 8);

    /* 0.5 s warm-up to settle deep Pink/Brown/Red/Black IIR states */
    int16_t tmp32[512 * 2];
    for (int w = 0; w < 32; w++)
        nw_dsp_render(&dsp, tmp32, 512u);

    const size_t rate_out = 16000u;
    const size_t total_samples = (size_t)dur_s * rate_out;
    /* Align to 128-sample SBC frame boundary */
    const size_t aligned_samples = (total_samples + 127u) & ~127u;
    const size_t fade_samples = (dur_s >= 8u) ? (2u * rate_out) : 0u;

    int16_t *pcm = (int16_t *)malloc(aligned_samples * sizeof(int16_t));
    if (!pcm)
        return -1;

    /* Render main mono buffer */
    size_t pos = 0;
    while (pos < aligned_samples) {
        size_t chunk_out = aligned_samples - pos;
        if (chunk_out > 256u) chunk_out = 256u;
        nw_dsp_render(&dsp, tmp32, chunk_out * 2u);
        for (size_t i = 0; i < chunk_out; i++) {
            int32_t s = (int32_t)tmp32[i * 4u] + (int32_t)tmp32[i * 4u + 1u] +
                        (int32_t)tmp32[i * 4u + 2u] + (int32_t)tmp32[i * 4u + 3u];
            pcm[pos + i] = (int16_t)(s / 4);
        }
        pos += chunk_out;
    }

    /* Seamless equal-power loop crossfade: render an extra fade_samples tail
     * continuing seamlessly from the end, and crossfade it into pcm[0..fade_samples). */
    if (fade_samples > 0 && fade_samples < aligned_samples / 2u) {
        size_t fpos = 0;
        const double half_pi = 1.5707963267948966;
        while (fpos < fade_samples) {
            size_t chunk_out = fade_samples - fpos;
            if (chunk_out > 256u) chunk_out = 256u;
            nw_dsp_render(&dsp, tmp32, chunk_out * 2u);
            for (size_t i = 0; i < chunk_out; i++) {
                int32_t tail = ((int32_t)tmp32[i * 4u] + (int32_t)tmp32[i * 4u + 1u] +
                                (int32_t)tmp32[i * 4u + 2u] + (int32_t)tmp32[i * 4u + 3u]) / 4;
                double t = (double)(fpos + i) / (double)fade_samples;
                double a_tail = cos(t * half_pi);
                double a_head = sin(t * half_pi);
                int32_t mixed = (int32_t)llround((double)tail * a_tail +
                                                 (double)pcm[fpos + i] * a_head);
                if (mixed > 32767) mixed = 32767;
                if (mixed < -32768) mixed = -32768;
                pcm[fpos + i] = (int16_t)mixed;
            }
            fpos += chunk_out;
        }
    }

    /* Encode mono 16 kHz SBC: try 128 kbps (bp=60, 128 B/frame), fallback 72 kbps (bp=32). */
    struct m6_sbc_config scfg = {
        .freq     = M6_SBC_FREQ_16000,
        .blocks   = 16,
        .mode     = M6_SBC_MODE_MONO,
        .alloc    = M6_SBC_ALLOC_LOUDNESS,
        .subbands = 8,
        .bitpool  = 60,
    };
    size_t nframes = aligned_samples / 128u;
    size_t frame_bytes = m6_sbc_frame_bytes(&scfg);
    if (nframes * frame_bytes > M6_BES_MAX_SBC_BYTES) {
        scfg.bitpool = 32;
        frame_bytes = m6_sbc_frame_bytes(&scfg);
    }
    size_t payload_len = nframes * frame_bytes;
    size_t container_len = M6_BES_HEADER_SIZE + payload_len;

    uint8_t *buf = (uint8_t *)calloc(1u, container_len);
    if (!buf) {
        free(pcm);
        return -1;
    }

    struct m6_sbc_encoder enc;
    if (m6_sbc_init(&enc, &scfg) != 0) {
        free(pcm);
        free(buf);
        return -1;
    }

    uint8_t *dst = buf + M6_BES_HEADER_SIZE;
    for (size_t f = 0; f < nframes; f++) {
        int n = m6_sbc_encode(&enc, pcm + f * 128u, 1, dst + f * frame_bytes, frame_bytes);
        if (n != (int)frame_bytes) {
            free(pcm);
            free(buf);
            return -1;
        }
    }
    free(pcm);

    /* Fill 256-byte 0x36363131 container header */
    put_le32(buf + 0, BES_MAGIC_U32);
    buf[4] = 0x00u; /* SBC */
    buf[5] = 0x10u;
    buf[6] = 0x01u;
    put_le64(buf + 8, media_id ? media_id : 0x474142414E573031ULL);
    buf[16] = 0x02u; /* soundType 2 = 16 kHz */
    if (name && name[0]) {
        size_t nlen = strlen(name);
        if (nlen > 63u) nlen = 63u;
        memcpy(buf + 24, name, nlen);
    } else {
        memcpy(buf + 24, "NoiseWall", 9u);
    }
    put_le32(buf + 88, (uint32_t)payload_len);
    put_le32(buf + 92, 128u);
    put_le32(buf + 96, 16000u);
    put_le32(buf + 104, M6_BES_HEADER_SIZE);

    uint16_t pay_crc = m6_bt_crc16_xmodem(buf + M6_BES_HEADER_SIZE, payload_len);
    put_le16(buf + 108, pay_crc);
    uint16_t hdr_crc = m6_bt_crc16_xmodem(buf, 110u);
    put_le16(buf + 110, hdr_crc);

    *out_buf = buf;
    *out_len = container_len;
    return 0;
}

/* ============================================================================
 * BES RFCOMM Uploader State Machine
 * ============================================================================ */

void m6_bes_init(struct m6_bes_uploader *u, m6_bes_send_fn send_cb,
                 m6_bes_progress_fn prog_cb, void *ud)
{
    memset(u, 0, sizeof *u);
    u->send_cb = send_cb;
    u->prog_cb = prog_cb;
    u->ud = ud;
    u->peer_pkt_size = 512u;
}

void m6_bes_set_can_send_cb(struct m6_bes_uploader *u, m6_bes_can_send_fn can_send_cb)
{
    if (u)
        u->can_send_cb = can_send_cb;
}

void m6_bes_reset(struct m6_bes_uploader *u)
{
    if (!u)
        return;
    free(u->file_buf);
    u->file_buf = NULL;
    u->file_len = 0;
    u->file_crc32 = 0;
    u->state = BES_ST_IDLE;
    u->peer_pkt_size = 512u;
    u->seg_start = 0;
    u->send_pos = 0;
    u->seg_retries = 0;
    u->last_pct = 0;
    u->proto_retried = false;
    u->rx_len = 0;
    u->err[0] = '\0';
}

int m6_bes_start_buffer(struct m6_bes_uploader *u,
                        uint8_t *buf, size_t len, uint8_t slot,
                        bool dlc_already_open, uint64_t now_ms)
{
    if (!u || !buf || len < M6_BES_HEADER_SIZE + 16u) {
        free(buf);
        return -1;
    }
    m6_bes_reset(u);
    u->file_buf = buf;
    u->file_len = len;
    u->file_crc32 = m6_bt_crc32_ieee(buf, len);
    u->slot = (slot > 1u) ? 0u : slot;
    u->peer_pkt_size = 512u;
    printf("BES: starting upload (%zu bytes, crc32=0x%08x, slot=%u)\n",
           len, (unsigned)u->file_crc32, (unsigned)u->slot);
    fflush(stdout);
    if (dlc_already_open) {
        bes_send_proto_query(u, now_ms);
    } else {
        bes_enter_state(u, BES_ST_WAIT_DLC, now_ms);
    }
    bes_notify(u);
    return 0;
}

int m6_bes_start_noisewall(struct m6_bes_uploader *u,
                           const struct m6_bes_nw_params *p,
                           const char *name,
                           bool dlc_already_open,
                           uint64_t now_ms)
{
    if (!u || !p)
        return -1;
    uint8_t *buf = NULL;
    size_t len = 0;
    uint64_t media_id = 0x4741424100000000ULL | (uint64_t)(now_ms & 0xFFFFFFFFULL);
    if (m6_bes_build_noisewall_container(p, name, media_id, &buf, &len) != 0) {
        bes_fail(u, "Failed to render Noise Wall SBC");
        return -1;
    }
    return m6_bes_start_buffer(u, buf, len, p->slot, dlc_already_open, now_ms);
}

void m6_bes_cancel(struct m6_bes_uploader *u)
{
    if (!u)
        return;
    bool was_active = m6_bes_is_active(u);
    m6_bes_reset(u);
    if (was_active)
        bes_notify(u);
}

void m6_bes_on_dlc_open(struct m6_bes_uploader *u, uint64_t now_ms)
{
    if (!u || u->state != BES_ST_WAIT_DLC)
        return;
    bes_send_proto_query(u, now_ms);
    bes_notify(u);
}

void m6_bes_on_dlc_closed(struct m6_bes_uploader *u)
{
    if (!u || !m6_bes_is_active(u))
        return;
    bes_fail(u, "BES channel disconnected");
}

static void bes_handle_msg(struct m6_bes_uploader *u, uint8_t op,
                           const uint8_t *pay, size_t plen, uint64_t now_ms)
{
    static const uint8_t BEST[4] = { 'B', 'E', 'S', 'T' };

    if (u->state == BES_ST_WAIT_9A && op == 0x9Au) {
        uint8_t slot_byte = (uint8_t)(10u + u->slot);
        bes_enter_state(u, BES_ST_WAIT_98, now_ms);
        bes_notify(u);
        if (bes_send_msg(u, 0x97u, &slot_byte, 1u) != 0)
            bes_fail(u, "BES slot select failed");
        return;
    }
    if (u->state == BES_ST_WAIT_98 && op == 0x98u) {
        if (plen >= 1u && pay[0] != 1u) {
            bes_fail(u, "Earbuds rejected audio slot");
            return;
        }
        uint8_t z = 0u;
        bes_enter_state(u, BES_ST_WAIT_91, now_ms);
        bes_notify(u);
        if (bes_send_msg(u, 0x90u, &z, 1u) != 0)
            bes_fail(u, "BES begin failed");
        return;
    }
    if (u->state == BES_ST_WAIT_91 && op == 0x91u) {
        if (plen >= 1u && pay[0] != 1u) {
            bes_fail(u, "Earbuds rejected transfer begin");
            return;
        }
        /* 0x8C resume query: BEST + 32B zeros + 1,2,3,4 + crc32(36B) */
        uint8_t msg[44];
        memcpy(msg, BEST, 4u);
        memset(msg + 4, 0, 32u);
        msg[36] = 1u; msg[37] = 2u; msg[38] = 3u; msg[39] = 4u;
        uint32_t crc = m6_bt_crc32_ieee(msg + 4, 36u);
        put_le32(msg + 40, crc);
        bes_enter_state(u, BES_ST_WAIT_8D, now_ms);
        bes_notify(u);
        if (bes_send_msg(u, 0x8Cu, msg, sizeof msg) != 0)
            bes_fail(u, "BES resume query failed");
        return;
    }
    if (u->state == BES_ST_WAIT_8D && op == 0x8Du) {
        uint32_t resume_off = (plen >= 4u) ? get_le32(pay) : 0u;
        if (resume_off > 0u && resume_off < u->file_len) {
            u->seg_start = resume_off;
            u->send_pos = resume_off;
            bes_send_config(u, now_ms);
            bes_notify(u);
        } else {
            /* 0x80 file announce: BEST + file_len_le32 + file_crc32_le32 */
            uint8_t ann[12];
            memcpy(ann, BEST, 4u);
            put_le32(ann + 4, (uint32_t)u->file_len);
            put_le32(ann + 8, u->file_crc32);
            bes_enter_state(u, BES_ST_WAIT_81, now_ms);
            bes_notify(u);
            if (bes_send_msg(u, 0x80u, ann, sizeof ann) != 0)
                bes_fail(u, "BES announce failed");
        }
        return;
    }
    if (u->state == BES_ST_WAIT_81 && op == 0x81u) {
        /* 0x81 payload: BEST (4) + versions (4) + pkt_size u16 LE at payload offset 8 (frame offset 13) */
        if (plen >= 10u) {
            uint16_t psz = get_le16(pay + 8);
            if (psz >= 64u && psz <= 1024u)
                u->peer_pkt_size = psz;
        }
        printf("BES: peer_pkt_size=%u\n", (unsigned)u->peer_pkt_size);
        fflush(stdout);
        bes_send_config(u, now_ms);
        bes_notify(u);
        return;
    }
    if (u->state == BES_ST_WAIT_87 && op == 0x87u) {
        if (plen >= 1u && pay[0] != 1u) {
            bes_fail(u, "Earbuds rejected config");
            return;
        }
        u->seg_retries = 0;
        u->last_tx_ms = 0;
        bes_enter_state(u, BES_ST_SENDING_DATA, now_ms);
        bes_notify(u);
        return;
    }
    if (u->state == BES_ST_WAIT_83 && op == 0x83u) {
        bool ok = (plen >= 1u && pay[0] == 1u);
        if (ok) {
            u->seg_start = u->send_pos;
            u->seg_retries = 0;
            if (u->send_pos >= u->file_len) {
                bes_enter_state(u, BES_ST_WAIT_84, now_ms);
                if (bes_send_msg(u, 0x88u, NULL, 0u) != 0)
                    bes_fail(u, "BES end failed");
            } else {
                bes_enter_state(u, BES_ST_SENDING_DATA, now_ms);
            }
            bes_notify(u);
        } else {
            u->seg_retries++;
            if (u->seg_retries > BES_MAX_SEG_RETRIES) {
                bes_fail(u, "Segment CRC rejected 3 times");
                return;
            }
            u->send_pos = u->seg_start;
            bes_enter_state(u, BES_ST_SENDING_DATA, now_ms);
        }
        return;
    }
    if (u->state == BES_ST_WAIT_84 && op == 0x84u) {
        if (plen >= 1u && pay[0] != 1u) {
            bes_fail(u, "Earbuds rejected audio file");
            return;
        }
        bes_enter_state(u, BES_ST_WAIT_93, now_ms);
        bes_notify(u);
        if (bes_send_msg(u, 0x92u, BEST, 4u) != 0)
            bes_fail(u, "BES activate failed");
        return;
    }
    if (u->state == BES_ST_WAIT_93 && op == 0x93u) {
        if (plen >= 1u && pay[0] != 1u) {
            bes_fail(u, "Earbuds rejected activation");
            return;
        }
        printf("BES: upload complete & activated (%zu bytes)\n", u->file_len);
        fflush(stdout);
        free(u->file_buf);
        u->file_buf = NULL;
        u->state = BES_ST_DONE;
        u->err[0] = '\0';
        bes_notify(u);
        return;
    }
}

void m6_bes_on_rx(struct m6_bes_uploader *u, const uint8_t *data, size_t len, uint64_t now_ms)
{
    if (!u || !data || !len || !m6_bes_is_active(u))
        return;

    printf("BES: RX len=%zu st=%d hex=", len, (int)u->state);
    for (size_t k = 0; k < len && k < 16u; k++)
        printf("%02x ", (unsigned)data[k]);
    printf("\n");
    fflush(stdout);

    /* 0x9A arrives before the 5-byte framed mode is active (accept both raw 0x9A... and framed) */
    if (u->state == BES_ST_WAIT_9A && data[0] == 0x9Au) {
        u->rx_len = 0;
        bes_handle_msg(u, 0x9Au, data + 1, len - 1u, now_ms);
        return;
    }

    for (size_t i = 0; i < len; i++) {
        if (u->rx_len < sizeof u->rx_buf)
            u->rx_buf[u->rx_len++] = data[i];
        else
            u->rx_len = 0;

        while (u->rx_len >= 5u) {
            uint8_t op = u->rx_buf[0];
            uint32_t plen = get_le32(&u->rx_buf[1]);
            if (plen > sizeof(u->rx_buf) - 5u) {
                /* Unframed short reply fallback or desync */
                memmove(u->rx_buf, u->rx_buf + 1, --u->rx_len);
                continue;
            }
            size_t total = 5u + (size_t)plen;
            if (u->rx_len < total)
                break;
            uint8_t pay[512];
            if (plen)
                memcpy(pay, u->rx_buf + 5, plen);
            memmove(u->rx_buf, u->rx_buf + total, u->rx_len - total);
            u->rx_len -= total;
            bes_handle_msg(u, op, pay, plen, now_ms);
        }
    }
}

void m6_bes_tick(struct m6_bes_uploader *u, uint64_t now_ms)
{
    if (!u || !m6_bes_is_active(u))
        return;

    if (u->state == BES_ST_WAIT_9A && !u->proto_retried &&
        u->state_since_ms && now_ms - u->state_since_ms >= BES_PROTO_RETRY_MS) {
        static const uint8_t q[5] = { 0x99u, 0x00u, 0x00u, 0x00u, 0x01u };
        u->proto_retried = true;
        printf("BES: retrying proto query (99 00 00 00 01)\n");
        fflush(stdout);
        (void)bes_send_raw(u, q, sizeof q);
        return;
    }

    if (u->state != BES_ST_SENDING_DATA) {
        if (u->state_since_ms && now_ms - u->state_since_ms >= BES_STEP_TIMEOUT_MS) {
            char msg[64];
            if (u->state == BES_ST_WAIT_DLC)
                snprintf(msg, sizeof msg, "BES upload channel not available");
            else if (u->state == BES_ST_WAIT_9A)
                snprintf(msg, sizeof msg, "No BES handshake reply (both buds out?)");
            else
                snprintf(msg, sizeof msg, "Timed out: %s", m6_bes_step_str(u->state));
            bes_fail(u, msg);
        }
        return;
    }

    if (u->state_since_ms && now_ms - u->state_since_ms >= BES_STEP_TIMEOUT_MS) {
        bes_fail(u, "Upload stalled waiting for RFCOMM credits");
        return;
    }

    if (u->last_tx_ms && now_ms - u->last_tx_ms < BES_CHUNK_PACE_MS)
        return;

    size_t max_pkt = (u->peer_pkt_size > 1u) ? (size_t)(u->peer_pkt_size - 1u) : 511u;
    if (max_pkt > 512u) max_pkt = 512u;
    size_t chunk_cap = (max_pkt > 8u) ? (max_pkt - 4u) : 128u;
    if (chunk_cap > 507u) chunk_cap = 507u;

    size_t seg_end = u->seg_start + M6_BES_SEG_SIZE;
    if (seg_end > u->file_len)
        seg_end = u->file_len;

    if (u->send_pos < seg_end) {
        size_t chunk = seg_end - u->send_pos;
        if (chunk > chunk_cap) chunk = chunk_cap;
        if (u->can_send_cb && !u->can_send_cb(5u + chunk, u->ud))
            return;
        if (bes_send_msg(u, 0x85u, u->file_buf + u->send_pos, chunk) != 0) {
            bes_fail(u, "BES chunk send failed");
            return;
        }
        u->send_pos += chunk;
        u->last_tx_ms = now_ms;
        u->state_since_ms = now_ms;
        int pct = (u->file_len > 0) ? (int)((u->send_pos * 100u) / u->file_len) : 0;
        if (pct > 99) pct = 99;
        if (pct != u->last_pct)
            bes_notify(u);
    }

    if (u->send_pos >= seg_end) {
        if (u->can_send_cb && !u->can_send_cb(13u, u->ud))
            return;
        static const uint8_t BEST[4] = { 'B', 'E', 'S', 'T' };
        uint32_t seg_crc = m6_bt_crc32_ieee(u->file_buf + u->seg_start,
                                            u->send_pos - u->seg_start);
        uint8_t chk[8];
        memcpy(chk, BEST, 4u);
        put_le32(chk + 4, seg_crc);
        bes_enter_state(u, BES_ST_WAIT_83, now_ms);
        bes_notify(u);
        if (bes_send_msg(u, 0x82u, chk, sizeof chk) != 0)
            bes_fail(u, "BES segment check failed");
    }
}

bool m6_bes_is_active(const struct m6_bes_uploader *u)
{
    if (!u)
        return false;
    return u->state != BES_ST_IDLE && u->state != BES_ST_DONE && u->state != BES_ST_ERROR;
}

const char *m6_bes_state_str(enum m6_bes_state st)
{
    switch (st) {
    case BES_ST_IDLE:         return "idle";
    case BES_ST_WAIT_DLC:
    case BES_ST_WAIT_9A:
    case BES_ST_WAIT_98:
    case BES_ST_WAIT_91:
    case BES_ST_WAIT_8D:
    case BES_ST_WAIT_81:
    case BES_ST_WAIT_87:
    case BES_ST_SENDING_DATA:
    case BES_ST_WAIT_83:
    case BES_ST_WAIT_84:
    case BES_ST_WAIT_93:      return "uploading";
    case BES_ST_DONE:         return "done";
    case BES_ST_ERROR:        return "error";
    }
    return "idle";
}

const char *m6_bes_step_str(enum m6_bes_state st)
{
    switch (st) {
    case BES_ST_IDLE:         return "Idle";
    case BES_ST_WAIT_DLC:     return "Opening BES channel";
    case BES_ST_WAIT_9A:      return "BES handshake";
    case BES_ST_WAIT_98:      return "Selecting audio slot";
    case BES_ST_WAIT_91:      return "Starting transfer";
    case BES_ST_WAIT_8D:      return "Checking resume offset";
    case BES_ST_WAIT_81:      return "Announcing audio file";
    case BES_ST_WAIT_87:      return "Configuring transfer";
    case BES_ST_SENDING_DATA: return "Uploading Noise Wall";
    case BES_ST_WAIT_83:      return "Verifying segment";
    case BES_ST_WAIT_84:      return "Finalizing audio";
    case BES_ST_WAIT_93:      return "Activating on earbuds";
    case BES_ST_DONE:         return "Upload complete";
    case BES_ST_ERROR:        return "Upload failed";
    }
    return "Uploading";
}
