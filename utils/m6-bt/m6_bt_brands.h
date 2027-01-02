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

#define M6_SC_TXQ_CAP 16
#define M6_SONY_TXQ_CAP 16

struct m6_sc_tx_item {
    uint8_t cmd0;
    uint8_t cmd1;
    uint8_t blen;
    uint8_t body[64];
};

struct m6_sony_tx_item {
    uint8_t dtype;
    uint8_t plen;
    uint8_t pay[32];
};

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

    /* Per-MAC Noise Control auto-restore tracking */
    bool     anc_restored;
    uint64_t open_ms;

    /* Soundcore cached state for read-modify-write packets */
    uint8_t  sc_anc_raw[8];
    uint8_t  sc_anc_raw_len;
    bool     sc_is_sleep_a20;
    bool     sc_is_sleep_a30;
    bool     sc_is_sleep_4;
    uint8_t  sc_timer_flag;
    uint8_t  sc_a30_anc;
    bool     sc_tws_known;
    uint8_t  sc_tws_host;
    bool     sc_tws_both;
    uint8_t  sc_slots[8];
    uint8_t  sc_slot_n;
    bool     sc_state_seen;
    bool     sc_state_retried;

    /* Soundcore paced TX queue (avoids 0 ms bursts dropped by BES firmware) */
    struct m6_sc_tx_item sc_txq[M6_SC_TXQ_CAP];
    uint8_t  sc_txq_head;
    uint8_t  sc_txq_count;
    uint64_t sc_last_tx_ms;
    uint64_t sc_now_ms;

    /* Sony cached state */
    uint8_t  sony_ncasm_type;
    uint8_t  sony_eq_type;
    bool     sony_has_support;
    bool     sony_has_dsee;
    bool     sony_has_stc;
    bool     sony_has_wear;
    bool     sony_voice_focus;
    bool     sony_ambient_lvl_set;
    bool     sony_stc_on;
    bool     sony_wear_on;
    uint8_t  sony_ambient_lvl;
    uint8_t  sony_na_auto;
    uint8_t  sony_na_sens;
    struct m6_sony_tx_item sony_txq[M6_SONY_TXQ_CAP];
    uint8_t  sony_txq_head;
    uint8_t  sony_txq_count;
    bool     sony_tx_inflight;
    uint8_t  sony_tx_retries;
    uint64_t sony_tx_sent_ms;
    struct m6_sony_tx_item sony_tx_cur;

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
void m6_brand_tick(struct m6_bt_batt *b, uint64_t now_ms);
bool m6_brand_has_pending_tx(const struct m6_bt_batt *b);

/* Per-MAC Noise Control preference store (/usr/data/m6-bt-prefs.db, 0600) */
bool m6_brand_prefs_load_anc(const char *path, const char *mac, int *anc_out);
int  m6_brand_prefs_save_anc(const char *path, const char *mac, int anc);
void m6_brand_on_anc_reported(struct m6_bt_batt *b, uint64_t now_ms);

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
