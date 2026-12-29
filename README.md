# GabagoolOS for FiiO M6

**GabagoolOS 1.6.6 ("Woke up this morning")** ported to the **FiiO M6** portable audio player (Exynos 7270, 480×800 DSI display, ESS ES9018Q2C DAC, SCSC Wi-Fi/Bluetooth).

> **Target device notice:** This repository (`ruslan-k/fiio-m6-gabagoolOS`, branch `main`) is the **FiiO M6 port** of GabagoolOS. **Do not download or flash HiBy R1 `.upt` firmware images on a FiiO M6.** M6 builds and releases live exclusively at [ruslan-k/fiio-m6-gabagoolOS/releases](https://github.com/ruslan-k/fiio-m6-gabagoolOS/releases).

## Current Status

| Area | Status | Notes |
|---|---|---|
| Core UI & Upstream 1.6.6 | Verified on hardware | 480×800 LVGL UI (`FiiO M6 · Woke up this morning`, v1.6.6), smoother scrolling, redesigned Settings/Customization/Control Center (album cover, left/right Now Playing swipes, sheet power menu), **Add-ons** (`.gbaddon` packs & store with Ed25519 signature check via system OpenSSL), **`Gabagool Pictures`** & animated GIF start/turn-off screens, stream-while-downloading (Subsonic/Jellyfin/Emby/DLNA), **Bring back lost plays** (`recall_page`), Cassette Tape deck, Lake visualizer, Themes & Comic themes, Low Battery Mode, **Noise Wall** real-time procedural stereo noise generator (7 colored channels, presets, Reset, scrollable 1–12 h countdown timer, background/dark playback), **Offline Radio** & **Online Radio** main Music tiles with theme-matched vector icons (`Playlists` & `Loved` in lower menu), Spin-the-Globe Internet Radio, on-demand `.slf` font packs, automatic `.gabagoolos-m6/sloppy` → `gabagool` migration, full-layer composited screenshots, touchscreen + physical buttons |
| Performance & Power | Optimized & verified on hardware | 60 Hz DSI vsync (`12.8 ms` mean active frame across 96-gesture 25-screen sweep, `0` wake stalls), async DECON `FBIOBLANK` panel worker (`784–1,322 ms` wake freeze → `0 ms`), async `m6pcm` ES9018Q2C DAC open/prepare (`~240 ms` UI-sound open stall → `0 ms`), live NEON two-page transitions (`310 → 55.6 ms` worst back transition, `26.3 ms` warm), `120 ms` touch/key `cpufreq` `boostpulse`, O(1) `Offline Radio` hash-table catalog + virtualized lists (`457 → 95 ms` cold / `29 ms` warm), **Battery Care** (`Charge to: Full / 90% / 85% / 80%` with 5% hysteresis via `chg_on` keeping `usb/online=1` and preventing USB idle auto-poweroff while paused + `Gentle charging` `250 mA` via `siop_level=50`), **Suspend-to-RAM** (`Sleep when the screen is off` via `s2mp-rtc` `wakealarm` + `/sys/power/state` `mem`), **dark-screen `CPU1` hotplug offline** (`max_online_cpu=1`), `600 mV` dark CPU/MIF floor + `10 Hz` dark tick + BT A2DP DAC shutdown + USB poweroff fix, **full `SCSC mx140` Wi-Fi radio power-down** (`wlan0 down`, `0.00/s` IRQs after 60 s dark on battery), native C netlink `m6-dhcp-service` daemon & cold-boot speedup, and silenced `123 ms` Linux 3.18 `ttySAC2` UART `exception-trace` stalls |
| Analog Audio (3.5 mm) | Verified on hardware | MP3 (44.1/48 kHz), FLAC, M4A/ALAC, Ogg Vorbis; hardware transport buttons, ES9018 idle shutdown (`pcm=closed`) & instant resume, paced ALSA ring fill, 0 PCM underruns |
| Bluetooth Audio (A2DP) | Verified on hardware | `m6_bt` supervisor, zero-wakeup OFF state, live `/dev/scsc_h4_0` scan & teardown (0 orphans/zombies), PCM tap gated on active Bluetooth. Bundled clean-room GPLv2+ Bluetooth Classic A2DP Source stack (`utils/m6-bt` → `m6-bt-a2dp`, ~52 KiB) is included directly in hosted release bundles |
| Wi-Fi, mDNS, Tailscale, Subsonic, Audiobookshelf & Radio | Verified on hardware | Smooth single-tap Wi-Fi toggle (queued power intent + interruptible scan), native C `inotify` `m6-wifi-broker` (<10 ms IPC RTT, 0 forks/s idle) + native C netlink `m6-dhcp-service`, zero-daemon RFC 6762 mDNS (`.local` resolver), userspace **Tailscale** client (`Settings → Tailscale`) with QR-code login & transparent `.local → *.ts.net` HTTP CONNECT (`127.0.0.1:1055`) fallback, `AID_INET` (gid 3003) in `m6-gaba-launch` sandbox (`CapEff=0`), OpenSSL 3.4.3 + `/.gabagoolos-m6/certs/ca.pem` verified HTTPS, **full automatic Subsonic & Audiobookshelf library sync** to microSD (no size cap, instant `.ab_durations.tsv` indexing, auto-poweroff/sleep hold during sync, transient retry backoff), **Offline Radio** (`Library Mix`, `Mood Radio`, `Genre Radio`, `Artist Radio` with A–Z rail & synced OpenSubsonic/KorraOS `/rest/korraRadioCatalog.view` metadata + local tag fallback), `Online Radio` / Spin-the-Globe, Podcasts, LRCLIB/MusicBrainz, SSH over Wi-Fi (port 2222) |
| Storage & Power Control | Verified on hardware | End-to-end **`ext4`** and **`exFAT`** microSD support, real hardware **Power off / Reboot** from UI (`m6-gabagool.sh` smoke-mode opt-in), hardened `stb_image.h` bounds checks against malformed PNG cover-art frames |
| Stock Unrooted Installer | Blocked (`M6-I1`) | Current install/update workflow targets prepared rooted M6 units with `/data/local/br`. No one-click unrooted stock installer yet |

## FiiO M6 Demo Screenshots

Captured on a FiiO M6 running GabagoolOS (`480×800`, full-layer composited screenshots with demo library & sanitized demo network/device labels):

<p align="center">
  <img src="assets/m6/home.png" width="145" alt="GabagoolOS 1.6.3 Home screen on FiiO M6">
  <img src="assets/m6/library.png" width="145" alt="Music screen with Offline Radio and Online Radio tiles">
  <img src="assets/m6/nowplaying.png" width="145" alt="Now Playing screen on FiiO M6">
  <img src="assets/m6/tape.png" width="145" alt="Cassette Tape deck on FiiO M6">
  <img src="assets/m6/globe.png" width="145" alt="Spin the globe Online Radio on FiiO M6">
  <img src="assets/m6/settings.png" width="145" alt="Settings screen showing FiiO M6 on GabagoolOS 1.6.3">
</p>

## Verified Functionality

- **Music playback, library & Offline Radio:** MP3 (44.1 kHz & 48 kHz), FLAC, M4A/ALAC, Ogg Vorbis, fast buffered Tagcache scan & cached `library.bin` (~0.7 s boot load, no classic `"Database is not ready"` boot prompt), hardened cover-art decoding (`stb_image.h` 32-bit bounds fix), **Offline Radio** (`Library Mix`, `Mood Radio`, `Genre Radio`, `Artist Radio` with continuous virtualized scroll & A–Z quick-jump rail), **Online Radio** & Spin the globe, Cover Flow, Album Shuffle, and `ext4`/`exFAT` microSD card support.
- **OpenSubsonic / Audiobookshelf / KorraOS sync & Server Radio:** Full incremental background Wi-Fi library sync (`subsync` & `abssync` to `/Audiobooks`, zero size cap, `limit=500` paging, instant `.ab_durations.tsv` CRC32 duration indexing, sleep/auto-poweroff hold during active sync, transient `2 / 4 / 8 s` retry backoff), zero-daemon `.local` mDNS discovery (e.g. `korraos.local`), and automatic syncing of homonym-safe Mood/Genre/Similar-Artist metadata (`/rest/korraRadioCatalog.view`) between Server Radio and Offline Radio.
- **Last.fm & ListenBrainz scrobbling (with offline catch-up & music-folder filter):** Direct Last.fm API 2.0 scrobbling using an upstream-compatible personal `/.gabagoolos-m6/gabagool/keys.bin` (`GBK1`, generated with `utils/m6-hosted/make-keys.py` and hot-reloaded without reboot — see [`docs/m6/LASTFM.md`](docs/m6/LASTFM.md)), QR-code or password sign-in, **Music folder only** filter (ON by default, synced `/Music` folder only so `/Audiobooks`, podcasts, and DLNA casts are never scrobbled), persistent `fsync`'d offline queue (`lastfm.tsv`, up to 2,000 tracks) that automatically flushes in batches of 20 on Wi-Fi reconnect while pausing Wi-Fi rest and deep sleep until the upload finishes, plus ListenBrainz and `.scrobbler.log` support.
- **Userspace Tailscale client (`Settings → Tailscale`):** Managed by `m6-tailscale` via broker verbs with Wi-Fi/DHCP lifecycle hooks, native QR-code login & Auth Key UI, and transparent `.local → *.ts.net` HTTP CONNECT proxy (`127.0.0.1:1055`) fallback with TLS SNI and `Host:` rewrite so `https://korraos.local` works seamlessly away from home Wi-Fi without changing server URLs (`tailscaled`/`tailscale` ARM binaries are installed separately to `/usr/sbin/tailscaled` and `/usr/bin/tailscale`).
- **Noise Wall (ambient noise generator):** Built-in procedural stereo fixed-point DSP engine with zero sample loops, 7 mixable colored channels (`White`, `Grey`, `Pink`, `Green`, `Brown`, `Red`, `Black` sub-rumble), Tone LPF, Master level, 4 quick presets (`Focus`, `Relax`, `Sleep`, `Mask`), `Reset` button, scrollable sleep timer (`Off`, `15–45 min`, `1–12 h` in 1-hour steps) with live `H:MM:SS` countdown and 15 s fade-out, background & dark-screen playback, and persistent settings (`noisewall.txt`).
- **Hardware integration & power:** Direct Exynos DSI/DECON display rendering (`p50 = 16 ms`, `p95 = 17 ms`), touchscreen + physical Play/Pause, Next/Prev, Power, and Volume buttons, ALSA analog output (`card 0`), real hardware Power off & Reboot, **Battery Care** (`Settings → Time and power → Battery`: `Charge to Full / 90% / 85% / 80%` with 5% hysteresis keeping USB awake while paused + `Gentle charging` at 250 mA), **Suspend-to-RAM** (`Sleep when the screen is off`), dark-screen `CPU1` hotplug offline, and SSH-aware Wi-Fi auto-rest (`wlan0` hardware power-down after 60 s dark on battery).
- **Sandboxed launcher (`m6-gaba-launch`):** Isolated mount/PID namespace, `PR_SET_NO_NEW_PRIVS`, `SECCOMP_MODE_FILTER` (`ENOSYS` for Linux 3.18 unsupported ARM32 syscalls `>=387`, plus `m6-seccomp-wrap` around native `m6-wpa_supplicant` and `m6-wifi-broker` with `exception-trace=0`), narrow write-only sysfs descriptors (`fd 70..77`) over read-only `/sys`, non-root `media_rw` + `AID_INET` playback & network access, automatic candidate rollback (`--keep-card`), verified zero zombies across repeated sessions.
- **Bluetooth A2DP:** Managed child supervisor (`m6_bt.c`), raw SCSC H4 transport (`/dev/scsc_h4_0`), persistent pairing key store, runtime peer selection, disconnect (`SIGUSR1`) keeping stack alive, clean teardown on BT Off and player exit, PCM tap completely inactive when Bluetooth is Off. Uses our bundled clean-room GPLv2+ Bluetooth Classic A2DP Source stack (`utils/m6-bt` → `/usr/data/m6-bt-a2dp`, ~52 KiB, zero BlueKitchen BTstack code).
- **Wi-Fi:** Smooth single-tap toggle with queued power intent and interruptible scan, single-instance native C `inotify` broker (`m6-wifi-broker`, 0% idle CPU, <10 ms RTT), native C netlink DHCP daemon (`m6-dhcp-service`) with cold-boot speedup, atomic request publication, `stdin`-only credential passing to `m6-wpa-ctrl-scan` (no PSK in `argv`/cmdline), background worker scans (zero UI stalls), disconnect/reconnect/saved networks, and SSH-aware Wi-Fi auto-rest.
- **Cold boot & autostart:** Hosted autostart via Magisk `service.d` with `M6_PRESENT` readiness gate and automatic fallback to stock FiiO Android if startup fails.

## Known Limitations

- **Requires a rooted FiiO M6 (Android 7.0 + Magisk):** There is no unrooted sideload/OTA installer for an unmodified stock FiiO M6 (`M6-I1`, `BLOCKED_EXTERNAL`). On a rooted stock FiiO M6, the hosted runtime installs entirely on `/data/local/` (~25 MiB minimal hosted bundle unpacked; `/data` has ~624 MiB free, `/cache` is untouched). Kernel, bootloader, DTB, recovery, `p28`, and `/system` are **never** modified.
- **SELinux rule for Wi-Fi broker:** On stock FiiO Android SELinux (`Enforcing`), `wpa_supplicant` (`u:r:wpa:s0`) needs one narrow Magisk policy rule (`allow wpa magisk unix_dgram_socket { sendto }`) installed via `/data/adb/post-fs-data.d/50-m6-wpa-reply.sh` so the broker receives replies while SELinux stays `Enforcing`.
- **Battery endurance & fine power ranking:** Unplugged mid-SOC fuel-gauge measurements (`docs/m6/POWER_PROFILE.md`) verify major reductions from DECON `FB_BLANK_POWERDOWN`, ES9018 idle shutdown, 4 Hz dark polling, and adaptive Wi-Fi broker polling (screen-off idle −135.8 → −54.0 mA, screen-off Wi-Fi-off playback −126.2 → −63.8 mA, lit playback −207 / −227 / −319 mA at 25 / 50 / 100%). Fine <10 mA per-codec/EQ deltas remain within `sec-fuelgauge` noise (`M6-B1b` needs an inline ammeter), and multi-hour real-time endurance verification on the frozen bundle is tracked separately.
- **Wi-Fi + Bluetooth coexistence:** Both share the SCSC combo radio; simultaneous streaming coexistence has not yet been profiled.
- **Release immutability & gate policy:** Published tags are immutable; candidate bundles carry build-time `PROVENANCE.json` and `stable_gate: unverified`. A new stable tag is published only after required hardware, installer, and recovery gates pass.

## Download, Installation, Update & Recovery

> Full step-by-step instructions live in [`docs/m6/INSTALL.md`](docs/m6/INSTALL.md) and [`docs/m6/RECOVERY.md`](docs/m6/RECOVERY.md).

### 1. Downloads (FiiO M6 only)

- Releases: [https://github.com/ruslan-k/fiio-m6-gabagoolOS/releases](https://github.com/ruslan-k/fiio-m6-gabagoolOS/releases)
- Active branch: `main`

Verify every archive before copying to the device:

```sh
sha256sum -c SHA256SUMS
```

### 2. Supported Installation & Update Scenarios

1. **Scenario A — Update an existing prepared hosted M6**
   - Full hosted bundle update (dry-run by default; add `--apply` to execute):
     ```sh
     sh utils/m6-hosted/m6-hosted-install.sh \
         --serial <adb-serial> \
         --mode update --with-ssh \
         --bundle /path/to/v1.6.6-m6-hosted.tar.gz [--apply]
     ```
   - Single player binary swap via `m6-update.sh` (dry-run by default; validates model/board/SHA-256/battery/space, backs up target, atomically replaces and verifies read-back SHA-1; does **not** run a candidate soak or `M6_PRESENT` check):
     ```sh
     sh utils/m6-native/m6-update.sh \
         --serial <adb-serial> \
         --player /path/to/rockbox.m6 \
         --sha256 <64-hex-sha256> \
         --root /data/local/br \
         --target opt/gabagool/rockbox.m6 [--apply]
     ```
2. **Scenario B — Clean installation on a rooted stock FiiO M6 (Android 7.0 + Magisk)**
   - Installs the self-contained hosted musl runtime, player, codecs, launcher, helpers, scripts, and Magisk hooks entirely under `/data` (dry-run by default; add `--apply` to install, `--with-ssh` if the bundle includes Dropbear/BusyBox):
     ```sh
     sh utils/m6-hosted/m6-hosted-install.sh \
         --serial <adb-serial> \
         --mode install --with-ssh \
         --bundle /path/to/v1.6.6-m6-hosted.tar.gz [--apply]
     ```
   - Extract SD card runtime assets (`certs/`, `globe/`, `wallpapers/`, `gabagool/{tape,fonts,licences}`) to the microSD root:
     ```sh
     tar -xzf v1.6.6-m6-sd-assets.tar.gz -C /path/to/sdcard/root
     ```
3. **Scenario C — Unrooted stock FiiO M6 onboarding**
   - Not currently automated (`M6-I1`, `BLOCKED_EXTERNAL`): requires user-applied Magisk root on FiiO M6 firmware `1.0.4`. Legacy native `/cache/compasos/root` preflight (`utils/m6-native/m6-install-preflight.sh --device <adb-serial>`) applies only to the legacy `/cache` native layout and fails closed on stock `/cache` (~29 MiB free).

### 3. Uninstalling, Rollback & Recovery

GabagoolOS for FiiO M6 runs in userspace on `/data/local/` and does **not** touch the kernel, bootloader, DTB, recovery, `p28`, or stock `/system` firmware.

- **Temporary return to stock Android:** Create `/data/local/gabagool/disabled` and reboot; the FiiO M6 boots directly into stock FiiO Music.
- **Rollback / interrupted-install recovery / uninstall:**
  ```sh
  sh utils/m6-hosted/m6-hosted-install.sh --serial <adb-serial> --mode rollback --apply
  sh utils/m6-hosted/m6-hosted-install.sh --serial <adb-serial> --mode recover --apply
  sh utils/m6-hosted/m6-hosted-install.sh --serial <adb-serial> --mode uninstall --apply
  ```
- **Automatic boot recovery:** If `hosted-autostart.sh` fails to confirm `M6_PRESENT frames=1` within the startup timeout, it automatically disables autostart and restarts Android `surfaceflinger`.
- **Full recovery & uninstall procedures:** See [`docs/m6/INSTALL.md`](docs/m6/INSTALL.md) and [`docs/m6/RECOVERY.md`](docs/m6/RECOVERY.md).

### Troubleshooting

- **Player fails to start or falls back to Android:** Check `/data/local/gabagool/logs/` and `/data/m6-session-log`. Ensure `/data/local/br/opt/gabagool/rockbox.m6` and `/data/local/br/m6-gaba-launch` are owned by `0:0` and mode `0755`.
- **Wi-Fi scan/connect unresponsive:** Verify a single `m6-wifi-broker.sh` instance is running (`/data/local/gabagool/wifi-ipc/.broker.lock/pid`), confirm `/data/adb/post-fs-data.d/50-m6-wpa-reply.sh` is active, and inspect `/data/local/gabagool/logs/broker.log`.
- **Bluetooth toggle does not stream:** Confirm `/data/local/br/usr/data/m6-bt-a2dp` exists (bundled in hosted releases) and `/dev/scsc_h4_0` is present.

## Building from Source

```sh
# Simulator (host x86_64)
mkdir -p sim-build && cd sim-build
../tools/configure --target=fiio_m6 --type=S
make -j$(nproc)

# Run full host & simulator test suite
cd ..
bash tests/run-all-host-tests.sh
```

For ARM cross-compilation with the FiiO M6 musl Buildroot toolchain (`arm-buildroot-linux-musleabihf-gcc`), see [`docs/m6/INSTALL.md`](docs/m6/INSTALL.md) and [`docs/m6/BUILD.md`](docs/m6/BUILD.md).

## Credits & Upstream Projects

GabagoolOS for FiiO M6 is built on the work of the upstream projects and contributors below:

- **GabagoolOS (original project):** [https://github.com/SmallGaps/gabagoolOS](https://github.com/SmallGaps/gabagoolOS) · [https://smallgaps.github.io/gabagoolOS/](https://smallgaps.github.io/gabagoolOS/) — created by **SmallGaps** / **sloppyjoo** and upstream contributors.
- **Rockbox:** [https://www.rockbox.org/](https://www.rockbox.org/) — audio engine, codecs, database, and playback core.
- **LVGL:** [https://lvgl.io](https://lvgl.io) — embedded UI framework.
- **Upstream contributors:** Thanks to SmallGaps, sloppyjoo, Rockbox developers, WillNHT, bahusoid, and all upstream contributors.

## Licence & Copyright

GabagoolOS is free software distributed under the **GNU General Public License v2 or later (GPLv2+)** — see [`LICENSE`](LICENSE) for the full licence text and original copyright notices, and [`NOTICE.md`](NOTICE.md) for third-party component notices and the separate Bluetooth backend build policy.

<p align="center">
  <sub>Community port for FiiO M6. Not affiliated with FiiO, HiBy, HBO, or <i>The Sopranos</i>.<br>
  Installing custom software is at your own risk.</sub>
</p>
