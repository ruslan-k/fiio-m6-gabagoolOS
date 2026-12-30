/*
 * Clean-room Bluetooth Classic headphone & charging-case battery + multi-brand
 * control engine for FiiO M6.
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
#define SDP_STAGE_ALL_RFC  4u
#define SDP_STAGE_SC_A20   5u
#define SDP_STAGE_SC_A30   6u
#define SDP_STAGE_BES      7u
#define SDP_STAGE_DONE     8u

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

static const uint8_t SOUNDCORE_A20_UUID128[16] = {
    0x0C, 0xF1, 0x2D, 0x31, 0xFA, 0xC3, 0x45, 0x53,
    0xBD, 0x80, 0xD6, 0x83, 0x2E, 0x7B, 0x66, 0x11
};

static const uint8_t SOUNDCORE_A30_UUID128[16] = {
    0x0C, 0xF1, 0x2D, 0x31, 0xFA, 0xC3, 0x45, 0x53,
    0xBD, 0x80, 0xD6, 0x83, 0x2E, 0x7D, 0x13, 0x01
};

static const uint8_t BES_UPLOAD_UUID128[16] = {
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66
};

static const uint8_t SPP_UUID128[16] = {
    0x00, 0x00, 0x11, 0x01, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB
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
    m6_brand_sync_generic_caps(b);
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
    struct m6_bt_caps prev_caps = b->caps;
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
    m6_brand_aap_on_data(b, p, n);
    if ((memcmp(&prev, &b->info, sizeof prev) != 0 ||
         memcmp(&prev_caps, &b->caps, sizeof prev_caps) != 0) && b->on_changed)
        b->on_changed(b, b->ud);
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
        b->caps.anc_cur = mode - 1;
        if (b->prefs_path[0] && b->peer_mac[0])
            m6_brand_prefs_save_anc(b->prefs_path, b->peer_mac, mode - 1);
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
        if (t == 6 || t == 7) {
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

struct sdp_rec_match {
    enum m6_bt_driver_id drv;
    uint32_t model_hint;
    bool is_bes;
    bool is_spp;
};

static void sdp_inspect_uuids_depth(const uint8_t *p, size_t len,
                                    const char *peer_name,
                                    struct sdp_rec_match *m, int depth)
{
    if (depth > 6)
        return;
    size_t off = 0;
    while (off < len) {
        uint8_t t = 0;
        size_t vlen = 0;
        size_t h = de_hdr(p + off, len - off, &t, &vlen);
        if (!h)
            break;
        const uint8_t *v = p + off + h;
        if (t == 3) {
            if (vlen == 16u) {
                if (m6_brand_is_bes_uuid128(v)) {
                    m->is_bes = true;
                } else if (memcmp(v, SPP_UUID128, 16) == 0) {
                    m->is_spp = true;
                } else if (m->drv == M6_DRV_NONE) {
                    uint32_t mh = 0;
                    enum m6_bt_driver_id d = m6_brand_match_uuid128(v, peer_name, &mh);
                    if (d != M6_DRV_NONE) {
                        m->drv = d;
                        m->model_hint = mh;
                    }
                }
            } else if (vlen == 2u && get_be16(v) == 0x1101u) {
                m->is_spp = true;
            } else if (vlen == 4u && get_be16(v + 2) == 0x1101u) {
                m->is_spp = true;
            }
        } else if (t == 6 || t == 7) {
            sdp_inspect_uuids_depth(v, vlen, peer_name, m, depth + 1);
        }
        off += h + vlen;
    }
}

/* Scan all RFCOMM (0x0003) SDP records returned in one pass to discover:
 *   - Any dedicated vendor control UUID (Soundcore, Sony v1/v2, Samsung,
 *     Nothing, Sennheiser, OnePlus, Edifier, Xiaomi, Bose, Audio-Technica, etc.)
 *   - Soundcore BES local audio upload UUID (66666666-...)
 *   - Standard SPP (0x1101) fallback channel (gated by peer name) */
static void sdp_scan_all_rfcomm_records(struct m6_bt_batt *b, const uint8_t *p, size_t len)
{
    uint8_t ot = 0;
    size_t olen = 0;
    size_t oh = de_hdr(p, len, &ot, &olen);
    if (!oh || (ot != 6 && ot != 7))
        return;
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
            struct sdp_rec_match m;
            memset(&m, 0, sizeof m);
            uint8_t ch = 0;
            while (aoff < rlen) {
                uint8_t kt = 0, vt = 0;
                size_t klen = 0, vlen = 0;
                size_t kh = de_hdr(rv + aoff, rlen - aoff, &kt, &klen);
                if (!kh) break;
                aoff += kh;
                if (aoff + klen > rlen) break;
                uint16_t attr_id = (kt == 1 && klen == 2) ? get_be16(rv + aoff) : 0xFFFFu;
                aoff += klen;
                size_t vh = de_hdr(rv + aoff, rlen - aoff, &vt, &vlen);
                if (!vh) break;
                const uint8_t *vv = rv + aoff + vh;
                if (attr_id == 0x0001u) {
                    sdp_inspect_uuids_depth(vv, vlen, b->peer_name, &m, 0);
                } else if (attr_id == 0x0004u) {
                    uint8_t found = sdp_find_rfcomm_ch(vv, vlen);
                    if (found) ch = found;
                }
                aoff += vh + vlen;
            }
            if (ch) {
                if (m.is_bes && !b->bes_rfcomm_ch)
                    b->bes_rfcomm_ch = ch;
                if (m.is_spp && !b->spp_rfcomm_ch)
                    b->spp_rfcomm_ch = ch;
                if (m.drv != M6_DRV_NONE) {
                    /* Prefer Sony v2 over Sony v1 if both are advertised */
                    bool upgrade = (b->vendor_drv == M6_DRV_NONE) ||
                                   (b->vendor_drv == M6_DRV_SONY_V1 && m.drv == M6_DRV_SONY_V2);
                    if (upgrade) {
                        b->vendor_drv = m.drv;
                        b->vendor_rfcomm_ch = ch;
                        if (m.drv == M6_DRV_SOUNDCORE) {
                            b->sc_rfcomm_ch = ch;
                            b->sc_model_hint = m.model_hint;
                        }
                    }
                }
            }
        }
        roff += rh + rlen;
    }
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
        req[pos++] = 0x1Cu;
        memcpy(&req[pos], FASTPAIR_UUID128, 16);
        pos += 16;
    } else if (b->sdp_stage == SDP_STAGE_HFP) {
        req[pos++] = 0x35u; req[pos++] = 3u;
        req[pos++] = 0x19u; put_be16(&req[pos], 0x111Eu); pos += 2;
    } else if (b->sdp_stage == SDP_STAGE_HSP) {
        req[pos++] = 0x35u; req[pos++] = 3u;
        req[pos++] = 0x19u; put_be16(&req[pos], 0x1108u); pos += 2;
    } else if (b->sdp_stage == SDP_STAGE_ALL_RFC) {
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
    } else if (b->sdp_stage == SDP_STAGE_BES) {
        req[pos++] = 0x35u; req[pos++] = 17u;
        req[pos++] = 0x1Cu;
        memcpy(&req[pos], BES_UPLOAD_UUID128, 16);
        pos += 16;
    } else {
        return;
    }

    put_be16(&req[pos], 0x0200u); pos += 2;
    if (b->sdp_stage == SDP_STAGE_ALL_RFC) {
        req[pos++] = 0x35u; req[pos++] = 6u;
        req[pos++] = 0x09u; put_be16(&req[pos], 0x0001u); pos += 2;
        req[pos++] = 0x09u; put_be16(&req[pos], 0x0004u); pos += 2;
    } else {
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

static void maybe_match_spp_vendor(struct m6_bt_batt *b)
{
    if (b->vendor_drv != M6_DRV_NONE || !b->spp_rfcomm_ch || !b->peer_name[0])
        return;
    enum m6_bt_driver_id d = m6_brand_match_spp_name(b->peer_name);
    if (d != M6_DRV_NONE) {
        b->vendor_drv = d;
        b->vendor_rfcomm_ch = b->spp_rfcomm_ch;
        if (d == M6_DRV_SOUNDCORE)
            b->sc_rfcomm_ch = b->spp_rfcomm_ch;
        printf("SDP: matched SPP ch=%u by name '%s' -> drv=%d\n",
               (unsigned)b->spp_rfcomm_ch, b->peer_name, (int)d);
        fflush(stdout);
    }
}

static void sdp_advance(struct m6_bt_batt *b)
{
    b->sdp_accum_len = 0;
    if (b->sdp_stage == SDP_STAGE_FASTPAIR) {
        b->sdp_stage = SDP_STAGE_HFP;
    } else if (b->sdp_stage == SDP_STAGE_HFP) {
        if (b->fp_rfcomm_ch || b->hfp_rfcomm_ch)
            rfcomm_maybe_start(b);
        b->sdp_stage = b->hfp_rfcomm_ch ? SDP_STAGE_ALL_RFC : SDP_STAGE_HSP;
    } else if (b->sdp_stage == SDP_STAGE_HSP) {
        if (b->fp_rfcomm_ch || b->hsp_rfcomm_ch)
            rfcomm_maybe_start(b);
        b->sdp_stage = SDP_STAGE_ALL_RFC;
    } else if (b->sdp_stage == SDP_STAGE_ALL_RFC) {
        if (b->vendor_drv != M6_DRV_NONE) {
            rfcomm_maybe_start(b);
            bool is_sleep = (b->sc_model_hint == 0x6611u || b->sc_model_hint == 0x1301u ||
                             b->sc_model_hint == 0x1302u || b->sc_model_hint == 0x1303u);
            b->sdp_stage = (is_sleep && !b->bes_rfcomm_ch) ? SDP_STAGE_BES : SDP_STAGE_DONE;
        } else {
            b->sdp_stage = SDP_STAGE_SC_A20;
        }
    } else if (b->sdp_stage == SDP_STAGE_SC_A20) {
        if (b->sc_rfcomm_ch) {
            rfcomm_maybe_start(b);
            b->sdp_stage = b->bes_rfcomm_ch ? SDP_STAGE_DONE : SDP_STAGE_BES;
        } else {
            b->sdp_stage = SDP_STAGE_SC_A30;
        }
    } else if (b->sdp_stage == SDP_STAGE_SC_A30) {
        if (b->sc_rfcomm_ch)
            rfcomm_maybe_start(b);
        b->sdp_stage = (b->sc_rfcomm_ch && !b->bes_rfcomm_ch) ? SDP_STAGE_BES : SDP_STAGE_DONE;
    } else {
        b->sdp_stage = SDP_STAGE_DONE;
    }

    if (b->sdp_stage == SDP_STAGE_DONE) {
        maybe_match_spp_vendor(b);
        printf("SDP client done: FastPair=%u HFP=%u HSP=%u Vendor=%u(drv=%d,model=0x%04x) SPP=%u BES=%u\n",
               (unsigned)b->fp_rfcomm_ch, (unsigned)b->hfp_rfcomm_ch,
               (unsigned)b->hsp_rfcomm_ch, (unsigned)b->vendor_rfcomm_ch,
               (int)b->vendor_drv, (unsigned)b->sc_model_hint,
               (unsigned)b->spp_rfcomm_ch, (unsigned)b->bes_rfcomm_ch);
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
    if (pdu == 0x01u) {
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

    if (b->sdp_stage == SDP_STAGE_ALL_RFC) {
        sdp_scan_all_rfcomm_records(b, b->sdp_accum, b->sdp_accum_len);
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
            b->vendor_rfcomm_ch = ch;
            b->vendor_drv = M6_DRV_SOUNDCORE;
            b->sc_model_hint = 0x6611u;
        } else if (b->sdp_stage == SDP_STAGE_SC_A30 && ch) {
            b->sc_rfcomm_ch = ch;
            b->vendor_rfcomm_ch = ch;
            b->vendor_drv = M6_DRV_SOUNDCORE;
            b->sc_model_hint = 0x1301u;
        } else if (b->sdp_stage == SDP_STAGE_BES && ch) {
            b->bes_rfcomm_ch = ch;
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

static struct m6_rfcomm_dlc *dlc_find_role(struct m6_bt_batt *b, enum m6_rfcomm_role role)
{
    for (int i = 0; i < M6_RFCOMM_MAX_DLCS; i++) {
        if (b->dlc[i].used && b->dlc[i].role == role)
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
    pn[1] = 0xF0u;
    pn[2] = 0x07u;
    pn[3] = 0x00u;
    put_le16(&pn[4], d->mtu);
    pn[6] = 0x00u;
    pn[7] = 0x07u;
    d->pn_sent = true;
    rfcomm_send_mcc(b, RFCOMM_MCC_PN, true, pn, sizeof pn);
}

static void dlc_send_msc(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d)
{
    uint8_t msc[2] = {
        (uint8_t)(((d->dlci & 0x3Fu) << 2) | 0x03u),
        0x8Du
    };
    d->msc_sent = true;
    rfcomm_send_mcc(b, RFCOMM_MCC_MSC, true, msc, sizeof msc);
}

bool m6_batt_rfcomm_can_send(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, size_t len)
{
    if (!b || !d || !d->open || !b->rfcomm_ch || b->rfcomm_ch->state != L2CAP_CH_OPEN)
        return false;
    if (!d->credit_flow)
        return true;
    uint16_t max_chunk = (d->mtu > 8u) ? d->mtu : 127u;
    if (max_chunk > 560u) max_chunk = 560u;
    size_t frames = (len == 0) ? 1u : ((len + max_chunk - 1u) / max_chunk);
    return d->tx_credits >= (int)frames;
}

int m6_batt_rfcomm_send(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                        const uint8_t *data, size_t len)
{
    if (!b || !d || !d->open)
        return -1;
    uint16_t max_chunk = (d->mtu > 8u) ? d->mtu : 127u;
    if (max_chunk > 560u) max_chunk = 560u;
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > max_chunk)
            chunk = max_chunk;
        int rc = rfcomm_send_frame(b, d->dlci, true, RFCOMM_UIH,
                                   data + off, chunk, -1);
        if (rc != 0)
            return rc;
        if (d->credit_flow && d->tx_credits > 0)
            d->tx_credits--;
        off += chunk;
    }
    return 0;
}

static void rfcomm_open_client_dlc(struct m6_bt_batt *b, uint8_t server_ch,
                                   enum m6_rfcomm_role role)
{
    if (!server_ch || !b->rfcomm_mux_up)
        return;
    uint8_t dir = b->rfcomm_initiator ? 0u : 1u;
    uint8_t dlci = (uint8_t)((server_ch << 1) | dir);
    struct m6_rfcomm_dlc *d = dlc_alloc(b, dlci, role);
    if (!d || d->pn_sent || d->sabm_sent || d->open)
        return;
    const char *rname = (role == RFCOMM_ROLE_FASTPAIR)   ? "FastPair"
                      : (role == RFCOMM_ROLE_SOUNDCORE)  ? "Soundcore"
                      : (role == RFCOMM_ROLE_VENDOR)     ? "Vendor"
                      : (role == RFCOMM_ROLE_BES_UPLOAD) ? "BES-Upload"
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
    if (b->vendor_rfcomm_ch && b->vendor_drv != M6_DRV_NONE) {
        enum m6_rfcomm_role r = (b->vendor_drv == M6_DRV_SOUNDCORE)
                                ? RFCOMM_ROLE_SOUNDCORE : RFCOMM_ROLE_VENDOR;
        rfcomm_open_client_dlc(b, b->vendor_rfcomm_ch, r);
    } else if (b->sc_rfcomm_ch) {
        b->vendor_drv = M6_DRV_SOUNDCORE;
        b->vendor_rfcomm_ch = b->sc_rfcomm_ch;
        rfcomm_open_client_dlc(b, b->sc_rfcomm_ch, RFCOMM_ROLE_SOUNDCORE);
    }
    if (b->bes_rfcomm_ch && m6_bes_is_active(&b->bes))
        rfcomm_open_client_dlc(b, b->bes_rfcomm_ch, RFCOMM_ROLE_BES_UPLOAD);
    uint8_t hfp_ch = b->hfp_rfcomm_ch ? b->hfp_rfcomm_ch : b->hsp_rfcomm_ch;
    if (hfp_ch && !dlc_find_role(b, RFCOMM_ROLE_HFP))
        rfcomm_open_client_dlc(b, hfp_ch, RFCOMM_ROLE_HFP);
}

static void rfcomm_maybe_start(struct m6_bt_batt *b)
{
    uint8_t hfp_ch = b->hfp_rfcomm_ch ? b->hfp_rfcomm_ch : b->hsp_rfcomm_ch;
    if (!b->fp_rfcomm_ch && !b->sc_rfcomm_ch && !b->vendor_rfcomm_ch && !hfp_ch)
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
 * BES Uploader RFCOMM glue
 * ============================================================================ */

static int bes_rfcomm_tx_cb(const uint8_t *data, size_t len, void *ud)
{
    struct m6_bt_batt *b = (struct m6_bt_batt *)ud;
    struct m6_rfcomm_dlc *d = dlc_find_role(b, RFCOMM_ROLE_BES_UPLOAD);
    if (!d || !d->open)
        return -1;
    return m6_batt_rfcomm_send(b, d, data, len);
}

static bool bes_rfcomm_can_send_cb(size_t len, void *ud)
{
    struct m6_bt_batt *b = (struct m6_bt_batt *)ud;
    struct m6_rfcomm_dlc *d = dlc_find_role(b, RFCOMM_ROLE_BES_UPLOAD);
    return m6_batt_rfcomm_can_send(b, d, len);
}

static void bes_progress_cb(enum m6_bes_state st, int pct, const char *err, void *ud)
{
    struct m6_bt_batt *b = (struct m6_bt_batt *)ud;
    snprintf(b->caps.upload_state, sizeof b->caps.upload_state, "%s", m6_bes_state_str(st));
    b->caps.upload_pct = pct;
    snprintf(b->caps.upload_err, sizeof b->caps.upload_err, "%s", err ? err : "");
    if (st == BES_ST_DONE && b->caps.driver == M6_DRV_SOUNDCORE)
        (void)m6_brand_sc_send(b, 0x13u, 0x01u, NULL, 0u);
    if (b->on_changed)
        b->on_changed(b, b->ud);
}

int m6_batt_start_bes_upload(struct m6_bt_batt *b, const struct m6_bes_nw_params *p,
                             const char *name, uint64_t now_ms)
{
    if (!b || !p)
        return -1;
    struct m6_rfcomm_dlc *d = dlc_find_role(b, RFCOMM_ROLE_BES_UPLOAD);
    bool open = (d && d->open);
    if (!open && !b->bes_rfcomm_ch) {
        snprintf(b->caps.upload_state, sizeof b->caps.upload_state, "error");
        b->caps.upload_pct = 0;
        snprintf(b->caps.upload_err, sizeof b->caps.upload_err, "BES upload channel not found");
        if (b->on_changed) b->on_changed(b, b->ud);
        return -1;
    }
    if (b->brand.sc_tws_known && !b->brand.sc_tws_both) {
        printf("BES: warning — single earbud mode (TWS not both connected)\n");
        fflush(stdout);
    }
    /* Publish encoding state immediately BEFORE the 1-2 s SBC synthesis step so
     * the UI immediately shows live upload status instead of appearing stuck. */
    snprintf(b->caps.upload_state, sizeof b->caps.upload_state, "encoding");
    b->caps.upload_pct = 0;
    snprintf(b->caps.upload_err, sizeof b->caps.upload_err, "Encoding Noise Wall SBC");
    if (b->on_changed)
        b->on_changed(b, b->ud);

    int rc = m6_bes_start_noisewall(&b->bes, p, name, open, now_ms);
    if (rc == 0 && !open) {
        if (b->rfcomm_mux_up)
            rfcomm_open_client_dlc(b, b->bes_rfcomm_ch, RFCOMM_ROLE_BES_UPLOAD);
        else
            rfcomm_maybe_start(b);
    }
    return rc;
}

void m6_batt_cancel_bes_upload(struct m6_bt_batt *b)
{
    if (!b)
        return;
    m6_bes_cancel(&b->bes);
}

/* ============================================================================
 * Protocol 2: Google Fast Pair Message Stream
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
                d->fp_len = 0;
                break;
            }
            if (d->fp_len < total)
                break;
            if (group == 0x03u && code == 0x01u && alen >= 3u) {
                b->fp_model_id = ((uint32_t)d->fp_buf[4] << 16) |
                                 ((uint32_t)d->fp_buf[5] << 8)  |
                                 (uint32_t)d->fp_buf[6];
                b->fp_has_model = true;
                printf("FastPair: model_id=%06X\n", (unsigned)b->fp_model_id);
                fflush(stdout);
            } else if (group == 0x03u && code == 0x02u && alen >= 6u) {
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
 * Protocol 3: HFP Audio Gateway AT SLC & Battery Reports
 * ============================================================================ */

static void hfp_reply(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, const char *s)
{
    m6_batt_rfcomm_send(b, d, (const uint8_t *)s, strlen(s));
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
        return;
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

static enum m6_rfcomm_role classify_incoming_ch(struct m6_bt_batt *b, uint8_t sch)
{
    if (sch == 1u) return RFCOMM_ROLE_HFP;
    if (b->fp_rfcomm_ch && sch == b->fp_rfcomm_ch) return RFCOMM_ROLE_FASTPAIR;
    if (b->bes_rfcomm_ch && sch == b->bes_rfcomm_ch) return RFCOMM_ROLE_BES_UPLOAD;
    if (b->vendor_rfcomm_ch && sch == b->vendor_rfcomm_ch)
        return (b->vendor_drv == M6_DRV_SOUNDCORE) ? RFCOMM_ROLE_SOUNDCORE : RFCOMM_ROLE_VENDOR;
    if (b->sc_rfcomm_ch && sch == b->sc_rfcomm_ch) return RFCOMM_ROLE_SOUNDCORE;
    if (b->hfp_rfcomm_ch && sch == b->hfp_rfcomm_ch) return RFCOMM_ROLE_HFP;
    return RFCOMM_ROLE_NONE;
}

static void on_dlc_opened(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d)
{
    d->opened_ms = m6_bt_now_ms();
    printf("RFCOMM: DLC ch=%u dlci=%u OPEN (role=%d mtu=%u credit=%d tx_cr=%d)\n",
           (unsigned)d->server_ch, (unsigned)d->dlci, (int)d->role,
           (unsigned)d->mtu, (int)d->credit_flow, d->tx_credits);
    fflush(stdout);
    if (d->role == RFCOMM_ROLE_SOUNDCORE) {
        m6_brand_on_open(b, d, M6_DRV_SOUNDCORE);
    } else if (d->role == RFCOMM_ROLE_VENDOR && b->vendor_drv != M6_DRV_NONE) {
        m6_brand_on_open(b, d, b->vendor_drv);
    } else if (d->role == RFCOMM_ROLE_BES_UPLOAD) {
        if (d->peer_msc_seen) {
            d->bes_notified = true;
            m6_bes_on_dlc_open(&b->bes, m6_bt_now_ms());
        }
    }
}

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
            struct m6_rfcomm_dlc *d = dlc_alloc(b, dlci, classify_incoming_ch(b, dlci >> 1));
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
            uint8_t mdlci = (v[0] >> 2) & 0x3Fu;
            struct m6_rfcomm_dlc *md = dlc_find(b, mdlci);
            if (md) {
                md->peer_msc_seen = true;
                if (md->role == RFCOMM_ROLE_BES_UPLOAD && md->open && !md->bes_notified) {
                    md->bes_notified = true;
                    m6_bes_on_dlc_open(&b->bes, m6_bt_now_ms());
                }
            }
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
            struct m6_rfcomm_dlc *d = dlc_alloc(b, dlci, classify_incoming_ch(b, dlci >> 1));
            if (!d) {
                rfcomm_send_frame(b, dlci, false, RFCOMM_DM | RFCOMM_PF, NULL, 0, -1);
                return;
            }
            d->open = true;
            rfcomm_send_frame(b, dlci, false, RFCOMM_UA | (pf ? RFCOMM_PF : 0u), NULL, 0, -1);
            if (!d->msc_sent)
                dlc_send_msc(b, d);
            on_dlc_opened(b, d);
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
                if (!was_open)
                    on_dlc_opened(b, d);
            }
        }
    } else if (base == RFCOMM_DISC) {
        rfcomm_send_frame(b, dlci, false, RFCOMM_UA | (pf ? RFCOMM_PF : 0u), NULL, 0, -1);
        if (dlci == 0) {
            b->rfcomm_mux_up = false;
            m6_bes_on_dlc_closed(&b->bes);
            memset(b->dlc, 0, sizeof b->dlc);
        } else {
            struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
            if (d) {
                if (d->role == RFCOMM_ROLE_BES_UPLOAD)
                    m6_bes_on_dlc_closed(&b->bes);
                d->used = false;
            }
        }
    } else if (base == RFCOMM_DM) {
        struct m6_rfcomm_dlc *d = dlc_find(b, dlci);
        if (d) {
            if (d->role == RFCOMM_ROLE_BES_UPLOAD)
                m6_bes_on_dlc_closed(&b->bes);
            d->used = false;
        }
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
        else if (d->role == RFCOMM_ROLE_SOUNDCORE || d->role == RFCOMM_ROLE_VENDOR)
            m6_brand_on_data(b, d, payload, plen);
        else if (d->role == RFCOMM_ROLE_BES_UPLOAD)
            m6_bes_on_rx(&b->bes, payload, plen, m6_bt_now_ms());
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
    m6_bt_caps_clear(&b->caps);
    m6_brand_reset(&b->brand);
    m6_bes_init(&b->bes, bes_rfcomm_tx_cb, bes_progress_cb, b);
    m6_bes_set_can_send_cb(&b->bes, bes_rfcomm_can_send_cb);
}

void m6_batt_set_ble_cb(struct m6_bt_batt *b,
                        void (*on_ble_target)(struct m6_bt_batt *, const uint8_t[6],
                                              uint32_t, void *))
{
    if (b)
        b->on_ble_target = on_ble_target;
}

void m6_batt_set_peer_mac(struct m6_bt_batt *b, const char *mac)
{
    if (!b)
        return;
    if (mac && mac[0])
        snprintf(b->peer_mac, sizeof b->peer_mac, "%s", mac);
    else
        b->peer_mac[0] = '\0';
}

void m6_batt_set_prefs_path(struct m6_bt_batt *b, const char *path)
{
    if (!b)
        return;
    if (path && path[0])
        snprintf(b->prefs_path, sizeof b->prefs_path, "%s", path);
    else
        b->prefs_path[0] = '\0';
}

bool m6_batt_has_vendor_ctl(const struct m6_bt_batt *b)
{
    if (!b)
        return false;
    if (b->aap_ch && b->aap_ch->state == L2CAP_CH_OPEN)
        return true;
    for (int i = 0; i < M6_RFCOMM_MAX_DLCS; i++) {
        if (b->dlc[i].used && b->dlc[i].open &&
            (b->dlc[i].role == RFCOMM_ROLE_SOUNDCORE || b->dlc[i].role == RFCOMM_ROLE_VENDOR))
            return true;
    }
    return false;
}

void m6_batt_set_peer_name(struct m6_bt_batt *b, const char *name)
{
    if (!b || !name || !name[0])
        return;
    snprintf(b->peer_name, sizeof b->peer_name, "%s", name);
    if (b->caps.valid && !b->caps.model[0])
        snprintf(b->caps.model, sizeof b->caps.model, "%s", name);
    if (b->sdp_stage == SDP_STAGE_DONE && b->vendor_drv == M6_DRV_NONE && b->spp_rfcomm_ch) {
        maybe_match_spp_vendor(b);
        if (b->vendor_drv != M6_DRV_NONE)
            rfcomm_maybe_start(b);
    }
}

void m6_batt_reset(struct m6_bt_batt *b)
{
    struct m6_bt_batt_info prev = b->info;
    b->started = false;
    b->peer_name[0] = '\0';
    b->peer_mac[0] = '\0';
    b->aap_ch = NULL;
    b->aap_failed = false;
    b->sdp_ch = NULL;
    b->sdp_stage = SDP_STAGE_IDLE;
    b->sdp_accum_len = 0;
    b->fp_rfcomm_ch = 0;
    b->hfp_rfcomm_ch = 0;
    b->hsp_rfcomm_ch = 0;
    b->sc_rfcomm_ch = 0;
    b->vendor_rfcomm_ch = 0;
    b->vendor_drv = M6_DRV_NONE;
    b->spp_rfcomm_ch = 0;
    b->bes_rfcomm_ch = 0;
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
    m6_bt_caps_clear(&b->caps);
    m6_brand_reset(&b->brand);
    m6_bes_reset(&b->bes);
    batt_notify(b, &prev);
}

void m6_batt_start(struct m6_bt_batt *b)
{
    if (!b || !b->l2 || !b->l2->handle || b->started)
        return;
    b->started = true;
    if (!b->aap_ch && !b->aap_failed)
        b->aap_ch = m6_l2cap_connect(b->l2, L2CAP_PSM_AAP, 672u);
    if (!b->sdp_ch && b->sdp_stage == SDP_STAGE_IDLE)
        b->sdp_ch = m6_l2cap_connect(b->l2, L2CAP_PSM_SDP, 672u);
}

void m6_batt_tick(struct m6_bt_batt *b, uint64_t now_ms)
{
    if (!b)
        return;
    struct m6_rfcomm_dlc *bd = dlc_find_role(b, RFCOMM_ROLE_BES_UPLOAD);
    if (bd && bd->open && !bd->bes_notified &&
        (bd->peer_msc_seen || (bd->opened_ms && now_ms >= bd->opened_ms + 250ULL))) {
        bd->bes_notified = true;
        m6_bes_on_dlc_open(&b->bes, now_ms);
    }
    m6_brand_tick(b, now_ms);
    m6_bes_tick(&b->bes, now_ms);
}

int m6_batt_handle_ctl(struct m6_bt_batt *b, const char *cmd, uint64_t now_ms)
{
    return m6_brand_handle_ctl(b, cmd, now_ms);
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
            maybe_match_spp_vendor(b);
            rfcomm_maybe_start(b);
        }
    } else if (ch->psm == L2CAP_PSM_RFCOMM) {
        b->rfcomm_ch = NULL;
        b->rfcomm_mux_up = false;
        b->rfcomm_mux_sent = false;
        m6_bes_on_dlc_closed(&b->bes);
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
    if (battery_status == 0x03u) {
        b->info.headset_charging = true;
    } else if (battery_status == 0x04u) {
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
