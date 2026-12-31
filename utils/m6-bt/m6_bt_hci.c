/*
 * Clean-room Bluetooth Classic HCI H4, GAP/SSP, Link-Key DB, and Inquiry
 * engine for FiiO M6 (/dev/scsc_h4_0).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "m6_bt_hci.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* HCI Opcodes (OGF << 10 | OCF) */
#define HCI_CMD_INQUIRY                    0x0401u
#define HCI_CMD_INQUIRY_CANCEL             0x0402u
#define HCI_CMD_CREATE_CONN                0x0405u
#define HCI_CMD_DISCONNECT                 0x0406u
#define HCI_CMD_ACCEPT_CONN                0x0409u
#define HCI_CMD_REJECT_CONN                0x040Au
#define HCI_CMD_LINK_KEY_REPLY             0x040Bu
#define HCI_CMD_LINK_KEY_NEG_REPLY         0x040Cu
#define HCI_CMD_PIN_CODE_REPLY             0x040Du
#define HCI_CMD_PIN_CODE_NEG_REPLY         0x040Eu
#define HCI_CMD_AUTH_REQUESTED             0x0411u
#define HCI_CMD_SET_CONN_ENCRYPTION        0x0413u
#define HCI_CMD_REMOTE_NAME_REQ            0x0419u
#define HCI_CMD_IO_CAP_REPLY               0x042Bu
#define HCI_CMD_USER_CONFIRM_REPLY         0x042Cu
#define HCI_CMD_USER_CONFIRM_NEG_REPLY     0x042Du
#define HCI_CMD_IO_CAP_NEG_REPLY           0x0434u

#define HCI_CMD_WRITE_DEFAULT_LINK_POLICY  0x080Fu

#define HCI_CMD_SET_EVENT_MASK             0x0C01u
#define HCI_CMD_RESET                      0x0C03u
#define HCI_CMD_WRITE_LOCAL_NAME           0x0C13u
#define HCI_CMD_WRITE_PAGE_TIMEOUT         0x0C18u
#define HCI_CMD_WRITE_SCAN_ENABLE          0x0C1Au
#define HCI_CMD_WRITE_CLASS_OF_DEV         0x0C24u
#define HCI_CMD_SET_AFH_HOST_CHAN_CLASS    0x0C3Fu
#define HCI_CMD_WRITE_INQUIRY_MODE         0x0C45u
#define HCI_CMD_WRITE_AFH_ASSESSMENT_MODE  0x0C49u
#define HCI_CMD_WRITE_SSP_MODE             0x0C56u
#define HCI_CMD_WRITE_LE_HOST_SUPPORT      0x0C6Du

#define HCI_CMD_READ_LOCAL_VERSION         0x1001u
#define HCI_CMD_READ_BUFFER_SIZE           0x1005u
#define HCI_CMD_READ_BD_ADDR               0x1009u

/* LE Controller HCI Opcodes (OGF=0x08) */
#define HCI_CMD_LE_SET_EVENT_MASK          0x2001u
#define HCI_CMD_LE_READ_BUFFER_SIZE        0x2002u
#define HCI_CMD_LE_SET_SCAN_PARAMS         0x200Bu
#define HCI_CMD_LE_SET_SCAN_ENABLE         0x200Cu
#define HCI_CMD_LE_CREATE_CONN             0x200Du
#define HCI_CMD_LE_CREATE_CONN_CANCEL      0x200Eu

/* HCI Event Codes */
#define HCI_EVT_INQUIRY_COMPLETE           0x01u
#define HCI_EVT_INQUIRY_RESULT             0x02u
#define HCI_EVT_CONN_COMPLETE              0x03u
#define HCI_EVT_CONN_REQUEST               0x04u
#define HCI_EVT_DISCONN_COMPLETE           0x05u
#define HCI_EVT_AUTH_COMPLETE              0x06u
#define HCI_EVT_REMOTE_NAME_COMPLETE       0x07u
#define HCI_EVT_ENCRYPTION_CHANGE          0x08u
#define HCI_EVT_CMD_COMPLETE               0x0Eu
#define HCI_EVT_CMD_STATUS                 0x0Fu
#define HCI_EVT_HW_ERROR                   0x10u
#define HCI_EVT_NUM_COMPLETED_PKTS         0x13u
#define HCI_EVT_PIN_CODE_REQ               0x16u
#define HCI_EVT_LINK_KEY_REQ               0x17u
#define HCI_EVT_LINK_KEY_NOTIFY            0x18u
#define HCI_EVT_INQUIRY_RESULT_RSSI        0x22u
#define HCI_EVT_EXTENDED_INQUIRY_RESULT    0x2Fu
#define HCI_EVT_IO_CAP_REQ                 0x31u
#define HCI_EVT_IO_CAP_RESP                0x32u
#define HCI_EVT_USER_CONFIRM_REQ           0x33u
#define HCI_EVT_SSP_COMPLETE               0x36u
#define HCI_EVT_LE_META                    0x3Eu

static inline void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void put_bd_le(uint8_t *dst, const uint8_t bd[6])
{
    for (int i = 0; i < 6; i++)
        dst[i] = bd[5 - i];
}

static inline void get_bd_le(const uint8_t *src, uint8_t bd[6])
{
    for (int i = 0; i < 6; i++)
        bd[i] = src[5 - i];
}

uint64_t m6_bt_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

void m6_bt_mac_str(const uint8_t bd[6], char out[18])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             bd[0], bd[1], bd[2], bd[3], bd[4], bd[5]);
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool m6_bt_parse_mac(const char *s, uint8_t out[6])
{
    if (!s)
        return false;
    uint8_t tmp[6];
    for (int i = 0; i < 6; i++) {
        int hi = hex_nibble(s[i * 3]);
        int lo = hex_nibble(s[i * 3 + 1]);
        if (hi < 0 || lo < 0)
            return false;
        if (i < 5 && s[i * 3 + 2] != ':')
            return false;
        tmp[i] = (uint8_t)((hi << 4) | lo);
    }
    char end = s[17];
    if (end != '\0' && end != '\n' && end != '\r' && end != ' ' && end != '\t')
        return false;
    memcpy(out, tmp, 6);
    return true;
}

/* ---- Packet-framed H4 TX queue helpers ---- */

static bool tx_q_push_pkt(struct m6_bt_hci *hci, const uint8_t *data, size_t len)
{
    if (hci->tx_q_count >= M6_BT_TX_Q_LEN || len == 0 || len > M6_BT_ACL_MAX_BYTES)
        return false;
    int idx = (hci->tx_q_head + hci->tx_q_count) % M6_BT_TX_Q_LEN;
    struct m6_hci_tx_pkt *p = &hci->tx_q[idx];
    memcpy(p->buf, data, len);
    p->len = (uint16_t)len;
    p->off = 0;
    hci->tx_q_count++;
    return true;
}

static bool tx_q_push_cmd(struct m6_bt_hci *hci, uint16_t opcode,
                          const uint8_t *params, uint8_t plen)
{
    size_t pkt_len = 4u + plen;
    if (hci->tx_q_count >= M6_BT_TX_Q_LEN || pkt_len > M6_BT_ACL_MAX_BYTES)
        return false;
    int idx = (hci->tx_q_head + hci->tx_q_count) % M6_BT_TX_Q_LEN;
    struct m6_hci_tx_pkt *p = &hci->tx_q[idx];
    p->buf[0] = HCI_H4_CMD;
    p->buf[1] = (uint8_t)(opcode & 0xFFu);
    p->buf[2] = (uint8_t)((opcode >> 8) & 0xFFu);
    p->buf[3] = plen;
    if (plen && params)
        memcpy(&p->buf[4], params, plen);
    p->len = (uint16_t)pkt_len;
    p->off = 0;
    hci->tx_q_count++;
    return true;
}

static void hci_stage_queues(struct m6_bt_hci *hci)
{
    /* Stage HCI commands first while controller has command credits */
    while (hci->cmd_q_count > 0 && hci->cmd_credits > 0 && hci->tx_q_count < M6_BT_TX_Q_LEN) {
        struct m6_hci_cmd_slot *s = &hci->cmd_q[hci->cmd_q_head];
        if (!tx_q_push_cmd(hci, s->opcode, s->params, s->len))
            break;
        hci->cmd_q_head = (hci->cmd_q_head + 1) % M6_BT_CMD_Q_LEN;
        hci->cmd_q_count--;
        hci->cmd_credits--;
    }

    /* Stage ACL packets while controller has ACL TX buffer slots */
    while (hci->acl_q_count > 0 && hci->acl_avail_pkts > 0 && hci->tx_q_count < M6_BT_TX_Q_LEN) {
        struct m6_hci_acl_slot *s = &hci->acl_q[hci->acl_q_head];
        if (!tx_q_push_pkt(hci, s->buf, s->len))
            break;
        hci->acl_q_head = (hci->acl_q_head + 1) % M6_BT_ACL_Q_LEN;
        hci->acl_q_count--;
        hci->acl_avail_pkts--;
    }

    /* Stage BLE ACL packets (dedicated LE buffer pool, or shared Classic pool) */
    while (hci->le_acl_q_count > 0 && hci->tx_q_count < M6_BT_TX_Q_LEN) {
        uint16_t *credits = (hci->le_acl_max_pkts > 0)
                                ? &hci->le_acl_avail_pkts
                                : &hci->acl_avail_pkts;
        if (*credits == 0)
            break;
        struct m6_hci_le_acl_slot *s = &hci->le_acl_q[hci->le_acl_q_head];
        if (!tx_q_push_pkt(hci, s->buf, s->len))
            break;
        hci->le_acl_q_head = (hci->le_acl_q_head + 1) % M6_BT_LE_ACL_Q_LEN;
        hci->le_acl_q_count--;
        (*credits)--;
    }
}

static void hci_pump_queues(struct m6_bt_hci *hci)
{
    hci_stage_queues(hci);
    /* Opportunistic non-blocking flush to fd */
    if (hci->fd >= 0 && hci->tx_q_count > 0)
        m6_hci_on_writable(hci);
}

static int hci_send_cmd(struct m6_bt_hci *hci, uint16_t opcode,
                        const void *params, uint8_t plen)
{
    if (hci->cmd_q_count >= M6_BT_CMD_Q_LEN)
        return -1;
    int idx = (hci->cmd_q_head + hci->cmd_q_count) % M6_BT_CMD_Q_LEN;
    hci->cmd_q[idx].opcode = opcode;
    hci->cmd_q[idx].len = plen;
    if (plen && params)
        memcpy(hci->cmd_q[idx].params, params, plen);
    hci->cmd_q_count++;
    hci_pump_queues(hci);
    return 0;
}

/* ---- Persistent Link Key Store ---- */

void m6_hci_keys_load(struct m6_bt_hci *hci)
{
    hci->key_count = 0;
    if (!hci->keys_path[0])
        return;
    FILE *f = fopen(hci->keys_path, "r");
    if (!f)
        return;
    char line[128];
    while (hci->key_count < M6_BT_MAX_KEYS && fgets(line, sizeof line, f)) {
        uint8_t bd[6], key[16];
        unsigned ktype = 0;
        if (!m6_bt_parse_mac(line, bd))
            continue;
        const char *p = line + 17;
        while (*p == ' ' || *p == '\t') p++;
        bool ok = true;
        for (int i = 0; i < 16; i++) {
            int hi = hex_nibble(p[i * 2]);
            int lo = hex_nibble(p[i * 2 + 1]);
            if (hi < 0 || lo < 0) { ok = false; break; }
            key[i] = (uint8_t)((hi << 4) | lo);
        }
        if (!ok)
            continue;
        p += 32;
        while (*p == ' ' || *p == '\t') p++;
        if (*p)
            ktype = (unsigned)strtoul(p, NULL, 10);
        struct m6_bt_link_key *e = &hci->keys[hci->key_count++];
        memcpy(e->bd, bd, 6);
        memcpy(e->key, key, 16);
        e->key_type = (uint8_t)ktype;
    }
    fclose(f);
}

void m6_hci_keys_save(const struct m6_bt_hci *hci)
{
    if (!hci->keys_path[0])
        return;
    char tmp[180];
    snprintf(tmp, sizeof tmp, "%s.tmp", hci->keys_path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    (void)fchmod(fd, 0600);
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        unlink(tmp);
        return;
    }
    for (int i = 0; i < hci->key_count; i++) {
        char mac[18];
        m6_bt_mac_str(hci->keys[i].bd, mac);
        fprintf(f, "%s ", mac);
        for (int b = 0; b < 16; b++)
            fprintf(f, "%02X", hci->keys[i].key[b]);
        fprintf(f, " %u\n", (unsigned)hci->keys[i].key_type);
    }
    bool ok = (fflush(f) == 0 && fsync(fileno(f)) == 0);
    if (fclose(f) != 0 || !ok || rename(tmp, hci->keys_path) != 0)
        unlink(tmp);
}

bool m6_hci_key_get(const struct m6_bt_hci *hci, const uint8_t bd[6],
                    uint8_t key_out[16], uint8_t *type_out)
{
    for (int i = 0; i < hci->key_count; i++) {
        if (memcmp(hci->keys[i].bd, bd, 6) == 0) {
            if (key_out) memcpy(key_out, hci->keys[i].key, 16);
            if (type_out) *type_out = hci->keys[i].key_type;
            return true;
        }
    }
    return false;
}

void m6_hci_key_put(struct m6_bt_hci *hci, const uint8_t bd[6],
                    const uint8_t key[16], uint8_t key_type)
{
    for (int i = 0; i < hci->key_count; i++) {
        if (memcmp(hci->keys[i].bd, bd, 6) == 0) {
            memcpy(hci->keys[i].key, key, 16);
            hci->keys[i].key_type = key_type;
            m6_hci_keys_save(hci);
            return;
        }
    }
    if (hci->key_count < M6_BT_MAX_KEYS) {
        struct m6_bt_link_key *e = &hci->keys[hci->key_count++];
        memcpy(e->bd, bd, 6);
        memcpy(e->key, key, 16);
        e->key_type = key_type;
    } else {
        /* Evict oldest entry */
        memmove(&hci->keys[0], &hci->keys[1],
                (size_t)(M6_BT_MAX_KEYS - 1) * sizeof(hci->keys[0]));
        struct m6_bt_link_key *e = &hci->keys[M6_BT_MAX_KEYS - 1];
        memcpy(e->bd, bd, 6);
        memcpy(e->key, key, 16);
        e->key_type = key_type;
    }
    m6_hci_keys_save(hci);
}

void m6_hci_key_del(struct m6_bt_hci *hci, const uint8_t bd[6])
{
    for (int i = 0; i < hci->key_count; i++) {
        if (memcmp(hci->keys[i].bd, bd, 6) == 0) {
            memmove(&hci->keys[i], &hci->keys[i + 1],
                    (size_t)(hci->key_count - 1 - i) * sizeof(hci->keys[0]));
            hci->key_count--;
            m6_hci_keys_save(hci);
            return;
        }
    }
}

/* ---- Controller Init State Machine ---- */

static void hci_init_advance(struct m6_bt_hci *hci)
{
    uint8_t p[248];
    hci->init_cmd_sent_ms = m6_bt_now_ms();

    switch (hci->init_step) {
    case 0:
        hci->init_wait_opcode = HCI_CMD_RESET;
        hci_send_cmd(hci, HCI_CMD_RESET, NULL, 0);
        break;
    case 1:
        hci->init_wait_opcode = HCI_CMD_READ_LOCAL_VERSION;
        hci_send_cmd(hci, HCI_CMD_READ_LOCAL_VERSION, NULL, 0);
        break;
    case 2:
        hci->init_wait_opcode = HCI_CMD_READ_BD_ADDR;
        hci_send_cmd(hci, HCI_CMD_READ_BD_ADDR, NULL, 0);
        break;
    case 3:
        hci->init_wait_opcode = HCI_CMD_READ_BUFFER_SIZE;
        hci_send_cmd(hci, HCI_CMD_READ_BUFFER_SIZE, NULL, 0);
        break;
    case 4: {
        /* Standard BR/EDR + SSP + EIR event mask */
        static const uint8_t mask[8] = {
            0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x3F
        };
        hci->init_wait_opcode = HCI_CMD_SET_EVENT_MASK;
        hci_send_cmd(hci, HCI_CMD_SET_EVENT_MASK, mask, 8);
        break;
    }
    case 5:
        p[0] = 0x01; /* Enable SSP */
        hci->init_wait_opcode = HCI_CMD_WRITE_SSP_MODE;
        hci_send_cmd(hci, HCI_CMD_WRITE_SSP_MODE, p, 1);
        break;
    case 6:
        p[0] = 0x02; /* Inquiry Result with RSSI + EIR */
        hci->init_wait_opcode = HCI_CMD_WRITE_INQUIRY_MODE;
        hci_send_cmd(hci, HCI_CMD_WRITE_INQUIRY_MODE, p, 1);
        break;
    case 7:
        memset(p, 0, 248);
        memcpy(p, "GabagoolOS M6", 13);
        hci->init_wait_opcode = HCI_CMD_WRITE_LOCAL_NAME;
        hci_send_cmd(hci, HCI_CMD_WRITE_LOCAL_NAME, p, 248);
        break;
    case 8:
        /* CoD: Portable Audio (0x28040C in LE: 0x0C, 0x04, 0x28) */
        p[0] = 0x0C; p[1] = 0x04; p[2] = 0x28;
        hci->init_wait_opcode = HCI_CMD_WRITE_CLASS_OF_DEV;
        hci_send_cmd(hci, HCI_CMD_WRITE_CLASS_OF_DEV, p, 3);
        break;
    case 9:
        /* Page timeout = 0x2000 * 0.625ms = 5.12s */
        put_le16(p, 0x2000u);
        hci->init_wait_opcode = HCI_CMD_WRITE_PAGE_TIMEOUT;
        hci_send_cmd(hci, HCI_CMD_WRITE_PAGE_TIMEOUT, p, 2);
        break;
    case 10:
        p[0] = 0x02; /* Page Scan enabled so paired headphones can reconnect */
        hci->init_wait_opcode = HCI_CMD_WRITE_SCAN_ENABLE;
        hci_send_cmd(hci, HCI_CMD_WRITE_SCAN_ENABLE, p, 1);
        break;
    case 11:
        p[0] = 0x01; /* LE_Supported_Host = 1 */
        p[1] = 0x00; /* Simultaneous_LE_Host = 0 */
        hci->init_wait_opcode = HCI_CMD_WRITE_LE_HOST_SUPPORT;
        hci_send_cmd(hci, HCI_CMD_WRITE_LE_HOST_SUPPORT, p, 2);
        break;
    case 12: {
        /* Enable LE Connection Complete (0x01), Adv Report (0x02), Enhanced Conn (0x0A) */
        static const uint8_t le_mask[8] = {
            0x1F, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
        };
        hci->init_wait_opcode = HCI_CMD_LE_SET_EVENT_MASK;
        hci_send_cmd(hci, HCI_CMD_LE_SET_EVENT_MASK, le_mask, 8);
        break;
    }
    case 13:
        hci->init_wait_opcode = HCI_CMD_LE_READ_BUFFER_SIZE;
        hci_send_cmd(hci, HCI_CMD_LE_READ_BUFFER_SIZE, NULL, 0);
        break;
    case 14:
        p[0] = 0x01; /* Enable controller AFH channel assessment (2.4 GHz Wi-Fi coex) */
        hci->init_wait_opcode = HCI_CMD_WRITE_AFH_ASSESSMENT_MODE;
        hci_send_cmd(hci, HCI_CMD_WRITE_AFH_ASSESSMENT_MODE, p, 1);
        break;
    case 15:
        /* Default Link Policy: allow Role Switch (bit 0) for TWS earbuds, keep
         * Hold/Sniff/Park disabled so A2DP streams never enter low-power sniff. */
        put_le16(p, 0x0001u);
        hci->init_wait_opcode = HCI_CMD_WRITE_DEFAULT_LINK_POLICY;
        hci_send_cmd(hci, HCI_CMD_WRITE_DEFAULT_LINK_POLICY, p, 2);
        break;
    case 16: {
        char mac[18];
        m6_bt_mac_str(hci->local_bd, mac);
        hci->ready = true;
        hci->init_wait_opcode = 0;
        printf("HCI_STATE_WORKING local=%s acl_mtu=%u acl_pkts=%u le=%d(mtu=%u pkts=%u)\n",
               mac, (unsigned)hci->acl_mtu, (unsigned)hci->acl_max_pkts,
               hci->le_supported ? 1 : 0,
               (unsigned)hci->le_acl_mtu, (unsigned)hci->le_acl_max_pkts);
        fflush(stdout);
        if (hci->cb.on_ready)
            hci->cb.on_ready(hci, hci->ud);
        break;
    }
    }
}

/* ---- Inquiry / EIR / Remote Name helpers ---- */

static void sanitize_name(char *dst, size_t cap, const uint8_t *src, size_t len)
{
    size_t j = 0;
    for (size_t i = 0; i < len && j + 1 < cap; i++) {
        uint8_t c = src[i];
        if (c == 0) break;
        dst[j++] = (c < 0x20 || c == '\t') ? ' ' : (char)c;
    }
    dst[j] = '\0';
}

static struct m6_bt_scan_dev *scan_upsert(struct m6_bt_hci *hci, const uint8_t bd[6])
{
    for (int i = 0; i < hci->scan_count; i++) {
        if (memcmp(hci->scan_devs[i].bd, bd, 6) == 0)
            return &hci->scan_devs[i];
    }
    if (hci->scan_count >= M6_BT_SCAN_MAX)
        return NULL;
    struct m6_bt_scan_dev *d = &hci->scan_devs[hci->scan_count++];
    memset(d, 0, sizeof *d);
    memcpy(d->bd, bd, 6);
    return d;
}

static void parse_eir_name(struct m6_bt_scan_dev *d, const uint8_t *eir, size_t len)
{
    size_t off = 0;
    while (off < len) {
        uint8_t flen = eir[off++];
        if (flen == 0 || off + flen > len)
            break;
        uint8_t ftype = eir[off];
        if ((ftype == 0x09u || (ftype == 0x08u && !d->has_name)) && flen > 1) {
            sanitize_name(d->name, sizeof d->name, &eir[off + 1], (size_t)(flen - 1));
            if (d->name[0])
                d->has_name = true;
        }
        off += flen;
    }
}

static void scan_next_name_query(struct m6_bt_hci *hci)
{
    if (hci->scan_name_queries < 4) {
        for (int i = 0; i < hci->scan_count; i++) {
            struct m6_bt_scan_dev *d = &hci->scan_devs[i];
            if (!d->has_name && !d->name_queried) {
                d->name_queried = true;
                hci->scan_name_queries++;
                hci->name_querying = true;
                uint8_t p[10];
                put_bd_le(p, d->bd);
                p[6] = d->psrm;
                p[7] = 0x00;
                put_le16(&p[8], (uint16_t)(d->clock_offset | 0x8000u));
                hci_send_cmd(hci, HCI_CMD_REMOTE_NAME_REQ, p, 10);
                return;
            }
        }
    }
    hci->name_querying = false;
    hci->scanning = false;
    printf("M6_SCAN_DONE count=%d\n", hci->scan_count);
    fflush(stdout);
    if (hci->cb.on_scan_update)
        hci->cb.on_scan_update(hci, true, hci->ud);
}

/* ---- HCI Event Dispatch ---- */

static void hci_on_event(struct m6_bt_hci *hci, uint8_t ev,
                         const uint8_t *p, uint8_t plen)
{
    switch (ev) {
    case HCI_EVT_CMD_COMPLETE: {
        if (plen < 3) break;
        hci->cmd_credits = p[0];
        uint16_t op = get_le16(&p[1]);
        uint8_t status = (plen >= 4) ? p[3] : 0;

        if (!hci->ready && op == hci->init_wait_opcode) {
            if (op == HCI_CMD_READ_LOCAL_VERSION && status == 0 && plen >= 12) {
                printf("HCI Local Version: hci=0x%02x lmp=0x%02x mfg=0x%04x\n",
                       p[4], p[7], (unsigned)get_le16(&p[8]));
            } else if (op == HCI_CMD_READ_BD_ADDR && status == 0 && plen >= 10) {
                get_bd_le(&p[4], hci->local_bd);
            } else if (op == HCI_CMD_READ_BUFFER_SIZE && status == 0 && plen >= 11) {
                hci->acl_mtu = get_le16(&p[4]);
                hci->acl_max_pkts = get_le16(&p[7]);
                if (hci->acl_mtu < 64) hci->acl_mtu = 672;
                if (hci->acl_mtu > M6_BT_ACL_MAX_BYTES - 5)
                    hci->acl_mtu = M6_BT_ACL_MAX_BYTES - 5;
                if (hci->acl_max_pkts < 1) hci->acl_max_pkts = 1;
                hci->acl_avail_pkts = hci->acl_max_pkts;
            } else if (op == HCI_CMD_LE_READ_BUFFER_SIZE && status == 0 && plen >= 7) {
                hci->le_supported = true;
                hci->le_acl_mtu = get_le16(&p[4]);
                hci->le_acl_max_pkts = p[6];
                if (hci->le_acl_mtu > M6_BT_LE_ACL_BYTES - 5)
                    hci->le_acl_mtu = M6_BT_LE_ACL_BYTES - 5;
                hci->le_acl_avail_pkts = hci->le_acl_max_pkts;
            } else if (status != 0 && op == HCI_CMD_RESET) {
                printf("HCI_INIT failed: Reset status=0x%02x\n", status);
                fflush(stdout);
                hci->failed = true;
                break;
            } else if (status != 0) {
                printf("HCI_INIT cmd 0x%04x status=0x%02x (continuing)\n", (unsigned)op, status);
                fflush(stdout);
            }
            hci->init_step++;
            hci_init_advance(hci);
        } else if (op == HCI_CMD_INQUIRY_CANCEL) {
            hci->scanning = false;
            if (hci->connect_after_scan_cancel) {
                hci->connect_after_scan_cancel = false;
                m6_hci_connect(hci, hci->pending_connect_bd);
            }
        } else if (status != 0 && (op & 0xFC00u) == 0x2000u) {
            printf("HCI LE cmd 0x%04x complete status=0x%02x\n", (unsigned)op, status);
            fflush(stdout);
        }
        hci_pump_queues(hci);
        break;
    }

    case HCI_EVT_CMD_STATUS: {
        if (plen < 4) break;
        uint8_t status = p[0];
        hci->cmd_credits = p[1];
        uint16_t op = get_le16(&p[2]);
        if (status != 0) {
            printf("HCI cmd 0x%04x status=0x%02x\n", (unsigned)op, status);
            fflush(stdout);
            if (op == HCI_CMD_CREATE_CONN && hci->acl_connecting) {
                hci->acl_connecting = false;
                if (hci->cb.on_acl_connected)
                    hci->cb.on_acl_connected(hci, 0, hci->acl_peer, status, hci->ud);
            } else if (op == HCI_CMD_LE_CREATE_CONN && hci->le_connecting) {
                hci->le_connecting = false;
                if (hci->cb.on_le_connected)
                    hci->cb.on_le_connected(hci, 0, hci->le_peer_type, hci->le_peer, status, hci->ud);
            } else if (op == HCI_CMD_INQUIRY && hci->scanning) {
                hci->scanning = false;
                if (hci->cb.on_scan_update)
                    hci->cb.on_scan_update(hci, true, hci->ud);
            }
        }
        hci_pump_queues(hci);
        break;
    }

    case HCI_EVT_NUM_COMPLETED_PKTS: {
        if (plen < 1) break;
        uint8_t n = p[0];
        if (plen < 1u + n * 4u) break;
        uint16_t classic_done = 0;
        uint16_t le_done = 0;
        for (uint8_t i = 0; i < n; i++) {
            uint16_t h = get_le16(&p[1u + i * 4u]) & 0x0FFFu;
            uint16_t done = get_le16(&p[1u + i * 4u + 2u]);
            if (hci->le_acl_max_pkts > 0 && hci->le_up && h == hci->le_handle)
                le_done += done;
            else
                classic_done += done;
        }
        if (classic_done) {
            if (hci->acl_avail_pkts + classic_done <= hci->acl_max_pkts)
                hci->acl_avail_pkts += classic_done;
            else
                hci->acl_avail_pkts = hci->acl_max_pkts;
        }
        if (le_done) {
            if (hci->le_acl_avail_pkts + le_done <= hci->le_acl_max_pkts)
                hci->le_acl_avail_pkts += le_done;
            else
                hci->le_acl_avail_pkts = hci->le_acl_max_pkts;
        }
        hci_pump_queues(hci);
        if (classic_done && hci->cb.on_acl_credits)
            hci->cb.on_acl_credits(hci, hci->ud);
        break;
    }

    case HCI_EVT_CONN_REQUEST: {
        if (plen < 10) break;
        uint8_t bd[6];
        get_bd_le(p, bd);
        uint8_t link_type = p[9];
        if (link_type == 0x01u) { /* ACL */
            char mac[18];
            m6_bt_mac_str(bd, mac);
            bool paired = m6_hci_key_get(hci, bd, NULL, NULL);
            if (!paired || hci->acl_up || hci->acl_connecting) {
                printf("HCI incoming ACL request from %s -> rejected (%s)\n",
                       mac, !paired ? "unpaired" : "busy");
                fflush(stdout);
                uint8_t rp[7];
                put_bd_le(rp, bd);
                rp[6] = !paired ? 0x0Fu : 0x0Du; /* Unacceptable BD_ADDR / Limited Resources */
                hci_send_cmd(hci, HCI_CMD_REJECT_CONN, rp, 7);
                break;
            }
            printf("HCI incoming ACL request from %s -> accepting (paired)\n", mac);
            fflush(stdout);
            uint8_t rp[7];
            put_bd_le(rp, bd);
            rp[6] = 0x01u; /* Remain peripheral unless peer switches */
            hci_send_cmd(hci, HCI_CMD_ACCEPT_CONN, rp, 7);
        }
        break;
    }

    case HCI_EVT_CONN_COMPLETE: {
        if (plen < 11) break;
        uint8_t status = p[0];
        uint16_t handle = get_le16(&p[1]) & 0x0FFFu;
        uint8_t bd[6];
        get_bd_le(&p[3], bd);
        uint8_t link_type = p[9];
        if (link_type != 0x01u) break;
        hci->acl_connecting = false;
        char mac[18];
        m6_bt_mac_str(bd, mac);
        if (status == 0) {
            if (hci->acl_up && handle != hci->acl_handle) {
                /* Never let a second ACL hijack an active headphone link */
                printf("HCI rejecting concurrent ACL handle=0x%04x peer=%s\n",
                       (unsigned)handle, mac);
                fflush(stdout);
                m6_hci_disconnect(hci, handle, 0x13u);
                break;
            }
            hci->acl_up = true;
            hci->acl_encrypted = (p[10] != 0);
            hci->acl_auth_retried = false;
            hci->acl_used_stored_key = false;
            hci->acl_handle = handle;
            memcpy(hci->acl_peer, bd, 6);
            hci->peer_name[0] = '\0';
            for (int i = 0; i < hci->scan_count; i++) {
                if (memcmp(hci->scan_devs[i].bd, bd, 6) == 0 &&
                    hci->scan_devs[i].has_name && hci->scan_devs[i].name[0]) {
                    snprintf(hci->peer_name, sizeof hci->peer_name, "%s",
                             hci->scan_devs[i].name);
                    break;
                }
            }
            printf("HCI ACL connected handle=0x%04x peer=%s\n", (unsigned)handle, mac);
        } else {
            hci->pairing_allowed = false;
            printf("HCI ACL connection failed status=0x%02x peer=%s\n", status, mac);
        }
        fflush(stdout);
        if (hci->cb.on_acl_connected)
            hci->cb.on_acl_connected(hci, handle, bd, status, hci->ud);
        if (status == 0 && hci->peer_name[0] && hci->cb.on_peer_name)
            hci->cb.on_peer_name(hci, bd, hci->peer_name, hci->ud);
        break;
    }

    case HCI_EVT_DISCONN_COMPLETE: {
        if (plen < 4) break;
        uint8_t status = p[0];
        uint16_t handle = get_le16(&p[1]) & 0x0FFFu;
        uint8_t reason = p[3];
        if (status == 0 && hci->acl_up && handle == hci->acl_handle) {
            hci->acl_up = false;
            hci->acl_encrypted = false;
            hci->pairing_allowed = false;
            hci->acl_handle = 0;
            hci->peer_name[0] = '\0';
            /* Flush any stale queued ACL packets for the dead link */
            hci->acl_q_head = 0;
            hci->acl_q_count = 0;
            hci->acl_avail_pkts = hci->acl_max_pkts;
            printf("M6_BT_DISCONNECTED handle=0x%04x reason=0x%02x\n",
                   (unsigned)handle, reason);
            fflush(stdout);
            if (hci->cb.on_acl_disconnected)
                hci->cb.on_acl_disconnected(hci, handle, reason, hci->ud);
        } else if (status == 0 && hci->le_up && handle == hci->le_handle) {
            hci->le_up = false;
            hci->le_handle = 0;
            hci->le_acl_q_head = 0;
            hci->le_acl_q_count = 0;
            hci->le_acl_avail_pkts = hci->le_acl_max_pkts;
            printf("HCI LE disconnected handle=0x%04x reason=0x%02x\n",
                   (unsigned)handle, reason);
            fflush(stdout);
            if (hci->cb.on_le_disconnected)
                hci->cb.on_le_disconnected(hci, handle, reason, hci->ud);
        }
        break;
    }

    case HCI_EVT_LINK_KEY_REQ: {
        if (plen < 6) break;
        uint8_t bd[6], key[16];
        get_bd_le(p, bd);
        char mac[18];
        m6_bt_mac_str(bd, mac);
        if (m6_hci_key_get(hci, bd, key, NULL)) {
            uint8_t rp[22];
            put_bd_le(rp, bd);
            memcpy(&rp[6], key, 16);
            hci->acl_used_stored_key = true;
            printf("HCI Link Key Request %s -> using stored key\n", mac);
            fflush(stdout);
            hci_send_cmd(hci, HCI_CMD_LINK_KEY_REPLY, rp, 22);
        } else {
            uint8_t rp[6];
            put_bd_le(rp, bd);
            hci->acl_used_stored_key = false;
            printf("HCI Link Key Request %s -> negative reply (%s)\n", mac,
                   (hci->pairing_allowed && memcmp(hci->pairing_bd, bd, 6) == 0)
                       ? "start SSP" : "unpaired");
            fflush(stdout);
            hci_send_cmd(hci, HCI_CMD_LINK_KEY_NEG_REPLY, rp, 6);
        }
        break;
    }

    case HCI_EVT_LINK_KEY_NOTIFY: {
        if (plen < 23) break;
        uint8_t bd[6];
        get_bd_le(p, bd);
        uint8_t ktype = p[22];
        char mac[18];
        m6_bt_mac_str(bd, mac);
        if (!hci->pairing_allowed || memcmp(hci->pairing_bd, bd, 6) != 0) {
            printf("HCI Link Key Notify for %s -> ignored (not pairing target)\n", mac);
            fflush(stdout);
            break;
        }
        printf("HCI Link Key stored for %s (type=%u)\n", mac, (unsigned)ktype);
        fflush(stdout);
        m6_hci_key_put(hci, bd, &p[6], ktype);
        hci->pairing_allowed = false;
        break;
    }

    case HCI_EVT_IO_CAP_REQ: {
        if (plen < 6) break;
        uint8_t bd[6];
        get_bd_le(p, bd);
        if (!hci->pairing_allowed || memcmp(hci->pairing_bd, bd, 6) != 0) {
            uint8_t rp[7];
            put_bd_le(rp, bd);
            rp[6] = 0x18u; /* Pairing Not Allowed */
            hci_send_cmd(hci, HCI_CMD_IO_CAP_NEG_REPLY, rp, 7);
            break;
        }
        uint8_t rp[9];
        put_bd_le(rp, bd);
        rp[6] = 0x03u; /* NoInputNoOutput (SSP Just Works) */
        rp[7] = 0x00u; /* OOB data not present */
        rp[8] = 0x04u; /* General Bonding, no MITM */
        hci_send_cmd(hci, HCI_CMD_IO_CAP_REPLY, rp, 9);
        break;
    }

    case HCI_EVT_USER_CONFIRM_REQ: {
        if (plen < 10) break;
        uint8_t bd[6], rp[6];
        get_bd_le(p, bd);
        put_bd_le(rp, bd);
        if (!hci->pairing_allowed || memcmp(hci->pairing_bd, bd, 6) != 0) {
            hci_send_cmd(hci, HCI_CMD_USER_CONFIRM_NEG_REPLY, rp, 6);
            break;
        }
        hci_send_cmd(hci, HCI_CMD_USER_CONFIRM_REPLY, rp, 6);
        break;
    }

    case HCI_EVT_PIN_CODE_REQ: {
        if (plen < 6) break;
        uint8_t bd[6];
        get_bd_le(p, bd);
        if (!hci->pairing_allowed || memcmp(hci->pairing_bd, bd, 6) != 0) {
            uint8_t rp[6];
            put_bd_le(rp, bd);
            hci_send_cmd(hci, HCI_CMD_PIN_CODE_NEG_REPLY, rp, 6);
            break;
        }
        uint8_t rp[23];
        memset(rp, 0, sizeof rp);
        put_bd_le(rp, bd);
        rp[6] = 4;
        memcpy(&rp[7], "0000", 4);
        hci_send_cmd(hci, HCI_CMD_PIN_CODE_REPLY, rp, 23);
        break;
    }

    case HCI_EVT_AUTH_COMPLETE: {
        if (plen < 3) break;
        uint8_t status = p[0];
        uint16_t handle = get_le16(&p[1]) & 0x0FFFu;
        if (!hci->acl_up || handle != hci->acl_handle) break;
        if (status == 0) {
            uint8_t ep[3];
            put_le16(ep, handle);
            ep[2] = 0x01u; /* Encryption ON */
            hci_send_cmd(hci, HCI_CMD_SET_CONN_ENCRYPTION, ep, 3);
        } else {
            /* Fail closed: never auto-delete a stored link key and silently
             * re-pair via Just Works on auth failure (prevents MITM downgrade).
             * The user can explicitly Forget & re-pair if headphones were reset. */
            hci->pairing_allowed = false;
            printf("HCI authentication failed status=0x%02x (refusing silent key downgrade)\n", status);
            fflush(stdout);
            if (hci->cb.on_acl_encrypted)
                hci->cb.on_acl_encrypted(hci, handle, status, hci->ud);
        }
        break;
    }

    case HCI_EVT_ENCRYPTION_CHANGE: {
        if (plen < 4) break;
        uint8_t status = p[0];
        uint16_t handle = get_le16(&p[1]) & 0x0FFFu;
        uint8_t enc = p[3];
        if (!hci->acl_up || handle != hci->acl_handle) break;
        hci->acl_encrypted = (status == 0 && enc != 0);
        printf("HCI encryption change handle=0x%04x status=0x%02x enc=%u\n",
               (unsigned)handle, status, (unsigned)enc);
        fflush(stdout);
        if (hci->cb.on_acl_encrypted)
            hci->cb.on_acl_encrypted(hci, handle, status == 0 && enc ? 0 : (status ? status : 1), hci->ud);
        break;
    }

    case HCI_EVT_INQUIRY_RESULT: {
        if (!hci->scanning || plen < 1) break;
        uint8_t n = p[0];
        for (uint8_t i = 0; i < n; i++) {
            size_t off = 1u + (size_t)i * 14u;
            if (off + 14u > plen) break;
            uint8_t bd[6];
            get_bd_le(&p[off], bd);
            struct m6_bt_scan_dev *d = scan_upsert(hci, bd);
            if (d) {
                d->psrm = p[off + 6];
                d->cod = (uint32_t)p[off + 9] | ((uint32_t)p[off + 10] << 8) | ((uint32_t)p[off + 11] << 16);
                d->clock_offset = get_le16(&p[off + 12]);
            }
        }
        if (hci->cb.on_scan_update)
            hci->cb.on_scan_update(hci, false, hci->ud);
        break;
    }

    case HCI_EVT_INQUIRY_RESULT_RSSI: {
        if (!hci->scanning || plen < 1) break;
        uint8_t n = p[0];
        for (uint8_t i = 0; i < n; i++) {
            size_t off = 1u + (size_t)i * 14u;
            if (off + 14u > plen) break;
            uint8_t bd[6];
            get_bd_le(&p[off], bd);
            struct m6_bt_scan_dev *d = scan_upsert(hci, bd);
            if (d) {
                d->psrm = p[off + 6];
                d->cod = (uint32_t)p[off + 8] | ((uint32_t)p[off + 9] << 8) | ((uint32_t)p[off + 10] << 16);
                d->clock_offset = get_le16(&p[off + 11]);
                d->rssi = (int8_t)p[off + 13];
            }
        }
        if (hci->cb.on_scan_update)
            hci->cb.on_scan_update(hci, false, hci->ud);
        break;
    }

    case HCI_EVT_EXTENDED_INQUIRY_RESULT: {
        if (!hci->scanning || plen < 15) break;
        uint8_t bd[6];
        get_bd_le(&p[1], bd);
        struct m6_bt_scan_dev *d = scan_upsert(hci, bd);
        if (d) {
            d->psrm = p[7];
            d->cod = (uint32_t)p[9] | ((uint32_t)p[10] << 8) | ((uint32_t)p[11] << 16);
            d->clock_offset = get_le16(&p[12]);
            d->rssi = (int8_t)p[14];
            if (plen > 15)
                parse_eir_name(d, &p[15], (size_t)(plen - 15));
        }
        if (hci->cb.on_scan_update)
            hci->cb.on_scan_update(hci, false, hci->ud);
        break;
    }

    case HCI_EVT_INQUIRY_COMPLETE: {
        if (!hci->scanning) break;
        scan_next_name_query(hci);
        break;
    }

    case HCI_EVT_REMOTE_NAME_COMPLETE: {
        if (plen < 7) break;
        uint8_t status = p[0];
        uint8_t bd[6];
        get_bd_le(&p[1], bd);
        if (status == 0 && plen > 7) {
            char name[64];
            sanitize_name(name, sizeof name, &p[7], (size_t)(plen - 7));
            if (name[0]) {
                bool found_scan = false;
                for (int i = 0; i < hci->scan_count; i++) {
                    if (memcmp(hci->scan_devs[i].bd, bd, 6) == 0) {
                        snprintf(hci->scan_devs[i].name, sizeof hci->scan_devs[i].name,
                                 "%s", name);
                        hci->scan_devs[i].has_name = true;
                        found_scan = true;
                        break;
                    }
                }
                if (hci->scanning && found_scan && hci->cb.on_scan_update)
                    hci->cb.on_scan_update(hci, false, hci->ud);
                if (hci->acl_up && memcmp(hci->acl_peer, bd, 6) == 0) {
                    snprintf(hci->peer_name, sizeof hci->peer_name, "%s", name);
                    if (hci->cb.on_peer_name)
                        hci->cb.on_peer_name(hci, bd, hci->peer_name, hci->ud);
                }
            }
        }
        if (hci->name_querying)
            scan_next_name_query(hci);
        break;
    }

    case HCI_EVT_LE_META: {
        if (plen < 1) break;
        uint8_t sub = p[0];
        if ((sub == 0x01u && plen >= 19) || (sub == 0x0Au && plen >= 31)) {
            uint8_t status = p[1];
            uint16_t handle = get_le16(&p[2]) & 0x0FFFu;
            uint8_t addr_type = p[5] & 0x01u;
            uint8_t bd[6];
            get_bd_le(&p[6], bd);
            hci->le_connecting = false;
            char mac[18];
            m6_bt_mac_str(bd, mac);
            if (status == 0) {
                hci->le_up = true;
                hci->le_handle = handle;
                memcpy(hci->le_peer, bd, 6);
                hci->le_peer_type = addr_type;
                printf("HCI LE connected handle=0x%04x peer=%s type=%u\n",
                       (unsigned)handle, mac, (unsigned)addr_type);
            } else {
                printf("HCI LE connect failed status=0x%02x peer=%s type=%u\n",
                       status, mac, (unsigned)addr_type);
            }
            fflush(stdout);
            if (hci->cb.on_le_connected)
                hci->cb.on_le_connected(hci, handle, addr_type, bd, status, hci->ud);
        } else if (sub == 0x02u && plen >= 2) {
            uint8_t n = p[1];
            size_t off = 2u;
            for (uint8_t i = 0; i < n && off + 10u <= plen; i++) {
                uint8_t addr_type = p[off + 1u] & 0x01u;
                uint8_t bd[6];
                get_bd_le(&p[off + 2u], bd);
                uint8_t dlen = p[off + 8u];
                if (off + 10u + dlen > plen)
                    break;
                if (hci->le_scanning && hci->cb.on_le_adv_report)
                    hci->cb.on_le_adv_report(hci, addr_type, bd, &p[off + 9u], dlen, hci->ud);
                off += 10u + dlen;
            }
        }
        break;
    }

    case HCI_EVT_HW_ERROR:
        printf("HCI Hardware Error code=0x%02x\n", plen ? p[0] : 0);
        fflush(stdout);
        break;

    default:
        break;
    }
}

/* ---- H4 Byte Stream Parser ---- */

void m6_hci_feed_rx(struct m6_bt_hci *hci, const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uint8_t b = buf[i];
        if (hci->rx_state == 0) {
            hci->rx_type = b;
            hci->rx_hdr_got = 0;
            hci->rx_body_got = 0;
            if (b == HCI_H4_EVT) {
                hci->rx_hdr_need = 2;
                hci->rx_state = 1;
            } else if (b == HCI_H4_ACL) {
                hci->rx_hdr_need = 4;
                hci->rx_state = 1;
            } else if (b == HCI_H4_SCO) {
                hci->rx_hdr_need = 3;
                hci->rx_state = 1;
            }
            /* Unknown indicator byte: stay in state 0 to resync */
        } else if (hci->rx_state == 1) {
            hci->rx_hdr[hci->rx_hdr_got++] = b;
            if (hci->rx_hdr_got == hci->rx_hdr_need) {
                if (hci->rx_type == HCI_H4_EVT)
                    hci->rx_body_need = hci->rx_hdr[1];
                else if (hci->rx_type == HCI_H4_ACL)
                    hci->rx_body_need = get_le16(&hci->rx_hdr[2]);
                else
                    hci->rx_body_need = hci->rx_hdr[2];

                if (hci->rx_body_need == 0) {
                    if (hci->rx_type == HCI_H4_EVT)
                        hci_on_event(hci, hci->rx_hdr[0], NULL, 0);
                    hci->rx_state = 0;
                } else if (hci->rx_body_need > sizeof(hci->rx_body)) {
                    /* Oversized packet: drop and resync */
                    hci->rx_state = 0;
                } else {
                    hci->rx_state = 2;
                }
            }
        } else {
            hci->rx_body[hci->rx_body_got++] = b;
            if (hci->rx_body_got == hci->rx_body_need) {
                if (hci->rx_type == HCI_H4_EVT) {
                    hci_on_event(hci, hci->rx_hdr[0], hci->rx_body, (uint8_t)hci->rx_body_need);
                } else if (hci->rx_type == HCI_H4_ACL && hci->cb.on_acl_data) {
                    uint16_t raw = get_le16(&hci->rx_hdr[0]);
                    uint16_t handle = raw & 0x0FFFu;
                    uint8_t pb = (uint8_t)((raw >> 12) & 0x03u);
                    hci->cb.on_acl_data(hci, handle, pb, hci->rx_body, hci->rx_body_need, hci->ud);
                }
                hci->rx_state = 0;
            }
        }
    }
}

/* ---- Public API ---- */

void m6_hci_init(struct m6_bt_hci *hci, int fd, const char *keys_path,
                 const struct m6_bt_hci_cb *cb, void *ud)
{
    memset(hci, 0, sizeof *hci);
    hci->fd = fd;
    hci->acl_mtu = 672;
    hci->acl_max_pkts = 2;
    hci->acl_avail_pkts = 2;
    hci->cmd_credits = 1;
    if (keys_path)
        snprintf(hci->keys_path, sizeof hci->keys_path, "%s", keys_path);
    if (cb)
        hci->cb = *cb;
    hci->ud = ud;
    m6_hci_keys_load(hci);
}

void m6_hci_start(struct m6_bt_hci *hci)
{
    hci->ready = false;
    hci->failed = false;
    hci->init_step = 0;
    hci->reset_retries = 0;
    hci_init_advance(hci);
}

bool m6_hci_want_write(const struct m6_bt_hci *hci)
{
    return hci->tx_q_count > 0;
}

int m6_hci_on_readable(struct m6_bt_hci *hci)
{
    if (hci->fd < 0)
        return 0;
    uint8_t buf[2048];
    for (;;) {
        ssize_t n = read(hci->fd, buf, sizeof buf);
        if (n > 0) {
            m6_hci_feed_rx(hci, buf, (size_t)n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        if (n < 0 && errno == EINTR)
            continue;
        return -1;
    }
}

int m6_hci_on_writable(struct m6_bt_hci *hci)
{
    if (hci->fd < 0)
        return 0;
    while (hci->tx_q_count > 0) {
        struct m6_hci_tx_pkt *pkt = &hci->tx_q[hci->tx_q_head];
        size_t rem = (size_t)(pkt->len - pkt->off);
        ssize_t n = write(hci->fd, &pkt->buf[pkt->off], rem);
        if (n > 0) {
            pkt->off = (uint16_t)(pkt->off + (size_t)n);
            if (pkt->off >= pkt->len) {
                hci->tx_q_head = (hci->tx_q_head + 1) % M6_BT_TX_Q_LEN;
                hci->tx_q_count--;
                hci_stage_queues(hci);
            }
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return 0;
        if (n < 0 && errno == EINTR)
            continue;
        return -1;
    }
    return 0;
}

void m6_hci_tick(struct m6_bt_hci *hci, uint64_t now_ms)
{
    /* Retry initial HCI_Reset on cold SCSC mx140 boot (controller may take ~500 ms) */
    if (!hci->ready && !hci->failed && hci->init_step == 0 &&
        hci->init_wait_opcode == HCI_CMD_RESET &&
        now_ms - hci->init_cmd_sent_ms >= 600ULL) {
        if (hci->reset_retries < 5) {
            hci->reset_retries++;
            hci->cmd_credits = 1;
            printf("HCI retry Reset (%d/5)\n", hci->reset_retries);
            fflush(stdout);
            hci_init_advance(hci);
        } else {
            printf("HCI_INIT failed: Reset timeout\n");
            fflush(stdout);
            hci->failed = true;
        }
    }
}

int m6_hci_connect(struct m6_bt_hci *hci, const uint8_t bd[6])
{
    if (!hci->ready)
        return -1;
    if (hci->scanning) {
        memcpy(hci->pending_connect_bd, bd, 6);
        hci->connect_after_scan_cancel = true;
        m6_hci_scan_cancel(hci);
        return 0;
    }
    uint8_t p[13];
    put_bd_le(p, bd);
    /* Packet types: DM1|DH1|DM3|DH3|DM5|DH5 (0xCC18) */
    put_le16(&p[6], 0xCC18u);
    p[8] = 0x02u; /* Page Scan Repetition Mode R2 */
    p[9] = 0x00u; /* Reserved */
    put_le16(&p[10], 0x0000u); /* Clock offset invalid */
    p[12] = 0x01u; /* Allow role switch */
    hci->acl_connecting = true;
    memcpy(hci->acl_peer, bd, 6);
    /* Allow SSP/legacy pairing ONLY for the explicitly targeted outgoing peer
     * if it does not already have a stored link key. */
    hci->pairing_allowed = !m6_hci_key_get(hci, bd, NULL, NULL);
    memcpy(hci->pairing_bd, bd, 6);
    return hci_send_cmd(hci, HCI_CMD_CREATE_CONN, p, 13);
}

int m6_hci_authenticate(struct m6_bt_hci *hci, uint16_t handle)
{
    uint8_t p[2];
    put_le16(p, handle);
    return hci_send_cmd(hci, HCI_CMD_AUTH_REQUESTED, p, 2);
}

int m6_hci_disconnect(struct m6_bt_hci *hci, uint16_t handle, uint8_t reason)
{
    uint8_t p[3];
    put_le16(p, handle);
    p[2] = reason;
    return hci_send_cmd(hci, HCI_CMD_DISCONNECT, p, 3);
}

int m6_hci_query_peer_name(struct m6_bt_hci *hci, const uint8_t bd[6])
{
    if (!hci->ready || !bd)
        return -1;
    uint8_t p[10];
    put_bd_le(p, bd);
    p[6] = 0x02u; /* PSRM R2 */
    p[7] = 0x00u; /* Reserved */
    put_le16(&p[8], 0x0000u);
    return hci_send_cmd(hci, HCI_CMD_REMOTE_NAME_REQ, p, 10);
}

int m6_hci_set_wifi_freq(struct m6_bt_hci *hci, unsigned wifi_freq_mhz)
{
    if (!hci->ready)
        return -1;
    /* BT Core Spec Vol 2 Part E 7.3.46 Set_AFH_Host_Channel_Classification:
     * 79 bits (bits 0..78): 1 = unknown/usable, 0 = bad; bit 79 reserved (0). */
    uint8_t map[10];
    memset(map, 0xFF, 9);
    map[9] = 0x7Fu;
    int usable = 79;
    if (wifi_freq_mhz >= 2412u && wifi_freq_mhz <= 2484u) {
        /* Avoid the full 22 MHz Wi-Fi channel + 2 MHz guard on each side (±13 MHz),
         * leaving >= 52 usable BT channels (spec minimum is 20). */
        for (int ch = 0; ch < 79; ch++) {
            int f = 2402 + ch;
            int diff = f - (int)wifi_freq_mhz;
            if (diff >= -13 && diff <= 13) {
                map[ch >> 3] &= (uint8_t)~(1u << (ch & 7));
                usable--;
            }
        }
        printf("HCI AFH host map: avoid Wi-Fi %u MHz (usable=%d/79)\n",
               wifi_freq_mhz, usable);
    } else {
        printf("HCI AFH host map: Wi-Fi off (usable=79/79)\n");
    }
    fflush(stdout);
    return hci_send_cmd(hci, HCI_CMD_SET_AFH_HOST_CHAN_CLASS, map, sizeof map);
}

bool m6_hci_acl_can_send(const struct m6_bt_hci *hci, size_t frags_needed)
{
    if (!hci->acl_up)
        return false;
    if ((size_t)(M6_BT_ACL_Q_LEN - hci->acl_q_count) < frags_needed)
        return false;
    if ((size_t)hci->acl_avail_pkts < frags_needed || hci->acl_q_count != 0)
        return false;
    /* Allow up to 6 media packets in flight (~122 ms @ 20.3 ms/pkt) inside
     * SCSC's 26-slot baseband controller so 2.4 GHz Wi-Fi PTA preemption
     * windows (30-100 ms) never starve A2DP, while keeping 20 slots free for
     * L2CAP/AVDTP/AVRCP/RFCOMM signaling. Under clear air realtime pacing
     * naturally keeps in_flight at 0-1 (zero extra latency). */
    uint16_t max_in_flight = 6u;
    if (hci->acl_max_pkts <= 2u)
        max_in_flight = hci->acl_max_pkts;
    else if (hci->acl_max_pkts < max_in_flight + 2u)
        max_in_flight = (uint16_t)(hci->acl_max_pkts - 2u);
    if (max_in_flight < 2u)
        max_in_flight = 2u;
    uint16_t in_flight = (hci->acl_max_pkts >= hci->acl_avail_pkts)
                             ? (uint16_t)(hci->acl_max_pkts - hci->acl_avail_pkts)
                             : 0u;
    return in_flight < max_in_flight;
}

int m6_hci_send_acl(struct m6_bt_hci *hci, uint16_t handle,
                    const uint8_t *l2cap_pdu, size_t len)
{
    if (!hci->acl_up || handle != hci->acl_handle || !l2cap_pdu || len == 0)
        return -1;
    size_t mtu = hci->acl_mtu;
    size_t frags = (len + mtu - 1u) / mtu;
    if ((size_t)(M6_BT_ACL_Q_LEN - hci->acl_q_count) < frags)
        return -1;

    size_t off = 0;
    bool first = true;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > mtu)
            chunk = mtu;
        int idx = (hci->acl_q_head + hci->acl_q_count) % M6_BT_ACL_Q_LEN;
        struct m6_hci_acl_slot *s = &hci->acl_q[idx];
        uint16_t pb = first ? 0x2000u : 0x1000u; /* PB=2 first non-flush, PB=1 cont */
        s->buf[0] = HCI_H4_ACL;
        put_le16(&s->buf[1], (uint16_t)((handle & 0x0FFFu) | pb));
        put_le16(&s->buf[3], (uint16_t)chunk);
        memcpy(&s->buf[5], l2cap_pdu + off, chunk);
        s->len = (uint16_t)(5u + chunk);
        hci->acl_q_count++;
        off += chunk;
        first = false;
    }
    hci_pump_queues(hci);
    return 0;
}

int m6_hci_scan_start(struct m6_bt_hci *hci, uint8_t length_1280ms)
{
    if (!hci->ready || hci->scanning)
        return -1;
    hci->scan_count = 0;
    hci->scan_name_queries = 0;
    hci->scanning = true;
    hci->name_querying = false;
    uint8_t p[5] = { 0x33u, 0x8Bu, 0x9Eu, length_1280ms ? length_1280ms : 6u, 0x00u };
    printf("M6_SCAN_START\n");
    fflush(stdout);
    return hci_send_cmd(hci, HCI_CMD_INQUIRY, p, 5);
}

void m6_hci_scan_cancel(struct m6_bt_hci *hci)
{
    if (hci->scanning)
        hci_send_cmd(hci, HCI_CMD_INQUIRY_CANCEL, NULL, 0);
}

/* ---- Minimal BLE Central HCI Helpers ---- */

int m6_hci_le_scan_start(struct m6_bt_hci *hci)
{
    if (!hci->ready || !hci->le_supported || hci->le_scanning || hci->le_connecting || hci->le_up)
        return -1;
    /* Gentle active scan (40 ms window / 100 ms interval = 40%) so BLE adverts
     * and Scan Response names are captured reliably alongside A2DP streaming. */
    uint8_t sp[7];
    sp[0] = 0x01u;              /* Active scan (receives SCAN_RSP LocalName too) */
    put_le16(&sp[1], 0x00A0u);  /* Interval: 100 ms */
    put_le16(&sp[3], 0x0040u);  /* Window: 40 ms */
    sp[5] = 0x00u;              /* Own address type: Public */
    sp[6] = 0x00u;              /* Filter policy: accept all */
    uint8_t en[2] = { 0x01u, 0x00u };
    if (hci_send_cmd(hci, HCI_CMD_LE_SET_SCAN_PARAMS, sp, sizeof sp) != 0)
        return -1;
    if (hci_send_cmd(hci, HCI_CMD_LE_SET_SCAN_ENABLE, en, sizeof en) != 0)
        return -1;
    hci->le_scanning = true;
    return 0;
}

int m6_hci_le_scan_stop(struct m6_bt_hci *hci)
{
    if (!hci->le_scanning)
        return 0;
    hci->le_scanning = false;
    uint8_t en[2] = { 0x00u, 0x00u };
    return hci_send_cmd(hci, HCI_CMD_LE_SET_SCAN_ENABLE, en, sizeof en);
}

int m6_hci_le_connect(struct m6_bt_hci *hci, const uint8_t bd[6], uint8_t addr_type)
{
    if (!hci->ready || !hci->le_supported || !bd || hci->le_connecting || hci->le_up)
        return -1;
    if (hci->le_scanning)
        m6_hci_le_scan_stop(hci);
    uint8_t p[25];
    memset(p, 0, sizeof p);
    put_le16(&p[0], 0x0060u);   /* Scan interval: 60 ms */
    put_le16(&p[2], 0x0030u);   /* Scan window: 30 ms */
    p[4] = 0x00u;               /* Initiator filter policy */
    p[5] = addr_type & 0x01u;   /* Peer address type (0=Public, 1=Random) */
    put_bd_le(&p[6], bd);       /* Peer BD_ADDR (LE) */
    p[12] = 0x00u;              /* Own address type: Public */
    put_le16(&p[13], 0x0018u);  /* Conn interval min: 30 ms */
    put_le16(&p[15], 0x0028u);  /* Conn interval max: 50 ms */
    put_le16(&p[17], 0x0000u);  /* Peripheral latency: 0 */
    put_le16(&p[19], 0x012Cu);  /* Supervision timeout: 3000 ms */
    hci->le_connecting = true;
    memcpy(hci->le_peer, bd, 6);
    hci->le_peer_type = addr_type & 0x01u;
    return hci_send_cmd(hci, HCI_CMD_LE_CREATE_CONN, p, sizeof p);
}

int m6_hci_le_connect_cancel(struct m6_bt_hci *hci)
{
    if (!hci->le_connecting)
        return 0;
    return hci_send_cmd(hci, HCI_CMD_LE_CREATE_CONN_CANCEL, NULL, 0);
}

int m6_hci_send_le_acl(struct m6_bt_hci *hci, uint16_t handle,
                       const uint8_t *l2cap_pdu, size_t len)
{
    if (!hci->le_up || handle != hci->le_handle || !l2cap_pdu || len == 0)
        return -1;
    size_t mtu = (hci->le_acl_mtu >= 27u) ? hci->le_acl_mtu : hci->acl_mtu;
    if (mtu > M6_BT_LE_ACL_BYTES - 5u)
        mtu = M6_BT_LE_ACL_BYTES - 5u;
    size_t frags = (len + mtu - 1u) / mtu;
    if ((size_t)(M6_BT_LE_ACL_Q_LEN - hci->le_acl_q_count) < frags)
        return -1;

    size_t off = 0;
    bool first = true;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > mtu)
            chunk = mtu;
        int idx = (hci->le_acl_q_head + hci->le_acl_q_count) % M6_BT_LE_ACL_Q_LEN;
        struct m6_hci_le_acl_slot *s = &hci->le_acl_q[idx];
        /* LE-U logical link requires PB=0 (First Non-Flushable) on Host->Controller */
        uint16_t pb = first ? 0x0000u : 0x1000u;
        s->buf[0] = HCI_H4_ACL;
        put_le16(&s->buf[1], (uint16_t)((handle & 0x0FFFu) | pb));
        put_le16(&s->buf[3], (uint16_t)chunk);
        memcpy(&s->buf[5], l2cap_pdu + off, chunk);
        s->len = (uint16_t)(5u + chunk);
        hci->le_acl_q_count++;
        off += chunk;
        first = false;
    }
    hci_pump_queues(hci);
    return 0;
}
