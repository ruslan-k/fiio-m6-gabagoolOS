/*
 * Clean-room minimal BLE GATT Battery Service (0x180F / 0x2A19) client
 * for FiiO M6.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_ble.h"

#include <stdio.h>
#include <string.h>

#define L2CAP_CID_ATT     0x0004u
#define L2CAP_CID_LE_SIG  0x0005u

#define ATT_OP_ERROR_RSP        0x01u
#define ATT_OP_EXCHANGE_MTU_REQ 0x02u
#define ATT_OP_EXCHANGE_MTU_RSP 0x03u
#define ATT_OP_READ_BY_TYPE_REQ 0x08u
#define ATT_OP_READ_BY_TYPE_RSP 0x09u
#define ATT_OP_READ_REQ         0x0Au
#define ATT_OP_READ_RSP         0x0Bu

#define BLE_SCAN_TIMEOUT_MS       6000ULL
#define BLE_CONN_TIMEOUT_MS       5000ULL
#define BLE_ATT_TIMEOUT_MS        4000ULL
#define BLE_SECOND_READ_DELAY_MS  2500ULL
#define BLE_DISCONN_TIMEOUT_MS    2000ULL
#define BLE_REPOLL_INTERVAL_MS  120000ULL

static inline uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static int ble_send_l2cap(struct m6_bt_ble *ble, uint16_t cid,
                          const uint8_t *payload, size_t len)
{
    if (!ble->hci || !ble->handle || len > 64u)
        return -1;
    uint8_t pdu[68];
    put_le16(&pdu[0], (uint16_t)len);
    put_le16(&pdu[2], cid);
    if (len)
        memcpy(&pdu[4], payload, len);
    return m6_hci_send_le_acl(ble->hci, ble->handle, pdu, 4u + len);
}

static void ble_finish_and_disconnect(struct m6_bt_ble *ble, uint64_t now_ms, bool schedule_repoll)
{
    if (schedule_repoll && ble->have_target)
        ble->next_poll_ms = now_ms + BLE_REPOLL_INTERVAL_MS;
    else
        ble->next_poll_ms = 0;

    if (ble->hci && ble->hci->le_up && ble->handle) {
        ble->state = BLE_DISCONNECTING;
        ble->deadline_ms = now_ms + BLE_DISCONN_TIMEOUT_MS;
        m6_hci_disconnect(ble->hci, ble->handle, 0x13u);
    } else {
        ble->state = BLE_IDLE;
        ble->handle = 0;
        ble->deadline_ms = 0;
    }
}

static void ble_begin_scan(struct m6_bt_ble *ble, uint64_t now_ms)
{
    if (!ble->hci || !ble->hci->ready || !ble->hci->le_supported || !ble->have_target)
        return;
    if (m6_hci_le_scan_start(ble->hci) != 0)
        return;
    char mac[18];
    m6_bt_mac_str(ble->target_bd, mac);
    printf("BLE: scanning for %s (model=%06X)\n", mac, (unsigned)ble->model_id);
    fflush(stdout);
    ble->state = BLE_SCANNING;
    ble->addr_type_known = false;
    ble->batt_val_handle = 0;
    ble->first_pct = -1;
    ble->deadline_ms = now_ms + BLE_SCAN_TIMEOUT_MS;
}

static void ble_begin_connect(struct m6_bt_ble *ble, uint8_t addr_type, uint64_t now_ms)
{
    char mac[18];
    m6_bt_mac_str(ble->target_bd, mac);
    printf("BLE: connecting to %s type=%u\n", mac, (unsigned)addr_type);
    fflush(stdout);
    ble->target_addr_type = addr_type & 0x01u;
    ble->addr_type_known = true;
    if (m6_hci_le_connect(ble->hci, ble->target_bd, ble->target_addr_type) == 0) {
        ble->state = BLE_CONNECTING;
        ble->deadline_ms = now_ms + BLE_CONN_TIMEOUT_MS;
    } else {
        ble->state = BLE_IDLE;
        ble->deadline_ms = 0;
    }
}

static void ble_send_read_by_type_2a19(struct m6_bt_ble *ble, uint64_t now_ms)
{
    /* ATT_READ_BY_TYPE_REQ: handles 0x0001..0xFFFF, UUID 0x2A19 (Battery Level) */
    static const uint8_t req[7] = {
        ATT_OP_READ_BY_TYPE_REQ, 0x01u, 0x00u, 0xFFu, 0xFFu, 0x19u, 0x2Au
    };
    ble->state = BLE_ATT_READ_TYPE;
    ble->deadline_ms = now_ms + BLE_ATT_TIMEOUT_MS;
    ble_send_l2cap(ble, L2CAP_CID_ATT, req, sizeof req);
}

static void ble_send_read_handle(struct m6_bt_ble *ble, uint16_t vh, uint64_t now_ms)
{
    uint8_t req[3];
    req[0] = ATT_OP_READ_REQ;
    put_le16(&req[1], vh);
    ble->state = BLE_ATT_READ_SECOND;
    ble->deadline_ms = now_ms + BLE_ATT_TIMEOUT_MS;
    ble_send_l2cap(ble, L2CAP_CID_ATT, req, sizeof req);
}

static void ble_on_att(struct m6_bt_ble *ble, const uint8_t *att, size_t len, uint64_t now_ms)
{
    if (len < 1)
        return;
    uint8_t op = att[0];

    if (op == ATT_OP_EXCHANGE_MTU_REQ && len >= 3) {
        uint8_t rsp[3] = { ATT_OP_EXCHANGE_MTU_RSP, 23u, 0u };
        ble_send_l2cap(ble, L2CAP_CID_ATT, rsp, sizeof rsp);
        return;
    }

    if (op == ATT_OP_READ_BY_TYPE_RSP && ble->state == BLE_ATT_READ_TYPE) {
        if (len >= 5 && att[1] >= 3u) {
            uint16_t vh = get_le16(&att[2]);
            int pct = (int)att[4];
            if (pct >= 0 && pct <= 100) {
                ble->batt_val_handle = vh;
                ble->first_pct = pct;
                /* Marshall Emberton II can report a placeholder 100% for ~2 s
                 * after LE connect; wait 2.5 s and re-read once to get true % */
                bool need_second = (ble->model_id == M6_BLE_MODEL_EMBERTON2 || pct == 100);
                printf("BLE: ATT 0x2A19 handle=0x%04x first=%d%% (recheck=%d)\n",
                       (unsigned)vh, pct, need_second ? 1 : 0);
                fflush(stdout);
                if (need_second) {
                    ble->state = BLE_WAIT_SECOND_READ;
                    ble->deadline_ms = now_ms + BLE_SECOND_READ_DELAY_MS;
                    return;
                }
                if (ble->on_battery)
                    ble->on_battery(ble, pct, ble->ud);
                ble_finish_and_disconnect(ble, now_ms, true);
                return;
            }
        }
        ble_finish_and_disconnect(ble, now_ms, false);
    } else if (op == ATT_OP_READ_RSP && ble->state == BLE_ATT_READ_SECOND) {
        int pct = (len >= 2 && att[1] <= 100u) ? (int)att[1] : ble->first_pct;
        printf("BLE: ATT 0x2A19 second=%d%%\n", pct);
        fflush(stdout);
        if (pct >= 0 && pct <= 100 && ble->on_battery)
            ble->on_battery(ble, pct, ble->ud);
        ble_finish_and_disconnect(ble, now_ms, true);
    } else if (op == ATT_OP_ERROR_RSP && len >= 5) {
        printf("BLE: ATT error req=0x%02x handle=0x%04x err=0x%02x\n",
               att[1], (unsigned)get_le16(&att[2]), att[4]);
        fflush(stdout);
        if (ble->state == BLE_ATT_READ_SECOND && ble->first_pct >= 0 && ble->on_battery)
            ble->on_battery(ble, ble->first_pct, ble->ud);
        ble_finish_and_disconnect(ble, now_ms, ble->first_pct >= 0);
    }
}

static void ble_on_le_sig(struct m6_bt_ble *ble, const uint8_t *sig, size_t len)
{
    if (len < 4)
        return;
    uint8_t code = sig[0];
    uint8_t ident = sig[1];
    if (code == 0x12u) { /* Connection Parameter Update Request */
        uint8_t rsp[6] = { 0x13u, ident, 2u, 0u, 0x00u, 0x00u }; /* Accepted */
        ble_send_l2cap(ble, L2CAP_CID_LE_SIG, rsp, sizeof rsp);
    }
}

/* ---- Public API ---- */

void m6_ble_init(struct m6_bt_ble *ble, struct m6_bt_hci *hci,
                 void (*on_battery)(struct m6_bt_ble *, int, void *), void *ud)
{
    memset(ble, 0, sizeof *ble);
    ble->hci = hci;
    ble->on_battery = on_battery;
    ble->ud = ud;
    ble->first_pct = -1;
}

void m6_ble_reset(struct m6_bt_ble *ble)
{
    if (!ble)
        return;
    if (ble->hci) {
        if (ble->hci->le_scanning)
            m6_hci_le_scan_stop(ble->hci);
        if (ble->hci->le_connecting)
            m6_hci_le_connect_cancel(ble->hci);
        if (ble->hci->le_up && ble->handle)
            m6_hci_disconnect(ble->hci, ble->handle, 0x13u);
    }
    ble->state = BLE_IDLE;
    ble->have_target = false;
    ble->from_fastpair = false;
    ble->tried_classic_fallback = false;
    memset(ble->target_bd, 0, sizeof ble->target_bd);
    ble->target_addr_type = 0;
    ble->addr_type_known = false;
    ble->model_id = 0;
    ble->handle = 0;
    ble->batt_val_handle = 0;
    ble->first_pct = -1;
    ble->deadline_ms = 0;
    ble->next_poll_ms = 0;
    ble->rx_active = false;
    ble->rx_got = 0;
    ble->rx_expected = 0;
}

void m6_ble_query_target(struct m6_bt_ble *ble, const uint8_t bd[6],
                         uint32_t model_id, bool from_fastpair, uint64_t now_ms)
{
    if (!ble || !bd || !ble->hci || !ble->hci->le_supported)
        return;
    memcpy(ble->target_bd, bd, 6);
    ble->have_target = true;
    ble->from_fastpair = from_fastpair;
    ble->model_id = model_id;
    ble->addr_type_known = false;
    ble->next_poll_ms = 0;
    if (ble->state == BLE_IDLE)
        ble_begin_scan(ble, now_ms);
}

static bool adv_extract_name(const uint8_t *adv, uint8_t len, char *out, size_t cap)
{
    out[0] = '\0';
    size_t off = 0;
    while (off < len) {
        uint8_t flen = adv[off++];
        if (flen == 0 || off + flen > len)
            break;
        uint8_t ftype = adv[off];
        if ((ftype == 0x09u || (ftype == 0x08u && !out[0])) && flen > 1) {
            size_t n = (size_t)(flen - 1u);
            if (n >= cap) n = cap - 1u;
            memcpy(out, &adv[off + 1u], n);
            out[n] = '\0';
        }
        off += flen;
    }
    return out[0] != '\0';
}

void m6_ble_on_adv(struct m6_bt_ble *ble, uint8_t addr_type,
                   const uint8_t bd[6], const uint8_t *adv, uint8_t adv_len,
                   uint64_t now_ms)
{
    if (!ble || ble->state != BLE_SCANNING || !ble->have_target)
        return;
    bool addr_match = (memcmp(bd, ble->target_bd, 6) == 0);
    bool name_match = false;
    char aname[40];
    bool has_name = adv_extract_name(adv, adv_len, aname, sizeof aname);
    if (!addr_match && ble->from_fastpair && ble->hci && ble->hci->peer_name[0] && has_name) {
        size_t plen = strlen(ble->hci->peer_name);
        if (plen >= 4 && strncmp(aname, ble->hci->peer_name, plen) == 0)
            name_match = true;
    }
    if (!addr_match && !name_match)
        return;
    if (name_match)
        memcpy(ble->target_bd, bd, 6);
    char mac[18];
    m6_bt_mac_str(bd, mac);
    printf("BLE: matched adv %s type=%u name='%s' (%s)\n",
           mac, (unsigned)addr_type, aname, addr_match ? "addr" : "name");
    fflush(stdout);
    ble_begin_connect(ble, addr_type, now_ms);
}

void m6_ble_on_connected(struct m6_bt_ble *ble, uint16_t handle,
                         uint8_t addr_type, const uint8_t bd[6],
                         uint8_t status, uint64_t now_ms)
{
    (void)addr_type;
    (void)bd;
    if (!ble)
        return;
    if (status != 0 || ble->state != BLE_CONNECTING) {
        if (status == 0 && handle)
            m6_hci_disconnect(ble->hci, handle, 0x13u);
        ble->state = BLE_IDLE;
        ble->handle = 0;
        ble->deadline_ms = 0;
        if (ble->have_target && ble->from_fastpair)
            ble->next_poll_ms = now_ms + BLE_REPOLL_INTERVAL_MS;
        return;
    }
    ble->handle = handle;
    ble->rx_active = false;
    ble->rx_got = 0;
    ble->rx_expected = 0;
    ble_send_read_by_type_2a19(ble, now_ms);
}

void m6_ble_on_disconnected(struct m6_bt_ble *ble, uint16_t handle,
                            uint8_t reason, uint64_t now_ms)
{
    (void)reason;
    if (!ble || (ble->handle && handle != ble->handle))
        return;
    if ((ble->state == BLE_WAIT_SECOND_READ || ble->state == BLE_ATT_READ_SECOND) &&
        ble->first_pct >= 0 && ble->on_battery) {
        ble->on_battery(ble, ble->first_pct, ble->ud);
        if (ble->have_target)
            ble->next_poll_ms = now_ms + BLE_REPOLL_INTERVAL_MS;
    }
    ble->handle = 0;
    ble->state = BLE_IDLE;
    ble->deadline_ms = 0;
    ble->rx_active = false;
}

void m6_ble_on_acl(struct m6_bt_ble *ble, uint16_t handle, uint8_t pb,
                   const uint8_t *data, uint16_t len, uint64_t now_ms)
{
    if (!ble || !ble->handle || handle != ble->handle || !data || len == 0)
        return;

    if (pb == 0x02u || pb == 0x00u) {
        if (len < 4)
            return;
        uint16_t plen = get_le16(&data[0]);
        uint16_t cid  = get_le16(&data[2]);
        if (plen > sizeof ble->rx_buf) {
            ble->rx_active = false;
            return;
        }
        uint16_t avail = (uint16_t)(len - 4u);
        if (avail > plen) avail = plen;
        memcpy(ble->rx_buf, &data[4], avail);
        ble->rx_cid = cid;
        ble->rx_expected = plen;
        ble->rx_got = avail;
        ble->rx_active = (avail < plen);
        if (avail == plen) {
            if (cid == L2CAP_CID_ATT)
                ble_on_att(ble, ble->rx_buf, plen, now_ms);
            else if (cid == L2CAP_CID_LE_SIG)
                ble_on_le_sig(ble, ble->rx_buf, plen);
        }
    } else if (pb == 0x01u && ble->rx_active) {
        uint16_t need = (uint16_t)(ble->rx_expected - ble->rx_got);
        uint16_t take = (len < need) ? len : need;
        memcpy(&ble->rx_buf[ble->rx_got], data, take);
        ble->rx_got += take;
        if (ble->rx_got == ble->rx_expected) {
            ble->rx_active = false;
            if (ble->rx_cid == L2CAP_CID_ATT)
                ble_on_att(ble, ble->rx_buf, ble->rx_expected, now_ms);
            else if (ble->rx_cid == L2CAP_CID_LE_SIG)
                ble_on_le_sig(ble, ble->rx_buf, ble->rx_expected);
        }
    }
}

void m6_ble_tick(struct m6_bt_ble *ble, uint64_t now_ms, bool allow_repoll)
{
    if (!ble)
        return;

    if (ble->state == BLE_IDLE) {
        if (allow_repoll && ble->have_target && ble->next_poll_ms &&
            now_ms >= ble->next_poll_ms) {
            ble->next_poll_ms = 0;
            ble_begin_scan(ble, now_ms);
        }
        return;
    }

    if (ble->deadline_ms && now_ms >= ble->deadline_ms) {
        if (ble->state == BLE_SCANNING) {
            m6_hci_le_scan_stop(ble->hci);
            if (ble->from_fastpair) {
                /* Direct connect fallback if advert was missed:
                 * Public (0) if BLE addr matches Classic BD_ADDR, else Random (1) (Emberton II). */
                uint8_t guess_type = (ble->hci && memcmp(ble->target_bd, ble->hci->acl_peer, 6) == 0)
                                         ? 0u : 1u;
                ble_begin_connect(ble, guess_type, now_ms);
            } else {
                ble->state = BLE_IDLE;
                ble->deadline_ms = 0;
            }
        } else if (ble->state == BLE_CONNECTING) {
            printf("BLE: connect timeout, cancelling\n");
            fflush(stdout);
            m6_hci_le_connect_cancel(ble->hci);
            ble->state = BLE_IDLE;
            ble->deadline_ms = 0;
            if (ble->have_target && ble->from_fastpair)
                ble->next_poll_ms = now_ms + BLE_REPOLL_INTERVAL_MS;
        } else if (ble->state == BLE_WAIT_SECOND_READ) {
            if (ble->batt_val_handle)
                ble_send_read_handle(ble, ble->batt_val_handle, now_ms);
            else
                ble_finish_and_disconnect(ble, now_ms, false);
        } else if (ble->state == BLE_ATT_READ_TYPE || ble->state == BLE_ATT_READ_SECOND) {
            printf("BLE: ATT timeout\n");
            fflush(stdout);
            if (ble->state == BLE_ATT_READ_SECOND && ble->first_pct >= 0 && ble->on_battery)
                ble->on_battery(ble, ble->first_pct, ble->ud);
            ble_finish_and_disconnect(ble, now_ms, ble->first_pct >= 0);
        } else if (ble->state == BLE_DISCONNECTING) {
            ble->state = BLE_IDLE;
            ble->handle = 0;
            ble->deadline_ms = 0;
        }
    }
}

bool m6_ble_is_busy(const struct m6_bt_ble *ble)
{
    return ble && ble->state != BLE_IDLE;
}
