# Clean-Room Bluetooth Classic A2DP Source Stack (`m6-bt`)

Lightweight, zero-dependency, **GPLv2+** userspace Bluetooth Classic stack for the FiiO M6, speaking raw HCI H4 directly over `/dev/scsc_h4_0` (Samsung SCSC `mx140` / `S610`).

Replaces BlueKitchen BTstack (`utils/m6-btstack/`, non-commercial license) with a self-contained ~3.6k-LOC C11 implementation (~50 KiB ARM musl binary vs 2.5 MiB) that can be shipped directly in public GPLv2+ GabagoolOS releases.

## Features

- **HCI H4 (`m6_bt_hci.c`)**: Non-blocking fragmented H4 framing, cold-boot SCSC `HCI_Reset` retry, HCI command & ACL credit flow control, Classic Inquiry + EIR + Remote Name Request, SSP Just Works pairing, legacy PIN fallback, automatic stale link-key recovery, and persistent key store (`/usr/data/m6-bt-keys.db`).
- **L2CAP, SDP & AVRCP (`m6_bt_l2cap.c`)**: Basic Mode L2CAP signaling (including Pending `ConnRsp`, `InfoReq`, `EchoReq`, ACL reassembly & fragmentation), paginated SDP server (A2DP Source `0x110A`, AVRCP Target `0x110C`, AVRCP Controller `0x110E`, tested down to 48-byte peer MTU), and AVCTP/AVRCP Target responder (`Pass-Through`, `GetCapabilities`, `GetPlayStatus`, `RegisterNotification`).
- **AVDTP 1.3 & A2DP Source (`m6_bt_a2dp.c`)**: Outgoing and incoming AVDTP signaling, automatic AVDTP 1.2 `GET_CAPABILITIES` fallback, SBC capability intersection (up to A2DP High Quality `bitpool=53`, 328 kbps @ 44.1 kHz Joint Stereo), and single-ACL-packet RTP v2 media framing.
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
