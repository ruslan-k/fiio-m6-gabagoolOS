/*
 * Clean-room multi-brand Classic Bluetooth headphone control & telemetry engine
 * for FiiO M6 (GPLv2+ C11).
 *
 * Supported Classic BT families:
 *   - Apple AirPods / Beats (L2CAP PSM 0x1001 AAP)
 *   - Anker Soundcore (RFCOMM 0CF12D31-... / SPP + Sleep A20/A30/4 + BES upload)
 *   - Sony MDR v1 & v2 (RFCOMM 96CC203E-... / 956C7B26-...)
 *   - Samsung Galaxy Buds (RFCOMM 2E73A4AD-... / 00001102-... / SPP)
 *   - Bose BMAP (RFCOMM SPP / 00000000-DECA-FADE-...)
 *   - Nothing / CMF (RFCOMM AEAC4A03-...)
 *   - Huawei & Honor MBB (RFCOMM SPP, name-gated)
 *   - Qualcomm GAIA v3/v4: Sennheiser (A2129FF3-...), SoundPEATS (SPP),
 *     Audio-Technica (00001107-... / SPP), Moondrop (SPP)
 *   - OnePlus / OPPO / realme OPOv1 (RFCOMM 0000079A-... / 00001107-...)
 *   - Edifier (RFCOMM EDF00000-...)
 *   - Xiaomi / Redmi / POCO RCSP (RFCOMM 0000FD2D-... / SPP)
 *   - EarFun (RFCOMM SPP, name-gated)
 *   - JBL Harman Classic, Technics Airoha RACE, 1MORE (RFCOMM SPP/vendor)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_BRANDS_H
#define M6_BT_BRANDS_H

#include "m6_bt_ctl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct m6_bt_batt;
struct m6_rfcomm_dlc;

/* Per-connection multi-brand driver runtime state (embedded in struct m6_bt_batt) */
struct m6_bt_brand_state {
    enum m6_bt_driver_id drv;
    bool     active;
    uint8_t  rx_buf[512];
    size_t   rx_len;

    /* Framing sequence counters */
    uint8_t  tx_seq;
    uint8_t  last_rx_seq;
    bool     has_rx_seq;
    uint16_t seq16;

    /* Soundcore cached state for read-modify-write packets */
    uint8_t  sc_anc_raw[8];
    uint8_t  sc_anc_raw_len;
    bool     sc_is_sleep_a20;
    bool     sc_is_sleep_a30;
    bool     sc_is_sleep_4;
    uint8_t  sc_timer_flag;
    uint8_t  sc_a30_anc;

    /* Sony cached state */
    uint8_t  sony_ncasm_type;
    bool     sony_voice_focus;
    uint8_t  sony_ambient_lvl;

    /* Samsung cached state */
    bool     sam_legacy;

    /* Bose cached state */
    bool     bose_has_cnc;
    uint8_t  bose_cnc_max;
    uint8_t  bose_voice_raw;

    /* Huawei/Honor cached state */
    uint8_t  hw_anc_mode;
    uint8_t  hw_anc_lvl;

    /* Qualcomm GAIA vendor ID */
    uint16_t gaia_vendor;
    uint8_t  gaia_ver;

    /* Apple AAP cached switches */
    bool     aap_ear_det;
    bool     aap_one_bud_anc;
    bool     aap_vol_swipe;
    bool     aap_pers_vol;
    bool     aap_conv_aware;
    bool     aap_off_mode;
    int      aap_adaptive_lvl;
};

/* Match a 16-byte big-endian SDP UUID to a dedicated vendor driver (M6_DRV_NONE if generic/unknown). */
enum m6_bt_driver_id m6_brand_match_uuid128(const uint8_t uuid[16],
                                            const char *peer_name,
                                            uint32_t *model_hint_out);

/* Match a peer Bluetooth name to an SPP-based brand driver (M6_DRV_NONE if unknown). */
enum m6_bt_driver_id m6_brand_match_spp_name(const char *peer_name);

/* Check if a 16-byte UUID is the Soundcore BES Audio Upload UUID (66666666-...). */
bool m6_brand_is_bes_uuid128(const uint8_t uuid[16]);

/* Lifecycle hooks called from m6_bt_batt.c */
void m6_brand_reset(struct m6_bt_brand_state *bs);
void m6_brand_on_open(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, enum m6_bt_driver_id drv);
void m6_brand_on_data(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                      const uint8_t *data, size_t len);

/* Apple AAP L2CAP integration (populates universal caps & handles extended commands) */
void m6_brand_aap_on_data(struct m6_bt_batt *b, const uint8_t *p, size_t n);

/* Execute a single-line control request from /usr/data/m6-bt-ctl.req.
 * Returns 0 if handled, -1 on error/unsupported. */
int  m6_brand_handle_ctl(struct m6_bt_batt *b, const char *cmd, uint64_t now_ms);

/* Sync non-vendor telemetry (Fast Pair / HFP / BLE BAS) into caps for gear UI display */
void m6_brand_sync_generic_caps(struct m6_bt_batt *b);

/* Helper exposed for Soundcore tests */
int  m6_brand_sc_send(struct m6_bt_batt *b, uint8_t cmd0, uint8_t cmd1,
                      const uint8_t *body, size_t blen);

#endif /* M6_BT_BRANDS_H */
