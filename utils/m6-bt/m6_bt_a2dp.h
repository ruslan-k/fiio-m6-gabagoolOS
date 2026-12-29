/*
 * Clean-room Bluetooth AVDTP 1.3 + A2DP Source state machine and RTP SBC
 * media sender for FiiO M6.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_A2DP_H
#define M6_BT_A2DP_H

#include "m6_bt_l2cap.h"
#include "m6_sbc.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum m6_a2dp_state {
    A2DP_IDLE = 0,
    A2DP_WAIT_SIG_L2CAP,
    A2DP_DISCOVER,
    A2DP_GET_CAPS,
    A2DP_SET_CONFIG,
    A2DP_OPEN,
    A2DP_WAIT_MEDIA_L2CAP,
    A2DP_STARTING,
    A2DP_STREAMING,
    A2DP_SUSPENDED,
    A2DP_CLOSING,
};

#define M6_A2DP_MAX_SEIDS 32

struct m6_bt_a2dp {
    struct m6_bt_l2cap *l2;
    enum m6_a2dp_state state;

    struct m6_l2cap_ch *sig_ch;
    struct m6_l2cap_ch *media_ch;

    uint8_t tx_label;
    uint8_t local_seid;
    uint8_t remote_seid;

    /* Candidate sink SEIDs discovered from peer */
    uint8_t sink_seids[M6_A2DP_MAX_SEIDS];
    int     sink_count;
    int     sink_idx;
    bool    used_get_all_caps;

    /* Negotiated SBC configuration & encoder */
    struct m6_sbc_config  sbc_cfg;
    struct m6_sbc_encoder sbc_enc;
    uint8_t  sbc_cap_bytes[4];
    unsigned sample_rate_hz;
    size_t   sbc_frame_bytes;
    size_t   sbc_pcm_frames;
    size_t   max_frames_per_pkt;

    /* RTP state */
    uint16_t rtp_seq;
    uint32_t rtp_ts;
    uint32_t rtp_ssrc;

    /* Optional callbacks */
    void (*on_streaming)(struct m6_bt_a2dp *a2dp, bool streaming, void *ud);
    void (*on_failed)(struct m6_bt_a2dp *a2dp, void *ud);
    void *ud;
};

void m6_a2dp_init(struct m6_bt_a2dp *a2dp, struct m6_bt_l2cap *l2,
                  void (*on_streaming)(struct m6_bt_a2dp *, bool, void *),
                  void (*on_failed)(struct m6_bt_a2dp *, void *),
                  void *ud);
void m6_a2dp_reset(struct m6_bt_a2dp *a2dp);

/* Start outgoing A2DP Source connection (call after ACL encrypted) */
int  m6_a2dp_start_connect(struct m6_bt_a2dp *a2dp);

/* Cleanly stop & release stream (e.g. SIGUSR1 hangup) */
void m6_a2dp_hangup(struct m6_bt_a2dp *a2dp);

/* L2CAP hooks */
void m6_a2dp_on_l2cap_open(struct m6_bt_a2dp *a2dp, struct m6_l2cap_ch *ch);
void m6_a2dp_on_l2cap_closed(struct m6_bt_a2dp *a2dp, struct m6_l2cap_ch *ch, uint16_t reason);
void m6_a2dp_on_l2cap_data(struct m6_bt_a2dp *a2dp, struct m6_l2cap_ch *ch,
                           const uint8_t *data, size_t len);

/* Encode `num_frames` SBC frames from `pcm` (interleaved S16_LE stereo) and
 * send one RTP media packet over the open media L2CAP channel.
 * Returns 0 on success, -1 if not streaming or ACL TX credits unavailable. */
int  m6_a2dp_send_pcm_packet(struct m6_bt_a2dp *a2dp, const int16_t *pcm, size_t num_frames);

#endif /* M6_BT_A2DP_H */
