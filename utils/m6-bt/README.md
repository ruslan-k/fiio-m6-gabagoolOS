# Clean-Room Bluetooth Classic A2DP Source Stack (`m6-bt`)

Lightweight, zero-dependency, **GPLv2+** userspace Bluetooth Classic stack for the FiiO M6, speaking raw HCI H4 directly over `/dev/scsc_h4_0` (Samsung SCSC `mx140` / `S610`).

Self-contained clean-room C11 implementation (~90 KiB stripped ARM musl binary, `libc.so` only) shipped directly in GPLv2+ GabagoolOS releases.

## Features

- **HCI H4 (`m6_bt_hci.c`)**: Non-blocking fragmented H4 framing, cold-boot SCSC `HCI_Reset` retry, HCI command & ACL/LE-ACL credit flow control, Classic Inquiry + EIR + Remote Name Request, SSP Just Works pairing, legacy PIN fallback, fail-closed `0600` persistent link-key store (`/usr/data/m6-bt-keys.db`), and minimal Dual-Mode BLE Central HCI (`LE Set Scan`, `LE Create Connection`, `LE Meta`).
- **L2CAP, SDP & AVRCP (`m6_bt_l2cap.c`)**: Basic Mode L2CAP signaling (including Pending `ConnRsp`, `InfoReq`, `EchoReq`, ACL reassembly & fragmentation), paginated SDP server (A2DP Source `0x110A`, AVRCP Target `0x110C`, AVRCP Controller `0x110E`, tested down to 48-byte peer MTU), and AVCTP/AVRCP Target responder (`Pass-Through`, `GetCapabilities`, `GetPlayStatus`, `RegisterNotification`).
- **AVDTP 1.3 & A2DP Source (`m6_bt_a2dp.c`)**: Outgoing and incoming AVDTP signaling, automatic AVDTP 1.2 `GET_CAPABILITIES` fallback, SBC capability intersection (up to A2DP High Quality `bitpool=53`, 328 kbps @ 44.1 kHz Joint Stereo), and single-ACL-packet RTP v2 media framing.
- **Headphone & Case Battery Telemetry (`m6_bt_batt.c`, `m6_bt_ble.c`)**: Single-pass RFCOMM `0x0003` SDP discovery, Apple AAP (L2CAP PSM `0x1001`, L/R/Case + charging + bidirectional ANC + extended switches), Google Fast Pair Message Stream (RFCOMM, L/R/Case + Model ID / BLE address), HFP AG AT SLC (`AT+BIEV`, `AT+IPHONEACCEV`, `AT+XEVENT`, `AT+CBC`, `AT+CSRBATT`), AVRCP battery fallback, and minimal unpaired BLE GATT Battery Service (`0x180F`/`0x2A19`, including Marshall Emberton II `15AE46` 2.5 s double-read and immediate LE disconnect).
- **Multi-Brand Classic BT Control & Sleep A20/A30 (`m6_bt_brands.c`, `m6_bt_ctl.c`)**: Universal `/usr/data/m6-bt.caps` capability export + `/usr/data/m6-bt-ctl.req` command channel across 13 Classic BT protocol families (20+ brands): Apple AirPods/Beats (AAP), Anker Soundcore (incl. full Sleep A20 `A6611` / Sleep A30 `D1301` listening & default mode, local sleep volume, preview, auto-stop countdown & `HH:MM` schedule, post-sleep action, auto-switch, internal earbud alarms + RTC sync), Sony MDR v1/v2, Samsung Galaxy Buds, Bose BMAP, Nothing/CMF, Huawei/Honor MBB, Qualcomm GAIA (Sennheiser, SoundPEATS, Audio-Technica, Moondrop), OnePlus/OPPO/realme OPOv1, Edifier, Xiaomi/Redmi/POCO RCSP, EarFun, JBL, Technics Airoha RACE, and 1MORE.
- **BES RFCOMM Sleep Audio Uploader (`m6_bt_bes.c`)**: Direct in-RAM Noise Wall DSP (`apps/sloppy/sloppy_noise_dsp.h`, 32 kHz → anti-aliased 16 kHz mono + 2 s equal-power loop crossfade) → `m6_sbc.c` mono SBC (`128 kbps` with automatic `72 kbps` fallback) → 256-byte `0x36363131` CRC-16/XMODEM container + non-blocking BES RFCOMM transfer state machine with segment CRC-32 verification and retry.
- **Clean-Room SBC Encoder (`m6_sbc.c`)**: Fixed-point Q15 C11 encoder implemented from the Bluetooth A2DP v1.3.2 Specification Appendix B (4/8 subbands, 4/8/12/16 blocks, Mono/Dual/Stereo/Joint Stereo, Loudness/SNR allocation, CRC-8 `0x1D`; verified >60 dB SNR against `ffmpeg -f sbc`).
- **Power-First Event Loop (`m6_bt_main.c`)**: Single `poll()` loop with self-pipe signals, `O_RDWR` FIFO tap (zero `POLLHUP` spin), exact `CLOCK_MONOTONIC` RTP pacing while streaming, and infinite `-1` poll sleep while idle (`0.00%` CPU, `0` wakeups/s).

## Build & Test

```sh
cd utils/m6-bt
make test   # Host unit tests (SBC, HCI, SSP, EIR scan, L2CAP, SDP, AVRCP, AVDTP/A2DP)
make arm    # Cross-compile ARM musl binary -> utils/m6-bt/m6-bt-a2dp
```

Deploy to FiiO M6:

```sh
# Copy utils/m6-bt/m6-bt-a2dp -> /data/local/br/usr/data/m6-bt-a2dp (0755 root:root)
```
