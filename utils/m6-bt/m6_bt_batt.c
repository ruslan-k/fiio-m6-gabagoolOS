/*
 * Clean-room Bluetooth Classic headphone & charging-case battery engine
 * for FiiO M6.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_batt.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SDP Client query stages */
#define SDP_STAGE_IDLE     0u
#define SDP_STAGE_FASTPAIR 1u
#define SDP_STAGE_HFP      2u
#define SDP_STAGE_HSP      3u
#define SDP_STAGE_SC_ALL   4u
#define SDP_STAGE_SC_A20   5u
#define SDP_STAGE_SC_A30   6u
#define SDP_STAGE_DONE     7u

/* RFCOMM control bytes */
#define RFCOMM_SABM 0x2Fu
#define RFCOMM_UA   0x63u
#define RFCOMM_DM   0x0Fu
#define RFCOMM_DISC 0x43u
#define RFCOMM_UIH  0xEFu
#define RFCOMM_PF   0x10u

/* RFCOMM MCC types (base without C/R=0x02 and EA=0x01) */
#define RFCOMM_MCC_PN  0x80u
#define RFCOMM_MCC_MSC 0xE0u
#define RFCOMM_MCC_RPN 0x90u
#define RFCOMM_MCC_RLS 0x50u
#define RFCOMM_MCC_NSC 0x10u

static const uint8_t FASTPAIR_UUID128[16] = {
    0xDF, 0x21, 0xFE, 0x2C, 0x25, 0x15, 0x4F, 0xDB,
    0x88, 0x86, 0xF1, 0x2C, 0x4D, 0x67, 0x92, 0x7C
};

/* Anker Soundcore vendor RFCOMM UUID prefix: 0CF12D31-FAC3-4553-BD80-D6832E7xxxxx */
static const uint8_t SOUNDCORE_UUID_PREFIX[13] = {
    0x0C, 0xF1, 0x2D, 0x31, 0xFA, 0xC3, 0x45, 0x53,
    0xBD, 0x80, 0xD6, 0x83, 0x2E
};

static const uint8_t SOUNDCORE_A20_UUID128[16] = {
    0x0C, 0xF1, 0x2D, 0x31, 0xFA, 0xC3, 0x45, 0x53,
    0xBD, 0x80, 0xD6, 0x83, 0x2E, 0x7B, 0x66, 0x11
};

static const uint8_t SOUNDCORE_A30_UUID128[16] = {
    0x0C, 0xF1, 0x2D, 0x31, 0xFA, 0xC3, 0x45, 0x53,
    0xBD, 0x80, 0xD6, 0x83, 0x2E, 0x7D, 0x13, 0x01
};

static inline uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static inline void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static inline uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void info_clear(struct m6_bt_batt_info *info)
{
    memset(info, 0, sizeof *info);
    info->left = -1;
    info->right = -1;
    info->box = -1;
    info->headset = -1;
}

static bool has_tws_battery(const struct m6_bt_batt_info *info)
{
    return info->left >= 0 || info->right >= 0 || info->box >= 0;
}

static void batt_notify(struct m6_bt_batt *b, const struct m6_bt_batt_info *prev)
{
    if (memcmp(prev, &b->info, sizeof *prev) != 0 && b->on_changed)
        b->on_changed(b, b->ud);
}

static void set_proto(struct m6_bt_batt_info *info, const char *p)
{
    snprintf(info->proto, sizeof info->proto, "%s", p);
}

/* ============================================================================
 * Protocol 1: Apple Accessory Protocol (AAP over L2CAP PSM 0x1001)
 * ============================================================================ */

static void aap_on_open(struct m6_bt_batt *b)
{
    static const uint8_t hello[] = {
        0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    static const uint8_t features[] = {
        0x04, 0x00, 0x04, 0x00, 0x4D, 0x00, 0xFF, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    static const uint8_t notify[] = {
        0x04, 0x00, 0x04, 0x00, 0x0F, 0x00, 0xFF, 0xFF, 0xFF, 0xFF
    };
    printf("AAP: connected on PSM 0x1001, sending handshake\n");
    fflush(stdout);
    m6_l2cap_send(b->l2, b->aap_ch, hello, sizeof hello);
    m6_l2cap_send(b->l2, b->aap_ch, features, sizeof features);
    m6_l2cap_send(b->l2, b->aap_ch, notify, sizeof notify);
}

static void aap_on_data(struct m6_bt_batt *b, const uint8_t *p, size_t n)
{
    if (n < 7 || p[0] != 0x04u || p[1] != 0x00u || p[2] != 0x04u || p[3] != 0x00u)
        return;

    struct m6_bt_batt_info prev = b->info;
    if (p[4] == 0x04u && p[5] == 0x00u) {
        int count = p[6];
        for (int i = 0; i < count && 7u + (size_t)i * 5u + 4u < n; i++) {
            const uint8_t *c = p + 7u + (size_t)i * 5u;
            int level = (c[2] <= 100u) ? (int)c[2] : -1;
            bool charging = (c[3] == 0x01u);
            bool gone = (c[3] == 0x04u);
            if (gone) {
                level = -1;
                charging = false;
            }
            if (c[0] == 0x04u) {
                b->info.left = level;
                b->info.left_charging = charging;
            } else if (c[0] == 0x02u) {
                b->info.right = level;
                b->info.right_charging = charging;
            } else if (c[0] == 0x08u) {
                b->info.box = level;
                b->info.box_charging = charging;
            } else if (c[0] == 0x01u) {
                b->info.headset = level;
                b->info.headset_charging = charging;
                b->info.has_headset = (level >= 0);
            }
        }
        b->info.has_aap = true;
        b->info.has_battery = has_tws_battery(&b->info) || b->info.has_headset;
        set_proto(&b->info, "AAP");
        printf("AAP: battery L=%d(%d) R=%d(%d) Box=%d(%d) HS=%d(%d)\n",
               b->info.left, (int)b->info.left_charging,
               b->info.right, (int)b->info.right_charging,
               b->info.box, (int)b->info.box_charging,
               b->info.headset, (int)b->info.headset_charging);
        fflush(stdout);
    } else if (p[4] == 0x09u && p[5] == 0x00u && p[6] == 0x0Du && n >= 8) {
        if (p[7] >= 1u && p[7] <= 4u)
            b->info.noise = p[7];
        b->info.has_aap = true;
        if (!b->info.proto[0])
            set_proto(&b->info, "AAP");
    } else if (p[4] == 0x06u && p[5] == 0x00u && n >= 8) {
        b->info.in_ear = (p[6] == 0x00u || p[7] == 0x00u);
    }
    batt_notify(b, &prev);
}

int m6_batt_set_noise(struct m6_bt_batt *b, int mode)
{
    if (!b || mode < 1 || mode > 4 || !b->aap_ch || b->aap_ch->state != L2CAP_CH_OPEN)
        return -1;
    uint8_t pkt[] = {
        0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, (uint8_t)mode, 0x00, 0x00, 0x00
    };
    int rc = m6_l2cap_send(b->l2, b->aap_ch, pkt, sizeof pkt);
    if (rc == 0) {
        struct m6_bt_batt_info prev = b->info;
        b->info.noise = mode;
        b->info.has_aap = true;
        batt_notify(b, &prev);
    }
    return rc;
}

/* ============================================================================
 * Outgoing SDP Service Discovery Client (L2CAP PSM 0x0001)
 * ============================================================================ */

static size_t de_hdr(const uint8_t *p, size_t avail, uint8_t *type_out, size_t *val_len)
{
    if (avail < 1) return 0;
    uint8_t b = p[0];
    uint8_t type = b >> 3;
    uint8_t sz = b & 0x07u;
    *type_out = type;
    if (type == 0) { *val_len = 0; return 1; }
    if (sz <= 4) {
        *val_len = (size_t)1u << sz;
        return (*val_len <= avail - 1u) ? 1 : 0;
    }
    if (sz == 5) {
        if (avail < 2) return 0;
        *val_len = p[1];
        return (*val_len <= avail - 2u) ? 2 : 0;
    }
    if (sz == 6) {
        if (avail < 3) return 0;
        *val_len = get_be16(&p[1]);
        return (*val_len <= avail - 3u) ? 3 : 0;
    }
    if (sz == 7) {
        if (avail < 5) return 0;
        *val_len = get_be32(&p[1]);
        return (*val_len <= avail - 5u) ? 5 : 0;
    }
    return 0;
}

/* Recursively find DES containing [UUID16 0x0003 (RFCOMM), uint8 <1..30>]. */
static uint8_t sdp_find_rfcomm_ch_depth(const uint8_t *p, size_t len, int depth)
{
    if (depth > 8)
        return 0;
    size_t off = 0;
    while (off < len) {
        uint8_t t = 0;
        size_t vlen = 0;
        size_t h = de_hdr(p + off, len - off, &t, &vlen);
        if (!h)
            break;
        const uint8_t *v = p + off + h;
        if (t == 6 || t == 7) { /* DES or DEA */
            /* Check direct pattern: UUID(0x0003) followed by uint8 channel */
            uint8_t t0 = 0; size_t l0 = 0;
            size_t h0 = de_hdr(v, vlen, &t0, &l0);
            if (h0 && t0 == 3) {
                uint16_t u16 = 0;
                if (l0 == 2) u16 = get_be16(v + h0);
                else if (l0 == 4) u16 = get_be16(v + h0 + 2);
                else if (l0 == 16) u16 = get_be16(v + h0 + 2);
                if (u16 == 0x0003u && h0 + l0 < vlen) {
                    uint8_t t1 = 0; size_t l1 = 0;
                    size_t h1 = de_hdr(v + h0 + l0, vlen - (h0 + l0), &t1, &l1);
                    if (h1 && t1 == 1 && l1 == 1) {
                        uint8_t ch = v[h0 + l0 + h1];
                        if (ch >= 1u && ch <= 30u)
                            return ch;
                    }
                }
            }
            uint8_t found = sdp_find_rfcomm_ch_depth(v, vlen, depth + 1);
            if (found)
                return found;
        }
        off += h + vlen;
    }
    return 0;
}

static uint8_t sdp_find_rfcomm_ch(const uint8_t *p, size_t len)
{
    return sdp_find_rfcomm_ch_depth(p, len, 0);
}

static bool sdp_find_soundcore_uuid_depth(const uint8_t *p, size_t len,
                                          uint32_t *model_out, int depth)
{
    if (depth > 6)
        return false;
    size_t off = 0;
    while (off < len) {
        uint8_t t = 0;
        size_t vlen = 0;
        size_t h = de_hdr(p + off, len - off, &t, &vlen);
        if (!h)
            break;
        const uint8_t *v = p + off + h;
        if (t == 3 && vlen == 16u &&
            memcmp(v, SOUNDCORE_UUID_PREFIX, sizeof SOUNDCORE_UUID_PREFIX) == 0 &&
            (v[13] & 0xF0u) == 0x70u) {
            if (model_out)
                *model_out = ((uint32_t)v[14] << 8) | (uint32_t)v[15];
            return true;
        }
        if ((t == 6 || t == 7) &&
            sdp_find_soundcore_uuid_depth(v, vlen, model_out, depth + 1)) {
            return true;
        }
        off += h + vlen;
    }
    return false;
}

/* Parse a ServiceSearchAttributeResponse AttributeLists DES containing multiple
 * service records (each a DES of [attr_id, attr_val, ...]) and locate any
 * record whose ServiceClassIDList (0x0001) contains a Soundcore vendor UUID. */
static uint8_t sdp_find_soundcore_in_records(const uint8_t *p, size_t len,
                                             uint32_t *model_out)
{
    uint8_t ot = 0;
    size_t olen = 0;
    size_t oh = de_hdr(p, len, &ot, &olen);
    if (!oh || (ot != 6 && ot != 7))
        return 0;
    const uint8_t *recs = p + oh;
    size_t roff = 0;
    while (roff < olen) {
        uint8_t rt = 0;
        size_t rlen = 0;
        size_t rh = de_hdr(recs + roff, olen - roff, &rt, &rlen);
        if (!rh)
            break;
        if (rt == 6 || rt == 7) {
            const uint8_t *rv = recs + roff + rh;
            size_t aoff = 0;
            bool is_sc = false;
            uint32_t model = 0;
            uint8_t ch = 0;
            while (aoff < rlen) {
                uint8_t kt = 0, vt = 0;
                size_t klen = 0, vlen = 0;
                size_t kh = de_hdr(rv + aoff, rlen - aoff, &kt, &klen);
                if (!kh)
                    break;
                aoff += kh;
                if (aoff + klen > rlen)
                    break;
                uint16_t attr_id = (kt == 1 && klen == 2) ? get_be16(rv + aoff) : 0xFFFFu;
                aoff += klen;
                size_t vh = de_hdr(rv + aoff, rlen - aoff, &vt, &vlen);
                if (!vh)
                    break;
                const uint8_t *vv = rv + aoff + vh;
                if (attr_id == 0x0001u) {
                    if (sdp_find_soundcore_uuid_depth(vv, vlen, &model, 0))
                        is_sc = true;
                } else if (attr_id == 0x0004u) {
                    uint8_t found = sdp_find_rfcomm_ch(vv, vlen);
                    if (found)
                        ch = found;
                }
                aoff += vh + vlen;
            }
            if (is_sc && ch) {
                if (model_out)
                    *model_out = model;
                return ch;
            }
        }
        roff += rh + rlen;
    }
    return 0;
}

static void sdp_send_query(struct m6_bt_batt *b, const uint8_t *cont, uint8_t cont_len)
{
    if (!b->sdp_ch || b->sdp_ch->state != L2CAP_CH_OPEN)
        return;
    uint8_t req[64];
    size_t pos = 5;
    req[0] = 0x06u; /* ServiceSearchAttributeRequest */
    put_be16(&req[1], ++b->sdp_tid);

    if (b->sdp_stage == SDP_STAGE_FASTPAIR) {
        req[pos++] = 0x35u; req[pos++] = 17u;
        req[pos++] = 0x1Cu; /* UUID128 */
        memcpy(&req[pos], FASTPAIR_UUID128, 16);
        pos += 16;
    } else if (b->sdp_stage == SDP_STAGE_HFP) {
        req[pos++] = 0x35u; req[pos++] = 3u;
        req[pos++] = 0x19u; put_be16(&req[pos], 0x111Eu); pos += 2;
    } else if (b->sdp_stage == SDP_STAGE_HSP) {
        req[pos++] = 0x35u; req[pos++] = 3u;
        req[pos++] = 0x19u; put_be16(&req[pos], 0x1108u); pos += 2;
    } else if (b->sdp_stage == SDP_STAGE_SC_ALL) {
        /* Search all RFCOMM (0x0003) services to match any Soundcore 0CF12D31-... UUID */
        req[pos++] = 0x35u; req[pos++] = 3u;
        req[pos++] = 0x19u; put_be16(&req[pos], 0x0003u); pos += 2;
    } else if (b->sdp_stage == SDP_STAGE_SC_A20) {
        req[pos++] = 0x35u; req[pos++] = 17u;
        req[pos++] = 0x1Cu;
        memcpy(&req[pos], SOUNDCORE_A20_UUID128, 16);
        pos += 16;
    } else if (b->sdp_stage == SDP_STAGE_SC_A30) {
        req[pos++] = 0x35u; req[pos++] = 17u;
        req[pos++] = 0x1Cu;
        memcpy(&req[pos], SOUNDCORE_A30_UUID128, 16);
        pos += 16;
    } else {
        return;
    }

    put_be16(&req[pos], 0x0200u); pos += 2; /* MaxAttributeByteCount */
    if (b->sdp_stage == SDP_STAGE_SC_ALL) {
        /* AttributeIDList: [0x0001 ServiceClassIDList, 0x0004 ProtocolDescriptorList] */
        req[pos++] = 0x35u; req[pos++] = 6u;
        req[pos++] = 0x09u; put_be16(&req[pos], 0x0001u); pos += 2;
        req[pos++] = 0x09u; put_be16(&req[pos], 0x0004u); pos += 2;
    } else {
        /* AttributeIDList: [uint16 0x0004 (ProtocolDescriptorList)] */
        req[pos++] = 0x35u; req[pos++] = 3u;
        req[pos++] = 0x09u; put_be16(&req[pos], 0x0004u); pos += 2;
    }
    req[pos++] = cont_len;
    if (cont_len && cont) {
        memcpy(&req[pos], cont, cont_len);
        pos += cont_len;
    }
    put_be16(&req[3], (uint16_t)(pos - 5u));
    m6_l2cap_send(b->l2, b->sdp_ch, req, pos);
}

static void rfcomm_maybe_start(struct m6_bt_batt *b);

static void sdp_advance(struct m6_bt_batt *b)
{
    b->sdp_accum_len = 0;
    if (b->sdp_stage == SDP_STAGE_FASTPAIR) {
        b->sdp_stage = SDP_STAGE_HFP;
    } else if (b->sdp_stage == SDP_STAGE_HFP) {
        if (b->fp_rfcomm_ch || b->hfp_rfcomm_ch)
            rfcomm_maybe_start(b);
        b->sdp_stage = b->hfp_rfcomm_ch ? SDP_STAGE_SC_ALL : SDP_STAGE_HSP;
    } else if (b->sdp_stage == SDP_STAGE_HSP) {
        if (b->fp_rfcomm_ch || b->hsp_rfcomm_ch)
            rfcomm_maybe_start(b);
        b->sdp_stage = SDP_STAGE_SC_ALL;
    } else if (b->sdp_stage == SDP_STAGE_SC_ALL) {
        b->sdp_stage = b->sc_rfcomm_ch ? SDP_STAGE_DONE : SDP_STAGE_SC_A20;
    } else if (b->sdp_stage == SDP_STAGE_SC_A20) {
        b->sdp_stage = b->sc_rfcomm_ch ? SDP_STAGE_DONE : SDP_STAGE_SC_A30;
    } else {
        b->sdp_stage = SDP_STAGE_DONE;
    }

    if (b->sdp_stage == SDP_STAGE_DONE) {
        printf("SDP client done: FastPair ch=%u HFP ch=%u HSP ch=%u Soundcore ch=%u(model=0x%04x)\n",
               (unsigned)b->fp_rfcomm_ch, (unsigned)b->hfp_rfcomm_ch,
               (unsigned)b->hsp_rfcomm_ch, (unsigned)b->sc_rfcomm_ch,
               (unsigned)b->sc_model_hint);
        fflush(stdout);
        if (b->sdp_ch && b->sdp_ch->state == L2CAP_CH_OPEN)
            m6_l2cap_disconnect(b->l2, b->sdp_ch);
        rfcomm_maybe_start(b);
    } else {
        sdp_send_query(b, NULL, 0);
    }
}

static void sdp_client_on_data(struct m6_bt_batt *b, const uint8_t *d, size_t len)
{
    if (len < 5)
        return;
    uint8_t pdu = d[0];
    uint16_t plen = get_be16(&d[3]);
    if (5u + plen > len)
        return;
    if (pdu == 0x01u) { /* ErrorResponse */
        sdp_advance(b);
        return;
    }
    if (pdu != 0x07u || plen < 3)
        return;
    const uint8_t *p = d + 5;
    uint16_t bcnt = get_be16(p);
    if (2u + bcnt + 1u > plen)
        return;
    size_t copy = bcnt;
    if (copy > sizeof(b->sdp_accum) - b->sdp_accum_len)
        copy = sizeof(b->sdp_accum) - b->sdp_accum_len;
    if (copy) {
        memcpy(&b->sdp_accum[b->sdp_accum_len], p + 2, copy);
        b->sdp_accum_len += copy;
    }
    uint8_t clen = p[2u + bcnt];
    if (clen > 0 && 2u + bcnt + 1u + clen <= plen && clen <= 16u) {
        sdp_send_query(b, p + 3u + bcnt, clen);
        return;
    }

    if (b->sdp_stage == SDP_STAGE_SC_ALL) {
        uint32_t model = 0;
        uint8_t ch = sdp_find_soundcore_in_records(b->sdp_accum, b->sdp_accum_len, &model);
        if (ch) {
            b->sc_rfcomm_ch = ch;
            b->sc_model_hint = model;
        }
    } else {
        uint8_t ch = sdp_find_rfcomm_ch(b->sdp_accum, b->sdp_accum_len);
        if (b->sdp_stage == SDP_STAGE_FASTPAIR)
            b->fp_rfcomm_ch = ch;
        else if (b->sdp_stage == SDP_STAGE_HFP)
            b->hfp_rfcomm_ch = ch;
        else if (b->sdp_stage == SDP_STAGE_HSP)
            b->hsp_rfcomm_ch = ch;
        else if (b->sdp_stage == SDP_STAGE_SC_A20 && ch) {
            b->sc_rfcomm_ch = ch;
            b->sc_model_hint = 0x6611u;
        } else if (b->sdp_stage == SDP_STAGE_SC_A30 && ch) {
            b->sc_rfcomm_ch = ch;
            b->sc_model_hint = 0x1301u;
        }
    }
    sdp_advance(b);
}

/* ============================================================================
 * Clean-Room RFCOMM Multiplexer (GSM TS 07.10 / RFCOMM v1.2, PSM 0x0003)
 * ============================================================================ */

uint8_t m6_rfcomm_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 1u) crc = (uint8_t)((crc >> 1) ^ 0xE0u);
            else          crc >>= 1;
        }
    }
    return (uint8_t)(0xFFu - crc);
}

static uint8_t rfcomm_addr(uint8_t dlci, bool cr)
{
    return (uint8_t)(((dlci & 0x3Fu) << 2) | (cr ? 0x02u : 0x00u) | 0x01u);
}

static int rfcomm_send_frame(struct m6_bt_batt *b, uint8_t dlci, bool is_cmd,
                             uint8_t ctrl, const uint8_t *info, size_t ilen,
                             int send_credit)
{
    if (!b->rfcomm_ch || b->rfcomm_ch->state != L2CAP_CH_OPEN)
        return -1;
    bool cr = is_cmd ? b->rfcomm_initiator : !b->rfcomm_initiator;
    uint8_t pkt[640];
    if (ilen + 8u > sizeof pkt)
        return -1;

    size_t pos = 0;
    pkt[pos++] = rfcomm_addr(dlci, cr);
    pkt[pos++] = ctrl;
    if (ilen <= 127u) {
        pkt[pos++] = (uint8_t)((ilen << 1) | 0x01u);
    } else {
        pkt[pos++] = (uint8_t)((ilen & 0x7Fu) << 1);
        pkt[pos++] = (uint8_t)(ilen >> 7);
    }
    if (send_credit >= 0)
        pkt[pos++] = (uint8_t)(send_credit & 0xFF);
    if (ilen && info) {
        memcpy(&pkt[pos], info, ilen);
        pos += ilen;
    }
    uint8_t base_ctrl = (uint8_t)(ctrl & ~RFCOMM_PF);
    /* UIH computes FCS over [Addr, Ctrl] only (2 bytes); all others over [Addr, Ctrl, Len]. */
    size_t fcs_len = (base_ctrl == RFCOMM_UIH) ? 2u : 3u;
    pkt[pos++] = m6_rfcomm_crc8(pkt, fcs_len);
    return m6_l2cap_send(b->l2, b->rfcomm_ch, pkt, pos);
}

static int rfcomm_send_mcc(struct m6_bt_batt *b, uint8_t mcc_type, bool is_cmd,
                           const uint8_t *val, size_t vlen)
{
    uint8_t buf[64];
    if (vlen + 2u > sizeof buf)
        return -1;
    buf[0] = (uint8_t)((mcc_type & 0xFCu) | (is_cmd ? 0x02u : 0x00u) | 0x01u);
    buf[1] = (uint8_t)(((vlen & 0x7Fu) << 1) | 0x01u);
    if (vlen && val)
        memcpy(&buf[2], val, vlen);
    return rfcomm_send_frame(b, 0u, true, RFCOMM_UIH, buf, 2u + vlen, -1);
}

static struct m6_rfcomm_dlc *dlc_find(struct m6_bt_batt *b, uint8_t dlci)
{
    for (int i = 0; i < M6_RFCOMM_MAX_DLCS; i++) {
        if (b->dlc[i].used && b->dlc[i].dlci == dlci)
            return &b->dlc[i];
    }
    return NULL;
}

static struct m6_rfcomm_dlc *dlc_alloc(struct m6_bt_batt *b, uint8_t dlci,
                                       enum m6_rfcomm_role role)
{
    struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
    if (d) {
        if (d->role == RFCOMM_ROLE_NONE && role != RFCOMM_ROLE_NONE)
            d->role = role;
        return d;
    }
    for (int i = 0; i < M6_RFCOMM_MAX_DLCS; i++) {
        if (!b->dlc[i].used) {
            memset(&b->dlc[i], 0, sizeof b->dlc[i]);
            b->dlc[i].used = true;
            b->dlc[i].dlci = dlci;
            b->dlc[i].server_ch = dlci >> 1;
            b->dlc[i].role = role;
            b->dlc[i].mtu = 512u;
            b->dlc[i].rx_credits_given = 7;
            b->dlc[i].tx_credits = 7;
            return &b->dlc[i];
        }
    }
    return NULL;
}

static void dlc_send_pn(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d)
{
    uint8_t pn[8];
    pn[0] = d->dlci & 0x3Fu;
    pn[1] = 0xF0u; /* Credit-based flow control request */
    pn[2] = 0x07u; /* Priority */
    pn[3] = 0x00u; /* Ack timer */
    put_le16(&pn[4], d->mtu);
    pn[6] = 0x00u; /* Max retransmissions */
    pn[7] = 0x07u; /* Initial credits */
    d->pn_sent = true;
    rfcomm_send_mcc(b, RFCOMM_MCC_PN, true, pn, sizeof pn);
}

static void dlc_send_msc(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d)
{
    uint8_t msc[2] = {
        (uint8_t)(((d->dlci & 0x3Fu) << 2) | 0x03u),
        0x8Du /* DV | RTR | RTC | EA */
    };
    d->msc_sent = true;
    rfcomm_send_mcc(b, RFCOMM_MCC_MSC, true, msc, sizeof msc);
}

static int dlc_send_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                         const uint8_t *data, size_t len)
{
    if (!d->open)
        return -1;
    uint16_t max_chunk = (d->mtu > 8u) ? d->mtu : 127u;
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > max_chunk)
            chunk = max_chunk;
        int rc = rfcomm_send_frame(b, d->dlci, true, RFCOMM_UIH,
                                   data + off, chunk, -1);
        if (rc != 0)
            return rc;
        off += chunk;
    }
    return 0;
}

static void rfcomm_open_client_dlc(struct m6_bt_batt *b, uint8_t server_ch,
                                   enum m6_rfcomm_role role)
{
    if (!server_ch || !b->rfcomm_mux_up)
        return;
    /* In RFCOMM v1.2: dir=0 identifies server channels hosted on the mux responder,
     * dir=1 identifies server channels hosted on the mux initiator. */
    uint8_t dir = b->rfcomm_initiator ? 0u : 1u;
    uint8_t dlci = (uint8_t)((server_ch << 1) | dir);
    struct m6_rfcomm_dlc *d = dlc_alloc(b, dlci, role);
    if (!d || d->pn_sent || d->sabm_sent || d->open)
        return;
    const char *rname = (role == RFCOMM_ROLE_FASTPAIR)  ? "FastPair"
                      : (role == RFCOMM_ROLE_SOUNDCORE) ? "Soundcore"
                                                        : "HFP";
    printf("RFCOMM: opening %s DLC ch=%u dlci=%u\n",
           rname, (unsigned)server_ch, (unsigned)dlci);
    fflush(stdout);
    dlc_send_pn(b, d);
}

static void rfcomm_maybe_open_dlcs(struct m6_bt_batt *b)
{
    if (!b->rfcomm_mux_up)
        return;
    if (b->fp_rfcomm_ch)
        rfcomm_open_client_dlc(b, b->fp_rfcomm_ch, RFCOMM_ROLE_FASTPAIR);
    if (b->sc_rfcomm_ch)
        rfcomm_open_client_dlc(b, b->sc_rfcomm_ch, RFCOMM_ROLE_SOUNDCORE);
    uint8_t hfp_ch = b->hfp_rfcomm_ch ? b->hfp_rfcomm_ch : b->hsp_rfcomm_ch;
    bool have_hfp = false;
    for (int i = 0; i < M6_RFCOMM_MAX_DLCS; i++) {
        if (b->dlc[i].used && b->dlc[i].role == RFCOMM_ROLE_HFP)
            have_hfp = true;
    }
    if (hfp_ch && !have_hfp)
        rfcomm_open_client_dlc(b, hfp_ch, RFCOMM_ROLE_HFP);
}

static void rfcomm_maybe_start(struct m6_bt_batt *b)
{
    uint8_t hfp_ch = b->hfp_rfcomm_ch ? b->hfp_rfcomm_ch : b->hsp_rfcomm_ch;
    if (!b->fp_rfcomm_ch && !b->sc_rfcomm_ch && !hfp_ch)
        return;
    if (b->rfcomm_ch) {
        if (b->rfcomm_mux_up)
            rfcomm_maybe_open_dlcs(b);
        return;
    }
    if (b->rfcomm_tried)
        return;
    b->rfcomm_tried = true;
    b->rfcomm_initiator = true;
    b->rfcomm_ch = m6_l2cap_connect(b->l2, L2CAP_PSM_RFCOMM, 672u);
}

/* ============================================================================
 * Protocol 2: Google Fast Pair Message Stream (TWS Left / Right / Case + chg,
 *             plus Model ID & rotating BLE Address for BLE GATT BAS devices)
 * ============================================================================ */

static void fp_on_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                       const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (d->fp_len < sizeof d->fp_buf)
            d->fp_buf[d->fp_len++] = data[i];
        while (d->fp_len >= 4u) {
            uint8_t group = d->fp_buf[0];
            uint8_t code  = d->fp_buf[1];
            uint16_t alen = get_be16(&d->fp_buf[2]);
            size_t total  = 4u + alen;
            if (total > sizeof d->fp_buf) {
                /* Resync on malformed oversized message */
                d->fp_len = 0;
                break;
            }
            if (d->fp_len < total)
                break;
            if (group == 0x03u && code == 0x01u && alen >= 3u) {
                /* Device Information: Model ID (3-byte big-endian) */
                b->fp_model_id = ((uint32_t)d->fp_buf[4] << 16) |
                                 ((uint32_t)d->fp_buf[5] << 8)  |
                                 (uint32_t)d->fp_buf[6];
                b->fp_has_model = true;
                printf("FastPair: model_id=%06X\n", (unsigned)b->fp_model_id);
                fflush(stdout);
            } else if (group == 0x03u && code == 0x02u && alen >= 6u) {
                /* Device Information: Current BLE Address (6 bytes MSB) */
                memcpy(b->fp_ble_addr, &d->fp_buf[4], 6);
                b->fp_has_ble_addr = true;
                printf("FastPair: ble_addr=%02X:%02X:%02X:%02X:%02X:%02X model=%06X\n",
                       b->fp_ble_addr[0], b->fp_ble_addr[1], b->fp_ble_addr[2],
                       b->fp_ble_addr[3], b->fp_ble_addr[4], b->fp_ble_addr[5],
                       (unsigned)(b->fp_has_model ? b->fp_model_id : 0u));
                fflush(stdout);
                if (b->on_ble_target)
                    b->on_ble_target(b, b->fp_ble_addr,
                                     b->fp_has_model ? b->fp_model_id : 0u, b->ud);
            } else if (group == 0x03u && code == 0x03u && alen >= 3u) {
                /* Battery Updated: [Left, Right, Case] (bit 7=charging, 0..6=0..100, 0x7F=unknown) */
                struct m6_bt_batt_info prev = b->info;
                if (!b->info.has_aap) {
                    const uint8_t *bv = &d->fp_buf[4];
                    int *lvls[3] = { &b->info.left, &b->info.right, &b->info.box };
                    bool *chgs[3] = { &b->info.left_charging, &b->info.right_charging, &b->info.box_charging };
                    for (int k = 0; k < 3; k++) {
                        uint8_t raw = bv[k];
                        uint8_t v = raw & 0x7Fu;
                        if (v <= 100u) {
                            *lvls[k] = (int)v;
                            *chgs[k] = (raw & 0x80u) != 0;
                        } else {
                            *lvls[k] = -1;
                            *chgs[k] = false;
                        }
                    }
                    if (has_tws_battery(&b->info)) {
                        b->info.has_battery = true;
                        b->info.has_headset = false;
                        set_proto(&b->info, "FastPair");
                    }
                    printf("FastPair: battery L=%d(%d) R=%d(%d) Box=%d(%d)\n",
                           b->info.left, (int)b->info.left_charging,
                           b->info.right, (int)b->info.right_charging,
                           b->info.box, (int)b->info.box_charging);
                    fflush(stdout);
                    batt_notify(b, &prev);
                }
            }
            memmove(d->fp_buf, d->fp_buf + total, d->fp_len - total);
            d->fp_len -= total;
        }
    }
}

/* ============================================================================
 * Protocol 2b: Anker Soundcore RFCOMM Protocol (Sleep A20/A30 & Soundcore TWS)
 *   Outbound: [08 EE 00 00 00 cmd0 cmd1 len_lo len_hi body... sum8]
 *   Inbound:  [09 FF 00 00 01 cmd0 cmd1 len_lo len_hi body... sum8]
 * ============================================================================ */

static int sc_level_to_pct(uint8_t raw, bool scale_10)
{
    if (raw == 0xFFu)
        return -1;
    if (scale_10) {
        if (raw <= 9u)
            return ((int)raw + 1) * 10;
        if (raw == 10u)
            return 100;
        return -1;
    }
    if (raw == 0u)
        return 10;
    if (raw <= 5u)
        return (int)raw * 20;
    if (raw <= 9u)
        return ((int)raw + 1) * 10;
    if (raw == 10u)
        return 100;
    return -1;
}

static bool sc_is_fw_str(const uint8_t *p)
{
    /* Matches "01.50", "03.22", "01.91", or "#####" (bud offline/in case) */
    if (p[0] == '#' && p[1] == '#' && p[2] == '#' && p[3] == '#' && p[4] == '#')
        return true;
    return isdigit(p[0]) && isdigit(p[1]) && p[2] == '.' &&
           isdigit(p[3]) && isdigit(p[4]);
}

static void sc_on_open(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d)
{
    /* RequestState (cmd=[0x01, 0x01], len=10, checksum=0x02) */
    static const uint8_t req_state[10] = {
        0x08u, 0xEEu, 0x00u, 0x00u, 0x00u, 0x01u, 0x01u, 0x0Au, 0x00u, 0x02u
    };
    printf("Soundcore: DLC open (model=0x%04x), requesting state\n",
           (unsigned)b->sc_model_hint);
    fflush(stdout);
    dlc_send_data(b, d, req_state, sizeof req_state);
}

static void sc_handle_packet(struct m6_bt_batt *b, uint8_t cmd0, uint8_t cmd1,
                             const uint8_t *body, size_t blen)
{
    if (b->info.has_aap)
        return;

    struct m6_bt_batt_info prev = b->info;

    if (cmd0 == 0x01u && cmd1 == 0x01u) {
        /* StateUpdate packet */
        bool is_dual_lvl = (blen >= 14u && sc_is_fw_str(body + 4) && sc_is_fw_str(body + 9));
        bool is_dual_chg = (!is_dual_lvl && blen >= 16u && sc_is_fw_str(body + 6) && sc_is_fw_str(body + 11));

        if (is_dual_lvl) {
            bool is_a20 = (b->sc_model_hint == 0x6611u) ||
                          (blen >= 18u && memcmp(body + 14, "6611", 4) == 0);
            bool is_a30 = (b->sc_model_hint == 0x1301u) ||
                          (blen >= 18u && memcmp(body + 14, "1301", 4) == 0);
            b->sc_scale_10 = is_a20 || is_a30 || (body[2] > 5u && body[2] <= 10u) ||
                             (body[3] > 5u && body[3] <= 10u);

            int l = sc_level_to_pct(body[2], b->sc_scale_10);
            int r = sc_level_to_pct(body[3], b->sc_scale_10);
            int box = -1;
            if (is_a20 && blen > 126u)
                box = sc_level_to_pct(body[126], true);
            else if (is_a30 && blen > 139u)
                box = sc_level_to_pct(body[139], true);

            b->info.left = l;
            b->info.right = r;
            if (box >= 0)
                b->info.box = box;
            if (has_tws_battery(&b->info)) {
                b->info.has_battery = true;
                b->info.has_headset = false;
                b->info.headset = -1;
                set_proto(&b->info, "Soundcore");
            }
            printf("Soundcore: state (%s) L=%d%% R=%d%% Box=%d%%\n",
                   is_a20 ? "Sleep A20" : (is_a30 ? "Sleep A30" : "TWS"),
                   b->info.left, b->info.right, b->info.box);
            fflush(stdout);
        } else if (is_dual_chg) {
            b->sc_scale_10 = (body[2] > 5u && body[2] <= 10u) ||
                             (body[3] > 5u && body[3] <= 10u);
            b->info.left = sc_level_to_pct(body[2], b->sc_scale_10);
            b->info.right = sc_level_to_pct(body[3], b->sc_scale_10);
            b->info.left_charging = (body[4] == 1u);
            b->info.right_charging = (body[5] == 1u);
            if (has_tws_battery(&b->info)) {
                b->info.has_battery = true;
                b->info.has_headset = false;
                b->info.headset = -1;
                set_proto(&b->info, "Soundcore");
            }
            printf("Soundcore: state (Dual) L=%d%%(%d) R=%d%%(%d)\n",
                   b->info.left, (int)b->info.left_charging,
                   b->info.right, (int)b->info.right_charging);
            fflush(stdout);
        } else if (blen >= 2u && body[0] <= 10u && body[1] <= 1u) {
            int pct = sc_level_to_pct(body[0], body[0] > 5u);
            if (pct >= 0 && !has_tws_battery(&b->info)) {
                b->info.headset = pct;
                b->info.headset_charging = (body[1] == 1u);
                b->info.has_headset = true;
                b->info.has_battery = true;
                set_proto(&b->info, "Soundcore");
            }
        }
    } else if (cmd0 == 0x01u && cmd1 == 0x03u) {
        /* Async BatteryLevelUpdate */
        if (blen >= 2u) {
            int l = sc_level_to_pct(body[0], b->sc_scale_10);
            int r = sc_level_to_pct(body[1], b->sc_scale_10);
            if (l >= 0) b->info.left = l;
            if (r >= 0) b->info.right = r;
            if (has_tws_battery(&b->info)) {
                b->info.has_battery = true;
                b->info.has_headset = false;
                b->info.headset = -1;
                set_proto(&b->info, "Soundcore");
            }
            printf("Soundcore: level update L=%d%% R=%d%%\n", b->info.left, b->info.right);
            fflush(stdout);
        } else if (blen == 1u && !has_tws_battery(&b->info)) {
            int pct = sc_level_to_pct(body[0], b->sc_scale_10);
            if (pct >= 0) {
                b->info.headset = pct;
                b->info.has_headset = true;
                b->info.has_battery = true;
                set_proto(&b->info, "Soundcore");
            }
        }
    } else if (cmd0 == 0x01u && cmd1 == 0x04u) {
        /* Async BatteryChargingUpdate */
        if (blen >= 2u) {
            b->info.left_charging = (body[0] == 1u);
            b->info.right_charging = (body[1] == 1u);
        } else if (blen == 1u && !has_tws_battery(&b->info)) {
            b->info.headset_charging = (body[0] == 1u);
        }
    }

    batt_notify(b, &prev);
}

static void sc_on_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                       const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (d->sc_len < sizeof d->sc_buf) {
            d->sc_buf[d->sc_len++] = data[i];
        } else {
            memmove(d->sc_buf, d->sc_buf + 1, sizeof(d->sc_buf) - 1u);
            d->sc_buf[sizeof(d->sc_buf) - 1u] = data[i];
        }

        for (;;) {
            /* Resync to inbound direction header [09 FF 00 00 01] */
            size_t drop = 0;
            while (drop < d->sc_len) {
                if (d->sc_buf[drop] == 0x09u) {
                    if (drop + 1u >= d->sc_len || d->sc_buf[drop + 1u] == 0xFFu)
                        break;
                }
                drop++;
            }
            if (drop > 0) {
                memmove(d->sc_buf, d->sc_buf + drop, d->sc_len - drop);
                d->sc_len -= drop;
            }
            if (d->sc_len < 9u)
                break;
            if (d->sc_buf[0] != 0x09u || d->sc_buf[1] != 0xFFu ||
                d->sc_buf[2] != 0x00u || d->sc_buf[3] != 0x00u || d->sc_buf[4] != 0x01u) {
                memmove(d->sc_buf, d->sc_buf + 1, --d->sc_len);
                continue;
            }
            uint16_t total = get_le16(&d->sc_buf[7]);
            if (total < 10u || total > sizeof d->sc_buf) {
                memmove(d->sc_buf, d->sc_buf + 1, --d->sc_len);
                continue;
            }
            if (d->sc_len < total)
                break;

            uint8_t sum = 0;
            for (uint16_t k = 0; k < total - 1u; k++)
                sum = (uint8_t)(sum + d->sc_buf[k]);
            if (sum != d->sc_buf[total - 1u]) {
                memmove(d->sc_buf, d->sc_buf + 1, --d->sc_len);
                continue;
            }

            sc_handle_packet(b, d->sc_buf[5], d->sc_buf[6],
                             &d->sc_buf[9], (size_t)(total - 10u));
            memmove(d->sc_buf, d->sc_buf + total, d->sc_len - total);
            d->sc_len -= total;
        }
    }
}

/* ============================================================================
 * Protocol 3: HFP Audio Gateway AT SLC & Battery Reports
 * ============================================================================ */

static void hfp_reply(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, const char *s)
{
    dlc_send_data(b, d, (const uint8_t *)s, strlen(s));
}

static int parse_next_int(const char **pp, bool *ok)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t' || *p == ',')
        p++;
    if (!isdigit((unsigned char)*p) && *p != '-') {
        *ok = false;
        *pp = p;
        return 0;
    }
    char *end = NULL;
    long v = strtol(p, &end, 10);
    *pp = end;
    *ok = true;
    return (int)v;
}

static void hfp_set_single(struct m6_bt_batt *b, int level, int chg_flag)
{
    if (has_tws_battery(&b->info))
        return; /* Never overwrite finer L/R/Case telemetry with single HFP battery */
    struct m6_bt_batt_info prev = b->info;
    if (level >= 0 && level <= 100) {
        b->info.headset = level;
        b->info.has_headset = true;
        b->info.has_battery = true;
    }
    if (chg_flag >= 0)
        b->info.headset_charging = (chg_flag != 0);
    if (b->info.has_battery)
        set_proto(&b->info, "HFP");
    batt_notify(b, &prev);
}

static void hfp_handle_line(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, const char *line)
{
    while (*line == ' ' || *line == '\t')
        line++;
    if (!*line)
        return;

    if (strncmp(line, "AT+BRSF=", 8) == 0) {
        /* Advertise HF Indicators (bit 10 = 0x0400) so headphones send AT+BIEV=2,<pct> */
        hfp_reply(b, d, "\r\n+BRSF: 1024\r\n\r\nOK\r\n");
    } else if (strcmp(line, "AT+CIND=?") == 0) {
        hfp_reply(b, d,
                  "\r\n+CIND: (\"service\",(0-1)),(\"call\",(0-1)),(\"callsetup\",(0-3)),"
                  "(\"battchg\",(0-5)),(\"signal\",(0-5)),(\"roam\",(0-1)),(\"callheld\",(0-2))\r\n\r\nOK\r\n");
    } else if (strcmp(line, "AT+CIND?") == 0) {
        hfp_reply(b, d, "\r\n+CIND: 0,0,0,5,0,0,0\r\n\r\nOK\r\n");
    } else if (strcmp(line, "AT+CHLD=?") == 0) {
        hfp_reply(b, d, "\r\n+CHLD: (0)\r\n\r\nOK\r\n");
    } else if (strcmp(line, "AT+BIND=?") == 0) {
        hfp_reply(b, d, "\r\n+BIND: (1,2)\r\n\r\nOK\r\n");
    } else if (strcmp(line, "AT+BIND?") == 0) {
        hfp_reply(b, d, "\r\n+BIND: 1,1\r\n\r\n+BIND: 2,1\r\n\r\nOK\r\n");
    } else if (strncmp(line, "AT+XAPL=", 8) == 0) {
        hfp_reply(b, d, "\r\n+XAPL=iPhone,7\r\n\r\nOK\r\n");
    } else if (strncmp(line, "AT+BIEV=", 8) == 0) {
        const char *p = line + 8;
        bool ok1 = false, ok2 = false;
        int ind = parse_next_int(&p, &ok1);
        int val = parse_next_int(&p, &ok2);
        if (ok1 && ok2 && ind == 2 && val >= 0 && val <= 100) {
            printf("HFP: AT+BIEV battery=%d%%\n", val);
            fflush(stdout);
            hfp_set_single(b, val, -1);
        }
        hfp_reply(b, d, "\r\nOK\r\n");
    } else if (strncmp(line, "AT+IPHONEACCEV=", 15) == 0) {
        const char *p = line + 15;
        bool ok = false;
        int cnt = parse_next_int(&p, &ok);
        int level = -1, chg = -1;
        if (ok && cnt > 0 && cnt <= 8) {
            for (int i = 0; i < cnt; i++) {
                bool okk = false, okv = false;
                int k = parse_next_int(&p, &okk);
                int v = parse_next_int(&p, &okv);
                if (!okk || !okv) break;
                if (k == 1) {
                    if (v < 0) v = 0;
                    if (v > 9) v = 9;
                    level = (v + 1) * 10;
                } else if (k == 2) {
                    chg = (v != 0) ? 1 : 0;
                }
            }
            printf("HFP: AT+IPHONEACCEV battery=%d%% chg=%d\n", level, chg);
            fflush(stdout);
            hfp_set_single(b, level, chg);
        }
        hfp_reply(b, d, "\r\nOK\r\n");
    } else if (strncmp(line, "AT+XEVENT=BATTERY,", 18) == 0) {
        const char *p = line + 18;
        bool ok1 = false, ok2 = false, ok3 = false, ok4 = false;
        int lvl = parse_next_int(&p, &ok1);
        int nlevels = parse_next_int(&p, &ok2);
        (void)parse_next_int(&p, &ok3);
        int chg = parse_next_int(&p, &ok4);
        if (ok1 && ok2) {
            int pct = -1;
            if (nlevels > 1) {
                pct = lvl * 100 / (nlevels - 1);
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
            } else if (lvl >= 0 && lvl <= 100) {
                pct = lvl;
            }
            printf("HFP: AT+XEVENT battery=%d%% chg=%d\n", pct, ok4 ? chg : -1);
            fflush(stdout);
            hfp_set_single(b, pct, ok4 ? (chg != 0) : -1);
        }
        hfp_reply(b, d, "\r\nOK\r\n");
    } else if (strncmp(line, "AT+CBC=", 7) == 0) {
        const char *p = line + 7;
        bool ok1 = false, ok2 = false;
        int chg = parse_next_int(&p, &ok1);
        int pct = parse_next_int(&p, &ok2);
        if (ok1 && ok2 && pct >= 0 && pct <= 100)
            hfp_set_single(b, pct, chg != 0 ? 1 : 0);
        hfp_reply(b, d, "\r\nOK\r\n");
    } else if (strncmp(line, "AT+CSRBATT=", 11) == 0) {
        const char *p = line + 11;
        bool ok = false;
        int pct = parse_next_int(&p, &ok);
        if (ok && pct >= 0 && pct <= 100)
            hfp_set_single(b, pct, -1);
        hfp_reply(b, d, "\r\nOK\r\n");
    } else if (strncmp(line, "AT", 2) == 0) {
        hfp_reply(b, d, "\r\nOK\r\n");
    }
}

static void hfp_on_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                        const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        char c = (char)data[i];
        if (c == '\r' || c == '\n') {
            if (d->at_len > 0) {
                d->at_buf[d->at_len] = '\0';
                hfp_handle_line(b, d, d->at_buf);
                d->at_len = 0;
            }
        } else if (d->at_len + 1u < sizeof d->at_buf) {
            d->at_buf[d->at_len++] = c;
        }
    }
}

/* ============================================================================
 * RFCOMM Frame / MCC Dispatcher
 * ============================================================================ */

static void rfcomm_on_mcc(struct m6_bt_batt *b, const uint8_t *p, size_t len)
{
    if (len < 2)
        return;
    uint8_t type_byte = p[0];
    bool is_cmd = (type_byte & 0x02u) != 0;
    uint8_t mtype = type_byte & 0xFCu;
    size_t hdr = 2;
    size_t mlen = p[1] >> 1;
    if ((p[1] & 0x01u) == 0) {
        if (len < 3) return;
        mlen |= (size_t)p[2] << 7;
        hdr = 3;
    }
    if (hdr + mlen > len)
        return;
    const uint8_t *v = p + hdr;

    if (mtype == RFCOMM_MCC_PN && mlen >= 8) {
        uint8_t dlci = v[0] & 0x3Fu;
        uint8_t flow = v[1] & 0xF0u;
        uint16_t pmtu = get_le16(&v[4]);
        if (is_cmd) {
            enum m6_rfcomm_role role = RFCOMM_ROLE_NONE;
            uint8_t sch = dlci >> 1;
            if (sch == 1u) role = RFCOMM_ROLE_HFP;
            else if (b->fp_rfcomm_ch && sch == b->fp_rfcomm_ch) role = RFCOMM_ROLE_FASTPAIR;
            else if (b->sc_rfcomm_ch && sch == b->sc_rfcomm_ch) role = RFCOMM_ROLE_SOUNDCORE;
            struct m6_rfcomm_dlc *d = dlc_alloc(b, dlci, role);
            if (!d) return;
            if (pmtu >= 23u && pmtu < d->mtu) d->mtu = pmtu;
            d->credit_flow = (flow == 0xF0u);
            d->pn_done = true;
            uint8_t rsp[8];
            memcpy(rsp, v, 8);
            rsp[1] = d->credit_flow ? 0xE0u : 0x00u;
            put_le16(&rsp[4], d->mtu);
            rsp[7] = d->credit_flow ? 0x07u : 0x00u;
            d->rx_credits_given = d->credit_flow ? 7 : 0;
            rfcomm_send_mcc(b, RFCOMM_MCC_PN, false, rsp, sizeof rsp);
        } else {
            struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
            if (!d) return;
            if (pmtu >= 23u && pmtu < d->mtu) d->mtu = pmtu;
            d->credit_flow = (flow == 0xE0u);
            d->tx_credits = d->credit_flow ? (int)v[7] : 0;
            d->pn_done = true;
            if (!d->sabm_sent && !d->open) {
                d->sabm_sent = true;
                rfcomm_send_frame(b, d->dlci, true, RFCOMM_SABM | RFCOMM_PF, NULL, 0, -1);
            }
        }
    } else if (mtype == RFCOMM_MCC_MSC && mlen >= 2) {
        if (is_cmd) {
            rfcomm_send_mcc(b, RFCOMM_MCC_MSC, false, v, mlen);
        }
    } else if (mtype == RFCOMM_MCC_RPN && is_cmd && mlen >= 1) {
        rfcomm_send_mcc(b, RFCOMM_MCC_RPN, false, v, mlen);
    } else if (mtype == RFCOMM_MCC_RLS && is_cmd && mlen >= 2) {
        rfcomm_send_mcc(b, RFCOMM_MCC_RLS, false, v, mlen);
    } else if (is_cmd) {
        uint8_t nsc = type_byte;
        rfcomm_send_mcc(b, RFCOMM_MCC_NSC, false, &nsc, 1);
    }
}

static void rfcomm_on_data(struct m6_bt_batt *b, const uint8_t *buf, size_t len)
{
    if (len < 4)
        return;
    uint8_t addr = buf[0];
    uint8_t ctrl = buf[1];
    uint8_t dlci = (addr >> 2) & 0x3Fu;
    bool pf = (ctrl & RFCOMM_PF) != 0;
    uint8_t base = (uint8_t)(ctrl & ~RFCOMM_PF);

    size_t hdr = 3;
    size_t plen = buf[2] >> 1;
    if ((buf[2] & 0x01u) == 0) {
        if (len < 5) return;
        plen |= (size_t)buf[3] << 7;
        hdr = 4;
    }
    if (hdr + plen + 1u > len)
        return;

    if (base == RFCOMM_SABM) {
        if (dlci == 0) {
            rfcomm_send_frame(b, 0u, false, RFCOMM_UA | (pf ? RFCOMM_PF : 0u), NULL, 0, -1);
            b->rfcomm_mux_up = true;
            rfcomm_maybe_open_dlcs(b);
        } else {
            uint8_t sch = dlci >> 1;
            enum m6_rfcomm_role role = RFCOMM_ROLE_NONE;
            if (sch == 1u) role = RFCOMM_ROLE_HFP;
            else if (b->fp_rfcomm_ch && sch == b->fp_rfcomm_ch) role = RFCOMM_ROLE_FASTPAIR;
            else if (b->sc_rfcomm_ch && sch == b->sc_rfcomm_ch) role = RFCOMM_ROLE_SOUNDCORE;
            else if (b->hfp_rfcomm_ch && sch == b->hfp_rfcomm_ch) role = RFCOMM_ROLE_HFP;
            struct m6_rfcomm_dlc *d = dlc_alloc(b, dlci, role);
            if (!d) {
                rfcomm_send_frame(b, dlci, false, RFCOMM_DM | RFCOMM_PF, NULL, 0, -1);
                return;
            }
            d->open = true;
            rfcomm_send_frame(b, dlci, false, RFCOMM_UA | (pf ? RFCOMM_PF : 0u), NULL, 0, -1);
            if (!d->msc_sent)
                dlc_send_msc(b, d);
            if (d->role == RFCOMM_ROLE_SOUNDCORE)
                sc_on_open(b, d);
        }
    } else if (base == RFCOMM_UA) {
        if (dlci == 0) {
            b->rfcomm_mux_up = true;
            rfcomm_maybe_open_dlcs(b);
        } else {
            struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
            if (d) {
                bool was_open = d->open;
                d->open = true;
                if (!d->msc_sent)
                    dlc_send_msc(b, d);
                if (!was_open && d->role == RFCOMM_ROLE_SOUNDCORE)
                    sc_on_open(b, d);
            }
        }
    } else if (base == RFCOMM_DISC) {
        rfcomm_send_frame(b, dlci, false, RFCOMM_UA | (pf ? RFCOMM_PF : 0u), NULL, 0, -1);
        if (dlci == 0) {
            b->rfcomm_mux_up = false;
            memset(b->dlc, 0, sizeof b->dlc);
        } else {
            struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
            if (d) d->used = false;
        }
    } else if (base == RFCOMM_DM) {
        struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
        if (d) d->used = false;
    } else if (base == RFCOMM_UIH) {
        const uint8_t *payload = buf + hdr;
        if (dlci == 0) {
            rfcomm_on_mcc(b, payload, plen);
            return;
        }
        struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
        if (!d || !d->open)
            return;
        if (pf && d->credit_flow) {
            if (hdr + 1u + plen + 1u > len)
                return;
            d->tx_credits += buf[hdr];
            payload = buf + hdr + 1u;
        }
        if (d->credit_flow && plen > 0) {
            d->rx_credits_given--;
            if (d->rx_credits_given < 3) {
                int add = 7 - d->rx_credits_given;
                d->rx_credits_given += add;
                rfcomm_send_frame(b, d->dlci, true, RFCOMM_UIH | RFCOMM_PF, NULL, 0, add);
            }
        }
        if (plen == 0)
            return;
        if (d->role == RFCOMM_ROLE_FASTPAIR)
            fp_on_data(b, d, payload, plen);
        else if (d->role == RFCOMM_ROLE_SOUNDCORE)
            sc_on_data(b, d, payload, plen);
        else if (d->role == RFCOMM_ROLE_HFP)
            hfp_on_data(b, d, payload, plen);
    }
}

/* ============================================================================
 * Public API
 * ============================================================================ */

void m6_batt_init(struct m6_bt_batt *b, struct m6_bt_l2cap *l2,
                  void (*on_changed)(struct m6_bt_batt *, void *), void *ud)
{
    memset(b, 0, sizeof *b);
    b->l2 = l2;
    b->on_changed = on_changed;
    b->ud = ud;
    info_clear(&b->info);
}

void m6_batt_set_ble_cb(struct m6_bt_batt *b,
                        void (*on_ble_target)(struct m6_bt_batt *, const uint8_t[6],
                                              uint32_t, void *))
{
    if (b)
        b->on_ble_target = on_ble_target;
}

void m6_batt_reset(struct m6_bt_batt *b)
{
    struct m6_bt_batt_info prev = b->info;
    b->started = false;
    b->aap_ch = NULL;
    b->aap_failed = false;
    b->sdp_ch = NULL;
    b->sdp_stage = SDP_STAGE_IDLE;
    b->sdp_accum_len = 0;
    b->fp_rfcomm_ch = 0;
    b->hfp_rfcomm_ch = 0;
    b->hsp_rfcomm_ch = 0;
    b->sc_rfcomm_ch = 0;
    b->sc_model_hint = 0;
    b->sc_scale_10 = false;
    b->fp_has_model = false;
    b->fp_model_id = 0;
    b->fp_has_ble_addr = false;
    memset(b->fp_ble_addr, 0, sizeof b->fp_ble_addr);
    b->rfcomm_ch = NULL;
    b->rfcomm_tried = false;
    b->rfcomm_initiator = false;
    b->rfcomm_mux_sent = false;
    b->rfcomm_mux_up = false;
    memset(b->dlc, 0, sizeof b->dlc);
    info_clear(&b->info);
    batt_notify(b, &prev);
}

void m6_batt_start(struct m6_bt_batt *b)
{
    if (!b || !b->l2 || !b->l2->handle || b->started)
        return;
    b->started = true;
    /* Probe Apple AAP (PSM 0x1001) and SDP(FastPair + HFP) in parallel. */
    if (!b->aap_ch && !b->aap_failed)
        b->aap_ch = m6_l2cap_connect(b->l2, L2CAP_PSM_AAP, 672u);
    if (!b->sdp_ch && b->sdp_stage == SDP_STAGE_IDLE)
        b->sdp_ch = m6_l2cap_connect(b->l2, L2CAP_PSM_SDP, 672u);
}

void m6_batt_on_l2cap_open(struct m6_bt_batt *b, struct m6_l2cap_ch *ch)
{
    if (!b || !ch)
        return;
    if (ch->psm == L2CAP_PSM_AAP) {
        b->aap_ch = ch;
        aap_on_open(b);
    } else if (ch->psm == L2CAP_PSM_SDP && ch->outgoing) {
        b->sdp_ch = ch;
        b->sdp_stage = SDP_STAGE_FASTPAIR;
        b->sdp_accum_len = 0;
        sdp_send_query(b, NULL, 0);
    } else if (ch->psm == L2CAP_PSM_RFCOMM) {
        b->rfcomm_ch = ch;
        b->rfcomm_initiator = ch->outgoing;
        b->rfcomm_mux_up = false;
        b->rfcomm_mux_sent = false;
        if (ch->outgoing) {
            b->rfcomm_mux_sent = true;
            rfcomm_send_frame(b, 0u, true, RFCOMM_SABM | RFCOMM_PF, NULL, 0, -1);
        }
    }
}

void m6_batt_on_l2cap_closed(struct m6_bt_batt *b, struct m6_l2cap_ch *ch, uint16_t reason)
{
    (void)reason;
    if (!b || !ch)
        return;
    if (ch->psm == L2CAP_PSM_AAP) {
        b->aap_ch = NULL;
        b->aap_failed = true;
    } else if (ch->psm == L2CAP_PSM_SDP && ch->outgoing) {
        b->sdp_ch = NULL;
        if (b->sdp_stage != SDP_STAGE_DONE) {
            b->sdp_stage = SDP_STAGE_DONE;
            rfcomm_maybe_start(b);
        }
    } else if (ch->psm == L2CAP_PSM_RFCOMM) {
        b->rfcomm_ch = NULL;
        b->rfcomm_mux_up = false;
        b->rfcomm_mux_sent = false;
        memset(b->dlc, 0, sizeof b->dlc);
    }
}

void m6_batt_on_l2cap_data(struct m6_bt_batt *b, struct m6_l2cap_ch *ch,
                           const uint8_t *data, size_t len)
{
    if (!b || !ch)
        return;
    if (ch->psm == L2CAP_PSM_AAP) {
        aap_on_data(b, data, len);
    } else if (ch->psm == L2CAP_PSM_SDP && ch->outgoing) {
        sdp_client_on_data(b, data, len);
    } else if (ch->psm == L2CAP_PSM_RFCOMM) {
        rfcomm_on_data(b, data, len);
    }
}

void m6_batt_on_avrcp_battery(struct m6_bt_batt *b, uint8_t battery_status)
{
    if (!b || has_tws_battery(&b->info))
        return;
    struct m6_bt_batt_info prev = b->info;
    if (battery_status == 0x03u) { /* EXTERNAL */
        b->info.headset_charging = true;
    } else if (battery_status == 0x04u) { /* FULL_CHARGE */
        b->info.headset_charging = true;
        if (b->info.headset < 0) {
            b->info.headset = 100;
            b->info.has_headset = true;
            b->info.has_battery = true;
        }
    }
    if (b->info.has_battery && !b->info.proto[0])
        set_proto(&b->info, "AVRCP");
    batt_notify(b, &prev);
}

void m6_batt_on_ble_battery(struct m6_bt_batt *b, int pct)
{
    if (!b || pct < 0 || pct > 100 || has_tws_battery(&b->info))
        return;
    struct m6_bt_batt_info prev = b->info;
    b->info.headset = pct;
    b->info.has_headset = true;
    b->info.has_battery = true;
    set_proto(&b->info, "BLE");
    printf("BLE: battery=%d%%\n", pct);
    fflush(stdout);
    batt_notify(b, &prev);
}
