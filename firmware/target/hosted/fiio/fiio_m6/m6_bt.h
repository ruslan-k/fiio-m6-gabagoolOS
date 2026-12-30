/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 by GabagoolOS contributors
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/
/* Supervises the clean-room GPLv2+ Bluetooth audio stack on the FiiO M6.
 *
 * The A2DP source and multi-brand headphone control engine run as a separate
 * process (utils/m6-bt -> m6-bt-a2dp) so a crash or hang in the radio stack
 * cannot take the player with it. This file is the thing that starts, watches
 * and stops it, so the player can offer Bluetooth audio as a feature instead
 * of a shell script.
 *
 * Design rules, each learned the hard way on this device:
 *
 *  - One owner of the HCI node. /dev/scsc_h4_0 is exclusive, so a second stack
 *    gets EBUSY and the radio is unusable until the first one dies.
 *  - The node does not survive a boot: the Linux root's /dev is an empty tmpfs
 *    and the SCSC character device has to be made every session (c 246 0).
 *  - The child must die with us. If the player is killed and the stack is not,
 *    the next session cannot open the radio.
 *  - State is published in a file, not shared memory: the UI thread polls it
 *    and there is no window for a torn read.
 */
#ifndef M6_BT_H
#define M6_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define M6_BT_CAPS_MAX_SWITCHES 10
#define M6_BT_CAPS_MAX_ACTIONS   6
#define M6_BT_CAPS_MAX_ALARMS    7

struct m6_bt_switch_cap
{
    char id[24];
    char label[40];
    bool val;
};

struct m6_bt_action_cap
{
    char id[24];
    char label[40];
};

struct m6_bt_alarm_cap
{
    bool     present;
    uint8_t  id;
    bool     enabled;
    uint16_t minutes;
    uint8_t  days_mask;
    uint8_t  tune;
    uint8_t  volume;
    uint8_t  snooze_min;
};

struct m6_bt_caps
{
    bool valid;
    char driver[24];
    char brand[24];
    char model[64];
    char fw[24];

    char anc_modes[128];
    int  anc_cur;
    char anc_level_label[32];
    int  anc_level;
    int  anc_level_min;
    int  anc_level_max;

    char eq_presets[192];
    int  eq_cur;

    int                     switch_count;
    struct m6_bt_switch_cap switches[M6_BT_CAPS_MAX_SWITCHES];
    int                     action_count;
    struct m6_bt_action_cap actions[M6_BT_CAPS_MAX_ACTIONS];

    bool     sleep_supported;
    bool     sleep_is_a30;
    uint8_t  sleep_mode;
    uint8_t  sleep_default;
    int      sleep_vol;
    bool     sleep_playing;
    uint8_t  sleep_slot;
    uint8_t  sleep_slot_count;
    char     sleep_slots[128];
    bool     sleep_timer_on;
    uint16_t sleep_timer_min;
    uint16_t sleep_timer_max;
    uint32_t sleep_timer_left_s;
    bool     sleep_auto_switch;
    uint8_t  sleep_post_action;

    uint8_t                alarm_max;
    bool                   alarm_has_vol;
    bool                   alarm_has_snooze;
    char                   alarm_tunes[96];
    struct m6_bt_alarm_cap alarms[M6_BT_CAPS_MAX_ALARMS];

    bool upload_supported;
    char upload_state[16];
    int  upload_pct;
    char upload_err[64];
};

enum m6_bt_state
{
    M6_BT_OFF = 0,      /* nothing running */
    M6_BT_STARTING,     /* child spawned, waiting for the radio */
    M6_BT_IDLE,         /* radio up, nobody connected */
    M6_BT_CONNECTING,
    M6_BT_CONTROL,      /* ACL + vendor control connected (e.g. Sleep mode, A2DP paused) */
    M6_BT_STREAMING,    /* audio is being sent */
    M6_BT_FAILED        /* child exited or the radio refused */
};

struct m6_bt_scan_entry
{
    char mac[18];
    char name[64];
};

struct m6_bt_battery
{
    bool valid;
    bool aap;
    bool has_headset;
    int  left, right, box, headset;
    bool left_charging, right_charging, box_charging, headset_charging;
    bool in_ear;
    int  noise;
    char proto[16];
};

#ifdef SIMULATOR
/* The simulator does not compile target/hosted/fiio/fiio_m6/m6_bt.c. */
static inline bool m6_bt_start(void) { return false; }
static inline void m6_bt_stop(void) {}
static inline bool m6_bt_connect(const char *mac) { (void)mac; return false; }
static inline bool m6_bt_disconnect(void) { return false; }
static inline bool m6_bt_reconnect(void) { return false; }
static inline bool m6_bt_forget(const char *mac) { (void)mac; return false; }
static inline bool m6_bt_peer(char out[18]) { if (out) out[0] = '\0'; return false; }
static inline bool m6_bt_peer_name(char *out, size_t cap) { if (out && cap) out[0] = '\0'; return false; }
static inline bool m6_bt_battery_get(struct m6_bt_battery *out) { if (out) { out->valid = false; out->aap = false; out->has_headset = false; out->left = out->right = out->box = out->headset = -1; } return false; }
static inline unsigned m6_bt_info_seq(void) { return 0; }
static inline bool m6_bt_set_noise(int mode) { (void)mode; return false; }
static inline bool m6_bt_caps_get(struct m6_bt_caps *out) { if (out) { memset(out, 0, sizeof *out); out->anc_cur = -1; out->eq_cur = -1; out->sleep_vol = -1; } return false; }
static inline bool m6_bt_ctl_send(const char *cmd) { (void)cmd; return false; }
static inline bool m6_bt_scan_start(void) { return false; }
static inline int m6_bt_scan_read(struct m6_bt_scan_entry *out, int max) { (void)out; (void)max; return -1; }
static inline enum m6_bt_state m6_bt_get(void) { return M6_BT_OFF; }
static inline const char *m6_bt_text(void) { return "Off"; }
static inline bool m6_bt_poll(void) { return false; }
#else
/* Bring the stack up. Returns false when it cannot even be started; the
 * detailed reason is in the state file. */
bool m6_bt_start(void);

/* Ask the stack to stop and reap it. Safe to call when it is not running. */
void m6_bt_stop(void);

/* Persist peer MAC (XX:XX:XX:XX:XX:XX) and start/restart the stack targeting
 * it. Returns false if mac is malformed or stack cannot start. */
bool m6_bt_connect(const char *mac);

/* Request clean A2DP/AVRCP disconnect (SIGUSR1) while keeping Bluetooth ON. */
bool m6_bt_disconnect(void);

/* Reconnect to the last persisted peer MAC. Returns false if none saved. */
bool m6_bt_reconnect(void);

/* Forget persisted peer MAC (disconnecting if currently targeting it). */
bool m6_bt_forget(const char *mac);

/* Read persisted peer MAC into out[18]. Returns true if valid. */
bool m6_bt_peer(char out[18]);

/* Connected headphone name, battery/case state, change counter, and ANC request. */
bool m6_bt_peer_name(char *out, size_t cap);
bool m6_bt_battery_get(struct m6_bt_battery *out);
unsigned m6_bt_info_seq(void);
bool m6_bt_set_noise(int mode);
bool m6_bt_caps_get(struct m6_bt_caps *out);
bool m6_bt_ctl_send(const char *cmd);

/* Start a Classic Bluetooth inquiry scan via the running stack (starting the
 * stack in idle mode first if OFF). Writes results to /usr/data/m6-bt-scan.results. */
bool m6_bt_scan_start(void);

/* Read discovered devices (MAC + name) from the latest scan results file.
 * Returns 0..max on success, or -1 if no results file exists yet. */
int m6_bt_scan_read(struct m6_bt_scan_entry *out, int max);

/* Current state, read without blocking (lock-free, safe from audio thread). */
enum m6_bt_state m6_bt_get(void);

/* One line for the UI: "Connected", "Connecting...", "On", "Unavailable", or
 * "Off". Never NULL. */
const char *m6_bt_text(void);

/* Called from the UI tick: reaps a child that died on its own, drains new log
 * lines boundedly, and services any request-dir drop. Returns true while
 * polling must continue; false once OFF and reaped so the UI timer can pause
 * with zero idle wakeups. */
bool m6_bt_poll(void);
#endif

#endif /* M6_BT_H */
