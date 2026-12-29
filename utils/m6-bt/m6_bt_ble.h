/*
 * Clean-room minimal BLE GATT Battery Service (0x180F / 0x2A19) client
 * for FiiO M6 (e.g., Marshall Emberton II via Fast Pair BLE address, or
 * dual-mode speakers exposing Battery Service without HFP).
 *
 * Unpaired read-only ATT over LE L2CAP Fixed CID 0x0004. Disconnects LE
 * immediately after reading to free the peripheral's single control slot
 * and minimize radio power.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_BLE_H
#define M6_BT_BLE_H

#include "m6_bt_hci.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define M6_BLE_MODEL_EMBERTON2 0x15AE46u

enum m6_ble_state {
    BLE_IDLE = 0,
    BLE_SCANNING,
    BLE_CONNECTING,
    BLE_ATT_READ_TYPE,
    BLE_WAIT_SECOND_READ,
    BLE_ATT_READ_SECOND,
    BLE_DISCONNECTING,
};

struct m6_bt_ble {
    struct m6_bt_hci *hci;
    enum m6_ble_state state;

    bool     have_target;
    bool     from_fastpair;
    bool     tried_classic_fallback;
    uint8_t  target_bd[6];
    uint8_t  target_addr_type;
    bool     addr_type_known;
    uint32_t model_id;

    uint16_t handle;
    uint16_t batt_val_handle;
    int      first_pct;

    uint64_t deadline_ms;
    uint64_t next_poll_ms;

    /* LE L2CAP RX reassembly (ATT / LE signaling) */
    uint8_t  rx_buf[128];
    uint16_t rx_cid;
    uint16_t rx_expected;
    uint16_t rx_got;
    bool     rx_active;

    void (*on_battery)(struct m6_bt_ble *ble, int pct, void *ud);
    void *ud;
};

void m6_ble_init(struct m6_bt_ble *ble, struct m6_bt_hci *hci,
                 void (*on_battery)(struct m6_bt_ble *, int, void *), void *ud);
void m6_ble_reset(struct m6_bt_ble *ble);

/* Schedule a BLE GATT Battery (0x2A19) read against an authenticated peer's
 * BLE address (from Fast Pair 03 02 or matching the Classic peer BD_ADDR). */
void m6_ble_query_target(struct m6_bt_ble *ble, const uint8_t bd[6],
                         uint32_t model_id, bool from_fastpair, uint64_t now_ms);

/* HCI / timer hooks */
void m6_ble_on_adv(struct m6_bt_ble *ble, uint8_t addr_type,
                   const uint8_t bd[6], const uint8_t *adv, uint8_t adv_len,
                   uint64_t now_ms);
void m6_ble_on_connected(struct m6_bt_ble *ble, uint16_t handle,
                         uint8_t addr_type, const uint8_t bd[6],
                         uint8_t status, uint64_t now_ms);
void m6_ble_on_disconnected(struct m6_bt_ble *ble, uint16_t handle,
                            uint8_t reason, uint64_t now_ms);
void m6_ble_on_acl(struct m6_bt_ble *ble, uint16_t handle, uint8_t pb,
                   const uint8_t *data, uint16_t len, uint64_t now_ms);
void m6_ble_tick(struct m6_bt_ble *ble, uint64_t now_ms, bool allow_repoll);

/* Returns true if an active BLE transaction needs short poll() timeouts. */
bool m6_ble_is_busy(const struct m6_bt_ble *ble);

#endif /* M6_BT_BLE_H */
