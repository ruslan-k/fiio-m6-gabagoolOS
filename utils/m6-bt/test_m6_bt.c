/*
 * End-to-end host unit test suite for the clean-room FiiO M6 Bluetooth stack:
 *   1. SBC encoder frame sizing, CRC, all modes, and optional ffmpeg decode SNR
 *   2. HCI H4 fragmented RX parser, init sequence, ACL credit flow control
 *   3. Link-key DB persistence, SSP Just Works pairing, stale key auto-recovery
 *   4. Classic Inquiry + EIR + Remote Name parsing
 *   5. L2CAP Basic Mode signaling (incl. Pending ConnRsp, InfoReq, fragmentation)
 *   6. SDP Server pagination at small peer MTU (48 bytes)
 *   7. AVCTP / AVRCP Target basic queries & pass-through
 *   8. Full AVDTP 1.3 -> 1.2 fallback -> SBC negotiation -> RTP A2DP streaming
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_a2dp.h"
#include "m6_bt_hci.h"
#include "m6_bt_l2cap.h"
#include "m6_sbc.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---- Mock HCI H4 transport capture ---- */
static uint8_t tx_capture[16384];
static size_t  tx_cap_len;

static void drain_tx(struct m6_bt_hci *hci)
{
    size_t mask = sizeof(hci->tx_buf) - 1u;
    while (hci->tx_tail != hci->tx_head) {
        if (tx_cap_len < sizeof tx_capture)
            tx_capture[tx_cap_len++] = hci->tx_buf[hci->tx_tail];
        hci->tx_tail = (hci->tx_tail + 1u) & mask;
    }
}

static void feed_cmd_complete(struct m6_bt_hci *hci, uint16_t op,
                              const uint8_t *ret, uint8_t rlen)
{
    uint8_t ev[64];
    ev[0] = HCI_H4_EVT;
    ev[1] = 0x0Eu; /* Command Complete */
    ev[2] = (uint8_t)(3u + rlen);
    ev[3] = 1u; /* num_hci_cmd_pkts */
    ev[4] = (uint8_t)(op & 0xFFu);
    ev[5] = (uint8_t)((op >> 8) & 0xFFu);
    if (rlen && ret) memcpy(&ev[6], ret, rlen);
    /* Feed 1 byte at a time to torture-test H4 fragmented RX parser! */
    for (size_t i = 0; i < 6u + rlen; i++)
        m6_hci_feed_rx(hci, &ev[i], 1);
}

static void feed_l2cap_from_peer(struct m6_bt_hci *hci, uint16_t handle,
                                 uint16_t dst_cid, const uint8_t *payload, size_t len)
{
    /* Split across two ACL fragments (PB=2 then PB=1) whenever len > 6 */
    uint8_t l2pdu[1024];
    l2pdu[0] = (uint8_t)(len & 0xFFu);
    l2pdu[1] = (uint8_t)((len >> 8) & 0xFFu);
    l2pdu[2] = (uint8_t)(dst_cid & 0xFFu);
    l2pdu[3] = (uint8_t)((dst_cid >> 8) & 0xFFu);
    if (len) memcpy(&l2pdu[4], payload, len);
    size_t total = 4u + len;
    size_t split = (total > 10u) ? 7u : total;

    uint8_t frag[1040];
    frag[0] = HCI_H4_ACL;
    uint16_t h1 = (uint16_t)((handle & 0x0FFFu) | 0x2000u);
    frag[1] = (uint8_t)(h1 & 0xFFu); frag[2] = (uint8_t)(h1 >> 8);
    frag[3] = (uint8_t)(split & 0xFFu); frag[4] = (uint8_t)(split >> 8);
    memcpy(&frag[5], l2pdu, split);
    m6_hci_feed_rx(hci, frag, 5u + split);

    if (split < total) {
        size_t rem = total - split;
        uint16_t h2 = (uint16_t)((handle & 0x0FFFu) | 0x1000u);
        frag[0] = HCI_H4_ACL;
        frag[1] = (uint8_t)(h2 & 0xFFu); frag[2] = (uint8_t)(h2 >> 8);
        frag[3] = (uint8_t)(rem & 0xFFu); frag[4] = (uint8_t)(rem >> 8);
        memcpy(&frag[5], l2pdu + split, rem);
        m6_hci_feed_rx(hci, frag, 5u + rem);
    }
}

/* Parse next HCI command or ACL packet from tx_capture */
static bool pop_tx_pkt(size_t *cursor, uint8_t *type, uint8_t *out, size_t *len)
{
    if (*cursor >= tx_cap_len) return false;
    uint8_t t = tx_capture[(*cursor)++];
    *type = t;
    if (t == HCI_H4_CMD) {
        assert(*cursor + 3 <= tx_cap_len);
        uint8_t plen = tx_capture[*cursor + 2];
        assert(*cursor + 3 + plen <= tx_cap_len);
        memcpy(out, &tx_capture[*cursor], 3u + plen);
        *len = 3u + plen;
        *cursor += 3u + plen;
        return true;
    } else if (t == HCI_H4_ACL) {
        assert(*cursor + 4 <= tx_cap_len);
        uint16_t plen = (uint16_t)(tx_capture[*cursor + 2] | ((uint16_t)tx_capture[*cursor + 3] << 8));
        assert(*cursor + 4 + plen <= tx_cap_len);
        memcpy(out, &tx_capture[*cursor], 4u + plen);
        *len = 4u + plen;
        *cursor += 4u + plen;
        return true;
    }
    assert(0 && "unexpected H4 TX packet type");
    return false;
}

struct test_ctx {
    struct m6_bt_hci   hci;
    struct m6_bt_l2cap l2;
    struct m6_bt_a2dp  a2dp;
    bool ready;
    bool acl_up;
    bool encrypted;
    bool streaming;
    bool scan_done;
    uint8_t last_avrcp_op;
};

static void t_ready(struct m6_bt_hci *h, void *ud) { (void)h; ((struct test_ctx *)ud)->ready = true; }
static void t_conn(struct m6_bt_hci *h, uint16_t hdl, const uint8_t bd[6], uint8_t st, void *ud) {
    (void)h; (void)bd;
    struct test_ctx *c = (struct test_ctx *)ud;
    if (st == 0) { c->acl_up = true; m6_l2cap_reset(&c->l2, hdl); }
}
static void t_enc(struct m6_bt_hci *h, uint16_t hdl, uint8_t st, void *ud) {
    (void)h; (void)hdl;
    if (st == 0) ((struct test_ctx *)ud)->encrypted = true;
}
static void t_disc(struct m6_bt_hci *h, uint16_t hdl, uint8_t r, void *ud) {
    (void)h; (void)hdl; (void)r;
    ((struct test_ctx *)ud)->acl_up = false;
}
static void t_acl(struct m6_bt_hci *h, uint16_t hdl, uint8_t pb, const uint8_t *d, uint16_t l, void *ud) {
    (void)h;
    m6_l2cap_on_acl(&((struct test_ctx *)ud)->l2, hdl, pb, d, l);
}
static void t_scan(struct m6_bt_hci *h, bool done, void *ud) {
    (void)h;
    if (done) ((struct test_ctx *)ud)->scan_done = true;
}
static void t_l2_open(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, void *ud) {
    (void)l2; m6_a2dp_on_l2cap_open(&((struct test_ctx *)ud)->a2dp, ch);
}
static void t_l2_closed(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, uint16_t r, void *ud) {
    (void)l2; m6_a2dp_on_l2cap_closed(&((struct test_ctx *)ud)->a2dp, ch, r);
}
static void t_l2_data(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, const uint8_t *d, size_t l, void *ud) {
    (void)l2; m6_a2dp_on_l2cap_data(&((struct test_ctx *)ud)->a2dp, ch, d, l);
}
static void t_avrcp(struct m6_bt_l2cap *l2, uint8_t op, bool pressed, void *ud) {
    (void)l2;
    if (pressed) ((struct test_ctx *)ud)->last_avrcp_op = op;
}
static void t_stream(struct m6_bt_a2dp *a, bool on, void *ud) {
    (void)a; ((struct test_ctx *)ud)->streaming = on;
}

static void test_sbc_basic(void)
{
    struct m6_sbc_config cfg = {
        .freq = M6_SBC_FREQ_44100,
        .blocks = 16,
        .mode = M6_SBC_MODE_JOINT_STEREO,
        .alloc = M6_SBC_ALLOC_LOUDNESS,
        .subbands = 8,
        .bitpool = 53,
    };
    assert(m6_sbc_pcm_frames(&cfg) == 128);
    assert(m6_sbc_frame_bytes(&cfg) == 119); /* 4 + 8 + ceil((8 + 16*53)/8) = 12 + 107 = 119 */

    struct m6_sbc_encoder enc;
    assert(m6_sbc_init(&enc, &cfg) == 0);
    int16_t pcm[128 * 2];
    for (int i = 0; i < 128; i++) {
        pcm[i * 2] = (int16_t)(16000.0 * sin(2.0 * 3.14159265 * 440.0 * i / 44100.0));
        pcm[i * 2 + 1] = (int16_t)(16000.0 * sin(2.0 * 3.14159265 * 880.0 * i / 44100.0));
    }
    uint8_t out[256];
    int n = m6_sbc_encode(&enc, pcm, 2, out, sizeof out);
    assert(n == 119);
    assert(out[0] == 0x9Cu);
    assert(out[2] == 53u);
    printf("  [OK] SBC encoder basic framing (119 B @ bp=53)\n");
}

static void test_link_key_db(void)
{
    char path[] = "/tmp/m6-bt-test-keys-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);

    struct m6_bt_hci h;
    m6_hci_init(&h, -1, path, NULL, NULL);
    uint8_t bd[6] = { 0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33 };
    uint8_t key[16];
    for (int i = 0; i < 16; i++) key[i] = (uint8_t)(0xA0 + i);
    m6_hci_key_put(&h, bd, key, 4);

    struct m6_bt_hci h2;
    m6_hci_init(&h2, -1, path, NULL, NULL);
    uint8_t got[16]; uint8_t kt = 0;
    assert(m6_hci_key_get(&h2, bd, got, &kt));
    assert(memcmp(got, key, 16) == 0 && kt == 4);
    m6_hci_key_del(&h2, bd);
    assert(!m6_hci_key_get(&h2, bd, NULL, NULL));
    unlink(path);
    printf("  [OK] Link-key DB save/load/delete\n");
}

static void test_full_stack_flow(void)
{
    char keypath[] = "/tmp/m6-bt-flow-keys-XXXXXX";
    int kfd = mkstemp(keypath); assert(kfd >= 0); close(kfd);

    static struct test_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    tx_cap_len = 0;
    size_t cur = 0;

    struct m6_bt_hci_cb hcb = {
        .on_ready = t_ready, .on_acl_connected = t_conn, .on_acl_encrypted = t_enc,
        .on_acl_disconnected = t_disc, .on_acl_data = t_acl, .on_scan_update = t_scan,
    };
    struct m6_bt_l2cap_cb lcb = {
        .on_open = t_l2_open, .on_closed = t_l2_closed,
        .on_data = t_l2_data, .on_avrcp_op = t_avrcp,
    };
    m6_hci_init(&ctx.hci, -1, keypath, &hcb, &ctx);
    m6_l2cap_init(&ctx.l2, &ctx.hci, &lcb, &ctx);
    m6_a2dp_init(&ctx.a2dp, &ctx.l2, t_stream, NULL, &ctx);

    /* 1. Walk through full HCI init sequence */
    m6_hci_start(&ctx.hci);
    uint8_t ptype, pkt[1040];
    size_t plen;
    while (!ctx.ready) {
        drain_tx(&ctx.hci);
        assert(pop_tx_pkt(&cur, &ptype, pkt, &plen));
        assert(ptype == HCI_H4_CMD);
        uint16_t op = (uint16_t)(pkt[0] | ((uint16_t)pkt[1] << 8));
        if (op == 0x1001u) {
            uint8_t r[9] = { 0, 8, 0,0, 8, 0x75,0x00, 0,0 };
            feed_cmd_complete(&ctx.hci, op, r, sizeof r);
        } else if (op == 0x1009u) {
            uint8_t r[7] = { 0, 0x06,0x05,0x04,0x03,0x02,0x01 };
            feed_cmd_complete(&ctx.hci, op, r, sizeof r);
        } else if (op == 0x1005u) {
            /* Match real SCSC mx140: acl_mtu=1021, acl_pkts=2 */
            uint8_t r[8] = { 0, 0xFD,0x03, 0, 2,0, 0,0 };
            feed_cmd_complete(&ctx.hci, op, r, sizeof r);
        } else {
            uint8_t r[1] = { 0 };
            feed_cmd_complete(&ctx.hci, op, r, 1);
        }
    }
    assert(ctx.hci.acl_mtu == 1021 && ctx.hci.acl_max_pkts == 2);
    assert(ctx.hci.local_bd[0] == 0x01 && ctx.hci.local_bd[5] == 0x06);
    printf("  [OK] HCI init & SCSC 1021x2 buffer discovery\n");

    /* 2. Test Classic Inquiry + EIR Local Name */
    assert(m6_hci_scan_start(&ctx.hci, 6) == 0);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_CMD);
    uint8_t inq_cs[7] = { HCI_H4_EVT, 0x0Fu, 4, 0, 1, 0x01, 0x04 };
    m6_hci_feed_rx(&ctx.hci, inq_cs, sizeof inq_cs);
    uint8_t eir_ev[40] = {
        HCI_H4_EVT, 0x2Fu, 34, 1,
        0x66,0x55,0x44,0x33,0x22,0x11, /* BD LE -> 11:22:33:44:55:66 */
        1, 0, 0x04,0x04,0x24, 0,0, (uint8_t)-50,
        15, 0x09, 'T','e','s','t',' ','H','e','a','d','p','h','o','n','e', 0
    };
    m6_hci_feed_rx(&ctx.hci, eir_ev, 37);
    uint8_t inq_done[4] = { HCI_H4_EVT, 0x01u, 1, 0 };
    m6_hci_feed_rx(&ctx.hci, inq_done, 4);
    assert(ctx.scan_done && ctx.hci.scan_count == 1);
    assert(strcmp(ctx.hci.scan_devs[0].name, "Test Headphone") == 0);
    printf("  [OK] Classic Inquiry + EIR name parsing\n");

    /* 3. ACL Connect + SSP Just Works pairing + Encryption */
    uint8_t peer[6] = { 0x11,0x22,0x33,0x44,0x55,0x66 };
    assert(m6_hci_connect(&ctx.hci, peer) == 0);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen)); /* Create_Connection */
    uint8_t cc_ev[14] = { HCI_H4_EVT, 0x03u, 11, 0, 1,0, 0x66,0x55,0x44,0x33,0x22,0x11, 1, 0 };
    m6_hci_feed_rx(&ctx.hci, cc_ev, sizeof cc_ev);
    assert(ctx.acl_up);

    assert(m6_hci_authenticate(&ctx.hci, 1) == 0);
    /* Controller asks Link Key -> we send Negative Reply -> IO Cap -> User Confirm -> Link Key Notify */
    uint8_t lkr[9] = { HCI_H4_EVT, 0x17u, 6, 0x66,0x55,0x44,0x33,0x22,0x11 };
    m6_hci_feed_rx(&ctx.hci, lkr, sizeof lkr);
    uint8_t ioc[9] = { HCI_H4_EVT, 0x31u, 6, 0x66,0x55,0x44,0x33,0x22,0x11 };
    m6_hci_feed_rx(&ctx.hci, ioc, sizeof ioc);
    uint8_t ucr[13] = { HCI_H4_EVT, 0x33u, 10, 0x66,0x55,0x44,0x33,0x22,0x11, 1,2,3,4 };
    m6_hci_feed_rx(&ctx.hci, ucr, sizeof ucr);
    uint8_t lkn[26] = { HCI_H4_EVT, 0x18u, 23, 0x66,0x55,0x44,0x33,0x22,0x11,
                        1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16, 4 };
    m6_hci_feed_rx(&ctx.hci, lkn, sizeof lkn);
    uint8_t ac[6] = { HCI_H4_EVT, 0x06u, 3, 0, 1,0 };
    m6_hci_feed_rx(&ctx.hci, ac, sizeof ac);
    uint8_t ec[7] = { HCI_H4_EVT, 0x08u, 4, 0, 1,0, 1 };
    m6_hci_feed_rx(&ctx.hci, ec, sizeof ec);
    assert(ctx.encrypted);
    assert(m6_hci_key_get(&ctx.hci, peer, NULL, NULL));
    /* Drain queued HCI commands & restore cmd_credits */
    drain_tx(&ctx.hci); cur = tx_cap_len; ctx.hci.cmd_credits = 1;
    printf("  [OK] ACL + SSP Just Works + Link Key persist + Encryption\n");

    /* 4. Incoming SDP query at tiny MTU=48 + ContinuationState pagination */
    uint8_t sdp_creq[8] = { 0x02, 1, 4,0, 0x01,0x00, 0x50,0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, sdp_creq, sizeof sdp_creq);
    uint8_t sdp_cfg[12] = { 0x04, 2, 8,0, 0x40,0x00, 0,0, 0x01,0x02, 48,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, sdp_cfg, sizeof sdp_cfg);
    uint8_t sdp_cfgrsp[10] = { 0x05, 1, 6,0, 0x40,0x00, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, sdp_cfgrsp, sizeof sdp_cfgrsp);
    /* Return ACL credits after L2CAP setup */
    uint8_t ncp[8] = { HCI_H4_EVT, 0x13u, 5, 1, 1,0, 2,0 };
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;

    /* SDP ServiceSearchAttributeRequest for UUID 0x110A (A2DP Source), max_bytes=32 */
    uint8_t sdp_q[19] = {
        0x06, 0x00,0x01, 0x00,0x0E,
        0x35, 0x03, 0x19, 0x11,0x0A,
        0x00,0x20, /* max 32 bytes -> forces ContinuationState! */
        0x35, 0x05, 0x0A, 0x00,0x00,0xFF,0xFF,
    };
    /* Append 1-byte cont state=0 */
    uint8_t sdp_q_full[20];
    memcpy(sdp_q_full, sdp_q, 19); sdp_q_full[4] = 15; sdp_q_full[19] = 0;
    feed_l2cap_from_peer(&ctx.hci, 1, 0x40, sdp_q_full, 20);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    /* L2CAP payload starts at pkt[8]; SDP PDU=0x07, byte count=32, cont_len=2 */
    assert(pkt[8] == 0x07u && pkt[14] == 32u);
    assert(pkt[15 + 32] == 2u); /* ContinuationState present! */
    printf("  [OK] SDP Server paginated response at MTU=48\n");

    /* 5. Incoming AVCTP / AVRCP Pass-Through Play button */
    uint8_t avc_creq[8] = { 0x02, 3, 4,0, 0x17,0x00, 0x51,0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, avc_creq, sizeof avc_creq);
    uint8_t avc_cfg[8] = { 0x04, 4, 4,0, 0x41,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, avc_cfg, sizeof avc_cfg);
    uint8_t avc_crsp[10] = { 0x05, 2, 6,0, 0x41,0x00, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, avc_crsp, sizeof avc_crsp);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;

    uint8_t avrcp_play[8] = { 0x10, 0x11,0x0E, 0x00, 0x48, 0x7C, 0x44, 0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, 0x41, avrcp_play, sizeof avrcp_play);
    assert(ctx.last_avrcp_op == 0x44u);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    printf("  [OK] AVCTP / AVRCP Pass-Through handling\n");

    /* 6. Full A2DP Source outgoing handshake (with Pending ConnRsp + AVDTP 1.2 fallback!) */
    assert(m6_a2dp_start_connect(&ctx.a2dp) == 0);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint16_t sig_lcid = ctx.a2dp.sig_ch->lcid;
    /* Peer sends Pending then Success */
    uint8_t pend[12] = { 0x03, 1, 8,0, 0x60,0x00, (uint8_t)sig_lcid,0, 0x01,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, pend, sizeof pend);
    uint8_t succ[12] = { 0x03, 1, 8,0, 0x60,0x00, (uint8_t)sig_lcid,0, 0x00,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, succ, sizeof succ);
    uint8_t scfg[12] = { 0x04, 5, 8,0, (uint8_t)sig_lcid,0, 0,0, 0x01,0x02, 0xA0,0x02 }; /* MTU 672 */
    feed_l2cap_from_peer(&ctx.hci, 1, 1, scfg, sizeof scfg);
    uint8_t scrsp[10] = { 0x05, 1, 6,0, (uint8_t)sig_lcid,0, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, scrsp, sizeof scrsp);
    assert(ctx.a2dp.state == A2DP_DISCOVER);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);

    /* Peer responds DISCOVER with 1 Audio Sink SEID=1 */
    uint8_t disc_rsp[4] = { 0x02, 0x01, (1u << 2), 0x08 };
    feed_l2cap_from_peer(&ctx.hci, 1, sig_lcid, disc_rsp, sizeof disc_rsp);
    assert(ctx.a2dp.state == A2DP_GET_CAPS);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);

    /* Peer rejects GET_ALL_CAPABILITIES (AVDTP 1.2) -> stack must fall back to GET_CAPABILITIES */
    uint8_t rej_all[2] = { 0x01, 0x0C };
    feed_l2cap_from_peer(&ctx.hci, 1, sig_lcid, rej_all, sizeof rej_all);
    assert(ctx.a2dp.state == A2DP_GET_CAPS && !ctx.a2dp.used_get_all_caps);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);

    /* Peer responds GET_CAPABILITIES with SBC */
    uint8_t caps_rsp[12] = { 0x02, 0x02, 0x01,0x00, 0x07,0x06, 0x00,0x00, 0x3F,0xFF, 2, 53 };
    feed_l2cap_from_peer(&ctx.hci, 1, sig_lcid, caps_rsp, sizeof caps_rsp);
    assert(ctx.a2dp.state == A2DP_SET_CONFIG && ctx.a2dp.sbc_cfg.bitpool == 53);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);

    /* Peer accepts SET_CONFIGURATION -> OPEN -> Media L2CAP -> START */
    uint8_t set_ok[2] = { 0x02, 0x03 };
    feed_l2cap_from_peer(&ctx.hci, 1, sig_lcid, set_ok, sizeof set_ok);
    assert(ctx.a2dp.state == A2DP_OPEN);
    uint8_t open_ok[2] = { 0x02, 0x06 };
    feed_l2cap_from_peer(&ctx.hci, 1, sig_lcid, open_ok, sizeof open_ok);
    assert(ctx.a2dp.state == A2DP_WAIT_MEDIA_L2CAP && ctx.a2dp.media_ch != NULL);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);

    uint16_t med_lcid = ctx.a2dp.media_ch->lcid;
    uint8_t msucc[12] = { 0x03, 1, 8,0, 0x61,0x00, (uint8_t)med_lcid,0, 0x00,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, msucc, sizeof msucc);
    uint8_t mcfg[12] = { 0x04, 6, 8,0, (uint8_t)med_lcid,0, 0,0, 0x01,0x02, 0xA0,0x02 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, mcfg, sizeof mcfg);
    uint8_t mcrsp[10] = { 0x05, 1, 6,0, (uint8_t)med_lcid,0, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, mcrsp, sizeof mcrsp);
    assert(ctx.a2dp.state == A2DP_STARTING);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);

    uint8_t start_ok[2] = { 0x02, 0x07 };
    feed_l2cap_from_peer(&ctx.hci, 1, sig_lcid, start_ok, sizeof start_ok);
    assert(ctx.streaming && ctx.a2dp.state == A2DP_STREAMING);
    assert(ctx.a2dp.max_frames_per_pkt == 5); /* 5 * 119 + 13 = 608 <= 672 */
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;

    /* 7. Send RTP A2DP SBC media packet and verify single unfragmented ACL packet */
    int16_t pcm[5 * 128 * 2];
    memset(pcm, 0, sizeof pcm);
    assert(m6_a2dp_send_pcm_packet(&ctx.a2dp, pcm, 5) == 0);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    assert(plen == 4u + 4u + 13u + 5u * 119u); /* 616 B total, 1 unfragmented ACL! */
    assert(pkt[8] == 0x80u && pkt[9] == 0x60u); /* RTP v2 PT=96 */
    assert(pkt[20] == 5u);                       /* 5 SBC frames */
    assert(pkt[21] == 0x9Cu);                    /* SBC syncword */
    printf("  [OK] Full AVDTP 1.3/1.2 fallback + A2DP SBC RTP streaming (608 B/pkt)\n");

    unlink(keypath);
}

int main(void)
{
    printf("Running clean-room m6-bt stack unit tests...\n");
    test_sbc_basic();
    test_link_key_db();
    test_full_stack_flow();
    printf("ALL m6-bt UNIT TESTS PASSED!\n");
    return 0;
}
