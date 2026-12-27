# Power profiling on the FiiO M6

Status: **Exynos 7270 `600 mV` dark voltage floor (`449 MHz` CPU cap via `fd 78` + `100% MIF 169 MHz`), Bluetooth A2DP `stdin` EOF busy-spin elimination (`-97%` cycles) + BT-only monotonic pacing with full ES9018Q2C/LPASS/amp shutdown, doubled `8192/32768` ALSA geometry (`pdma0 5.4/s`, `m6pcm 4.1/s`), `10 Hz` dark kernel tick + `button_latched`, idle remote `select(5 s)`, immediate paused/stopped DAC+amp shutdown, and USB-connected auto-poweroff fix verified on hardware (2026-12-27), building on Battery Care & Suspend-to-RAM (`83e65926`, 2026-12-25) and unplugged playback + Wi-Fi auto-rest (`b5ae76ad`, 2026-12-20); mid-SOC (<90%) unplugged endurance re-measurement at normal listening volume remains pending a cable-out soak, and fine (<10 mA) comparative feature ranking remains NOT VALIDATED without an inline ammeter (`M6-B1b`).**

## 2026-12-27 — Deep Power & Bluetooth A2DP Efficiency Pass + USB Auto-Poweroff Fix

Verified live on FiiO M6 hardware (`Exynos 7270`, `SCSC mx140`, `ES9018Q2C`, `rockbox.m6` + `m6-gaba-launch` + `m6-gabagool.sh` + local `m6-bt-a2dp`):

1. **Exynos 7270 `600 mV` dark floor (`449 MHz` CPU / `169 MHz` MIF):**
   - Hardware ECT tables (`asv_table` + `minlock_table`) show `137–449 MHz` all share the `600 mV` silicon floor with `MIF minlock = 0` (`169 MHz / 600 mV`), whereas `>= 546 MHz` raises both CPU voltage (`612–806 mV`) and LPDDR3 MIF (`420–700 MHz`, `706–806 mV`).
   - `m6-gaba-launch` pre-opens write-only `fd 78` (`/sys/power/cpufreq_max_limit`). Entering `SL_POWER_DARK` writes `449000` (with `CPU1` offline via `fd 75`); waking writes `-1` (`1014 MHz`) first and brings `CPU1` online (`0-1`). `m6-gabagool.sh` and `start-player.sh` restore `-1` on exit.
2. **Bluetooth A2DP busy-spin fix, monotonic pacing & full ES9018/LPASS shutdown:**
   - Guarded `btstack_stdin_setup()` with `isatty(STDIN_FILENO)` in `utils/m6-btstack/example/a2dp_source_demo.c` plus defense-in-depth EOF removal in `utils/m6-btstack/patches/0002-stdin-eof-no-spin.patch`, raised `AUDIO_TIMEOUT_MS` `10 → 20 ms` (100→50 Hz), slowed armed tap timer to `500 ms`, and closed inherited fds `3..255` before `execv()` in `m6_bt.c`.
   - When `m6_bt_get() == M6_BT_STREAMING`, `pcm-m6.c` closes `/dev/snd/pcmC0D0p` (`148f0000.lpass = suspended`, `pdma0 = 0.0/s`), powers off `DAC_AMP_POWER_TEST` (`es9018_amp_power_set = Off`), and paces `m6_pcm_bt_tap()` at exact `CLOCK_MONOTONIC` rate (~25 Hz, 160 ms preroll burst, `<= 1024`-frame chunks), reopening ES9018 seamlessly on BT off/disconnect with zero XRUNs.
   - Enabled `sl_bt_rest_tick()` on `FIIO_M6_LINUX` (120 s dark idle, 60 s in Low Battery Mode; auto-reconnects in ~2 s on wake) and allowed `10 Hz` dark kernel tick during settled BT streaming.
3. **Wired ALSA geometry, hardware amp gating & dark wakeup floor:**
   - Doubled ALSA PCM geometry to `8192 / 32768` frames (fallback `4096 / 16384`), halving `10490000.pdma0` IRQs (`10.8 → 5.4/s`) and cutting dark `m6pcm` wakeups (`11.7 → 4.1/s`) while keeping 371 ms XRUN headroom.
   - Added `DAC_AMP_POWER_TEST` hardware gating in `pcm-m6.c` (`On` in `m6_open()`, `Off` in `m6_release_audio_locked()`) and immediate `m6_pcm_sleep_close()` when entering `SL_POWER_DARK` while stopped or paused.
   - Deepened settled dark kernel tick `20 → 10 Hz` (`kernel-unix.c`) with `button_latched` in `button-fiio-m6.c` so short physical button presses between 100 ms ticks are never dropped.
   - Reduced idle remote HTTP `select()` from `500 ms` (`2.0/s`) to `5 s` (`0.2/s`, instant TCP wake & `shutdown(SHUT_RD)` on stop), slowed dark `beat:` log writes `30 s → 300 s` to reduce SD ext4 journal commits, and disabled verbose `scsc_logring` / `snd_soc_es9018q2c_m6` kernel debug tracing in `m6-gabagool.sh`.
4. **Root-cause fix for unexpected USB auto-poweroff (`firmware/powermgmt.c`, `apps/sloppy/sloppy.c`):**
   - `fiiom6linux.h` enables `HAVE_POWEROFF_WHILE_CHARGING` (for manual poweroff on cable), which previously made `handle_auto_poweroff()` test `charge_state != DISCHARGING`. Whenever Battery Care paused charging (`chg_on=0`) or the pack hit `100%` (`Discharging` on USB), auto-poweroff fired after 10 min (`rc=80`). Fixed to inhibit auto-poweroff whenever `charger_input_state == CHARGER` (verified >12.5 min on USB at `100% / Discharging` with zero shutdowns).

### Live Hardware Telemetry Comparison (Screen Dark, `bl_power=4`)

| Mode / Metric | Previous (`b5ae76ad` / pre-pass) | After 2026-12-27 Pass | Delta / Verification |
|---|---|---|---|
| **Wired dark MP3** — CPU `<= 449 MHz` (600 mV) | 90.5% @ 137 MHz, 5.3% @ 1014 MHz | **99.6–100.0%** (`70.7–81.3% @ 137 MHz`) | **0% high-voltage spikes** |
| **Wired dark MP3** — LPDDR3 MIF `169 MHz` (600 mV) | Spiked 420–676 MHz on CPU ramps | **99.7–100.0% @ 169 MHz** | Zero MIF minlock bumps |
| **Wired dark MP3** — `intr/s` / `ctxt/s` / `IPI0/s` | `171.7` / `259.9` / `26.9` | **`108.8–117.3`** / **`198–218`** / **`0.0`** | **−35% intr, −20% ctxt, −100% IPI0** |
| **Wired dark MP3** — `pdma0` / `m6pcm` / `tick` / `cpuidle` exits | `10.8` / `11.7` / `20.3` / `96.4/s` | **`5.4`** / **`4.1`** / **`10.3`** / **`43.1/s`** | **−50% DMA, −65% PCM, −55% C-state exits, 0 XRUN** |
| **BT A2DP dark streaming** — `m6-bt-a2dp` CPU | **95.2% @ 1014 MHz** (busy-spin) | **12.65% @ 137–449 MHz** (~2.5% norm.) | **−97% CPU cycles**, `0` leaked sysfs fds |
| **BT A2DP dark streaming** — MIF / ES9018 / LPASS / Amp | MIF `100% @ 676 MHz`, DAC+LPASS `RUNNING` | **MIF `100% @ 169 MHz`**, **`pcm=closed`**, **`lpass=suspended`**, **`amp=0`**, **`pdma0=0.0/s`** | `ring_ms 260–267 ms`, 0 steady underruns, 0 overruns, seamless BT→wired handoff |
| **Dark idle** — `intr/s` / `ctxt/s` / `cpu-sleep` | `~140` / `~220` | **`80.9/s`** (~80/s stock `10550000.adc` floor) / **`174.7/s`** / **`88.7%` power-collapsed (`33.9` exits/s)** | `0` eMMC/SD reads or writes in 10 s, `rm_loop 0.2/s`, BT auto-rest 120 s |

*Note on unplugged `sec-fuelgauge` verification:* A 361 s unplugged dark wired run (`wired_dark`, `Wi-Fi` auto-rested to `wlan0 down` at 60 s) confirmed the hardware telemetry above (`CPU 99.6% <= 449 MHz`, `MIF 99.7% @ 169 MHz`, `pdma0 5.4/s`, `IPI0 0.0/s`, `1596` player wakes/min vs `3226` on `b5ae76ad`), but was taken at `100% SOC` (`4.17 V`) with direct-plugged headphones (`h2w=1`) driven at `volume=0 dB` (full-scale maximum), reading `-148.2 mA` (`WIFI_DOWN`) / `-169.1 mA` (`WIFI_UP`) — matching the known `100% SOC / 4.16 V` `s2mpw01` plateau offset (`142–145 mA`, see 2026-12-11 audit below) plus full-volume headphone amp drive. Because `s2mpw01` powers `VSYS` from USB VBUS even with `chg_on=0` or `batt_slate_mode=1`, absolute mA / >24 h runtime validation requires a mid-SOC (`< 90%`) cable-out run at normal listening volume.

## 2026-12-25 — Battery Care (Charge Limit & Gentle Charging) + Deep Power Optimizations

Verified live on FiiO M6 hardware (`Exynos 7270`, `s2mpw01` PMIC + `RT9526` charger + `sec-battery`):

1. **Battery Care charge limit (`Full / 90% / 85% / 80%`, `5%` hysteresis) & Gentle charging (`250 mA`):**
   - `m6-gaba-launch` pre-opens write-only `fd 73` (`/sys/class/power_supply/battery/chg_on`) and `fd 74` (`/sys/class/power_supply/battery/siop_level`) before remounting `/sys` `MS_RDONLY` and dropping capabilities (`CapEff=0`).
   - Unlike `batt_slate_mode` (which forces `usb/online=0` and triggers USB disconnect/chime loops), writing `0` to `chg_on` opens the hardware PMIC charger switch (`battery/status=Discharging`, `sec-charger/status=Discharging`) while keeping `usb/online=1` intact. Charging pauses at `soc >= limit` and resumes only at `soc <= limit - 5%`, hiding the statusbar bolt and showing `Held at N% limit` in `Battery history`.
   - `Gentle charging` writes `50` to `siop_level`, verified on hardware to reduce `sec-charger/current_now` from `400 mA` (`~0.33C`) to `250 mA` (`~0.21C` on the 1200 mAh Li-Po cell). Both `system-fiio-m6.c` (`power_off` / `system_reboot`) and `m6-gabagool.sh` (`m6_wait_player`) restore `chg_on=1`, `siop_level=100`, and `max_online_cpu=2` on exit.
2. **Exynos 7270 Suspend-to-RAM (`Sleep when the screen is off`):**
   - Pre-opened write-only `fd 76` (`/sys/class/rtc/rtc0/wakealarm` on `s2mp-rtc`) and `fd 77` (`/sys/power/state` `mem`) in `m6-gaba-launch`, paired with `m6_pcm_sleep_close()` to release the `audiolink` wakelock when idle. Verified zero kernel `capable()` blockers in `rtc_sysfs_set_wakealarm` and `state_store`, and zero active wakelocks when unplugged with Wi-Fi resting.
3. **Dark-screen `CPU1` hotplug offline & log-sync pacing:**
   - Pre-opened write-only `fd 75` (`/sys/power/cpuhotplug/max_online_cpu`). Entering `SL_POWER_DARK` writes `1`, verified on hardware to park `CPU1` offline (`cpu/online=0`, eliminating `CPU1` leakage, `mct_tick1`, and cross-core `IPI0` wakeups while `CPU0` decodes audio at `137 MHz`); waking writes `2` (`cpu/online=0-1`) before panel unblank. `m6_log_sync_worker` slows from `4 Hz` to `0.5 Hz` while dark. (Note: kernel `tpd_fb_state_change` already places the `ftall_ts` FocalTech touch IC into `0xA5=0x02` hardware sleep on `FB_BLANK_POWERDOWN`, and `10550000.adc`'s 40 IRQ/s is `switch_devices` headset/USB-CC detection and is intentionally preserved.)
4. **Full `SCSC mx140` Wi-Fi radio power-down (`wlan0 down`) & 60 s battery rest:**
   - Added `radio_off` / `radio_on` in `m6-wifi-broker` (terminating `udhcpc` cleanly before `ip link set wlan0 down` so BusyBox `ifconfig wlan0 0.0.0.0` never re-asserts `IFF_UP`), zero-fork `carrier=down` handling in `m6-dhcp-service.sh`, boot-time `wlan0` power-down when Wi-Fi is saved Off, and a `60 s` battery auto-rest delay (`30 s` in Low Battery Mode). Verified `flags=0x1002`, `scsc_wlbt` `0.00/s` while off/resting, and automatic `0x1003` + `COMPLETED` + IPv4 restoration on wake.
5. **Eliminated 123 ms kernel `ttySAC2` UART `exception-trace` spinlocks:**
   - Set `/proc/sys/debug/exception-trace=0` and `/proc/sys/kernel/printk="1 4 1 7"` in `m6-gabagool.sh`, and wrapped `m6-wpa_supplicant` and `m6-wifi-broker` with `m6-seccomp-wrap` (`Seccomp: 2`), eliminating 25-line 115200-baud UART register dumps on musl `*_time64` probes across all background services.

## 2026-12-20 — Unplugged Playback + Wi-Fi Battery Benchmark & Optimizations (`08ef1b24` → `b5ae76ad`)

Measured unplugged on battery (`Discharging`, `ac/online=0`, `usb/online=0`, 3.5 mm jack, `/Music/zz-soak45.mp3` 44.1 kHz MP3, screen dark `bl_power=4`, `14800000.dsim=0.00/s`, Wi-Fi 802.11 `power_save=on (1)` confirmed via `nl80211`, autonomous windows):

| Metric | Baseline `v1.6.3-m6` (`c4ea1b7`, Wi-Fi ON) | Optimized (`08ef1b24`, Wi-Fi ON) | Optimized + Auto-Rest (`b5ae76ad`, Wi-Fi resting, 1 Hz loop) |
|---|---|---|---|
| Battery current mean / median (`sec-fuelgauge`) | −96.0 / −93.5 mA *(−151..−61)* | **−81.7 / −70.0 mA** *(−134..−44)* | **−67.6 / −71.0 mA** *(−82..−46, −30% mean)* |
| Battery power mean / median | −397.1 / −386.5 mW | **−333.2 / −286.0 mW** | **−272.2 / −286.0 mW** *(−31.5% mean)* |
| Est. runtime (1200 mAh / 4560 mWh pack) | ~11.5–12.8 h | **~13.7–17.1 h** | **~16.8–17.8 h** *(+45–54% vs baseline)* |
| CPU min-freq (`137 MHz`) residency | 48.7% | **86.0%** | **90.5%** *(+41.8 pp)* |
| CPU max-freq (`1014 MHz`) residency | 48.3% | **6.6%** | **5.3%** *(−43.0 pp / −89%)* |
| `cpu-sleep` (`state1`) exits/s (`cpu0` / `cpu1`) | 131.9 / 115.5 / s | **53.6 / 39.6 / s** | **56.8 / 39.6 / s** *(−57% / −66%)* |
| System context switches (`ctxt/s`) | 670.1 / s | **273.5 / s** | **259.9 / s** *(−61.2%)* |
| System interrupts (`intr/s`) | 387.8 / s | **177.5 / s** | **171.7 / s** *(−55.7%)* |
| Timer IRQs (`mct_tick0 + mct_tick1`) | 237.7 / s | **93.1 / s** | **93.4 / s** *(−60.7%)* |
| Rescheduling IPI (`IPI0/s`) | 95.8 / s | **31.7 / s** | **26.9 / s** *(−71.9%)* |
| Wi-Fi IRQ (`scsc_wlbt/s`) & link | 1.58 / s (`up`) | 1.45 / s (`up`) | **0.00 / s (`down`, auto-wakes in 2 s)** |
| Player main-loop passes (`battery.csv` `loops/min`) | ~301 / min (5.0 Hz) | ~302 / min (5.0 Hz) | **60 / min (1.00 Hz, −80%)** |
| Player wakeups (`m6ui` / `tick` / `m6pcm`) | 92.7 / 99.6 / 48.4 / s | **20.2 / 20.0 / 11.6 / s** | **20.4 / 20.3 / 11.7 / s** |
| Audio stability & memory | `RUNNING`, 0 XRUN, RSS 42.0 MB | `RUNNING`, 0 XRUN, RSS 41.8 MB | **`RUNNING`, 0 XRUN (`avail_max=6144`), RSS 41.9 MB** |

Optimizations implemented and verified in this pass:
1. **Cold-boot native Wi-Fi broker fix (`utils/m6-native/m6-wifi-broker.sh`):** exec native C `inotify` `m6-wifi-broker` immediately on native Linux without requiring `/run/ws/wlan0` at `t=0` (eliminated cold-boot fallback to the 1 Hz shell loop that generated ~2.2 forks/s and pinned 1014 MHz).
2. **Dark-screen playback tick coalescing (`apps/sloppy/sloppy.c`):** extend 100 Hz → 20 Hz `m6_tick_set_idle(true)` to settled wired playback (keeping 100 Hz during fades, BT streaming, animations, and tap-wake arming) and raise dark non-tap-wake loop cap to `HZ` (1000 ms).
3. **Paced ALSA writer (`firmware/target/hosted/fiio/fiio_m6/pcm-m6.c`):** fill 7/8 of the 16,384-frame ring and sleep up to 85 ms (~11.6 Hz, preserving >2 periods = 186 ms headroom to XRUN; BT A2DP stays at 3/4 and 10 ms), and gate diagnostic `pcm_peak_scan()` / 16 KB `dump_buf` copies behind `M6_CMD` / `M6_CANDIDATE`.
4. **SSH-aware Wi-Fi auto-rest & NTP throttling (`apps/sloppy/sloppy_wifi.inc`, `apps/sloppy/sloppy_net.c`, `utils/m6-native/m6-dhcp-service.sh`):** re-enabled `wf_rest_tick()` on FiiO M6 (disconnects idle Wi-Fi after 180 s dark, or 30 s in Low Battery Mode, while skipping rest whenever `sl_net_ssh_active()` detects an established SSH session on port 22/2222 in `/proc/net/tcp{,6}`). Verified end-to-end on hardware: stayed connected during 381 s dark with an active SSH ControlMaster; with zero SSH sessions rested cleanly (`wifi: resting after 180 s with the screen off`, `op=down`, `scsc_wlbt=0.00/s`) and reconnected automatically on Power-key wake (`wifi: back on with the screen`, `AUTO_WIFI_WAKE=OK_IN_2S`). Also disabled the capless-sandbox `WF_JOB_NTP` 5-minute retry loop on `FIIO_M6_LINUX` and added a zero-fork `carrier=0` fast path in `m6-dhcp-service.sh`.
5. **Auto-sleep, screensaver & Double-Tap-to-Wake defaults (`apps/sloppy/sloppy_power.inc`, `apps/settings_list.c`, `apps/sloppy/sloppy.c`):** removed the obsolete Dec 5 workaround that kept the screen lit forever during playback (~180–270 mA lit vs ~68–82 mA dark; verified `AUTO_SLEEP=OK_AFTER_60S`). Defaulted `sloppy_tap_wake` to OFF (`0`) on FiiO M6 hardware (still toggleable in Settings), disabled tap-to-wake automatically whenever Low Battery Mode is active (`sl_tap_wake_on()`), and gated `touchscreen_enable(false)` while dark with tap-to-wake off (verified `BL_AFTER_DOUBLETAP=4` and 1.00 Hz dark loop).
6. **Balanced `interactive` governor (`utils/m6-native/m6-gabagool.sh`, `utils/m6-hosted/start-player.sh`):** `hispeed_freq=757000`, `above_hispeed_delay=15000`, `go_hispeed_load=90`, `timer_rate=30000`, `min_sample_time=30000`, `boostpulse_duration=80000` — keeps dark decode on `137 MHz` (86–90.5% residency) while preserving single-frame UI ramp.
7. **Profiler ALSA procfs fix (`utils/m6-hosted/power-profile.sh`):** buffer `/proc/asound/card0/pcm0p/sub0/status` through `cat` (4 KB read) instead of BusyBox ash's 1-byte `read` loop (which hung on Exynos Linux 3.18 `snd_info_entry_read`), and match padded `hw_ptr      :` keys.

Remaining hardware floor in dark playback with Wi-Fi resting: stock kernel `10550000.adc` (`39.9 IRQ/s`) and ALSA I2S DMA `10490000.pdma0` (`10.8 IRQ/s`).

## 2026-12-12 — Autonomous Playback Endurance Soak (`M6-SOAK`, Frozen `8263f254`)

Continuous unplugged playback endurance run on frozen candidate `rockbox.m6` (`8263f254`, `endurance-20261212.csv`, 50 one-minute samples, `2026-12-11T20:29:24Z`–`21:20:56Z`, start 56% SOC, safe cutoff 25% SOC, 7-track MP3/FLAC/M4A/OGG playlist):

| Phase | Duration | Samples | SOC (Δ / rate) | Voltage (mean) | Current mean (med) | Power mean (med) | Temp / Display / PCM / XRUN / RSS |
|---|---|---|---|---|---|---|---|
| **SC2: Play, screen off, Wi-Fi ON** | 29.8 min | 30 | **56% → 52%** (−4%, ~8.0 %/h, ~12.4 h est.) | 3835 → 3793 mV (3808 mV) | **−102.4 (−82.0) mA** | −389.2 (−312.0) mW | 25.2 °C, `bl_power=4`, `dsim=0`, `RUNNING`, `xruns=0`, RSS `22504 kB` (first 4 samples) → `43672 kB` flat |
| **SC1: Play, screen off, Wi-Fi OFF** | 19.6 min | 20 | **51% → 49%** (−2%, ~6.1 %/h, ~16.3 h est.) | 3803 → 3794 mV (3796 mV) | **−96.8 (−82.5) mA** | −367.1 (−313.0) mW | 25.2 °C, `bl_power=4`, `dsim=0`, `RUNNING`, `xruns=0`, `43672 kB` flat |

- **Stability & exit cause:** Zero crashes, zero XRUNs, zero `14800000.dsim` interrupts while dark, constant `25.2 °C`; no RSS growth (the one-time `22504 → 43672 kB` step is the codec/cover-cache warm-up in SC2, flat afterwards across the remaining 46 samples). Both phases ended because `sl_poweroff_late()` evaluated `dark >= 2 × 10 min` and executed an intentional clean `sys_poweroff()` (`M6_DEATH exited=1 status=80`, `M6_CANDIDATE POWEROFF`): SC2 at its natural end after the 7-track playlist, SC1 at `t=1236 s` (20.6 min) because the playlist was replayed and the dark criterion was already met. Note that `sl_poweroff_late()` measures total dark duration rather than silent-only duration, so starting playback again after >20 min dark powers off immediately rather than waiting 10 min.
- **Estimated endurance (fuel-gauge SOC rate, not lab-calibrated):** ~12.4 h (screen off, Wi-Fi ON) to ~16.3 h (screen off, Wi-Fi OFF), up from the pre-optimization 1.15 h baseline (`13.0 %/h`, ~7.5 h lit `70/255`). Wi-Fi ON vs OFF differs by only ~22 mW here, which is inside the sampling noise of this 30-min phase — treat the two figures as "~12–16 h" until a longer run separates them.

## 2026-12-11 — Unplugged Discharge Matrix & Power Optimizations (Verified on Hardware)

Four hardware/runtime power optimizations were implemented and verified on battery (`Discharging`, mid-SOC 87%→65%, `sec-fuelgauge/current_now` + `voltage_now`, zero USB charging) comparing production baseline `401fec94` (`power-baseline-v2.csv`, SOC 98→94%) against candidate `8263f254` (`power-after-v1.csv` SOC 87→84%, `power-after-v2.csv` SOC 73→69%, `power-after-v3-lit.csv` SOC 67→65%):

1. **MIPI-DSI / DECON panel power-down (`HAVE_LCD_ENABLE` + `m6_display_blank()`):** calls `FB_BLANK_POWERDOWN` on screen off and `FB_BLANK_UNBLANK` on wake. Verified via `/proc/interrupts` line 239 (`14800000.dsim`): `dsim_delta = 0` across every dark state (`bl_power=4`), vs ~60 Hz (~3600/min) when lit.
2. **ESS ES9018Q2C DAC idle release (`pcm-m6.c`):** closes `/dev/snd/pcmC0D0p` after 3 s idle (`M6 pcm: idle release (ES9018 shutdown)`), driving `Playback Left/Right mute On` and `pcm=closed` instead of holding `SETUP` indefinitely; resumes cleanly to `RUNNING` on play (`ALIVE_AFTER_3X_BLANK=YES`).
3. **Dark-screen UI loop throttle (`apps/sloppy/sloppy.c`):** lowers dark-mode idle cap from `HZ/10` (10 Hz) to `HZ/4` (4 Hz) when tap-to-wake is off.
4. **Adaptive Wi-Fi broker (`utils/m6-native/m6-wifi-broker.sh`):** 1 s idle sleep after 25-tick burst, sweeping stale request dirs every 30 ticks instead of every cycle.

### Before (`401fec94`) vs After (`8263f254`) — Unplugged `sec-fuelgauge`

| Mode | Before `401fec94` mean (med) | After `8263f254` mean (med) | Power (after) | Notes / Verification |
|---|---|---|---|---|
| OS floor (no player, screen off) | −64.7 (−55.0) mA | −43.8 (−44.0) mA | −176 mW | `A0_NOPLAYER_SCR_OFF`, `dsim=0` |
| **Idle, screen off** | **−135.8 (−130.5) mA** | **−54.0 (−45.0) mA** | **−216 mW** | **−81.8 mA (−60%)**; `pcm=closed`, `dsim=0` (+10 mA over OS floor) |
| **Play MP3, screen off (Wi-Fi ON)** | **−135.5 (−133.5) mA** | **−105.0 (−85.0) mA** *(settled −72..−92)* | −304..−408 mW | `V2_PLAY_MP3_SCR_OFF`, `dsim=0`, `pcm=RUNNING` (sample 1 lag after LVGL stress) |
| **Play MP3, screen off (Wi-Fi OFF)** | **−126.2 (−116.0) mA** | **−63.8 (−63.0) mA** | **−249 mW** | **−62.4 mA (−49%)**; `wifi=down`, `Floor1.mp3 pos=109545`, `dsim=0` |
| Play FLAC, screen off (Wi-Fi ON) | — | −74.8 (−68.0) mA | −291 mW | `zz-bench.flac` (160 s), `dsim=0`, `pcm=RUNNING` |
| Play Ogg Vorbis, screen off (Wi-Fi ON) | — | −65.8 (−63.5) mA | −256 mW | `zz-bench.ogg` (160 s), `dsim=0`, `pcm=RUNNING` |
| Play M4A/AAC, screen off (Wi-Fi ON) | — | −65.5 (−57.5) mA | −255 mW | `zz-bench.m4a` (160 s), `dsim=0`, `pcm=RUNNING` |
| Play MP3 + 10-band EQ + Meier crossfeed (scr off) | — | −70.8 (−64.0) mA | −275 mW | `dsim=0`, `pcm=RUNNING` |
| **BT ON idle, screen off** | **−167.2 (−170.5) mA** | **−86.8 (−86.0) mA** | **−346 mW** | **−80.4 mA (−48%)**; `pcm=closed`, `dsim=0` |
| BT ON play, screen off | −170.2 (−164.5) mA | −147.2 (−135.5) mA | −585 mW | `dsim=0`, `pcm=RUNNING` |
| Idle, screen 50% (`br=128`) | −211.8 (−207.5) mA | −223.7 (−223.0) mA | −861 mW | `V3_IDLE_SCR_50`, `dsim=2695/45s`, `scr=on` |
| Play MP3, screen 25% (`br=64`) | — | −206.7 (−194.0) mA | −796 mW | `V3_PLAY_MP3_SCR_25`, `dsim=2698/45s`, `scr=on` |
| Play MP3, screen 50% (`br=128`) | −210.5 (−209.5) mA | −226.7 (−226.0) mA | −871 mW | `V3_PLAY_MP3_SCR_50`, `dsim=2697/45s`, `scr=on` |
| Play MP3, screen 100% (`br=255`) | −303.8 (−305.0) mA *(idle)* | −319.3 (−313.0) mA | −1220 mW | `V3_PLAY_MP3_SCR_100`, `dsim=2697/45s`, `scr=on` |
| Cold boot + library scan burst (30 s, `br=128`) | — | −283.0 (−283.0) mA | −1098 mW | `V2_COLD_SCAN_30S`, `dsim=1804/30s` |
| Active LVGL redraws (1 Hz vol bar, lit) | — | −198.8 (−187.0) mA | −771 mW | `V2_LVGL_ACTIVE_SCR_50`, `dsim=3587/60s` |

### Limits & Interpretation

- Large hardware deltas are well above measurement noise and corroborated by kernel state (`dsim_delta=0`, `pcm=closed`, `bl_power=4`): display + backlight adds ~125–245 mA over screen-off playback, and DECON blanking + ES9018 idle shutdown cut screen-off idle by ~60% and screen-off playback by ~49%.
- Fine deltas (<10 mA: FLAC vs Ogg vs AAC, 10-band EQ + crossfeed vs flat, Wi-Fi idle vs disconnected) sit inside `sec-fuelgauge` window variance and are **not** ranked as exact feature costs; comparative fine ranking stays gated on an inline ammeter/shunt (`M6-B1b`), and final endurance hours require a multi-hour discharge soak on the promoted production build.

---

## Historical 100% SOC telemetry audit (2026-12-11)

Two measurements matter here and only one of them is trustworthy: a single
absolute drain figure (the table further down) and a comparison *between*
features. The first was taken once over >1 h. The second is what a power matrix
needs, and on this unit it cannot be established with the telemetry available.

## Verdict: feature ranking is INCONCLUSIVE

Measured 2026-12-11, USB unplugged, `Discharging`, SOC pinned at 100%, 4.16 V
plateau, player running:

| Test | Windows | Result |
|------|---------|--------|
| A/A control (screen off twice) | 40 s each | 145, 142 → noise floor ±3 |
| ABBA (A=off, B=on) | 40 s each, 20 s settle | A1=142, B1=163, B2=102, A2=87 |

Both *local* pairs show the expected direction (ON higher than the OFF measured
next to it: +21 and +15), but the two windows of the *same* state differ by 55-61
units. That baseline step is more than three times the apparent screen effect, so
the +18 figure cannot be attributed to the panel without validating the
measurement path first.

`current_now` also moved only 6 units when an entire core was pinned with a
busy loop, which is a second sign the reported value is not tracking real draw.

**Conclusion: no feature-level power ranking is published, and none should be
inferred from CPU time.** Further comparisons on this telemetry are suspended
until it can be checked against an external ammeter or shunt at the battery.

What remains usable: the single long drain measurement below (a gross figure
taken over an hour, not a difference between two states), and CPU/wakeup/run-time
numbers reported as *performance* metrics, never as battery savings.

## Reopen condition

An inline ammeter or current shunt at the battery connector, giving at least
three load levels to fit `I_ref = a·|I_raw| + b`. If `a ≈ 1` and `b ≈ 0`, the
telemetry is confirmed in mA and paired comparisons become meaningful. Without
that, or without the gauge becoming reliable at mid-range SOC, do not re-run
ABBA blocks at 100%: it costs an hour and cannot resolve the effect.

Charging cannot be stopped from software on this unit: with USB in, the pack sits
at `Full`/`Trickle` with `chg_on=0` and ±7 mA, so a drain measurement needs the
cable out. Charging is already off then; the gauge reports `Discharging`.

Measured with `72b200be`, screen 70/255, CPU cluster capped at 676 MHz, Wi-Fi
associated and power save on:

| State | Window | Current | Voltage | Drain |
|-------|--------|---------|---------|-------|
| playback, Wi-Fi on | 1.15 h (100→85%) | -195 mA | 4.07 V | **13.0 %/h**, ~7.5 h per full pack |

The `/data/battlog.csv` logger (30 s rows: epoch, cap, status, current, uA,
voltage, usb, ac) keeps recording while the cable is out, so a run survives an
SSH drop.

## Telemetry that is actually there

| Node | Unit | Notes |
|------|------|-------|
| `power_supply/sec-fuelgauge/voltage_avg` | mV (4194) | preferred voltage |
| `power_supply/battery/voltage_now` | uV (4194000) | fallback, same value |
| `power_supply/battery/current_avg` | uA | reads 0 while charging/full |
| `power_supply/battery/current_now` | uA | fallback |
| `power_supply/battery/capacity` | % | coarse, never the only evidence |
| `power_supply/battery/temp` | 0.1 °C | battery |
| `thermal/thermal_zone1/temp` | m°C (35000) | SoC zone `therm_zone0` |
| `cpu0/cpufreq/scaling_cur_freq` | kHz | cluster 0 only; the Exynos 7270 has four cores, `cpu4` does not exist |
| `graphics/fb0/blank` | 0/1 | reads back empty through the sandbox shell, see gaps |
| `backlight/pwm_backlight/brightness` | raw | empty until the panel is on |
| `net/wlan0/operstate` | text | `up` / `down` |
| `rfkill/rfkill0/state` | 0/1 | Bluetooth |

Absent nodes stay **empty** in the CSV. A `0` means a measured zero.
`sec-fuelgauge/energy_now` and `power` exist but return nothing on this
kernel, so energy is integrated from voltage × current instead.

## Profiler

`utils/m6-hosted/power-profile.sh LABEL [SECONDS] [INTERVAL]` runs on the
device, appends to `/data/local/tmp/power-<label>.csv` (override with
`POWER_OUT`), one row per interval, integer sleeps only. It prints its own
CPU cost at the end (`self N.NN% CPU over Ns`; 0.0 % measured over 4-5 s).

Columns: `ts,run,label,tag,artifact,volt_mv,curr_ma,pwr_mw,cap_pct,`
`batt_temp_c,cpu_temp_c,cpu0_mhz,cpu4_mhz,load1,scr_state,scr_bright,wifi,bt,`
`player_pid,player_rss_kb,player_fds,player_thr,pcm_state,hw_ptr`.

Run it as root through the usual `su -c`, for example:

```
POWER_RUN=$(git rev-parse --short HEAD) \
POWER_ARTIFACT=$(sha256sum rockbox.m6.candidate | cut -d' ' -f1) \
POWER_TAG=playback-screen-on \
sh /data/local/tmp/pp.sh playback 900 5
```

`tests/run-power-profile-test.sh` builds a fake sysfs tree and asserts the
unit conversions (uA→mA, uV→mV), the sign of a charging current, the mW
arithmetic, and that missing nodes stay empty. It runs in
`tests/run-all-host-tests.sh`.

## Method for real numbers

1. Same charge band (start each run at the same %, e.g. 80→70), same room
   temperature, same brightness, same output route and volume, same files,
   same Wi-Fi/BT state, same governor.
2. Warm up 2-3 minutes, then measure 5-15 minutes steady state; repeat each
   important scenario at least three times.
3. Never measure on USB. ADB over Wi-Fi is allowed only if the Wi-Fi cost is
   identical between the two scenarios being compared and is documented.
4. Scenarios: system idle; player idle screen on; player idle screen off;
   local playback screen on; local playback screen off; per-codec playback;
   library scan; album-art decode; scrolling.
5. Report average power, incremental power against the matching baseline,
   total energy, and energy per operation for short jobs. Do not sum
   incremental numbers across subsystems.

## Gaps and proxy metrics

- Screen state and brightness read back empty under the sandbox shell even
  for uid 0 (`[ -r ]` is false for sysfs there, and `cat` of
  `fb0/blank` has returned empty intermittently). Until a native reader is
  added, screen state is a documented proxy from the test scenario, not a
  measurement.
- `cpu4` is not a real core on this SoC; the column stays empty and must not
  be read as "cluster offline".
- Fuelgauge current is 0 while charging; never record a charging run as a
  discharge baseline. `ac/online` also reads 0 while USB is charging on this
  kernel, so the profiler gates accumulated energy on
  `battery/status=Discharging`, not on `ac/online`. A row can still have a
  valid mW sample while charging; it adds no mWh.
- `Sleep when the screen is off` uses Exynos `mem` suspend via `fd 76`
  (`s2mp-rtc` `wakealarm`) and `fd 77` (`/sys/power/state`) when dark, silent,
  unplugged, and with Wi-Fi/BT resting; active playback numbers below are with
  `CPU0` running (`CPU1` hotplugged offline while dark).

## Baseline table

| Date | Artifact | Scenario | Avg mW | Notes |
|------|----------|----------|--------|-------|
| — | — | — | — | pending a real discharge run |

Nothing is claimed for the upstream R1 sleep-mode figures; they were measured
on different hardware.

## Measured: player idle, screen on, 2026-12-07

Artifact `f4c94e38de32dd9ace8934cd45327162f81200dd0c86786173f43bbacab57082`
(candidate), synthetic FAT card, no playback, no library work, Wi-Fi and
Bluetooth untouched, unit on USB at 100 % and 25 C.

- sample: 30 s, monitor `utils/m6-hosted/soak-monitor.sh`
- CPU: 10-11 % of one core, steady across 21 samples (utime+stime over the
  measured interval, CLK_TCK 100)
- RSS 10004-10640 kB, VmHWM 10640 kB, threads 4, fds 15, all flat
- battery 4194-4195 mV; current is not usable here because the unit was
  charging, so this is a CPU proxy, not a measured power figure.

The loop already sleeps on `button_get_w_tmo()` with deep idle (touch polling
stopped, `sl_idle_rest` bumping the wait) - the 10 % is not a spin, but what
it is doing has not been attributed yet. That needs the probe log
(`probe_log_on()`), which changes the artifact under test, so it waits for a
free device.

Not a power measurement: do not quote these figures as mW.

## Measured: the panel is blanked, the CPU does not care (2026-12-07)

The same idle session, samples taken after the backlight timed out at 60 s
(sloppy.log: `memory: released ... (screen off)`) and the panel was blanked:

- CPU stays at 10-11 % of one core, the same as with the screen on
- RSS 10 004 kB, threads 4, fds 15, unchanged

So the idle cost is not rasterisation: blanking the panel changes nothing.
That rules out "LVGL redraws a hidden screen" as the explanation and points at
per-pass work in the main loop instead. The next run starts the same artifact
with `M6_PROBE_LOG=1`, which makes the loop print its own per-section
timings (`LAP(1)` power, `LAP(2)` LVGL, `LAP(3)` art); no rebuild needed.

## Measured: dark idle costs 16 % of a core, and one clamp did not help

Two artifacts, same sandbox, same synthetic card, panel dark (`backlight=1`),
PCM closed, window 80-100 s after launch, CPU from `/proc/<pid>/stat`:

- `b7db37f0...` (no clamp): utime 235, stime 93 ticks of 100 Hz over 20 s
  -> 11.8 % user + 4.7 % system = 16.4 %
- `c2d64b99...` (a one-line clamp: `if (deep && ticks < 1) ticks = 1;`):
  utime 240, stime 88 -> 16.4 %

No difference, so the clamp was reverted rather than kept as decoration. The
probe run explains why: with `deep 1, anims 0` the loop still measures
`wait` 1-5 ms and runs ~86 passes/s; with the clamp it sleeps 10 ms per pass
and still runs the same number of passes, because the deadline is what drives
it. So some LVGL timer is due every few milliseconds in the dark - 30 fps
wallpaper tick, the 40 ms appearance and Bluetooth refreshes, the 90 ms power
redraw and the 250 ms periodic are the candidates, and none of them alone is
1-5 ms.

Finding which one needs the timer list, and `lv_timer_t` is opaque in this
build: the probe that walked it did not compile (`invalid use of incomplete
typedef`), and that attempt was dropped. The next step is a private-API or
`LV_USE_LOG` build, not another guess.

## Threads, dark idle, measured one by one (2026-12-08)

`/proc/<pid>/task/*/stat` over 20 s with the panel dark and nothing playing,
after naming our own threads (`m6ui`, `m6pcm` in `/proc/<tid>/comm`):

- `m6ui` (UI loop): 165 user + 62 system ticks = 11.4 % - the biggest single
  consumer, and the loop is what does it.
- a Rockbox thread (`m6ui` by inheritance, tid = main + 1): 0 user + 103
  system = 5.2 %, parked in `rt_sigtimedwait` (wchan `do_sigtimedwait`). That
  is the hosted tick: `kernel-unix.c` starts a `SIGEV_THREAD` timer at
  `1000/HZ`, so it wakes ~100 times a second in system time. Not ours to
  remove without changing the tick rate for the whole player.
- `m6pcm` (audio writer): 0 ticks. The 1 ms sleep in its loop looked like the
  culprit and was changed to 20 ms when idle - then measured: nothing moved,
  because this thread is not the one in `sigtimedwait`. The change was
  reverted rather than kept on a story.

## The loop is not spinning (2026-12-08)

The probe used to be the only way to see the loop, and the probe's own writes
throttled the loop to about 5 passes a second - so the measurement changed the
thing measured. The test channel's `status` line now carries `loops` and
`wait`, which costs nothing:

```
[80.23]  status: ... loops=11904 wait=92 dark=1
[100.37] status: ... loops=12000 wait=83 dark=1
```

96 passes in 20.14 s: **4.8 passes a second**, not 86. The loop is asleep, as
`sl_idle_rest` intends, and the 11 % of a core the main thread burns with the
panel dark is spent *inside* those few passes, not between them.

## The coin warm-up was painting into a dark screen (2026-12-08)

`coin_warm` paints the two coin faces in slices so the home screen is ready when
someone looks at it. With the panel dark it kept doing that: 8 rows every
100 ms, each slice invalidating the widget, each invalidation costing a frame.

Fix: one condition - `sl_power.mode != SL_POWER_DARK` - so the warm-up waits
for a screen that can show it. The slices resume on wake.

Matched A/B on the device, main thread, 20 s window at 80 s into a dark idle
session (ticks at 100 Hz):

| build | run 1 | run 2 |
|---|---|---|
| before | 227 (11.4 %) | 227 (11.4 %) |
| after, as built | 123 (6.2 %) | 115 (5.8 %) |
| after, with the timer removed entirely | 120 (6.0 %) | 120 (6.0 %) |

The last row is the check that the gate is what changed things, not the timer's
absence: with the gate in place, removing the timer changes nothing.

Dark idle is now ~11 % of a core (6 % UI + 5 % the hosted tick), down from
~16.4 %. Playback after the change, same build, from the synthetic card:
`play 0` -> `flags=1 track=/Music/t1-mp3.mp3 pos=1699 len=5041`, then
`pos=3762`, then the track ended normally.

## Suspend: offered by the kernel, not taken yet (2026-12-08)

Read-only survey (nothing enabled, nothing written):

- `/sys/power/state` = `freeze mem` - both states exist. There is no `pm_test`,
  no `mem_sleep`; the suspend path is the Android one (`wake_lock`,
  `wake_unlock`, `blocking_cpd`, `autosleep=off`).
- Wake sources that could bring it back: `s2mpw01-power-keys` and `gpio_keys`
  both have `power/wakeup = enabled`; the touchscreen does not. `s2mp-rtc`
  exposes `wakealarm`, and `/proc/interrupts` has a live `s2mpw01 rtc-alarm1`
  line - the timer interrupt exists, it just has never been asked to wake
  anything.
- Recovery assets: `/dev/watchdog` and `/dev/watchdog0` exist, and
  `/sys/fs/pstore` holds `console-ramoops`, `dmesg-ramoops-0`,
  `pmsg-ramoops-0` from the last boot - so a failed resume would leave a trace.
- `suspend_stats` reports zero failures of every kind, i.e. Android has never
  tried and failed here; there is no history to learn from.

Independent review (chatgpt-use) of a proposed 60 s RTC-wake suspend said: do
not write `mem` on the only device. Reasons, all of which check out against the
survey above:

- direct `echo mem` bypasses Android's suspend-blocker sequence
  (`wakeup_count` read, write back, then `mem`), and Android can abort or
  immediately re-suspend;
- the vendor kernel's RTC wake routing is unproven on this board, so the alarm
  is not a guaranteed deadline;
- no demonstrated stock suspend/resume baseline exists, so a failure could not
  be told apart from a regression we caused;
- DECON and ES9018 resume paths are unverified, and audio resume failure has
  already been a live class of bug here.

Verdict: **BLOCKED_EXTERNAL** for hardware suspend, and the energy work stays in
the CPU/wakeup domain until a stock suspend baseline exists. The staged path, if
it is ever taken, is: stock Android sleep with the player stopped (prove
suspend/resume in the kernel log), RTC alarm while awake (prove the IRQ delta),
Android-managed timed wake, `freeze`, and only then `mem`.

## What leaves the player, measured (2026-12-08)

Until now "PCM RUNNING and hw_ptr advancing" was the whole digital proof. It is
not: it says the ring is being consumed, not that the ring holds a signal. So
the writer now samples the peak of every chunk it copies into the ring, and can
dump the last chunk verbatim (`dump` on the test channel).

Measured on the bench unit, `t3-wav.wav` (a 659 Hz sine, full scale in the
file), volume 69:

```
dump: 4096 bytes = 1024 frames, 16-bit stereo
peak 205, rms 144.6, DC -2.4
zero crossings -> 667 Hz   (the file's 659 Hz, within a bin)
L and R identical           (the file is dual mono, as generated)
```

So the samples are a real tone at the right frequency, not zeros and not noise.
The same measurement at maximum volume, on `t7-alac.flac`: peak 2896, rms 2048,
about -21 dBFS. That first looked like an attenuation bug, and it is not one:
generating the same tone with the same ffmpeg command and running
`volumedetect` on the host gives `max_volume: -21.1 dB` - the lavfi `sine`
source is not full scale. So at volume 100 the player passes the file's level
through unchanged, and at lower volumes it applies a clean dB-per-step
attenuation (290 -> 2896 over +28 points is x10, ~0.9 dB a point).

The peak is sampled every 16th frame and carries the time it was last updated,
so a stale number cannot be read as live audio: `status` prints `pcm=<peak>
age=<ms>`.
