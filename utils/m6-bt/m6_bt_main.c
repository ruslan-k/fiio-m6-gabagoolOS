/*
 * Clean-room standalone Bluetooth Classic A2DP Source daemon for FiiO M6.
 * Speaks raw HCI H4 over /dev/scsc_h4_0 and implements the exact supervisor
 * contract expected by firmware/target/hosted/fiio/fiio_m6/m6_bt.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "m6_bt_a2dp.h"
#include "m6_bt_batt.h"
#include "m6_bt_ble.h"
#include "m6_bt_hci.h"
#include "m6_bt_l2cap.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define M6_HCI_DEV_DEFAULT   "/dev/scsc_h4_0"
#define M6_PCM_FIFO_DEFAULT  "/usr/data/m6-bt-pcm"
#define M6_PEER_FILE_DEFAULT "/usr/data/m6-bt-peer"
#define M6_KEYS_FILE_DEFAULT "/usr/data/m6-bt-keys.db"
#define M6_PREFS_FILE_DEFAULT "/usr/data/m6-bt-prefs.db"
#define M6_SCAN_REQ_DEFAULT  "/usr/data/m6-bt-scan.req"
#define M6_SCAN_RES_DEFAULT  "/usr/data/m6-bt-scan.results"
#define M6_INFO_FILE_DEFAULT "/usr/data/m6-bt.info"
#define M6_NOISE_REQ_DEFAULT "/usr/data/m6-bt-noise.req"
#define M6_CAPS_FILE_DEFAULT "/usr/data/m6-bt.caps"
#define M6_CTL_REQ_DEFAULT   "/usr/data/m6-bt-ctl.req"
#define M6_WIFI_FREQ_DEFAULT "/usr/data/m6-wifi-freq"

/* 128 KiB PCM ring buffer (~743 ms at 44.1 kHz stereo S16_LE).
 * Pre-fill 80 ms before starting audio pull so Wi-Fi/UI scheduling jitter
 * never empties the ring on the 12 ms cliff edge, and gently speed up TX
 * whenever ring fill exceeds 220 ms so a temporary Wi-Fi PTA stall can never
 * leave the ring pegged at 100% overflowing frames. */
#define PCM_RING_BYTES      (128u * 1024u)
#define PCM_PREFILL_BYTES   (14112u) /* 80 ms @ 44.1 kHz stereo S16_LE */
#define PCM_HIGH_WATER_BYTES (38808u) /* 220 ms @ 44.1 kHz stereo S16_LE */

static int sig_pipe[2] = { -1, -1 };
static volatile sig_atomic_t g_quit;
static volatile sig_atomic_t g_hangup;
static volatile sig_atomic_t g_scan;

static void on_signal(int sig)
{
    int saved = errno;
    if (sig == SIGTERM || sig == SIGINT) g_quit = 1;
    else if (sig == SIGUSR1) g_hangup = 1;
    else if (sig == SIGUSR2) g_scan = 1;
    if (sig_pipe[1] >= 0) {
        uint8_t b = (uint8_t)sig;
        ssize_t r = write(sig_pipe[1], &b, 1);
        (void)r;
    }
    errno = saved;
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

struct m6_bt_app {
    struct m6_bt_hci   hci;
    struct m6_bt_l2cap l2;
    struct m6_bt_a2dp  a2dp;
    struct m6_bt_batt  batt;
    struct m6_bt_ble   ble;
    uint64_t           batt_started_ms;
    uint64_t           a2dp_failed_ms;
    uint64_t           a2dp_reconnect_at_ms;
    int                a2dp_reconnect_tries;
    bool               ctl_connected_announced;

    bool    idle_only;
    bool    has_peer;
    uint8_t peer_bd[6];
    char    peer_name[64];
    bool    auto_connected;
    bool    want_a2dp;

    const char *info_path;
    const char *noise_req_path;
    const char *caps_path;
    const char *ctl_req_path;
    const char *wifi_freq_path;
    uint64_t    last_noise_poll_ms;
    uint64_t    last_wifi_poll_ms;
    int         last_wifi_freq;

    /* PCM FIFO + ring buffer */
    int      pcm_fd;
    uint8_t  ring[PCM_RING_BYTES];
    size_t   ring_r;
    size_t   ring_w;
    size_t   ring_len;
    bool     pcm_flowing;
    uint64_t pcm_prefill_since_ns;
    int16_t  last_l;
    int16_t  last_r;

    /* Exact monotonic A2DP media pacer */
    bool     streaming;
    uint64_t next_pkt_ns;
    bool     pkt_pending;
    int16_t  pending_pcm[15 * 128 * 2];
    size_t   pending_frames;

    /* Stats */
    unsigned long stat_pkts;
    unsigned long stat_under;
    unsigned long stat_over;
    unsigned long stat_stalled;
    uint64_t      stat_last_ns;
};

/* ---- PCM FIFO Ring ---- */

static void pcm_ring_clear(struct m6_bt_app *app)
{
    app->ring_r = 0;
    app->ring_w = 0;
    app->ring_len = 0;
    app->pcm_flowing = false;
    app->pcm_prefill_since_ns = 0;
    app->last_l = 0;
    app->last_r = 0;
}

static void pcm_fifo_open(struct m6_bt_app *app, const char *path)
{
    /* O_RDWR | O_NONBLOCK avoids POLLHUP spin when no writer is open yet,
     * while letting pcm-m6.c open(O_WRONLY | O_NONBLOCK) immediately. */
    app->pcm_fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (app->pcm_fd >= 0) {
        printf("A2DP Source: PCM tap armed (fd=%d)\n", app->pcm_fd);
        fflush(stdout);
    }
}

static void pcm_fifo_drain(struct m6_bt_app *app)
{
    if (app->pcm_fd < 0)
        return;
    uint8_t tmp[4096];
    for (;;) {
        ssize_t n = read(app->pcm_fd, tmp, sizeof tmp);
        if (n <= 0)
            break;
        size_t bytes = (size_t)n;
        /* Keep stereo S16_LE 4-byte frame alignment */
        if (!app->streaming)
            continue; /* Discard stale PCM while not streaming */
        if (bytes > PCM_RING_BYTES - app->ring_len) {
            /* Drop oldest complete 4-byte frames to preserve freshness */
            size_t drop = bytes - (PCM_RING_BYTES - app->ring_len);
            drop = (drop + 3u) & ~3u;
            if (drop > app->ring_len) drop = app->ring_len;
            app->ring_r = (app->ring_r + drop) % PCM_RING_BYTES;
            app->ring_len -= drop;
            app->stat_over++;
        }
        size_t first = PCM_RING_BYTES - app->ring_w;
        if (first > bytes) first = bytes;
        memcpy(&app->ring[app->ring_w], tmp, first);
        if (bytes > first)
            memcpy(&app->ring[0], tmp + first, bytes - first);
        app->ring_w = (app->ring_w + bytes) % PCM_RING_BYTES;
        app->ring_len += bytes;
    }
}

static void pcm_ring_pull(struct m6_bt_app *app, int16_t *dst,
                          size_t stereo_frames, uint64_t now)
{
    size_t want_bytes = stereo_frames * 4u;
    if (!app->pcm_flowing) {
        if (app->ring_len < PCM_PREFILL_BYTES) {
            /* Flush short (<80 ms) UI sound effects after 60 ms so they are
             * never swallowed, while holding continuous streams until a solid
             * 80 ms cushion builds up. */
            if (app->ring_len == 0) {
                app->pcm_prefill_since_ns = 0;
                memset(dst, 0, want_bytes);
                return;
            }
            if (app->pcm_prefill_since_ns == 0) {
                app->pcm_prefill_since_ns = now;
                memset(dst, 0, want_bytes);
                return;
            }
            if (app->ring_len < want_bytes || now - app->pcm_prefill_since_ns < 60000000ULL) {
                memset(dst, 0, want_bytes);
                return;
            }
        }
        app->pcm_flowing = true;
        app->pcm_prefill_since_ns = 0;
    }

    if (app->ring_len >= want_bytes) {
        uint8_t *out = (uint8_t *)dst;
        size_t first = PCM_RING_BYTES - app->ring_r;
        if (first > want_bytes) first = want_bytes;
        memcpy(out, &app->ring[app->ring_r], first);
        if (want_bytes > first)
            memcpy(out + first, &app->ring[0], want_bytes - first);
        app->ring_r = (app->ring_r + want_bytes) % PCM_RING_BYTES;
        app->ring_len -= want_bytes;
        if (stereo_frames > 0) {
            app->last_l = dst[(stereo_frames - 1u) * 2u];
            app->last_r = dst[(stereo_frames - 1u) * 2u + 1u];
        }
    } else {
        /* Smooth 1.5 ms fade-out from last sample instead of hard zero step
         * (prevents audible pop/click on pause or brief producer stall), then
         * re-arm pre-fill to rebuild cushion cleanly. */
        memset(dst, 0, want_bytes);
        size_t ramp = stereo_frames < 64u ? stereo_frames : 64u;
        for (size_t i = 0; i < ramp; i++) {
            int32_t scale = (int32_t)(ramp - 1u - i);
            dst[i * 2u]      = (int16_t)(((int32_t)app->last_l * scale) / (int32_t)ramp);
            dst[i * 2u + 1u] = (int16_t)(((int32_t)app->last_r * scale) / (int32_t)ramp);
        }
        app->last_l = 0;
        app->last_r = 0;
        app->stat_under++;
        app->pcm_flowing = false;
        app->pcm_prefill_since_ns = 0;
    }
}

static void check_wifi_freq(struct m6_bt_app *app, uint64_t now_ms, bool force)
{
    if (!app->hci.ready || !app->wifi_freq_path || !app->wifi_freq_path[0])
        return;
    if (!force && now_ms - app->last_wifi_poll_ms < 2000ULL)
        return;
    app->last_wifi_poll_ms = now_ms;
    int freq = 0;
    FILE *f = fopen(app->wifi_freq_path, "r");
    if (f) {
        if (fscanf(f, "%d", &freq) != 1)
            freq = 0;
        fclose(f);
    }
    if (freq < 2412 || freq > 2484)
        freq = 0;
    if (freq != app->last_wifi_freq) {
        app->last_wifi_freq = freq;
        m6_hci_set_wifi_freq(&app->hci, (unsigned)freq);
    }
}

/* ---- Scan Results Writer ---- */

static void write_scan_results(const struct m6_bt_hci *hci)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", M6_SCAN_RES_DEFAULT);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    for (int i = 0; i < hci->scan_count; i++) {
        char mac[18];
        m6_bt_mac_str(hci->scan_devs[i].bd, mac);
        if (hci->scan_devs[i].has_name && hci->scan_devs[i].name[0])
            fprintf(f, "%s\t%s\n", mac, hci->scan_devs[i].name);
        else
            fprintf(f, "%s\n", mac);
    }
    fflush(f);
    fclose(f);
    rename(tmp, M6_SCAN_RES_DEFAULT);
}

static void write_bt_info(const struct m6_bt_app *app)
{
    if (!app->info_path || !app->info_path[0])
        return;
    if (!app->hci.acl_up) {
        unlink(app->info_path);
        if (app->caps_path)
            unlink(app->caps_path);
        return;
    }
    char mac[18];
    m6_bt_mac_str(app->hci.acl_peer, mac);
    char tmp[180];
    snprintf(tmp, sizeof tmp, "%s.tmp", app->info_path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    const struct m6_bt_batt_info *bi = &app->batt.info;
    fprintf(f, "mac=%s\n", mac);
    fprintf(f, "name=%s\n", app->peer_name);
    fprintf(f, "proto=%s\n", bi->proto);
    fprintf(f, "has_battery=%d\n", bi->has_battery ? 1 : 0);
    fprintf(f, "aap=%d\n", bi->has_aap ? 1 : 0);
    fprintf(f, "has_headset=%d\n", bi->has_headset ? 1 : 0);
    fprintf(f, "left=%d\n", bi->left);
    fprintf(f, "right=%d\n", bi->right);
    fprintf(f, "box=%d\n", bi->box);
    fprintf(f, "headset=%d\n", bi->headset);
    fprintf(f, "left_chg=%d\n", bi->left_charging ? 1 : 0);
    fprintf(f, "right_chg=%d\n", bi->right_charging ? 1 : 0);
    fprintf(f, "box_chg=%d\n", bi->box_charging ? 1 : 0);
    fprintf(f, "headset_chg=%d\n", bi->headset_charging ? 1 : 0);
    fprintf(f, "in_ear=%d\n", bi->in_ear ? 1 : 0);
    fprintf(f, "noise=%d\n", bi->noise);
    fflush(f);
    fclose(f);
    rename(tmp, app->info_path);
    if (app->caps_path)
        m6_bt_caps_write_file(&app->batt.caps, app->caps_path);
}

static void check_noise_request(struct m6_bt_app *app, uint64_t now_ms)
{
    if (!app->hci.acl_up)
        return;
    if (now_ms - app->last_noise_poll_ms < 150ULL)
        return;
    app->last_noise_poll_ms = now_ms;
    if (app->noise_req_path) {
        FILE *f = fopen(app->noise_req_path, "r");
        if (f) {
            int mode = 0;
            if (fscanf(f, "%d", &mode) != 1)
                mode = 0;
            fclose(f);
            unlink(app->noise_req_path);
            if (mode >= 1 && mode <= 4) {
                printf("AAP: noise control request mode=%d rc=%d\n",
                       mode, m6_batt_set_noise(&app->batt, mode));
                fflush(stdout);
            }
        }
    }
    if (app->ctl_req_path) {
        char busy[180];
        snprintf(busy, sizeof busy, "%s.busy", app->ctl_req_path);
        if (rename(app->ctl_req_path, busy) == 0) {
            FILE *f = fopen(busy, "r");
            if (f) {
                char line[256];
                int count = 0;
                while (count < 16 && fgets(line, sizeof line, f)) {
                    size_t len = strlen(line);
                    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                        line[--len] = '\0';
                    if (len > 0) {
                        int rc = m6_batt_handle_ctl(&app->batt, line, now_ms);
                        printf("M6_BT_CTL '%s' -> rc=%d\n", line, rc);
                        fflush(stdout);
                        if (rc == 0 && strcmp(line, "sleep_mode 0") == 0 &&
                            app->hci.acl_up && !app->streaming) {
                            app->a2dp_reconnect_at_ms = now_ms + 700ULL;
                            app->a2dp_reconnect_tries = 3;
                        }
                        count++;
                    }
                }
                fclose(f);
            }
            unlink(busy);
        }
    }
}

static void check_scan_request(struct m6_bt_app *app)
{
    if (!app->hci.ready || app->hci.scanning)
        return;
    if (!g_scan && access(M6_SCAN_REQ_DEFAULT, F_OK) != 0)
        return;
    g_scan = 0;
    unlink(M6_SCAN_REQ_DEFAULT);
    write_scan_results(&app->hci); /* Create empty file immediately */
    m6_hci_scan_start(&app->hci, 6u); /* 6 * 1.28s = 7.68s */
}

/* ---- Media Pacing ---- */

static void try_flush_pending_media(struct m6_bt_app *app)
{
    if (!app->streaming || !app->pkt_pending)
        return;
    if (m6_a2dp_send_pcm_packet(&app->a2dp, app->pending_pcm, app->pending_frames) == 0) {
        app->pkt_pending = false;
        app->stat_pkts++;
    }
}

static void media_tick(struct m6_bt_app *app, uint64_t now)
{
    if (!app->streaming)
        return;

    pcm_fifo_drain(app);
    try_flush_pending_media(app);

    size_t nframes = app->a2dp.max_frames_per_pkt;
    size_t pcm_per_pkt = nframes * app->a2dp.sbc_pcm_frames;
    unsigned rate = app->a2dp.sample_rate_hz ? app->a2dp.sample_rate_hz : 44100u;
    uint64_t pkt_ns = (uint64_t)pcm_per_pkt * 1000000000ULL / (uint64_t)rate;

    if (app->next_pkt_ns == 0)
        app->next_pkt_ns = now;

    /* Prevent unbounded catch-up storm after a long radio stall while still
     * absorbing 60-120 ms 2.4 GHz Wi-Fi PTA coexistence windows smoothly. */
    if (now > app->next_pkt_ns + pkt_ns * 8ULL) {
        app->next_pkt_ns = now;
        if (app->pkt_pending)
            app->stat_stalled++;
    }

    int sent_this_tick = 0;
    while (now >= app->next_pkt_ns && sent_this_tick < 4) {
        if (app->pkt_pending) {
            try_flush_pending_media(app);
            if (app->pkt_pending)
                break;
        }
        if (app->a2dp.sample_rate_hz == 48000u) {
            /* Simple 44.1 -> 48 kHz linear resample fallback if a non-standard sink demands 48k */
            size_t in_frames = (pcm_per_pkt * 441u + 479u) / 480u;
            int16_t raw[15 * 128 * 2];
            if (in_frames > 15u * 128u) in_frames = 15u * 128u;
            pcm_ring_pull(app, raw, in_frames, now);
            for (size_t i = 0; i < pcm_per_pkt; i++) {
                size_t pos = i * 441u;
                size_t idx = pos / 480u;
                size_t frac = pos % 480u;
                size_t idx1 = (idx + 1u < in_frames) ? (idx + 1u) : (in_frames - 1u);
                for (int c = 0; c < 2; c++) {
                    int32_t s0 = raw[idx * 2u + (size_t)c];
                    int32_t s1 = raw[idx1 * 2u + (size_t)c];
                    app->pending_pcm[i * 2u + (size_t)c] =
                        (int16_t)(s0 + ((s1 - s0) * (int32_t)frac) / 480);
                }
            }
        } else {
            pcm_ring_pull(app, app->pending_pcm, pcm_per_pkt, now);
        }
        app->pending_frames = nframes;
        app->pkt_pending = true;
        /* Self-healing ring regulator: if a temporary Wi-Fi PTA stall backed up
         * >220 ms of PCM in app->ring, pace 20% faster until back in the healthy
         * 100-180 ms window so app->ring never saturates and drops frames. */
        uint64_t step_ns = (app->ring_len > PCM_HIGH_WATER_BYTES)
                               ? (pkt_ns * 4ULL / 5ULL)
                               : pkt_ns;
        app->next_pkt_ns += step_ns;
        try_flush_pending_media(app);
        sent_this_tick++;
    }

    if (app->stat_last_ns == 0)
        app->stat_last_ns = now;
    if (now - app->stat_last_ns >= 30000000000ULL) {
        app->stat_last_ns = now;
        unsigned ring_ms = (unsigned)(app->ring_len * 1000u / (44100u * 4u));
        printf("M6_BT_STATS pkts=%lu ring_ms=%u under=%lu over=%lu stalled=%lu\n",
               app->stat_pkts, ring_ms, app->stat_under, app->stat_over, app->stat_stalled);
        fflush(stdout);
    }
}

/* ---- Stack Callbacks ---- */

static void cb_hci_ready(struct m6_bt_hci *hci, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    check_wifi_freq(app, m6_bt_now_ms(), true);
    check_scan_request(app);
    if (hci->scanning)
        return;
    if (!app->auto_connected && !app->idle_only && app->has_peer) {
        char mac[18];
        m6_bt_mac_str(app->peer_bd, mac);
        app->auto_connected = true;
        app->want_a2dp = true;
        printf("M6_AUTO_CONNECT\n");
        printf("Create A2DP Source connection to addr %s\n", mac);
        fflush(stdout);
        m6_hci_connect(hci, app->peer_bd);
    }
}

static void cb_acl_connected(struct m6_bt_hci *hci, uint16_t handle,
                             const uint8_t bd[6], uint8_t status, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)bd;
    if (status != 0) {
        printf("A2DP Source: Connection failed (ACL status=0x%02x)\n", status);
        fflush(stdout);
        app->want_a2dp = false;
        return;
    }
    m6_l2cap_reset(&app->l2, handle);
    m6_a2dp_reset(&app->a2dp);
    m6_batt_reset(&app->batt);
    m6_ble_reset(&app->ble);
    app->batt_started_ms = 0;
    app->a2dp_failed_ms = 0;
    app->a2dp_reconnect_at_ms = 0;
    app->a2dp_reconnect_tries = 0;
    app->ctl_connected_announced = false;
    app->peer_name[0] = '\0';
    {
        char mac[18];
        m6_bt_mac_str(bd, mac);
        m6_batt_set_peer_mac(&app->batt, mac);
    }
    write_bt_info(app);
    if (app->want_a2dp) {
        if (hci->acl_encrypted) {
            m6_hci_query_peer_name(hci, bd);
            m6_batt_start(&app->batt);
            app->batt_started_ms = m6_bt_now_ms();
            m6_a2dp_start_connect(&app->a2dp);
        } else {
            m6_hci_authenticate(hci, handle);
        }
    } else if (!hci->acl_encrypted) {
        /* Authenticate/encrypt incoming paired ACL links before any profile
         * L2CAP channel is allowed to open. */
        m6_hci_authenticate(hci, handle);
    }
}

static void cb_peer_name(struct m6_bt_hci *hci, const uint8_t bd[6],
                         const char *name, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci; (void)bd;
    if (name && name[0]) {
        snprintf(app->peer_name, sizeof app->peer_name, "%s", name);
        printf("M6_PEER_NAME %s\n", app->peer_name);
        fflush(stdout);
        m6_batt_set_peer_name(&app->batt, app->peer_name);
        write_bt_info(app);
    }
}

static void cb_acl_encrypted(struct m6_bt_hci *hci, uint16_t handle,
                             uint8_t status, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci; (void)handle;
    if (status != 0) {
        printf("A2DP Source: Connection failed (auth/enc status=0x%02x)\n", status);
        fflush(stdout);
        app->want_a2dp = false;
        return;
    }
    /* Start SDP/RFCOMM vendor telemetry & peer name lookup immediately on ACL
     * encryption so earbuds in Sleep (Local) mode (which reject A2DP AVDTP)
     * still expose their Soundcore control channel to switch back to Bluetooth! */
    m6_hci_query_peer_name(hci, hci->acl_peer);
    m6_batt_start(&app->batt);
    if (!app->batt_started_ms)
        app->batt_started_ms = m6_bt_now_ms();
    if (app->want_a2dp && app->a2dp.state == A2DP_IDLE)
        m6_a2dp_start_connect(&app->a2dp);
}

static void cb_acl_disconnected(struct m6_bt_hci *hci, uint16_t handle,
                                uint8_t reason, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci; (void)handle; (void)reason;
    app->want_a2dp = false;
    app->streaming = false;
    app->pkt_pending = false;
    app->a2dp_failed_ms = 0;
    app->a2dp_reconnect_at_ms = 0;
    app->a2dp_reconnect_tries = 0;
    app->ctl_connected_announced = false;
    app->peer_name[0] = '\0';
    m6_a2dp_reset(&app->a2dp);
    m6_batt_reset(&app->batt);
    m6_ble_reset(&app->ble);
    app->batt_started_ms = 0;
    m6_l2cap_reset(&app->l2, 0);
    if (app->info_path)
        unlink(app->info_path);
    if (app->caps_path)
        unlink(app->caps_path);
    pcm_ring_clear(app);
}

static void cb_acl_data(struct m6_bt_hci *hci, uint16_t handle, uint8_t pb,
                        const uint8_t *data, uint16_t len, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    if (hci->le_up && handle == hci->le_handle)
        m6_ble_on_acl(&app->ble, handle, pb, data, len, m6_bt_now_ms());
    else
        m6_l2cap_on_acl(&app->l2, handle, pb, data, len);
}

static void cb_le_adv_report(struct m6_bt_hci *hci, uint8_t addr_type,
                             const uint8_t bd[6], const uint8_t *adv,
                             uint8_t adv_len, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci;
    m6_ble_on_adv(&app->ble, addr_type, bd, adv, adv_len, m6_bt_now_ms());
}

static void cb_le_connected(struct m6_bt_hci *hci, uint16_t handle,
                            uint8_t addr_type, const uint8_t bd[6],
                            uint8_t status, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci;
    m6_ble_on_connected(&app->ble, handle, addr_type, bd, status, m6_bt_now_ms());
}

static void cb_le_disconnected(struct m6_bt_hci *hci, uint16_t handle,
                               uint8_t reason, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci;
    m6_ble_on_disconnected(&app->ble, handle, reason, m6_bt_now_ms());
}

static void cb_ble_target(struct m6_bt_batt *b, const uint8_t ble_addr[6],
                          uint32_t model_id, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)b;
    if (app->batt.info.has_battery && !app->batt.info.has_headset)
        return; /* Already have finer TWS battery over Classic */
    m6_ble_query_target(&app->ble, ble_addr, model_id, true, m6_bt_now_ms());
}

static void cb_ble_battery(struct m6_bt_ble *ble, int pct, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)ble;
    m6_batt_on_ble_battery(&app->batt, pct);
}

static void cb_acl_credits(struct m6_bt_hci *hci, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)hci;
    try_flush_pending_media(app);
}

static void cb_scan_update(struct m6_bt_hci *hci, bool finished, void *ud)
{
    (void)ud;
    (void)finished;
    write_scan_results(hci);
}

static void cb_l2cap_open(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)l2;
    if (ch->psm == L2CAP_PSM_AVDTP)
        m6_a2dp_on_l2cap_open(&app->a2dp, ch);
    else
        m6_batt_on_l2cap_open(&app->batt, ch);
}

static void cb_l2cap_closed(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch,
                            uint16_t reason, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)l2;
    if (ch->psm == L2CAP_PSM_AVDTP)
        m6_a2dp_on_l2cap_closed(&app->a2dp, ch, reason);
    else
        m6_batt_on_l2cap_closed(&app->batt, ch, reason);
}

static void cb_l2cap_data(struct m6_bt_l2cap *l2, struct m6_l2cap_ch *ch,
                          const uint8_t *data, size_t len, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)l2;
    if (ch->psm == L2CAP_PSM_AVDTP)
        m6_a2dp_on_l2cap_data(&app->a2dp, ch, data, len);
    else
        m6_batt_on_l2cap_data(&app->batt, ch, data, len);
}

static void cb_avrcp_battery(struct m6_bt_l2cap *l2, uint8_t battery_status, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)l2;
    m6_batt_on_avrcp_battery(&app->batt, battery_status);
}

static void cb_batt_changed(struct m6_bt_batt *b, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)b;
    if (app->hci.acl_up && !app->streaming &&
        m6_batt_has_vendor_ctl(&app->batt) && !app->ctl_connected_announced) {
        app->ctl_connected_announced = true;
        app->a2dp_failed_ms = 0;
        printf("M6_BT_CTL_CONNECTED\n");
        fflush(stdout);
    }
    write_bt_info(app);
}

static void cb_a2dp_streaming(struct m6_bt_a2dp *a2dp, bool on, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)a2dp;
    app->streaming = on;
    app->pkt_pending = false;
    app->next_pkt_ns = 0;
    if (on) {
        app->a2dp_failed_ms = 0;
        app->a2dp_reconnect_at_ms = 0;
        app->a2dp_reconnect_tries = 0;
        app->stat_pkts = 0;
        app->stat_under = 0;
        app->stat_over = 0;
        app->stat_stalled = 0;
        app->stat_last_ns = now_ns();
        m6_hci_query_peer_name(&app->hci, app->hci.acl_peer);
        m6_batt_start(&app->batt);
        if (!app->batt_started_ms)
            app->batt_started_ms = m6_bt_now_ms();
    } else {
        pcm_ring_clear(app);
        if (app->hci.acl_up && m6_batt_has_vendor_ctl(&app->batt)) {
            app->ctl_connected_announced = true;
            printf("M6_BT_CTL_CONNECTED\n");
            fflush(stdout);
            write_bt_info(app);
        }
    }
}

static void cb_a2dp_failed(struct m6_bt_a2dp *a2dp, void *ud)
{
    struct m6_bt_app *app = (struct m6_bt_app *)ud;
    (void)a2dp;
    app->want_a2dp = false;
    if (!app->hci.acl_up)
        return;
    /* Keep Classic ACL alive if vendor control RFCOMM is open or still probing
     * (e.g., Soundcore Sleep A30 in Sleep Mode rejects A2DP but accepts ch=15). */
    if (m6_batt_has_vendor_ctl(&app->batt)) {
        app->ctl_connected_announced = true;
        printf("M6_BT_CTL_CONNECTED\n");
        fflush(stdout);
        return;
    }
    if (app->batt.started && !app->a2dp_reconnect_tries) {
        app->a2dp_failed_ms = m6_bt_now_ms();
        printf("M6_BT_CTL_PROBING\n");
        fflush(stdout);
        return;
    }
    if (!app->a2dp_reconnect_tries)
        m6_hci_disconnect(&app->hci, app->hci.acl_handle, 0x13u);
}

/* ---- CLI / Peer Resolution ---- */

static void resolve_peer(struct m6_bt_app *app, int argc, char **argv,
                         const char **hci_path, const char **keys_path,
                         const char **pcm_path)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--idle") == 0) {
            app->idle_only = true;
        } else if (strcmp(argv[i], "-l") == 0 && i + 1 < argc) {
            i++; /* Ignore legacy BTstack packet-log flag */
        } else if (strcmp(argv[i], "--hci") == 0 && i + 1 < argc) {
            *hci_path = argv[++i];
        } else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) {
            *keys_path = argv[++i];
        } else if (strcmp(argv[i], "--pcm") == 0 && i + 1 < argc) {
            *pcm_path = argv[++i];
        } else if (m6_bt_parse_mac(argv[i], app->peer_bd)) {
            app->has_peer = true;
        }
    }
    if (app->idle_only) {
        app->has_peer = false;
        printf("A2DP Source: idle mode (no peer)\n");
        fflush(stdout);
        return;
    }
    if (!app->has_peer) {
        int fd = open(M6_PEER_FILE_DEFAULT, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            char buf[32];
            ssize_t n = read(fd, buf, sizeof buf - 1);
            close(fd);
            if (n >= 17) {
                buf[n] = '\0';
                if (m6_bt_parse_mac(buf, app->peer_bd))
                    app->has_peer = true;
            }
        }
    }
    if (app->has_peer) {
        char mac[18];
        m6_bt_mac_str(app->peer_bd, mac);
        printf("A2DP Source: peer %s\n", mac);
        fflush(stdout);
    }
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);

    const char *hci_path = M6_HCI_DEV_DEFAULT;
    const char *keys_path = M6_KEYS_FILE_DEFAULT;
    const char *pcm_path = M6_PCM_FIFO_DEFAULT;

    static struct m6_bt_app app;
    memset(&app, 0, sizeof app);
    app.pcm_fd = -1;
    app.info_path = M6_INFO_FILE_DEFAULT;
    app.noise_req_path = M6_NOISE_REQ_DEFAULT;
    app.caps_path = M6_CAPS_FILE_DEFAULT;
    app.ctl_req_path = M6_CTL_REQ_DEFAULT;
    app.wifi_freq_path = M6_WIFI_FREQ_DEFAULT;
    app.last_wifi_freq = -1;
    unlink(app.info_path);
    unlink(app.caps_path);

    /* Best-effort scheduling boost so A2DP pacing stays ahead of Wi-Fi/UI bursts. */
    (void)setpriority(PRIO_PROCESS, 0, -10);

    resolve_peer(&app, argc, argv, &hci_path, &keys_path, &pcm_path);

    if (pipe2(sig_pipe, O_NONBLOCK | O_CLOEXEC) != 0)
        sig_pipe[0] = sig_pipe[1] = -1;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
    sigaction(SIGUSR2, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    int hci_fd = open(hci_path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (hci_fd < 0) {
        printf("scsc open failed: %d (%s)\n", errno, strerror(errno));
        fflush(stdout);
        return 1;
    }
    printf("m6-bt: native GPLv2+ stack opened %s (fd=%d)\n", hci_path, hci_fd);
    fflush(stdout);

    struct m6_bt_hci_cb hci_cb = {
        .on_ready            = cb_hci_ready,
        .on_acl_connected    = cb_acl_connected,
        .on_acl_encrypted    = cb_acl_encrypted,
        .on_acl_disconnected = cb_acl_disconnected,
        .on_acl_data         = cb_acl_data,
        .on_acl_credits      = cb_acl_credits,
        .on_scan_update      = cb_scan_update,
        .on_peer_name        = cb_peer_name,
        .on_le_adv_report    = cb_le_adv_report,
        .on_le_connected     = cb_le_connected,
        .on_le_disconnected  = cb_le_disconnected,
    };
    struct m6_bt_l2cap_cb l2_cb = {
        .on_open          = cb_l2cap_open,
        .on_closed        = cb_l2cap_closed,
        .on_data          = cb_l2cap_data,
        .on_avrcp_battery = cb_avrcp_battery,
    };

    m6_hci_init(&app.hci, hci_fd, keys_path, &hci_cb, &app);
    m6_l2cap_init(&app.l2, &app.hci, &l2_cb, &app);
    m6_a2dp_init(&app.a2dp, &app.l2, cb_a2dp_streaming, cb_a2dp_failed, &app);
    m6_batt_init(&app.batt, &app.l2, cb_batt_changed, &app);
    m6_batt_set_prefs_path(&app.batt, M6_PREFS_FILE_DEFAULT);
    m6_batt_set_ble_cb(&app.batt, cb_ble_target);
    m6_ble_init(&app.ble, &app.hci, cb_ble_battery, &app);

    pcm_fifo_open(&app, pcm_path);
    m6_hci_start(&app.hci);

    while (!g_quit && !app.hci.failed) {
        if (g_hangup) {
            g_hangup = 0;
            printf("M6_HANGUP\n");
            fflush(stdout);
            app.want_a2dp = false;
            m6_batt_reset(&app.batt);
            m6_ble_reset(&app.ble);
            app.batt_started_ms = 0;
            unlink(app.info_path);
            unlink(app.caps_path);
            m6_a2dp_hangup(&app.a2dp);
            if (app.hci.acl_up)
                m6_hci_disconnect(&app.hci, app.hci.acl_handle, 0x13u);
        }
        if (g_scan)
            check_scan_request(&app);

        uint64_t t_ns = now_ns();
        uint64_t t_ms = t_ns / 1000000ULL;
        m6_hci_tick(&app.hci, t_ms);
        m6_batt_tick(&app.batt, t_ms);
        check_noise_request(&app, t_ms);
        check_wifi_freq(&app, t_ms, false);

        /* Grace window after A2DP rejection: stay connected if vendor control
         * channel opened (Sleep Mode), otherwise disconnect ACL after 6.5 s. */
        if (app.a2dp_failed_ms && app.hci.acl_up && !app.streaming) {
            if (m6_batt_has_vendor_ctl(&app.batt)) {
                app.a2dp_failed_ms = 0;
                if (!app.ctl_connected_announced) {
                    app.ctl_connected_announced = true;
                    printf("M6_BT_CTL_CONNECTED\n");
                    fflush(stdout);
                }
            } else if (t_ms >= app.a2dp_failed_ms + 6500ULL) {
                app.a2dp_failed_ms = 0;
                m6_hci_disconnect(&app.hci, app.hci.acl_handle, 0x13u);
            }
        }

        /* After switching Sleep Mode -> Bluetooth (sleep_mode 0), automatically
         * re-establish A2DP media streaming over the live ACL link. */
        if (app.a2dp_reconnect_at_ms && t_ms >= app.a2dp_reconnect_at_ms) {
            if (!app.hci.acl_up || app.streaming) {
                app.a2dp_reconnect_at_ms = 0;
                app.a2dp_reconnect_tries = 0;
            } else if (app.a2dp.state == A2DP_IDLE) {
                printf("A2DP Source: Reconnecting after Sleep -> Bluetooth switch (tries left=%d)\n",
                       app.a2dp_reconnect_tries);
                fflush(stdout);
                app.want_a2dp = true;
                m6_a2dp_start_connect(&app.a2dp);
                app.a2dp_reconnect_tries--;
                if (app.a2dp_reconnect_tries > 0)
                    app.a2dp_reconnect_at_ms = t_ms + 2000ULL;
                else
                    app.a2dp_reconnect_at_ms = 0;
            } else {
                app.a2dp_reconnect_at_ms = t_ms + 500ULL;
            }
        }
        /* If no Classic battery protocol reported within 6 s, try one passive
         * BLE BAS read against the Classic peer's own BD_ADDR. */
        if (app.hci.acl_up && app.batt_started_ms &&
            !app.batt.info.has_battery && !app.ble.have_target &&
            !app.ble.tried_classic_fallback &&
            t_ms - app.batt_started_ms >= 6000ULL) {
            app.ble.tried_classic_fallback = true;
            m6_ble_query_target(&app.ble, app.hci.acl_peer, 0u, false, t_ms);
        }
        bool allow_ble_repoll = app.hci.acl_up &&
                                (!app.batt.info.has_battery || app.batt.info.has_headset);
        m6_ble_tick(&app.ble, t_ms, allow_ble_repoll);
        if (app.streaming)
            media_tick(&app, t_ns);

        /* Compute exact poll() timeout:
         *   - HCI init: 200 ms (handles SCSC reset retry)
         *   - Streaming: exact ms until next RTP packet (~14..20 ms)
         *   - Active BLE GATT transaction: 200 ms
         *   - Idle: infinite (-1) -> 0 Hz wakeups, 0.0% CPU! */
        int timeout_ms = -1;
        if (!app.hci.ready) {
            timeout_ms = 200;
        } else if (app.streaming) {
            uint64_t now2 = now_ns();
            if (app.next_pkt_ns <= now2) {
                timeout_ms = app.pkt_pending ? 5 : 1;
            } else {
                uint64_t diff_ms = (app.next_pkt_ns - now2 + 999999ULL) / 1000000ULL;
                timeout_ms = (diff_ms > 50ULL) ? 50 : (int)diff_ms;
            }
        } else if (m6_bes_is_active(&app.batt.bes)) {
            timeout_ms = 20;
        } else if (m6_brand_has_pending_tx(&app.batt) || app.a2dp_reconnect_at_ms) {
            timeout_ms = 50;
        } else if (m6_ble_is_busy(&app.ble) || app.hci.acl_up) {
            timeout_ms = 200;
        }

        struct pollfd pfds[3];
        int nfds = 0;
        int idx_hci = -1, idx_sig = -1, idx_pcm = -1;

        idx_hci = nfds;
        pfds[nfds].fd = hci_fd;
        pfds[nfds].events = POLLIN | (m6_hci_want_write(&app.hci) ? POLLOUT : 0);
        pfds[nfds].revents = 0;
        nfds++;

        if (sig_pipe[0] >= 0) {
            idx_sig = nfds;
            pfds[nfds].fd = sig_pipe[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }

        /* Only wake on PCM FIFO while streaming (and ring isn't completely full) */
        if (app.pcm_fd >= 0 && app.streaming && app.ring_len < PCM_RING_BYTES - 4096u) {
            idx_pcm = nfds;
            pfds[nfds].fd = app.pcm_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }

        int rc = poll(pfds, (nfds_t)nfds, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            break;
        }

        if (idx_sig >= 0 && (pfds[idx_sig].revents & POLLIN)) {
            uint8_t drain[32];
            while (read(sig_pipe[0], drain, sizeof drain) > 0) {}
        }
        if (idx_hci >= 0) {
            if (pfds[idx_hci].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                printf("m6-bt: HCI fd closed/error\n");
                fflush(stdout);
                break;
            }
            if (pfds[idx_hci].revents & POLLIN) {
                if (m6_hci_on_readable(&app.hci) < 0)
                    break;
            }
            if (pfds[idx_hci].revents & POLLOUT) {
                if (m6_hci_on_writable(&app.hci) < 0)
                    break;
            }
        }
        if (idx_pcm >= 0 && (pfds[idx_pcm].revents & POLLIN)) {
            pcm_fifo_drain(&app);
        }
    }

    if (app.hci.le_up) {
        m6_hci_disconnect(&app.hci, app.hci.le_handle, 0x13u);
        m6_hci_on_writable(&app.hci);
    }
    if (app.hci.acl_up) {
        m6_hci_disconnect(&app.hci, app.hci.acl_handle, 0x13u);
        m6_hci_on_writable(&app.hci);
    }
    if (app.info_path) unlink(app.info_path);
    if (app.pcm_fd >= 0) close(app.pcm_fd);
    if (sig_pipe[0] >= 0) close(sig_pipe[0]);
    if (sig_pipe[1] >= 0) close(sig_pipe[1]);
    close(hci_fd);
    return app.hci.failed ? 1 : 0;
}
