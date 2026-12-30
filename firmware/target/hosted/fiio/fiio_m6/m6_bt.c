/*
 * FiiO M6 Bluetooth supervisor.
 *
 * The Samsung SCSC H4 character device (/dev/scsc_h4_0) belongs to whoever
 * opens it first; Android's libbt-vendor does not exist here, and our clean-room
 * GPLv2+ Bluetooth stack runs as a separate binary (m6-bt-a2dp) so a crash or
 * hang in the radio stack cannot take the player with it.
 *
 * Contract:
 *   - One child at a time, reaped exclusively here via waitpid().
 *   - PR_SET_PDEATHSIG=SIGKILL set in the child before execv(), paired with
 *     getppid() != parent check (works even when the player is PID 1 in its
 *     mount/PID namespace).
 *   - Thread-safe: sl_bt_worker calls start/stop/connect/disconnect while the
 *     LVGL timer calls m6_bt_poll() and pcm-m6.c calls m6_bt_get() lock-free.
 *   - Zero idle wakeups when OFF: m6_bt_poll() returns false once OFF+reaped
 *     so the UI timer pauses itself.
 *   - Zero PCM tap activity when OFF: m6_bt_stop() unlinks /usr/data/m6-bt-pcm
 *     and pcm-m6.c gates the tap on m6_bt_get().
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "m6_bt.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef BT_STACK_PATH
#define BT_STACK_PATH  "/usr/data/m6-bt-a2dp"
#endif
#ifndef BT_PCM_FIFO
#define BT_PCM_FIFO    "/usr/data/m6-bt-pcm"
#endif
#ifndef BT_LOG_PATH
#define BT_LOG_PATH    "/usr/data/m6-bt.log"
#endif
#ifndef BT_STATE_PATH
#define BT_STATE_PATH  "/usr/data/m6-bt.state"
#endif
#ifndef BT_PEER_FILE
#define BT_PEER_FILE   "/usr/data/m6-bt-peer"
#endif
#ifndef BT_REQ_DIR
#define BT_REQ_DIR     "/usr/data/m6-bt-req"
#endif
#ifndef BT_SCAN_REQ_PATH
#define BT_SCAN_REQ_PATH "/usr/data/m6-bt-scan.req"
#endif
#ifndef BT_SCAN_RES_PATH
#define BT_SCAN_RES_PATH "/usr/data/m6-bt-scan.results"
#endif
#ifndef BT_INFO_PATH
#define BT_INFO_PATH     "/usr/data/m6-bt.info"
#endif
#ifndef BT_NOISE_REQ_PATH
#define BT_NOISE_REQ_PATH "/usr/data/m6-bt-noise.req"
#endif
#ifndef BT_CAPS_PATH
#define BT_CAPS_PATH     "/usr/data/m6-bt.caps"
#endif
#ifndef BT_CTL_REQ_PATH
#define BT_CTL_REQ_PATH  "/usr/data/m6-bt-ctl.req"
#endif
#ifndef BT_KEYS_PATH
#define BT_KEYS_PATH     "/usr/data/m6-bt-keys.db"
#endif
#ifndef BT_HCI_NODE
#define BT_HCI_NODE    "/dev/scsc_h4_0"
#endif
#ifndef BT_HCI_MAJOR
#define BT_HCI_MAJOR   246
#endif
#ifndef BT_HCI_MINOR
#define BT_HCI_MINOR   0
#endif

static pthread_mutex_t bt_op_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t bt_mtx = PTHREAD_MUTEX_INITIALIZER;
static pid_t bt_pid = -1;
static int bt_state = M6_BT_OFF;
static int bt_ops_pending = 0;
static int bt_last_written_state = -1;
static int bt_log_fd = -1;
static off_t bt_log_off = 0;
static char bt_peer_cached[18];
static char bt_peer_name_cached[64];
static struct m6_bt_battery bt_batt_cached = { .left = -1, .right = -1, .box = -1, .headset = -1 };
static struct m6_bt_caps bt_caps_cached = { .anc_cur = -1, .eq_cur = -1, .sleep_vol = -1 };
static unsigned bt_info_seq_val;
static bool bt_atexit_registered;

static enum m6_bt_state bt_load_state(void);
static bool bt_valid_mac(const char *s);

static void bt_copy_str(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void bt_caps_clear_struct(struct m6_bt_caps *c)
{
    memset(c, 0, sizeof *c);
    c->anc_cur = -1;
    c->eq_cur = -1;
    c->sleep_vol = -1;
}

static void bt_info_clear_locked(bool clear_name)
{
    struct m6_bt_battery empty;
    memset(&empty, 0, sizeof empty);
    empty.left = empty.right = empty.box = empty.headset = -1;
    bool changed = memcmp(&bt_batt_cached, &empty, sizeof empty) != 0;
    bt_batt_cached = empty;
    struct m6_bt_caps cempty;
    bt_caps_clear_struct(&cempty);
    if (memcmp(&bt_caps_cached, &cempty, sizeof cempty) != 0) {
        bt_caps_cached = cempty;
        changed = true;
    }
    if (clear_name && bt_peer_name_cached[0]) {
        bt_peer_name_cached[0] = '\0';
        changed = true;
    }
    if (changed)
        bt_info_seq_val++;
}

static void bt_read_caps_locked(void)
{
    struct m6_bt_caps c;
    bt_caps_clear_struct(&c);
    enum m6_bt_state st = bt_load_state();
    if (st == M6_BT_STREAMING || st == M6_BT_CONTROL || st == M6_BT_CONNECTING) {
        FILE *f = fopen(BT_CAPS_PATH, "r");
        if (f) {
            char line[256];
            while (fgets(line, sizeof line, f)) {
                size_t len = strlen(line);
                while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                    line[--len] = '\0';
                if (strncmp(line, "driver=", 7) == 0) {
                    bt_copy_str(c.driver, sizeof c.driver, line + 7);
                    if (c.driver[0]) c.valid = true;
                } else if (strncmp(line, "brand=", 6) == 0) {
                    bt_copy_str(c.brand, sizeof c.brand, line + 6);
                } else if (strncmp(line, "model=", 6) == 0) {
                    bt_copy_str(c.model, sizeof c.model, line + 6);
                } else if (strncmp(line, "fw=", 3) == 0) {
                    bt_copy_str(c.fw, sizeof c.fw, line + 3);
                } else if (strncmp(line, "anc_modes=", 10) == 0) {
                    bt_copy_str(c.anc_modes, sizeof c.anc_modes, line + 10);
                } else if (strncmp(line, "anc_cur=", 8) == 0) {
                    c.anc_cur = atoi(line + 8);
                } else if (strncmp(line, "anc_level_label=", 16) == 0) {
                    bt_copy_str(c.anc_level_label, sizeof c.anc_level_label, line + 16);
                } else if (strncmp(line, "anc_level=", 10) == 0) {
                    c.anc_level = atoi(line + 10);
                } else if (strncmp(line, "anc_level_min=", 14) == 0) {
                    c.anc_level_min = atoi(line + 14);
                } else if (strncmp(line, "anc_level_max=", 14) == 0) {
                    c.anc_level_max = atoi(line + 14);
                } else if (strncmp(line, "eq_presets=", 11) == 0) {
                    bt_copy_str(c.eq_presets, sizeof c.eq_presets, line + 11);
                } else if (strncmp(line, "eq_cur=", 7) == 0) {
                    c.eq_cur = atoi(line + 7);
                } else if (strncmp(line, "sw=", 3) == 0 && c.switch_count < M6_BT_CAPS_MAX_SWITCHES) {
                    char *p1 = strchr(line + 3, '|');
                    char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
                    if (p1 && p2) {
                        *p1 = '\0';
                        *p2 = '\0';
                        struct m6_bt_switch_cap *sw = &c.switches[c.switch_count++];
                        bt_copy_str(sw->id, sizeof sw->id, line + 3);
                        bt_copy_str(sw->label, sizeof sw->label, p1 + 1);
                        sw->val = atoi(p2 + 1) != 0;
                    }
                } else if (strncmp(line, "act=", 4) == 0 && c.action_count < M6_BT_CAPS_MAX_ACTIONS) {
                    char *p1 = strchr(line + 4, '|');
                    if (p1) {
                        *p1 = '\0';
                        struct m6_bt_action_cap *act = &c.actions[c.action_count++];
                        bt_copy_str(act->id, sizeof act->id, line + 4);
                        bt_copy_str(act->label, sizeof act->label, p1 + 1);
                    }
                } else if (strncmp(line, "sleep=", 6) == 0) {
                    c.sleep_supported = atoi(line + 6) != 0;
                } else if (strncmp(line, "sleep_is_a30=", 13) == 0) {
                    c.sleep_is_a30 = atoi(line + 13) != 0;
                } else if (strncmp(line, "sleep_mode=", 11) == 0) {
                    c.sleep_mode = (uint8_t)atoi(line + 11);
                } else if (strncmp(line, "sleep_default=", 14) == 0) {
                    c.sleep_default = (uint8_t)atoi(line + 14);
                } else if (strncmp(line, "sleep_vol=", 10) == 0) {
                    c.sleep_vol = atoi(line + 10);
                } else if (strncmp(line, "sleep_playing=", 14) == 0) {
                    c.sleep_playing = atoi(line + 14) != 0;
                } else if (strncmp(line, "sleep_slot=", 11) == 0) {
                    c.sleep_slot = (uint8_t)atoi(line + 11);
                } else if (strncmp(line, "sleep_slot_count=", 17) == 0) {
                    c.sleep_slot_count = (uint8_t)atoi(line + 17);
                } else if (strncmp(line, "sleep_slots=", 12) == 0) {
                    bt_copy_str(c.sleep_slots, sizeof c.sleep_slots, line + 12);
                } else if (strncmp(line, "sleep_timer_on=", 15) == 0) {
                    c.sleep_timer_on = atoi(line + 15) != 0;
                } else if (strncmp(line, "sleep_timer_min=", 16) == 0) {
                    c.sleep_timer_min = (uint16_t)atoi(line + 16);
                } else if (strncmp(line, "sleep_timer_max=", 16) == 0) {
                    c.sleep_timer_max = (uint16_t)atoi(line + 16);
                } else if (strncmp(line, "sleep_timer_left_s=", 19) == 0) {
                    c.sleep_timer_left_s = (uint32_t)strtoul(line + 19, NULL, 10);
                } else if (strncmp(line, "sleep_auto_switch=", 18) == 0) {
                    c.sleep_auto_switch = atoi(line + 18) != 0;
                } else if (strncmp(line, "sleep_post_action=", 18) == 0) {
                    c.sleep_post_action = (uint8_t)atoi(line + 18);
                } else if (strncmp(line, "alarm_max=", 10) == 0) {
                    int m = atoi(line + 10);
                    if (m < 0) m = 0;
                    if (m > M6_BT_CAPS_MAX_ALARMS) m = M6_BT_CAPS_MAX_ALARMS;
                    c.alarm_max = (uint8_t)m;
                } else if (strncmp(line, "alarm_has_vol=", 14) == 0) {
                    c.alarm_has_vol = atoi(line + 14) != 0;
                } else if (strncmp(line, "alarm_has_snooze=", 17) == 0) {
                    c.alarm_has_snooze = atoi(line + 17) != 0;
                } else if (strncmp(line, "alarm_tunes=", 12) == 0) {
                    bt_copy_str(c.alarm_tunes, sizeof c.alarm_tunes, line + 12);
                } else if (strncmp(line, "alarm=", 6) == 0) {
                    unsigned id = 0, en = 0, mins = 0, days = 0, tune = 0, vol = 0, snz = 0;
                    if (sscanf(line + 6, "%u|%u|%u|%u|%u|%u|%u",
                               &id, &en, &mins, &days, &tune, &vol, &snz) == 7 &&
                        id < M6_BT_CAPS_MAX_ALARMS) {
                        c.alarms[id].present = true;
                        c.alarms[id].id = (uint8_t)id;
                        c.alarms[id].enabled = (en != 0);
                        c.alarms[id].minutes = (uint16_t)(mins % 1440u);
                        c.alarms[id].days_mask = (uint8_t)days;
                        c.alarms[id].tune = (uint8_t)tune;
                        c.alarms[id].volume = (uint8_t)(vol > 100u ? 100u : vol);
                        c.alarms[id].snooze_min = (uint8_t)snz;
                    }
                } else if (strncmp(line, "upload_supported=", 17) == 0) {
                    c.upload_supported = atoi(line + 17) != 0;
                } else if (strncmp(line, "upload_state=", 13) == 0) {
                    bt_copy_str(c.upload_state, sizeof c.upload_state, line + 13);
                } else if (strncmp(line, "upload_pct=", 11) == 0) {
                    c.upload_pct = atoi(line + 11);
                } else if (strncmp(line, "upload_err=", 11) == 0) {
                    bt_copy_str(c.upload_err, sizeof c.upload_err, line + 11);
                }
            }
            fclose(f);
        }
    }
    if (memcmp(&bt_caps_cached, &c, sizeof c) != 0) {
        bt_caps_cached = c;
        bt_info_seq_val++;
    }
}

static void bt_read_info_locked(void)
{
    enum m6_bt_state st = bt_load_state();
    if (st != M6_BT_STREAMING && st != M6_BT_CONTROL && st != M6_BT_CONNECTING) {
        bt_info_clear_locked(st == M6_BT_OFF || st == M6_BT_FAILED);
        return;
    }
    FILE *f = fopen(BT_INFO_PATH, "r");
    if (!f) {
        bt_info_clear_locked(false);
        return;
    }
    char name[64];
    name[0] = '\0';
    struct m6_bt_battery b;
    memset(&b, 0, sizeof b);
    b.left = b.right = b.box = b.headset = -1;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (strncmp(line, "name=", 5) == 0) {
            bt_copy_str(name, sizeof name, line + 5);
        } else if (strncmp(line, "proto=", 6) == 0) {
            bt_copy_str(b.proto, sizeof b.proto, line + 6);
        } else if (strncmp(line, "has_battery=", 12) == 0) {
            b.valid = atoi(line + 12) != 0;
        } else if (strncmp(line, "aap=", 4) == 0) {
            b.aap = atoi(line + 4) != 0;
        } else if (strncmp(line, "has_headset=", 12) == 0) {
            b.has_headset = atoi(line + 12) != 0;
        } else if (strncmp(line, "left=", 5) == 0) {
            b.left = atoi(line + 5);
        } else if (strncmp(line, "right=", 6) == 0) {
            b.right = atoi(line + 6);
        } else if (strncmp(line, "box=", 4) == 0) {
            b.box = atoi(line + 4);
        } else if (strncmp(line, "headset=", 8) == 0) {
            b.headset = atoi(line + 8);
        } else if (strncmp(line, "left_chg=", 9) == 0) {
            b.left_charging = atoi(line + 9) != 0;
        } else if (strncmp(line, "right_chg=", 10) == 0) {
            b.right_charging = atoi(line + 10) != 0;
        } else if (strncmp(line, "box_chg=", 8) == 0) {
            b.box_charging = atoi(line + 8) != 0;
        } else if (strncmp(line, "headset_chg=", 12) == 0) {
            b.headset_charging = atoi(line + 12) != 0;
        } else if (strncmp(line, "in_ear=", 7) == 0) {
            b.in_ear = atoi(line + 7) != 0;
        } else if (strncmp(line, "noise=", 6) == 0) {
            b.noise = atoi(line + 6);
        }
    }
    fclose(f);

    if (!name[0] && bt_peer_cached[0]) {
        /* Fall back to last scan result name if peer name lookup hasn't returned yet. */
        FILE *sf = fopen(BT_SCAN_RES_PATH, "r");
        if (sf) {
            char sl[256];
            while (fgets(sl, sizeof sl, sf)) {
                if (bt_valid_mac(sl) && strncasecmp(sl, bt_peer_cached, 17) == 0) {
                    size_t slen = strlen(sl);
                    while (slen > 0 && (sl[slen - 1] == '\n' || sl[slen - 1] == '\r'))
                        sl[--slen] = '\0';
                    const char *nm = sl + 17;
                    while (*nm == '\t' || *nm == ' ') nm++;
                    if (*nm) {
                        bt_copy_str(name, sizeof name, nm);
                        break;
                    }
                }
            }
            fclose(sf);
        }
    }

    bool changed = false;
    if (name[0] && strcmp(name, bt_peer_name_cached) != 0) {
        bt_copy_str(bt_peer_name_cached, sizeof bt_peer_name_cached, name);
        changed = true;
    }
    if (memcmp(&bt_batt_cached, &b, sizeof b) != 0) {
        bt_batt_cached = b;
        changed = true;
    }
    if (changed)
        bt_info_seq_val++;
}

static enum m6_bt_state bt_load_state(void)
{
    return (enum m6_bt_state)__atomic_load_n(&bt_state, __ATOMIC_ACQUIRE);
}

static void bt_store_state(enum m6_bt_state st)
{
    __atomic_store_n(&bt_state, (int)st, __ATOMIC_RELEASE);
}

static bool bt_valid_mac(const char *s)
{
    if (!s)
        return false;
    for (int i = 0; i < 17; i++) {
        char c = s[i];
        if ((i % 3) == 2) {
            if (c != ':')
                return false;
        } else {
            bool hex = (c >= '0' && c <= '9') ||
                       (c >= 'A' && c <= 'F') ||
                       (c >= 'a' && c <= 'f');
            if (!hex)
                return false;
        }
    }
    return s[17] == '\0' || s[17] == '\n' || s[17] == '\r' || s[17] == ' ' || s[17] == '\t';
}

static void bt_copy_upper_mac(const char *in, char out[18])
{
    for (int i = 0; i < 17; i++) {
        char c = in[i];
        if (c >= 'a' && c <= 'f')
            c = (char)(c - 'a' + 'A');
        out[i] = c;
    }
    out[17] = '\0';
}

static bool bt_read_peer_locked(char out[18])
{
    int fd = open(BT_PEER_FILE, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char buf[32];
        ssize_t n = read(fd, buf, sizeof buf - 1);
        close(fd);
        if (n >= 17) {
            buf[n] = '\0';
            if (bt_valid_mac(buf)) {
                bt_copy_upper_mac(buf, bt_peer_cached);
                memcpy(out, bt_peer_cached, 18);
                return true;
            }
        }
    }
    if (bt_peer_cached[0]) {
        memcpy(out, bt_peer_cached, 18);
        return true;
    }
    out[0] = '\0';
    return false;
}

static bool bt_write_peer_locked(const char *mac)
{
    if (!bt_valid_mac(mac))
        return false;
    char norm[18];
    bt_copy_upper_mac(mac, norm);
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", BT_PEER_FILE);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        fd = open(BT_PEER_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0)
            return false;
        char line[20];
        memcpy(line, norm, 17);
        line[17] = '\n';
        bool ok = write(fd, line, 18) == 18;
        close(fd);
        if (ok)
            memcpy(bt_peer_cached, norm, 18);
        return ok;
    }
    char line[20];
    memcpy(line, norm, 17);
    line[17] = '\n';
    bool ok = write(fd, line, 18) == 18;
    close(fd);
    if (ok && rename(tmp, BT_PEER_FILE) == 0) {
        memcpy(bt_peer_cached, norm, 18);
        return true;
    }
    unlink(tmp);
    return false;
}

static void bt_note_state_locked(void)
{
    enum m6_bt_state st = bt_load_state();
    if ((int)st == bt_last_written_state)
        return;
    int fd = open(BT_STATE_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    const char *s = m6_bt_text();
    ssize_t wr = write(fd, s, strlen(s));
    if (wr >= 0)
        wr = write(fd, "\n", 1);
    (void)wr;
    close(fd);
    bt_last_written_state = (int)st;
}

/* Parse one log line emitted by m6-bt-a2dp into coarse supervisor state.
 * Ignore peer-controlled lines (M6_PEER_NAME) and anchor prefixes so a remote
 * Bluetooth device name can never spoof supervisor states via log injection. */
static void bt_fold_line_locked(const char *line)
{
    if (strncmp(line, "M6_PEER_NAME ", 13) == 0)
        return;
    enum m6_bt_state st = bt_load_state();
    if (strncmp(line, "A2DP Source: Stream started", 27) == 0)
        st = M6_BT_STREAMING;
    else if (strncmp(line, "M6_BT_CTL_CONNECTED", 19) == 0) {
        if (st != M6_BT_STREAMING)
            st = M6_BT_CONTROL;
    } else if (strncmp(line, "M6_BT_CTL_PROBING", 17) == 0) {
        if (st != M6_BT_STREAMING && st != M6_BT_CONTROL)
            st = M6_BT_CONNECTING;
    } else if (strncmp(line, "M6_BT_DISCONNECTED", 18) == 0 ||
               strncmp(line, "M6_HANGUP", 9) == 0)
        st = M6_BT_IDLE;
    else if (strncmp(line, "A2DP Source: Stream paused", 26) == 0 ||
             strncmp(line, "A2DP Source: Stream released", 28) == 0 ||
             strncmp(line, "A2DP Source: Signaling released", 31) == 0 ||
             strncmp(line, "Signaling connection released", 29) == 0 ||
             strncmp(line, "A2DP Source: Connection failed", 30) == 0) {
        if (st != M6_BT_CONTROL)
            st = M6_BT_IDLE;
    } else if (strncmp(line, "M6_AUTO_CONNECT", 15) == 0 ||
               strncmp(line, "Create A2DP Source connection", 29) == 0 ||
               strstr(line, "trying to connect"))
        st = M6_BT_CONNECTING;
    else if (strncmp(line, "BTstack up and running", 22) == 0 ||
             strncmp(line, "HCI_STATE_WORKING", 17) == 0) {
        if (st == M6_BT_STARTING)
            st = M6_BT_IDLE;
    } else if (strncmp(line, "scsc open failed", 16) == 0 ||
               strncmp(line, "HCI_INIT failed", 15) == 0 ||
               strncmp(line, "BTSTACK_EVENT_POWERON_FAILED", 28) == 0 ||
               strncmp(line, "Unable to open", 14) == 0)
        st = M6_BT_FAILED;
    bt_store_state(st);
}

static void bt_drain_log_locked(void)
{
    if (bt_log_fd < 0) {
        bt_log_fd = open(BT_LOG_PATH, O_RDONLY | O_CLOEXEC);
        if (bt_log_fd < 0)
            return;
        bt_log_off = 0;
    }
    char buf[4096];
    ssize_t n = pread(bt_log_fd, buf, sizeof buf - 1, bt_log_off);
    if (n <= 0)
        return;
    /* Keep whole lines so a keyword split across reads is never missed. */
    ssize_t end = n;
    while (end > 0 && buf[end - 1] != '\n')
        end--;
    if (end == 0) {
        if (n < (ssize_t)(sizeof buf - 1))
            return;
        end = n; /* overlong line without newline: fold anyway so we advance */
    }
    buf[end] = '\0';
    bt_log_off += end;

    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl)
            *nl = '\0';
        bt_fold_line_locked(p);
        if (!nl)
            break;
        p = nl + 1;
    }
}

/* Reap dead child without blocking; returns true if child is still alive. */
static bool bt_check_child_locked(void)
{
    if (bt_pid <= 0)
        return false;
    int st = 0;
    pid_t r = waitpid(bt_pid, &st, WNOHANG);
    if (r == 0)
        return true;
    if (r == bt_pid || (r < 0 && errno == ECHILD)) {
        bt_drain_log_locked();
        bt_pid = -1;
        if (bt_log_fd >= 0) {
            close(bt_log_fd);
            bt_log_fd = -1;
        }
        bt_log_off = 0;
        unlink(BT_PCM_FIFO);
        unlink(BT_INFO_PATH);
        unlink(BT_CAPS_PATH);
        unlink(BT_CTL_REQ_PATH);
        bt_info_clear_locked(true);
        if (bt_load_state() != M6_BT_OFF)
            bt_store_state(M6_BT_FAILED);
        bt_note_state_locked();
        return false;
    }
    return true;
}

static void bt_ensure_node(void)
{
    struct stat st;
    if (stat(BT_HCI_NODE, &st) == 0 && S_ISCHR(st.st_mode))
        return;
    /* In production, m6-gaba-launch creates /dev/scsc_h4_0 before dropping
     * capabilities; this fallback only helps standalone root runs. */
    (void)mknod(BT_HCI_NODE, S_IFCHR | 0660, makedev(BT_HCI_MAJOR, BT_HCI_MINOR));
}

static void bt_ensure_fifo(void)
{
    struct stat st;
    if (stat(BT_PCM_FIFO, &st) == 0) {
        if (S_ISFIFO(st.st_mode))
            return;
        unlink(BT_PCM_FIFO);
    }
    (void)mkfifo(BT_PCM_FIFO, 0660);
}

/* Caller holds bt_op_mtx AND bt_mtx on entry; releases bt_mtx across the
 * nanosleep() waitpid loop so UI m6_bt_poll() / battery / peer reads NEVER
 * stall for up to 1.5 s while the BT helper exits.
 * When restarting is true, keep bt_state at M6_BT_STARTING instead of
 * flickering M6_BT_OFF between stop and the immediately following start. */
static bool bt_stop_locked_ex(bool restarting)
{
    pid_t pid = bt_pid;
    enum m6_bt_state next_st = restarting ? M6_BT_STARTING : M6_BT_OFF;
    if (pid > 0) {
        bt_pid = -1;
        bt_store_state(next_st);
        pthread_mutex_unlock(&bt_mtx);

        kill(pid, SIGTERM);
        struct timespec ts = { 0, 25000000L }; /* 25 ms */
        bool reaped = false;
        for (int i = 0; i < 60; i++) { /* up to 1.5 s */
            int st = 0;
            pid_t r = waitpid(pid, &st, WNOHANG);
            if (r == pid || (r < 0 && errno == ECHILD)) {
                reaped = true;
                break;
            }
            nanosleep(&ts, NULL);
        }
        if (!reaped) {
            kill(pid, SIGKILL);
            for (;;) {
                int st = 0;
                pid_t r = waitpid(pid, &st, 0);
                if (r == pid || (r < 0 && errno == ECHILD))
                    break;
                if (r < 0 && errno == EINTR)
                    continue;
                break;
            }
        }

        pthread_mutex_lock(&bt_mtx);
    }
    if (bt_log_fd >= 0) {
        close(bt_log_fd);
        bt_log_fd = -1;
    }
    bt_log_off = 0;
    unlink(BT_PCM_FIFO);
    unlink(BT_INFO_PATH);
    unlink(BT_NOISE_REQ_PATH);
    unlink(BT_CAPS_PATH);
    unlink(BT_CTL_REQ_PATH);
    bt_info_clear_locked(!restarting);
    bt_store_state(next_st);
    bt_note_state_locked();
    return true;
}

static bool bt_stop_locked(void)
{
    return bt_stop_locked_ex(false);
}

static bool bt_start_locked(void)
{
    if (bt_check_child_locked())
        return true;

    if (access(BT_STACK_PATH, X_OK) != 0) {
        bt_store_state(M6_BT_FAILED);
        bt_note_state_locked();
        return false;
    }

    bt_ensure_node();
    bt_ensure_fifo();

    if (bt_log_fd >= 0) {
        close(bt_log_fd);
        bt_log_fd = -1;
    }
    bt_log_off = 0;

    if (!bt_atexit_registered) {
        bt_atexit_registered = true;
        atexit(m6_bt_stop);
    }

    int lfd = open(BT_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    char mac[18];
    bool has_peer = bt_read_peer_locked(mac);

    /* PR_SET_PDEATHSIG fires when the CALLING THREAD exits, not when the
     * process exits!  When called from a short-lived UI worker pthread
     * (sl_bt_worker), setting PR_SET_PDEATHSIG kills m6-bt-a2dp 1 ms later
     * as soon as the pthread returns.  Only set PR_SET_PDEATHSIG on the main
     * thread (tid == pid); in production m6-gaba-launch runs the player as
     * PID 1 of its own PID namespace, so the kernel automatically SIGKILLs
     * all children if the player exits or crashes. */
    pid_t parent = getpid();
    bool on_main_thread = ((pid_t)syscall(SYS_gettid) == parent);
    pid_t pid = fork();
    if (pid < 0) {
        if (lfd >= 0)
            close(lfd);
        unlink(BT_PCM_FIFO);
        bt_store_state(M6_BT_FAILED);
        bt_note_state_locked();
        return false;
    }
    if (pid == 0) {
        if (on_main_thread) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (getppid() != parent)
                _exit(127);
        }

        int nfd = open("/dev/null", O_RDONLY);
        if (nfd >= 0) {
            dup2(nfd, 0);
            if (nfd > 2)
                close(nfd);
        }
        if (lfd >= 0) {
            dup2(lfd, 1);
            dup2(lfd, 2);
            if (lfd > 2)
                close(lfd);
        }
        /* Do not leak player-owned sysfs power fds (70..78), ALSA, or evdev
         * descriptors into the separate Bluetooth helper process. */
        for (int fd = 3; fd < 256; fd++)
            close(fd);

        /* Keep -l /dev/null so BTstack does not write an unbounded packet log
         * to /tmp.  Pass the selected peer MAC (or --idle when no peer is
         * saved so a forgotten speaker is never reconnected by default). */
        char *argv[6];
        int argc = 0;
        argv[argc++] = (char *)BT_STACK_PATH;
        argv[argc++] = (char *)"-l";
        argv[argc++] = (char *)"/dev/null";
        if (has_peer)
            argv[argc++] = mac;
        else
            argv[argc++] = (char *)"--idle";
        argv[argc] = NULL;

        execv(BT_STACK_PATH, argv);
        _exit(127);
    }

    if (lfd >= 0)
        close(lfd);

    bt_pid = pid;
    bt_store_state(M6_BT_STARTING);
    bt_note_state_locked();
    return true;
}

static bool bt_disconnect_locked(void)
{
    if (!bt_check_child_locked())
        return false;
    if (kill(bt_pid, SIGUSR1) != 0)
        return false;
    enum m6_bt_state st = bt_load_state();
    if (st == M6_BT_STREAMING || st == M6_BT_CONTROL || st == M6_BT_CONNECTING) {
        bt_store_state(M6_BT_IDLE);
        unlink(BT_INFO_PATH);
        unlink(BT_CAPS_PATH);
        unlink(BT_CTL_REQ_PATH);
        bt_info_clear_locked(false);
        bt_note_state_locked();
    }
    return true;
}

/* Request-dir drop: external tools or legacy UI hooks drop 01 (connect) or
 * 02 (disconnect) into BT_REQ_DIR.  Unlink before acting so a signal cannot
 * replay it. */
static int bt_take_req_locked(void)
{
    char p[128];
    snprintf(p, sizeof p, "%s/02", BT_REQ_DIR);
    if (unlink(p) == 0)
        return 2;
    snprintf(p, sizeof p, "%s/01", BT_REQ_DIR);
    if (unlink(p) == 0)
        return 1;
    return 0;
}

bool m6_bt_start(void)
{
    __atomic_fetch_add(&bt_ops_pending, 1, __ATOMIC_ACQ_REL);
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    bool ok = bt_start_locked();
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
    __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
    return ok;
}

void m6_bt_stop(void)
{
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    bt_stop_locked();
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
}

bool m6_bt_connect(const char *mac)
{
    __atomic_fetch_add(&bt_ops_pending, 1, __ATOMIC_ACQ_REL);
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    if (!bt_write_peer_locked(mac)) {
        pthread_mutex_unlock(&bt_mtx);
        pthread_mutex_unlock(&bt_op_mtx);
        __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
        return false;
    }
    /* Restart cleanly so the stack targets the newly selected peer without
     * leaving a stale connection or link attempt open. */
    if (bt_pid > 0)
        bt_stop_locked_ex(true);
    bool ok = bt_start_locked();
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
    __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
    return ok;
}

bool m6_bt_disconnect(void)
{
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    bool ok = bt_disconnect_locked();
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
    return ok;
}

bool m6_bt_reconnect(void)
{
    __atomic_fetch_add(&bt_ops_pending, 1, __ATOMIC_ACQ_REL);
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    char mac[18];
    if (!bt_read_peer_locked(mac)) {
        pthread_mutex_unlock(&bt_mtx);
        pthread_mutex_unlock(&bt_op_mtx);
        __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
        return false;
    }
    if (bt_check_child_locked()) {
        enum m6_bt_state st = bt_load_state();
        if (st == M6_BT_STARTING || st == M6_BT_CONNECTING ||
            st == M6_BT_CONTROL || st == M6_BT_STREAMING) {
            pthread_mutex_unlock(&bt_mtx);
            pthread_mutex_unlock(&bt_op_mtx);
            __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
            return true;
        }
        bt_stop_locked_ex(true);
    }
    bool ok = bt_start_locked();
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
    __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
    return ok;
}

static bool bt_keys_remove_locked(const char *mac)
{
    if (!mac || !mac[0]) {
        return unlink(BT_KEYS_PATH) == 0;
    }
    FILE *in = fopen(BT_KEYS_PATH, "r");
    if (!in)
        return false;
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", BT_KEYS_PATH);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        fclose(in);
        return false;
    }
    (void)fchmod(fd, 0600);
    FILE *out = fdopen(fd, "w");
    if (!out) {
        close(fd);
        unlink(tmp);
        fclose(in);
        return false;
    }
    bool removed = false;
    char line[256];
    while (fgets(line, sizeof line, in)) {
        if (bt_valid_mac(line) && strncasecmp(line, mac, 17) == 0) {
            removed = true;
            continue;
        }
        fputs(line, out);
    }
    fclose(in);
    bool ok = (fflush(out) == 0 && fsync(fileno(out)) == 0);
    if (fclose(out) != 0 || !ok || !removed || rename(tmp, BT_KEYS_PATH) != 0)
        unlink(tmp);
    return removed;
}

static bool bt_scan_remove_locked(const char *mac)
{
    if (!mac || !mac[0]) {
        return unlink(BT_SCAN_RES_PATH) == 0;
    }
    FILE *in = fopen(BT_SCAN_RES_PATH, "r");
    if (!in)
        return false;
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", BT_SCAN_RES_PATH);
    FILE *out = fopen(tmp, "w");
    if (!out) {
        fclose(in);
        return false;
    }
    bool removed = false;
    char line[256];
    while (fgets(line, sizeof line, in)) {
        if (bt_valid_mac(line) && strncasecmp(line, mac, 17) == 0) {
            removed = true;
            continue;
        }
        fputs(line, out);
    }
    fclose(in);
    fclose(out);
    if (removed)
        rename(tmp, BT_SCAN_RES_PATH);
    else
        unlink(tmp);
    return removed;
}

bool m6_bt_forget(const char *mac)
{
    __atomic_fetch_add(&bt_ops_pending, 1, __ATOMIC_ACQ_REL);
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    char saved[18];
    bool had = bt_read_peer_locked(saved);
    bool match = !mac || !mac[0] || (had && strcasecmp(saved, mac) == 0);
    bool key_rm = bt_keys_remove_locked(mac);
    if (match) {
        unlink(BT_PEER_FILE);
        bt_peer_cached[0] = '\0';
        bt_info_clear_locked(true);
    }
    /* If daemon is running and key/peer was removed, restart it in idle mode
     * so the deleted link key is also purged from daemon RAM immediately. */
    if ((match || key_rm) && bt_pid > 0) {
        bt_stop_locked_ex(true);
        bt_start_locked();
    }
    bool scan_rm = bt_scan_remove_locked(mac);
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
    __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
    return match || key_rm || scan_rm;
}

bool m6_bt_scan_start(void)
{
    __atomic_fetch_add(&bt_ops_pending, 1, __ATOMIC_ACQ_REL);
    pthread_mutex_lock(&bt_op_mtx);
    pthread_mutex_lock(&bt_mtx);
    unlink(BT_SCAN_RES_PATH);
    int fd = open(BT_SCAN_REQ_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0)
        close(fd);
    bool ok;
    if (bt_check_child_locked()) {
        ok = (kill(bt_pid, SIGUSR2) == 0);
    } else {
        ok = bt_start_locked();
    }
    pthread_mutex_unlock(&bt_mtx);
    pthread_mutex_unlock(&bt_op_mtx);
    __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
    return ok;
}

int m6_bt_scan_read(struct m6_bt_scan_entry *out, int max)
{
    if (!out || max <= 0)
        return 0;
    FILE *f = fopen(BT_SCAN_RES_PATH, "r");
    if (!f)
        return -1;
    int n = 0;
    char line[256];
    while (n < max && fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len < 17 || !bt_valid_mac(line))
            continue;
        char mac[18];
        bt_copy_upper_mac(line, mac);
        bool dup = false;
        for (int i = 0; i < n; i++) {
            if (strcasecmp(out[i].mac, mac) == 0) {
                dup = true;
                break;
            }
        }
        if (dup)
            continue;
        memcpy(out[n].mac, mac, 18);
        const char *name = line + 17;
        while (*name == '\t' || *name == ' ')
            name++;
        if (*name) {
            size_t nlen = strlen(name);
            if (nlen >= sizeof out[n].name)
                nlen = sizeof out[n].name - 1;
            memcpy(out[n].name, name, nlen);
            out[n].name[nlen] = '\0';
        } else {
            memcpy(out[n].name, mac, 18);
        }
        n++;
    }
    fclose(f);
    return n;
}

bool m6_bt_peer(char out[18])
{
    if (!out)
        return false;
    pthread_mutex_lock(&bt_mtx);
    bool ok = bt_read_peer_locked(out);
    pthread_mutex_unlock(&bt_mtx);
    return ok;
}

bool m6_bt_peer_name(char *out, size_t cap)
{
    if (!out || cap == 0)
        return false;
    pthread_mutex_lock(&bt_mtx);
    bool ok = bt_peer_name_cached[0] != '\0';
    if (ok)
        bt_copy_str(out, cap, bt_peer_name_cached);
    else
        out[0] = '\0';
    pthread_mutex_unlock(&bt_mtx);
    return ok;
}

bool m6_bt_battery_get(struct m6_bt_battery *out)
{
    if (!out)
        return false;
    pthread_mutex_lock(&bt_mtx);
    *out = bt_batt_cached;
    bool ok = bt_batt_cached.valid || bt_batt_cached.aap;
    pthread_mutex_unlock(&bt_mtx);
    return ok;
}

unsigned m6_bt_info_seq(void)
{
    pthread_mutex_lock(&bt_mtx);
    unsigned s = bt_info_seq_val;
    pthread_mutex_unlock(&bt_mtx);
    return s;
}

bool m6_bt_set_noise(int mode)
{
    if (mode < 1 || mode > 4)
        return false;
    pthread_mutex_lock(&bt_mtx);
    bool ok = bt_check_child_locked() && bt_batt_cached.aap;
    if (ok) {
        char tmp[160];
        snprintf(tmp, sizeof tmp, "%s.tmp", BT_NOISE_REQ_PATH);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) {
            FILE *f = fdopen(fd, "w");
            if (f) {
                fprintf(f, "%d\n", mode);
                fflush(f);
                fclose(f);
                ok = (rename(tmp, BT_NOISE_REQ_PATH) == 0);
                if (!ok) unlink(tmp);
            } else {
                close(fd);
                unlink(tmp);
                ok = false;
            }
        } else {
            ok = false;
        }
    }
    pthread_mutex_unlock(&bt_mtx);
    return ok;
}

bool m6_bt_caps_get(struct m6_bt_caps *out)
{
    if (!out)
        return false;
    pthread_mutex_lock(&bt_mtx);
    *out = bt_caps_cached;
    bool ok = bt_caps_cached.valid;
    pthread_mutex_unlock(&bt_mtx);
    return ok;
}

bool m6_bt_ctl_send(const char *cmd)
{
    if (!cmd || !cmd[0])
        return false;
    /* Reject newlines / control bytes to keep command IPC strictly single-line. */
    size_t len = strlen(cmd);
    if (len > 240)
        return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)cmd[i];
        if (ch < 0x20u || ch == 0x7Fu)
            return false;
    }
    pthread_mutex_lock(&bt_mtx);
    enum m6_bt_state st = bt_load_state();
    bool ok = bt_check_child_locked() && (st == M6_BT_STREAMING || st == M6_BT_CONTROL);
    if (ok) {
        char tmp[160];
        snprintf(tmp, sizeof tmp, "%s.tmp", BT_CTL_REQ_PATH);
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) {
            FILE *f = fdopen(fd, "w");
            if (f) {
                /* Preserve any unread queued commands (up to 8) before appending. */
                int rfd = open(BT_CTL_REQ_PATH, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
                if (rfd >= 0) {
                    FILE *rf = fdopen(rfd, "r");
                    if (rf) {
                        char prev[256];
                        int kept = 0;
                        while (kept < 8 && fgets(prev, sizeof prev, rf)) {
                            fputs(prev, f);
                            kept++;
                        }
                        fclose(rf);
                    } else {
                        close(rfd);
                    }
                }
                fprintf(f, "%s\n", cmd);
                fflush(f);
                fclose(f);
                ok = (rename(tmp, BT_CTL_REQ_PATH) == 0);
                if (!ok) unlink(tmp);
            } else {
                close(fd);
                unlink(tmp);
                ok = false;
            }
        } else {
            ok = false;
        }
    }
    pthread_mutex_unlock(&bt_mtx);
    return ok;
}

enum m6_bt_state m6_bt_get(void)
{
    return bt_load_state();
}

const char *m6_bt_text(void)
{
    switch (bt_load_state()) {
    case M6_BT_OFF:        return "Off";
    case M6_BT_STARTING:   return "Starting...";
    case M6_BT_IDLE:       return "On";
    case M6_BT_CONNECTING: return "Connecting...";
    case M6_BT_CONTROL:    return "Sleep mode";
    case M6_BT_STREAMING:  return "Connected";
    case M6_BT_FAILED:     return "Unavailable";
    }
    return "Off";
}

bool m6_bt_poll(void)
{
    int req = 0;
    pthread_mutex_lock(&bt_mtx);
    req = bt_take_req_locked();
    if (req == 2) {
        bt_disconnect_locked();
    } else if (req == 1) {
        /* Avoid blocking UI on stop/fork if another op is in progress. */
        pthread_mutex_unlock(&bt_mtx);
        if (pthread_mutex_trylock(&bt_op_mtx) == 0) {
            __atomic_fetch_add(&bt_ops_pending, 1, __ATOMIC_ACQ_REL);
            pthread_mutex_lock(&bt_mtx);
            if (bt_pid > 0)
                bt_stop_locked_ex(true);
            bt_start_locked();
            pthread_mutex_unlock(&bt_mtx);
            __atomic_fetch_sub(&bt_ops_pending, 1, __ATOMIC_RELEASE);
            pthread_mutex_unlock(&bt_op_mtx);
        }
        pthread_mutex_lock(&bt_mtx);
    }

    if (!bt_check_child_locked()) {
        bool pending = __atomic_load_n(&bt_ops_pending, __ATOMIC_ACQUIRE) > 0;
        pthread_mutex_unlock(&bt_mtx);
        return pending; /* OFF/failed and reaped: caller may pause timer unless op in flight */
    }

    bt_drain_log_locked();
    bt_read_info_locked();
    bt_read_caps_locked();
    bt_note_state_locked();
    pthread_mutex_unlock(&bt_mtx);
    return true;
}
