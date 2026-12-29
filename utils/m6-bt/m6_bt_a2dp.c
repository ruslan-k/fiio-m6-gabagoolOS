/*
 * Clean-room Bluetooth AVDTP 1.3 + A2DP Source state machine and RTP SBC
 * media sender for FiiO M6.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_a2dp.h"

#include <stdio.h>
#include <string.h>

/* AVDTP Message Types */
#define AVDTP_MSG_CMD         0x00u
#define AVDTP_MSG_GEN_REJ     0x01u
#define AVDTP_MSG_RSP_ACCEPT  0x02u
#define AVDTP_MSG_RSP_REJECT  0x03u

/* AVDTP Signal Identifiers */
#define AVDTP_SI_DISCOVER             0x01u
#define AVDTP_SI_GET_CAPABILITIES     0x02u
#define AVDTP_SI_SET_CONFIGURATION    0x03u
#define AVDTP_SI_GET_CONFIGURATION    0x04u
#define AVDTP_SI_RECONFIGURE          0x05u
#define AVDTP_SI_OPEN                 0x06u
#define AVDTP_SI_START                0x07u
#define AVDTP_SI_CLOSE                0x08u
#define AVDTP_SI_SUSPEND              0x09u
#define AVDTP_SI_ABORT                0x0Au
#define AVDTP_SI_GET_ALL_CAPABILITIES 0x0Cu

/* AVDTP Service Categories */
#define AVDTP_CAT_MEDIA_TRANSPORT 0x01u
#define AVDTP_CAT_MEDIA_CODEC     0x07u

/* A2DP SBC Capability Bitmasks */
#define SBC_FREQ_16K   0x80u
#define SBC_FREQ_32K   0x40u
#define SBC_FREQ_44K   0x20u
#define SBC_FREQ_48K   0x10u

#define SBC_MODE_MONO  0x08u
#define SBC_MODE_DUAL  0x04u
#define SBC_MODE_STER  0x02u
#define SBC_MODE_JOINT 0x01u

#define SBC_BLK_4      0x80u
#define SBC_BLK_8      0x40u
#define SBC_BLK_12     0x20u
#define SBC_BLK_16     0x10u

#define SBC_SB_4       0x08u
#define SBC_SB_8       0x04u

#define SBC_ALLOC_SNR  0x02u
#define SBC_ALLOC_LOUD 0x01u

static inline void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static inline void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint8_t next_tx_label(struct m6_bt_a2dp *a2dp)
{
    a2dp->tx_label = (uint8_t)((a2dp->tx_label + 1u) & 0x0Fu);
    return a2dp->tx_label;
}

static int avdtp_send(struct m6_bt_a2dp *a2dp, uint8_t label, uint8_t msg_type,
                      uint8_t sig_id, const uint8_t *params, size_t plen)
{
    if (!a2dp->sig_ch || a2dp->sig_ch->state != L2CAP_CH_OPEN)
        return -1;
    uint8_t buf[64];
    if (2u + plen > sizeof buf)
        return -1;
    buf[0] = (uint8_t)((label << 4) | (msg_type & 0x03u));
    buf[1] = sig_id & 0x3Fu;
    if (plen && params)
        memcpy(&buf[2], params, plen);
    return m6_l2cap_send(a2dp->l2, a2dp->sig_ch, buf, 2u + plen);
}

static void a2dp_update_framing(struct m6_bt_a2dp *a2dp)
{
    a2dp->sbc_frame_bytes = m6_sbc_frame_bytes(&a2dp->sbc_cfg);
    a2dp->sbc_pcm_frames = m6_sbc_pcm_frames(&a2dp->sbc_cfg);
    /* Keep every RTP packet inside ONE unfragmented HCI ACL packet (<= acl_mtu - 4)
     * and within peer's L2CAP media MTU! */
    size_t mtu = a2dp->media_ch ? a2dp->media_ch->remote_mtu : 672u;
    size_t acl_cap = (a2dp->l2 && a2dp->l2->hci && a2dp->l2->hci->acl_mtu > 20u)
                         ? (size_t)(a2dp->l2->hci->acl_mtu - 4u)
                         : 672u;
    if (mtu > acl_cap) mtu = acl_cap;
    if (mtu > 1000u) mtu = 1000u;
    size_t avail = (mtu > 13u) ? (mtu - 13u) : 0u; /* 12-byte RTP + 1-byte SBC hdr */
    size_t n = (a2dp->sbc_frame_bytes > 0) ? (avail / a2dp->sbc_frame_bytes) : 0u;
    if (n > 15u) n = 15u; /* 4-bit num_frames field in SBC media payload header */
    if (n < 1u) n = 1u;
    a2dp->max_frames_per_pkt = n;
}

static bool a2dp_select_sbc(struct m6_bt_a2dp *a2dp, const uint8_t peer_cap[4])
{
    uint8_t b0 = peer_cap[0];
    uint8_t b1 = peer_cap[1];
    uint8_t min_bp = peer_cap[2];
    uint8_t max_bp = peer_cap[3];

    struct m6_sbc_config cfg;
    memset(&cfg, 0, sizeof cfg);
    uint8_t sel0 = 0, sel1 = 0;

    /* Prefer 44100 Hz (M6 native FIFO rate), fallback to 48000 Hz */
    if (b0 & SBC_FREQ_44K) {
        cfg.freq = M6_SBC_FREQ_44100;
        a2dp->sample_rate_hz = 44100u;
        sel0 |= SBC_FREQ_44K;
    } else if (b0 & SBC_FREQ_48K) {
        cfg.freq = M6_SBC_FREQ_48000;
        a2dp->sample_rate_hz = 48000u;
        sel0 |= SBC_FREQ_48K;
    } else {
        return false;
    }

    /* Prefer Joint Stereo -> Stereo -> Dual -> Mono */
    if (b0 & SBC_MODE_JOINT) {
        cfg.mode = M6_SBC_MODE_JOINT_STEREO; sel0 |= SBC_MODE_JOINT;
    } else if (b0 & SBC_MODE_STER) {
        cfg.mode = M6_SBC_MODE_STEREO; sel0 |= SBC_MODE_STER;
    } else if (b0 & SBC_MODE_DUAL) {
        cfg.mode = M6_SBC_MODE_DUAL_CHANNEL; sel0 |= SBC_MODE_DUAL;
    } else if (b0 & SBC_MODE_MONO) {
        cfg.mode = M6_SBC_MODE_MONO; sel0 |= SBC_MODE_MONO;
    } else {
        return false;
    }

    /* Prefer 16 blocks -> 12 -> 8 -> 4 */
    if (b1 & SBC_BLK_16)      { cfg.blocks = 16; sel1 |= SBC_BLK_16; }
    else if (b1 & SBC_BLK_12) { cfg.blocks = 12; sel1 |= SBC_BLK_12; }
    else if (b1 & SBC_BLK_8)  { cfg.blocks = 8;  sel1 |= SBC_BLK_8; }
    else if (b1 & SBC_BLK_4)  { cfg.blocks = 4;  sel1 |= SBC_BLK_4; }
    else return false;

    /* Prefer 8 subbands -> 4 */
    if (b1 & SBC_SB_8)      { cfg.subbands = 8; sel1 |= SBC_SB_8; }
    else if (b1 & SBC_SB_4) { cfg.subbands = 4; sel1 |= SBC_SB_4; }
    else return false;

    /* Prefer Loudness -> SNR */
    if (b1 & SBC_ALLOC_LOUD)     { cfg.alloc = M6_SBC_ALLOC_LOUDNESS; sel1 |= SBC_ALLOC_LOUD; }
    else if (b1 & SBC_ALLOC_SNR) { cfg.alloc = M6_SBC_ALLOC_SNR;      sel1 |= SBC_ALLOC_SNR; }
    else return false;

    /* Bitpool: A2DP High Quality = 53 (328 kbps @ 44.1 kHz Joint Stereo) */
    if (min_bp < 2u) min_bp = 2u;
    if (max_bp > 53u) max_bp = 53u;
    if (max_bp < min_bp) max_bp = min_bp;
    cfg.bitpool = max_bp;

    if (m6_sbc_init(&a2dp->sbc_enc, &cfg) != 0)
        return false;

    a2dp->sbc_cfg = cfg;
    a2dp->sbc_cap_bytes[0] = sel0;
    a2dp->sbc_cap_bytes[1] = sel1;
    a2dp->sbc_cap_bytes[2] = min_bp;
    a2dp->sbc_cap_bytes[3] = max_bp;
    a2dp_update_framing(a2dp);
    return true;
}

static void a2dp_query_next_seid(struct m6_bt_a2dp *a2dp)
{
    if (a2dp->sink_idx >= a2dp->sink_count) {
        printf("A2DP Source: Connection failed (no SBC sink SEID found)\n");
        fflush(stdout);
        a2dp->state = A2DP_IDLE;
        if (a2dp->on_failed) a2dp->on_failed(a2dp, a2dp->ud);
        return;
    }
    uint8_t seid = a2dp->sink_seids[a2dp->sink_idx];
    uint8_t p[1] = { (uint8_t)(seid << 2) };
    a2dp->state = A2DP_GET_CAPS;
    a2dp->used_get_all_caps = true;
    avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_GET_ALL_CAPABILITIES, p, 1);
}

/* ---- Handle Incoming AVDTP Commands (when peer initiates) ---- */

static void avdtp_on_command(struct m6_bt_a2dp *a2dp, uint8_t label, uint8_t sig_id,
                             const uint8_t *p, size_t plen)
{
    switch (sig_id) {
    case AVDTP_SI_DISCOVER: {
        uint8_t in_use = (a2dp->state >= A2DP_OPEN) ? 1u : 0u;
        uint8_t rsp[2] = {
            (uint8_t)((a2dp->local_seid << 2) | (in_use << 1)),
            0x00u /* media_type=Audio(0), tsep=SRC(0) */
        };
        avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, rsp, 2);
        break;
    }

    case AVDTP_SI_GET_CAPABILITIES:
    case AVDTP_SI_GET_ALL_CAPABILITIES: {
        uint8_t rsp[10] = {
            AVDTP_CAT_MEDIA_TRANSPORT, 0x00u,
            AVDTP_CAT_MEDIA_CODEC, 0x06u,
            0x00u, /* Audio */
            0x00u, /* SBC */
            (uint8_t)(SBC_FREQ_44K | SBC_FREQ_48K | SBC_MODE_MONO | SBC_MODE_DUAL | SBC_MODE_STER | SBC_MODE_JOINT),
            (uint8_t)(SBC_BLK_4 | SBC_BLK_8 | SBC_BLK_12 | SBC_BLK_16 | SBC_SB_4 | SBC_SB_8 | SBC_ALLOC_SNR | SBC_ALLOC_LOUD),
            2u, 53u
        };
        avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, rsp, sizeof rsp);
        break;
    }

    case AVDTP_SI_SET_CONFIGURATION: {
        if (plen < 2) break;
        a2dp->remote_seid = (uint8_t)(p[1] >> 2);
        /* Find SBC codec config in capabilities */
        size_t o = 2;
        bool ok = false;
        while (o + 2u <= plen) {
            uint8_t cat = p[o];
            uint8_t losc = p[o + 1];
            if (o + 2u + losc > plen) break;
            if (cat == AVDTP_CAT_MEDIA_CODEC && losc >= 6 &&
                p[o + 2] == 0x00u && p[o + 3] == 0x00u) {
                ok = a2dp_select_sbc(a2dp, &p[o + 4]);
            }
            o += 2u + losc;
        }
        if (ok) {
            a2dp->state = A2DP_OPEN;
            avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, NULL, 0);
        } else {
            uint8_t rej[2] = { AVDTP_CAT_MEDIA_CODEC, 0xC1u }; /* Unsupported config */
            avdtp_send(a2dp, label, AVDTP_MSG_RSP_REJECT, sig_id, rej, 2);
        }
        break;
    }

    case AVDTP_SI_OPEN:
        a2dp->state = A2DP_WAIT_MEDIA_L2CAP;
        avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, NULL, 0);
        break;

    case AVDTP_SI_START:
        if ((a2dp->state != A2DP_OPEN && a2dp->state != A2DP_SUSPENDED) ||
            a2dp->sbc_pcm_frames == 0 || !a2dp->media_ch ||
            a2dp->media_ch->state != L2CAP_CH_OPEN) {
            uint8_t rej[1] = { 0x31u }; /* BAD_STATE */
            avdtp_send(a2dp, label, AVDTP_MSG_RSP_REJECT, sig_id, rej, 1);
            break;
        }
        a2dp->state = A2DP_STREAMING;
        a2dp_update_framing(a2dp);
        avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, NULL, 0);
        printf("A2DP Source: Stream started (peer start, %u Hz, bp=%u, %zu f/pkt)\n",
               a2dp->sample_rate_hz, (unsigned)a2dp->sbc_cfg.bitpool, a2dp->max_frames_per_pkt);
        fflush(stdout);
        if (a2dp->on_streaming) a2dp->on_streaming(a2dp, true, a2dp->ud);
        break;

    case AVDTP_SI_SUSPEND:
        a2dp->state = A2DP_SUSPENDED;
        avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, NULL, 0);
        printf("A2DP Source: Stream paused\n");
        fflush(stdout);
        if (a2dp->on_streaming) a2dp->on_streaming(a2dp, false, a2dp->ud);
        break;

    case AVDTP_SI_CLOSE:
    case AVDTP_SI_ABORT:
        a2dp->state = A2DP_IDLE;
        avdtp_send(a2dp, label, AVDTP_MSG_RSP_ACCEPT, sig_id, NULL, 0);
        printf("A2DP Source: Stream released\n");
        fflush(stdout);
        if (a2dp->on_streaming) a2dp->on_streaming(a2dp, false, a2dp->ud);
        break;

    default:
        avdtp_send(a2dp, label, AVDTP_MSG_GEN_REJ, sig_id, NULL, 0);
        break;
    }
}

/* ---- Handle Outgoing AVDTP Responses ---- */

static void avdtp_on_response(struct m6_bt_a2dp *a2dp, uint8_t msg_type, uint8_t sig_id,
                              const uint8_t *p, size_t plen)
{
    if (msg_type != AVDTP_MSG_RSP_ACCEPT) {
        /* AVDTP 1.2 speakers reject GET_ALL_CAPABILITIES (0x0C): fall back to 0x02 */
        if (a2dp->state == A2DP_GET_CAPS && sig_id == AVDTP_SI_GET_ALL_CAPABILITIES &&
            a2dp->used_get_all_caps) {
            a2dp->used_get_all_caps = false;
            uint8_t seid = a2dp->sink_seids[a2dp->sink_idx];
            uint8_t rp[1] = { (uint8_t)(seid << 2) };
            avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_GET_CAPABILITIES, rp, 1);
            return;
        }
        if (a2dp->state == A2DP_GET_CAPS) {
            a2dp->sink_idx++;
            a2dp_query_next_seid(a2dp);
            return;
        }
        printf("A2DP Source: Connection failed (AVDTP sig=0x%02x msg=%u err=0x%02x)\n",
               sig_id, msg_type, plen ? p[0] : 0);
        fflush(stdout);
        a2dp->state = A2DP_IDLE;
        if (a2dp->on_failed) a2dp->on_failed(a2dp, a2dp->ud);
        return;
    }

    switch (sig_id) {
    case AVDTP_SI_DISCOVER: {
        a2dp->sink_count = 0;
        a2dp->sink_idx = 0;
        for (size_t i = 0; i + 2u <= plen && a2dp->sink_count < M6_A2DP_MAX_SEIDS; i += 2u) {
            uint8_t seid = (uint8_t)(p[i] >> 2);
            uint8_t in_use = (uint8_t)((p[i] >> 1) & 1u);
            uint8_t media_type = (uint8_t)(p[i + 1] >> 4);
            uint8_t tsep = (uint8_t)((p[i + 1] >> 3) & 1u);
            printf("A2DP SEP seid=%u in_use=%u media=%u tsep=%s\n",
                   seid, in_use, media_type, tsep ? "SNK" : "SRC");
            if (media_type == 0 && tsep == 1 && !in_use && seid != 0)
                a2dp->sink_seids[a2dp->sink_count++] = seid;
        }
        fflush(stdout);
        a2dp_query_next_seid(a2dp);
        break;
    }

    case AVDTP_SI_GET_ALL_CAPABILITIES:
    case AVDTP_SI_GET_CAPABILITIES: {
        if (a2dp->state != A2DP_GET_CAPS || a2dp->sink_idx >= a2dp->sink_count)
            break;
        size_t o = 0;
        bool found_sbc = false;
        while (o + 2u <= plen) {
            uint8_t cat = p[o];
            uint8_t losc = p[o + 1];
            if (o + 2u + losc > plen) break;
            if (cat == AVDTP_CAT_MEDIA_CODEC && losc >= 6 &&
                p[o + 2] == 0x00u && p[o + 3] == 0x00u) {
                if (a2dp_select_sbc(a2dp, &p[o + 4])) {
                    found_sbc = true;
                    break;
                }
            }
            o += 2u + losc;
        }
        if (!found_sbc) {
            a2dp->sink_idx++;
            a2dp_query_next_seid(a2dp);
            break;
        }
        a2dp->remote_seid = a2dp->sink_seids[a2dp->sink_idx];
        printf("A2DP Source: Configured SBC seid=%u rate=%u mode=%u blk=%u sb=%u bp=%u frame=%zuB\n",
               a2dp->remote_seid, a2dp->sample_rate_hz,
               (unsigned)a2dp->sbc_cfg.mode, (unsigned)a2dp->sbc_cfg.blocks,
               (unsigned)a2dp->sbc_cfg.subbands, (unsigned)a2dp->sbc_cfg.bitpool,
               a2dp->sbc_frame_bytes);
        fflush(stdout);

        uint8_t cfg[12] = {
            (uint8_t)(a2dp->remote_seid << 2),
            (uint8_t)(a2dp->local_seid << 2),
            AVDTP_CAT_MEDIA_TRANSPORT, 0x00u,
            AVDTP_CAT_MEDIA_CODEC, 0x06u,
            0x00u, /* Audio */
            0x00u, /* SBC */
            a2dp->sbc_cap_bytes[0],
            a2dp->sbc_cap_bytes[1],
            a2dp->sbc_cap_bytes[2],
            a2dp->sbc_cap_bytes[3],
        };
        a2dp->state = A2DP_SET_CONFIG;
        avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_SET_CONFIGURATION, cfg, sizeof cfg);
        break;
    }

    case AVDTP_SI_SET_CONFIGURATION: {
        uint8_t op[1] = { (uint8_t)(a2dp->remote_seid << 2) };
        a2dp->state = A2DP_OPEN;
        avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_OPEN, op, 1);
        break;
    }

    case AVDTP_SI_OPEN: {
        a2dp->state = A2DP_WAIT_MEDIA_L2CAP;
        a2dp->media_ch = m6_l2cap_connect(a2dp->l2, L2CAP_PSM_AVDTP, 1017u);
        if (!a2dp->media_ch) {
            printf("A2DP Source: Connection failed (media L2CAP alloc)\n");
            fflush(stdout);
            a2dp->state = A2DP_IDLE;
            if (a2dp->on_failed) a2dp->on_failed(a2dp, a2dp->ud);
        }
        break;
    }

    case AVDTP_SI_START: {
        a2dp->state = A2DP_STREAMING;
        a2dp_update_framing(a2dp);
        printf("A2DP Source: Stream started (%u Hz, bp=%u, %zu frames/pkt, %zu B/pkt)\n",
               a2dp->sample_rate_hz, (unsigned)a2dp->sbc_cfg.bitpool,
               a2dp->max_frames_per_pkt,
               13u + a2dp->max_frames_per_pkt * a2dp->sbc_frame_bytes);
        fflush(stdout);
        if (a2dp->on_streaming) a2dp->on_streaming(a2dp, true, a2dp->ud);
        break;
    }

    case AVDTP_SI_CLOSE: {
        a2dp->state = A2DP_IDLE;
        printf("A2DP Source: Stream released\n");
        fflush(stdout);
        if (a2dp->media_ch) m6_l2cap_disconnect(a2dp->l2, a2dp->media_ch);
        if (a2dp->sig_ch)   m6_l2cap_disconnect(a2dp->l2, a2dp->sig_ch);
        if (a2dp->on_streaming) a2dp->on_streaming(a2dp, false, a2dp->ud);
        break;
    }

    default:
        break;
    }
}

/* ---- Public API ---- */

void m6_a2dp_init(struct m6_bt_a2dp *a2dp, struct m6_bt_l2cap *l2,
                  void (*on_streaming)(struct m6_bt_a2dp *, bool, void *),
                  void (*on_failed)(struct m6_bt_a2dp *, void *),
                  void *ud)
{
    memset(a2dp, 0, sizeof *a2dp);
    a2dp->l2 = l2;
    a2dp->local_seid = 1u;
    a2dp->rtp_ssrc = 0x00000001u;
    a2dp->on_streaming = on_streaming;
    a2dp->on_failed = on_failed;
    a2dp->ud = ud;
}

void m6_a2dp_reset(struct m6_bt_a2dp *a2dp)
{
    bool was_streaming = (a2dp->state == A2DP_STREAMING);
    a2dp->state = A2DP_IDLE;
    a2dp->sig_ch = NULL;
    a2dp->media_ch = NULL;
    a2dp->sink_count = 0;
    a2dp->sink_idx = 0;
    if (was_streaming && a2dp->on_streaming)
        a2dp->on_streaming(a2dp, false, a2dp->ud);
}

int m6_a2dp_start_connect(struct m6_bt_a2dp *a2dp)
{
    if (a2dp->sig_ch && a2dp->sig_ch->state == L2CAP_CH_OPEN) {
        a2dp->state = A2DP_DISCOVER;
        return avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_DISCOVER, NULL, 0);
    }
    a2dp->state = A2DP_WAIT_SIG_L2CAP;
    a2dp->sig_ch = m6_l2cap_connect(a2dp->l2, L2CAP_PSM_AVDTP, 1017u);
    return a2dp->sig_ch ? 0 : -1;
}

void m6_a2dp_hangup(struct m6_bt_a2dp *a2dp)
{
    if (a2dp->state == A2DP_STREAMING || a2dp->state == A2DP_SUSPENDED || a2dp->state == A2DP_OPEN) {
        uint8_t cp[1] = { (uint8_t)(a2dp->remote_seid << 2) };
        a2dp->state = A2DP_CLOSING;
        avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_CLOSE, cp, 1);
    } else {
        if (a2dp->media_ch) m6_l2cap_disconnect(a2dp->l2, a2dp->media_ch);
        if (a2dp->sig_ch)   m6_l2cap_disconnect(a2dp->l2, a2dp->sig_ch);
        m6_a2dp_reset(a2dp);
    }
}

void m6_a2dp_on_l2cap_open(struct m6_bt_a2dp *a2dp, struct m6_l2cap_ch *ch)
{
    if (ch->psm != L2CAP_PSM_AVDTP)
        return;

    if (!a2dp->sig_ch || ch == a2dp->sig_ch) {
        a2dp->sig_ch = ch;
        if (a2dp->state == A2DP_WAIT_SIG_L2CAP || a2dp->state == A2DP_IDLE) {
            a2dp->state = A2DP_DISCOVER;
            avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_DISCOVER, NULL, 0);
        }
    } else if (!a2dp->media_ch || ch == a2dp->media_ch) {
        a2dp->media_ch = ch;
        a2dp_update_framing(a2dp);
        if (a2dp->state == A2DP_WAIT_MEDIA_L2CAP) {
            uint8_t sp[1] = { (uint8_t)(a2dp->remote_seid << 2) };
            a2dp->state = A2DP_STARTING;
            avdtp_send(a2dp, next_tx_label(a2dp), AVDTP_MSG_CMD, AVDTP_SI_START, sp, 1);
        }
    }
}

void m6_a2dp_on_l2cap_closed(struct m6_bt_a2dp *a2dp, struct m6_l2cap_ch *ch, uint16_t reason)
{
    (void)reason;
    if (a2dp->media_ch && ch->lcid == a2dp->media_ch->lcid) {
        a2dp->media_ch = NULL;
        if (a2dp->state == A2DP_STREAMING) {
            a2dp->state = A2DP_OPEN;
            printf("A2DP Source: Stream released\n");
            fflush(stdout);
            if (a2dp->on_streaming) a2dp->on_streaming(a2dp, false, a2dp->ud);
        }
    } else if (a2dp->sig_ch && ch->lcid == a2dp->sig_ch->lcid) {
        bool was_connecting = (a2dp->state != A2DP_IDLE && a2dp->state != A2DP_STREAMING);
        a2dp->sig_ch = NULL;
        a2dp->media_ch = NULL;
        bool was_streaming = (a2dp->state == A2DP_STREAMING);
        a2dp->state = A2DP_IDLE;
        printf("A2DP Source: Signaling released\n");
        fflush(stdout);
        if (was_streaming && a2dp->on_streaming) a2dp->on_streaming(a2dp, false, a2dp->ud);
        if (was_connecting && a2dp->on_failed) a2dp->on_failed(a2dp, a2dp->ud);
    }
}

void m6_a2dp_on_l2cap_data(struct m6_bt_a2dp *a2dp, struct m6_l2cap_ch *ch,
                           const uint8_t *data, size_t len)
{
    if (!a2dp->sig_ch || ch->lcid != a2dp->sig_ch->lcid || len < 2)
        return;
    uint8_t label = (uint8_t)(data[0] >> 4);
    uint8_t ptype = (uint8_t)((data[0] >> 2) & 0x03u);
    uint8_t mtype = (uint8_t)(data[0] & 0x03u);
    uint8_t sig_id = (uint8_t)(data[1] & 0x3Fu);
    if (ptype != 0)
        return; /* Single AVDTP signaling packet */
    if (mtype == AVDTP_MSG_CMD)
        avdtp_on_command(a2dp, label, sig_id, data + 2, len - 2);
    else
        avdtp_on_response(a2dp, mtype, sig_id, data + 2, len - 2);
}

int m6_a2dp_send_pcm_packet(struct m6_bt_a2dp *a2dp, const int16_t *pcm, size_t num_frames)
{
    if (a2dp->state != A2DP_STREAMING || !a2dp->media_ch ||
        a2dp->media_ch->state != L2CAP_CH_OPEN || num_frames == 0 || num_frames > 15u)
        return -1;

    size_t total_bytes = 13u + num_frames * a2dp->sbc_frame_bytes;
    uint8_t pkt[1024];
    if (total_bytes > sizeof pkt)
        return -1;

    /* Verify HCI controller has ACL TX credits so media never backs up the queue */
    size_t acl_mtu = a2dp->l2->hci->acl_mtu;
    size_t frags = (total_bytes + 4u + acl_mtu - 1u) / acl_mtu;
    if (!m6_hci_acl_can_send(a2dp->l2->hci, frags))
        return -1;

    /* 12-byte RTP v2 header */
    pkt[0] = 0x80u;
    pkt[1] = 0x60u;
    put_be16(&pkt[2], a2dp->rtp_seq++);
    put_be32(&pkt[4], a2dp->rtp_ts);
    put_be32(&pkt[8], a2dp->rtp_ssrc);
    /* 1-byte SBC Media Payload Header (non-fragmented) */
    pkt[12] = (uint8_t)(num_frames & 0x0Fu);

    size_t off = 13u;
    for (size_t f = 0; f < num_frames; f++) {
        int n = m6_sbc_encode(&a2dp->sbc_enc,
                              pcm + f * a2dp->sbc_pcm_frames * 2u,
                              2,
                              &pkt[off],
                              sizeof(pkt) - off);
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }

    int rc = m6_l2cap_send(a2dp->l2, a2dp->media_ch, pkt, off);
    if (rc == 0)
        a2dp->rtp_ts += (uint32_t)(num_frames * a2dp->sbc_pcm_frames);
    return rc;
}
