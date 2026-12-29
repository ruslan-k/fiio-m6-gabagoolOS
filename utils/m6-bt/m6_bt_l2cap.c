/*
 * Clean-room Bluetooth Classic L2CAP (Basic Mode), SDP Server, and basic
 * AVCTP/AVRCP responder for FiiO M6.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_l2cap.h"

#include <stdio.h>
#include <string.h>

/* L2CAP Signaling Command Codes */
#define L2CAP_SIG_CMD_REJECT    0x01u
#define L2CAP_SIG_CONN_REQ      0x02u
#define L2CAP_SIG_CONN_RSP      0x03u
#define L2CAP_SIG_CFG_REQ       0x04u
#define L2CAP_SIG_CFG_RSP       0x05u
#define L2CAP_SIG_DISCONN_REQ   0x06u
#define L2CAP_SIG_DISCONN_RSP   0x07u
#define L2CAP_SIG_ECHO_REQ      0x08u
#define L2CAP_SIG_ECHO_RSP      0x09u
#define L2CAP_SIG_INFO_REQ      0x0Au
#define L2CAP_SIG_INFO_RSP      0x0Bu

static inline void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static inline uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static inline uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint8_t alloc_ident(struct m6_bt_l2cap *l2)
{
    l2->next_ident++;
    if (l2->next_ident == 0)
        l2->next_ident = 1;
    return l2->next_ident;
}

static int l2cap_send_raw(struct m6_bt_l2cap *l2, uint16_t cid,
                          const uint8_t *payload, size_t len)
{
    if (!l2->hci || !l2->handle || len > 1600)
        return -1;
    uint8_t pdu[1604];
    put_le16(&pdu[0], (uint16_t)len);
    put_le16(&pdu[2], cid);
    if (len)
        memcpy(&pdu[4], payload, len);
    return m6_hci_send_acl(l2->hci, l2->handle, pdu, 4u + len);
}

static int l2cap_send_sig(struct m6_bt_l2cap *l2, uint8_t code, uint8_t ident,
                          const uint8_t *data, uint16_t len)
{
    uint8_t buf[64];
    if (4u + len > sizeof buf)
        return -1;
    buf[0] = code;
    buf[1] = ident;
    put_le16(&buf[2], len);
    if (len && data)
        memcpy(&buf[4], data, len);
    return l2cap_send_raw(l2, L2CAP_CID_SIGNALING, buf, 4u + len);
}

static struct m6_l2cap_ch *ch_alloc(struct m6_bt_l2cap *l2)
{
    for (int i = 0; i < M6_L2CAP_MAX_CH; i++) {
        if (l2->ch[i].state == L2CAP_CH_FREE) {
            memset(&l2->ch[i], 0, sizeof l2->ch[i]);
            l2->ch[i].lcid = (uint16_t)(0x0040u + (unsigned)i);
            l2->ch[i].remote_mtu = 672u;
            return &l2->ch[i];
        }
    }
    return NULL;
}

static struct m6_l2cap_ch *ch_by_lcid(struct m6_bt_l2cap *l2, uint16_t lcid)
{
    for (int i = 0; i < M6_L2CAP_MAX_CH; i++) {
        if (l2->ch[i].state != L2CAP_CH_FREE && l2->ch[i].lcid == lcid)
            return &l2->ch[i];
    }
    return NULL;
}

static void l2cap_send_cfg_req(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch)
{
    uint8_t p[8];
    put_le16(&p[0], ch->rcid);
    put_le16(&p[2], 0x0000u); /* flags */
    p[4] = 0x01u;             /* Option: MTU */
    p[5] = 0x02u;             /* Length: 2 */
    put_le16(&p[6], ch->local_mtu);
    ch->pending_ident = alloc_ident(l2);
    l2cap_send_sig(l2, L2CAP_SIG_CFG_REQ, ch->pending_ident, p, 8);
}

static bool l2cap_is_internal_ch(const struct m6_l2cap_ch *ch)
{
    return (ch->psm == L2CAP_PSM_SDP && !ch->outgoing) ||
           ch->psm == L2CAP_PSM_AVCTP;
}

static void l2cap_check_open(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch)
{
    if (ch->state == L2CAP_CH_CONFIG && ch->cfg_in_done && ch->cfg_out_done) {
        ch->state = L2CAP_CH_OPEN;
        printf("L2CAP open psm=0x%04x lcid=0x%04x rcid=0x%04x mtu=%u\n",
               (unsigned)ch->psm, (unsigned)ch->lcid, (unsigned)ch->rcid,
               (unsigned)ch->remote_mtu);
        fflush(stdout);
        if (l2->cb.on_open && !l2cap_is_internal_ch(ch))
            l2->cb.on_open(l2, ch, l2->ud);
    }
}

/* ============================================================================
 * Minimal SDP Server (PSM 0x0001)
 * Advertises A2DP Audio Source (0x110A), AVRCP Target (0x110C), and
 * AVRCP Controller (0x110E) with full ContinuationState pagination for
 * peers with small SDP MTUs (e.g. 48 bytes).
 * ============================================================================ */

/* Pre-encoded SDP attribute lists (each is a Data Element Sequence of [uint16 attr_id, value]). */
static const uint8_t sdp_rec_a2dp_src[] = {
    0x35, 0x3D,
    /* 0x0000 ServiceRecordHandle: 0x00010001 */
    0x09, 0x00, 0x00, 0x0A, 0x00, 0x01, 0x00, 0x01,
    /* 0x0001 ServiceClassIDList: [UUID16 0x110A A2DP Source] */
    0x09, 0x00, 0x01, 0x35, 0x03, 0x19, 0x11, 0x0A,
    /* 0x0004 ProtocolDescriptorList: [[L2CAP, 0x0019], [AVDTP, 0x0103]] */
    0x09, 0x00, 0x04, 0x35, 0x10,
        0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x19,
        0x35, 0x06, 0x19, 0x00, 0x19, 0x09, 0x01, 0x03,
    /* 0x0005 BrowseGroupList: [PublicBrowseRoot 0x1002] */
    0x09, 0x00, 0x05, 0x35, 0x03, 0x19, 0x10, 0x02,
    /* 0x0009 BluetoothProfileDescriptorList: [[A2DP 0x110D, 0x0103]] */
    0x09, 0x00, 0x09, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0D, 0x09, 0x01, 0x03,
    /* 0x0311 SupportedFeatures: 0x0001 (Player) */
    0x09, 0x03, 0x11, 0x09, 0x00, 0x01,
};

static const uint8_t sdp_rec_avrcp_tg[] = {
    0x35, 0x3D,
    /* 0x0000 ServiceRecordHandle: 0x00010002 */
    0x09, 0x00, 0x00, 0x0A, 0x00, 0x01, 0x00, 0x02,
    /* 0x0001 ServiceClassIDList: [UUID16 0x110C AVRCP Target] */
    0x09, 0x00, 0x01, 0x35, 0x03, 0x19, 0x11, 0x0C,
    /* 0x0004 ProtocolDescriptorList: [[L2CAP, 0x0017], [AVCTP, 0x0104]] */
    0x09, 0x00, 0x04, 0x35, 0x10,
        0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x17,
        0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x04,
    /* 0x0005 BrowseGroupList: [PublicBrowseRoot 0x1002] */
    0x09, 0x00, 0x05, 0x35, 0x03, 0x19, 0x10, 0x02,
    /* 0x0009 BluetoothProfileDescriptorList: [[AVRCP 0x110E, 0x0104]] */
    0x09, 0x00, 0x09, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0E, 0x09, 0x01, 0x04,
    /* 0x0311 SupportedFeatures: 0x0001 (Category 1 Player) */
    0x09, 0x03, 0x11, 0x09, 0x00, 0x01,
};

static const uint8_t sdp_rec_avrcp_ct[] = {
    0x35, 0x40,
    /* 0x0000 ServiceRecordHandle: 0x00010003 */
    0x09, 0x00, 0x00, 0x0A, 0x00, 0x01, 0x00, 0x03,
    /* 0x0001 ServiceClassIDList: [UUID16 0x110E, 0x110F] */
    0x09, 0x00, 0x01, 0x35, 0x06, 0x19, 0x11, 0x0E, 0x19, 0x11, 0x0F,
    /* 0x0004 ProtocolDescriptorList: [[L2CAP, 0x0017], [AVCTP, 0x0104]] */
    0x09, 0x00, 0x04, 0x35, 0x10,
        0x35, 0x06, 0x19, 0x01, 0x00, 0x09, 0x00, 0x17,
        0x35, 0x06, 0x19, 0x00, 0x17, 0x09, 0x01, 0x04,
    /* 0x0005 BrowseGroupList: [PublicBrowseRoot 0x1002] */
    0x09, 0x00, 0x05, 0x35, 0x03, 0x19, 0x10, 0x02,
    /* 0x0009 BluetoothProfileDescriptorList: [[AVRCP 0x110E, 0x0104]] */
    0x09, 0x00, 0x09, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x0E, 0x09, 0x01, 0x04,
    /* 0x0311 SupportedFeatures: 0x0002 (Category 2 Monitor) */
    0x09, 0x03, 0x11, 0x09, 0x00, 0x02,
};

static const uint8_t sdp_rec_hfp_ag[] = {
    0x35, 0x44,
    /* 0x0000 ServiceRecordHandle: 0x00010004 */
    0x09, 0x00, 0x00, 0x0A, 0x00, 0x01, 0x00, 0x04,
    /* 0x0001 ServiceClassIDList: [UUID16 0x111F HFP AG, 0x1203 Generic Audio] */
    0x09, 0x00, 0x01, 0x35, 0x06, 0x19, 0x11, 0x1F, 0x19, 0x12, 0x03,
    /* 0x0004 ProtocolDescriptorList: [[L2CAP 0x0100], [RFCOMM 0x0003, ch 1]] */
    0x09, 0x00, 0x04, 0x35, 0x0C,
        0x35, 0x03, 0x19, 0x01, 0x00,
        0x35, 0x05, 0x19, 0x00, 0x03, 0x08, 0x01,
    /* 0x0005 BrowseGroupList: [PublicBrowseRoot 0x1002] */
    0x09, 0x00, 0x05, 0x35, 0x03, 0x19, 0x10, 0x02,
    /* 0x0009 BluetoothProfileDescriptorList: [[HFP 0x111E, 0x0107]] */
    0x09, 0x00, 0x09, 0x35, 0x08, 0x35, 0x06, 0x19, 0x11, 0x1E, 0x09, 0x01, 0x07,
    /* 0x0301 Network: 0x00 */
    0x09, 0x03, 0x01, 0x08, 0x00,
    /* 0x0311 SupportedFeatures: 0x0100 (HF Indicators) */
    0x09, 0x03, 0x11, 0x09, 0x01, 0x00,
};

struct sdp_record_def {
    uint32_t handle;
    uint16_t uuids[6];
    const uint8_t *data;
    size_t len;
};

static const struct sdp_record_def sdp_records[] = {
    { 0x00010001u, { 0x110Au, 0x110Du, 0x0100u, 0x0019u, 0x1002u, 0 }, sdp_rec_a2dp_src, sizeof sdp_rec_a2dp_src },
    { 0x00010002u, { 0x110Cu, 0x110Eu, 0x0100u, 0x0017u, 0x1002u, 0 }, sdp_rec_avrcp_tg, sizeof sdp_rec_avrcp_tg },
    { 0x00010003u, { 0x110Eu, 0x110Fu, 0x0100u, 0x0017u, 0x1002u, 0 }, sdp_rec_avrcp_ct, sizeof sdp_rec_avrcp_ct },
    { 0x00010004u, { 0x111Fu, 0x1203u, 0x111Eu, 0x0100u, 0x0003u, 0x1002u }, sdp_rec_hfp_ag, sizeof sdp_rec_hfp_ag },
};

/* Parse a Data Element header at p[0..end]. Returns header size, sets *val_len. */
static size_t sdp_de_hdr(const uint8_t *p, size_t avail, uint8_t *type_out, size_t *val_len)
{
    if (avail < 1) return 0;
    uint8_t b = p[0];
    uint8_t type = b >> 3;
    uint8_t sz = b & 0x07u;
    *type_out = type;
    if (type == 0) { *val_len = 0; return 1; }
    if (sz <= 4) { *val_len = (size_t)1u << sz; return (*val_len <= avail - 1u) ? 1 : 0; }
    if (sz == 5) { if (avail < 2) return 0; *val_len = p[1]; return (*val_len <= avail - 2u) ? 2 : 0; }
    if (sz == 6) { if (avail < 3) return 0; *val_len = get_be16(&p[1]); return (*val_len <= avail - 3u) ? 3 : 0; }
    if (sz == 7) { if (avail < 5) return 0; *val_len = get_be32(&p[1]); return (*val_len <= avail - 5u) ? 5 : 0; }
    return 0;
}

static bool sdp_rec_has_uuid16(const struct sdp_record_def *r, uint16_t u)
{
    for (int i = 0; i < 6 && r->uuids[i]; i++)
        if (r->uuids[i] == u)
            return true;
    return false;
}

static bool sdp_pattern_matches(const struct sdp_record_def *r, const uint8_t *pat, size_t pat_len)
{
    uint8_t t = 0;
    size_t slen = 0;
    size_t h = sdp_de_hdr(pat, pat_len, &t, &slen);
    if (!h || t != 6) return false; /* expect DES */
    const uint8_t *p = pat + h;
    size_t rem = slen;
    int matched = 0;
    while (rem > 0) {
        uint8_t et = 0;
        size_t el = 0;
        size_t eh = sdp_de_hdr(p, rem, &et, &el);
        if (!eh) return false;
        if (et == 3) { /* UUID */
            uint16_t u16 = 0;
            if (el == 2) u16 = get_be16(p + eh);
            else if (el == 4) u16 = get_be16(p + eh + 2);
            else if (el == 16) u16 = get_be16(p + eh + 2);
            if (!sdp_rec_has_uuid16(r, u16))
                return false;
            matched++;
        }
        p += eh + el;
        rem -= eh + el;
    }
    return matched > 0;
}

static void sdp_send_paged(struct m6_bt_l2cap *l2, const struct m6_l2cap_ch *ch,
                           uint8_t rsp_pdu, uint16_t tid,
                           uint16_t max_bytes, uint16_t offset)
{
    if (offset > l2->sdp_resp_len)
        offset = (uint16_t)l2->sdp_resp_len;
    size_t left = l2->sdp_resp_len - offset;
    /* Account for L2CAP MTU minus 5-byte SDP header, 2-byte count, 3-byte cont state */
    size_t mtu_cap = (ch->remote_mtu > 16u) ? (size_t)(ch->remote_mtu - 12u) : 32u;
    size_t chunk = left;
    if (chunk > max_bytes) chunk = max_bytes;
    if (chunk > mtu_cap)   chunk = mtu_cap;

    uint8_t out[600];
    if (chunk > sizeof(out) - 12u) chunk = sizeof(out) - 12u;
    bool more = (offset + chunk < l2->sdp_resp_len);
    uint16_t cont_bytes = more ? 3u : 1u;
    uint16_t plen = (uint16_t)(2u + chunk + cont_bytes);

    out[0] = rsp_pdu;
    put_be16(&out[1], tid);
    put_be16(&out[3], plen);
    put_be16(&out[5], (uint16_t)chunk);
    if (chunk)
        memcpy(&out[7], &l2->sdp_resp[offset], chunk);
    if (more) {
        out[7 + chunk] = 2u;
        put_be16(&out[8 + chunk], (uint16_t)(offset + chunk));
    } else {
        out[7 + chunk] = 0u;
    }
    l2cap_send_raw(l2, ch->rcid, out, 5u + plen);
}

static void sdp_on_data(struct m6_bt_l2cap *l2, const struct m6_l2cap_ch *ch,
                        const uint8_t *d, size_t len)
{
    if (len < 5) return;
    uint8_t pdu = d[0];
    uint16_t tid = get_be16(&d[1]);
    uint16_t plen = get_be16(&d[3]);
    if (5u + plen > len) return;
    const uint8_t *p = d + 5;

    if (pdu == 0x02u) { /* ServiceSearchRequest */
        uint8_t t = 0; size_t slen = 0;
        size_t h = sdp_de_hdr(p, plen, &t, &slen);
        if (!h || h + slen + 3u > plen) return;
        uint16_t max_rec = get_be16(p + h + slen);
        uint32_t handles[8];
        int nh = 0;
        for (size_t i = 0; i < sizeof(sdp_records) / sizeof(sdp_records[0]); i++) {
            if (sdp_pattern_matches(&sdp_records[i], p, h + slen) && nh < 8 && nh < (int)max_rec)
                handles[nh++] = sdp_records[i].handle;
        }
        uint8_t out[64];
        uint16_t rplen = (uint16_t)(4u + nh * 4u + 1u);
        out[0] = 0x03u;
        put_be16(&out[1], tid);
        put_be16(&out[3], rplen);
        put_be16(&out[5], (uint16_t)nh);
        put_be16(&out[7], (uint16_t)nh);
        for (int i = 0; i < nh; i++)
            put_be32(&out[9 + i * 4], handles[i]);
        out[9 + nh * 4] = 0; /* no continuation */
        l2cap_send_raw(l2, ch->rcid, out, 5u + rplen);
    } else if (pdu == 0x04u) { /* ServiceAttributeRequest */
        if (plen < 8) return;
        uint32_t handle = get_be32(p);
        uint16_t max_bytes = get_be16(p + 4);
        uint8_t t = 0; size_t alen = 0;
        size_t h = sdp_de_hdr(p + 6, (size_t)(plen - 6), &t, &alen);
        if (!h || 6u + h + alen + 1u > plen) return;
        const uint8_t *cs = p + 6u + h + alen;
        uint16_t off = (cs[0] == 2 && (size_t)(cs - p) + 3u <= plen) ? get_be16(cs + 1) : 0;
        if (off == 0) {
            l2->sdp_resp_len = 0;
            for (size_t i = 0; i < sizeof(sdp_records) / sizeof(sdp_records[0]); i++) {
                if (sdp_records[i].handle == handle) {
                    memcpy(l2->sdp_resp, sdp_records[i].data, sdp_records[i].len);
                    l2->sdp_resp_len = sdp_records[i].len;
                    break;
                }
            }
            if (l2->sdp_resp_len == 0) {
                l2->sdp_resp[0] = 0x35; l2->sdp_resp[1] = 0x00;
                l2->sdp_resp_len = 2;
            }
        }
        sdp_send_paged(l2, ch, 0x05u, tid, max_bytes, off);
    } else if (pdu == 0x06u) { /* ServiceSearchAttributeRequest */
        uint8_t t = 0; size_t slen = 0;
        size_t h = sdp_de_hdr(p, plen, &t, &slen);
        if (!h || h + slen + 3u > plen) return;
        uint16_t max_bytes = get_be16(p + h + slen);
        size_t aoff = h + slen + 2u;
        uint8_t at = 0; size_t alen = 0;
        size_t ah = sdp_de_hdr(p + aoff, (size_t)(plen - aoff), &at, &alen);
        if (!ah || aoff + ah + alen + 1u > plen) return;
        const uint8_t *cs = p + aoff + ah + alen;
        uint16_t off = (cs[0] == 2 && (size_t)(cs - p) + 3u <= plen) ? get_be16(cs + 1) : 0;
        if (off == 0) {
            /* Outer DES header (0x36 + 2-byte length) containing all matching records */
            size_t pos = 3;
            for (size_t i = 0; i < sizeof(sdp_records) / sizeof(sdp_records[0]); i++) {
                if (sdp_pattern_matches(&sdp_records[i], p, h + slen)) {
                    if (pos + sdp_records[i].len <= sizeof(l2->sdp_resp)) {
                        memcpy(&l2->sdp_resp[pos], sdp_records[i].data, sdp_records[i].len);
                        pos += sdp_records[i].len;
                    }
                }
            }
            l2->sdp_resp[0] = 0x36u;
            put_be16(&l2->sdp_resp[1], (uint16_t)(pos - 3u));
            l2->sdp_resp_len = pos;
        }
        sdp_send_paged(l2, ch, 0x07u, tid, max_bytes, off);
    }
}

/* ============================================================================
 * Minimal AVCTP / AVRCP Target Responder (PSM 0x0017)
 * ============================================================================ */

static void avctp_on_data(struct m6_bt_l2cap *l2, const struct m6_l2cap_ch *ch,
                          const uint8_t *d, size_t len)
{
    if (len < 3) return;
    uint8_t hdr0 = d[0];
    uint8_t tlabel = hdr0 >> 4;
    uint8_t ptype = (hdr0 >> 2) & 0x03u;
    uint8_t cr = (hdr0 >> 1) & 0x01u;
    uint16_t pid = get_be16(&d[1]);

    if (cr != 0 || ptype != 0)
        return; /* Only respond to single-packet commands */

    uint8_t out[64];
    if (pid != 0x110Eu) {
        out[0] = (uint8_t)((tlabel << 4) | 0x03u); /* C/R=1, IPID=1 */
        put_be16(&out[1], pid);
        l2cap_send_raw(l2, ch->rcid, out, 3);
        return;
    }

    if (len < 6) return;
    const uint8_t *avc = d + 3;
    size_t avc_len = len - 3;
    uint8_t opcode = avc[2];

    out[0] = (uint8_t)((tlabel << 4) | 0x02u); /* Single, Response (CR=1), IPID=0 */
    put_be16(&out[1], 0x110Eu);

    if (opcode == 0x30u && avc_len >= 8) { /* UNIT INFO */
        out[3] = 0x0Cu; /* STABLE */
        out[4] = 0xFFu;
        out[5] = 0x30u;
        out[6] = 0x07u;
        out[7] = 0x48u; /* Panel subunit */
        out[8] = 0x00u; out[9] = 0x19u; out[10] = 0x58u;
        l2cap_send_raw(l2, ch->rcid, out, 11);
    } else if (opcode == 0x31u && avc_len >= 8) { /* SUBUNIT INFO */
        out[3] = 0x0Cu; /* STABLE */
        out[4] = 0xFFu;
        out[5] = 0x31u;
        out[6] = 0x07u;
        out[7] = 0x48u; /* Panel */
        out[8] = 0xFFu; out[9] = 0xFFu; out[10] = 0xFFu;
        l2cap_send_raw(l2, ch->rcid, out, 11);
    } else if (opcode == 0x7Cu && avc_len >= 5) { /* PASS THROUGH */
        uint8_t op_raw = avc[3];
        bool pressed = (op_raw & 0x80u) == 0;
        uint8_t op_id = op_raw & 0x7Fu;
        printf("AVRCP Pass-Through op=0x%02x %s\n", op_id, pressed ? "PRESS" : "RELEASE");
        fflush(stdout);
        if (l2->cb.on_avrcp_op)
            l2->cb.on_avrcp_op(l2, op_id, pressed, l2->ud);
        size_t copy = avc_len < 32 ? avc_len : 32;
        memcpy(&out[3], avc, copy);
        out[3] = 0x09u; /* ACCEPTED */
        l2cap_send_raw(l2, ch->rcid, out, 3u + copy);
    } else if (opcode == 0x00u && avc_len >= 10 &&
               avc[3] == 0x00u && avc[4] == 0x19u && avc[5] == 0x58u) {
        /* Bluetooth SIG AVRCP Vendor Dependent PDU */
        uint8_t pdu_id = avc[6];
        uint16_t plen = get_be16(&avc[8]);
        out[3] = 0x08u; /* default NOT IMPLEMENTED */
        out[4] = avc[1];
        out[5] = 0x00u;
        out[6] = 0x00u; out[7] = 0x19u; out[8] = 0x58u;
        out[9] = pdu_id;
        out[10] = 0x00u; /* packet type single */

        if (pdu_id == 0x10u && plen >= 1 && avc_len >= 11) { /* GetCapabilities */
            uint8_t cap = avc[10];
            if (cap == 0x02u) { /* Company ID */
                out[3] = 0x0Cu; /* STABLE */
                put_be16(&out[11], 5);
                out[13] = 0x02u; out[14] = 1;
                out[15] = 0x00u; out[16] = 0x19u; out[17] = 0x58u;
                l2cap_send_raw(l2, ch->rcid, out, 18);
                return;
            } else if (cap == 0x03u) { /* Events Supported */
                out[3] = 0x0Cu; /* STABLE */
                put_be16(&out[11], 3);
                out[13] = 0x03u; out[14] = 1;
                out[15] = 0x01u; /* EVENT_PLAYBACK_STATUS_CHANGED */
                l2cap_send_raw(l2, ch->rcid, out, 16);
                return;
            }
        } else if (pdu_id == 0x18u && plen >= 1 && avc_len >= 11) { /* InformBatteryStatusOfCT */
            uint8_t bstat = avc[10];
            if (l2->cb.on_avrcp_battery)
                l2->cb.on_avrcp_battery(l2, bstat, l2->ud);
            out[3] = 0x09u; /* ACCEPTED */
            put_be16(&out[11], 0);
            l2cap_send_raw(l2, ch->rcid, out, 13);
            return;
        } else if (pdu_id == 0x30u) { /* GetPlayStatus */
            out[3] = 0x0Cu; /* STABLE */
            put_be16(&out[11], 9);
            put_be32(&out[13], 0xFFFFFFFFu); /* length unknown */
            put_be32(&out[17], 0xFFFFFFFFu); /* position unknown */
            out[21] = 0x01u;                 /* PLAYING */
            l2cap_send_raw(l2, ch->rcid, out, 22);
            return;
        } else if (pdu_id == 0x31u && plen >= 5 && avc_len >= 15) { /* RegisterNotification */
            uint8_t ev_id = avc[10];
            if (ev_id == 0x01u) { /* PlaybackStatusChanged */
                out[3] = 0x0Fu; /* INTERIM */
                put_be16(&out[11], 2);
                out[13] = 0x01u;
                out[14] = 0x01u; /* PLAYING */
                l2cap_send_raw(l2, ch->rcid, out, 15);
                return;
            }
        }
        put_be16(&out[11], 0);
        l2cap_send_raw(l2, ch->rcid, out, 13);
    } else {
        size_t copy = avc_len < 16 ? avc_len : 16;
        memcpy(&out[3], avc, copy);
        out[3] = 0x08u; /* NOT IMPLEMENTED */
        l2cap_send_raw(l2, ch->rcid, out, 3u + copy);
    }
}

/* ============================================================================
 * L2CAP Signaling Handler (CID 0x0001)
 * ============================================================================ */

static void l2cap_on_signaling(struct m6_bt_l2cap *l2, const uint8_t *d, size_t len)
{
    size_t off = 0;
    while (off + 4u <= len) {
        uint8_t code = d[off];
        uint8_t ident = d[off + 1];
        uint16_t clen = get_le16(&d[off + 2]);
        if (off + 4u + clen > len)
            break;
        const uint8_t *p = &d[off + 4u];
        off += 4u + clen;

        switch (code) {
        case L2CAP_SIG_CONN_REQ: {
            if (clen < 4) break;
            uint16_t psm = get_le16(&p[0]);
            uint16_t scid = get_le16(&p[2]);
            uint8_t rsp[8];
            if (scid < 0x0040u) {
                put_le16(&rsp[0], 0x0000u);
                put_le16(&rsp[2], scid);
                put_le16(&rsp[4], 0x0006u); /* Invalid Source CID */
                put_le16(&rsp[6], 0x0000u);
                l2cap_send_sig(l2, L2CAP_SIG_CONN_RSP, ident, rsp, 8);
                break;
            }
            bool supported = (psm == L2CAP_PSM_SDP ||
                              psm == L2CAP_PSM_RFCOMM ||
                              psm == L2CAP_PSM_AVDTP ||
                              psm == L2CAP_PSM_AVCTP);
            /* Require link-layer encryption before accepting any profile
             * channel (AVDTP/AVCTP/RFCOMM); only SDP may run before enc. */
            if (supported && psm != L2CAP_PSM_SDP && (!l2->hci || !l2->hci->acl_encrypted)) {
                put_le16(&rsp[0], 0x0000u);
                put_le16(&rsp[2], scid);
                put_le16(&rsp[4], 0x0003u); /* Connection refused - security block */
                put_le16(&rsp[6], 0x0000u);
                l2cap_send_sig(l2, L2CAP_SIG_CONN_RSP, ident, rsp, 8);
                break;
            }
            struct m6_l2cap_ch *ch = supported ? ch_alloc(l2) : NULL;
            if (!ch) {
                put_le16(&rsp[0], 0x0000u);
                put_le16(&rsp[2], scid);
                put_le16(&rsp[4], supported ? 0x0004u : 0x0002u); /* No resources / PSM not supported */
                put_le16(&rsp[6], 0x0000u);
                l2cap_send_sig(l2, L2CAP_SIG_CONN_RSP, ident, rsp, 8);
                break;
            }
            ch->state = L2CAP_CH_CONFIG;
            ch->psm = psm;
            ch->rcid = scid;
            ch->local_mtu = (psm == L2CAP_PSM_AVDTP) ? 1017u : 672u;
            ch->outgoing = false;
            put_le16(&rsp[0], ch->lcid);
            put_le16(&rsp[2], scid);
            put_le16(&rsp[4], 0x0000u); /* Connection successful */
            put_le16(&rsp[6], 0x0000u);
            l2cap_send_sig(l2, L2CAP_SIG_CONN_RSP, ident, rsp, 8);
            l2cap_send_cfg_req(l2, ch);
            break;
        }

        case L2CAP_SIG_CONN_RSP: {
            if (clen < 8) break;
            uint16_t dcid = get_le16(&p[0]);
            uint16_t scid = get_le16(&p[2]);
            uint16_t res  = get_le16(&p[4]);
            struct m6_l2cap_ch *ch = ch_by_lcid(l2, scid);
            if (!ch || ch->state != L2CAP_CH_WAIT_CONN_RSP) break;
            if (res == 0x0001u) {
                /* Pending: keep waiting for final response */
                ch->rcid = dcid;
                break;
            }
            if (res == 0x0000u) {
                ch->rcid = dcid;
                ch->state = L2CAP_CH_CONFIG;
                l2cap_send_cfg_req(l2, ch);
            } else {
                struct m6_l2cap_ch copy = *ch;
                ch->state = L2CAP_CH_FREE;
                if (l2->cb.on_closed)
                    l2->cb.on_closed(l2, &copy, res, l2->ud);
            }
            break;
        }

        case L2CAP_SIG_CFG_REQ: {
            if (clen < 4) break;
            uint16_t dcid = get_le16(&p[0]);
            uint16_t flags = get_le16(&p[2]);
            struct m6_l2cap_ch *ch = ch_by_lcid(l2, dcid);
            if (!ch) break;

            bool reject_rfc = false;
            size_t o = 4;
            while (o + 2u <= clen) {
                uint8_t otype = p[o] & 0x7Fu;
                uint8_t olen = p[o + 1];
                if (o + 2u + olen > clen) break;
                if (otype == 0x01u && olen == 2) {
                    uint16_t rmtu = get_le16(&p[o + 2]);
                    if (rmtu >= 48) ch->remote_mtu = rmtu;
                } else if (otype == 0x04u && olen >= 1) {
                    if (p[o + 2] != 0x00u)
                        reject_rfc = true; /* Require Basic Mode (0x00) */
                }
                o += 2u + olen;
            }

            if (reject_rfc) {
                uint8_t rsp[17];
                memset(rsp, 0, sizeof rsp);
                put_le16(&rsp[0], ch->rcid);
                put_le16(&rsp[2], 0x0000u);
                put_le16(&rsp[4], 0x0001u); /* Unacceptable parameters */
                rsp[6] = 0x04u;             /* RFC option */
                rsp[7] = 9u;
                rsp[8] = 0x00u;             /* Basic Mode */
                l2cap_send_sig(l2, L2CAP_SIG_CFG_RSP, ident, rsp, 17);
            } else {
                uint8_t rsp[6];
                put_le16(&rsp[0], ch->rcid);
                put_le16(&rsp[2], flags & 0x0001u);
                put_le16(&rsp[4], 0x0000u); /* Success (no unsolicited options) */
                l2cap_send_sig(l2, L2CAP_SIG_CFG_RSP, ident, rsp, 6);
                if ((flags & 0x0001u) == 0) {
                    ch->cfg_in_done = true;
                    l2cap_check_open(l2, ch);
                }
            }
            break;
        }

        case L2CAP_SIG_CFG_RSP: {
            if (clen < 6) break;
            uint16_t scid = get_le16(&p[0]);
            uint16_t flags = get_le16(&p[2]);
            uint16_t res = get_le16(&p[4]);
            struct m6_l2cap_ch *ch = ch_by_lcid(l2, scid);
            if (!ch) break;
            if (res == 0x0000u) {
                if ((flags & 0x0001u) == 0) {
                    ch->cfg_out_done = true;
                    l2cap_check_open(l2, ch);
                }
            } else if (res == 0x0001u) {
                /* Peer suggested different MTU -> adopt and re-request (bounded) */
                if (ch->cfg_retries >= 4u) {
                    m6_l2cap_disconnect(l2, ch);
                    break;
                }
                ch->cfg_retries++;
                size_t o = 6;
                while (o + 2u <= clen) {
                    uint8_t otype = p[o] & 0x7Fu;
                    uint8_t olen = p[o + 1];
                    if (o + 2u + olen > clen) break;
                    if (otype == 0x01u && olen == 2) {
                        uint16_t smtu = get_le16(&p[o + 2]);
                        if (smtu >= 48) ch->local_mtu = smtu;
                    }
                    o += 2u + olen;
                }
                l2cap_send_cfg_req(l2, ch);
            }
            break;
        }

        case L2CAP_SIG_DISCONN_REQ: {
            if (clen < 4) break;
            uint16_t dcid = get_le16(&p[0]);
            uint16_t scid = get_le16(&p[2]);
            uint8_t rsp[4];
            put_le16(&rsp[0], dcid);
            put_le16(&rsp[2], scid);
            l2cap_send_sig(l2, L2CAP_SIG_DISCONN_RSP, ident, rsp, 4);
            struct m6_l2cap_ch *ch = ch_by_lcid(l2, dcid);
            if (ch) {
                struct m6_l2cap_ch copy = *ch;
                ch->state = L2CAP_CH_FREE;
                if (l2->cb.on_closed && !l2cap_is_internal_ch(&copy))
                    l2->cb.on_closed(l2, &copy, 0, l2->ud);
            }
            break;
        }

        case L2CAP_SIG_DISCONN_RSP: {
            if (clen < 4) break;
            uint16_t scid = get_le16(&p[2]);
            struct m6_l2cap_ch *ch = ch_by_lcid(l2, scid);
            if (ch) {
                struct m6_l2cap_ch copy = *ch;
                ch->state = L2CAP_CH_FREE;
                if (l2->cb.on_closed && !l2cap_is_internal_ch(&copy))
                    l2->cb.on_closed(l2, &copy, 0, l2->ud);
            }
            break;
        }

        case L2CAP_SIG_ECHO_REQ:
            l2cap_send_sig(l2, L2CAP_SIG_ECHO_RSP, ident, p, clen <= 48 ? clen : 48);
            break;

        case L2CAP_SIG_INFO_REQ: {
            if (clen < 2) break;
            uint16_t itype = get_le16(&p[0]);
            if (itype == 0x0001u) { /* Connectionless MTU */
                uint8_t rsp[6];
                put_le16(&rsp[0], itype);
                put_le16(&rsp[2], 0x0000u);
                put_le16(&rsp[4], 672u);
                l2cap_send_sig(l2, L2CAP_SIG_INFO_RSP, ident, rsp, 6);
            } else if (itype == 0x0002u) { /* Extended Features Mask */
                uint8_t rsp[8];
                put_le16(&rsp[0], itype);
                put_le16(&rsp[2], 0x0000u);
                /* Fixed Channels supported (bit 7), Basic Mode only */
                rsp[4] = 0x80u; rsp[5] = 0x00u; rsp[6] = 0x00u; rsp[7] = 0x00u;
                l2cap_send_sig(l2, L2CAP_SIG_INFO_RSP, ident, rsp, 8);
            } else if (itype == 0x0003u) { /* Fixed Channels Supported */
                uint8_t rsp[12];
                memset(rsp, 0, sizeof rsp);
                put_le16(&rsp[0], itype);
                put_le16(&rsp[2], 0x0000u);
                rsp[4] = 0x02u; /* CID 0x0001 Signaling */
                l2cap_send_sig(l2, L2CAP_SIG_INFO_RSP, ident, rsp, 12);
            } else {
                uint8_t rsp[4];
                put_le16(&rsp[0], itype);
                put_le16(&rsp[2], 0x0001u); /* Not supported */
                l2cap_send_sig(l2, L2CAP_SIG_INFO_RSP, ident, rsp, 4);
            }
            break;
        }

        default:
            break;
        }
    }
}

static void l2cap_dispatch_pdu(struct m6_bt_l2cap *l2, uint16_t cid,
                               const uint8_t *data, size_t len)
{
    if (cid == L2CAP_CID_SIGNALING) {
        l2cap_on_signaling(l2, data, len);
        return;
    }
    struct m6_l2cap_ch *ch = ch_by_lcid(l2, cid);
    if (!ch || ch->state != L2CAP_CH_OPEN)
        return;
    if (ch->psm == L2CAP_PSM_SDP && !ch->outgoing) {
        sdp_on_data(l2, ch, data, len);
    } else if (ch->psm == L2CAP_PSM_AVCTP) {
        avctp_on_data(l2, ch, data, len);
    } else if (l2->cb.on_data) {
        l2->cb.on_data(l2, ch, data, len, l2->ud);
    }
}

/* ---- Public API ---- */

void m6_l2cap_init(struct m6_bt_l2cap *l2, struct m6_bt_hci *hci,
                   const struct m6_bt_l2cap_cb *cb, void *ud)
{
    memset(l2, 0, sizeof *l2);
    l2->hci = hci;
    if (cb)
        l2->cb = *cb;
    l2->ud = ud;
}

void m6_l2cap_reset(struct m6_bt_l2cap *l2, uint16_t acl_handle)
{
    l2->handle = acl_handle;
    l2->rx_active = false;
    l2->rx_got = 0;
    l2->rx_expected = 0;
    l2->sdp_resp_len = 0;
    memset(l2->ch, 0, sizeof l2->ch);
}

void m6_l2cap_on_acl(struct m6_bt_l2cap *l2, uint16_t handle, uint8_t pb,
                     const uint8_t *data, uint16_t len)
{
    if (!l2->handle || handle != l2->handle || !data || len == 0)
        return;

    if (pb == 0x02u || pb == 0x00u) {
        if (len < 4) return;
        uint16_t plen = get_le16(&data[0]);
        uint16_t cid  = get_le16(&data[2]);
        if (plen > sizeof(l2->rx_buf)) {
            l2->rx_active = false;
            return;
        }
        uint16_t avail = (uint16_t)(len - 4u);
        if (avail > plen) avail = plen;
        memcpy(l2->rx_buf, &data[4], avail);
        l2->rx_cid = cid;
        l2->rx_expected = plen;
        l2->rx_got = avail;
        l2->rx_active = (avail < plen);
        if (avail == plen)
            l2cap_dispatch_pdu(l2, cid, l2->rx_buf, plen);
    } else if (pb == 0x01u && l2->rx_active) {
        uint16_t need = (uint16_t)(l2->rx_expected - l2->rx_got);
        uint16_t take = (len < need) ? len : need;
        memcpy(&l2->rx_buf[l2->rx_got], data, take);
        l2->rx_got += take;
        if (l2->rx_got == l2->rx_expected) {
            l2->rx_active = false;
            l2cap_dispatch_pdu(l2, l2->rx_cid, l2->rx_buf, l2->rx_expected);
        }
    }
}

struct m6_l2cap_ch *m6_l2cap_connect(struct m6_bt_l2cap *l2, uint16_t psm, uint16_t local_mtu)
{
    if (!l2->handle)
        return NULL;
    struct m6_l2cap_ch *ch = ch_alloc(l2);
    if (!ch)
        return NULL;
    ch->state = L2CAP_CH_WAIT_CONN_RSP;
    ch->psm = psm;
    ch->local_mtu = local_mtu ? local_mtu : 672u;
    ch->outgoing = true;
    ch->pending_ident = alloc_ident(l2);

    uint8_t p[4];
    put_le16(&p[0], psm);
    put_le16(&p[2], ch->lcid);
    if (l2cap_send_sig(l2, L2CAP_SIG_CONN_REQ, ch->pending_ident, p, 4) != 0) {
        ch->state = L2CAP_CH_FREE;
        return NULL;
    }
    return ch;
}

int m6_l2cap_disconnect(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch)
{
    if (!ch || ch->state == L2CAP_CH_FREE)
        return -1;
    uint8_t p[4];
    put_le16(&p[0], ch->rcid);
    put_le16(&p[2], ch->lcid);
    ch->state = L2CAP_CH_WAIT_DISCONN;
    return l2cap_send_sig(l2, L2CAP_SIG_DISCONN_REQ, alloc_ident(l2), p, 4);
}

int m6_l2cap_send(struct m6_bt_l2cap *l2, const struct m6_l2cap_ch *ch,
                  const uint8_t *payload, size_t len)
{
    if (!ch || ch->state != L2CAP_CH_OPEN)
        return -1;
    return l2cap_send_raw(l2, ch->rcid, payload, len);
}
