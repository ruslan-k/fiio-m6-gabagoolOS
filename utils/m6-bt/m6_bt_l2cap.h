/*
 * Clean-room Bluetooth Classic L2CAP (Basic Mode), SDP Server, and basic
 * AVCTP/AVRCP responder for FiiO M6.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_L2CAP_H
#define M6_BT_L2CAP_H

#include "m6_bt_hci.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define L2CAP_CID_SIGNALING 0x0001u
#define L2CAP_PSM_SDP       0x0001u
#define L2CAP_PSM_RFCOMM    0x0003u
#define L2CAP_PSM_AVCTP     0x0017u
#define L2CAP_PSM_AVDTP     0x0019u
#define L2CAP_PSM_AAP       0x1001u

#define M6_L2CAP_MAX_CH     12

enum m6_l2cap_state {
    L2CAP_CH_FREE = 0,
    L2CAP_CH_WAIT_CONN_RSP,
    L2CAP_CH_CONFIG,
    L2CAP_CH_OPEN,
    L2CAP_CH_WAIT_DISCONN,
};

struct m6_l2cap_ch {
    enum m6_l2cap_state state;
    uint16_t psm;
    uint16_t lcid;
    uint16_t rcid;
    uint16_t local_mtu;
    uint16_t remote_mtu;
    bool     outgoing;
    bool     cfg_in_done;
    bool     cfg_out_done;
    uint8_t  pending_ident;
    uint8_t  cfg_retries;
};

struct m6_bt_l2cap;

struct m6_bt_l2cap_cb {
    void (*on_open)(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, void *ud);
    void (*on_closed)(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, uint16_t reason, void *ud);
    void (*on_data)(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch,
                    const uint8_t *data, size_t len, void *ud);
    void (*on_avrcp_op)(struct m6_bt_l2cap *l2, uint8_t op_id, bool pressed, void *ud);
    void (*on_avrcp_battery)(struct m6_bt_l2cap *l2, uint8_t battery_status, void *ud);
};

struct m6_bt_l2cap {
    struct m6_bt_hci *hci;
    uint16_t handle;
    uint8_t  next_ident;
    struct m6_l2cap_ch ch[M6_L2CAP_MAX_CH];

    /* ACL -> L2CAP RX reassembly */
    uint8_t  rx_buf[2048];
    uint16_t rx_cid;
    uint16_t rx_expected;
    uint16_t rx_got;
    bool     rx_active;

    /* SDP server continuation buffer */
    uint8_t  sdp_resp[512];
    size_t   sdp_resp_len;

    struct m6_bt_l2cap_cb cb;
    void *ud;
};

void m6_l2cap_init(struct m6_bt_l2cap *l2, struct m6_bt_hci *hci,
                   const struct m6_bt_l2cap_cb *cb, void *ud);
void m6_l2cap_reset(struct m6_bt_l2cap *l2, uint16_t acl_handle);

/* Feed incoming HCI ACL fragment */
void m6_l2cap_on_acl(struct m6_bt_l2cap *l2, uint16_t handle, uint8_t pb,
                     const uint8_t *data, uint16_t len);

/* Channel lifecycle */
struct m6_l2cap_ch *m6_l2cap_connect(struct m6_bt_l2cap *l2, uint16_t psm, uint16_t local_mtu);
int m6_l2cap_disconnect(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch);
int m6_l2cap_send(struct m6_bt_l2cap *l2, const struct m6_l2cap_ch *ch,
                  const uint8_t *payload, size_t len);

#endif /* M6_BT_L2CAP_H */
