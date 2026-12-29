#!/bin/bash
# Host unit test for the clean-room GPLv2+ FiiO M6 Bluetooth stack (utils/m6-bt).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DIR="$ROOT/utils/m6-bt"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# 1. Protocol & unit test suite (HCI H4, SSP, link-key DB, EIR scan, L2CAP, SDP, AVRCP, AVDTP/A2DP, AAP/FastPair/Soundcore/HFP/BLE)
gcc -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE \
    "$DIR/test_m6_bt.c" "$DIR/m6_sbc.c" "$DIR/m6_bt_hci.c" "$DIR/m6_bt_l2cap.c" "$DIR/m6_bt_a2dp.c" "$DIR/m6_bt_ctl.c" "$DIR/m6_bt_bes.c" "$DIR/m6_bt_brands.c" "$DIR/m6_bt_batt.c" "$DIR/m6_bt_ble.c" \
    -lm -o "$TMP/test_m6_bt"
"$TMP/test_m6_bt" >/dev/null

# 2. Verify full daemon compiles cleanly on host
gcc -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE \
    "$DIR/m6_sbc.c" "$DIR/m6_bt_hci.c" "$DIR/m6_bt_l2cap.c" "$DIR/m6_bt_a2dp.c" "$DIR/m6_bt_ctl.c" "$DIR/m6_bt_bes.c" "$DIR/m6_bt_brands.c" "$DIR/m6_bt_batt.c" "$DIR/m6_bt_ble.c" "$DIR/m6_bt_main.c" \
    -lm -o "$TMP/m6-bt-a2dp"

# 3. If ffmpeg is available, verify SBC bitstream decodes cleanly with >40 dB SNR
if command -v ffmpeg >/dev/null 2>&1 && ffmpeg -decoders 2>/dev/null | grep -q ' sbc '; then
    cat > "$TMP/sbc_check.c" << 'EOF'
#include <math.h>
#include <stdio.h>
#include "m6_sbc.h"
int main(int argc, char **argv) {
    (void)argc;
    struct m6_sbc_config cfg = { M6_SBC_FREQ_44100, 16, M6_SBC_MODE_JOINT_STEREO, M6_SBC_ALLOC_LOUDNESS, 8, 53 };
    struct m6_sbc_encoder enc;
    if (m6_sbc_init(&enc, &cfg) != 0) return 2;
    FILE *fs = fopen(argv[1], "wb"), *fp = fopen(argv[2], "wb");
    int16_t pcm[128 * 2]; uint8_t sbc[256];
    for (int f = 0; f < 100; f++) {
        for (int i = 0; i < 128; i++) {
            double t = (double)(f * 128 + i) / 44100.0;
            pcm[i * 2]     = (int16_t)(20000.0 * sin(2.0 * 3.141592653589793 * 440.0 * t));
            pcm[i * 2 + 1] = (int16_t)(18000.0 * sin(2.0 * 3.141592653589793 * 1000.0 * t));
        }
        fwrite(pcm, sizeof(int16_t), 256, fp);
        int n = m6_sbc_encode(&enc, pcm, 2, sbc, sizeof sbc);
        if (n <= 0) return 3;
        fwrite(sbc, 1, (size_t)n, fs);
    }
    fclose(fs); fclose(fp);
    return 0;
}
EOF
    gcc -O2 -Wall -Wextra -Werror -I"$DIR" "$TMP/sbc_check.c" "$DIR/m6_sbc.c" -lm -o "$TMP/sbc_check"
    "$TMP/sbc_check" "$TMP/out.sbc" "$TMP/ref.pcm"
    ffmpeg -v error -y -f sbc -i "$TMP/out.sbc" -f s16le -acodec pcm_s16le "$TMP/dec.pcm"
    python3 - "$TMP/ref.pcm" "$TMP/dec.pcm" << 'PY'
import sys, struct, math
ref = struct.unpack("<" + "h" * (len(open(sys.argv[1], "rb").read()) // 2), open(sys.argv[1], "rb").read())
dec = struct.unpack("<" + "h" * (len(open(sys.argv[2], "rb").read()) // 2), open(sys.argv[2], "rb").read())
rl = [float(ref[2*i]) for i in range(len(ref)//2)]
dl = [float(dec[2*i]) for i in range(len(dec)//2)]
best = max(10*math.log10(sum(rl[i]**2 for i in range(400, len(rl)-200)) / max(1e-9, sum((rl[i]-dl[i+lag])**2 for i in range(400, len(rl)-200)))) for lag in range(0, 100))
assert best > 50.0, f"Low SBC SNR: {best:.1f} dB"
PY
    echo "m6-bt-stack-test: ok (HCI/L2CAP/SDP/AVRCP/AVDTP/A2DP + ffmpeg SBC SNR >50 dB)"
    # 4. Verify Noise Wall -> 16 kHz mono SBC -> 0x36363131 BES container decodes cleanly
    cat > "$TMP/bes_check.c" << 'EOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m6_bt_bes.h"
int main(int argc, char **argv) {
    (void)argc;
    struct m6_bes_nw_params np;
    memset(&np, 0, sizeof np);
    np.ch[2] = 40; np.ch[4] = 50; np.ch[6] = 75;
    np.tone = 75; np.master = 85; np.dur_s = 6;
    uint8_t *buf = NULL; size_t len = 0;
    if (m6_bes_build_noisewall_container(&np, "TestNW", 12345ULL, &buf, &len) != 0) return 2;
    if (!m6_bes_verify_container(buf, len)) return 3;
    FILE *f = fopen(argv[1], "wb");
    if (!f) return 4;
    fwrite(buf + M6_BES_HEADER_SIZE, 1, len - M6_BES_HEADER_SIZE, f);
    fclose(f);
    free(buf);
    return 0;
}
EOF
    gcc -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -D_GNU_SOURCE -I"$DIR" "$TMP/bes_check.c" "$DIR/m6_bt_bes.c" "$DIR/m6_bt_ctl.c" "$DIR/m6_sbc.c" -lm -o "$TMP/bes_check"
    "$TMP/bes_check" "$TMP/nw.sbc"
    ffmpeg -v error -y -f sbc -i "$TMP/nw.sbc" -f s16le -acodec pcm_s16le "$TMP/nw.pcm"
    python3 - "$TMP/nw.pcm" << 'PY'
import sys, struct, math
raw = open(sys.argv[1], "rb").read()
samples = struct.unpack("<" + "h" * (len(raw) // 2), raw)
assert len(samples) >= 16000 * 5, f"Too few decoded samples: {len(samples)}"
rms = math.sqrt(sum(s * s for s in samples) / len(samples))
assert 500.0 < rms < 25000.0, f"Unexpected Noise Wall SBC RMS: {rms:.1f}"
PY
    echo "m6-bt-bes-noisewall: ok (16 kHz mono SBC container verified via ffmpeg)"
else
    echo "m6-bt-stack-test: ok (HCI/L2CAP/SDP/AVRCP/AVDTP/A2DP)"
fi
