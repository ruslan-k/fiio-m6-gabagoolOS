/*
 * Universal Bluetooth headphone capabilities, Sleep Earbuds state, and
 * clean-room CRC/framing helpers for the FiiO M6 Bluetooth daemon (m6-bt-a2dp).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_CTL_H
#define M6_BT_CTL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define M6_BT_MAX_SWITCHES 10
#define M6_BT_MAX_ACTIONS   6
#define M6_BT_MAX_ALARMS    7

enum m6_bt_driver_id {
    M6_DRV_NONE = 0,
    M6_DRV_APPLE_AAP,
    M6_DRV_SOUNDCORE,
    M6_DRV_SONY_V1,
    M6_DRV_SONY_V2,
    M6_DRV_SAMSUNG,
    M6_DRV_BOSE,
    M6_DRV_NOTHING,
    M6_DRV_HUAWEI,
    M6_DRV_HONOR,
    M6_DRV_ONEPLUS,
    M6_DRV_SENNHEISER_G3,
    M6_DRV_SOUNDPEATS,
    M6_DRV_AUDIOTECHNICA,
    M6_DRV_MOONDROP,
    M6_DRV_EDIFIER,
    M6_DRV_XIAOMI,
    M6_DRV_EARFUN,
    M6_DRV_JBL,
    M6_DRV_TECHNICS,
    M6_DRV_1MORE,
    M6_DRV_FASTPAIR,
    M6_DRV_HFP,
    M6_DRV_BLE_BAS,
};

struct m6_bt_switch_cap {
    char id[24];
    char label[40];
    bool val;
};

struct m6_bt_action_cap {
    char id[24];
    char label[40];
};

struct m6_bt_alarm_cap {
    bool     present;
    uint8_t  id;         /* slot 0..6 */
    bool     enabled;
    uint16_t minutes;    /* 0..1439 minutes since midnight */
    uint8_t  days_mask;  /* bit 7=Sun, 6=Mon, 5=Tue, 4=Wed, 3=Thu, 2=Fri, 1=Sat (0=once) */
    uint8_t  tune;       /* 0..3 */
    uint8_t  volume;     /* 0..100 (Sleep A30 / Sleep 4) */
    uint8_t  snooze_min; /* 0, 5, 10 (Sleep A30 / Sleep 4) */
};

struct m6_bt_caps {
    bool                 valid;
    enum m6_bt_driver_id driver;
    char                 driver_id[24];
    char                 brand[24];
    char                 model[64];
    char                 fw[24];

    /* Noise control modes (pipe-separated labels, e.g. "Off|ANC|Transparency") */
    char                 anc_modes[128];
    int                  anc_cur;       /* 0-based index, -1 unknown */
    char                 anc_level_label[32];
    int                  anc_level;
    int                  anc_level_min;
    int                  anc_level_max; /* > anc_level_min if slider supported */

    /* Equalizer presets (pipe-separated labels) */
    char                 eq_presets[192];
    int                  eq_cur;        /* 0-based index, -1 unknown */

    /* Feature toggles & one-shot actions */
    int                      switch_count;
    struct m6_bt_switch_cap  switches[M6_BT_MAX_SWITCHES];
    int                      action_count;
    struct m6_bt_action_cap  actions[M6_BT_MAX_ACTIONS];

    /* Soundcore Sleep A20 / A30 / Sleep 4 dedicated controls */
    bool                 sleep_supported;
    bool                 sleep_is_a30;       /* true for A30/D1301 & D1302/D1303, false for A20/A6611 */
    uint8_t              sleep_mode;         /* 0=Bluetooth, 1=Sleep/Local */
    uint8_t              sleep_default;      /* 0=Bluetooth, 1=Sleep/Local */
    int                  sleep_vol;          /* 0..100, -1 unknown */
    bool                 sleep_playing;
    uint8_t              sleep_slot;         /* active local audio slot 0..9 */
    uint8_t              sleep_slot_count;   /* reported slots on earbud */
    char                 sleep_slots[128];   /* pipe-separated "<id>:<label>" of non-empty slots */
    bool                 sleep_timer_on;
    uint16_t             sleep_timer_min;    /* configured timer duration in minutes */
    uint16_t             sleep_timer_max;    /* 240 on A30, 480 on A20 */
    uint32_t             sleep_timer_left_s; /* live countdown seconds if reported */
    bool                 sleep_auto_switch;  /* auto-switch to sleep audio once asleep */
    uint8_t              sleep_post_action;  /* 0=Stop/Pause, 1=Play local sleep audio */

    /* Internal earbud alarms */
    uint8_t                  alarm_max;        /* 0 if unsupported, 5 on A20/A30, 7 on Sleep 4 */
    bool                     alarm_has_vol;    /* A30/Sleep 4 */
    bool                     alarm_has_snooze; /* A30/Sleep 4 */
    char                     alarm_tunes[96];  /* pipe-separated names */
    struct m6_bt_alarm_cap   alarms[M6_BT_MAX_ALARMS];

    /* Noise Wall -> Local Sleep Audio BES RFCOMM uploader */
    bool                 upload_supported;
    char                 upload_state[16]; /* "idle", "encoding", "uploading", "done", "error" */
    int                  upload_pct;       /* 0..100 */
    char                 upload_err[64];
};

void m6_bt_caps_clear(struct m6_bt_caps *c);
void m6_bt_caps_set_switch(struct m6_bt_caps *c, const char *id, const char *label, bool val);
void m6_bt_caps_add_action(struct m6_bt_caps *c, const char *id, const char *label);
int  m6_bt_caps_write_file(const struct m6_bt_caps *c, const char *path);

/* Shared clean-room CRC helpers used across Samsung, Huawei/Honor, Nothing, BES */
uint16_t m6_bt_crc16_xmodem(const uint8_t *data, size_t len);
uint16_t m6_bt_crc16_modbus(const uint8_t *data, size_t len);
uint32_t m6_bt_crc32_ieee(const uint8_t *data, size_t len);
uint32_t m6_bt_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

#endif /* M6_BT_CTL_H */
