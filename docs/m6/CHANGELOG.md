# Changelog

M6 versions use a stable `v<upstream>-m6` name; only a fully verified build is
published. The alpha sections below are historical evidence of withdrawn
pre-releases, not download links.

## v1.6.6-m6 (2026-12-29 — upstream 1.6.6 sync & M6 integration)

Merged upstream **GabagoolOS 1.6.6** (`SmallGaps/gabagoolOS`,
`GabagoolOS-1.6.6-source.tar.gz`) into the FiiO M6 port while preserving all
M6-specific features, power optimizations, and hardware verification on real
FiiO M6 hardware (`ext4` microSD, ~19,000 tracks / ~2,740 albums).

Added / Changed:
- **Upstream `v1.6.6` features integrated:**
  - **Add-ons (`.gbaddon`) & store (`sloppy_addon.h/.c`, `sloppy_script.c`):**
    Safe pack installation/removal for themes, wallpapers, and start pictures.
  - **Stream-while-downloading (`sloppy_stream.c`):** Songs from Subsonic,
    Jellyfin, Emby, and DLNA start playing while downloading.
  - **`Gabagool Pictures` & animated GIF start/turn-off screens**
    (`start-picture.h/.c`, `sloppy_gif.h`, `sloppy_startgifs.inc`).
  - **Bring back lost plays (`recall_page`, `0x20030`):** Counts and imports
    missing plays from `.scrobbler.log` or ListenBrainz with undo support.
  - **Refreshed UI & settings:** Smoother home/list scrolling, Control Center
    album cover & swipe-to-Now-Playing gestures, sheet power menu
    (`sloppy_poweroff.inc`), square/soft/round corners, redesigned Settings and
    Customization, audiobook chapters, embedded lyrics (M4A/Ogg/Opus/APE),
    AirPlay metadata/cover, QR-gated transfer page, and metadata parser bounds
    hardening (`flac.c`, `tta.c`).
- **FiiO M6 merge adaptations & preserved features:**
  - Moved **Tailscale** settings action from `0x20030` to `0x20060` to avoid
    conflicting with upstream `recall_page()`.
  - Raised `HA_N` from `24` to `25` in `apps/sloppy/sloppy.c` so **Noise Wall**
    stays listed alongside **Add-ons**.
  - Updated new `1.6.6` modules (`sloppy_addon.h/.c`, `sloppy_podjob.inc`,
    `sloppy_share.c`, `sloppy_net.c`) to use `SL_RB_DIR` (`/.gabagoolos-m6` on
    M6) and implemented Ed25519 `sl_ota_signed()` via `dlopen` of system OpenSSL
    in `sloppy_ota_m6.c`.
  - Wired `target/hosted/hiby/start-picture.c` for `FIIO_M6_LINUX` in
    `firmware/SOURCES`, added `usblogo.176x48x16.bmp` + `usbclassic.176x48x16.bmp`
    in `apps/bitmaps/native/SOURCES`, removed duplicate `sl_lowbat()` in
    `sloppy_power.inc`, exposed `out_dsd_gain()` on M6 in
    `sloppy_settings.inc`, added `_GNU_SOURCE` in `sloppy_art.c`, and combined
    bounds checks in `lib/rbcodec/metadata/{flac,tta}.c`.
  - Restored root GPLv2 `LICENSE` (omitted from the upstream `1.6.6` source
    tarball).
  - Preserved all M6 features: Tailscale client & `.local → *.ts.net` proxy,
    Battery Care (`Charge to` / `Gentle charging`), Suspend-to-RAM, `CPU1` dark
    hotplug offline, `wlan0` power-down auto-rest, Noise Wall, Offline/Online
    Radio, full-library Audiobookshelf & Subsonic background sync, and native C
    Wi-Fi broker & DHCP daemon.
- **Verification:**
  - ARM32 musl `rockbox.m6` and Ubuntu 22.04 Simulator `rockboxui` built
    cleanly as `GabagoolOS/1.6.6` (zero `excess elements` warnings).
  - Host, metadata/art (`run-art-suites.sh` incl. `run-flac-meta-test.sh`),
    add-on (`APPS=0` and `APPS=1`), GIF, chapters, histrecover, keyfiles,
    stream-start, script, M6 native/hosted unit suites, and simulator
    (`run-saved-volume-test.sh`, `run-sim-transport-test.sh`) tests passed
    (fixed `sl_meta_filesize` in `flac_meta_test.c`, argument evaluation order
    in `addon_test.c`, and `-Werror=sign-compare` in `gif_test.c`).
  - Live FiiO M6 boot verified (`M6_GABAGOOL_READY_V1` in 4 s, home screen in
    894 ms, 18,999 tracks loaded in 646 ms, Wi-Fi, OpenSSL HTTPS, mDNS,
    `subsync`, `abssync`, Tailscale, and Battery Care active).
- **Post-merge live M6 smoothness & hardware identification fixes (`22be565`):**
  - Bounded microSD writeback (`dirty_background_bytes=1 MiB`,
    `dirty_bytes=4 MiB` in `m6-gabagool.sh` & `start-player.sh`), incremental
    `256 KiB` `fdatasync` + `POSIX_FADV_DONTNEED`, and `nice 10` / CFQ
    `IOPRIO_CLASS_IDLE` on non-stream background downloads (`sloppy_net.c`,
    `sloppy_addon.c`) — reducing `Writeback` from `61,952 kB` to `0–2,668 kB`
    and Cover Flow open/read latency from `576 ms` / `226.9 ms` to `126 ms` /
    `21.4 ms`.
  - Eliminated UI-thread `write()`/`fsync()` stalls (`410–1,296 ms` on
    sliders, tiles, logs, and pet saves) via a 64 KiB RAM log queue, off-thread
    `m6_async_cfg_enqueue()`/`m6_async_cfg_flush()` for `config.cfg` (with
    `.lastgood` rotation) and `.resume.cfg`, off-thread `pet.dat` `fsync`, and
    removing redundant `settings_save()` calls in `qp_tile_press` (Sleep/Wi-Fi).
  - Gated `tg_ready()` and `sl_art_step()` on `!wallpaper_screen_dark` and
    paced non-urgent art walks (`!sl_art_urgent()`) to `1000 ms` during active
    sync.
  - Fixed `v1.6.6` `Settings → System → About`, DLNA, Remote PWA, LocalSend,
    and Jellyfin/Emby strings to identify `FiiO M6`, `Samsung Exynos 7270`,
    `ESS ES9018Q2C`, and `Samsung SCSC mx140`.
  - Matched live M6 sweep after `22be565`: `0` `stall:`, `0` `periodic:`, `0`
    `dark_slow_art`, `62.8 ms` max Cover Flow frame across 716 frames, and
    `2.3–8.6 ms` Control Center tile toggle with verified async `config.cfg`
    persistence.
- **Last.fm upstream-compatible `keys.bin`, offline catch-up & music-folder filter:**
  - Kept upstream `GBK1` `/.gabagoolos-m6/gabagool/keys.bin` format in
    `sloppy_net.c` (zero custom plain-text parser diff against upstream
    `sloppy_lastfm_state.h`), added `sl_net_lastfm_reload_keys()` for
    hot-reloading `keys.bin` without rebooting when opening `Scrobbling` or
    tapping `Last.fm account`, and added standalone
    `utils/m6-hosted/make-keys.py` (stdlib Python 3) to generate and verify
    upstream-compatible `GBK1` `keys.bin` files from interactive input, CLI
    flags, or `last.fm/api/accounts` copy-paste files.
  - Added `sl_net_scrobble_busy()` (`sloppy_net.h/.c`) wired into dark-screen
    Wi-Fi rest (`sloppy_wifi.inc`) and Suspend-to-RAM / Auto Power Off guards
    (`sloppy.c`) so queued offline plays (`lastfm.tsv`, persisted with `fsync`)
    finish uploading automatically on Wi-Fi reconnect without being cut off,
    while adding zero idle battery overhead while offline or in error backoff.
  - Added **Music folder only** scrobble filter (`sloppy_scrobble_music_only`,
    ON by default, `sl_scrob_path_in_folder()` in `sloppy_scrobble_state.h`)
    that restricts scrobbling and Now Playing strictly to the synced music
    folder (`sl_sub_sync_cfg_get().dest`, defaulting to `/Music`), skipping
    `/Audiobooks`, podcasts, DLNA casts, and files outside the music library.
  - Added setup & troubleshooting guide in `docs/m6/LASTFM.md` and expanded
    `apps/sloppy/tests/scrobble_test.c` + `tests/run-scrobble-test.sh` with
    `make-keys.py` + `GBK1` hot-reload, music-folder filter, offline
    persistence, reconnect multi-batch flush, and busy-guard tests.
- **Bundled clean-room GPLv2+ Bluetooth stack (`utils/m6-bt`):**
  - Replaced legacy non-commercial `utils/m6-btstack/` glue (removed from repo)
    by compiling and bundling our clean-room GPLv2+ Bluetooth Classic A2DP
    Source stack (`m6-bt-a2dp`, ~62 KiB) directly in
    `v1.6.6-m6-hosted.tar.gz`, while retaining automated `btstack` /
    `bluekitchen` filename and symbol rejection audits in
    `build-hosted-bundle.sh` and `m6-hosted-install.sh`.
  - **Multi-protocol headphone & charging-case battery telemetry (`f7b1c30`):**
    Added `m6_bt_batt.{h,c}` supporting Apple AAP (`L2CAP PSM 0x1001`,
    L/R/Case + single headset + charging + bidirectional ANC control), outgoing
    SDP client + clean-room RFCOMM mux (`PSM 0x0003`) + Google Fast Pair
    Message Stream (L/R/Case + charging), HFP Audio Gateway (`0x111F`, AT SLC +
    `AT+BIEV` / `AT+IPHONEACCEV` / `AT+XEVENT` / `AT+CBC` / `AT+CSRBATT`, with
    TWS priority guard), AVRCP `InformBatteryStatusOfCT` (`PDU 0x18`), live
    connected peer name resolution (`HCI_Remote_Name_Request`), and
    `M6_A2DP_MAX_SEIDS=32` + 6-byte `L2CAP_SIG_CFG_RSP` for PipeWire/BlueZ
    multi-SEP compatibility.
  - Wired live `/usr/data/m6-bt.info` display into `m6_bt.{h,c}`,
    `hiby_bluetooth.h`, and `sloppy_bluetooth.inc` (real headphone name, TWS
    L/R/Case or single-headset battery + charging status, `160`-byte UTF-8
    buffer for Russian, hiding AirPods `NOISE CONTROL` chips on non-AAP
    headphones). Verified live over 2.4 GHz Bluetooth RF between FiiO M6 and
    Linux BlueZ + PipeWire across 3 emulated headphone types (`AirPods Pro`
    AAP, `Pixel Buds Pro` Fast Pair, `Sony WH-1000XM5` HFP) with decoded
    44.1 kHz SBC audio capture (`3,877` RTP packets, `0` underruns/stalls).

## v1.6.5-m6 (2026-12-25 — upstream 1.6.5 sync & full-UI 60 Hz responsiveness overhaul)

Synced upstream **GabagoolOS 1.6.4 – 1.6.5** into the FiiO M6 port while
preserving all M6 customizations (`Offline Radio`, `Online Radio`, zero-daemon
`.local` mDNS, full Subsonic library sync, and disabled `.gabagool-backups` on
microSD root), and eliminated UI stalls across every menu on real FiiO M6
hardware (~19,000 tracks / ~2,740 albums on `ext4` microSD; see
`docs/m6/PERFORMANCE.md`).

Changed:
- **Upstream 1.6.4 – 1.6.5 integration:**
  - Merged upstream `SmallGaps/gabagoolOS` `v1.6.5` updates and host regression
    suites (`run-cardmove-test.sh`, `run-savebackup-test.sh`,
    `run-net-caller-test.sh`, `run-net-link-test.sh` — **30/30** host/simulator
    suites passing).
  - Fixed signed 32-bit `CLOCK_MONOTONIC` wrap (>24.85 days host/device uptime)
    by anchoring `sl_ms()`, `lj_ms()`, `net_ms()`, and `sh_ms()` atomically to
    process start so library loading, cover-art ticks, and network deadlines
    never stall when OS monotonic uptime exceeds `INT32_MAX` ms.
- **Hardware-profiled UI smoothness & latency optimizations:**
  - **Eliminated 784–1,322 ms screen wake/sleep freezes (`m6_display.c`,
    `backlight-unix.c`, `sloppy.c`):** Moved Exynos DECON/MIPI-DSI
    `ioctl(FBIOBLANK, FB_BLANK_UNBLANK / FB_BLANK_POWERDOWN)` off the UI thread
    onto a dedicated 64 KiB `m6_blank_worker` pthread, cutting PWM `bl_power`
    immediately on sleep and presenting the fresh RGB565 frame before re-lighting
    PWM on wake (`0` wake stalls; `8.7 ms` worst wake/unlock frame).
  - **Eliminated ~240 ms cold UI-sound DAC power-up stalls (`pcm-m6.c`):**
    Moved `m6_open("/dev/snd/pcmC0D0p")` + `DROP` + `PREPARE` off the calling UI
    thread (`sfx_play()`) onto the `m6pcm` writer thread without holding
    `pcm_mtx` across the ~230 ms ES9018Q2C kernel wake, added interruptible
    `pthread_cond_timedwait` pacing for instant track skips, and held the DAC
    warm for 15 s while the screen is lit (dropping immediately to 3 s when
    blanked so dark battery draw stays unchanged).
  - **Live NEON two-page transitions (`sloppy.c`):** Disabled double 480×800
    software `lv_snapshot_take()` in `ps_room()` / `ps_slide_back()` on FiiO M6
    in favor of live NEON two-page slides (`back from a page` worst frame
    **310.2 ms → 55.6 ms** across 19 transitions, **26.3 ms** warm).
  - **Instant touch/button `cpufreq` `boostpulse` (`m6_gaba_launch.c`,
    `button-fiio-m6.c`, `m6-gabagool.sh`, `start-player.sh`):** Preserved
    write-only `fd 72` to `/sys/devices/system/cpu/cpu0/cpufreq/interactive/boostpulse`
    (`120 ms` duration, 60 ms rate limit) inside the capless `sys=ro` sandbox so
    both Cortex-A53 cores ramp on the very first touch press before frame 1 draws.
  - **Fast `Offline Radio`, `For you`, `Search`, `Files`, and `Albums`:**
    - `sloppy_int.h`: 8 KiB buffered `sl_lbuf` line reader replacing 1-byte
      `read()` syscall loops across `Offline Radio`, `Browse`, `Taste`,
      `Playback`, `Books`, `Song Radio`, and `Spotify` importers.
    - `sloppy_offradio.inc`: open-addressing FNV-1a hash tables (`mht[128]`,
      `ght[512]`) + virtualized `song_list` (`Offline Radio` cold open
      **456.9 → 94.9 ms**, warm **29.2 ms**; `Library Mix` **412.8 → 129.2 ms**).
    - `sloppy_history.inc` & `sloppy_taste.inc`: cached `hist_keys_cache` +
      single-pass `smart_counts()` + `O(graves · log N)` graveyard lookup in
      `tm_ready()` (`For you` open **243.5 → 105.4 ms**, `Loved` **126.4 → 19.9 ms**).
    - `sloppy_search.inc`: ephemeral pre-folded `sq_idx` arena, per-album word
      pre-scoring (`alb_w`), O(N) top-300 bucket cutoff before `qsort`, and
      paused background glide-vocab scanning during active typing.
    - `sloppy_files.inc`: `DT_DIR`/`DT_REG` + `stat()` fast path without opening
      files (`Files` open **57.2 → 38.9 ms**).
    - `sloppy_art.c` & `sloppy.c`: background `find_worker` pthread for cover-art
      discovery, fast-skip when `attempted[album] == 2`, deferred cold lossless
      badge reads during fast scroll, `madvise(MADV_DONTNEED)` arena release,
      cooperative `fe_ready()` yielding + immediate touch hold (`DB_HOLD_MS=10s`)
      for startup `tagcache` checks, and off-thread `fsync()` in
      `m6_log_sync_worker` for `sloppy.log` and `last-song` (eliminating 130 ms
      track-change `fsync` hitches).
- **Battery degradation protection & extended runtime optimizations:**
  - **Battery Care charge limit & Gentle charging (`powermgmt-fiio-m6.c`,
    `sloppy_settings.inc`, `sloppy_batlog.inc`, `sloppy.c`, `m6_gaba_launch.c`):**
    Added `Charge to` (`Full` / `90%` / `85%` / `80%`) with a `5%` hysteresis
    band controlling `/sys/class/power_supply/battery/chg_on` (`fd 73`) so
    charging pauses cleanly (`battery/status=Discharging`, statusbar bolt
    hidden, `Held at N% limit` in Battery history) while keeping `usb/online=1`
    (no USB/ADB disconnect or unplug chimes), plus `Gentle charging` (`fd 74`
    `/sys/class/power_supply/battery/siop_level=50`, lowering charge current
    from `400 mA` to `250 mA` ~0.2C) and automatic hardware restoration on
    shutdown/reboot/supervisor stop.
  - **Suspend-to-RAM (`Sleep when the screen is off`) on FiiO M6 (`sloppy.c`,
    `pcm-m6.c`, `m6_gaba_launch.c`):** Preserved write-only `fd 76`
    (`/sys/class/rtc/rtc0/wakealarm` on `s2mp-rtc`) and `fd 77`
    (`/sys/power/state` `mem`) across the `sys=ro` sandbox and released the
    ES9018Q2C ALSA `audiolink` wakelock via `m6_pcm_sleep_close()` before
    entering Exynos `mem` suspend when dark and silent on battery.
  - **Dark-screen `CPU1` hotplug offline & log-worker throttle
    (`powermgmt-fiio-m6.c`, `sloppy_power.inc`, `sloppy.c`):** Parks `CPU1`
    offline via `/sys/power/cpuhotplug/max_online_cpu=1` (`fd 75`) whenever the
    screen enters `SL_POWER_DARK` (eliminating `CPU1` leakage, `mct_tick1`, and
    cross-core `IPI0` interrupts during dark audio decode on `CPU0` at 137 MHz)
    and brings `CPU1` back online (`max_online_cpu=2`) before unblanking on wake;
    relaxes `m6_log_sync_worker` from `4 Hz` to `0.5 Hz` while dark.
  - **Full `SCSC mx140` Wi-Fi radio power-down & 60 s battery rest
    (`m6-wifi-broker.c`, `m6-wifi-broker.sh`, `m6-dhcp-service.sh`,
    `sloppy_net.c`, `sloppy_wifi.inc`):** Added `radio_off` / `radio_on` broker
    actions that terminate `udhcpc` without triggering BusyBox `ifconfig 0.0.0.0`
    `IFF_UP` re-wake, drop `wlan0` (`IFF_UP=0`, `0.00/s` `scsc_wlbt` IRQs, zero
    `m6-dhcp-service.sh` forks), and shorten battery Wi-Fi auto-rest from
    `180 s` to `60 s` (`30 s` in Low Battery Mode), while also powering down
    `wlan0` at boot if Wi-Fi was saved Off.
  - **Eliminated 123 ms kernel `ttySAC2` UART spinlocks (`m6-gabagool.sh`,
    `m6-wifi-service.sh`, `m6-wifi-broker.sh`):** Disabled stock kernel
    `/proc/sys/debug/exception-trace` (`0`), lowered serial console printk
    threshold (`1 4 1 7`), wrapped `m6-wpa_supplicant` and `m6-wifi-broker`
    with `m6-seccomp-wrap` (`Seccomp: 2`), and removed the stale `m6-link-up`
    pre-supplicant wait in `m6-wifi-service.sh`.

## v1.6.3-m6 (2026-12-20 — upstream 1.6.3 sync, HTTPS/AID_INET, playback & Wi-Fi battery optimizations)

Synced upstream **GabagoolOS 1.6.3 ("Woke up this morning")** into the FiiO M6
port and verified end-to-end on real FiiO M6 hardware (`rockbox.m6` sha256
`34ab7264…`, `m6-gaba-launch` sha256 `f2f4d18c…`).

Changed:
- **Upstream 1.6.0–1.6.3 features integrated & verified on M6:**
  - Cassette Tape deck (`gabagool/tape/*.raw` + spinning reels + cover label),
    Lake fluid visualizer, Themes & Comic themes (`Theme 1`, `Zule`,
    `Night watch`, `Bold panels`, `Highlighter`), Low Battery Mode, Clock
    position, Spin-the-Globe Internet Radio (`globe/{countries.txt,dots.bin,world.bin}`),
    on-demand `.slf` Cyrillic/script font packs, and automatic
    `/.gabagoolos-m6/sloppy` → `/.gabagoolos-m6/gabagool` migration (`sl_cardmove`).
  - Preserved all M6 adaptations: Power off / Reboot / Cancel menu, 75-step M6
    volume curve, M6 `sl_bt_rest()` hook, M6 OTA stub (zero R1 updater strings),
    and hid HiBy R1-only dual-boot & upstream SmallGaps crash-report upload UI.
- **Hardware-discovered fixes:**
  - **Live HTTPS & sockets in sandbox:** Added `AID_INET` (gid `3003`) to
    `m6-gaba-launch` supplementary groups (keeping `CapEff=0`, `NO_NEW_PRIVS=1`,
    seccomp filter, and `--self-test` passing) for Exynos 7270's
    `CONFIG_ANDROID_PARANOID_NETWORK=y`; added OpenSSL 3 (`libcrypto.so.3` /
    `libssl.so.3` + `SSL_get1_peer_certificate`) support and in-process HTTPS
    in `sl_net_get()` / `sl_net_http_get()` / `sl_net_http_stream()`; fixed
    hardcoded `/.rockbox/` paths across `sloppy_net.c` (`certs/ca.pem`,
    `tls-pins`, `remote-phones`), `sloppy_files.inc` (protecting `ROCKBOX_DIR`
    from deletion), and podcast/book/subsonic/ABS headers. Verified live
    Internet Radio directory and Spin-the-Globe station fetches over verified TLS.
  - **Full-layer composited screenshots (`sloppy_shot.inc`):** Invalidate
    `lv_screen_active()`, `lv_layer_top()`, and `lv_layer_sys()` and read
    `SL_SCREEN_PIXELS()` instead of `lv_snapshot_take(lv_screen_active())` so
    screenshots capture the status bar, Now Playing, Cassette Tape, Power menu,
    and overlays accurately.
  - **OpenSubsonic / Music Server Radio (`sloppy_subsonic.*`, `sloppy_subjob.inc`):**
    Added Plex-style **Artist Radio** (`getSimilarSongs2` on Artist pages,
    Album page headers via exact `albumId`, and song action sheets via exact
    `songId` so homonymous artists stay separated), **Radio** hub under Music
    Server → Browse with **Library Mix**, 10 built-in **Mood Radio** stations
    (`getRandomSongs?genre=Mood:<slug>`), and **Style / Genre Radio**
    (`getGenres` → `getRandomSongs?genre=<style>`), plus 1-tap header refresh
    (**New mix**) and Jellyfin/Emby `/Items/{id}/InstantMix` & Genre support.
    Verified end-to-end against KorraOS `korra-webd` OpenSubsonic 1.16.1 with
    automatic `apiKeyAuthentication` negotiation and lookahead card caching.
- **Idle power & rendering optimizations (measured on FiiO M6, see `docs/m6/PERFORMANCE.md`):**
  - Native C `inotify` `m6-wifi-broker` (direct `AF_UNIX` `SOCK_DGRAM` to
    `wpa_supplicant`): **18.7% → 0.00% idle core**, Wi-Fi IPC RTT **180–500 ms → 10 ms**.
  - Native C `inotify` `m6-deploy-watch` replacing shell `sleep 1` poll in
    `m6-gabagool.sh`: **7.3% → 0.00% idle core**.
  - Zero-fork `m6-dhcp-service.sh` carrier check + 60 s valid-lease cadence.
  - Dark-idle `CLOCK_MONOTONIC` tick timer coalescing (100 Hz → 20 Hz when dark,
    stopped, idle): `137 MHz` min-freq residency **17.8% → 82.9%**, system
    `ctxt/s` **1,059.6 → 274.2 (−74%)**, `intr/s` **456.2 → 169.7 (−63%)**,
    player wakeups **−78%**.
  - Bit-exact 8-op 2×-unrolled NEON RGB565→RGBA8888 display blit (verified across
    all 65,536 colors on Cortex-A53), lazy 1.5 MiB shadow buffer allocation, and
    `-O3` for LVGL on ARM M6.
- **Unplugged playback & Wi-Fi battery optimizations (measured on FiiO M6, see `docs/m6/POWER_PROFILE.md`):**
  - Cold-boot native `m6-wifi-broker.sh` fix: exec C `inotify` broker immediately
    without waiting for `/run/ws/wlan0` (eliminated cold-boot shell fallback).
  - Extended 100 Hz → 20 Hz tick coalescing to settled dark wired playback and
    paced `pcm-m6.c` ALSA writes up to 85 ms (7/8 ring fill, ~11.6 Hz, 0 XRUN)
    while gating diagnostic peak-scan/dump copies behind `M6_CMD`/`M6_CANDIDATE`.
  - Restored automatic screen sleep & screensaver during playback (removed
    obsolete Dec 5 `activity_at` workaround; verified `AUTO_SLEEP=OK_AFTER_60S`).
  - Enabled SSH-aware Wi-Fi auto-rest on FiiO M6 (`wf_rest_tick()` +
    `sl_net_ssh_active()` reading `/proc/net/tcp{,6}`): rests idle Wi-Fi after
    180 s dark (30 s in Low Battery Mode) with `scsc_wlbt=0.00/s`, keeps active
    SSH sessions alive, and auto-reconnects in ~2 s on screen wake; disabled
    capless-sandbox `WF_JOB_NTP` 5-min retries and added zero-fork `carrier=0`
    sleep in `m6-dhcp-service.sh`.
  - Defaulted `Double tap to wake` to OFF on FiiO M6 hardware (and off in Low
    Battery Mode), gating `touchscreen_enable(false)` while dark (`1.00 Hz` dark
    UI loop, 60 passes/min vs 301/min).
  - Balanced `interactive` governor (`hispeed_freq=757 MHz`, `go_hispeed_load=90`,
    `above_hispeed_delay=15 ms`, `timer_rate=30 ms`): `137 MHz` residency
    **48.7% → 86.0% (Wi-Fi ON) / 90.5% (Wi-Fi auto-rest)**, `1014 MHz`
    **48.3% → 6.6% / 5.3%**, unplugged playback draw **−96.0 mA → −81.7 mA
    (Wi-Fi ON) / −67.6 mA (Wi-Fi auto-rest)** (~11.5–12.8 h → **~13.7–17.8 h**).
  - Fixed `power-profile.sh` hang on Exynos Linux 3.18 ALSA procfs 1-byte reads
    and padded `hw_ptr` parsing.

## v1.5-m6 (2026-12-11 package refresh on `main` — prepared rooted M6)

Prepared rooted FiiO M6 package refresh (`rockbox.m6` sha256 `8263f254…`; stock
unrooted installer `M6-I1` remains blocked, see `docs/m6/RELEASE.md`). See
`MANIFEST.txt` in the package for exact commit and player sha256; `SHA256SUMS`
verifies the artifact.

Changed:
- Power optimizations verified on unplugged FiiO M6 (`sec-fuelgauge` mid-SOC
  87%→65%, `docs/m6/POWER_PROFILE.md`):
  - MIPI-DSI / DECON panel power-down (`HAVE_LCD_ENABLE` + `m6_display_blank`
    calling `FB_BLANK_POWERDOWN`/`FB_BLANK_UNBLANK`, verified `dsim_delta=0` in
    dark mode).
  - ESS ES9018Q2C idle shutdown (`pcm-m6.c`): closes `/dev/snd/pcmC0D0p` after
    3 s idle (`pcm=closed`, DAC muted) and resumes cleanly on playback.
  - Lower dark-screen UI loop cap (`HZ/10 → HZ/4` when tap-wake is off) and
    adaptive Wi-Fi broker idle polling (`1 s` idle sleep after burst, periodic
    stale request sweep).
  - Measured impact vs `401fec94` baseline: screen-off idle −135.8 → −54.0 mA
    (med −45.0 mA, −60%, +10 mA over OS floor); screen-off Wi-Fi-off playback
    −126.2 → −63.8 mA (−49%); screen-off BT-on idle −167.2 → −86.8 mA (−48%).
- `power-profile.sh`: fixed 3-digit zero-padding for `energy_mwh` (`0.010–0.099`)
  and added `pwm_backlight` fallback for `scr_state`/`scr_bright`.
- `docs/m6/RECOVERY.md`: documented hosted recovery (`/data/local/gabagool/disabled`,
  `hosted-autostart.sh` automatic fallback, `rockbox.m6.bak` rollback) ahead of
  the legacy native `p28` recovery path.
- Bluetooth is a feature with a supervisor behind it: the switch starts and
  stops the A2DP source, the player's PCM reaches the stack, and picking a
  device in the list connects to *that* device rather than the last one written
  by hand. Switching off leaves no process and no audio tap behind.
- Wi-Fi answers from the UI: one broker owns the socket, the supplicant client
  it launches actually exists, and `status`/`scan` return in about a second.
  The unit's SELinux policy blocks the supplicant from replying to a root
  client; one `allow wpa magisk unix_dgram_socket { sendto }` rule covers it and
  is re-applied at boot with SELinux left `Enforcing`.
- Frame pacing on the running screen, measured rather than guessed: `present()`
  waited on the previous buffer's fence after submitting (avg 9.6 ms, 95% of
  frames over 2 ms) and only returned `EBUSY` for the buffer it was about to
  write. Waits now happen at the point of reuse: p50 16→15 ms, p95 50→17 ms,
  slow frames 24-32%→8-10%.
- The install preflight sizes by the unpacked tree, not the compressed archive.
  The archive is 23.5 MiB unpacking to 235.7 MiB, so the old formula understated
  the need 8x and would have passed an install that filled `/cache` to zero.
- SSH to the unit's own root over Wi-Fi, key-only, surviving reboot. Two boot
  failures are fixed: the chroot's proc/sys are mounted before the server
  starts, and the server is detached from the Magisk script, which reaps its
  process group on exit.
- The player reports how a child died (`M6_DEATH` with `si_code` and sender),
  which is how the "dies at frame 700" report was traced to a `PDEATHSIG`
  kill rather than a crash.
- `M6_PERF_STATS=1` restores the frame-pacing instrumented build; a normal
  launch pays no clock reads for it.

Known limitations:
- Fine (<10 mA) per-feature battery ranking is not validated without an inline
  ammeter/shunt (`M6-B1b`), and final endurance hours after the 2026-12-11
  optimizations still need a multi-hour discharge soak (`docs/m6/POWER_PROFILE.md`).
- Not installable from a stock unrooted unit (`M6-I1`): `/cache` has 29408 KiB
  free against the ~479 MiB hosted tree on `/data/local/br`.
- Bluetooth and Wi-Fi share one radio; coexistence is unmeasured.

## v1.2.9-m6-alpha.5 - 2026-12-08

Pre-release. See `MANIFEST.txt` in the package for the exact source commit and
player sha256.

Changed:
- Hide apps and games, ported from upstream 1.5: `apps.txt` keeps the existing
  order, then a `-` line, then the hidden ids. An older reader stops at `-`, so
  it still reads a valid order. In "Arrange apps and games", the eye button or
  a row tap hides an app; a hidden app is drawn dimmed there and skipped on the
  home screen. The host test covers the old and new file formats, round-trip,
  duplicates, out-of-range ids and a too-small buffer; the simulator test hides
  Files, restarts, and shows it still hidden. The UI path is HOST_VERIFIED, not
  DEVICE_VERIFIED.
- Test command channel: a take is truncated before it is unlinked, and an
  empty or undeletable take no longer blocks the next command. One tap used to
  be replayed many times, which also made the hide toggle appear to do nothing.
  `run-cmd-channel-test.sh` proves one command runs once and a two-line burst
  runs twice.
- Test infrastructure: simulator tests wait for the generated library instead
  of assuming a fixed scan time, tolerate a slow runner in the art-scaled wait,
  and stop a simulator that ignores TERM.

Analog output, physical mute, the M6 installer/recovery path and a full
playback soak remain unverified; this stays a pre-release.

## v1.2.9-m6-alpha.4 - 2026-12-08

Pre-release. See `MANIFEST.txt` in the package for the exact source commit and
player sha256.

Changed:
- Volume safety: 0 % now reaches `PCM_MUTE_LEVEL` (-740 cb on this codec), the
  driver clamps to the codec's own range, and `postinit` starts silent instead
  of at a cached zero. A saved level above `volume_limit` is clamped before the
  first DAC write, and malformed `INT_MIN` saved values are clamped before the
  whole-dB-to-centibel multiply (which would otherwise wrap to 0 dB). Volume is
  applied before balance so the zero-initialised prescaler cannot run at full
  scale. Host tests cover the mute boundary, the 101-position mapping, the
  saved-limit boot path and both `INT_MIN` cases; a live simulator sweep of all
  101 positions is monotonic with no gap larger than one position.
- Power profiler: each sysfs node is read in its confirmed unit (9000 uA is
  9 mA), raw uV/uA stay beside the converted columns, missing nodes stay empty,
  discharge energy is accumulated in mWh, and the player is identified through
  the supervisor's launcher. The host test passed three runs in a row.
- Correctness: command files are taken by `rename()` and read whole, a take
  left by a crash is replayed, and bad-track recovery counts real codec/load
  errors instead of manual skips or valid short tracks.

Independent review caught an interim dB/centibel regression before this
release; the centibel boundary is the tested one. Physical mute and analog
output remain unverified, so this stays a pre-release.

## v1.2.9-m6-alpha.3 - 2026-12-08

Pre-release. Player binary sha256 `125ed75e...`, 11 427 036 bytes, commit
`2293954`.

Changed:
- Dark idle: the coin warm-up no longer paints into a blanked panel. Matched
  A/B, main thread, 20 s window: 227 ticks (11.4 %) -> 123 / 115 ticks
  (6.2 % / 5.8 %); with the timer removed entirely 120 / 120, which shows the
  gate is what moved it. Dark idle overall ~16.4 % -> ~11 % of a core.
- `status` reports `loops` and `wait`: the idle loop can be measured without
  the probe's logging slowing it down.
- `m6-update.sh` sets and verifies `uid 0` / mode `755` (the launcher refuses a
  player it does not own), is fail-closed on unreadable storage and battery
  telemetry, validates paths, verifies the staged copy, restores atomically
  and says `RECOVERY_REQUIRED` instead of guessing.
- Documentation: `USER_GUIDE.md`, this changelog, README links; suspend
  documented as blocked with the evidence and the staged path.

Playback after the change, same build: `play 0` -> `flags=1`, `pos=1699 ->
3762` of `len=5041`, normal end of track.

## v1.2.9-m6-alpha.2 - 2026-12-08

Pre-release. Player binary sha256 `c2be6033...`, 11 427 036 bytes, commit
`a959f93`.

Changed:
- The test command channel is closed unless a candidate session marks itself or
  a debug run sets `M6_CMD=1`; the launcher clears both marks before starting a
  player, and a failed `setenv` aborts the session instead of silently running
  without the channel.
- The soak monitor understands an idle run: `SOAK_MODE=idle` stops treating a
  closed PCM as a failure while keeping the fault, thermal and battery aborts.
- `status` reports the loop counter and the last wait, so a loop rate can be
  measured without the probe's own logging changing it.
- The update tool `m6-update.sh` replaces one binary with a verified backup and
  a read-back, sets the uid/mode the launcher requires, and refuses unreadable
  telemetry instead of guessing.
- Documentation: install, update, recovery, user guide, power profile, upstream
  sync state, and a test-results log that records failures as well as passes.

Known limits, unchanged:
- Analog audio is not confirmed: the digital path to the DAC is proven, no tone
  has been heard.
- No universal installer; installation still needs a prepared environment.
- Settings persistence in a production session is untested.
- 24-hour playback soak, gapless, chained Ogg and suspend/resume are not done.

## v1.2.9-m6-alpha.1 - 2026-12-07

Pre-release. First public artifact of the M6 port: library scan, seven formats
indexed and started with PCM running, display and touch, battery telemetry.
Audio unverified, installer absent, updater not yet built.
