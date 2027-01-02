/*
 * Clean-room multi-brand Classic Bluetooth headphone control & telemetry engine
 * for FiiO M6 (GPLv2+ C11).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "m6_bt_brands.h"
#include "m6_bt_batt.h"
#include "m6_bt_bes.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- Byte Helpers ---- */

static inline uint16_t rd_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static inline uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void wr_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static inline void wr_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static inline void wr_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void wr_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static bool ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0])
        return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == nlen)
            return true;
    }
    return false;
}

static void caps_notify(struct m6_bt_batt *b)
{
    if (b && b->on_changed)
        b->on_changed(b, b->ud);
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || !cap) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void batt_set_tws(struct m6_bt_batt *b, const char *proto,
                         int l, int r, int box,
                         int lchg, int rchg, int bchg)
{
    if (b->info.has_aap)
        return;
    if (l >= 0 && l <= 100) b->info.left = l;
    else if (l == -2) b->info.left = -1;
    if (r >= 0 && r <= 100) b->info.right = r;
    else if (r == -2) b->info.right = -1;
    if (box >= 0 && box <= 100) b->info.box = box;
    else if (box == -2) b->info.box = -1;
    if (lchg >= 0) b->info.left_charging = (lchg != 0);
    if (rchg >= 0) b->info.right_charging = (rchg != 0);
    if (bchg >= 0) b->info.box_charging = (bchg != 0);
    if (b->info.left >= 0 || b->info.right >= 0 || b->info.box >= 0) {
        b->info.has_battery = true;
        b->info.has_headset = false;
        b->info.headset = -1;
        copy_str(b->info.proto, sizeof b->info.proto, proto);
    }
}

static void batt_set_single(struct m6_bt_batt *b, const char *proto, int pct, int chg)
{
    if (b->info.has_aap || b->info.left >= 0 || b->info.right >= 0 || b->info.box >= 0)
        return;
    if (pct >= 0 && pct <= 100) {
        b->info.headset = pct;
        b->info.has_headset = true;
        b->info.has_battery = true;
        copy_str(b->info.proto, sizeof b->info.proto, proto);
    }
    if (chg >= 0)
        b->info.headset_charging = (chg != 0);
}

/* ---- Known Vendor RFCOMM Service UUIDs ---- */

static const uint8_t UUID_SOUNDCORE_PFX[13] = {
    0x0C, 0xF1, 0x2D, 0x31, 0xFA, 0xC3, 0x45, 0x53, 0xBD, 0x80, 0xD6, 0x83, 0x2E
};
static const uint8_t UUID_BES_UPLOAD[16] = {
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66
};
static const uint8_t UUID_SONY_V2[16] = {
    0x95, 0x6C, 0x7B, 0x26, 0xD4, 0x9A, 0x4B, 0xA8,
    0xB0, 0x3F, 0xB1, 0x7D, 0x39, 0x3C, 0xB6, 0xE2
};
static const uint8_t UUID_SONY_V1[16] = {
    0x96, 0xCC, 0x20, 0x3E, 0x50, 0x68, 0x46, 0xAD,
    0xB3, 0x2D, 0xE3, 0x16, 0xF5, 0xE0, 0x69, 0xBA
};
static const uint8_t UUID_SAMSUNG_V2[16] = {
    0x2E, 0x73, 0xA4, 0xAD, 0x33, 0x2D, 0x41, 0xFC,
    0x90, 0xE2, 0x16, 0xBE, 0xF0, 0x65, 0x23, 0xF2
};
static const uint8_t UUID_SAMSUNG_LEGACY[16] = {
    0x00, 0x00, 0x11, 0x02, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFD
};
static const uint8_t UUID_NOTHING[16] = {
    0xAE, 0xAC, 0x4A, 0x03, 0xDF, 0xF5, 0x49, 0x8F,
    0x84, 0x3A, 0x34, 0x48, 0x7C, 0xF1, 0x33, 0xEB
};
static const uint8_t UUID_SENNHEISER_G3[16] = {
    0xA2, 0x12, 0x9F, 0xF3, 0x08, 0x1B, 0x4C, 0x45,
    0x8A, 0xFE, 0x46, 0x9D, 0x9C, 0x48, 0x42, 0xEC
};
static const uint8_t UUID_ONEPLUS[16] = {
    0x00, 0x00, 0x07, 0x9A, 0xD1, 0x02, 0x11, 0xE1,
    0x9B, 0x23, 0x00, 0x02, 0x5B, 0x00, 0xA5, 0xA5
};
static const uint8_t UUID_GAIA_1107[16] = {
    0x00, 0x00, 0x11, 0x07, 0xD1, 0x02, 0x11, 0xE1,
    0x9B, 0x23, 0x00, 0x02, 0x5B, 0x00, 0xA5, 0xA5
};
static const uint8_t UUID_EDIFIER[16] = {
    0xED, 0xF0, 0x00, 0x00, 0xED, 0xFE, 0xDF, 0xED,
    0xFE, 0xDF, 0xED, 0xFE, 0xDF, 0xED, 0xFE, 0xDF
};
static const uint8_t UUID_XIAOMI_FD2D[16] = {
    0x00, 0x00, 0xFD, 0x2D, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB
};
static const uint8_t UUID_XIAOMI_SPP[16] = {
    0x00, 0x00, 0x11, 0x01, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0x85, 0x84, 0xD0, 0x18, 0x10
};
static const uint8_t UUID_BOSE_BMAP[16] = {
    0x00, 0x00, 0x00, 0x00, 0xDE, 0xCA, 0xFA, 0xDE,
    0xDE, 0xCA, 0xDE, 0xAF, 0xDE, 0xCA, 0xCA, 0xFF
};
static const uint8_t UUID_AIROHA_RACE[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF
};

bool m6_brand_is_bes_uuid128(const uint8_t uuid[16])
{
    return uuid && memcmp(uuid, UUID_BES_UPLOAD, 16) == 0;
}

enum m6_bt_driver_id m6_brand_match_uuid128(const uint8_t uuid[16],
                                            const char *peer_name,
                                            uint32_t *model_hint_out)
{
    if (!uuid)
        return M6_DRV_NONE;
    if (memcmp(uuid, UUID_SOUNDCORE_PFX, sizeof UUID_SOUNDCORE_PFX) == 0 &&
        (uuid[13] & 0xF0u) == 0x70u) {
        if (model_hint_out)
            *model_hint_out = ((uint32_t)uuid[14] << 8) | (uint32_t)uuid[15];
        return M6_DRV_SOUNDCORE;
    }
    if (memcmp(uuid, UUID_SONY_V2, 16) == 0) return M6_DRV_SONY_V2;
    if (memcmp(uuid, UUID_SONY_V1, 16) == 0) return M6_DRV_SONY_V1;
    if (memcmp(uuid, UUID_SAMSUNG_V2, 16) == 0) return M6_DRV_SAMSUNG;
    if (memcmp(uuid, UUID_SAMSUNG_LEGACY, 16) == 0) return M6_DRV_SAMSUNG;
    if (memcmp(uuid, UUID_NOTHING, 16) == 0) return M6_DRV_NOTHING;
    if (memcmp(uuid, UUID_SENNHEISER_G3, 16) == 0) return M6_DRV_SENNHEISER_G3;
    if (memcmp(uuid, UUID_ONEPLUS, 16) == 0) return M6_DRV_ONEPLUS;
    if (memcmp(uuid, UUID_EDIFIER, 16) == 0) return M6_DRV_EDIFIER;
    if (memcmp(uuid, UUID_XIAOMI_FD2D, 16) == 0 ||
        memcmp(uuid, UUID_XIAOMI_SPP, 16) == 0)
        return M6_DRV_XIAOMI;
    if (memcmp(uuid, UUID_GAIA_1107, 16) == 0) {
        if (ci_contains(peer_name, "OnePlus") || ci_contains(peer_name, "OPPO") ||
            ci_contains(peer_name, "Enco") || ci_contains(peer_name, "realme"))
            return M6_DRV_ONEPLUS;
        if (ci_contains(peer_name, "MOONDROP") || ci_contains(peer_name, "Space Travel") ||
            ci_contains(peer_name, "Robin") || ci_contains(peer_name, "Golden Ages"))
            return M6_DRV_MOONDROP;
        return M6_DRV_AUDIOTECHNICA;
    }
    if (memcmp(uuid, UUID_BOSE_BMAP, 16) == 0) {
        /* 00000000-deca-fade-... is a Qualcomm default shared by several brands: gate on name. */
        if (ci_contains(peer_name, "Bose") || ci_contains(peer_name, "QuietComfort") ||
            ci_contains(peer_name, "QC35") || ci_contains(peer_name, "QC45") ||
            ci_contains(peer_name, "NC 700"))
            return M6_DRV_BOSE;
        return M6_DRV_NONE;
    }
    if (memcmp(uuid, UUID_AIROHA_RACE, 16) == 0) {
        if (ci_contains(peer_name, "Technics") || ci_contains(peer_name, "EAH-AZ") ||
            ci_contains(peer_name, "EAH-A"))
            return M6_DRV_TECHNICS;
        return M6_DRV_NONE;
    }
    return M6_DRV_NONE;
}

enum m6_bt_driver_id m6_brand_match_spp_name(const char *name)
{
    if (!name || !name[0])
        return M6_DRV_NONE;
    if (ci_contains(name, "soundcore") || ci_contains(name, "Sleep A20") ||
        ci_contains(name, "Sleep A30") || ci_contains(name, "Liberty ") ||
        ci_contains(name, "Space A40") || ci_contains(name, "Space One") ||
        ci_contains(name, "Life Q") || ci_contains(name, "Life P") ||
        ci_contains(name, "AeroFit"))
        return M6_DRV_SOUNDCORE;
    if (ci_contains(name, "Galaxy Buds"))
        return M6_DRV_SAMSUNG;
    if (ci_contains(name, "Bose") || ci_contains(name, "QuietComfort") ||
        ci_contains(name, "QC35") || ci_contains(name, "QC45") ||
        ci_contains(name, "NC 700"))
        return M6_DRV_BOSE;
    if (ci_contains(name, "FreeBuds") || ci_contains(name, "FreeClip") ||
        ci_contains(name, "FreeLace") || ci_contains(name, "HUAWEI"))
        return M6_DRV_HUAWEI;
    if (ci_contains(name, "HONOR") || ci_contains(name, "Earbuds X") ||
        ci_contains(name, "Earbuds 3"))
        return M6_DRV_HONOR;
    if (ci_contains(name, "SOUNDPEATS"))
        return M6_DRV_SOUNDPEATS;
    if (ci_contains(name, "EarFun"))
        return M6_DRV_EARFUN;
    if (ci_contains(name, "Xiaomi") || ci_contains(name, "Redmi Buds") ||
        ci_contains(name, "POCO Pods") || ci_contains(name, "Mi Buds"))
        return M6_DRV_XIAOMI;
    if (ci_contains(name, "1MORE"))
        return M6_DRV_1MORE;
    if (ci_contains(name, "JBL "))
        return M6_DRV_JBL;
    if (ci_contains(name, "Technics") || ci_contains(name, "EAH-AZ") ||
        ci_contains(name, "EAH-A"))
        return M6_DRV_TECHNICS;
    if (ci_contains(name, "MOONDROP"))
        return M6_DRV_MOONDROP;
    if (ci_contains(name, "ATH-"))
        return M6_DRV_AUDIOTECHNICA;
    if (ci_contains(name, "Nothing Ear") || ci_contains(name, "Ear (") ||
        ci_contains(name, "CMF Buds"))
        return M6_DRV_NOTHING;
    if (ci_contains(name, "EDIFIER") || ci_contains(name, "NeoBuds") ||
        ci_contains(name, "W820NB") || ci_contains(name, "WH950NB"))
        return M6_DRV_EDIFIER;
    if (ci_contains(name, "OnePlus Buds") || ci_contains(name, "OPPO Enco") ||
        ci_contains(name, "realme Buds"))
        return M6_DRV_ONEPLUS;
    if (ci_contains(name, "MOMENTUM") || ci_contains(name, "ACCENTUM") ||
        ci_contains(name, "Sennheiser"))
        return M6_DRV_SENNHEISER_G3;
    return M6_DRV_NONE;
}

void m6_brand_reset(struct m6_bt_brand_state *bs)
{
    if (!bs)
        return;
    memset(bs, 0, sizeof *bs);
    bs->aap_adaptive_lvl = -1;
}

static struct m6_rfcomm_dlc *find_vendor_dlc(struct m6_bt_batt *b)
{
    for (int i = 0; i < M6_RFCOMM_MAX_DLCS; i++) {
        if (b->dlc[i].used && b->dlc[i].open &&
            (b->dlc[i].role == RFCOMM_ROLE_SOUNDCORE || b->dlc[i].role == RFCOMM_ROLE_VENDOR))
            return &b->dlc[i];
    }
    return NULL;
}

/* ============================================================================
 * Per-MAC Noise Control Preference Persistence (/usr/data/m6-bt-prefs.db, 0600)
 * Format: "XX:XX:XX:XX:XX:XX anc=<idx>\n"
 * ============================================================================ */

static void norm_mac_upper(const char *in, char out[18])
{
    size_t i = 0;
    for (; i < 17u && in && in[i]; i++)
        out[i] = (char)toupper((unsigned char)in[i]);
    out[i] = '\0';
}

bool m6_brand_prefs_load_anc(const char *path, const char *mac, int *anc_out)
{
    if (!path || !path[0] || !mac || strlen(mac) < 17u || !anc_out)
        return false;
    char want[18];
    norm_mac_upper(mac, want);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[128];
    bool found = false;
    while (fgets(line, sizeof line, f)) {
        char fmac[18];
        int v = -1;
        if (sscanf(line, "%17s anc=%d", fmac, &v) == 2 && v >= 0 && v <= 15) {
            char up[18];
            norm_mac_upper(fmac, up);
            if (strcmp(up, want) == 0) {
                *anc_out = v;
                found = true;
                break;
            }
        }
    }
    fclose(f);
    return found;
}

int m6_brand_prefs_save_anc(const char *path, const char *mac, int anc)
{
    if (!path || !path[0] || !mac || strlen(mac) < 17u || anc < 0 || anc > 15)
        return -1;
    char want[18];
    norm_mac_upper(mac, want);

    struct { char mac[18]; int anc; } entries[64];
    int n = 0;
    bool updated = false;

    FILE *in = fopen(path, "r");
    if (in) {
        char line[128];
        while (n < 64 && fgets(line, sizeof line, in)) {
            char fmac[18];
            int v = -1;
            if (sscanf(line, "%17s anc=%d", fmac, &v) == 2 && strlen(fmac) == 17u && v >= 0 && v <= 15) {
                char up[18];
                norm_mac_upper(fmac, up);
                if (strcmp(up, want) == 0) {
                    entries[n].anc = anc;
                    updated = true;
                } else {
                    entries[n].anc = v;
                }
                memcpy(entries[n].mac, up, 18u);
                n++;
            }
        }
        fclose(in);
    }
    if (!updated) {
        if (n >= 64) {
            memmove(&entries[0], &entries[1], 63u * sizeof entries[0]);
            n = 63;
        }
        memcpy(entries[n].mac, want, 18u);
        entries[n].anc = anc;
        n++;
    }

    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    (void)fchmod(fd, 0600);
    FILE *out = fdopen(fd, "w");
    if (!out) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    for (int i = 0; i < n; i++)
        fprintf(out, "%s anc=%d\n", entries[i].mac, entries[i].anc);
    bool ok = (fflush(out) == 0 && fsync(fileno(out)) == 0);
    if (fclose(out) != 0 || !ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int count_pipe_items(const char *s)
{
    if (!s || !s[0])
        return 0;
    int n = 1;
    for (const char *p = s; *p; p++)
        if (*p == '|') n++;
    return n;
}

static int brand_apply_anc(struct m6_bt_batt *b, int idx, bool save_pref, uint64_t now_ms);

void m6_brand_on_anc_reported(struct m6_bt_batt *b, uint64_t now_ms)
{
    if (!b || b->brand.anc_restored || !b->prefs_path[0] || !b->peer_mac[0] || !b->caps.anc_modes[0])
        return;
    b->brand.anc_restored = true;
    int saved = -1;
    if (!m6_brand_prefs_load_anc(b->prefs_path, b->peer_mac, &saved))
        return;
    int max_modes = count_pipe_items(b->caps.anc_modes);
    if (saved < 0 || saved >= max_modes || saved == b->caps.anc_cur)
        return;
    printf("BT-Prefs: restoring saved anc=%d for %s (device reported %d)\n",
           saved, b->peer_mac, b->caps.anc_cur);
    fflush(stdout);
    (void)brand_apply_anc(b, saved, false, now_ms);
}

/* ============================================================================
 * Driver 1: Anker Soundcore (General TWS/Headphones + Sleep A20 / A30 / 4)
 *   Outbound: [08 EE 00 00 00 cmd0 cmd1 total_lo total_hi body... sum8]
 *   Inbound:  [09 FF 00 00 01 cmd0 cmd1 total_lo total_hi body... sum8]
 * ============================================================================ */

static int sc_level_pct(uint8_t raw, bool scale_10)
{
    if (raw == 0xFFu) return -1;
    if (scale_10) {
        if (raw <= 9u) return ((int)raw + 1) * 10;
        if (raw == 10u) return 100;
        return -1;
    }
    if (raw == 0u) return 10;
    if (raw <= 5u) return (int)raw * 20;
    if (raw <= 9u) return ((int)raw + 1) * 10;
    if (raw == 10u) return 100;
    return -1;
}

static bool sc_is_fw(const uint8_t *p)
{
    if (p[0] == '#' && p[1] == '#' && p[2] == '#' && p[3] == '#' && p[4] == '#')
        return true;
    return isdigit(p[0]) && isdigit(p[1]) && p[2] == '.' &&
           isdigit(p[3]) && isdigit(p[4]);
}

#define M6_SC_TX_PACE_MS 180ULL

static int sc_send_raw(struct m6_bt_batt *b, uint8_t cmd0, uint8_t cmd1,
                       const uint8_t *body, size_t blen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || blen > 240u)
        return -1;
    uint8_t pkt[256];
    uint16_t total = (uint16_t)(10u + blen);
    pkt[0] = 0x08u; pkt[1] = 0xEEu; pkt[2] = 0x00u; pkt[3] = 0x00u; pkt[4] = 0x00u;
    pkt[5] = cmd0;  pkt[6] = cmd1;
    wr_le16(&pkt[7], total);
    if (blen && body)
        memcpy(&pkt[9], body, blen);
    uint8_t sum = 0;
    for (uint16_t i = 0; i < total - 1u; i++)
        sum = (uint8_t)(sum + pkt[i]);
    pkt[total - 1u] = sum;
    printf("Soundcore: tx cmd=%02x %02x len=%zu\n", (unsigned)cmd0, (unsigned)cmd1, blen);
    fflush(stdout);
    return m6_batt_rfcomm_send(b, d, pkt, total);
}

static int sc_send_paced(struct m6_bt_batt *b, uint8_t cmd0, uint8_t cmd1,
                         const uint8_t *body, size_t blen, uint64_t now_ms)
{
    if (!b || !find_vendor_dlc(b) || blen > 64u)
        return -1;
    struct m6_bt_brand_state *bs = &b->brand;
    uint64_t t = now_ms ? now_ms : (bs->sc_now_ms ? bs->sc_now_ms : m6_bt_now_ms());
    if (bs->sc_txq_count == 0u &&
        (bs->sc_last_tx_ms == 0ULL || t >= bs->sc_last_tx_ms + M6_SC_TX_PACE_MS)) {
        int rc = sc_send_raw(b, cmd0, cmd1, body, blen);
        if (rc == 0)
            bs->sc_last_tx_ms = t ? t : 1ULL;
        return rc;
    }
    if (bs->sc_txq_count >= M6_SC_TXQ_CAP)
        return -1;
    uint8_t tail = (uint8_t)((bs->sc_txq_head + bs->sc_txq_count) % M6_SC_TXQ_CAP);
    struct m6_sc_tx_item *it = &bs->sc_txq[tail];
    it->cmd0 = cmd0;
    it->cmd1 = cmd1;
    it->blen = (uint8_t)blen;
    if (blen && body)
        memcpy(it->body, body, blen);
    bs->sc_txq_count++;
    return 0;
}

int m6_brand_sc_send(struct m6_bt_batt *b, uint8_t cmd0, uint8_t cmd1,
                     const uint8_t *body, size_t blen)
{
    return sc_send_paced(b, cmd0, cmd1, body, blen, 0ULL);
}

/* Verified live on Soundcore Sleep A30 (D1301): command 13 05 accepts raw
 * bytes 0..65 (0x00..0x41, matching the 65 dB overnight sleep cap) and
 * silently rejects 66..100 with no ACK. Map UI 0..100% <-> raw 0..65 on A30
 * while keeping 0..100 on A20. */
#define M6_SC_A30_VOL_MAX 65

static int sc_sleep_vol_raw_to_pct(bool is_a30, uint8_t raw)
{
    if (!is_a30)
        return raw <= 100u ? (int)raw : 100;
    if (raw >= (uint8_t)M6_SC_A30_VOL_MAX)
        return 100;
    return ((int)raw * 100 + M6_SC_A30_VOL_MAX / 2) / M6_SC_A30_VOL_MAX;
}

static uint8_t sc_sleep_vol_pct_to_raw(bool is_a30, int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (!is_a30)
        return (uint8_t)pct;
    return (uint8_t)((pct * M6_SC_A30_VOL_MAX + 50) / 100);
}

/* Standard 8-band Soundcore EQ presets (120 = 0.0 dB, 10 units/dB) */
static const struct {
    const char *name;
    uint16_t id;
    uint8_t bands[8];
} SC_EQ_PRESETS[] = {
    { "Signature",    0x0000u, { 120, 120, 120, 120, 120, 120, 120, 120 } },
    { "Acoustic",     0x0001u, { 160, 130, 140, 140, 160, 160, 160, 140 } },
    { "Bass Booster", 0x0002u, { 160, 150, 135, 120, 120, 120, 120, 120 } },
    { "Bass Reducer", 0x0003u, {  80,  90, 105, 120, 120, 120, 120, 120 } },
    { "Classical",    0x0004u, { 150, 150, 100, 100, 120, 140, 150, 160 } },
    { "Electronic",   0x0007u, { 155, 145, 105, 120, 110, 145, 155, 155 } },
    { "Hip-Hop",      0x0009u, { 150, 160, 110, 110, 140, 110, 140, 150 } },
    { "Pop",          0x000Eu, { 110, 130, 150, 150, 140, 120, 110, 110 } },
    { "Rock",         0x0010u, { 150, 140, 110, 110, 130, 150, 160, 170 } },
    { "Treble Boost", 0x0013u, { 100, 100, 100, 110, 130, 150, 160, 180 } },
};
#define SC_EQ_PRESET_COUNT ((int)(sizeof(SC_EQ_PRESETS) / sizeof(SC_EQ_PRESETS[0])))

static void sc_sync_clock(struct m6_bt_batt *b)
{
    time_t now = time(NULL);
    if (now < 1700000000)
        return;
    struct tm lt;
    localtime_r(&now, &lt);
#if defined(__GLIBC__) || defined(__MUSL__) || defined(__linux__)
    long gmtoff_s = lt.tm_gmtoff;
#else
    long gmtoff_s = 0;
#endif
    int tz_half = (int)((gmtoff_s / 1800L) + 24L); /* (UTC offset hours + 12) * 2 */
    if (tz_half < 0) tz_half = 0;
    if (tz_half > 52) tz_half = 52;
    uint8_t body[10];
    wr_le32(&body[0], (uint32_t)now);
    body[4] = (uint8_t)tz_half;
    body[5] = 0xFFu; body[6] = 0xFFu; body[7] = 0xFFu; body[8] = 0xFFu;
    body[9] = (uint8_t)tz_half;
    m6_brand_sc_send(b, 0x01u, 0xA6u, body, sizeof body);
}

static void sc_init_caps_common(struct m6_bt_batt *b, bool is_a20, bool is_a30, bool is_s4)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_SOUNDCORE;
    snprintf(c->brand, sizeof c->brand, "Soundcore");
    if (is_a30) {
        snprintf(c->driver_id, sizeof c->driver_id, "soundcore_a30");
        snprintf(c->model, sizeof c->model, "Sleep A30");
    } else if (is_s4) {
        snprintf(c->driver_id, sizeof c->driver_id, "soundcore_s4");
        snprintf(c->model, sizeof c->model, "Sleep 4");
    } else if (is_a20) {
        snprintf(c->driver_id, sizeof c->driver_id, "soundcore_a20");
        snprintf(c->model, sizeof c->model, "Sleep A20");
    } else {
        snprintf(c->driver_id, sizeof c->driver_id, "soundcore");
        if (!c->model[0])
            snprintf(c->model, sizeof c->model, "%s",
                     b->peer_name[0] ? b->peer_name : "Soundcore");
    }

    if (is_a20 || is_a30 || is_s4) {
        c->sleep_supported = true;
        c->sleep_is_a30 = (is_a30 || is_s4);
        c->sleep_timer_max = (is_a30 || is_s4) ? 240u : 480u;
        if (c->sleep_timer_min == 0u)
            c->sleep_timer_min = 30u;
        c->alarm_max = is_s4 ? 7u : 5u;
        c->alarm_has_vol = (is_a30 || is_s4);
        c->alarm_has_snooze = (is_a30 || is_s4);
        snprintf(c->alarm_tunes, sizeof c->alarm_tunes, "%s",
                 (is_a30 || is_s4) ? "Nature|Glow|Rhythm|Bloom"
                                   : "Serenity|Spring Rain|Explore|Puppy");
        c->upload_supported = true;
        if (is_a30 || is_s4) {
            snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling");
            if (c->anc_cur < 0) c->anc_cur = 0;
        }
        if (is_a20) {
            snprintf(c->eq_presets, sizeof c->eq_presets,
                     "Signature|Acoustic|Bass Booster|Bass Reducer|Classical|Electronic|Hip-Hop|Pop|Rock|Treble Boost");
        }
        m6_bt_caps_add_action(c, "find_l", "Ring left earbud");
        m6_bt_caps_add_action(c, "find_r", "Ring right earbud");
        m6_bt_caps_add_action(c, "find_stop", "Stop ringing");
    } else {
        snprintf(c->anc_modes, sizeof c->anc_modes, "Noise cancelling|Transparency|Normal");
        snprintf(c->eq_presets, sizeof c->eq_presets,
                 "Signature|Acoustic|Bass Booster|Bass Reducer|Classical|Electronic|Hip-Hop|Pop|Rock|Treble Boost");
        m6_bt_caps_set_switch(c, "game", "Game mode", false);
        m6_bt_caps_set_switch(c, "wear", "In-ear detection", false);
        m6_bt_caps_set_switch(c, "multipoint", "Dual connection", false);
        m6_bt_caps_set_switch(c, "touch_lock", "Lock touch controls", false);
        m6_bt_caps_set_switch(c, "touch_tone", "Touch tone", true);
        m6_bt_caps_add_action(c, "find_l", "Ring left earbud");
        m6_bt_caps_add_action(c, "find_r", "Ring right earbud");
        m6_bt_caps_add_action(c, "find_stop", "Stop ringing");
    }
}

static void sc_parse_sleep_slots(struct m6_bt_batt *b, const uint8_t *recs,
                                 uint8_t cnt, size_t avail,
                                 bool has_tail, uint8_t tail_slot, uint8_t tail_play,
                                 const char *src)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    c->sleep_slot_count = cnt;
    bs->sc_slot_n = 0;
    c->sleep_slots[0] = '\0';
    size_t spos = 0;
    int builtin_idx = 0;
    int custom_idx = 0;

    for (uint8_t k = 0; k < cnt && k < 8u && (size_t)k * 10u + 10u <= avail; k++) {
        const uint8_t *r = recs + (size_t)k * 10u;
        uint8_t slot_id = r[0];
        const uint8_t *sid = r + 1u;
        uint8_t kind = r[9];
        bool non_zero_id = false;
        for (int j = 0; j < 8; j++)
            if (sid[j] != 0u) { non_zero_id = true; break; }
        printf("Soundcore: %s slot[%u]=%u id=%02x%02x%02x%02x%02x%02x%02x%02x kind=%u\n",
               src, (unsigned)k, (unsigned)slot_id,
               (unsigned)sid[0], (unsigned)sid[1], (unsigned)sid[2], (unsigned)sid[3],
               (unsigned)sid[4], (unsigned)sid[5], (unsigned)sid[6], (unsigned)sid[7],
               (unsigned)kind);
        if (!non_zero_id && kind == 0u)
            continue; /* empty slot */
        if (bs->sc_slot_n < 8u)
            bs->sc_slots[bs->sc_slot_n++] = slot_id;
        char lbl[24];
        if (non_zero_id && sid[4] == 'A' && sid[5] == 'B' && sid[6] == 'A' && sid[7] == 'G') {
            snprintf(lbl, sizeof lbl, "Noise Wall");
        } else if (kind == 4u || slot_id >= 2u) {
            builtin_idx++;
            snprintf(lbl, sizeof lbl, "Built-in %d", builtin_idx);
        } else {
            custom_idx++;
            snprintf(lbl, sizeof lbl, custom_idx == 1 ? "Custom" : "Custom %d", custom_idx);
        }
        int w = snprintf(c->sleep_slots + spos, sizeof(c->sleep_slots) - spos,
                         "%s%u:%s", spos ? "|" : "", (unsigned)slot_id, lbl);
        if (w > 0 && (size_t)w < sizeof(c->sleep_slots) - spos)
            spos += (size_t)w;
    }

    if (has_tail) {
        c->sleep_slot = tail_slot;
        c->sleep_playing = (tail_play != 0u);
    }
    if (bs->sc_slot_n > 0u) {
        bool valid_active = false;
        for (uint8_t k = 0; k < bs->sc_slot_n; k++) {
            if (bs->sc_slots[k] == c->sleep_slot) { valid_active = true; break; }
        }
        if (!valid_active)
            c->sleep_slot = bs->sc_slots[0];
    }
    printf("Soundcore: %s cnt=%u playable=%u active_slot=%u playing=%d slots='%s'\n",
           src, (unsigned)cnt, (unsigned)bs->sc_slot_n,
           (unsigned)c->sleep_slot, (int)c->sleep_playing, c->sleep_slots);
    fflush(stdout);
}

static void sc_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_brand_state *bs = &b->brand;
    bs->sc_is_sleep_a20 = (b->sc_model_hint == 0x6611u) || ci_contains(b->peer_name, "Sleep A20");
    bs->sc_is_sleep_a30 = (b->sc_model_hint == 0x1301u) || ci_contains(b->peer_name, "Sleep A30");
    bs->sc_is_sleep_4   = (b->sc_model_hint == 0x1302u || b->sc_model_hint == 0x1303u) ||
                          ci_contains(b->peer_name, "Sleep 4");
    printf("Soundcore: DLC open (model=0x%04x sleep=%d/%d/%d), requesting state\n",
           (unsigned)b->sc_model_hint, (int)bs->sc_is_sleep_a20,
           (int)bs->sc_is_sleep_a30, (int)bs->sc_is_sleep_4);
    fflush(stdout);
    m6_brand_sc_send(b, 0x01u, 0x01u, NULL, 0u);
    if (bs->sc_is_sleep_a20 || bs->sc_is_sleep_a30 || bs->sc_is_sleep_4) {
        sc_init_caps_common(b, bs->sc_is_sleep_a20, bs->sc_is_sleep_a30, bs->sc_is_sleep_4);
        m6_brand_sc_send(b, 0x14u, 0x01u, NULL, 0u); /* Alarm list */
        m6_brand_sc_send(b, 0x15u, 0x03u, NULL, 0u); /* Auto-stop timer */
        m6_brand_sc_send(b, 0x13u, 0x01u, NULL, 0u); /* Local sounds */
    }
    caps_notify(b);
}

static void sc_handle_pkt(struct m6_bt_batt *b, uint8_t cmd0, uint8_t cmd1,
                          const uint8_t *body, size_t blen)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;

    if (cmd0 == 0x01u && cmd1 == 0x01u) {
        bs->sc_state_seen = true;
        bool is_dual_lvl = (blen >= 14u && sc_is_fw(body + 4) && sc_is_fw(body + 9));
        bool is_dual_chg = (!is_dual_lvl && blen >= 16u && sc_is_fw(body + 6) && sc_is_fw(body + 11));

        bool is_a20 = bs->sc_is_sleep_a20 || (blen >= 18u && memcmp(body + 14, "6611", 4) == 0);
        bool is_a30 = bs->sc_is_sleep_a30 || (blen >= 18u && memcmp(body + 14, "1301", 4) == 0);
        bool is_s4  = bs->sc_is_sleep_4   || (blen >= 18u && (memcmp(body + 14, "1302", 4) == 0 ||
                                                              memcmp(body + 14, "1303", 4) == 0));
        bool newly_sleep = (is_a20 || is_a30 || is_s4) && !c->sleep_supported;
        bs->sc_is_sleep_a20 = is_a20;
        bs->sc_is_sleep_a30 = is_a30;
        bs->sc_is_sleep_4 = is_s4;
        sc_init_caps_common(b, is_a20, is_a30, is_s4);

        if (is_dual_lvl) {
            if (body[4] != '#')
                snprintf(c->fw, sizeof c->fw, "%.5s", (const char *)(body + 4));
            else if (body[9] != '#')
                snprintf(c->fw, sizeof c->fw, "%.5s", (const char *)(body + 9));

            b->sc_scale_10 = is_a20 || is_a30 || is_s4 ||
                             (body[2] > 5u && body[2] <= 10u) ||
                             (body[3] > 5u && body[3] <= 10u);
            int l = (body[2] == 0xFFu) ? -2 : sc_level_pct(body[2], b->sc_scale_10);
            int r = (body[3] == 0xFFu) ? -2 : sc_level_pct(body[3], b->sc_scale_10);
            int box = -1;
            if (is_a20 && blen > 126u)
                box = sc_level_pct(body[126], true);
            else if (is_a30 && blen > 139u)
                box = sc_level_pct(body[139], true);
            batt_set_tws(b, "Soundcore", l, r, box, -1, -1, -1);

            bs->sc_tws_host = body[0];
            bs->sc_tws_both = (body[1] != 0);
            if (body[1] <= 1u)
                bs->sc_tws_known = true;

            if (is_a20) {
                if (blen > 65u) c->sleep_mode = body[65] ? 1u : 0u;
                if (blen > 66u) c->sleep_default = body[66] ? 1u : 0u;
                if (blen > 70u) {
                    c->sleep_timer_on = (body[67] == 1u);
                    c->sleep_timer_min = rd_le16(body + 68);
                    bs->sc_timer_flag = body[70];
                    c->sleep_post_action = body[70] ? 1u : 0u;
                }
                if (blen > 75u) m6_bt_caps_set_switch(c, "touch_tone", "Touch tone", body[75] != 0);
                if (blen > 76u) m6_bt_caps_set_switch(c, "low_batt", "Low battery tone", body[76] != 0);
                if (blen > 78u && body[78] <= 100u) c->sleep_vol = (int)body[78];
                if (blen > 81u) {
                    c->sleep_slot = body[79];
                    c->sleep_playing = (body[80] != 0);
                    c->sleep_slot_count = body[81];
                }
                if (blen > 124u) m6_bt_caps_set_switch(c, "auto_off_tone", "Auto power-off tone", body[124] != 0);
                if (blen > 125u) m6_bt_caps_set_switch(c, "mode_tone", "Mode switch tone", body[125] != 0);
                if (blen > 31u) {
                    uint16_t eqid = rd_le16(body + 30);
                    for (int k = 0; k < SC_EQ_PRESET_COUNT; k++)
                        if (SC_EQ_PRESETS[k].id == eqid) c->eq_cur = k;
                }
            } else if (is_a30) {
                /* Verified Sleep A30 (D1301) 01 01 body offsets */
                if (blen > 65u) c->sleep_mode = body[65] ? 1u : 0u;
                if (blen > 66u) c->sleep_default = body[66] ? 1u : 0u;
                if (blen > 69u) m6_bt_caps_set_switch(c, "low_batt", "Low battery tone", body[69] != 0);
                if (blen > 71u && body[71] <= 100u)
                    c->sleep_vol = sc_sleep_vol_raw_to_pct(true, body[71]);
                if (blen > 75u && body[74] > 0u && body[74] <= 8u &&
                    75u + (size_t)body[74] * 10u <= blen) {
                    sc_parse_sleep_slots(b, body + 75u, body[74], blen - 75u,
                                         true, body[72], body[73], "01 01");
                }
                if (blen > 137u) m6_bt_caps_set_switch(c, "auto_off_tone", "Auto power-off tone", body[137] != 0);
                if (blen > 138u) m6_bt_caps_set_switch(c, "mode_tone", "Mode switch tone", body[138] != 0);
                if (blen > 140u) c->anc_cur = body[140] ? 1 : 0;
                if (blen > 141u) m6_bt_caps_set_switch(c, "calls_bt", "Calls in Bluetooth mode", body[141] != 0);
                if (blen > 144u) c->sleep_post_action = body[144] ? 1u : 0u;
                if (blen > 146u) m6_bt_caps_set_switch(c, "touch_lock", "Disable tap controls", body[146] != 0);
                if (blen > 147u) m6_bt_caps_set_switch(c, "anc_tone", "ANC prompt tone", body[147] != 0);
                if (blen > 148u) c->sleep_auto_switch = (body[148] != 0);
            }
            if (newly_sleep) {
                m6_brand_sc_send(b, 0x14u, 0x01u, NULL, 0u);
                m6_brand_sc_send(b, 0x15u, 0x03u, NULL, 0u);
                m6_brand_sc_send(b, 0x13u, 0x01u, NULL, 0u);
            }
            printf("Soundcore: state (%s) L=%d%% R=%d%% Box=%d%% tws=%u/%u mode=%u anc=%d sleep_vol=%d\n",
                   c->model, b->info.left, b->info.right, b->info.box,
                   (unsigned)body[0], (unsigned)body[1],
                   (unsigned)c->sleep_mode, c->anc_cur, c->sleep_vol);
            fflush(stdout);
            if (is_a30 && blen > 140u)
                m6_brand_on_anc_reported(b, bs->sc_now_ms ? bs->sc_now_ms : m6_bt_now_ms());
        } else if (is_dual_chg) {
            if (body[6] != '#')
                snprintf(c->fw, sizeof c->fw, "%.5s", (const char *)(body + 6));
            b->sc_scale_10 = (body[2] > 5u && body[2] <= 10u) ||
                             (body[3] > 5u && body[3] <= 10u);
            batt_set_tws(b, "Soundcore",
                         sc_level_pct(body[2], b->sc_scale_10),
                         sc_level_pct(body[3], b->sc_scale_10),
                         -1, body[4] == 1u, body[5] == 1u, -1);
            if (blen > 33u) {
                uint16_t eqid = rd_le16(body + 32);
                for (int k = 0; k < SC_EQ_PRESET_COUNT; k++)
                    if (SC_EQ_PRESETS[k].id == eqid) c->eq_cur = k;
            }
        } else if (blen >= 2u && body[0] <= 10u && body[1] <= 1u) {
            batt_set_single(b, "Soundcore",
                            sc_level_pct(body[0], body[0] > 5u),
                            body[1] == 1u);
        }
    } else if (cmd0 == 0x01u && cmd1 == 0x02u && blen >= 2u) {
        /* Async TWS status update: [host_device(0=L,1=R), both_connected(0/1)] */
        bs->sc_tws_known = true;
        bs->sc_tws_host = body[0];
        bs->sc_tws_both = (body[1] != 0);
        printf("Soundcore: TWS update host=%u(%s) both=%u\n",
               (unsigned)body[0], body[0] ? "R" : "L", (unsigned)body[1]);
        fflush(stdout);
        if (!bs->sc_tws_both) {
            if (body[0] == 1u)
                batt_set_tws(b, "Soundcore", -2, -1, -1, 0, -1, -1);
            else if (body[0] == 0u)
                batt_set_tws(b, "Soundcore", -1, -2, -1, -1, 0, -1);
        }
        m6_brand_sc_send(b, 0x01u, 0x01u, NULL, 0u);
    } else if (cmd0 == 0x01u && cmd1 == 0x03u) {
        if (blen >= 2u) {
            batt_set_tws(b, "Soundcore",
                         body[0] == 0xFFu ? -2 : sc_level_pct(body[0], b->sc_scale_10),
                         body[1] == 0xFFu ? -2 : sc_level_pct(body[1], b->sc_scale_10),
                         -1, -1, -1, -1);
        } else if (blen == 1u) {
            batt_set_single(b, "Soundcore", sc_level_pct(body[0], b->sc_scale_10), -1);
        }
    } else if (cmd0 == 0x01u && cmd1 == 0x04u) {
        if (blen >= 2u)
            batt_set_tws(b, "Soundcore", -1, -1, -1, body[0] == 1u, body[1] == 1u, -1);
        else if (blen == 1u)
            batt_set_single(b, "Soundcore", -1, body[0] == 1u);
    } else if (cmd0 == 0x01u && cmd1 == 0x14u && blen >= 1u) {
        /* Listening mode change notification (0=Bluetooth, 1=Sleep/Local) */
        if (body[0] <= 1u) {
            c->sleep_mode = body[0] ? 1u : 0u;
            if (c->sleep_mode == 0u)
                c->sleep_playing = false;
        }
        printf("Soundcore: listening mode notify=%u\n", (unsigned)body[0]);
        fflush(stdout);
    } else if (cmd0 == 0x06u && cmd1 == 0x01u && blen >= 1u) {
        size_t keep = blen < sizeof(bs->sc_anc_raw) ? blen : sizeof(bs->sc_anc_raw);
        memcpy(bs->sc_anc_raw, body, keep);
        bs->sc_anc_raw_len = (uint8_t)keep;
        if (body[0] <= 2u && !c->sleep_supported) {
            c->anc_cur = (int)body[0];
            m6_brand_on_anc_reported(b, bs->sc_now_ms ? bs->sc_now_ms : m6_bt_now_ms());
        }
    } else if (cmd0 == 0x06u && (cmd1 == 0x87u || cmd1 == 0x07u) && blen >= 1u && c->sleep_is_a30) {
        c->anc_cur = body[0] ? 1 : 0;
        printf("Soundcore: A30 ANC=%d\n", c->anc_cur);
        fflush(stdout);
        m6_brand_on_anc_reported(b, bs->sc_now_ms ? bs->sc_now_ms : m6_bt_now_ms());
    } else if (cmd0 == 0x01u && cmd1 == 0xA9u && blen >= 1u) {
        c->sleep_mode = body[0] ? 1u : 0u;
    } else if (cmd0 == 0x10u && cmd1 == 0x95u && blen >= 1u) {
        c->sleep_default = body[0] ? 1u : 0u;
    } else if (cmd0 == 0x13u && cmd1 == 0x01u && blen >= 1u) {
        uint8_t cnt = body[0];
        size_t tail_off = 1u + (size_t)cnt * 10u;
        bool has_tail = (tail_off + 2u <= blen);
        sc_parse_sleep_slots(b, body + 1u, cnt, blen - 1u,
                             has_tail,
                             has_tail ? body[tail_off] : 0u,
                             has_tail ? body[tail_off + 1u] : 0u,
                             "13 01");
    } else if (cmd0 == 0x13u && cmd1 == 0x03u) {
        /* Live local playback + volume notification:
         *  - Sleep mode (11 B): [slot(1), sound_id(8), playing(1), raw_vol(1)]
         *  - BT mode    (12 B): [0x00, 0x00*9, playing(1), raw_vol(1)]
         * Tail bytes [blen-2]=playing, [blen-1]=raw_vol in both layouts. */
        if (blen >= 3u) {
            uint8_t raw_play = body[blen - 2u];
            uint8_t raw_vol  = body[blen - 1u];
            if (raw_play <= 1u)
                c->sleep_playing = (raw_play != 0u);
            if (raw_vol <= 100u)
                c->sleep_vol = sc_sleep_vol_raw_to_pct(c->sleep_is_a30, raw_vol);
            if (blen == 11u) {
                bool has_id = false;
                for (size_t k = 1u; k <= 8u; k++)
                    if (body[k] != 0u) { has_id = true; break; }
                if (has_id)
                    c->sleep_slot = body[0];
            }
        }
        printf("Soundcore: rx 13 03 len=%zu slot=%u playing=%d vol=%d%% hex=",
               blen, (unsigned)c->sleep_slot, (int)c->sleep_playing, c->sleep_vol);
        for (size_t k = 0; k < blen && k < 16u; k++)
            printf("%02x ", (unsigned)body[k]);
        printf("\n");
        fflush(stdout);
    } else if (cmd0 == 0x13u && cmd1 == 0x05u && blen >= 1u && body[0] <= 100u) {
        c->sleep_vol = sc_sleep_vol_raw_to_pct(c->sleep_is_a30, body[0]);
    } else if (cmd0 == 0x14u && cmd1 == 0x01u) {
        /* Alarm list: 7-byte records on A20, 8-byte records on A30/Sleep 4 */
        size_t rec_sz = c->alarm_has_snooze ? 8u : 7u;
        if (blen > 0u && (blen % rec_sz) != 0u) {
            if ((blen % 8u) == 0u) rec_sz = 8u;
            else if ((blen % 7u) == 0u) rec_sz = 7u;
        }
        memset(c->alarms, 0, sizeof c->alarms);
        for (size_t off = 0; off + rec_sz <= blen; off += rec_sz) {
            uint8_t id = body[off];
            if (id >= M6_BT_MAX_ALARMS)
                continue;
            c->alarms[id].present = true;
            c->alarms[id].id = id;
            c->alarms[id].enabled = (body[off + 1u] != 0);
            c->alarms[id].minutes = (uint16_t)(rd_le16(body + off + 2u) % 1440u);
            c->alarms[id].days_mask = body[off + 4u];
            c->alarms[id].tune = body[off + 5u];
            c->alarms[id].volume = (body[off + 6u] <= 100u) ? body[off + 6u] : 50u;
            c->alarms[id].snooze_min = (rec_sz >= 8u) ? body[off + 7u] : 0u;
        }
        printf("Soundcore: parsed alarms (bytes=%zu rec=%zu)\n", blen, rec_sz);
        fflush(stdout);
    } else if (cmd0 == 0x15u && cmd1 == 0x03u && blen >= 4u) {
        /* Auto-stop timer reply: [on, min_lo, min_hi, switch_flag [, left_s_le32]] */
        c->sleep_timer_on = (body[0] == 1u);
        c->sleep_timer_min = rd_le16(body + 1u);
        bs->sc_timer_flag = body[3];
        c->sleep_post_action = body[3] ? 1u : 0u;
        if (blen >= 8u)
            c->sleep_timer_left_s = rd_le32(body + 4u);
        else
            c->sleep_timer_left_s = c->sleep_timer_on ? (uint32_t)c->sleep_timer_min * 60u : 0u;
    } else if (cmd0 == 0x15u && cmd1 == 0x8Fu && blen >= 1u) {
        c->sleep_auto_switch = (body[0] != 0);
    } else if (cmd0 != 0x01u || cmd1 != 0x01u) {
        printf("Soundcore: rx cmd=%02x %02x len=%zu\n", (unsigned)cmd0, (unsigned)cmd1, blen);
        fflush(stdout);
    }
    caps_notify(b);
}

static void sc_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) {
            bs->rx_buf[bs->rx_len++] = data[i];
        } else {
            memmove(bs->rx_buf, bs->rx_buf + 1, sizeof(bs->rx_buf) - 1u);
            bs->rx_buf[sizeof(bs->rx_buf) - 1u] = data[i];
        }
        for (;;) {
            size_t drop = 0;
            while (drop < bs->rx_len) {
                if (bs->rx_buf[drop] == 0x09u &&
                    (drop + 1u >= bs->rx_len || bs->rx_buf[drop + 1u] == 0xFFu))
                    break;
                drop++;
            }
            if (drop > 0) {
                memmove(bs->rx_buf, bs->rx_buf + drop, bs->rx_len - drop);
                bs->rx_len -= drop;
            }
            if (bs->rx_len < 9u)
                break;
            if (bs->rx_buf[0] != 0x09u || bs->rx_buf[1] != 0xFFu ||
                bs->rx_buf[2] != 0x00u || bs->rx_buf[3] != 0x00u || bs->rx_buf[4] != 0x01u) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            uint16_t total = rd_le16(&bs->rx_buf[7]);
            if (total < 10u || total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total)
                break;
            uint8_t sum = 0;
            for (uint16_t k = 0; k < total - 1u; k++)
                sum = (uint8_t)(sum + bs->rx_buf[k]);
            if (sum != bs->rx_buf[total - 1u]) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            sc_handle_pkt(b, bs->rx_buf[5], bs->rx_buf[6],
                          &bs->rx_buf[9], (size_t)(total - 10u));
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 2: Sony MDR v1 / v2 (RFCOMM 96CC203E-... & 956C7B26-...)
 *   Frame: 3E [type] [seq] [len_be32] [payload] [sum8] 3C (3C/3D/3E escaped)
 *   Stop-and-wait ARQ: only 1 data frame in flight until ACK (0x01, seq^1).
 * ============================================================================ */

static const uint8_t SONY_EQ_IDS[9] = {
    0x00u, /* Off */
    0x10u, /* Bright */
    0x11u, /* Excited */
    0x12u, /* Mellow */
    0x13u, /* Relaxed */
    0x14u, /* Vocal */
    0x15u, /* Treble Boost */
    0x16u, /* Bass Boost */
    0x17u, /* Speech */
};

static int sony_send_raw_frame(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                               uint8_t dtype, uint8_t seq,
                               const uint8_t *pay, size_t plen)
{
    uint8_t raw[320];
    if (6u + plen + 1u > sizeof raw)
        return -1;
    raw[0] = dtype;
    raw[1] = seq;
    wr_be32(&raw[2], (uint32_t)plen);
    if (plen && pay)
        memcpy(&raw[6], pay, plen);
    uint8_t sum = 0;
    for (size_t i = 0; i < 6u + plen; i++)
        sum = (uint8_t)(sum + raw[i]);
    raw[6u + plen] = sum;

    uint8_t esc[660];
    size_t pos = 0;
    esc[pos++] = 0x3Eu;
    for (size_t i = 0; i < 7u + plen; i++) {
        uint8_t v = raw[i];
        if (v == 0x3Cu || v == 0x3Du || v == 0x3Eu) {
            esc[pos++] = 0x3Du;
            esc[pos++] = (uint8_t)(v & 0xEFu);
        } else {
            esc[pos++] = v;
        }
    }
    esc[pos++] = 0x3Cu;
    return m6_batt_rfcomm_send(b, d, esc, pos);
}

static void sony_tx_pump(struct m6_bt_batt *b, uint64_t now_ms)
{
    struct m6_bt_brand_state *bs = &b->brand;
    if (bs->sony_tx_inflight || bs->sony_txq_count == 0u)
        return;
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d)
        return;
    struct m6_sony_tx_item it = bs->sony_txq[bs->sony_txq_head];
    bs->sony_txq_head = (uint8_t)((bs->sony_txq_head + 1u) % M6_SONY_TXQ_CAP);
    bs->sony_txq_count--;

    bs->sony_tx_cur = it;
    if (sony_send_raw_frame(b, d, it.dtype, bs->tx_seq, it.pay, it.plen) == 0) {
        bs->sony_tx_inflight = true;
        bs->sony_tx_retries = 0u;
        bs->sony_tx_sent_ms = now_ms ? now_ms : 1ULL;
        printf("Sony: TX dtype=0x%02X cmd=0x%02X typ=0x%02X len=%u seq=%u\n",
               (unsigned)it.dtype,
               (unsigned)(it.plen >= 1u ? it.pay[0] : 0u),
               (unsigned)(it.plen >= 2u ? it.pay[1] : 0u),
               (unsigned)it.plen,
               (unsigned)bs->tx_seq);
        fflush(stdout);
    } else {
        bs->sony_tx_inflight = false;
    }
}

static int sony_send_cmd_at(struct m6_bt_batt *b, uint8_t dtype,
                            const uint8_t *pay, size_t plen, uint64_t now_ms)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > sizeof b->brand.sony_tx_cur.pay)
        return -1;
    struct m6_bt_brand_state *bs = &b->brand;

    /* Coalesce queued (not-yet-inflight) NCASM_SET_PARAM (0x68) or EQEBB_SET_PARAM (0x58)
     * so rapid slider drags never queue stale intermediate values. */
    if (plen >= 1u && (pay[0] == 0x68u || pay[0] == 0x58u)) {
        for (uint8_t k = 0; k < bs->sony_txq_count; k++) {
            uint8_t slot = (uint8_t)((bs->sony_txq_head + bs->sony_txq_count - 1u - k) % M6_SONY_TXQ_CAP);
            struct m6_sony_tx_item *it = &bs->sony_txq[slot];
            if (it->dtype == dtype && it->plen >= 1u && it->pay[0] == pay[0]) {
                it->plen = (uint8_t)plen;
                if (plen && pay) memcpy(it->pay, pay, plen);
                sony_tx_pump(b, now_ms ? now_ms : m6_bt_now_ms());
                return 0;
            }
        }
    }

    if (bs->sony_txq_count >= M6_SONY_TXQ_CAP) {
        /* Drop oldest queued entry so newest user action always wins. */
        bs->sony_txq_head = (uint8_t)((bs->sony_txq_head + 1u) % M6_SONY_TXQ_CAP);
        bs->sony_txq_count--;
    }
    uint8_t tail = (uint8_t)((bs->sony_txq_head + bs->sony_txq_count) % M6_SONY_TXQ_CAP);
    bs->sony_txq[tail].dtype = dtype;
    bs->sony_txq[tail].plen = (uint8_t)plen;
    if (plen && pay) memcpy(bs->sony_txq[tail].pay, pay, plen);
    bs->sony_txq_count++;

    sony_tx_pump(b, now_ms ? now_ms : m6_bt_now_ms());
    return 0;
}

static int sony_send_cmd(struct m6_bt_batt *b, uint8_t dtype, const uint8_t *pay, size_t plen)
{
    return sony_send_cmd_at(b, dtype, pay, plen, m6_bt_now_ms());
}

static void sony_on_open(struct m6_bt_batt *b, bool is_v2)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    bs->sony_ncasm_type = is_v2 ? 0x17u : 0x02u;
    bs->sony_eq_type = 0x00u;
    bs->sony_ambient_lvl = 12u;
    bs->sony_ambient_lvl_set = false;
    bs->sony_has_support = false;
    bs->sony_has_dsee = false;
    bs->sony_has_stc = false;
    bs->sony_has_wear = false;
    bs->sony_txq_head = 0u;
    bs->sony_txq_count = 0u;
    bs->sony_tx_inflight = false;
    bs->sony_tx_retries = 0u;
    bs->sony_tx_sent_ms = 0ULL;

    c->valid = true;
    c->driver = is_v2 ? M6_DRV_SONY_V2 : M6_DRV_SONY_V1;
    snprintf(c->driver_id, sizeof c->driver_id, "%s", is_v2 ? "sony_v2" : "sony_v1");
    snprintf(c->brand, sizeof c->brand, "Sony");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Sony MDR");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Noise cancelling|Ambient sound");
    snprintf(c->anc_level_label, sizeof c->anc_level_label, "Ambient level");
    c->anc_level_min = is_v2 ? 1 : 0;
    c->anc_level_max = 20;
    snprintf(c->eq_presets, sizeof c->eq_presets,
             "Off|Bright|Excited|Mellow|Relaxed|Vocal|Treble Boost|Bass Boost|Speech");
    m6_bt_caps_set_switch(c, "voice_focus", "Focus on voice", false);
    m6_bt_caps_set_switch(c, "dsee", is_v2 ? "DSEE Extreme" : "DSEE upscaling", false);
    caps_notify(b);

    uint8_t proto_req[2] = { 0x00u, 0x00u };
    sony_send_cmd(b, 0x0Cu, proto_req, 2u);
    uint8_t fw_req[2] = { 0x04u, 0x02u };
    sony_send_cmd(b, 0x0Cu, fw_req, 2u);
    uint8_t sup_req[2] = { 0x06u, 0x00u };
    sony_send_cmd(b, 0x0Cu, sup_req, 2u);
    if (!is_v2) {
        uint8_t b0[2] = { 0x10u, 0x00u };
        uint8_t b1[2] = { 0x10u, 0x01u };
        uint8_t b2[2] = { 0x10u, 0x02u };
        sony_send_cmd(b, 0x0Cu, b0, 2u);
        sony_send_cmd(b, 0x0Cu, b1, 2u);
        sony_send_cmd(b, 0x0Cu, b2, 2u);
        uint8_t nc_req[2] = { 0x66u, 0x02u };
        sony_send_cmd(b, 0x0Cu, nc_req, 2u);
        uint8_t eq_req[2] = { 0x56u, 0x00u };
        sony_send_cmd(b, 0x0Cu, eq_req, 2u);
    }
}

static void sony_handle_support_t1(struct m6_bt_batt *b, const uint8_t *p, size_t n)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    if (n < 3u)
        return;
    uint8_t cnt = p[2];
    bool has_ft[256];
    memset(has_ft, 0, sizeof has_ft);
    for (uint8_t i = 0; i < cnt; i++) {
        size_t off = 3u + (size_t)i * 2u;
        if (off + 1u >= n)
            break;
        has_ft[p[off]] = true;
    }

    if      (has_ft[0x6Du]) bs->sony_ncasm_type = 0x19u;
    else if (has_ft[0x6Bu]) bs->sony_ncasm_type = 0x17u;
    else if (has_ft[0x6Cu]) bs->sony_ncasm_type = 0x18u;
    else if (has_ft[0x6Au]) bs->sony_ncasm_type = 0x16u;
    else if (has_ft[0x68u]) bs->sony_ncasm_type = 0x15u;
    else if (has_ft[0x65u]) bs->sony_ncasm_type = 0x14u;
    else if (has_ft[0x64u]) bs->sony_ncasm_type = 0x13u;
    else if (has_ft[0x67u]) bs->sony_ncasm_type = 0x22u;
    else if (has_ft[0x63u]) bs->sony_ncasm_type = 0x12u;
    else if (has_ft[0x62u]) bs->sony_ncasm_type = 0x11u;

    if (bs->sony_ncasm_type == 0x22u) {
        snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Ambient sound");
    } else if (bs->sony_ncasm_type == 0x11u || bs->sony_ncasm_type == 0x12u) {
        snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling");
        c->anc_level_label[0] = '\0';
        c->anc_level_min = 0;
        c->anc_level_max = 0;
    } else {
        snprintf(c->anc_modes, sizeof c->anc_modes, "Noise cancelling|Ambient sound");
    }

    if      (has_ft[0x50u]) bs->sony_eq_type = 0x00u;
    else if (has_ft[0x52u]) bs->sony_eq_type = 0x02u;
    else if (has_ft[0x53u]) bs->sony_eq_type = 0x03u;
    else if (has_ft[0x57u]) bs->sony_eq_type = 0x04u;

    uint8_t batt_single = has_ft[0x28u] ? 0x08u : (has_ft[0x20u] ? 0x00u : 0xFFu);
    uint8_t batt_lr     = has_ft[0x29u] ? 0x09u : (has_ft[0x21u] ? 0x01u : 0xFFu);
    uint8_t batt_cradle = has_ft[0x2Au] ? 0x0Au : (has_ft[0x22u] ? 0x02u : 0xFFu);

    bs->sony_has_dsee = has_ft[0xE2u] || has_ft[0xEDu];
    bs->sony_has_stc  = has_ft[0xFCu];
    bs->sony_has_wear = has_ft[0xF1u];
    bs->sony_has_support = true;

    if (bs->sony_has_stc)
        m6_bt_caps_set_switch(c, "speak_to_chat", "Speak-to-Chat", bs->sony_stc_on);
    if (bs->sony_has_wear)
        m6_bt_caps_set_switch(c, "wear", "Pause when removed", bs->sony_wear_on);

    printf("Sony: support cnt=%u ncasm=0x%02X eq=0x%02X batt=%02X/%02X/%02X dsee=%d stc=%d wear=%d\n",
           (unsigned)cnt, (unsigned)bs->sony_ncasm_type, (unsigned)bs->sony_eq_type,
           (unsigned)batt_single, (unsigned)batt_lr, (unsigned)batt_cradle,
           bs->sony_has_dsee ? 1 : 0, bs->sony_has_stc ? 1 : 0, bs->sony_has_wear ? 1 : 0);
    fflush(stdout);

    if (batt_single != 0xFFu) { uint8_t q[2] = { 0x22u, batt_single }; sony_send_cmd(b, 0x0Cu, q, 2u); }
    if (batt_lr     != 0xFFu) { uint8_t q[2] = { 0x22u, batt_lr     }; sony_send_cmd(b, 0x0Cu, q, 2u); }
    if (batt_cradle != 0xFFu) { uint8_t q[2] = { 0x22u, batt_cradle }; sony_send_cmd(b, 0x0Cu, q, 2u); }
    if (batt_single == 0xFFu && batt_lr == 0xFFu && batt_cradle == 0xFFu) {
        uint8_t b0[2] = { 0x22u, 0x00u };
        uint8_t b1[2] = { 0x22u, 0x01u };
        uint8_t b2[2] = { 0x22u, 0x02u };
        sony_send_cmd(b, 0x0Cu, b0, 2u);
        sony_send_cmd(b, 0x0Cu, b1, 2u);
        sony_send_cmd(b, 0x0Cu, b2, 2u);
    }

    uint8_t nc_req[2] = { 0x66u, bs->sony_ncasm_type };
    sony_send_cmd(b, 0x0Cu, nc_req, 2u);
    uint8_t eq_req[2] = { 0x56u, bs->sony_eq_type };
    sony_send_cmd(b, 0x0Cu, eq_req, 2u);
    if (bs->sony_has_dsee) {
        uint8_t dsee_req[2] = { 0xE6u, 0x01u };
        sony_send_cmd(b, 0x0Cu, dsee_req, 2u);
    }
    if (bs->sony_has_stc) {
        uint8_t stc_req[2] = { 0xF6u, 0x0Cu };
        sony_send_cmd(b, 0x0Cu, stc_req, 2u);
    }
    if (bs->sony_has_wear) {
        uint8_t wear_req[2] = { 0xF6u, 0x01u };
        sony_send_cmd(b, 0x0Cu, wear_req, 2u);
    }
}

static void sony_handle_payload(struct m6_bt_batt *b, uint8_t dtype,
                                const uint8_t *p, size_t n)
{
    if (dtype != 0x0Cu || n < 2u)
        return;
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    bool is_v2 = (bs->drv == M6_DRV_SONY_V2);
    uint8_t cmd = p[0];
    uint8_t typ = p[1];

    printf("Sony: RX cmd=0x%02X typ=0x%02X len=%zu\n", (unsigned)cmd, (unsigned)typ, n);
    fflush(stdout);

    if (cmd == 0x01u && typ == 0x00u) {
        /* Protocol info length: 4 bytes -> v1, 8 bytes -> v2 */
        if (n >= 8u && bs->drv != M6_DRV_SONY_V2) {
            bs->drv = M6_DRV_SONY_V2;
            c->driver = M6_DRV_SONY_V2;
            snprintf(c->driver_id, sizeof c->driver_id, "sony_v2");
            c->anc_level_min = 1;
            is_v2 = true;
        }
    } else if (cmd == 0x05u && typ == 0x02u && n >= 3u) {
        size_t flen = (size_t)p[2];
        if (flen > n - 3u) flen = n - 3u;
        if (flen >= sizeof c->fw) flen = sizeof c->fw - 1u;
        memcpy(c->fw, &p[3], flen);
        c->fw[flen] = '\0';
        printf("Sony: fw=%s\n", c->fw);
        fflush(stdout);
    } else if (cmd == 0x07u && typ == 0x00u && is_v2) {
        sony_handle_support_t1(b, p, n);
    } else if ((!is_v2 && (cmd == 0x11u || cmd == 0x13u)) ||
               (is_v2  && (cmd == 0x23u || cmd == 0x25u))) {
        if ((typ == 0x00u || typ == 0x08u) && n >= 4u) {
            int lvl = (p[2] <= 100u) ? (int)p[2] : -1;
            batt_set_single(b, "Sony", lvl, p[3] == 0x01u);
        } else if ((typ == 0x01u || typ == 0x09u) && n >= 6u) {
            int l = (p[2] <= 100u) ? (int)p[2] : -2;
            int r = (p[4] <= 100u) ? (int)p[4] : -2;
            batt_set_tws(b, "Sony", l, r, -1, p[3] == 0x01u, p[5] == 0x01u, -1);
        } else if ((typ == 0x02u || typ == 0x0Au) && n >= 4u) {
            int box = (p[2] <= 100u) ? (int)p[2] : -2;
            batt_set_tws(b, "Sony", -1, -1, box, -1, -1, p[3] == 0x01u);
        }
    } else if (cmd == 0x67u || cmd == 0x69u) {
        /* NCASM reply/notify */
        bs->sony_ncasm_type = typ;
        bool parsed = false;
        uint8_t lvl = bs->sony_ambient_lvl;
        if ((typ == 0x17u || typ == 0x18u || typ == 0x15u) && n >= 7u) {
            bool on = (p[3] != 0u);
            uint8_t mode = p[4];
            bs->sony_voice_focus = (p[5] != 0u);
            lvl = p[6];
            c->anc_cur = !on ? -1 : (mode == 0u ? 0 : 1);
            parsed = true;
        } else if (typ == 0x19u && n >= 9u) {
            bool on = (p[3] != 0u);
            uint8_t mode = p[4];
            bs->sony_voice_focus = (p[5] != 0u);
            lvl = p[6];
            bs->sony_na_auto = p[7];
            bs->sony_na_sens = p[8];
            c->anc_cur = !on ? -1 : (mode == 0u ? 0 : 1);
            parsed = true;
        } else if ((typ == 0x13u || typ == 0x14u) && n >= 7u) {
            bool on = (p[3] != 0u);
            bool nc = (p[4] != 0u);
            bs->sony_voice_focus = (p[5] != 0u);
            lvl = p[6];
            c->anc_cur = !on ? -1 : (nc ? 0 : 1);
            parsed = true;
        } else if (typ == 0x16u && n >= 8u) {
            bool on = (p[3] != 0u);
            uint8_t mode = p[4];
            bs->sony_voice_focus = (p[6] != 0u);
            lvl = p[7];
            c->anc_cur = !on ? -1 : (mode == 0u ? 0 : 1);
            parsed = true;
        } else if (typ == 0x22u && n >= 6u) {
            bool on = (p[3] != 0u);
            bs->sony_voice_focus = (p[4] != 0u);
            lvl = p[5];
            c->anc_cur = on ? 1 : 0;
            parsed = true;
        } else if (typ == 0x02u && n >= 8u) {
            bool eff = (p[2] != 0u);
            uint8_t nc_val = p[4];
            bs->sony_voice_focus = (p[6] != 0u);
            lvl = p[7];
            c->anc_cur = !eff ? -1 : (nc_val >= 2u ? 0 : 1);
            parsed = true;
        }
        if (parsed) {
            if (lvl > 20u) lvl = 20u;
            if (is_v2 && lvl == 0u) lvl = 1u;
            bs->sony_ambient_lvl = lvl;
            bs->sony_ambient_lvl_set = true;
            c->anc_level = (int)lvl;
            m6_bt_caps_set_switch(c, "voice_focus", "Focus on voice", bs->sony_voice_focus);
            printf("Sony: NCASM typ=0x%02X -> anc=%d lvl=%u voice=%d\n",
                   (unsigned)typ, c->anc_cur, (unsigned)lvl, bs->sony_voice_focus ? 1 : 0);
            fflush(stdout);
            m6_brand_on_anc_reported(b, m6_bt_now_ms());
        }
    } else if ((cmd == 0x57u || cmd == 0x59u) && n >= 3u) {
        bs->sony_eq_type = typ;
        uint8_t pid = p[2];
        for (int i = 0; i < 9; i++) {
            if (SONY_EQ_IDS[i] == pid) {
                c->eq_cur = i;
                break;
            }
        }
        printf("Sony: EQ pid=0x%02X -> idx=%d\n", (unsigned)pid, c->eq_cur);
        fflush(stdout);
    } else if ((is_v2 && (cmd == 0xE7u || cmd == 0xE9u) && typ == 0x01u && n >= 3u) ||
               (!is_v2 && (cmd == 0x15u || cmd == 0x17u) && n >= 3u)) {
        m6_bt_caps_set_switch(c, "dsee", is_v2 ? "DSEE Extreme" : "DSEE upscaling", p[2] != 0u);
    } else if (is_v2 && (cmd == 0xF7u || cmd == 0xF9u) && n >= 3u) {
        if (typ == 0x0Cu) {
            bs->sony_stc_on = (p[2] == 0x00u);
            m6_bt_caps_set_switch(c, "speak_to_chat", "Speak-to-Chat", bs->sony_stc_on);
        } else if (typ == 0x01u) {
            bs->sony_wear_on = (p[2] == 0x00u);
            m6_bt_caps_set_switch(c, "wear", "Pause when removed", bs->sony_wear_on);
        }
    }
    caps_notify(b);
}

static void sony_on_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                         const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        uint8_t byte = data[i];
        if (byte == 0x3Eu) {
            bs->rx_len = 0;
            bs->rx_buf[bs->rx_len++] = byte;
            continue;
        }
        if (bs->rx_len == 0)
            continue;
        if (bs->rx_len < sizeof bs->rx_buf)
            bs->rx_buf[bs->rx_len++] = byte;
        else {
            bs->rx_len = 0;
            continue;
        }
        if (byte == 0x3Cu) {
            /* Unescape frame between 3E and 3C */
            uint8_t dec[384];
            size_t dlen = 0;
            bool ok = true;
            for (size_t k = 1u; k + 1u < bs->rx_len; k++) {
                uint8_t v = bs->rx_buf[k];
                if (v == 0x3Du) {
                    if (k + 2u >= bs->rx_len) { ok = false; break; }
                    v = (uint8_t)(bs->rx_buf[++k] | 0x10u);
                }
                if (dlen < sizeof dec) dec[dlen++] = v;
                else { ok = false; break; }
            }
            bs->rx_len = 0;
            if (!ok || dlen < 7u) continue;
            uint8_t sum = 0;
            for (size_t k = 0; k + 1u < dlen; k++) sum = (uint8_t)(sum + dec[k]);
            if (sum != dec[dlen - 1u]) continue;
            uint8_t dtype = dec[0];
            uint8_t seq = dec[1];
            uint32_t plen = rd_be32(&dec[2]);
            if (6u + plen + 1u != dlen) continue;
            if (dtype == 0x01u) {
                uint8_t expected = (uint8_t)(bs->tx_seq ^ 1u);
                if (bs->sony_tx_inflight && seq == expected) {
                    bs->tx_seq = seq;
                    bs->sony_tx_inflight = false;
                    bs->sony_tx_retries = 0u;
                    sony_tx_pump(b, m6_bt_now_ms());
                } else if (bs->sony_tx_inflight && seq == bs->tx_seq) {
                    if (bs->sony_tx_retries == 0u) {
                        bs->sony_tx_retries = 1u;
                        bs->sony_tx_sent_ms = m6_bt_now_ms();
                        if (!bs->sony_tx_sent_ms) bs->sony_tx_sent_ms = 1ULL;
                        printf("Sony: resync ACK seq=%u, retrying cmd=0x%02X\n",
                               (unsigned)seq,
                               (unsigned)(bs->sony_tx_cur.plen ? bs->sony_tx_cur.pay[0] : 0u));
                        fflush(stdout);
                        sony_send_raw_frame(b, d, bs->sony_tx_cur.dtype, bs->tx_seq,
                                            bs->sony_tx_cur.pay, bs->sony_tx_cur.plen);
                    }
                }
            } else if (dtype == 0x0Cu || dtype == 0x0Eu) {
                /* Immediately ACK with opposite sequence number */
                sony_send_raw_frame(b, d, 0x01u, (uint8_t)(seq ^ 1u), NULL, 0u);
                if (!bs->has_rx_seq || bs->last_rx_seq != seq) {
                    bs->has_rx_seq = true;
                    bs->last_rx_seq = seq;
                    sony_handle_payload(b, dtype, dec + 6u, plen);
                }
            }
        }
    }
}

/* ============================================================================
 * Driver 3: Samsung Galaxy Buds (FD len16 id payload crc16_xmodem_le DD)
 * ============================================================================ */

static int sam_send(struct m6_bt_batt *b, uint8_t msg_id, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 240u) return -1;
    uint8_t pkt[260];
    uint8_t crc_in[244];
    crc_in[0] = msg_id;
    if (plen && pay) memcpy(&crc_in[1], pay, plen);
    uint16_t crc = m6_bt_crc16_xmodem(crc_in, 1u + plen);
    size_t pos = 0;
    if (b->brand.sam_legacy) {
        pkt[pos++] = 0xFEu;
        pkt[pos++] = 0x00u; /* request */
        pkt[pos++] = (uint8_t)(1u + plen + 2u);
        pkt[pos++] = msg_id;
        if (plen && pay) { memcpy(&pkt[pos], pay, plen); pos += plen; }
        wr_le16(&pkt[pos], crc); pos += 2u;
        pkt[pos++] = 0xEEu;
    } else {
        pkt[pos++] = 0xFDu;
        wr_le16(&pkt[pos], (uint16_t)(1u + plen + 2u)); pos += 2u;
        pkt[pos++] = msg_id;
        if (plen && pay) { memcpy(&pkt[pos], pay, plen); pos += plen; }
        wr_le16(&pkt[pos], crc); pos += 2u;
        pkt[pos++] = 0xDDu;
    }
    return m6_batt_rfcomm_send(b, d, pkt, pos);
}

static void sam_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_SAMSUNG;
    snprintf(c->driver_id, sizeof c->driver_id, "samsung");
    snprintf(c->brand, sizeof c->brand, "Samsung");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Galaxy Buds");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Noise cancelling|Ambient sound");
    snprintf(c->eq_presets, sizeof c->eq_presets,
             "Normal|Bass Boost|Soft|Dynamic|Clear|Treble Boost");
    m6_bt_caps_set_switch(c, "touch_lock", "Lock touch controls", false);
    m6_bt_caps_set_switch(c, "seamless", "Seamless connection", true);
    m6_bt_caps_set_switch(c, "game", "Gaming mode", false);
    m6_bt_caps_add_action(c, "find_start", "Find earbuds (ring)");
    m6_bt_caps_add_action(c, "find_stop", "Stop ringing");
    caps_notify(b);

    /* Request version (msg 99) and send manager info (msg 136) */
    uint8_t mgr[2] = { 0x01u, 0x01u };
    sam_send(b, 136u, mgr, 2u);
    sam_send(b, 99u, NULL, 0u);
}

static void sam_handle_msg(struct m6_bt_batt *b, uint8_t id, const uint8_t *p, size_t n)
{
    struct m6_bt_caps *c = &b->caps;
    if ((id == 97u || id == 96u) && n >= 7u) {
        /* Common start: [0]=rev, [1]=ear_type, [2]=left_batt, [3]=right_batt, [4]=coupled, [5]=primary, [6]=placement */
        int l = (p[2] <= 100u && p[2] > 0u) ? (int)p[2] : -2;
        int r = (p[3] <= 100u && p[3] > 0u) ? (int)p[3] : -2;
        int box = -1;
        if (n >= 8u && p[7] <= 100u)
            box = (int)p[7];
        batt_set_tws(b, "Samsung", l, r, box, -1, -1, -1);
        if (id == 97u) {
            uint8_t mgr[2] = { 0x01u, 0x01u };
            sam_send(b, 136u, mgr, 2u);
        }
    } else if (id == 119u && n >= 1u && p[0] <= 2u) {
        c->anc_cur = (int)p[0];
        m6_brand_on_anc_reported(b, m6_bt_now_ms());
    } else if (id == 145u && n >= 1u) {
        m6_bt_caps_set_switch(c, "touch_lock", "Lock touch controls", p[0] != 0);
    }
    caps_notify(b);
}

static void sam_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else { memmove(bs->rx_buf, bs->rx_buf + 1, sizeof(bs->rx_buf) - 1u); bs->rx_buf[sizeof(bs->rx_buf) - 1u] = data[i]; }
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0xFDu && bs->rx_buf[0] != 0xFEu) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            }
            if (bs->rx_len < 6u) break;
            if (bs->rx_buf[0] == 0xFDu) {
                uint16_t flen = (uint16_t)(rd_le16(&bs->rx_buf[1]) & 0x03FFu);
                if (flen < 3u || 4u + flen > sizeof bs->rx_buf) {
                    memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                    continue;
                }
                size_t total = 3u + flen + 1u;
                if (bs->rx_len < total) break;
                if (bs->rx_buf[total - 1u] != 0xDDu) {
                    memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                    continue;
                }
                uint16_t got_crc = rd_le16(&bs->rx_buf[3u + flen - 2u]);
                uint16_t calc = m6_bt_crc16_xmodem(&bs->rx_buf[3], flen - 2u);
                if (got_crc == calc) {
                    bs->sam_legacy = false;
                    sam_handle_msg(b, bs->rx_buf[3], &bs->rx_buf[4], flen - 3u);
                }
                memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
                bs->rx_len -= total;
            } else { /* 0xFE legacy */
                uint8_t flen = bs->rx_buf[2];
                if (flen < 3u || 4u + flen > sizeof bs->rx_buf) {
                    memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                    continue;
                }
                size_t total = 3u + flen + 1u;
                if (bs->rx_len < total) break;
                if (bs->rx_buf[total - 1u] == 0xEEu) {
                    uint16_t got_crc = rd_le16(&bs->rx_buf[3u + flen - 2u]);
                    uint16_t calc = m6_bt_crc16_xmodem(&bs->rx_buf[3], flen - 2u);
                    if (got_crc == calc) {
                        bs->sam_legacy = true;
                        sam_handle_msg(b, bs->rx_buf[3], &bs->rx_buf[4], flen - 3u);
                    }
                }
                memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
                bs->rx_len -= total;
            }
        }
    }
}

/* ============================================================================
 * Driver 4: Bose BMAP ([block, fn, flags, len, payload...])
 * ============================================================================ */

static int bose_send(struct m6_bt_batt *b, uint8_t blk, uint8_t fn, uint8_t op,
                     const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 64u) return -1;
    uint8_t pkt[72];
    pkt[0] = blk; pkt[1] = fn; pkt[2] = op & 0x0Fu; pkt[3] = (uint8_t)plen;
    if (plen && pay) memcpy(&pkt[4], pay, plen);
    return m6_batt_rfcomm_send(b, d, pkt, 4u + plen);
}

static void bose_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_BOSE;
    snprintf(c->driver_id, sizeof c->driver_id, "bose");
    snprintf(c->brand, sizeof c->brand, "Bose");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Bose");
    caps_notify(b);

    bose_send(b, 0u, 1u, 1u, NULL, 0u);  /* BMAP version */
    bose_send(b, 0u, 5u, 1u, NULL, 0u);  /* Firmware */
    bose_send(b, 2u, 2u, 1u, NULL, 0u);  /* Battery */
    bose_send(b, 1u, 5u, 1u, NULL, 0u);  /* CNC */
    bose_send(b, 1u, 6u, 1u, NULL, 0u);  /* ANR */
    bose_send(b, 1u, 3u, 1u, NULL, 0u);  /* Voice prompts */
    bose_send(b, 1u, 10u, 1u, NULL, 0u); /* Multipoint */
}

static void bose_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        while (bs->rx_len >= 4u) {
            uint8_t blk = bs->rx_buf[0];
            uint8_t fn  = bs->rx_buf[1];
            uint8_t op  = bs->rx_buf[2] & 0x0Fu;
            uint8_t plen = bs->rx_buf[3];
            if (4u + plen > bs->rx_len) break;
            const uint8_t *p = &bs->rx_buf[4];
            if (op == 3u) { /* STATUS */
                if (blk == 0u && fn == 5u && plen > 0u) {
                    size_t cp = plen < sizeof(c->fw) - 1u ? plen : sizeof(c->fw) - 1u;
                    memcpy(c->fw, p, cp); c->fw[cp] = '\0';
                } else if (blk == 2u && fn == 2u && plen >= 1u) {
                    if (plen < 4u) {
                        batt_set_single(b, "Bose", (p[0] <= 100u) ? (int)p[0] : -1, -1);
                    } else {
                        for (size_t off = 0; off + 4u <= plen; off += 4u) {
                            int lvl = (p[off] <= 100u) ? (int)p[off] : -1;
                            uint8_t comp = p[off + 3u];
                            if (comp == 0u) batt_set_single(b, "Bose", lvl, -1);
                            else if (comp == 1u) batt_set_tws(b, "Bose", -1, lvl, -1, -1, -1, -1);
                            else if (comp == 2u) batt_set_tws(b, "Bose", lvl, -1, -1, -1, -1, -1);
                            else if (comp == 3u) batt_set_tws(b, "Bose", -1, -1, lvl, -1, -1, -1);
                        }
                    }
                } else if (blk == 1u && fn == 5u && plen >= 3u) {
                    /* CNC: [steps, current_step, flags] */
                    bs->bose_has_cnc = true;
                    bs->bose_cnc_max = (p[0] > 0u && p[0] <= 20u) ? p[0] : 10u;
                    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Active (CNC)");
                    c->anc_cur = (p[2] & 1u) ? 1 : 0;
                    snprintf(c->anc_level_label, sizeof c->anc_level_label, "ANC level");
                    c->anc_level_min = 0;
                    c->anc_level_max = (int)bs->bose_cnc_max;
                    c->anc_level = (int)p[1];
                    m6_brand_on_anc_reported(b, m6_bt_now_ms());
                } else if (blk == 1u && fn == 6u && plen >= 1u && !bs->bose_has_cnc) {
                    /* ANR: 0=Off, 1=High, 2=Wind, 3=Low */
                    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|High|Wind|Low");
                    c->anc_cur = (p[0] <= 3u) ? (int)p[0] : 0;
                    m6_brand_on_anc_reported(b, m6_bt_now_ms());
                } else if (blk == 1u && fn == 3u && plen >= 1u) {
                    bs->bose_voice_raw = p[0];
                    if (p[0] & 0x80u)
                        m6_bt_caps_set_switch(c, "voice_prompts", "Voice prompts", (p[0] & 0x20u) != 0);
                } else if (blk == 1u && fn == 10u && plen >= 1u) {
                    m6_bt_caps_set_switch(c, "multipoint", "Multipoint", p[0] != 0);
                }
                caps_notify(b);
            }
            memmove(bs->rx_buf, bs->rx_buf + 4u + plen, bs->rx_len - (4u + plen));
            bs->rx_len -= (4u + plen);
        }
    }
}

/* ============================================================================
 * Driver 5: Nothing / CMF (55 ctrl16 cmd16 len16 fsn payload crc16_modbus)
 * ============================================================================ */

static int nothing_send(struct m6_bt_batt *b, uint16_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 200u) return -1;
    uint8_t pkt[220];
    pkt[0] = 0x55u;
    wr_le16(&pkt[1], 0x0160u);
    wr_le16(&pkt[3], cmd);
    wr_le16(&pkt[5], (uint16_t)plen);
    pkt[7] = b->brand.tx_seq++;
    if (b->brand.tx_seq > 253u) b->brand.tx_seq = 0u;
    if (plen && pay) memcpy(&pkt[8], pay, plen);
    uint16_t crc = m6_bt_crc16_modbus(pkt, 8u + plen);
    wr_le16(&pkt[8u + plen], crc);
    return m6_batt_rfcomm_send(b, d, pkt, 10u + plen);
}

static void nothing_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_NOTHING;
    snprintf(c->driver_id, sizeof c->driver_id, "nothing");
    snprintf(c->brand, sizeof c->brand, "%s", ci_contains(b->peer_name, "CMF") ? "CMF" : "Nothing");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Nothing Ear");
    snprintf(c->anc_modes, sizeof c->anc_modes,
             "Off|Transparency|ANC Low|ANC Mid|ANC High|Adaptive");
    snprintf(c->eq_presets, sizeof c->eq_presets, "Balanced|More Bass|More Treble|Voice");
    m6_bt_caps_set_switch(c, "low_lag", "Low lag mode", false);
    m6_bt_caps_set_switch(c, "in_ear", "In-ear detection", false);
    m6_bt_caps_set_switch(c, "dual", "Dual connection", false);
    m6_bt_caps_add_action(c, "ring_l", "Ring left earbud");
    m6_bt_caps_add_action(c, "ring_r", "Ring right earbud");
    m6_bt_caps_add_action(c, "ring_stop", "Stop ringing");
    caps_notify(b);

    nothing_send(b, 0xC007u, NULL, 0u); /* Battery */
    nothing_send(b, 0xC01Eu, NULL, 0u); /* ANC */
    nothing_send(b, 0xC01Fu, NULL, 0u); /* EQ */
    nothing_send(b, 0xC027u, NULL, 0u); /* Dual connection */
}

static void nothing_handle_msg(struct m6_bt_batt *b, uint16_t cmd, const uint8_t *p, size_t n)
{
    struct m6_bt_caps *c = &b->caps;
    if ((cmd == 0x4007u || cmd == 0xE001u) && n >= 1u) {
        /* Battery: count, then [id(2=L,3=R,4=Case,1=Single), raw(bit7=chg, 0..100)] */
        uint8_t cnt = p[0];
        for (uint8_t i = 0; i < cnt && 1u + (size_t)i * 2u + 1u < n; i++) {
            uint8_t dev = p[1u + i * 2u];
            uint8_t raw = p[2u + i * 2u];
            int lvl = (int)(raw & 0x7Fu);
            int chg = (raw & 0x80u) ? 1 : 0;
            if (lvl > 100) lvl = -2;
            if (dev == 2u) batt_set_tws(b, "Nothing", lvl, -1, -1, chg, -1, -1);
            else if (dev == 3u) batt_set_tws(b, "Nothing", -1, lvl, -1, -1, chg, -1);
            else if (dev == 4u) batt_set_tws(b, "Nothing", -1, -1, lvl, -1, -1, chg);
            else if (dev == 1u) batt_set_single(b, "Nothing", lvl, chg);
        }
    } else if (cmd == 0x401Eu && n >= 2u) {
        /* ANC mode: 5=Off, 7=Transp, 3=Low, 2=Mid, 1=High, 4=Adaptive */
        uint8_t m = p[1];
        if (m == 5u) c->anc_cur = 0;
        else if (m == 7u) c->anc_cur = 1;
        else if (m == 3u) c->anc_cur = 2;
        else if (m == 2u) c->anc_cur = 3;
        else if (m == 1u) c->anc_cur = 4;
        else if (m == 4u) c->anc_cur = 5;
        m6_brand_on_anc_reported(b, m6_bt_now_ms());
    } else if (cmd == 0x401Fu && n >= 1u && p[0] <= 3u) {
        c->eq_cur = (int)p[0];
    } else if (cmd == 0x4027u && n >= 1u) {
        m6_bt_caps_set_switch(c, "dual", "Dual connection", p[0] != 0);
    }
    caps_notify(b);
}

static void nothing_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else { memmove(bs->rx_buf, bs->rx_buf + 1, sizeof(bs->rx_buf) - 1u); bs->rx_buf[sizeof(bs->rx_buf) - 1u] = data[i]; }
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0x55u)
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 8u) break;
            uint16_t ctrl = rd_le16(&bs->rx_buf[1]);
            uint16_t cmd  = rd_le16(&bs->rx_buf[3]);
            uint16_t plen = rd_le16(&bs->rx_buf[5]);
            bool has_crc = (ctrl & 0x0020u) != 0;
            size_t total = 8u + plen + (has_crc ? 2u : 0u);
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            /* Lenient handling for CMF buds that omit CRC despite bit 0x20 */
            if (has_crc && bs->rx_len == 8u + plen && i + 1u == len) {
                total = 8u + plen;
            } else if (bs->rx_len < total) {
                break;
            }
            nothing_handle_msg(b, cmd, &bs->rx_buf[8], plen);
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 6: Huawei & Honor MBB (5A len16_be 00 svc cmd [TLVs...] crc16_xmodem_be)
 * ============================================================================ */

static int mbb_send(struct m6_bt_batt *b, uint8_t svc, uint8_t cmd,
                    const uint8_t *tlvs, size_t tlen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || tlen > 200u) return -1;
    uint8_t pkt[220];
    uint16_t inner = (uint16_t)(3u + tlen);
    pkt[0] = 0x5Au;
    wr_be16(&pkt[1], inner);
    pkt[3] = 0x00u;
    pkt[4] = svc;
    pkt[5] = cmd;
    if (tlen && tlvs) memcpy(&pkt[6], tlvs, tlen);
    uint16_t crc = m6_bt_crc16_xmodem(pkt, 6u + tlen);
    wr_be16(&pkt[6u + tlen], crc);
    return m6_batt_rfcomm_send(b, d, pkt, 8u + tlen);
}

static void mbb_on_open(struct m6_bt_batt *b, bool is_honor)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = is_honor ? M6_DRV_HONOR : M6_DRV_HUAWEI;
    snprintf(c->driver_id, sizeof c->driver_id, "%s", is_honor ? "honor" : "huawei");
    snprintf(c->brand, sizeof c->brand, "%s", is_honor ? "HONOR" : "Huawei");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : c->brand);
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Awareness");
    m6_bt_caps_set_switch(c, "wear", "Wear detection", false);
    m6_bt_caps_set_switch(c, "multipoint", "Dual connection", false);
    m6_bt_caps_set_switch(c, "game", "Low latency", false);
    m6_bt_caps_add_action(c, "find_l", "Ring left earbud");
    m6_bt_caps_add_action(c, "find_r", "Ring right earbud");
    m6_bt_caps_add_action(c, "find_stop", "Stop ringing");
    caps_notify(b);

    uint8_t batt_q[6] = { 0x01u, 0x00u, 0x02u, 0x00u, 0x03u, 0x00u };
    mbb_send(b, 0x01u, 0x08u, batt_q, sizeof batt_q);
    uint8_t t1[2] = { 0x01u, 0x00u };
    mbb_send(b, 0x2Bu, 0x2Au, t1, 2u); /* ANC */
    mbb_send(b, 0x2Bu, 0x11u, t1, 2u); /* Wear detection */
    mbb_send(b, 0x2Bu, 0x2Eu, t1, 2u); /* Dual connection */
}

static void mbb_handle_pkt(struct m6_bt_batt *b, uint8_t svc, uint8_t cmd,
                           const uint8_t *p, size_t n)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    const char *proto = (bs->drv == M6_DRV_HONOR) ? "HONOR" : "Huawei";

    size_t off = 0;
    while (off + 2u <= n) {
        uint8_t tag = p[off++];
        size_t vlen = p[off++];
        if (vlen & 0x80u) {
            if (off >= n) break;
            vlen = ((vlen & 0x7Fu) << 7) | p[off++];
        }
        if (off + vlen > n) break;
        const uint8_t *v = p + off;
        off += vlen;

        if (svc == 0x01u && (cmd == 0x08u || cmd == 0x27u)) {
            if (tag == 2u && vlen >= 3u) {
                int l = (v[0] <= 100u) ? (int)v[0] : -2;
                int r = (v[1] <= 100u) ? (int)v[1] : -2;
                int box = (v[2] <= 100u) ? (int)v[2] : -2;
                batt_set_tws(b, proto, l, r, box, -1, -1, -1);
            } else if (tag == 3u && vlen >= 3u) {
                batt_set_tws(b, proto, -1, -1, -1, v[0] != 0, v[1] != 0, v[2] != 0);
            } else if (tag == 1u && vlen >= 1u && v[0] <= 100u) {
                batt_set_single(b, proto, (int)v[0], -1);
            }
        } else if (svc == 0x2Bu && cmd == 0x2Au && tag == 1u && vlen >= 2u) {
            bs->hw_anc_lvl = v[0];
            bs->hw_anc_mode = v[1];
            c->anc_cur = (v[1] <= 2u) ? (int)v[1] : 0;
            m6_brand_on_anc_reported(b, m6_bt_now_ms());
        } else if (svc == 0x2Bu && cmd == 0x11u && tag == 1u && vlen >= 1u) {
            m6_bt_caps_set_switch(c, "wear", "Wear detection", v[0] != 0);
        } else if (svc == 0x2Bu && cmd == 0x2Eu && tag == 1u && vlen >= 1u) {
            m6_bt_caps_set_switch(c, "multipoint", "Dual connection", v[0] != 0);
        } else if (svc == 0x2Bu && cmd == 0x70u && tag == 1u && vlen >= 1u) {
            m6_bt_caps_set_switch(c, "game", "Low latency", v[0] != 0);
        }
    }
    caps_notify(b);
}

static void mbb_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else { memmove(bs->rx_buf, bs->rx_buf + 1, sizeof(bs->rx_buf) - 1u); bs->rx_buf[sizeof(bs->rx_buf) - 1u] = data[i]; }
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0x5Au)
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 8u) break;
            uint16_t inner = rd_be16(&bs->rx_buf[1]);
            size_t total = 3u + inner + 2u;
            if (inner < 3u || total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            uint16_t got_crc = rd_be16(&bs->rx_buf[total - 2u]);
            if (bs->rx_buf[3] == 0x00u &&
                got_crc == m6_bt_crc16_xmodem(bs->rx_buf, total - 2u)) {
                mbb_handle_pkt(b, bs->rx_buf[4], bs->rx_buf[5],
                               &bs->rx_buf[6], (size_t)(inner - 3u));
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 7: Qualcomm GAIA v3/v4 (Sennheiser, SoundPEATS, Audio-Technica, Moondrop)
 *   Frame: FF [ver] [flags] [len] [vendor_be16] [cmd_be16] [payload]
 * ============================================================================ */

static int gaia_send(struct m6_bt_batt *b, uint8_t ver, uint16_t vendor,
                     uint16_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 200u) return -1;
    uint8_t pkt[220];
    pkt[0] = 0xFFu;
    pkt[1] = ver;
    pkt[2] = 0x00u;
    pkt[3] = (uint8_t)plen;
    wr_be16(&pkt[4], vendor);
    wr_be16(&pkt[6], cmd);
    if (plen && pay) memcpy(&pkt[8], pay, plen);
    return m6_batt_rfcomm_send(b, d, pkt, 8u + plen);
}

static void gaia_on_open(struct m6_bt_batt *b, enum m6_bt_driver_id drv)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = drv;

    if (drv == M6_DRV_SOUNDPEATS) {
        bs->gaia_ver = 0x04u;
        bs->gaia_vendor = 0x000Au;
        snprintf(c->driver_id, sizeof c->driver_id, "soundpeats");
        snprintf(c->brand, sizeof c->brand, "SoundPEATS");
        snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "SoundPEATS");
        snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Transparency|Adaptive");
        m6_bt_caps_set_switch(c, "game", "Game mode", false);
        m6_bt_caps_set_switch(c, "multipoint", "Dual connection", false);
        m6_bt_caps_set_switch(c, "ldac", "LDAC", false);
        caps_notify(b);
        gaia_send(b, 0x04u, 0x000Au, 0x0306u, NULL, 0u);
        gaia_send(b, 0x04u, 0x000Au, 0x0307u, NULL, 0u);
        gaia_send(b, 0x04u, 0x000Au, 0x0323u, NULL, 0u);
        gaia_send(b, 0x04u, 0x000Au, 0x0310u, NULL, 0u);
        gaia_send(b, 0x04u, 0x000Au, 0x030Eu, NULL, 0u);
        gaia_send(b, 0x04u, 0x000Au, 0x0314u, NULL, 0u);
    } else if (drv == M6_DRV_SENNHEISER_G3) {
        bs->gaia_ver = 0x03u;
        bs->gaia_vendor = 0x0495u;
        snprintf(c->driver_id, sizeof c->driver_id, "sennheiser");
        snprintf(c->brand, sizeof c->brand, "Sennheiser");
        snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Sennheiser");
        snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Transparency");
        caps_notify(b);
        /* Feature 3 (battery) cmd 0, Feature 13 (ANC) cmd 0, Feature 12 (Transparency) cmd 0 */
        gaia_send(b, 0x03u, 0x0495u, (uint16_t)(3u << 9), NULL, 0u);
        gaia_send(b, 0x03u, 0x0495u, (uint16_t)(13u << 9), NULL, 0u);
        gaia_send(b, 0x03u, 0x0495u, (uint16_t)(12u << 9), NULL, 0u);
    } else if (drv == M6_DRV_AUDIOTECHNICA) {
        bs->gaia_ver = 0x03u;
        bs->gaia_vendor = 0x0618u;
        snprintf(c->driver_id, sizeof c->driver_id, "audiotechnica");
        snprintf(c->brand, sizeof c->brand, "Audio-Technica");
        snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Audio-Technica");
        snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Hear-through");
        m6_bt_caps_set_switch(c, "low_lag", "Low latency", false);
        m6_bt_caps_set_switch(c, "wear", "Wear detection", false);
        caps_notify(b);
        gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x70u << 9) | 0x05u), NULL, 0u);
        gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x71u << 9) | 0x01u), NULL, 0u);
        gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x70u << 9) | 0x11u), NULL, 0u);
        gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x70u << 9) | 0x16u), NULL, 0u);
    } else { /* Moondrop / Generic Qualcomm GAIA v3 */
        bs->gaia_ver = 0x03u;
        bs->gaia_vendor = 0x001Du;
        snprintf(c->driver_id, sizeof c->driver_id, "moondrop");
        snprintf(c->brand, sizeof c->brand, "MOONDROP");
        snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "MOONDROP");
        snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Transparency");
        caps_notify(b);
        gaia_send(b, 0x03u, 0x001Du, (uint16_t)(2u << 9), NULL, 0u);
    }
}

static void gaia_handle_pkt(struct m6_bt_batt *b, uint16_t vendor, uint16_t cmd,
                            const uint8_t *p, size_t n)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;

    if (bs->drv == M6_DRV_SOUNDPEATS && vendor == 0x000Au) {
        if (n < 2u || p[0] != 0x00u) return;
        uint16_t base = cmd & 0x7FFFu;
        if (base == 0x0306u && p[1] <= 100u)
            batt_set_tws(b, "SoundPEATS", (int)p[1], -1, -1, -1, -1, -1);
        else if (base == 0x0307u && p[1] <= 100u)
            batt_set_tws(b, "SoundPEATS", -1, (int)p[1], -1, -1, -1, -1);
        else if (base == 0x0323u && p[1] <= 100u)
            batt_set_tws(b, "SoundPEATS", -1, -1, (int)p[1], -1, -1, -1);
        else if (base == 0x0310u && p[1] <= 3u) {
            c->anc_cur = (int)p[1];
            m6_brand_on_anc_reported(b, m6_bt_now_ms());
        }
        else if (base == 0x030Eu)
            m6_bt_caps_set_switch(c, "game", "Game mode", p[1] != 0);
        else if (base == 0x0314u)
            m6_bt_caps_set_switch(c, "multipoint", "Dual connection", p[1] != 0);
        else if (base == 0x0338u)
            m6_bt_caps_set_switch(c, "ldac", "LDAC", p[1] != 0);
    } else if (bs->drv == M6_DRV_SENNHEISER_G3 && vendor == 0x0495u) {
        uint8_t feat = (uint8_t)(cmd >> 9);
        uint8_t pdu  = (uint8_t)(cmd & 0x7Fu);
        if (feat == 3u && pdu == 0u && n >= 1u && p[0] <= 100u)
            batt_set_single(b, "Sennheiser", (int)p[0], -1);
        else if (feat == 13u && pdu == 0u && n >= 1u)
            c->anc_cur = p[0] ? 1 : 0;
        else if (feat == 12u && pdu == 0u && n >= 1u && p[0])
            c->anc_cur = 2;
    } else if (bs->drv == M6_DRV_AUDIOTECHNICA && vendor == 0x0618u) {
        uint8_t feat = (uint8_t)(cmd >> 9);
        uint8_t pdu  = (uint8_t)(cmd & 0x7Fu);
        if (feat == 0x70u && pdu == 0x05u && n >= 1u) {
            if (n >= 3u)
                batt_set_tws(b, "Audio-Tech",
                             p[0] <= 100u ? (int)p[0] : -2,
                             p[1] <= 100u ? (int)p[1] : -2,
                             p[2] <= 100u ? (int)p[2] : -2, -1, -1, -1);
            else if (p[0] <= 100u)
                batt_set_single(b, "Audio-Tech", (int)p[0], -1);
        } else if (feat == 0x71u && pdu == 0x01u && n >= 1u && p[0] <= 2u) {
            c->anc_cur = (int)p[0];
        } else if (feat == 0x70u && pdu == 0x11u && n >= 1u) {
            m6_bt_caps_set_switch(c, "low_lag", "Low latency", p[0] != 0);
        } else if (feat == 0x70u && pdu == 0x16u && n >= 1u) {
            m6_bt_caps_set_switch(c, "wear", "Wear detection", p[0] != 0);
        }
    }
    caps_notify(b);
}

static void gaia_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else { memmove(bs->rx_buf, bs->rx_buf + 1, sizeof(bs->rx_buf) - 1u); bs->rx_buf[sizeof(bs->rx_buf) - 1u] = data[i]; }
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0xFFu)
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 8u) break;
            uint8_t flags = bs->rx_buf[2];
            bool len16 = (flags & 0x02u) != 0;
            bool has_xor = (flags & 0x01u) != 0;
            size_t hdr = len16 ? 9u : 8u;
            if (bs->rx_len < hdr) break;
            size_t plen = len16 ? rd_be16(&bs->rx_buf[3]) : bs->rx_buf[3];
            size_t total = hdr + plen + (has_xor ? 1u : 0u);
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            uint16_t vendor = rd_be16(&bs->rx_buf[len16 ? 5u : 4u]);
            uint16_t cmd    = rd_be16(&bs->rx_buf[len16 ? 7u : 6u]);
            gaia_handle_pkt(b, vendor, cmd, &bs->rx_buf[hdr], plen);
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 8: OnePlus / OPPO / realme (OPOv1: cmd16_le seq len16_le payload)
 * ============================================================================ */

static int opo_send(struct m6_bt_batt *b, uint16_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 200u) return -1;
    uint8_t pkt[210];
    wr_le16(&pkt[0], cmd);
    pkt[2] = b->brand.tx_seq++;
    wr_le16(&pkt[3], (uint16_t)plen);
    if (plen && pay) memcpy(&pkt[5], pay, plen);
    return m6_batt_rfcomm_send(b, d, pkt, 5u + plen);
}

static void opo_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_ONEPLUS;
    snprintf(c->driver_id, sizeof c->driver_id, "oneplus");
    snprintf(c->brand, sizeof c->brand, "%s",
             ci_contains(b->peer_name, "OPPO") || ci_contains(b->peer_name, "Enco") ? "OPPO"
             : ci_contains(b->peer_name, "realme") ? "realme" : "OnePlus");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : c->brand);
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Transparency");
    snprintf(c->eq_presets, sizeof c->eq_presets, "Balanced|Bold|Serenade|Bass");
    m6_bt_caps_set_switch(c, "game", "Game mode", false);
    m6_bt_caps_set_switch(c, "dual", "Dual connection", false);
    m6_bt_caps_add_action(c, "find", "Find earbuds");
    caps_notify(b);

    uint8_t mtu[2] = { 0x00u, 0x02u };
    uint8_t vid[2] = { 0x9Au, 0x07u };
    opo_send(b, 0x0100u, NULL, 0u);
    opo_send(b, 0x0101u, mtu, 2u);
    opo_send(b, 0x0102u, vid, 2u);
    opo_send(b, 0x0106u, NULL, 0u); /* Battery */
    uint8_t nq[2] = { 0x01u, 0x01u };
    opo_send(b, 0x010Cu, nq, 2u);
}

static void opo_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    if (len < 6u) return;
    uint16_t cmd = rd_le16(&data[0]) & 0x7FFFu;
    uint16_t plen = rd_le16(&data[3]);
    if (5u + plen > len || plen < 1u) return;
    const uint8_t *p = &data[5];
    if (p[0] != 0x00u) return; /* status != OK */

    struct m6_bt_caps *c = &b->caps;
    if (cmd == 0x0106u && plen >= 2u) {
        uint8_t cnt = p[1];
        for (uint8_t i = 0; i < cnt && 2u + (size_t)i * 2u + 1u < plen; i++) {
            uint8_t dev = p[2u + i * 2u];
            uint8_t raw = p[3u + i * 2u];
            int lvl = (int)(raw & 0x7Fu);
            int chg = (raw & 0x80u) ? 1 : 0;
            if (lvl > 100) lvl = -2;
            if (dev == 1u) batt_set_tws(b, c->brand, lvl, -1, -1, chg, -1, -1);
            else if (dev == 2u) batt_set_tws(b, c->brand, -1, lvl, -1, -1, chg, -1);
            else if (dev == 3u) batt_set_tws(b, c->brand, -1, -1, lvl, -1, -1, chg);
            else if (dev == 0u) batt_set_single(b, c->brand, lvl, chg);
        }
    } else if (cmd == 0x010Cu && plen >= 4u) {
        uint8_t mode = p[3];
        if (mode == 1u) c->anc_cur = 0;
        else if (mode == 2u) c->anc_cur = 2;
        else if (mode == 4u) c->anc_cur = 1;
    }
    caps_notify(b);
}

/* ============================================================================
 * Driver 9: Edifier (AA EC cmd len16_be payload sum8; replies BB/CC)
 * ============================================================================ */

static int edifier_send(struct m6_bt_batt *b, uint8_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 200u) return -1;
    uint8_t pkt[212];
    pkt[0] = 0xAAu; pkt[1] = 0xECu; pkt[2] = cmd;
    wr_be16(&pkt[3], (uint16_t)plen);
    if (plen && pay) memcpy(&pkt[5], pay, plen);
    uint8_t sum = 0;
    for (size_t i = 0; i < 5u + plen; i++) sum = (uint8_t)(sum + pkt[i]);
    pkt[5u + plen] = sum;
    return m6_batt_rfcomm_send(b, d, pkt, 6u + plen);
}

static void edifier_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_EDIFIER;
    snprintf(c->driver_id, sizeof c->driver_id, "edifier");
    snprintf(c->brand, sizeof c->brand, "Edifier");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Edifier");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Normal|Noise cancelling|Ambient");
    snprintf(c->eq_presets, sizeof c->eq_presets, "Classic|Pop|Classical|Rock");
    m6_bt_caps_set_switch(c, "multipoint", "Dual connection", false);
    m6_bt_caps_set_switch(c, "in_ear", "In-ear detection", false);
    m6_bt_caps_set_switch(c, "wind", "Wind noise reduction", false);
    m6_bt_caps_set_switch(c, "ldac", "LDAC", false);
    caps_notify(b);

    edifier_send(b, 242u, NULL, 0u); /* TWS battery */
    edifier_send(b, 208u, NULL, 0u); /* Single battery */
    edifier_send(b, 213u, NULL, 0u); /* EQ */
    edifier_send(b, 124u, NULL, 0u); /* Multipoint */
    edifier_send(b, 251u, NULL, 0u); /* In-ear */
    edifier_send(b, 92u, NULL, 0u);  /* Wind noise */
}

static void edifier_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0xBBu && bs->rx_buf[0] != 0xCCu)
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 6u) break;
            uint16_t plen = rd_be16(&bs->rx_buf[3]);
            size_t total = 5u + plen + 1u;
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            uint8_t sum = 0;
            for (size_t k = 0; k + 1u < total; k++) sum = (uint8_t)(sum + bs->rx_buf[k]);
            if (sum == bs->rx_buf[total - 1u] && bs->rx_buf[1] == 0xECu) {
                uint8_t cmd = bs->rx_buf[2];
                const uint8_t *p = &bs->rx_buf[5];
                if (cmd == 242u && plen >= 3u) {
                    batt_set_tws(b, "Edifier",
                                 p[0] <= 100u ? (int)p[0] : -2,
                                 p[1] <= 100u ? (int)p[1] : -2,
                                 p[2] <= 100u ? (int)p[2] : -2, -1, -1, -1);
                } else if (cmd == 208u && plen >= 1u && p[0] <= 100u) {
                    batt_set_single(b, "Edifier", (int)p[0], -1);
                } else if (cmd == 213u && plen >= 1u && p[0] <= 3u) {
                    c->eq_cur = (int)p[0];
                } else if (cmd == 124u && plen >= 1u) {
                    m6_bt_caps_set_switch(c, "multipoint", "Dual connection", p[0] != 0);
                } else if (cmd == 251u && plen >= 1u) {
                    m6_bt_caps_set_switch(c, "in_ear", "In-ear detection", p[0] != 0);
                } else if (cmd == 92u && plen >= 1u) {
                    m6_bt_caps_set_switch(c, "wind", "Wind noise reduction", p[0] != 0);
                }
                caps_notify(b);
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 10: Xiaomi / Redmi / POCO (FE DC BA flags op len16_be payload EF)
 * ============================================================================ */

static int xiaomi_send(struct m6_bt_batt *b, uint8_t op, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 200u) return -1;
    uint8_t pkt[216];
    pkt[0] = 0xFEu; pkt[1] = 0xDCu; pkt[2] = 0xBAu;
    pkt[3] = 0xC4u; /* command + want reply + app 4 */
    pkt[4] = op;
    wr_be16(&pkt[5], (uint16_t)plen);
    if (plen && pay) memcpy(&pkt[7], pay, plen);
    pkt[7u + plen] = 0xEFu;
    return m6_batt_rfcomm_send(b, d, pkt, 8u + plen);
}

static void xiaomi_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_XIAOMI;
    snprintf(c->driver_id, sizeof c->driver_id, "xiaomi");
    snprintf(c->brand, sizeof c->brand, "Xiaomi");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Xiaomi Buds");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Transparency");
    snprintf(c->eq_presets, sizeof c->eq_presets, "Balanced|Voice|Bass|Treble|Classic");
    m6_bt_caps_set_switch(c, "low_lag", "Low latency", false);
    m6_bt_caps_set_switch(c, "surround", "Spatial audio", false);
    caps_notify(b);

    uint8_t mask[4] = { 0xFFu, 0xFFu, 0xFFu, 0xFFu };
    xiaomi_send(b, 0x09u, mask, 4u);
    uint8_t cfg_q[5] = { b->brand.tx_seq++, 0x00u, 11u, 0x00u, 7u };
    xiaomi_send(b, 0xF3u, cfg_q, sizeof cfg_q);
}

static void xiaomi_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        for (;;) {
            while (bs->rx_len >= 3u &&
                   (bs->rx_buf[0] != 0xFEu || bs->rx_buf[1] != 0xDCu || bs->rx_buf[2] != 0xBAu))
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 8u) break;
            uint16_t plen = rd_be16(&bs->rx_buf[5]);
            size_t total = 7u + plen + 1u;
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            if (bs->rx_buf[total - 1u] == 0xEFu) {
                uint8_t op = bs->rx_buf[4];
                const uint8_t *p = &bs->rx_buf[7];
                if (op == 0x09u && plen >= 4u) {
                    /* Run info TLV: [len, type, val...] */
                    size_t off = 1u; /* skip status */
                    while (off + 2u <= plen) {
                        uint8_t ilen = p[off++];
                        if (ilen < 1u || off + ilen > plen) break;
                        uint8_t itype = p[off];
                        if (itype == 5u && ilen >= 4u) {
                            int l = (p[off + 1u] & 0x7Fu) <= 100u ? (int)(p[off + 1u] & 0x7Fu) : -2;
                            int r = (p[off + 2u] & 0x7Fu) <= 100u ? (int)(p[off + 2u] & 0x7Fu) : -2;
                            int box = (p[off + 3u] & 0x7Fu) <= 100u ? (int)(p[off + 3u] & 0x7Fu) : -2;
                            batt_set_tws(b, "Xiaomi", l, r, box,
                                         (p[off + 1u] & 0x80u) != 0,
                                         (p[off + 2u] & 0x80u) != 0,
                                         (p[off + 3u] & 0x80u) != 0);
                        }
                        off += ilen;
                    }
                    caps_notify(b);
                } else if ((op == 0xF3u || op == 0xF4u) && plen >= 5u) {
                    /* Config items [id_be16, len, val...] after status+seq */
                    size_t off = (op == 0xF3u) ? 2u : 1u;
                    while (off + 3u <= plen) {
                        uint16_t cid = rd_be16(p + off);
                        uint8_t clen = p[off + 2u];
                        off += 3u;
                        if (off + clen > plen) break;
                        if (cid == 11u && clen >= 1u && p[off] <= 2u) c->anc_cur = (int)p[off];
                        else if (cid == 47u && clen >= 1u)
                            m6_bt_caps_set_switch(c, "low_lag", "Low latency", p[off] != 0);
                        else if (cid == 36u && clen >= 1u)
                            m6_bt_caps_set_switch(c, "surround", "Spatial audio", p[off] != 0);
                        off += clen;
                    }
                    caps_notify(b);
                }
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 11: EarFun (EF cmd16 len payload sum8 FE)
 * ============================================================================ */

static int earfun_send(struct m6_bt_batt *b, uint16_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 120u) return -1;
    uint8_t pkt[132];
    pkt[0] = 0xEFu;
    wr_be16(&pkt[1], cmd);
    pkt[3] = (uint8_t)plen;
    uint8_t sum = (uint8_t)plen;
    for (size_t i = 0; i < plen; i++) {
        pkt[4u + i] = pay[i];
        sum = (uint8_t)(sum + pay[i]);
    }
    pkt[4u + plen] = sum;
    pkt[5u + plen] = 0xFEu;
    return m6_batt_rfcomm_send(b, d, pkt, 6u + plen);
}

static void earfun_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_EARFUN;
    snprintf(c->driver_id, sizeof c->driver_id, "earfun");
    snprintf(c->brand, sizeof c->brand, "EarFun");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "EarFun");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Ambient|Wind");
    m6_bt_caps_set_switch(c, "game", "Game mode", false);
    m6_bt_caps_set_switch(c, "multipoint", "Dual connection", false);
    m6_bt_caps_set_switch(c, "spatial", "Spatial audio", false);
    caps_notify(b);

    earfun_send(b, 0x1014u, NULL, 0u);
    earfun_send(b, 0x1018u, NULL, 0u);
    earfun_send(b, 0x2080u, NULL, 0u);
    earfun_send(b, 0x2030u, NULL, 0u);
    earfun_send(b, 0x2140u, NULL, 0u);
}

static void earfun_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0xEFu)
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 6u) break;
            uint8_t plen = bs->rx_buf[3];
            size_t total = 6u + plen;
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            if (bs->rx_buf[total - 1u] == 0xFEu) {
                uint8_t sum = plen;
                for (size_t k = 0; k < plen; k++) sum = (uint8_t)(sum + bs->rx_buf[4u + k]);
                if (sum == bs->rx_buf[4u + plen]) {
                    uint16_t cmd = rd_be16(&bs->rx_buf[1]);
                    const uint8_t *p = &bs->rx_buf[4];
                    if (cmd == 0x1014u && plen >= 2u) {
                        batt_set_tws(b, "EarFun",
                                     p[0] <= 100u ? (int)p[0] : -2,
                                     p[1] <= 100u ? (int)p[1] : -2, -1, -1, -1, -1);
                    } else if (cmd == 0x1018u && plen >= 1u) {
                        int box = (int)(p[0] & 0x7Fu);
                        batt_set_tws(b, "EarFun", -1, -1, box <= 100 ? box : -2,
                                     -1, -1, (p[0] & 0x80u) != 0);
                    } else if (cmd == 0x2080u && plen >= 1u && p[0] >= 1u && p[0] <= 4u) {
                        c->anc_cur = (int)(p[0] - 1u);
                    } else if (cmd == 0x2030u && plen >= 1u) {
                        m6_bt_caps_set_switch(c, "game", "Game mode", p[0] == 2u);
                    } else if (cmd == 0x2140u && plen >= 1u) {
                        m6_bt_caps_set_switch(c, "multipoint", "Dual connection", p[0] == 2u);
                    } else if (cmd == 0x2190u && plen >= 1u) {
                        m6_bt_caps_set_switch(c, "spatial", "Spatial audio", p[0] == 2u);
                    }
                    caps_notify(b);
                }
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 12: JBL Harman Classic (AA cmd len payload), Technics Airoha RACE
 *            (05 5A/5B size16_le id16_le payload), 1MORE (11 01 cmd16 len16 seq16 xor8)
 * ============================================================================ */

static int jbl_send(struct m6_bt_batt *b, uint8_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 120u) return -1;
    uint8_t pkt[128];
    pkt[0] = 0xAAu; pkt[1] = cmd; pkt[2] = (uint8_t)plen;
    if (plen && pay) memcpy(&pkt[3], pay, plen);
    return m6_batt_rfcomm_send(b, d, pkt, 3u + plen);
}

static int technics_send(struct m6_bt_batt *b, uint16_t race_id, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 120u) return -1;
    uint8_t pkt[132];
    pkt[0] = 0x05u; pkt[1] = 0x5Au;
    wr_le16(&pkt[2], (uint16_t)(2u + plen));
    wr_le16(&pkt[4], race_id);
    if (plen && pay) memcpy(&pkt[6], pay, plen);
    return m6_batt_rfcomm_send(b, d, pkt, 6u + plen);
}

static int onemore_send(struct m6_bt_batt *b, uint16_t cmd, const uint8_t *pay, size_t plen)
{
    struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
    if (!d || plen > 120u) return -1;
    uint8_t pkt[136];
    pkt[0] = 0x11u; pkt[1] = 0x01u;
    wr_be16(&pkt[2], cmd);
    wr_be16(&pkt[4], (uint16_t)plen);
    wr_be16(&pkt[6], b->brand.seq16++);
    uint8_t xr = 0;
    for (int i = 0; i < 8; i++) xr ^= pkt[i];
    pkt[8] = xr;
    if (plen && pay) memcpy(&pkt[9], pay, plen);
    return m6_batt_rfcomm_send(b, d, pkt, 9u + plen);
}

static void jbl_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_JBL;
    snprintf(c->driver_id, sizeof c->driver_id, "jbl");
    snprintf(c->brand, sizeof c->brand, "JBL");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "JBL");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Ambient Aware|TalkThru");
    caps_notify(b);
    jbl_send(b, 0x11u, NULL, 0u);
    jbl_send(b, 0x21u, NULL, 0u);
}

static void jbl_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        for (;;) {
            while (bs->rx_len > 0 && bs->rx_buf[0] != 0xAAu)
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 3u) break;
            uint8_t cmd = bs->rx_buf[1];
            uint8_t plen = bs->rx_buf[2];
            size_t total = 3u + plen;
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            const uint8_t *p = &bs->rx_buf[3];
            if (cmd == 0x22u && plen >= 1u && p[0] <= 100u) {
                batt_set_single(b, "JBL", (int)p[0], -1);
                caps_notify(b);
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

static void technics_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_TECHNICS;
    snprintf(c->driver_id, sizeof c->driver_id, "technics");
    snprintf(c->brand, sizeof c->brand, "Technics");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Technics");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Ambient");
    snprintf(c->anc_level_label, sizeof c->anc_level_label, "Level");
    c->anc_level_min = 1;
    c->anc_level_max = 100;
    c->anc_level = 70;
    caps_notify(b);
    uint8_t z = 0u;
    technics_send(b, 0x0CD6u, &z, 1u);
    technics_send(b, 0x0040u, NULL, 0u);
    uint8_t nq = 10u;
    technics_send(b, 0xF001u, &nq, 1u);
}

static void technics_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        for (;;) {
            while (bs->rx_len >= 2u && (bs->rx_buf[0] != 0x05u ||
                   (bs->rx_buf[1] != 0x5Bu && bs->rx_buf[1] != 0x5Du)))
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 6u) break;
            uint16_t sz = rd_le16(&bs->rx_buf[2]);
            size_t total = 4u + sz;
            if (sz < 2u || total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            uint16_t rid = rd_le16(&bs->rx_buf[4]);
            const uint8_t *p = &bs->rx_buf[6];
            size_t plen = (size_t)(sz - 2u);
            if (rid == 0x0CD6u && plen >= 3u && p[0] == 0u) {
                int lvl = (p[2] <= 100u) ? (int)p[2] : -2;
                if (p[1] == 0u) batt_set_tws(b, "Technics", lvl, -1, -1, -1, -1, -1);
                else batt_set_tws(b, "Technics", -1, lvl, -1, -1, -1, -1);
                caps_notify(b);
            } else if (rid == 0x0040u && plen >= 2u && p[0] == 0u && p[1] <= 100u) {
                batt_set_tws(b, "Technics", -1, -1, (int)p[1], -1, -1, -1);
                caps_notify(b);
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

static void onemore_on_open(struct m6_bt_batt *b)
{
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_1MORE;
    snprintf(c->driver_id, sizeof c->driver_id, "1more");
    snprintf(c->brand, sizeof c->brand, "1MORE");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "1MORE");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Pass-through");
    caps_notify(b);
    uint8_t one = 1u;
    onemore_send(b, 0x004Du, &one, 1u);
    onemore_send(b, 0x004Eu, NULL, 0u);
}

static void onemore_on_data(struct m6_bt_batt *b, const uint8_t *data, size_t len)
{
    struct m6_bt_brand_state *bs = &b->brand;
    for (size_t i = 0; i < len; i++) {
        if (bs->rx_len < sizeof bs->rx_buf) bs->rx_buf[bs->rx_len++] = data[i];
        else bs->rx_len = 0;
        for (;;) {
            while (bs->rx_len >= 2u && (bs->rx_buf[0] != 0x11u || bs->rx_buf[1] != 0x01u))
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
            if (bs->rx_len < 9u) break;
            uint16_t cmd  = rd_be16(&bs->rx_buf[2]);
            uint16_t plen = rd_be16(&bs->rx_buf[4]);
            size_t total = 9u + plen;
            if (total > sizeof bs->rx_buf) {
                memmove(bs->rx_buf, bs->rx_buf + 1, --bs->rx_len);
                continue;
            }
            if (bs->rx_len < total) break;
            const uint8_t *p = &bs->rx_buf[9];
            if (cmd == 0x004Eu && plen >= 9u) {
                batt_set_tws(b, "1MORE",
                             p[4] <= 100u ? (int)p[4] : -2,
                             p[8] <= 100u ? (int)p[8] : -2,
                             (plen >= 10u && p[9] <= 100u) ? (int)p[9] : -1,
                             -1, -1, -1);
                caps_notify(b);
            }
            memmove(bs->rx_buf, bs->rx_buf + total, bs->rx_len - total);
            bs->rx_len -= total;
        }
    }
}

/* ============================================================================
 * Driver 13: Apple AAP extended capabilities (L2CAP PSM 0x1001)
 * ============================================================================ */

static void aap_sync_caps(struct m6_bt_batt *b)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    c->driver = M6_DRV_APPLE_AAP;
    snprintf(c->driver_id, sizeof c->driver_id, "apple_aap");
    snprintf(c->brand, sizeof c->brand, "Apple");
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "AirPods");
    snprintf(c->anc_modes, sizeof c->anc_modes, "Off|Noise cancelling|Transparency|Adaptive");
    if (b->info.noise >= 1 && b->info.noise <= 4) {
        c->anc_cur = b->info.noise - 1;
        m6_brand_on_anc_reported(b, m6_bt_now_ms());
    }
    if (bs->aap_adaptive_lvl >= 0) {
        snprintf(c->anc_level_label, sizeof c->anc_level_label, "Adaptive audio");
        c->anc_level_min = 0;
        c->anc_level_max = 100;
        c->anc_level = bs->aap_adaptive_lvl;
    }
    m6_bt_caps_set_switch(c, "ear_det", "Automatic ear detection", bs->aap_ear_det);
    m6_bt_caps_set_switch(c, "conv_aware", "Conversation Awareness", bs->aap_conv_aware);
    m6_bt_caps_set_switch(c, "pers_vol", "Personalized Volume", bs->aap_pers_vol);
    m6_bt_caps_set_switch(c, "one_bud_anc", "ANC with one AirPod", bs->aap_one_bud_anc);
    m6_bt_caps_set_switch(c, "vol_swipe", "Swipe to change volume", bs->aap_vol_swipe);
}

void m6_brand_aap_on_data(struct m6_bt_batt *b, const uint8_t *p, size_t n)
{
    if (!b || n < 7u || p[0] != 0x04u || p[1] != 0x00u || p[2] != 0x04u || p[3] != 0x00u)
        return;
    struct m6_bt_brand_state *bs = &b->brand;
    bs->drv = M6_DRV_APPLE_AAP;
    bs->active = true;

    if (p[4] == 0x09u && p[5] == 0x00u && n >= 8u) {
        uint8_t cid = p[6];
        uint8_t val = p[7];
        if (cid == 0x0Au) bs->aap_ear_det = (val == 0x01u);
        else if (cid == 0x1Bu) bs->aap_one_bud_anc = (val == 0x01u);
        else if (cid == 0x25u) bs->aap_vol_swipe = (val == 0x01u);
        else if (cid == 0x26u) bs->aap_pers_vol = (val == 0x01u);
        else if (cid == 0x28u) bs->aap_conv_aware = (val == 0x01u);
        else if (cid == 0x2Eu && val <= 100u) bs->aap_adaptive_lvl = (int)val;
        else if (cid == 0x34u) bs->aap_off_mode = (val == 0x01u);
    }
    aap_sync_caps(b);
}

static int aap_send_ctrl(struct m6_bt_batt *b, uint8_t cid, uint8_t val)
{
    if (!b->aap_ch || b->aap_ch->state != L2CAP_CH_OPEN)
        return -1;
    uint8_t pkt[11] = { 0x04u, 0x00u, 0x04u, 0x00u, 0x09u, 0x00u, cid, val, 0u, 0u, 0u };
    return m6_l2cap_send(b->l2, b->aap_ch, pkt, sizeof pkt);
}

/* ============================================================================
 * Unified Dispatch: On Open / On Data / On Control Command
 * ============================================================================ */

void m6_brand_on_open(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, enum m6_bt_driver_id drv)
{
    (void)d;
    if (!b || drv == M6_DRV_NONE)
        return;
    b->brand.drv = drv;
    b->brand.active = true;
    b->brand.rx_len = 0;
    b->brand.open_ms = m6_bt_now_ms();
    b->brand.anc_restored = false;

    switch (drv) {
    case M6_DRV_SOUNDCORE:    sc_on_open(b); break;
    case M6_DRV_SONY_V1:      sony_on_open(b, false); break;
    case M6_DRV_SONY_V2:      sony_on_open(b, true); break;
    case M6_DRV_SAMSUNG:      sam_on_open(b); break;
    case M6_DRV_BOSE:         bose_on_open(b); break;
    case M6_DRV_NOTHING:      nothing_on_open(b); break;
    case M6_DRV_HUAWEI:       mbb_on_open(b, false); break;
    case M6_DRV_HONOR:        mbb_on_open(b, true); break;
    case M6_DRV_ONEPLUS:      opo_on_open(b); break;
    case M6_DRV_SENNHEISER_G3:
    case M6_DRV_SOUNDPEATS:
    case M6_DRV_AUDIOTECHNICA:
    case M6_DRV_MOONDROP:     gaia_on_open(b, drv); break;
    case M6_DRV_EDIFIER:      edifier_on_open(b); break;
    case M6_DRV_XIAOMI:       xiaomi_on_open(b); break;
    case M6_DRV_EARFUN:       earfun_on_open(b); break;
    case M6_DRV_JBL:          jbl_on_open(b); break;
    case M6_DRV_TECHNICS:     technics_on_open(b); break;
    case M6_DRV_1MORE:        onemore_on_open(b); break;
    default: break;
    }
}

void m6_brand_on_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                      const uint8_t *data, size_t len)
{
    if (!b || !data || !len)
        return;
    switch (b->brand.drv) {
    case M6_DRV_SOUNDCORE:    sc_on_data(b, data, len); break;
    case M6_DRV_SONY_V1:
    case M6_DRV_SONY_V2:      sony_on_data(b, d, data, len); break;
    case M6_DRV_SAMSUNG:      sam_on_data(b, data, len); break;
    case M6_DRV_BOSE:         bose_on_data(b, data, len); break;
    case M6_DRV_NOTHING:      nothing_on_data(b, data, len); break;
    case M6_DRV_HUAWEI:
    case M6_DRV_HONOR:        mbb_on_data(b, data, len); break;
    case M6_DRV_ONEPLUS:      opo_on_data(b, data, len); break;
    case M6_DRV_SENNHEISER_G3:
    case M6_DRV_SOUNDPEATS:
    case M6_DRV_AUDIOTECHNICA:
    case M6_DRV_MOONDROP:     gaia_on_data(b, data, len); break;
    case M6_DRV_EDIFIER:      edifier_on_data(b, data, len); break;
    case M6_DRV_XIAOMI:       xiaomi_on_data(b, data, len); break;
    case M6_DRV_EARFUN:       earfun_on_data(b, data, len); break;
    case M6_DRV_JBL:          jbl_on_data(b, data, len); break;
    case M6_DRV_TECHNICS:     technics_on_data(b, data, len); break;
    case M6_DRV_1MORE:        onemore_on_data(b, data, len); break;
    default: break;
    }
}

void m6_brand_sync_generic_caps(struct m6_bt_batt *b)
{
    if (!b || b->caps.valid)
        return;
    if (!b->info.has_battery && !b->info.proto[0])
        return;
    struct m6_bt_caps *c = &b->caps;
    c->valid = true;
    if (strcmp(b->info.proto, "FastPair") == 0) {
        c->driver = M6_DRV_FASTPAIR;
        snprintf(c->driver_id, sizeof c->driver_id, "fastpair");
        snprintf(c->brand, sizeof c->brand, "Fast Pair");
    } else if (strcmp(b->info.proto, "BLE") == 0) {
        c->driver = M6_DRV_BLE_BAS;
        snprintf(c->driver_id, sizeof c->driver_id, "ble_bas");
        snprintf(c->brand, sizeof c->brand,
                 ci_contains(b->peer_name, "EMBERTON") || ci_contains(b->peer_name, "Marshall")
                 ? "Marshall" : "Bluetooth LE");
    } else {
        c->driver = M6_DRV_HFP;
        snprintf(c->driver_id, sizeof c->driver_id, "generic");
        snprintf(c->brand, sizeof c->brand, "Bluetooth");
    }
    snprintf(c->model, sizeof c->model, "%s", b->peer_name[0] ? b->peer_name : "Headphones");
}

void m6_brand_tick(struct m6_bt_batt *b, uint64_t now_ms)
{
    if (!b || !b->brand.active)
        return;
    struct m6_bt_brand_state *bs = &b->brand;
    bs->sc_now_ms = now_ms;

    if (bs->drv == M6_DRV_SOUNDCORE && bs->sc_txq_count > 0u) {
        if (bs->sc_last_tx_ms == 0ULL || now_ms >= bs->sc_last_tx_ms + M6_SC_TX_PACE_MS) {
            struct m6_sc_tx_item it = bs->sc_txq[bs->sc_txq_head];
            bs->sc_txq_head = (uint8_t)((bs->sc_txq_head + 1u) % M6_SC_TXQ_CAP);
            bs->sc_txq_count--;
            if (sc_send_raw(b, it.cmd0, it.cmd1, it.body, it.blen) == 0)
                bs->sc_last_tx_ms = now_ms ? now_ms : 1ULL;
        }
    }

    if (bs->drv == M6_DRV_SOUNDCORE && !bs->sc_state_seen && !bs->sc_state_retried &&
        bs->open_ms && now_ms >= bs->open_ms + 1800ULL) {
        bs->sc_state_retried = true;
        printf("Soundcore: retrying initial 01 01 state query\n");
        fflush(stdout);
        (void)sc_send_paced(b, 0x01u, 0x01u, NULL, 0u, now_ms);
    }

    if (bs->drv == M6_DRV_SONY_V1 || bs->drv == M6_DRV_SONY_V2) {
        if (bs->sony_tx_inflight && bs->sony_tx_sent_ms &&
            now_ms >= bs->sony_tx_sent_ms + 800ULL) {
            if (bs->sony_tx_retries < 2u) {
                struct m6_rfcomm_dlc *d = find_vendor_dlc(b);
                bs->sony_tx_retries++;
                bs->sony_tx_sent_ms = now_ms ? now_ms : 1ULL;
                if (d) {
                    printf("Sony: ACK timeout, retry %u cmd=0x%02X seq=%u\n",
                           (unsigned)bs->sony_tx_retries,
                           (unsigned)(bs->sony_tx_cur.plen ? bs->sony_tx_cur.pay[0] : 0u),
                           (unsigned)bs->tx_seq);
                    fflush(stdout);
                    sony_send_raw_frame(b, d, bs->sony_tx_cur.dtype, bs->tx_seq,
                                        bs->sony_tx_cur.pay, bs->sony_tx_cur.plen);
                }
            } else {
                printf("Sony: ACK timeout giving up cmd=0x%02X seq=%u\n",
                       (unsigned)(bs->sony_tx_cur.plen ? bs->sony_tx_cur.pay[0] : 0u),
                       (unsigned)bs->tx_seq);
                fflush(stdout);
                bs->sony_tx_inflight = false;
                sony_tx_pump(b, now_ms);
            }
        } else if (!bs->sony_tx_inflight && bs->sony_txq_count > 0u) {
            sony_tx_pump(b, now_ms);
        }
    }

    if (!bs->anc_restored && bs->open_ms && now_ms >= bs->open_ms + 1500ULL &&
        b->caps.anc_modes[0] && b->prefs_path[0] && b->peer_mac[0]) {
        m6_brand_on_anc_reported(b, now_ms);
    }
}

bool m6_brand_has_pending_tx(const struct m6_bt_batt *b)
{
    return b && b->brand.active &&
           (b->brand.sc_txq_count > 0u ||
            b->brand.sony_tx_inflight ||
            b->brand.sony_txq_count > 0u);
}

static int brand_apply_anc(struct m6_bt_batt *b, int idx, bool save_pref, uint64_t now_ms)
{
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    enum m6_bt_driver_id drv = c->driver;
    int rc = -1;

    if (drv == M6_DRV_APPLE_AAP && idx >= 0 && idx <= 3) {
        rc = m6_batt_set_noise(b, idx + 1);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_SOUNDCORE) {
        if (c->sleep_is_a30) {
            uint8_t v = idx ? 1u : 0u;
            rc = sc_send_paced(b, 0x06u, 0x87u, &v, 1u, now_ms);
            if (rc == 0) c->anc_cur = idx ? 1 : 0;
        } else if (idx >= 0 && idx <= 2) {
            uint8_t pay[8];
            size_t plen = bs->sc_anc_raw_len >= 4u ? bs->sc_anc_raw_len : 4u;
            memset(pay, 0, sizeof pay);
            if (bs->sc_anc_raw_len) memcpy(pay, bs->sc_anc_raw, bs->sc_anc_raw_len);
            pay[0] = (uint8_t)idx;
            rc = sc_send_paced(b, 0x06u, 0x81u, pay, plen, now_ms);
            if (rc == 0) c->anc_cur = idx;
        }
    } else if ((drv == M6_DRV_SONY_V1 || drv == M6_DRV_SONY_V2) && idx >= 0 && idx <= 1) {
        bool is_v2 = (drv == M6_DRV_SONY_V2);
        uint8_t typ = bs->sony_ncasm_type ? bs->sony_ncasm_type : (is_v2 ? 0x17u : 0x02u);
        uint8_t lvl = bs->sony_ambient_lvl_set ? bs->sony_ambient_lvl : 12u;
        if (is_v2 && lvl < 1u) lvl = 1u;
        if (lvl > 20u) lvl = 20u;
        uint8_t eff = (is_v2 && typ == 0x22u) ? ((idx == 1) ? 1u : 0u) : 1u;
        uint8_t mode = (idx == 1) ? 1u : 0u;
        uint8_t voice = bs->sony_voice_focus ? 1u : 0u;
        if (is_v2 && (typ == 0x17u || typ == 0x18u || typ == 0x15u)) {
            uint8_t pay[7] = { 0x68u, typ, 0x01u, eff, mode, voice, lvl };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, sizeof pay, now_ms);
        } else if (is_v2 && typ == 0x19u) {
            uint8_t pay[9] = { 0x68u, 0x19u, 0x01u, eff, mode, voice, lvl,
                               bs->sony_na_auto, bs->sony_na_sens };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, sizeof pay, now_ms);
        } else if (is_v2 && (typ == 0x13u || typ == 0x14u)) {
            uint8_t nc_val = (idx == 0) ? (typ == 0x14u ? 2u : 1u) : 0u;
            uint8_t pay[7] = { 0x68u, typ, 0x01u, eff, nc_val, voice, lvl };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, sizeof pay, now_ms);
        } else if (is_v2 && typ == 0x16u) {
            uint8_t nc_val = (idx == 0) ? 2u : 0u;
            uint8_t pay[8] = { 0x68u, 0x16u, 0x01u, eff, mode, nc_val, voice, lvl };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, sizeof pay, now_ms);
        } else if (is_v2 && typ == 0x22u) {
            uint8_t pay[6] = { 0x68u, 0x22u, 0x01u, eff, voice, lvl };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, sizeof pay, now_ms);
        } else {
            uint8_t pay[8] = {
                0x68u, 0x02u, eff,
                0x02u, (uint8_t)(idx == 0 ? 2u : 0u),
                0x02u, voice, lvl
            };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, sizeof pay, now_ms);
        }
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_SAMSUNG && idx >= 0 && idx <= 2) {
        uint8_t m = (uint8_t)idx;
        rc = sam_send(b, 120u, &m, 1u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_BOSE) {
        if (bs->bose_has_cnc) {
            uint8_t pay[2] = { (uint8_t)(c->anc_level >= 0 ? c->anc_level : 10), (uint8_t)(idx ? 1u : 0u) };
            rc = bose_send(b, 1u, 5u, 2u, pay, 2u);
        } else {
            uint8_t m = (uint8_t)(idx >= 0 && idx <= 3 ? idx : 0);
            rc = bose_send(b, 1u, 6u, 2u, &m, 1u);
        }
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_NOTHING && idx >= 0 && idx <= 5) {
        static const uint8_t map[6] = { 5u, 7u, 3u, 2u, 1u, 4u };
        uint8_t pay[3] = { 0x01u, map[idx], 0x00u };
        rc = nothing_send(b, 0xF00Fu, pay, 3u);
        if (rc == 0) c->anc_cur = idx;
    } else if ((drv == M6_DRV_HUAWEI || drv == M6_DRV_HONOR) && idx >= 0 && idx <= 2) {
        uint8_t pay[4] = { 0x01u, 0x02u, (uint8_t)idx, bs->hw_anc_lvl };
        rc = mbb_send(b, 0x2Bu, 0x04u, pay, 4u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_SOUNDPEATS && idx >= 0 && idx <= 3) {
        uint8_t m = (uint8_t)idx;
        rc = gaia_send(b, 0x04u, 0x000Au, 0x0311u, &m, 1u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_SENNHEISER_G3 && idx >= 0 && idx <= 2) {
        uint8_t anc_on = (idx == 1) ? 1u : 0u;
        uint8_t tr_on  = (idx == 2) ? 1u : 0u;
        rc = gaia_send(b, 0x03u, 0x0495u, (uint16_t)((13u << 9) | 0x01u), &anc_on, 1u);
        gaia_send(b, 0x03u, 0x0495u, (uint16_t)((12u << 9) | 0x01u), &tr_on, 1u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_AUDIOTECHNICA && idx >= 0 && idx <= 2) {
        uint8_t m = (uint8_t)idx;
        rc = gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x71u << 9) | 0x02u), &m, 1u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_ONEPLUS && idx >= 0 && idx <= 2) {
        static const uint8_t map[3] = { 1u, 4u, 2u };
        uint8_t pay[3] = { 0x01u, 0x01u, map[idx] };
        rc = opo_send(b, 0x0404u, pay, 3u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_EDIFIER && idx >= 0 && idx <= 2) {
        uint8_t pay[2] = { 0x00u, (uint8_t)idx };
        rc = edifier_send(b, 193u, pay, 2u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_XIAOMI && idx >= 0 && idx <= 2) {
        uint8_t pay[3] = { 0x02u, 0x04u, (uint8_t)idx };
        rc = xiaomi_send(b, 0x08u, pay, 3u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_EARFUN && idx >= 0 && idx <= 3) {
        uint8_t m = (uint8_t)(idx + 1);
        rc = earfun_send(b, 0x2085u, &m, 1u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_JBL && idx >= 0 && idx <= 3) {
        uint8_t m = (uint8_t)idx;
        rc = jbl_send(b, 0x25u, &m, 1u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_TECHNICS && idx >= 0 && idx <= 2) {
        uint8_t lvl = (uint8_t)(c->anc_level >= 1 && c->anc_level <= 100 ? c->anc_level : 70);
        uint8_t pay[4] = { 11u, (uint8_t)idx, lvl, lvl };
        rc = technics_send(b, 0xF001u, pay, 4u);
        if (rc == 0) c->anc_cur = idx;
    } else if (drv == M6_DRV_1MORE && idx >= 0 && idx <= 2) {
        uint8_t m = (uint8_t)idx;
        rc = onemore_send(b, 0x004Au, &m, 1u);
        if (rc == 0) c->anc_cur = idx;
    }

    if (rc == 0 && save_pref) {
        bs->anc_restored = true;
        if (b->prefs_path[0] && b->peer_mac[0])
            m6_brand_prefs_save_anc(b->prefs_path, b->peer_mac, c->anc_cur >= 0 ? c->anc_cur : idx);
    }
    return rc;
}

int m6_brand_handle_ctl(struct m6_bt_batt *b, const char *cmd, uint64_t now_ms)
{
    if (!b || !cmd || !cmd[0])
        return -1;
    struct m6_bt_brand_state *bs = &b->brand;
    struct m6_bt_caps *c = &b->caps;
    enum m6_bt_driver_id drv = c->driver;
    if (now_ms)
        bs->sc_now_ms = now_ms;

    int rc = -1;
    if (strncmp(cmd, "anc ", 4) == 0) {
        int idx = atoi(cmd + 4);
        rc = brand_apply_anc(b, idx, true, now_ms);
    } else if (strncmp(cmd, "anc_level ", 10) == 0) {
        int val = atoi(cmd + 10);
        if (val < c->anc_level_min) val = c->anc_level_min;
        if (val > c->anc_level_max) val = c->anc_level_max;
        if (drv == M6_DRV_APPLE_AAP) {
            rc = aap_send_ctrl(b, 0x2Eu, (uint8_t)val);
            if (rc == 0) { bs->aap_adaptive_lvl = val; c->anc_level = val; }
        } else if (drv == M6_DRV_SONY_V1 || drv == M6_DRV_SONY_V2) {
            bs->sony_ambient_lvl = (uint8_t)val;
            bs->sony_ambient_lvl_set = true;
            c->anc_level = val;
            rc = brand_apply_anc(b, 1, true, now_ms);
        } else if (drv == M6_DRV_BOSE && bs->bose_has_cnc) {
            uint8_t pay[2] = { (uint8_t)val, 1u };
            rc = bose_send(b, 1u, 5u, 2u, pay, 2u);
            if (rc == 0) { c->anc_level = val; c->anc_cur = 1; }
        } else if (drv == M6_DRV_TECHNICS) {
            c->anc_level = val;
            char tmp[16];
            snprintf(tmp, sizeof tmp, "anc %d", c->anc_cur >= 0 ? c->anc_cur : 1);
            rc = m6_brand_handle_ctl(b, tmp, now_ms);
        }
    } else if (strncmp(cmd, "eq ", 3) == 0) {
        int idx = atoi(cmd + 3);
        if (drv == M6_DRV_SOUNDCORE && idx >= 0 && idx < SC_EQ_PRESET_COUNT) {
            /* 02 83: preset_le16 + 10B curve + 10B DRC (flat 120, 120..0) */
            uint8_t pay[22];
            wr_le16(&pay[0], SC_EQ_PRESETS[idx].id);
            memcpy(&pay[2], SC_EQ_PRESETS[idx].bands, 8u);
            pay[10] = 120u; pay[11] = 0u;
            memcpy(&pay[12], SC_EQ_PRESETS[idx].bands, 8u);
            pay[20] = 120u; pay[21] = 0u;
            rc = m6_brand_sc_send(b, 0x02u, 0x83u, pay, sizeof pay);
            if (rc == 0) c->eq_cur = idx;
        } else if ((drv == M6_DRV_SONY_V1 || drv == M6_DRV_SONY_V2) && idx >= 0 && idx <= 8) {
            bool is_v2 = (drv == M6_DRV_SONY_V2);
            uint8_t pay[4] = { 0x58u, bs->sony_eq_type, SONY_EQ_IDS[idx], 0x00u };
            rc = sony_send_cmd_at(b, 0x0Cu, pay, 4u, now_ms);
            if (rc == 0) {
                c->eq_cur = idx;
                if (is_v2) {
                    uint8_t q[2] = { 0x56u, bs->sony_eq_type };
                    (void)sony_send_cmd_at(b, 0x0Cu, q, 2u, now_ms);
                }
            }
        } else if (drv == M6_DRV_SAMSUNG && idx >= 0 && idx <= 5) {
            if (bs->sam_legacy) {
                uint8_t pay[2] = { (uint8_t)(idx > 0 ? 1u : 0u), (uint8_t)(idx > 0 ? idx + 4 : 5) };
                rc = sam_send(b, 134u, pay, 2u);
            } else {
                uint8_t pay = (uint8_t)idx;
                rc = sam_send(b, 134u, &pay, 1u);
            }
            if (rc == 0) c->eq_cur = idx;
        } else if (drv == M6_DRV_NOTHING && idx >= 0 && idx <= 3) {
            uint8_t pay[2] = { (uint8_t)idx, 0x00u };
            rc = nothing_send(b, 0xF010u, pay, 2u);
            if (rc == 0) c->eq_cur = idx;
        } else if (drv == M6_DRV_ONEPLUS && idx >= 0 && idx <= 3) {
            uint8_t p = (uint8_t)idx;
            rc = opo_send(b, 0x0406u, &p, 1u);
            if (rc == 0) c->eq_cur = idx;
        } else if (drv == M6_DRV_EDIFIER && idx >= 0 && idx <= 3) {
            uint8_t p = (uint8_t)idx;
            rc = edifier_send(b, 212u, &p, 1u);
            if (rc == 0) c->eq_cur = idx;
        } else if (drv == M6_DRV_XIAOMI && idx >= 0 && idx <= 4) {
            static const uint8_t map[5] = { 0u, 1u, 5u, 6u, 11u };
            uint8_t pay[5] = { bs->tx_seq++, 0x00u, 7u, 0x01u, map[idx] };
            rc = xiaomi_send(b, 0xF2u, pay, sizeof pay);
            if (rc == 0) c->eq_cur = idx;
        }
    } else if (strncmp(cmd, "sw ", 3) == 0) {
        char id[24] = "";
        int val = 0;
        if (sscanf(cmd + 3, "%23s %d", id, &val) == 2) {
            uint8_t v = val ? 1u : 0u;
            if (drv == M6_DRV_APPLE_AAP) {
                uint8_t cid = 0;
                if (strcmp(id, "ear_det") == 0) { cid = 0x0Au; bs->aap_ear_det = v != 0; }
                else if (strcmp(id, "conv_aware") == 0) { cid = 0x28u; bs->aap_conv_aware = v != 0; }
                else if (strcmp(id, "pers_vol") == 0) { cid = 0x26u; bs->aap_pers_vol = v != 0; }
                else if (strcmp(id, "one_bud_anc") == 0) { cid = 0x1Bu; bs->aap_one_bud_anc = v != 0; }
                else if (strcmp(id, "vol_swipe") == 0) { cid = 0x25u; bs->aap_vol_swipe = v != 0; }
                if (cid) rc = aap_send_ctrl(b, cid, v ? 0x01u : 0x02u);
            } else if (drv == M6_DRV_SOUNDCORE) {
                if (strcmp(id, "game") == 0) rc = m6_brand_sc_send(b, 0x01u, 0x87u, &v, 1u);
                else if (strcmp(id, "wear") == 0) rc = m6_brand_sc_send(b, 0x01u, 0x81u, &v, 1u);
                else if (strcmp(id, "touch_tone") == 0) rc = m6_brand_sc_send(b, 0x01u, 0x83u, &v, 1u);
                else if (strcmp(id, "touch_lock") == 0) rc = m6_brand_sc_send(b, 0x10u, 0x94u, &v, 1u);
                else if (strcmp(id, "multipoint") == 0) rc = m6_brand_sc_send(b, 0x0Bu, 0x84u, &v, 1u);
                else if (strcmp(id, "low_batt") == 0) rc = m6_brand_sc_send(b, 0x10u, 0x82u, &v, 1u);
                else if (strcmp(id, "auto_off_tone") == 0) rc = m6_brand_sc_send(b, 0x10u, c->sleep_is_a30 ? 0x9Eu : 0x77u, &v, 1u);
                else if (strcmp(id, "mode_tone") == 0) rc = m6_brand_sc_send(b, 0x10u, c->sleep_is_a30 ? 0x9Fu : 0x75u, &v, 1u);
                else if (strcmp(id, "calls_bt") == 0) rc = m6_brand_sc_send(b, 0x10u, 0x75u, &v, 1u);
                else if (strcmp(id, "anc_tone") == 0) rc = m6_brand_sc_send(b, 0x10u, 0x77u, &v, 1u);
            } else if (drv == M6_DRV_SONY_V1 || drv == M6_DRV_SONY_V2) {
                bool is_v2 = (drv == M6_DRV_SONY_V2);
                if (strcmp(id, "voice_focus") == 0) {
                    bs->sony_voice_focus = (v != 0);
                    rc = brand_apply_anc(b, 1, true, now_ms);
                } else if (strcmp(id, "dsee") == 0) {
                    if (is_v2) {
                        uint8_t pay[3] = { 0xE8u, 0x01u, v ? 0x01u : 0x00u };
                        rc = sony_send_cmd_at(b, 0x0Cu, pay, 3u, now_ms);
                    } else {
                        uint8_t pay[3] = { 0x18u, 0x00u, v };
                        rc = sony_send_cmd_at(b, 0x0Cu, pay, 3u, now_ms);
                    }
                } else if (is_v2 && strcmp(id, "speak_to_chat") == 0) {
                    uint8_t pay[4] = { 0xF8u, 0x0Cu, v ? 0x00u : 0x01u, 0x01u };
                    rc = sony_send_cmd_at(b, 0x0Cu, pay, 4u, now_ms);
                    if (rc == 0) bs->sony_stc_on = (v != 0);
                } else if (is_v2 && strcmp(id, "wear") == 0) {
                    uint8_t pay[3] = { 0xF8u, 0x01u, v ? 0x00u : 0x01u };
                    rc = sony_send_cmd_at(b, 0x0Cu, pay, 3u, now_ms);
                    if (rc == 0) bs->sony_wear_on = (v != 0);
                }
            } else if (drv == M6_DRV_SAMSUNG) {
                if (strcmp(id, "touch_lock") == 0) rc = sam_send(b, 144u, &v, 1u);
                else if (strcmp(id, "seamless") == 0) { uint8_t inv = v ? 0u : 1u; rc = sam_send(b, 175u, &inv, 1u); }
                else if (strcmp(id, "game") == 0) { uint8_t g = v ? 0x11u : 0x01u; rc = sam_send(b, 135u, &g, 1u); }
            } else if (drv == M6_DRV_BOSE) {
                if (strcmp(id, "voice_prompts") == 0) {
                    uint8_t nb = (uint8_t)((bs->bose_voice_raw & ~0x20u) | (v ? 0x20u : 0x00u));
                    rc = bose_send(b, 1u, 3u, 2u, &nb, 1u);
                } else if (strcmp(id, "multipoint") == 0) {
                    rc = bose_send(b, 1u, 10u, 2u, &v, 1u);
                }
            } else if (drv == M6_DRV_NOTHING) {
                if (strcmp(id, "low_lag") == 0) { uint8_t p[2] = { (uint8_t)(v ? 1u : 2u), 0u }; rc = nothing_send(b, 0xF040u, p, 2u); }
                else if (strcmp(id, "in_ear") == 0) { uint8_t p[3] = { 1u, 1u, v }; rc = nothing_send(b, 0xF004u, p, 3u); }
                else if (strcmp(id, "dual") == 0) rc = nothing_send(b, 0xF01Au, &v, 1u);
            } else if (drv == M6_DRV_HUAWEI || drv == M6_DRV_HONOR) {
                uint8_t tlv[3] = { 0x01u, 0x01u, v };
                if (strcmp(id, "wear") == 0) rc = mbb_send(b, 0x2Bu, 0x10u, tlv, 3u);
                else if (strcmp(id, "multipoint") == 0) rc = mbb_send(b, 0x2Bu, 0x2Fu, tlv, 3u);
                else if (strcmp(id, "game") == 0) rc = mbb_send(b, 0x2Bu, 0x71u, tlv, 3u);
            } else if (drv == M6_DRV_SOUNDPEATS) {
                if (strcmp(id, "game") == 0) rc = gaia_send(b, 0x04u, 0x000Au, 0x030Fu, &v, 1u);
                else if (strcmp(id, "multipoint") == 0) rc = gaia_send(b, 0x04u, 0x000Au, 0x0315u, &v, 1u);
                else if (strcmp(id, "ldac") == 0) rc = gaia_send(b, 0x04u, 0x000Au, 0x0339u, &v, 1u);
            } else if (drv == M6_DRV_AUDIOTECHNICA) {
                if (strcmp(id, "low_lag") == 0) rc = gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x70u << 9) | 0x12u), &v, 1u);
                else if (strcmp(id, "wear") == 0) rc = gaia_send(b, 0x03u, 0x0618u, (uint16_t)((0x70u << 9) | 0x17u), &v, 1u);
            } else if (drv == M6_DRV_ONEPLUS) {
                uint8_t p[2] = { (uint8_t)(strcmp(id, "game") == 0 ? 1u : 2u), v };
                rc = opo_send(b, 0x0403u, p, 2u);
            } else if (drv == M6_DRV_EDIFIER) {
                if (strcmp(id, "multipoint") == 0) rc = edifier_send(b, 125u, &v, 1u);
                else if (strcmp(id, "in_ear") == 0) rc = edifier_send(b, 252u, &v, 1u);
                else if (strcmp(id, "wind") == 0) rc = edifier_send(b, 93u, &v, 1u);
                else if (strcmp(id, "ldac") == 0) rc = edifier_send(b, 73u, &v, 1u);
            } else if (drv == M6_DRV_XIAOMI) {
                uint8_t cid = (strcmp(id, "low_lag") == 0) ? 47u : 36u;
                uint8_t p[5] = { bs->tx_seq++, 0x00u, cid, 0x01u, v };
                rc = xiaomi_send(b, 0xF2u, p, sizeof p);
            } else if (drv == M6_DRV_EARFUN) {
                uint8_t ef = v ? 2u : 1u;
                if (strcmp(id, "game") == 0) rc = earfun_send(b, 0x2035u, &ef, 1u);
                else if (strcmp(id, "multipoint") == 0) rc = earfun_send(b, 0x2145u, &ef, 1u);
                else if (strcmp(id, "spatial") == 0) rc = earfun_send(b, 0x2195u, &ef, 1u);
            }
            if (rc == 0)
                m6_bt_caps_set_switch(c, id, NULL, v != 0);
        }
    } else if (strncmp(cmd, "act ", 4) == 0) {
        const char *id = cmd + 4;
        if (drv == M6_DRV_SOUNDCORE) {
            uint8_t p[3] = { 0u, 0u, 0u };
            if (strcmp(id, "find_l") == 0) { p[0] = 1u; rc = m6_brand_sc_send(b, 0x10u, 0x89u, p, 3u); }
            else if (strcmp(id, "find_r") == 0) { p[1] = 1u; rc = m6_brand_sc_send(b, 0x10u, 0x89u, p, 3u); }
            else if (strcmp(id, "find_stop") == 0) { rc = m6_brand_sc_send(b, 0x10u, 0x89u, p, 3u); }
        } else if (drv == M6_DRV_SAMSUNG) {
            if (strcmp(id, "find_start") == 0) rc = sam_send(b, 160u, NULL, 0u);
            else if (strcmp(id, "find_stop") == 0) rc = sam_send(b, 161u, NULL, 0u);
        } else if (drv == M6_DRV_NOTHING) {
            uint8_t p[2] = { 0u, 0u };
            if (strcmp(id, "ring_l") == 0) { p[0] = 2u; p[1] = 1u; rc = nothing_send(b, 0xF002u, p, 2u); }
            else if (strcmp(id, "ring_r") == 0) { p[0] = 3u; p[1] = 1u; rc = nothing_send(b, 0xF002u, p, 2u); }
            else if (strcmp(id, "ring_stop") == 0) { p[0] = 0u; p[1] = 0u; rc = nothing_send(b, 0xF002u, p, 2u); }
        } else if (drv == M6_DRV_HUAWEI || drv == M6_DRV_HONOR) {
            uint8_t p[6] = { 0x01u, 0x01u, 0x01u, 0x02u, 0x01u, 0x01u };
            if (strcmp(id, "find_l") == 0) { p[2] = 1u; p[5] = 1u; rc = mbb_send(b, 0x2Bu, 0x73u, p, 6u); }
            else if (strcmp(id, "find_r") == 0) { p[2] = 2u; p[5] = 1u; rc = mbb_send(b, 0x2Bu, 0x73u, p, 6u); }
            else if (strcmp(id, "find_stop") == 0) { p[2] = 1u; p[5] = 0u; rc = mbb_send(b, 0x2Bu, 0x73u, p, 6u); p[2] = 2u; mbb_send(b, 0x2Bu, 0x73u, p, 6u); }
        } else if (drv == M6_DRV_ONEPLUS) {
            uint8_t on = 1u;
            rc = opo_send(b, 0x0400u, &on, 1u);
        }
    } else if (drv == M6_DRV_SOUNDCORE && c->sleep_supported) {
        if (strncmp(cmd, "sleep_mode ", 11) == 0) {
            uint8_t m = atoi(cmd + 11) ? 1u : 0u;
            rc = m6_brand_sc_send(b, 0x01u, 0xA9u, &m, 1u);
            if (rc == 0) c->sleep_mode = m;
        } else if (strncmp(cmd, "sleep_default ", 14) == 0) {
            uint8_t m = atoi(cmd + 14) ? 1u : 0u;
            rc = m6_brand_sc_send(b, 0x10u, 0x95u, &m, 1u);
            if (rc == 0) c->sleep_default = m;
        } else if (strncmp(cmd, "sleep_vol ", 10) == 0) {
            int pct = atoi(cmd + 10);
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            uint8_t raw = sc_sleep_vol_pct_to_raw(c->sleep_is_a30, pct);
            rc = sc_send_paced(b, 0x13u, 0x05u, &raw, 1u, now_ms);
            if (rc == 0) {
                c->sleep_vol = sc_sleep_vol_raw_to_pct(c->sleep_is_a30, raw);
                printf("Soundcore: set sleep_vol pct=%d -> raw=%u (shown=%d%%)\n",
                       pct, (unsigned)raw, c->sleep_vol);
                fflush(stdout);
            }
        } else if (strncmp(cmd, "sleep_play ", 11) == 0) {
            unsigned slot = 0, play = 0;
            if (sscanf(cmd + 11, "%u %u", &slot, &play) == 2) {
                if (bs->sc_slot_n > 0) {
                    bool found = false;
                    for (uint8_t k = 0; k < bs->sc_slot_n; k++) {
                        if (bs->sc_slots[k] == (uint8_t)slot) { found = true; break; }
                    }
                    if (!found) {
                        printf("Soundcore: remapping sleep_play slot %u -> %u\n",
                               slot, (unsigned)bs->sc_slots[0]);
                        fflush(stdout);
                        slot = bs->sc_slots[0];
                    }
                } else {
                    /* Inventory not received yet: query 13 01 right after so real slot IDs load */
                    (void)sc_send_paced(b, 0x13u, 0x01u, NULL, 0u, now_ms);
                }
                if (c->sleep_is_a30 && c->sleep_mode == 0u) {
                    if (play) {
                        /* Sleep A30 ignores 13 02 while in Bluetooth mode; switch to
                         * Sleep (Local) mode which starts local playback directly. */
                        uint8_t sm = 1u;
                        rc = sc_send_paced(b, 0x01u, 0xA9u, &sm, 1u, now_ms);
                        if (rc == 0) {
                            c->sleep_mode = 1u;
                            c->sleep_playing = true;
                            if ((uint8_t)slot != c->sleep_slot) {
                                uint8_t p[2] = { (uint8_t)slot, 1u };
                                (void)sc_send_paced(b, 0x13u, 0x02u, p, 2u, now_ms);
                                c->sleep_slot = (uint8_t)slot;
                            }
                        }
                    } else {
                        c->sleep_playing = false;
                        rc = 0;
                    }
                } else {
                    uint8_t p[2] = { (uint8_t)slot, play ? 1u : 0u };
                    rc = sc_send_paced(b, 0x13u, 0x02u, p, 2u, now_ms);
                    if (rc == 0) { c->sleep_slot = (uint8_t)slot; c->sleep_playing = (play != 0); }
                }
            }
        } else if (strncmp(cmd, "sleep_timer ", 12) == 0) {
            unsigned on = 0, mins = 0, post = 0;
            int n = sscanf(cmd + 12, "%u %u %u", &on, &mins, &post);
            if (n >= 2) {
                if (mins > c->sleep_timer_max && c->sleep_timer_max > 0u)
                    mins = c->sleep_timer_max;
                if (mins == 0u) mins = 30u;
                uint8_t flag = (n >= 3) ? (post ? 1u : 0u) : c->sleep_post_action;
                uint8_t mode_byte = c->sleep_is_a30 ? (on ? 1u : 0u) : (on ? 1u : 2u);
                uint8_t p[4];
                p[0] = mode_byte;
                wr_le16(&p[1], (uint16_t)mins);
                p[3] = flag;
                rc = m6_brand_sc_send(b, 0x15u, 0x85u, p, 4u);
                if (rc == 0) {
                    c->sleep_timer_on = (on != 0);
                    c->sleep_timer_min = (uint16_t)mins;
                    c->sleep_post_action = flag;
                    c->sleep_timer_left_s = on ? (uint32_t)mins * 60u : 0u;
                }
            }
        } else if (strncmp(cmd, "sleep_post_action ", 18) == 0) {
            uint8_t act = atoi(cmd + 18) ? 1u : 0u;
            if (c->sleep_is_a30) {
                uint8_t p[4] = { 0xFFu, 0xFFu, 0xFFu, act };
                rc = m6_brand_sc_send(b, 0x15u, 0x85u, p, 4u);
            } else {
                uint8_t p[4];
                p[0] = c->sleep_timer_on ? 1u : 2u;
                wr_le16(&p[1], c->sleep_timer_min ? c->sleep_timer_min : 30u);
                p[3] = act;
                rc = m6_brand_sc_send(b, 0x15u, 0x85u, p, 4u);
            }
            if (rc == 0) c->sleep_post_action = act;
        } else if (strncmp(cmd, "sleep_auto_switch ", 18) == 0) {
            uint8_t on = atoi(cmd + 18) ? 1u : 0u;
            rc = m6_brand_sc_send(b, 0x15u, 0x8Fu, &on, 1u);
            if (rc == 0) c->sleep_auto_switch = (on != 0);
        } else if (strncmp(cmd, "alarm_set ", 10) == 0) {
            unsigned id = 0, en = 0, mins = 0, days = 0, tune = 0, vol = 50, snz = 0;
            if (sscanf(cmd + 10, "%u %u %u %u %u %u %u",
                       &id, &en, &mins, &days, &tune, &vol, &snz) >= 5 &&
                id < M6_BT_MAX_ALARMS && id < c->alarm_max) {
                if (vol > 100u) vol = 100u;
                sc_sync_clock(b);
                uint8_t p[8];
                p[0] = (uint8_t)id;
                p[1] = en ? 1u : 0u;
                wr_le16(&p[2], (uint16_t)(mins % 1440u));
                p[4] = (uint8_t)(days & 0xFEu);
                p[5] = (uint8_t)(tune & 0x03u);
                p[6] = c->alarm_has_vol ? (uint8_t)vol : 50u;
                p[7] = c->alarm_has_snooze ? (uint8_t)snz : 0u;
                rc = sc_send_paced(b, 0x14u, 0x81u, p, sizeof p, now_ms);
                if (rc == 0) {
                    (void)sc_send_paced(b, 0x14u, 0x01u, NULL, 0u, now_ms);
                    c->alarms[id].present = true;
                    c->alarms[id].id = (uint8_t)id;
                    c->alarms[id].enabled = (en != 0);
                    c->alarms[id].minutes = (uint16_t)(mins % 1440u);
                    c->alarms[id].days_mask = p[4];
                    c->alarms[id].tune = p[5];
                    c->alarms[id].volume = p[6];
                    c->alarms[id].snooze_min = p[7];
                }
            }
        } else if (strncmp(cmd, "alarm_del ", 10) == 0) {
            unsigned id = (unsigned)atoi(cmd + 10);
            if (id < M6_BT_MAX_ALARMS) {
                uint8_t p = (uint8_t)id;
                rc = sc_send_paced(b, 0x14u, 0x82u, &p, 1u, now_ms);
                if (rc == 0) {
                    (void)sc_send_paced(b, 0x14u, 0x01u, NULL, 0u, now_ms);
                    c->alarms[id].present = false;
                }
            }
        } else if (strncmp(cmd, "sleep_upload ", 13) == 0) {
            unsigned ch[7] = { 0 }, tone = 80, master = 80, dur = 60, slot = 0;
            int n = sscanf(cmd + 13, "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
                           &ch[0], &ch[1], &ch[2], &ch[3], &ch[4], &ch[5], &ch[6],
                           &tone, &master, &dur, &slot);
            if (n >= 9) {
                struct m6_bes_nw_params np;
                memset(&np, 0, sizeof np);
                for (int i = 0; i < 7; i++) np.ch[i] = (uint8_t)(ch[i] > 100u ? 100u : ch[i]);
                np.tone = (uint8_t)(tone > 100u ? 100u : tone);
                np.master = (uint8_t)(master > 100u ? 100u : master);
                np.dur_s = (n >= 10 && dur >= 5u && dur <= 60u) ? (uint8_t)dur : 60u;
                np.slot = (n >= 11 && slot <= 1u) ? (uint8_t)slot : 0u;
                rc = m6_batt_start_bes_upload(b, &np, "NoiseWall", now_ms);
            }
        } else if (strcmp(cmd, "sleep_upload_cancel") == 0) {
            m6_batt_cancel_bes_upload(b);
            rc = 0;
        }
    }

    if (strcmp(cmd, "refresh") == 0 && drv == M6_DRV_SOUNDCORE) {
        sc_on_open(b);
        rc = 0;
    }

    if (rc == 0)
        caps_notify(b);
    return rc;
}
