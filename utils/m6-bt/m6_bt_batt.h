/*
 * Clean-room Bluetooth Classic headphone & charging-case telemetry + multi-brand
 * control engine for FiiO M6:
 *   - Apple Accessory Protocol (AAP over L2CAP PSM 0x1001) + ANC & settings
 *   - Outgoing SDP client (L2CAP PSM 0x0001) for Fast Pair, HFP, Vendor & BES
 *   - Clean-room RFCOMM multiplexer (L2CAP PSM 0x0003, TS 07.10 Basic Option)
 *   - Google Fast Pair Message Stream (Group 0x03: Model/BLE-Addr/Battery)
 *   - Multi-brand Classic BT control drivers (Soundcore + Sleep A20/A30/4,
 *     Sony MDR v1/v2, Samsung Galaxy Buds, Bose BMAP, Nothing/CMF, Huawei/Honor,
 *     Sennheiser/SoundPEATS/Audio-Technica/Moondrop GAIA, OnePlus/OPPO/realme,
 *     Edifier, Xiaomi/Redmi/POCO, EarFun, JBL Classic, Technics, 1MORE)
 *   - Soundcore Sleep A20/A30 BES RFCOMM Noise Wall SBC uploader
 *   - HFP Audio Gateway AT SLC + BIEV / IPHONEACCEV / XEVENT / CBC / CSRBATT
 *   - BLE GATT Battery Service (0x180F/0x2A19) & AVRCP fallback hooks
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_BATT_H
#define M6_BT_BATT_H

#include "m6_bt_bes.h"
#include "m6_bt_brands.h"
#include "m6_bt_ctl.h"
#include "m6_bt_l2cap.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define M6_RFCOMM_MAX_DLCS 8

struct m6_bt_batt_info {
    bool has_battery;
    bool has_aap;
    bool has_headset;
    int  left;              /* 0..100, -1 unknown */
    int  right;             /* 0..100, -1 unknown */
    int  box;               /* 0..100, -1 unknown */
    int  headset;           /* 0..100, -1 unknown */
    bool left_charging;
    bool right_charging;
    bool box_charging;
    bool headset_charging;
    bool in_ear;
    int  noise;             /* 0 unknown, 1 off, 2 ANC, 3 transparency, 4 adaptive */
    char proto[16];         /* "AAP", "FastPair", "Soundcore", "Sony", "Samsung", ... */
};

enum m6_rfcomm_role {
    RFCOMM_ROLE_NONE = 0,
    RFCOMM_ROLE_FASTPAIR,
    RFCOMM_ROLE_HFP,
    RFCOMM_ROLE_SOUNDCORE,
    RFCOMM_ROLE_VENDOR,
    RFCOMM_ROLE_BES_UPLOAD,
};

struct m6_rfcomm_dlc {
    bool     used;
    uint8_t  dlci;
    uint8_t  server_ch;
    enum m6_rfcomm_role role;
    bool     pn_sent;
    bool     pn_done;
    bool     sabm_sent;
    bool     open;
    bool     msc_sent;
    bool     peer_msc_seen;
    bool     bes_notified;
    uint64_t opened_ms;
    bool     credit_flow;
    uint16_t mtu;
    int      rx_credits_given;
    int      tx_credits;

    /* Fast Pair stream reassembly */
    uint8_t  fp_buf[128];
    size_t   fp_len;

    /* HFP AT command line buffer */
    char     at_buf[256];
    size_t   at_len;
};

struct m6_bt_batt {
    struct m6_bt_l2cap *l2;
    struct m6_bt_batt_info info;
    struct m6_bt_caps      caps;
    struct m6_bt_brand_state brand;
    struct m6_bes_uploader   bes;
    char     peer_name[64];
    char     peer_mac[18];
    char     prefs_path[128];
    bool     started;

    /* Apple AAP (L2CAP PSM 0x1001) */
    struct m6_l2cap_ch *aap_ch;
    bool aap_failed;

    /* Outgoing SDP discovery client (L2CAP PSM 0x0001) */
    struct m6_l2cap_ch *sdp_ch;
    uint8_t  sdp_stage;
    uint16_t sdp_tid;
    uint8_t  sdp_accum[8192];
    size_t   sdp_accum_len;
    uint8_t  fp_rfcomm_ch;
    uint8_t  hfp_rfcomm_ch;
    uint8_t  hsp_rfcomm_ch;
    uint8_t  sc_rfcomm_ch;
    uint8_t  vendor_rfcomm_ch;
    enum m6_bt_driver_id vendor_drv;
    uint8_t  spp_rfcomm_ch;
    uint8_t  bes_rfcomm_ch;
    uint32_t sc_model_hint; /* e.g. 0x6611 (Sleep A20), 0x1301 (Sleep A30) */
    bool     sc_scale_10;   /* true: 0..9 -> 10..100%; false: 0..5 -> *20% */

    /* Fast Pair Device Info (for BLE GATT fallback e.g. Marshall Emberton II) */
    bool     fp_has_model;
    uint32_t fp_model_id;
    bool     fp_has_ble_addr;
    uint8_t  fp_ble_addr[6];

    /* RFCOMM multiplexer (L2CAP PSM 0x0003) */
    struct m6_l2cap_ch *rfcomm_ch;
    bool     rfcomm_tried;
    bool     rfcomm_initiator;
    bool     rfcomm_mux_sent;
    bool     rfcomm_mux_up;
    struct m6_rfcomm_dlc dlc[M6_RFCOMM_MAX_DLCS];

    /* Callback when battery/AAP/caps state changes */
    void (*on_changed)(struct m6_bt_batt *b, void *ud);
    /* Callback when Fast Pair reports a BLE address for GATT BAS query */
    void (*on_ble_target)(struct m6_bt_batt *b, const uint8_t ble_addr[6],
                          uint32_t model_id, void *ud);
    void *ud;
};

void m6_batt_init(struct m6_bt_batt *b, struct m6_bt_l2cap *l2,
                  void (*on_changed)(struct m6_bt_batt *, void *), void *ud);
void m6_batt_set_ble_cb(struct m6_bt_batt *b,
                        void (*on_ble_target)(struct m6_bt_batt *, const uint8_t[6],
                                              uint32_t, void *));
void m6_batt_set_peer_name(struct m6_bt_batt *b, const char *name);
void m6_batt_set_peer_mac(struct m6_bt_batt *b, const char *mac);
void m6_batt_set_prefs_path(struct m6_bt_batt *b, const char *path);
bool m6_batt_has_vendor_ctl(const struct m6_bt_batt *b);
void m6_batt_reset(struct m6_bt_batt *b);

/* Kick off AAP + SDP(FastPair/HFP/Vendor/SPP/BES) probing once A2DP is streaming. */
void m6_batt_start(struct m6_bt_batt *b);
void m6_batt_tick(struct m6_bt_batt *b, uint64_t now_ms);

/* L2CAP hooks (call from app callbacks for non-AVDTP channels) */
void m6_batt_on_l2cap_open(struct m6_bt_batt *b, struct m6_l2cap_ch *ch);
void m6_batt_on_l2cap_closed(struct m6_bt_batt *b, struct m6_l2cap_ch *ch, uint16_t reason);
void m6_batt_on_l2cap_data(struct m6_bt_batt *b, struct m6_l2cap_ch *ch,
                           const uint8_t *data, size_t len);

/* AVRCP InformBatteryStatusOfCT (PDU 0x18) & BLE GATT BAS (0x2A19) hooks */
void m6_batt_on_avrcp_battery(struct m6_bt_batt *b, uint8_t battery_status);
void m6_batt_on_ble_battery(struct m6_bt_batt *b, int pct);

/* Send AAP noise control command (1=off, 2=ANC, 3=transparency, 4=adaptive). */
int  m6_batt_set_noise(struct m6_bt_batt *b, int mode);

/* Execute universal device control command (from /usr/data/m6-bt-ctl.req). */
int  m6_batt_handle_ctl(struct m6_bt_batt *b, const char *cmd, uint64_t now_ms);

/* Internal helpers used by m6_bt_brands.c */
int  m6_batt_rfcomm_send(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d,
                         const uint8_t *data, size_t len);
bool m6_batt_rfcomm_can_send(struct m6_bt_batt *b, struct m6_rfcomm_dlc *d, size_t len);
int  m6_batt_start_bes_upload(struct m6_bt_batt *b, const struct m6_bes_nw_params *p,
                              const char *name, uint64_t now_ms);
void m6_batt_cancel_bes_upload(struct m6_bt_batt *b);

/* Exposed helpers for unit tests */
uint8_t m6_rfcomm_crc8(const uint8_t *data, size_t len);

#endif /* M6_BT_BATT_H */
