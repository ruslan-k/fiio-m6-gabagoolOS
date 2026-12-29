# Bluetooth backend: licence status

The reopen condition from the original BTstack split is **resolved**: the
legacy non-commercial BlueKitchen BTstack glue (`utils/m6-btstack/`) has been
removed and replaced by our own clean-room, zero-dependency **GPLv2+**
Bluetooth Classic A2DP Source stack in `utils/m6-bt/` (`m6-bt-a2dp`).

## What ships in a release

- `v<version>-m6-hosted.tar.gz` bundles `rootfs/usr/data/m6-bt-a2dp` (~52 KiB
  ARM musl binary compiled directly from `utils/m6-bt/`).
- `rockbox.m6` remains a separate binary that launches `/usr/data/m6-bt-a2dp`
  via `fork`/`execv` and communicates over a FIFO.
- The standalone `v<version>-m6.tar.gz` archive contains only `rockbox.m6`,
  `MANIFEST.txt`, `PROVENANCE.json`, and `SHA256SUMS`.

## Clean-room implementation (`utils/m6-bt/`)

- **HCI H4, L2CAP, SDP, AVRCP, AVDTP 1.3 / A2DP Source:** ~3.6k LOC of C11
  talking directly to `/dev/scsc_h4_0` with zero external libraries beyond
  musl libc and `libm`.
- **SBC encoder (`m6_sbc.c`):** Fixed-point Q15 encoder implemented directly
  from the Bluetooth A2DP v1.3.2 Specification (Appendix B).
- **Automated license boundary:** Both `utils/m6-hosted/build-hosted-bundle.sh`
  and `utils/m6-hosted/m6-hosted-install.sh` still enforce automated checks
  that reject any file named `*btstack*` or `*bluekitchen*` and any binary
  containing `bluekitchen` or `btstack_run_loop` strings/symbols.
