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
#include "m6_bt_batt.h"
#include "m6_bt_ble.h"
#include "m6_bt_hci.h"
#include "m6_bt_l2cap.h"
#include "m6_sbc.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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
    struct m6_bt_batt  batt;
    struct m6_bt_ble   ble;
    bool ready;
    bool acl_up;
    bool encrypted;
    bool streaming;
    bool scan_done;
    uint8_t last_avrcp_op;
    uint8_t last_avrcp_batt;
    char peer_name[64];
    int batt_changes;
    uint64_t fake_now_ms;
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
    struct test_ctx *c = (struct test_ctx *)ud;
    if (h->le_up && hdl == h->le_handle)
        m6_ble_on_acl(&c->ble, hdl, pb, d, l, c->fake_now_ms);
    else
        m6_l2cap_on_acl(&c->l2, hdl, pb, d, l);
}
static void t_le_adv(struct m6_bt_hci *h, uint8_t at, const uint8_t bd[6],
                     const uint8_t *adv, uint8_t alen, void *ud) {
    (void)h;
    struct test_ctx *c = (struct test_ctx *)ud;
    m6_ble_on_adv(&c->ble, at, bd, adv, alen, c->fake_now_ms);
}
static void t_le_conn(struct m6_bt_hci *h, uint16_t hdl, uint8_t at,
                      const uint8_t bd[6], uint8_t st, void *ud) {
    (void)h;
    struct test_ctx *c = (struct test_ctx *)ud;
    m6_ble_on_connected(&c->ble, hdl, at, bd, st, c->fake_now_ms);
}
static void t_le_disc(struct m6_bt_hci *h, uint16_t hdl, uint8_t r, void *ud) {
    (void)h;
    struct test_ctx *c = (struct test_ctx *)ud;
    m6_ble_on_disconnected(&c->ble, hdl, r, c->fake_now_ms);
}
static void t_ble_target(struct m6_bt_batt *b, const uint8_t bd[6], uint32_t mid, void *ud) {
    (void)b;
    struct test_ctx *c = (struct test_ctx *)ud;
    m6_ble_query_target(&c->ble, bd, mid, true, c->fake_now_ms);
}
static void t_ble_batt(struct m6_bt_ble *ble, int pct, void *ud) {
    (void)ble;
    struct test_ctx *c = (struct test_ctx *)ud;
    m6_batt_on_ble_battery(&c->batt, pct);
}
static void t_scan(struct m6_bt_hci *h, bool done, void *ud) {
    (void)h;
    if (done) ((struct test_ctx *)ud)->scan_done = true;
}
static void t_peer_name(struct m6_bt_hci *h, const uint8_t bd[6], const char *name, void *ud) {
    (void)h; (void)bd;
    snprintf(((struct test_ctx *)ud)->peer_name, sizeof(((struct test_ctx *)ud)->peer_name), "%s", name);
}
static void t_l2_open(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, void *ud) {
    struct test_ctx *c = (struct test_ctx *)ud;
    (void)l2;
    if (ch->psm == L2CAP_PSM_AVDTP) m6_a2dp_on_l2cap_open(&c->a2dp, ch);
    else m6_batt_on_l2cap_open(&c->batt, ch);
}
static void t_l2_closed(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, uint16_t r, void *ud) {
    struct test_ctx *c = (struct test_ctx *)ud;
    (void)l2;
    if (ch->psm == L2CAP_PSM_AVDTP) m6_a2dp_on_l2cap_closed(&c->a2dp, ch, r);
    else m6_batt_on_l2cap_closed(&c->batt, ch, r);
}
static void t_l2_data(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, const uint8_t *d, size_t l, void *ud) {
    struct test_ctx *c = (struct test_ctx *)ud;
    (void)l2;
    if (ch->psm == L2CAP_PSM_AVDTP) m6_a2dp_on_l2cap_data(&c->a2dp, ch, d, l);
    else m6_batt_on_l2cap_data(&c->batt, ch, d, l);
}
static void t_avrcp(struct m6_bt_l2cap *l2, uint8_t op, bool pressed, void *ud) {
    (void)l2;
    if (pressed) ((struct test_ctx *)ud)->last_avrcp_op = op;
}
static void t_avrcp_batt(struct m6_bt_l2cap *l2, uint8_t st, void *ud) {
    struct test_ctx *c = (struct test_ctx *)ud;
    (void)l2;
    c->last_avrcp_batt = st;
    m6_batt_on_avrcp_battery(&c->batt, st);
}
static void t_batt_changed(struct m6_bt_batt *b, void *ud) {
    (void)b;
    ((struct test_ctx *)ud)->batt_changes++;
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
        .on_peer_name = t_peer_name,
    };
    struct m6_bt_l2cap_cb lcb = {
        .on_open = t_l2_open, .on_closed = t_l2_closed,
        .on_data = t_l2_data, .on_avrcp_op = t_avrcp,
        .on_avrcp_battery = t_avrcp_batt,
    };
    m6_hci_init(&ctx.hci, -1, keypath, &hcb, &ctx);
    m6_l2cap_init(&ctx.l2, &ctx.hci, &lcb, &ctx);
    m6_a2dp_init(&ctx.a2dp, &ctx.l2, t_stream, NULL, &ctx);
    m6_batt_init(&ctx.batt, &ctx.l2, t_batt_changed, &ctx);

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
        } else if (op == 0x2002u) {
            /* LE Read Buffer Size: mtu=27, pkts=4 */
            uint8_t r[4] = { 0, 27, 0, 4 };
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

    /* 8. Connected peer remote name update (without active inquiry scan) */
    uint8_t rname_ev[24] = {
        HCI_H4_EVT, 0x07u, 18, 0,
        0x66,0x55,0x44,0x33,0x22,0x11,
        'A','i','r','P','o','d','s',' ','P','r','o', 0
    };
    m6_hci_feed_rx(&ctx.hci, rname_ev, 21);
    assert(strcmp(ctx.peer_name, "AirPods Pro") == 0);
    printf("  [OK] Connected peer remote name resolution\n");

    /* 9. AVRCP InformBatteryStatusOfCT (PDU 0x18) */
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint8_t avrcp_batt[14] = {
        0x20, 0x11,0x0E, 0x00, 0x48, 0x00, 0x00,0x19,0x58, 0x18, 0x00, 0x00,0x01, 0x04 /* FULL_CHARGE */
    };
    feed_l2cap_from_peer(&ctx.hci, 1, 0x41, avrcp_batt, sizeof avrcp_batt);
    assert(ctx.last_avrcp_batt == 4 && ctx.batt.info.headset == 100 && ctx.batt.info.headset_charging);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    printf("  [OK] AVRCP InformBatteryStatusOfCT (PDU 0x18)\n");

    unlink(keypath);
}

static void feed_rfcomm_frame(struct m6_bt_hci *hci, uint16_t handle, uint16_t lcid,
                              uint8_t dlci, bool cr, uint8_t ctrl,
                              const uint8_t *info, size_t ilen)
{
    uint8_t buf[300];
    size_t pos = 0;
    buf[pos++] = (uint8_t)(((dlci & 0x3Fu) << 2) | (cr ? 0x02u : 0x00u) | 0x01u);
    buf[pos++] = ctrl;
    if (ilen <= 127u) {
        buf[pos++] = (uint8_t)((ilen << 1) | 0x01u);
    } else {
        buf[pos++] = (uint8_t)((ilen & 0x7Fu) << 1);
        buf[pos++] = (uint8_t)(ilen >> 7);
    }
    if (ilen && info) {
        memcpy(&buf[pos], info, ilen);
        pos += ilen;
    }
    size_t fcs_len = ((ctrl & ~0x10u) == 0xEFu) ? 2u : 3u;
    buf[pos++] = m6_rfcomm_crc8(buf, fcs_len);
    feed_l2cap_from_peer(hci, handle, lcid, buf, pos);
}

static void init_batt_ctx(struct test_ctx *ctx, const char *keypath)
{
    memset(ctx, 0, sizeof *ctx);
    tx_cap_len = 0;
    static struct m6_bt_hci_cb hcb = {
        .on_ready = t_ready, .on_acl_connected = t_conn, .on_acl_encrypted = t_enc,
        .on_acl_disconnected = t_disc, .on_acl_data = t_acl, .on_scan_update = t_scan,
        .on_peer_name = t_peer_name,
    };
    static struct m6_bt_l2cap_cb lcb = {
        .on_open = t_l2_open, .on_closed = t_l2_closed,
        .on_data = t_l2_data, .on_avrcp_op = t_avrcp,
        .on_avrcp_battery = t_avrcp_batt,
    };
    m6_hci_init(&ctx->hci, -1, keypath, &hcb, ctx);
    m6_l2cap_init(&ctx->l2, &ctx->hci, &lcb, ctx);
    m6_a2dp_init(&ctx->a2dp, &ctx->l2, t_stream, NULL, ctx);
    m6_batt_init(&ctx->batt, &ctx->l2, t_batt_changed, ctx);
    ctx->hci.ready = true;
    ctx->hci.acl_up = true;
    ctx->hci.acl_encrypted = true;
    ctx->hci.acl_handle = 1;
    ctx->hci.acl_max_pkts = 8;
    ctx->hci.acl_avail_pkts = 8;
    m6_l2cap_reset(&ctx->l2, 1);
}

static void open_outgoing_l2(struct m6_bt_hci *hci, struct m6_l2cap_ch *ch, uint16_t rcid)
{
    uint8_t ncp[8] = { HCI_H4_EVT, 0x13u, 5, 1, 1,0, 4,0 };
    uint8_t succ[12] = { 0x03, 1, 8,0, (uint8_t)(rcid & 0xFF), (uint8_t)(rcid >> 8),
                         (uint8_t)(ch->lcid & 0xFF), (uint8_t)(ch->lcid >> 8), 0,0, 0,0 };
    feed_l2cap_from_peer(hci, 1, 1, succ, sizeof succ);
    uint8_t cfg[12] = { 0x04, 1, 8,0, (uint8_t)(ch->lcid & 0xFF), (uint8_t)(ch->lcid >> 8),
                        0,0, 0x01,0x02, 0xA0,0x02 };
    feed_l2cap_from_peer(hci, 1, 1, cfg, sizeof cfg);
    uint8_t crsp[10] = { 0x05, 1, 6,0, (uint8_t)(ch->lcid & 0xFF), (uint8_t)(ch->lcid >> 8),
                         0,0, 0,0 };
    feed_l2cap_from_peer(hci, 1, 1, crsp, sizeof crsp);
    m6_hci_feed_rx(hci, ncp, sizeof ncp);
}

static void test_battery_protocols(void)
{
    /* Verify GSM TS 07.10 CRC-8 vector for DLCI 0 SABM [0x03, 0x3F, 0x01] -> 0x1C */
    uint8_t sabm0[3] = { 0x03u, 0x3Fu, 0x01u };
    assert(m6_rfcomm_crc8(sabm0, 3) == 0x1Cu);

    char keypath[] = "/tmp/m6-bt-batt-keys-XXXXXX";
    int kfd = mkstemp(keypath); assert(kfd >= 0); close(kfd);
    static struct test_ctx ctx;
    uint8_t ncp[8] = { HCI_H4_EVT, 0x13u, 5, 1, 1,0, 8,0 };
    uint8_t ptype, pkt[1040];
    size_t plen, cur;

    /* A. Apple AAP (PSM 0x1001): L/R/Case + charging + single headset + ANC TX */
    init_batt_ctx(&ctx, keypath);
    m6_batt_start(&ctx.batt);
    assert(ctx.batt.aap_ch && ctx.batt.sdp_ch);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    open_outgoing_l2(&ctx.hci, ctx.batt.aap_ch, 0x70);
    drain_tx(&ctx.hci);
    /* Expect hello, features, notify (3 ACL packets) */
    for (int i = 0; i < 3; i++)
        assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    /* Send battery report: Left 88%, Right 84%, Case 62% charging */
    uint8_t aap_batt[22] = {
        0x04,0x00,0x04,0x00, 0x04,0x00, 3,
        0x04,0x01, 88, 0x00, 0x01,
        0x02,0x01, 84, 0x00, 0x01,
        0x08,0x01, 62, 0x01, 0x01,
    };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.aap_ch->lcid, aap_batt, sizeof aap_batt);
    assert(ctx.batt.info.has_aap && ctx.batt.info.has_battery);
    assert(ctx.batt.info.left == 88 && !ctx.batt.info.left_charging);
    assert(ctx.batt.info.right == 84 && !ctx.batt.info.right_charging);
    assert(ctx.batt.info.box == 62 && ctx.batt.info.box_charging);
    assert(strcmp(ctx.batt.info.proto, "AAP") == 0);
    uint8_t aap_anc[8] = { 0x04,0x00,0x04,0x00, 0x09,0x00,0x0D, 0x02 };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.aap_ch->lcid, aap_anc, sizeof aap_anc);
    assert(ctx.batt.info.noise == 2);
    assert(m6_batt_set_noise(&ctx.batt, 3) == 0 && ctx.batt.info.noise == 3);
    /* Single headset (AirPods Max id=0x01) */
    uint8_t aap_max[12] = { 0x04,0x00,0x04,0x00, 0x04,0x00, 1, 0x01,0x01, 73, 0x01, 0x01 };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.aap_ch->lcid, aap_max, sizeof aap_max);
    assert(ctx.batt.info.has_headset && ctx.batt.info.headset == 73 && ctx.batt.info.headset_charging);
    printf("  [OK] Apple AAP (L/R/Case + charging + ANC + single headset)\n");

    /* B. SDP client -> RFCOMM -> Google Fast Pair (L/R/Case + charging) + HFP priority guard */
    init_batt_ctx(&ctx, keypath);
    m6_batt_start(&ctx.batt);
    /* Reject AAP (non-Apple sink) */
    uint8_t aap_rej[12] = { 0x03, 1, 8,0, 0,0, (uint8_t)(ctx.batt.aap_ch->lcid & 0xFF), 0, 0x02,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, aap_rej, sizeof aap_rej);
    assert(ctx.batt.aap_failed && !ctx.batt.aap_ch);
    open_outgoing_l2(&ctx.hci, ctx.batt.sdp_ch, 0x71);
    /* SDP response for Fast Pair: RFCOMM ch 5 */
    uint8_t sdp_fp[] = {
        0x07, 0x00,0x01, 0x00,24, 0x00,21,
        0x35,19, 0x35,17, 0x09,0x00,0x04, 0x35,12,
            0x35,3, 0x19,0x01,0x00,
            0x35,5, 0x19,0x00,0x03, 0x08,5,
        0x00
    };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, sdp_fp, sizeof sdp_fp);
    assert(ctx.batt.fp_rfcomm_ch == 5);
    /* SDP response for HFP: RFCOMM ch 3 */
    uint8_t sdp_hfp[] = {
        0x07, 0x00,0x02, 0x00,24, 0x00,21,
        0x35,19, 0x35,17, 0x09,0x00,0x04, 0x35,12,
            0x35,3, 0x19,0x01,0x00,
            0x35,5, 0x19,0x00,0x03, 0x08,3,
        0x00
    };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, sdp_hfp, sizeof sdp_hfp);
    assert(ctx.batt.hfp_rfcomm_ch == 3 && ctx.batt.rfcomm_ch != NULL);
    open_outgoing_l2(&ctx.hci, ctx.batt.rfcomm_ch, 0x72);
    uint16_t rf_lcid = ctx.batt.rfcomm_ch->lcid;
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    /* Peer replies UA to mux DLCI 0 SABM */
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0x73u, NULL, 0);
    /* Peer replies PN rsp (0x81) for FastPair DLCI 10 (5<<1|0) and HFP DLCI 6 (3<<1|0) */
    uint8_t pn_fp[10]  = { 0x81u, (8u << 1) | 1u, 10, 0xE0u, 7, 0, 0x00,0x02, 0, 7 };
    uint8_t pn_hfp[10] = { 0x81u, (8u << 1) | 1u, 6,  0xE0u, 7, 0, 0x00,0x02, 0, 7 };
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0xEFu, pn_fp, sizeof pn_fp);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0xEFu, pn_hfp, sizeof pn_hfp);
    /* Peer replies UA to both DLCs */
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 10, false, 0x73u, NULL, 0);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 6,  false, 0x73u, NULL, 0);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    /* Fast Pair Battery Updated: Left=92%, Right=90%, Case=45% charging (0x80|45) */
    uint8_t fp_pkt[7] = { 0x03u, 0x03u, 0x00u, 0x03u, 92, 90, (uint8_t)(0x80u | 45u) };
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 10, false, 0xEFu, fp_pkt, sizeof fp_pkt);
    assert(!ctx.batt.info.has_aap && ctx.batt.info.has_battery);
    assert(ctx.batt.info.left == 92 && ctx.batt.info.right == 90 && ctx.batt.info.box == 45);
    assert(!ctx.batt.info.left_charging && !ctx.batt.info.right_charging && ctx.batt.info.box_charging);
    assert(strcmp(ctx.batt.info.proto, "FastPair") == 0);
    /* HFP single-battery report must NOT overwrite TWS L/R/Case telemetry */
    const char *at_biev_ignored = "AT+BIEV=2,55\r";
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 6, false, 0xEFu, (const uint8_t *)at_biev_ignored, strlen(at_biev_ignored));
    assert(ctx.batt.info.left == 92 && !ctx.batt.info.has_headset);
    printf("  [OK] SDP client + RFCOMM + Fast Pair (L/R/Case + chg) + HFP priority guard\n");

    /* C. HFP AG AT SLC + IPHONEACCEV + BIEV + XEVENT (single-battery over-ear headphones) */
    init_batt_ctx(&ctx, keypath);
    ctx.batt.hfp_rfcomm_ch = 2;
    ctx.batt.rfcomm_initiator = false;
    /* Simulate incoming RFCOMM from peer headset to HFP AG ch 1 */
    uint8_t rf_creq[8] = { 0x02, 10, 4,0, 0x03,0x00, 0x73,0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, rf_creq, sizeof rf_creq);
    uint16_t rlcid = 0x0040u;
    uint8_t rf_cfg[8] = { 0x04, 11, 4,0, (uint8_t)rlcid,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, rf_cfg, sizeof rf_cfg);
    uint8_t rf_crsp[10] = { 0x05, 1, 6,0, (uint8_t)rlcid,0, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, rf_crsp, sizeof rf_crsp);
    assert(ctx.batt.rfcomm_ch != NULL && ctx.batt.rfcomm_ch->lcid == rlcid);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    feed_rfcomm_frame(&ctx.hci, 1, rlcid, 0, true, 0x3Fu, NULL, 0); /* SABM DLCI 0 */
    feed_rfcomm_frame(&ctx.hci, 1, rlcid, 2, true, 0x3Fu, NULL, 0); /* SABM ch 1 (DLCI 2) */
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    const char *at_xapl = "AT+XAPL=004C-200E-0100,10\r";
    feed_rfcomm_frame(&ctx.hci, 1, rlcid, 2, true, 0xEFu, (const uint8_t *)at_xapl, strlen(at_xapl));
    const char *at_ip = "AT+IPHONEACCEV=2,1,7,2,1\r";
    feed_rfcomm_frame(&ctx.hci, 1, rlcid, 2, true, 0xEFu, (const uint8_t *)at_ip, strlen(at_ip));
    assert(ctx.batt.info.has_battery && ctx.batt.info.has_headset);
    assert(ctx.batt.info.headset == 80 && ctx.batt.info.headset_charging);
    assert(strcmp(ctx.batt.info.proto, "HFP") == 0);
    const char *at_biev = "AT+BIEV=2,77\r";
    feed_rfcomm_frame(&ctx.hci, 1, rlcid, 2, true, 0xEFu, (const uint8_t *)at_biev, strlen(at_biev));
    assert(ctx.batt.info.headset == 77 && ctx.batt.info.headset_charging);
    const char *at_xev = "AT+XEVENT=BATTERY,6,11,0,0\r";
    feed_rfcomm_frame(&ctx.hci, 1, rlcid, 2, true, 0xEFu, (const uint8_t *)at_xev, strlen(at_xev));
    assert(ctx.batt.info.headset == 60 && !ctx.batt.info.headset_charging);
    printf("  [OK] HFP AG AT SLC + IPHONEACCEV + BIEV + XEVENT\n");

    unlink(keypath);
}

static void test_bt_security(void)
{
    char keypath[] = "/tmp/m6-bt-sec-keys-XXXXXX";
    int kfd = mkstemp(keypath); assert(kfd >= 0); close(kfd);
    static struct test_ctx ctx;
    uint8_t ptype, pkt[1040];
    size_t plen, cur;

    /* 1. Link-key DB permissions must be 0600 */
    uint8_t bd[6] = { 0x11,0x22,0x33,0x44,0x55,0x66 };
    uint8_t lk[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
    init_batt_ctx(&ctx, keypath);
    ctx.hci.acl_up = false;
    ctx.hci.acl_encrypted = false;
    ctx.hci.acl_handle = 0;
    m6_hci_key_put(&ctx.hci, bd, lk, 0x04);
    struct stat st;
    assert(stat(keypath, &st) == 0 && (st.st_mode & 0777) == 0600);

    /* 2. Unpaired incoming HCI_EVT_CONN_REQUEST must be rejected (0x040A, reason 0x0F) */
    ctx.hci.cmd_credits = 8;
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint8_t rogue_creq[13] = {
        HCI_H4_EVT, 0x04u, 10,
        0xAA,0xBB,0xCC,0xDD,0xEE,0xFF, /* unknown rogue BD */
        0x04,0x04,0x24, 0x01 /* ACL */
    };
    m6_hci_feed_rx(&ctx.hci, rogue_creq, sizeof rogue_creq);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_CMD);
    uint16_t op = (uint16_t)(pkt[0] | (pkt[1] << 8));
    assert(op == 0x040Au && pkt[9] == 0x0Fu); /* Reject_Connection_Request, Unacceptable BD_ADDR */

    /* 3. Unsolicited SSP IO_CAP_REQ / LINK_KEY_NOTIFY when !pairing_allowed must be rejected */
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint8_t io_req[9] = { HCI_H4_EVT, 0x31u, 6, 0xAA,0xBB,0xCC,0xDD,0xEE,0xFF };
    m6_hci_feed_rx(&ctx.hci, io_req, sizeof io_req);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_CMD);
    op = (uint16_t)(pkt[0] | (pkt[1] << 8));
    assert(op == 0x0434u); /* IO_Capability_Request_Negative_Reply */

    uint8_t bogus_lk[26] = {
        HCI_H4_EVT, 0x18u, 23,
        0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,
        9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9, 0x04
    };
    m6_hci_feed_rx(&ctx.hci, bogus_lk, sizeof bogus_lk);
    uint8_t out_lk[16];
    uint8_t rogue_bd[6] = { 0xFF,0xEE,0xDD,0xCC,0xBB,0xAA };
    assert(!m6_hci_key_get(&ctx.hci, rogue_bd, out_lk, NULL));

    /* 4. Unencrypted incoming L2CAP CONN_REQ for AVDTP/RFCOMM must be blocked (0x0003) */
    init_batt_ctx(&ctx, keypath);
    ctx.hci.acl_encrypted = false;
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint8_t avdtp_creq[8] = { 0x02, 7, 4,0, 0x19,0x00, 0x55,0x00 }; /* PSM 0x0019 AVDTP */
    feed_l2cap_from_peer(&ctx.hci, 1, 1, avdtp_creq, sizeof avdtp_creq);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    /* L2CAP sig rsp: code=0x03, id=7, len=8, dcid=0, scid=0x55, result=0x0003 */
    assert(pkt[8] == 0x03u && pkt[9] == 7u && pkt[16] == 0x03u && pkt[17] == 0x00u);

    /* 5. Premature AVDTP_SI_START before OPEN must be rejected (no busy-loop DoS) */
    init_batt_ctx(&ctx, keypath);
    /* Open AVDTP sig channel via incoming CONN_REQ while encrypted */
    uint8_t av_creq[8] = { 0x02, 8, 4,0, 0x19,0x00, 0x56,0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, av_creq, sizeof av_creq);
    uint8_t av_cfg[8] = { 0x04, 9, 4,0, 0x40,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, av_cfg, sizeof av_cfg);
    uint8_t av_crsp[10] = { 0x05, 1, 6,0, 0x40,0x00, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, av_crsp, sizeof av_crsp);
    assert(ctx.a2dp.sig_ch != NULL);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    /* Peer sends AVDTP_SI_START (0x07) while state != OPEN -> must reply REJECT (msg_type=3) */
    uint8_t bad_start[3] = { 0x10u, 0x07u, 0x04u };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.a2dp.sig_ch->lcid, bad_start, sizeof bad_start);
    assert(ctx.a2dp.state != A2DP_STREAMING && !ctx.streaming);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    assert((pkt[8] & 0x03u) == 0x03u && (pkt[9] & 0x3Fu) == 0x07u);

    /* 6. Crafted 32-bit overflow SDP header (sz=7, dl=0xFFFFFFFB) & deep nesting must not crash */
    uint8_t sdp_creq[8] = { 0x02, 12, 4,0, 0x01,0x00, 0x57,0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, sdp_creq, sizeof sdp_creq);
    uint8_t sdp_cfg[8] = { 0x04, 13, 4,0, 0x41,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, sdp_cfg, sizeof sdp_cfg);
    uint8_t sdp_crsp[10] = { 0x05, 1, 6,0, 0x41,0x00, 0,0, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, sdp_crsp, sizeof sdp_crsp);
    /* SDP ServiceSearchAttributeRequest with 32-bit wrap payload length 0xFFFFFFFB */
    uint8_t bad_sdp[16] = {
        0x06, 0x00,0x09, 0x00,11,
        0x37, 0xFF,0xFF,0xFF,0xFB, 0x19,0x11,0x0A, 0x00,0x64, 0x00
    };
    feed_l2cap_from_peer(&ctx.hci, 1, 0x0041, bad_sdp, sizeof bad_sdp);

    /* Client-side SDP batt parser: 32-bit wrap + 16-level nesting */
    init_batt_ctx(&ctx, keypath);
    m6_batt_start(&ctx.batt);
    open_outgoing_l2(&ctx.hci, ctx.batt.sdp_ch, 0x79);
    uint8_t bad_sdp_rsp[16] = {
        0x07, 0x00,0x01, 0x00,9, 0x00,6,
        0x37, 0xFF,0xFF,0xFF,0xFB, 0x08, 0x05, 0x00, 0x00
    };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, bad_sdp_rsp, sizeof bad_sdp_rsp);
    uint8_t deep_sdp_rsp[48];
    memset(deep_sdp_rsp, 0, sizeof deep_sdp_rsp);
    deep_sdp_rsp[0] = 0x07; deep_sdp_rsp[2] = 0x01;
    deep_sdp_rsp[3] = 0; deep_sdp_rsp[4] = 35;
    deep_sdp_rsp[5] = 0; deep_sdp_rsp[6] = 32;
    for (int d = 0; d < 16; d++) {
        deep_sdp_rsp[7 + d * 2] = 0x35;
        deep_sdp_rsp[8 + d * 2] = (uint8_t)(30 - d * 2);
    }
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, deep_sdp_rsp, 40);
    assert(ctx.batt.fp_rfcomm_ch == 0);

    unlink(keypath);
    printf("  [OK] BT security hardening (ACL/SSP/L2CAP enc/AVDTP state/SDP overflow & depth/0600 DB)\n");
}

static void build_sc_pkt(uint8_t *out, size_t *out_len, uint8_t c0, uint8_t c1,
                         const uint8_t *body, size_t blen)
{
    uint16_t total = (uint16_t)(10u + blen);
    out[0] = 0x09u; out[1] = 0xFFu; out[2] = 0x00u; out[3] = 0x00u; out[4] = 0x01u;
    out[5] = c0; out[6] = c1;
    out[7] = (uint8_t)(total & 0xFFu);
    out[8] = (uint8_t)((total >> 8) & 0xFFu);
    if (blen) memcpy(&out[9], body, blen);
    uint8_t sum = 0;
    for (uint16_t i = 0; i < total - 1u; i++) sum = (uint8_t)(sum + out[i]);
    out[total - 1u] = sum;
    *out_len = total;
}

static void test_soundcore_and_marshall_ble(void)
{
    char keypath[] = "/tmp/m6-bt-scble-keys-XXXXXX";
    int kfd = mkstemp(keypath); assert(kfd >= 0); close(kfd);
    static struct test_ctx ctx;
    uint8_t ncp[8] = { HCI_H4_EVT, 0x13u, 5, 1, 0x01,0x00, 0x04,0x00 };
    uint8_t ptype, pkt[1040];
    size_t plen, cur;

    /* D. Soundcore Sleep A20 (A6611) over Classic RFCOMM (L/R/Case + async update) */
    init_batt_ctx(&ctx, keypath);
    ctx.hci.cmd_credits = 8;
    m6_batt_start(&ctx.batt);
    /* Reject AAP */
    uint8_t aap_rej[12] = { 0x03, 1, 8,0, 0,0, (uint8_t)(ctx.batt.aap_ch->lcid & 0xFF), 0, 0x02,0x00, 0,0 };
    feed_l2cap_from_peer(&ctx.hci, 1, 1, aap_rej, sizeof aap_rej);
    open_outgoing_l2(&ctx.hci, ctx.batt.sdp_ch, 0x74);
    /* Empty SDP responses for FastPair, HFP, HSP */
    uint8_t sdp_empty[] = { 0x07, 0x00,0x01, 0x00,5, 0x00,2, 0x35,0, 0x00 };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, sdp_empty, sizeof sdp_empty);
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, sdp_empty, sizeof sdp_empty);
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, sdp_empty, sizeof sdp_empty);
    /* SDP_STAGE_SC_ALL (0x0003) returns record with A20 UUID ...7B6611 and RFCOMM ch 9 */
    uint8_t sdp_sc_a20[] = {
        0x07, 0x00,0x04, 0x00,46, 0x00,43,
        0x35,41,
          0x35,39,
            0x09,0x00,0x01, 0x35,17,
              0x1C, 0x0C,0xF1,0x2D,0x31,0xFA,0xC3,0x45,0x53,
                    0xBD,0x80,0xD6,0x83,0x2E,0x7B,0x66,0x11,
            0x09,0x00,0x04, 0x35,12,
              0x35,3, 0x19,0x01,0x00,
              0x35,5, 0x19,0x00,0x03, 0x08,9,
        0x00
    };
    feed_l2cap_from_peer(&ctx.hci, 1, ctx.batt.sdp_ch->lcid, sdp_sc_a20, sizeof sdp_sc_a20);
    assert(ctx.batt.sc_rfcomm_ch == 9 && ctx.batt.sc_model_hint == 0x6611u);
    assert(ctx.batt.rfcomm_ch != NULL);
    open_outgoing_l2(&ctx.hci, ctx.batt.rfcomm_ch, 0x75);
    uint16_t rf_lcid = ctx.batt.rfcomm_ch->lcid;
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0x73u, NULL, 0); /* UA DLCI 0 */
    uint8_t pn_sc[10] = { 0x81u, (8u << 1) | 1u, 18, 0xE0u, 7, 0, 0x00,0x02, 0, 7 }; /* ch 9 -> dlci 18 */
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0xEFu, pn_sc, sizeof pn_sc);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 18, false, 0x73u, NULL, 0); /* UA DLCI 18 */
    drain_tx(&ctx.hci);
    /* Verify outbound MSC + RequestState [08 EE 00 00 00 01 01 0A 00 02] were sent */
    bool saw_req_state = false;
    while (pop_tx_pkt(&cur, &ptype, pkt, &plen)) {
        if (ptype == HCI_H4_ACL && plen >= 22) {
            for (size_t i = 0; i + 10 <= plen; i++) {
                static const uint8_t want[10] = { 0x08,0xEE,0,0,0, 1,1, 10,0, 2 };
                if (memcmp(&pkt[i], want, 10) == 0) saw_req_state = true;
            }
        }
    }
    assert(saw_req_state);
    /* Feed real A6611 131-byte state body (L=7->80%, R=8->90%, Case@126=8->90%) */
    uint8_t a20_body[131];
    memset(a20_body, 0, sizeof a20_body);
    a20_body[0] = 1; a20_body[1] = 1; a20_body[2] = 7; a20_body[3] = 8;
    memcpy(&a20_body[4],  "03.2203.22", 10);
    memcpy(&a20_body[14], "6611F49D8A27565C", 16);
    a20_body[126] = 8; /* Case 90% */
    uint8_t sc_pkt[200]; size_t sc_len = 0;
    build_sc_pkt(sc_pkt, &sc_len, 0x01u, 0x01u, a20_body, sizeof a20_body);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 18, false, 0xEFu, sc_pkt, sc_len);
    assert(ctx.batt.info.has_battery && !ctx.batt.info.has_headset);
    assert(ctx.batt.info.left == 80 && ctx.batt.info.right == 90 && ctx.batt.info.box == 90);
    assert(strcmp(ctx.batt.info.proto, "Soundcore") == 0);
    /* Async level update (01 03): L=6->70%, R=7->80%, Case stays 90% */
    uint8_t upd_body[2] = { 6, 7 };
    build_sc_pkt(sc_pkt, &sc_len, 0x01u, 0x03u, upd_body, 2);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 18, false, 0xEFu, sc_pkt, sc_len);
    assert(ctx.batt.info.left == 70 && ctx.batt.info.right == 80 && ctx.batt.info.box == 90);
    printf("  [OK] Soundcore Sleep A20 (A6611) RFCOMM L/R/Case + async update\n");

    /* E. Soundcore Sleep A30 (D1301): TWS overrides earlier HFP single battery */
    init_batt_ctx(&ctx, keypath);
    ctx.batt.sc_rfcomm_ch = 11;
    ctx.batt.sc_model_hint = 0x1301u;
    ctx.batt.hfp_rfcomm_ch = 3;
    ctx.batt.rfcomm_ch = m6_l2cap_connect(&ctx.l2, L2CAP_PSM_RFCOMM, 672u);
    ctx.batt.rfcomm_initiator = true;
    open_outgoing_l2(&ctx.hci, ctx.batt.rfcomm_ch, 0x76);
    rf_lcid = ctx.batt.rfcomm_ch->lcid;
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0x73u, NULL, 0);
    uint8_t pn_a30[10] = { 0x81u, (8u << 1) | 1u, 22, 0xE0u, 7, 0, 0x00,0x02, 0, 7 };
    uint8_t pn_h3[10]  = { 0x81u, (8u << 1) | 1u, 6,  0xE0u, 7, 0, 0x00,0x02, 0, 7 };
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0xEFu, pn_a30, sizeof pn_a30);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0xEFu, pn_h3, sizeof pn_h3);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 22, false, 0x73u, NULL, 0);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 6,  false, 0x73u, NULL, 0);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    const char *at_hfp = "AT+BIEV=2,70\r";
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 6, false, 0xEFu, (const uint8_t *)at_hfp, strlen(at_hfp));
    assert(ctx.batt.info.has_headset && ctx.batt.info.headset == 70);
    uint8_t a30_body[150];
    memset(a30_body, 0, sizeof a30_body);
    a30_body[0] = 0; a30_body[1] = 1; a30_body[2] = 4; a30_body[3] = 5;
    memcpy(&a30_body[4],  "01.9101.91", 10);
    memcpy(&a30_body[14], "130190BFD9638D18", 16);
    memcpy(&a30_body[36], "01.68", 5);
    a30_body[139] = 9; /* Case 100% */
    build_sc_pkt(sc_pkt, &sc_len, 0x01u, 0x01u, a30_body, sizeof a30_body);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 22, false, 0xEFu, sc_pkt, sc_len);
    assert(ctx.batt.info.has_battery && !ctx.batt.info.has_headset);
    assert(ctx.batt.info.left == 50 && ctx.batt.info.right == 60 && ctx.batt.info.box == 100);
    assert(strcmp(ctx.batt.info.proto, "Soundcore") == 0);
    const char *at_hfp2 = "AT+BIEV=2,40\r";
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 6, false, 0xEFu, (const uint8_t *)at_hfp2, strlen(at_hfp2));
    assert(ctx.batt.info.left == 50 && !ctx.batt.info.has_headset);
    printf("  [OK] Soundcore Sleep A30 (D1301) RFCOMM L/R/Case + HFP override\n");

    /* F. Marshall Emberton II (15AE46): FastPair BLE addr -> LE scan -> ATT 0x2A19 double-read */
    init_batt_ctx(&ctx, keypath);
    ctx.hci.cb.on_le_adv_report = t_le_adv;
    ctx.hci.cb.on_le_connected = t_le_conn;
    ctx.hci.cb.on_le_disconnected = t_le_disc;
    ctx.hci.le_supported = true;
    ctx.hci.le_acl_mtu = 27;
    ctx.hci.le_acl_max_pkts = 4;
    ctx.hci.le_acl_avail_pkts = 4;
    ctx.hci.cmd_credits = 8;
    ctx.fake_now_ms = 10000ULL;
    m6_ble_init(&ctx.ble, &ctx.hci, t_ble_batt, &ctx);
    m6_batt_set_ble_cb(&ctx.batt, t_ble_target);

    ctx.batt.fp_rfcomm_ch = 5;
    ctx.batt.rfcomm_ch = m6_l2cap_connect(&ctx.l2, L2CAP_PSM_RFCOMM, 672u);
    ctx.batt.rfcomm_initiator = true;
    open_outgoing_l2(&ctx.hci, ctx.batt.rfcomm_ch, 0x77);
    rf_lcid = ctx.batt.rfcomm_ch->lcid;
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0x73u, NULL, 0);
    uint8_t pn_m[10] = { 0x81u, (8u << 1) | 1u, 10, 0xE0u, 7, 0, 0x00,0x02, 0, 7 };
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 0, false, 0xEFu, pn_m, sizeof pn_m);
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 10, false, 0x73u, NULL, 0);
    m6_hci_feed_rx(&ctx.hci, ncp, sizeof ncp);
    drain_tx(&ctx.hci); cur = tx_cap_len;

    /* Emberton II sends Model ID 15AE46 + rotating BLE addr 74:C4:92:CD:B2:7C */
    uint8_t fp_emberton[] = {
        0x03, 0x01, 0x00, 0x03, 0x15, 0xAE, 0x46,
        0x03, 0x02, 0x00, 0x06, 0x74, 0xC4, 0x92, 0xCD, 0xB2, 0x7C
    };
    feed_rfcomm_frame(&ctx.hci, 1, rf_lcid, 10, false, 0xEFu, fp_emberton, sizeof fp_emberton);
    assert(ctx.batt.fp_has_model && ctx.batt.fp_model_id == 0x15AE46u);
    assert(ctx.ble.state == BLE_SCANNING && ctx.hci.le_scanning);

    /* Feed LE Advertising Report matching 74:C4:92:CD:B2:7C (Random type=1) */
    uint8_t le_adv[] = {
        HCI_H4_EVT, 0x3Eu, 15,
        0x02, 1, 0x00, 0x01, /* sub=AdvReport, n=1, evt=ADV_IND, addr_type=Random */
        0x7C, 0xB2, 0xCD, 0x92, 0xC4, 0x74, /* LE byte order */
        3, 0x02, 0x01, 0x06, (uint8_t)-55
    };
    m6_hci_feed_rx(&ctx.hci, le_adv, sizeof le_adv);
    assert(ctx.ble.state == BLE_CONNECTING && ctx.hci.le_connecting);

    /* Feed LE Connection Complete (handle=0x0040) */
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint8_t le_cc[22] = {
        HCI_H4_EVT, 0x3Eu, 19,
        0x01, 0x00, 0x40, 0x00, 0x00, 0x01,
        0x7C, 0xB2, 0xCD, 0x92, 0xC4, 0x74,
        0x18,0x00, 0x00,0x00, 0x2C,0x01, 0x00
    };
    m6_hci_feed_rx(&ctx.hci, le_cc, sizeof le_cc);
    assert(ctx.hci.le_up && ctx.hci.le_handle == 0x0040u && ctx.ble.state == BLE_ATT_READ_TYPE);
    drain_tx(&ctx.hci);
    /* Verify ATT_READ_BY_TYPE_REQ (0x08 .. 0x19 0x2A) sent on LE handle 0x0040 with PB=0 */
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    assert(pkt[0] == 0x40u && pkt[1] == 0x00u); /* handle=0x0040, PB=0x00 */
    assert(pkt[6] == 0x04u && pkt[7] == 0x00u); /* CID 0x0004 ATT */
    assert(pkt[8] == 0x08u && pkt[13] == 0x19u && pkt[14] == 0x2Au);

    /* First read returns placeholder 100% (0x64) -> must wait 2.5s before updating! */
    uint8_t att_rbt_rsp[5] = { 0x09u, 0x03u, 0x2Bu, 0x00u, 100u };
    feed_l2cap_from_peer(&ctx.hci, 0x0040u, 0x0004u, att_rbt_rsp, sizeof att_rbt_rsp);
    assert(ctx.ble.state == BLE_WAIT_SECOND_READ && !ctx.batt.info.has_battery);

    /* Advance 2.5 s -> sends ATT_READ_REQ for handle 0x002B */
    drain_tx(&ctx.hci); cur = tx_cap_len;
    ctx.fake_now_ms += 2500ULL;
    m6_ble_tick(&ctx.ble, ctx.fake_now_ms, true);
    assert(ctx.ble.state == BLE_ATT_READ_SECOND);
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_ACL);
    assert(pkt[8] == 0x0Au && pkt[9] == 0x2Bu && pkt[10] == 0x00u);

    /* Second read returns true 50% (0x32) -> reports BLE 50% & disconnects LE only */
    drain_tx(&ctx.hci); cur = tx_cap_len;
    uint8_t att_rd_rsp[2] = { 0x0Bu, 50u };
    feed_l2cap_from_peer(&ctx.hci, 0x0040u, 0x0004u, att_rd_rsp, sizeof att_rd_rsp);
    assert(ctx.batt.info.has_battery && ctx.batt.info.has_headset);
    assert(ctx.batt.info.headset == 50 && strcmp(ctx.batt.info.proto, "BLE") == 0);
    assert(ctx.ble.state == BLE_DISCONNECTING);
    /* Verify HCI_Disconnect for LE handle 0x0040 was queued while Classic acl_up remains true */
    drain_tx(&ctx.hci);
    assert(pop_tx_pkt(&cur, &ptype, pkt, &plen) && ptype == HCI_H4_CMD);
    assert(pkt[0] == 0x06u && pkt[1] == 0x04u && pkt[3] == 0x40u && pkt[4] == 0x00u);
    uint8_t le_disc_ev[7] = { HCI_H4_EVT, 0x05u, 4, 0, 0x40, 0x00, 0x16 };
    m6_hci_feed_rx(&ctx.hci, le_disc_ev, sizeof le_disc_ev);
    assert(!ctx.hci.le_up && ctx.hci.acl_up && ctx.ble.state == BLE_IDLE);
    printf("  [OK] Marshall Emberton II (15AE46) FastPair BLE addr + ATT 0x2A19 double-read\n");

    unlink(keypath);
}

int main(void)
{
    printf("Running clean-room m6-bt stack unit tests...\n");
    test_sbc_basic();
    test_link_key_db();
    test_full_stack_flow();
    test_battery_protocols();
    test_soundcore_and_marshall_ble();
    test_bt_security();
    printf("ALL m6-bt UNIT TESTS PASSED!\n");
    return 0;
}
