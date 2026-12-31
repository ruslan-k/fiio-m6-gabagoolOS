/*
 * Clean-room Bluetooth Classic HCI H4, GAP/SSP, Link-Key DB, and Inquiry
 * engine for FiiO M6 (/dev/scsc_h4_0).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef M6_BT_HCI_H
#define M6_BT_HCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* HCI H4 packet indicators */
#define HCI_H4_CMD 0x01u
#define HCI_H4_ACL 0x02u
#define HCI_H4_SCO 0x03u
#define HCI_H4_EVT 0x04u

#define M6_BT_MAX_KEYS      32
#define M6_BT_SCAN_MAX      16
#define M6_BT_CMD_Q_LEN     24
#define M6_BT_ACL_Q_LEN     24
#define M6_BT_TX_Q_LEN      24
#define M6_BT_ACL_MAX_BYTES 1040
#define M6_BT_LE_ACL_Q_LEN  4
#define M6_BT_LE_ACL_BYTES  128

struct m6_bt_link_key {
    uint8_t bd[6];      /* MSB order: AA:BB:CC:DD:EE:FF */
    uint8_t key[16];
    uint8_t key_type;
};

struct m6_bt_scan_dev {
    uint8_t  bd[6];
    uint8_t  psrm;
    uint16_t clock_offset;
    uint32_t cod;
    int8_t   rssi;
    char     name[64];
    bool     has_name;
    bool     name_queried;
};

struct m6_bt_hci;

struct m6_bt_hci_cb {
    void (*on_ready)(struct m6_bt_hci *hci, void *ud);
    void (*on_acl_connected)(struct m6_bt_hci *hci, uint16_t handle,
                             const uint8_t bd[6], uint8_t status, void *ud);
    void (*on_acl_encrypted)(struct m6_bt_hci *hci, uint16_t handle,
                             uint8_t status, void *ud);
    void (*on_acl_disconnected)(struct m6_bt_hci *hci, uint16_t handle,
                                uint8_t reason, void *ud);
    void (*on_acl_data)(struct m6_bt_hci *hci, uint16_t handle, uint8_t pb,
                        const uint8_t *data, uint16_t len, void *ud);
    void (*on_acl_credits)(struct m6_bt_hci *hci, void *ud);
    void (*on_scan_update)(struct m6_bt_hci *hci, bool finished, void *ud);
    void (*on_peer_name)(struct m6_bt_hci *hci, const uint8_t bd[6],
                         const char *name, void *ud);
    /* Minimal BLE callbacks (for GATT Battery Service 0x180F/0x2A19) */
    void (*on_le_adv_report)(struct m6_bt_hci *hci, uint8_t addr_type,
                             const uint8_t bd[6], const uint8_t *adv,
                             uint8_t adv_len, void *ud);
    void (*on_le_connected)(struct m6_bt_hci *hci, uint16_t handle,
                            uint8_t addr_type, const uint8_t bd[6],
                            uint8_t status, void *ud);
    void (*on_le_disconnected)(struct m6_bt_hci *hci, uint16_t handle,
                               uint8_t reason, void *ud);
};

struct m6_hci_cmd_slot {
    uint16_t opcode;
    uint8_t  len;
    uint8_t  params[255];
};

struct m6_hci_acl_slot {
    uint16_t len;       /* total H4 packet bytes including 0x02 + 4-byte hdr */
    uint8_t  buf[M6_BT_ACL_MAX_BYTES];
};

struct m6_hci_le_acl_slot {
    uint16_t len;
    uint8_t  buf[M6_BT_LE_ACL_BYTES];
};

/* Packet-framed contiguous H4 TX slot: /dev/scsc_h4_0 (scsc_bt_shm_h4_write)
 * expects one complete H4 packet per write() syscall; splitting a packet at a
 * circular byte-ring wrap boundary causes kernel missing-data errors/stalls. */
struct m6_hci_tx_pkt {
    uint16_t len;
    uint16_t off;
    uint8_t  buf[M6_BT_ACL_MAX_BYTES];
};

struct m6_bt_hci {
    int fd;
    bool ready;
    bool failed;
    uint8_t init_step;
    int reset_retries;
    uint64_t init_cmd_sent_ms;
    uint16_t init_wait_opcode;

    uint8_t  local_bd[6];
    uint16_t acl_mtu;
    uint16_t acl_max_pkts;
    uint16_t acl_avail_pkts;
    uint8_t  cmd_credits;

    /* Minimal BLE dual-mode state (independent of Classic A2DP ACL) */
    bool     le_supported;
    uint16_t le_acl_mtu;
    uint16_t le_acl_max_pkts;
    uint16_t le_acl_avail_pkts;
    bool     le_scanning;
    bool     le_connecting;
    bool     le_up;
    uint16_t le_handle;
    uint8_t  le_peer[6];
    uint8_t  le_peer_type;

    /* Active ACL link (FiiO M6 streams to one sink at a time) */
    bool     acl_connecting;
    bool     acl_up;
    bool     acl_encrypted;
    bool     acl_auth_retried;
    bool     acl_used_stored_key;
    bool     pairing_allowed;
    uint8_t  pairing_bd[6];
    uint16_t acl_handle;
    uint8_t  acl_peer[6];
    char     peer_name[64];

    /* Classic inquiry scan */
    bool     scanning;
    bool     name_querying;
    bool     connect_after_scan_cancel;
    uint8_t  pending_connect_bd[6];
    struct m6_bt_scan_dev scan_devs[M6_BT_SCAN_MAX];
    int      scan_count;
    int      scan_name_queries;

    /* Persistent link key DB */
    char     keys_path[160];
    struct m6_bt_link_key keys[M6_BT_MAX_KEYS];
    int      key_count;

    /* H4 RX parser */
    uint8_t  rx_state;    /* 0=type, 1=hdr, 2=payload */
    uint8_t  rx_type;
    uint8_t  rx_hdr[4];
    uint16_t rx_hdr_need;
    uint16_t rx_hdr_got;
    uint8_t  rx_body[2048];
    uint16_t rx_body_need;
    uint16_t rx_body_got;

    /* Packet-framed H4 TX queue (1 contiguous H4 packet per write()) */
    struct m6_hci_tx_pkt tx_q[M6_BT_TX_Q_LEN];
    int      tx_q_head;
    int      tx_q_count;

    /* Pending HCI commands (flow-controlled by cmd_credits) */
    struct m6_hci_cmd_slot cmd_q[M6_BT_CMD_Q_LEN];
    int cmd_q_head;
    int cmd_q_count;

    /* Pending ACL signaling/data packets (flow-controlled by acl_avail_pkts) */
    struct m6_hci_acl_slot acl_q[M6_BT_ACL_Q_LEN];
    int acl_q_head;
    int acl_q_count;

    /* Pending BLE ACL packets (small ATT PDUs, never stall Classic A2DP) */
    struct m6_hci_le_acl_slot le_acl_q[M6_BT_LE_ACL_Q_LEN];
    int le_acl_q_head;
    int le_acl_q_count;

    struct m6_bt_hci_cb cb;
    void *ud;
};

/* Helpers */
void m6_bt_mac_str(const uint8_t bd[6], char out[18]);
bool m6_bt_parse_mac(const char *s, uint8_t out[6]);
uint64_t m6_bt_now_ms(void);

/* Lifecycle */
void m6_hci_init(struct m6_bt_hci *hci, int fd, const char *keys_path,
                 const struct m6_bt_hci_cb *cb, void *ud);
void m6_hci_start(struct m6_bt_hci *hci);

/* I/O & timers (called from main poll() loop) */
bool m6_hci_want_write(const struct m6_bt_hci *hci);
int  m6_hci_on_readable(struct m6_bt_hci *hci);
int  m6_hci_on_writable(struct m6_bt_hci *hci);
void m6_hci_tick(struct m6_bt_hci *hci, uint64_t now_ms);

/* Direct byte injection (for host unit tests without real fd) */
void m6_hci_feed_rx(struct m6_bt_hci *hci, const uint8_t *buf, size_t len);

/* Link control */
int  m6_hci_connect(struct m6_bt_hci *hci, const uint8_t bd[6]);
int  m6_hci_authenticate(struct m6_bt_hci *hci, uint16_t handle);
int  m6_hci_disconnect(struct m6_bt_hci *hci, uint16_t handle, uint8_t reason);
int  m6_hci_query_peer_name(struct m6_bt_hci *hci, const uint8_t bd[6]);
int  m6_hci_set_wifi_freq(struct m6_bt_hci *hci, unsigned wifi_freq_mhz);

/* ACL TX (handles fragmentation <= acl_mtu and controller credits) */
bool m6_hci_acl_can_send(const struct m6_bt_hci *hci, size_t frags_needed);
int  m6_hci_send_acl(struct m6_bt_hci *hci, uint16_t handle,
                     const uint8_t *l2cap_pdu, size_t len);

/* Classic Inquiry scan (6 * 1.28s = 7.68s) */
int  m6_hci_scan_start(struct m6_bt_hci *hci, uint8_t length_1280ms);
void m6_hci_scan_cancel(struct m6_bt_hci *hci);

/* Minimal BLE Central helpers (for unpaired GATT Battery Service read) */
int  m6_hci_le_scan_start(struct m6_bt_hci *hci);
int  m6_hci_le_scan_stop(struct m6_bt_hci *hci);
int  m6_hci_le_connect(struct m6_bt_hci *hci, const uint8_t bd[6], uint8_t addr_type);
int  m6_hci_le_connect_cancel(struct m6_bt_hci *hci);
int  m6_hci_send_le_acl(struct m6_bt_hci *hci, uint16_t handle,
                        const uint8_t *l2cap_pdu, size_t len);

/* Link key management */
void m6_hci_keys_load(struct m6_bt_hci *hci);
void m6_hci_keys_save(const struct m6_bt_hci *hci);
bool m6_hci_key_get(const struct m6_bt_hci *hci, const uint8_t bd[6],
                    uint8_t key_out[16], uint8_t *type_out);
void m6_hci_key_put(struct m6_bt_hci *hci, const uint8_t bd[6],
                    const uint8_t key[16], uint8_t key_type);
void m6_hci_key_del(struct m6_bt_hci *hci, const uint8_t bd[6]);

#endif /* M6_BT_HCI_H */
