#!/bin/bash
# Unit test for FiiO M6 Bluetooth supervisor (m6_bt.c):
#   - zero-wakeup invariant: m6_bt_poll() returns false in OFF
#   - log parser does not false-fail on "btstack_uart_scsc.c"
#   - state transitions STARTING -> IDLE -> CONNECTING -> STREAMING
#   - connect switches peer MAC + reaps previous child cleanly
#   - disconnect sends SIGUSR1 without killing child
#   - stop kills + reaps child and unlinks PCM FIFO
set -euo pipefail
cd "$(dirname "$0")/.."

TMP=$(mktemp -d "${TMPDIR:-/tmp}/m6-bt-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT

# Fake BTstack binary that logs realistic lines, records argv, and handles SIGUSR1/SIGUSR2.
cat >"$TMP/fake-bt" <<EOF
#!/bin/sh
echo "ARGV:\$*"
echo "btstack_uart_scsc.c.97: scsc h4 open fd 9"
echo "BTstack up and running on 22:22:F5:CA:0C:8C."
echo "b - Create A2DP Source connection to addr 50:5E:5C:2D:4C:02, cid 0x01."
echo "A2DP Source: Stream started."
trap 'echo "M6_HANGUP"' USR1
trap 'printf "11:22:33:44:55:66\tTest Speaker\nAA:BB:CC:DD:EE:FF\tHeadphones\n" > "$TMP/m6-bt-scan.results"; echo "M6_SCAN_DONE count=2"' USR2
trap 'echo "M6_BT_DISCONNECTED reason=0x08 handle=0x0001"' HUP
trap 'sleep 0.08; exit 0' TERM INT
while :; do
    sleep 1 &
    wait \$! 2>/dev/null || true
done
EOF
chmod +x "$TMP/fake-bt"
mkdir -p "$TMP/req"
: > "$TMP/fake-hci"

cat >"$TMP/test_m6_bt.c" <<'EOF'
#include "m6_bt.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void *worker_start_bt(void *arg)
{
    (void)arg;
    assert(m6_bt_start() == true);
    return NULL;
}

static volatile int g_reconn_done;
static void *worker_reconnect_bt(void *arg)
{
    const char *mac = (const char *)arg;
    assert(m6_bt_connect(mac) == true);
    __atomic_store_n(&g_reconn_done, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void wait_state(enum m6_bt_state want)
{
    for (int i = 0; i < 60; i++) {
        m6_bt_poll();
        if (m6_bt_get() == want) return;
        usleep(50000);
    }
    fprintf(stderr, "timeout waiting for state %d, got %d (%s)\n",
            (int)want, (int)m6_bt_get(), m6_bt_text());
    assert(0);
}

int main(void)
{
    struct stat st;
    char peer[18];

    /* 1. Zero-wakeup invariant when OFF */
    assert(m6_bt_get() == M6_BT_OFF);
    assert(m6_bt_poll() == false);

    /* 2. Start from a short-lived worker pthread (like sl_bt_worker): child
     * MUST survive worker thread exit (no PR_SET_PDEATHSIG SIGKILL) and reach
     * STREAMING without false M6_BT_FAILED on "scsc" line. */
    pthread_t th;
    assert(pthread_create(&th, NULL, worker_start_bt, NULL) == 0);
    assert(pthread_join(th, NULL) == 0);
    usleep(150000);
    assert(stat(BT_PCM_FIFO, &st) == 0 && S_ISFIFO(st.st_mode));
    wait_state(M6_BT_STREAMING);
    assert(m6_bt_poll() == true);

    /* 3. Connect switches peer MAC, passes argv, reaps old child WITHOUT
     * letting concurrent m6_bt_poll() return false or flicker M6_BT_OFF! */
    g_reconn_done = 0;
    pthread_t th_rc;
    assert(pthread_create(&th_rc, NULL, worker_reconnect_bt, (void *)"AA:BB:CC:DD:EE:FF") == 0);
    int polls_during_rc = 0;
    while (!__atomic_load_n(&g_reconn_done, __ATOMIC_ACQUIRE)) {
        assert(m6_bt_poll() == true);
        assert(m6_bt_get() != M6_BT_OFF);
        polls_during_rc++;
        usleep(2000);
    }
    assert(pthread_join(th_rc, NULL) == 0);
    assert(polls_during_rc >= 5);
    assert(m6_bt_peer(peer) == true);
    assert(strcmp(peer, "AA:BB:CC:DD:EE:FF") == 0);
    wait_state(M6_BT_STREAMING);

    /* 3a. Sleep-mode probing (AVDTP rejected while SDP/RFCOMM ch=15 still opens)
     * MUST stay M6_BT_CONNECTING so m6_bt_reconnect() does NOT kill the child. */
    FILE *logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("M6_AUTO_CONNECT\nA2DP Source: Signaling released.\nM6_BT_CTL_PROBING\n", logf);
    fclose(logf);
    wait_state(M6_BT_CONNECTING);
    assert(m6_bt_reconnect() == true);
    assert(m6_bt_get() == M6_BT_CONNECTING);
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("M6_BT_CTL_CONNECTED\n", logf);
    fclose(logf);
    wait_state(M6_BT_CONTROL);
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Stream started.\n", logf);
    fclose(logf);
    wait_state(M6_BT_STREAMING);

    /* 3b. Remote HCI disconnect log line returns supervisor to IDLE immediately */
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("M6_BT_DISCONNECTED reason=0x08 handle=0x0001\n", logf);
    fclose(logf);
    wait_state(M6_BT_IDLE);
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Stream started, a2dp_cid 0x01, local_seid 0x01\n", logf);
    fclose(logf);
    wait_state(M6_BT_STREAMING);
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Signaling released.\n", logf);
    fclose(logf);
    wait_state(M6_BT_IDLE);
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Stream started, a2dp_cid 0x01, local_seid 0x01\n", logf);
    fclose(logf);
    wait_state(M6_BT_STREAMING);

    /* 3c. Sleep-mode Control-only state stays connected for sleep_mode 0 switch back */
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Signaling released.\nM6_BT_CTL_CONNECTED\n", logf);
    fclose(logf);
    wait_state(M6_BT_CONTROL);
    assert(strcmp(m6_bt_text(), "Sleep mode") == 0);
    assert(m6_bt_ctl_send("sleep_mode 0") == true);
    /* Retry failure while in Sleep mode must NOT drop M6_BT_CONTROL */
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Signaling released.\n", logf);
    fclose(logf);
    m6_bt_poll();
    assert(m6_bt_get() == M6_BT_CONTROL);
    /* Reconnected A2DP returns smoothly to M6_BT_STREAMING */
    logf = fopen(BT_LOG_PATH, "a");
    assert(logf != NULL);
    fputs("A2DP Source: Stream started (44100 Hz, bp=39, 7 frames/pkt)\n", logf);
    fclose(logf);
    wait_state(M6_BT_STREAMING);

    /* Verify argv in log contains the peer MAC */
    FILE *f = fopen(BT_LOG_PATH, "r");
    assert(f != NULL);
    char buf[4096];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    assert(strstr(buf, "AA:BB:CC:DD:EE:FF") != NULL);

    /* 4. Disconnect signals SIGUSR1, moves to IDLE, keeps stack alive */
    assert(m6_bt_disconnect() == true);
    assert(m6_bt_get() == M6_BT_IDLE);
    assert(m6_bt_poll() == true);

    /* 4b. Scan triggers SIGUSR2 and reads discovered MAC + real names */
    assert(m6_bt_scan_start() == true);
    struct m6_bt_scan_entry devs[8];
    int ndevs = -1;
    for (int i = 0; i < 40; i++) {
        ndevs = m6_bt_scan_read(devs, 8);
        if (ndevs == 2) break;
        usleep(50000);
    }
    assert(ndevs == 2);
    assert(strcmp(devs[0].mac, "11:22:33:44:55:66") == 0);
    assert(strcmp(devs[0].name, "Test Speaker") == 0);
    assert(strcmp(devs[1].mac, "AA:BB:CC:DD:EE:FF") == 0);
    assert(strcmp(devs[1].name, "Headphones") == 0);

    /* 5. Forget clears both peer file AND matching scan result */
    assert(m6_bt_forget("AA:BB:CC:DD:EE:FF") == true);
    assert(m6_bt_peer(peer) == false);
    ndevs = m6_bt_scan_read(devs, 8);
    assert(ndevs == 1);
    assert(strcmp(devs[0].mac, "11:22:33:44:55:66") == 0);

    /* 5b. Peer name, battery/case state, info_seq, noise request, and clear on disconnect/stop */
    assert(m6_bt_connect("11:22:33:44:55:66") == true);
    wait_state(M6_BT_STREAMING);
    unsigned seq0 = m6_bt_info_seq();
    FILE *inf = fopen(BT_INFO_PATH, "w");
    assert(inf != NULL);
    fputs("mac=11:22:33:44:55:66\nname=AirPods Pro\nproto=AAP\n"
          "has_battery=1\naap=1\nhas_headset=0\n"
          "left=88\nright=84\nbox=62\nheadset=-1\n"
          "left_chg=0\nright_chg=0\nbox_chg=1\nheadset_chg=0\n"
          "in_ear=1\nnoise=2\n", inf);
    fclose(inf);
    assert(m6_bt_poll() == true);
    assert(m6_bt_info_seq() > seq0);
    char pname[64];
    assert(m6_bt_peer_name(pname, sizeof pname) == true);
    assert(strcmp(pname, "AirPods Pro") == 0);
    struct m6_bt_battery mb;
    assert(m6_bt_battery_get(&mb) == true);
    assert(mb.valid && mb.aap && mb.left == 88 && mb.right == 84 && mb.box == 62);
    assert(!mb.left_charging && !mb.right_charging && mb.box_charging && mb.noise == 2);
    assert(m6_bt_set_noise(3) == true);
    FILE *nf = fopen(BT_NOISE_REQ_PATH, "r");
    assert(nf != NULL);
    int nmode = 0;
    assert(fscanf(nf, "%d", &nmode) == 1 && nmode == 3);
    fclose(nf);
    assert(m6_bt_disconnect() == true);
    assert(m6_bt_battery_get(&mb) == false);

    /* 6. Stop kills + reaps child, unlinks FIFO, poll returns false */
    m6_bt_stop();
    assert(m6_bt_get() == M6_BT_OFF);
    assert(stat(BT_PCM_FIFO, &st) != 0);
    assert(m6_bt_poll() == false);
    assert(m6_bt_peer_name(pname, sizeof pname) == false);

    printf("m6-bt-test: ok\n");
    return 0;
}
EOF

gcc -O2 -Wall -Wextra -Werror -pthread \
    -Ifirmware/target/hosted/fiio/fiio_m6 \
    -DBT_STACK_PATH="\"$TMP/fake-bt\"" \
    -DBT_PCM_FIFO="\"$TMP/m6-bt-pcm\"" \
    -DBT_LOG_PATH="\"$TMP/m6-bt.log\"" \
    -DBT_STATE_PATH="\"$TMP/m6-bt.state\"" \
    -DBT_PEER_FILE="\"$TMP/m6-bt-peer\"" \
    -DBT_REQ_DIR="\"$TMP/req\"" \
    -DBT_SCAN_REQ_PATH="\"$TMP/m6-bt-scan.req\"" \
    -DBT_SCAN_RES_PATH="\"$TMP/m6-bt-scan.results\"" \
    -DBT_INFO_PATH="\"$TMP/m6-bt.info\"" \
    -DBT_NOISE_REQ_PATH="\"$TMP/m6-bt-noise.req\"" \
    -DBT_CAPS_PATH="\"$TMP/m6-bt.caps\"" \
    -DBT_CTL_REQ_PATH="\"$TMP/m6-bt-ctl.req\"" \
    -DBT_KEYS_PATH="\"$TMP/m6-bt-keys.db\"" \
    -DBT_HCI_NODE="\"$TMP/fake-hci\"" \
    firmware/target/hosted/fiio/fiio_m6/m6_bt.c \
    "$TMP/test_m6_bt.c" \
    -o "$TMP/test_m6_bt"

"$TMP/test_m6_bt"
