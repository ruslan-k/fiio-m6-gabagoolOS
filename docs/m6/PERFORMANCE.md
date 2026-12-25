# M6 performance measurements

All CPU figures are **per core** and normalized using target `/proc/stat` (two cores, ~99.3 ticks/core/s measured). Baseline is the currently installed binary, not the latest source branch. Raw samples: host-local `~/.hermes/cache/scratch/m6-baseline-20261206.json`; no credentials copied into this repository.

| Mode / date | Player / device evidence | CPU | Memory / other | Status |
|---|---|---|---|---|
| 2026-12-06, dark screen, playback stopped after attempted shutdown | boot ID `bd67f010-4a1d-4811-a45d-2e9340135a83`, PID 27823; `bl_power=4`, PCM `SETUP`; installed player SHA-256 `cb0bb3c94d30909f83fa16fe89f19452382c8738c6b68915a9a5e96aa878e231` | main thread +1212 ticks / 12.15s = **99.8%** of one core; other 3 threads 0.0% | VmRSS 19,480 kB, VmHWM 21,548 kB, 4 threads, 9 fd, MemAvailable 579,076→579,176 kB | `FAILED` — not a normal idle baseline: player stuck after power-off request |

| 2026-12-06 08:44, **installed baseline**, screen dark, player idle | boot ID `bd67f010…`, PID 15393 (`libc.so ./opt/gabagool/rockbox.m6`), `bl_power=4`, 10 fd, installed SHA `cb0bb3c9…` | utime+stime **frozen** over 10 s (1133502/4537 → identical) → **player CPU ≈ 0%**; system 0.51 core over 10 s; `ctxt` 29,639,593→29,642,567 (297/s); `procs_running` 3 | VmRSS 9,200 kB, VmHWM 11,260 kB, 4 threads | `VERIFIED` for this state |
| 2026-12-06 08:44, same run, per-process attribution | same boot | `m6-bt-service.sh` (PID 1546) **8.5%** of one core from a 1-second `sleep` poll loop; kernel `kworker/0:0` 7.5%; adbd 1.2%; dropbear 0.6% | — | `VERIFIED`, fix pending |

| 2026-12-06 13:45, **new player `a376a886…` (shutdown fix), 20 s after start, no playback** | boot `bd67f010…`, PID 30814, 4 threads, 11,000 kB RSS | per-TID `schedstat`: UI thread 1192 ms runtime with **2001 voluntary** / 18 non-voluntary switches; second busy thread 793 ms / 2018 voluntary; two idle threads at 0 ms. Process 14.3 % of one core, ~2.0 voluntary switches per second of runtime on the top thread → **blocking every ~10 ms**, consistent with a paced UI loop, not a spin | RSS 11,000 kB, 4 threads | `VERIFIED` |
| 2026-12-06, measurement rule | — | The aggregate `cpu` line of `/proc/stat` is **not trustworthy on this device**: cumulative deltas over 20 s gave 127 total ticks against 2989 idle (non-additive), while `/proc/<pid>/stat` deltas were self-consistent. Use `Δ(utime+stime)` over a device-side wall clock, and cross-check with per-TID `schedstat` nanoseconds. |

**Important instrumentation trap.** The first samples reported "471%" / "541%" for the
player because `awk` on this busybox misparses `$14/$15` of `/proc/<pid>/stat`
(shifts by one field) and because the uptime baseline was read through `read -r`.
CPU numbers for this device must come from plain field splitting on the host
side (`m6-cpu-sample.py`, `m6-proc-cpu2.py` in the scratch dir) and be sanity
checked against `/proc/stat`.

The previous player log ended `power: off, the card let go`; launcher stderr ended `M6_DISPLAY_CLOSED frames=1394 retired=1394 failed=0`; the player remained running in a distinct PID namespace with `CapEff=0`. Source `system-fiio-m6.c:power_off()` calls `system("poweroff")` then `while(1)`. This supports, but does not by itself prove, the failure mechanism. Neither USB power draw nor a healthy idle/playback CPU baseline is yet measured.

Guarded candidate PID 14967 (same boot, on-screen software first frame) was sampled over 13.02 seconds: main thread +143 ticks (11.0% of one core), second thread +43 ticks (3.3%), other two 0; fd 16→16, MemAvailable 564,644→564,816 kB, backlight `0`, PCM `SETUP` at the sample boundary. A one-time `/proc/14967/status` read showed VmRSS 11,132 kB, VmHWM 11,144 kB and four threads. These are **brief screen-on observations**, not healthy idle/playback baselines or a matched optimization comparison. The unattended watchdog restored the old pair after 120 seconds. The current host sample script misparses RSS/HWM fields as `None`; use the direct status read until corrected. Raw sample: host-local `~/.hermes/cache/scratch/m6-baseline-20261206.json` (last invocation).

## Measurements still required

- UI input-to-present/frame p50, p95, p99, max, stalls >50/100/500 ms, by screen, before and after each UI fix. The existing `lag:` log has examples of 105–106 ms drawing and a 1002 ms stall from a prior run; it is **not** a percentile baseline.
- Healthy screen-on/off idle and playback CPU, context-switch rates, IRQ/wakeup counters, current/voltage, battery run-down and temperature under matched conditions.
- PSS from `/proc/<pid>/smaps` (no `smaps_rollup` in this kernel), RSS, VmHWM, fd, threads before/after repeated action cycles; XRUN counts and audible output on every audio optimization.

Do not compare a failed-shutdown spin with a normal idle run and call the difference an idle optimization. Do not claim 24-hour playback or p99 UI latency from a single snapshot.

## 2026-12-06 — dark-screen idle CPU

Measured on the device (`/sys/.../battery.csv`, 60 s rows, player only, screen dark, music stopped, Wi-Fi on):

| build | cpu_ticks / 10 s | notes |
|---|---|---|
| `64e561dc` (after reboot, dark) | 162, then 107, then 100 stable | steady state 10 % of one core |
| `1d39e2cf` (dark, nothing drawn) | 5.5 / s at the first sample, 6.0 / s at steady state | main loop no longer wakes every 16 ms |

Cause: the dark branch of the main loop capped the wait at 50 ms, but LVGL's own refresh timer (16 ms) was always
due, so every pass came back immediately: ~60 wakes/s and ~10 % CPU with nothing on the glass.
Fix: `sl_idle_rest` is set by the dark-screen tick, cleared by any present; while set, the wait is at least 20 ticks.
A key or a touch still wakes `button_get_w_tmo` at once, so wake-up latency is unchanged.

Not measured: wakeups per second (`battery.csv` "wakes" counts a different counter) and the CPU state while music
plays with the screen dark.

## 2026-12-20 — v1.6.3 dark-idle & rendering optimizations

Matched 10 s dark-screen idle window (Wi-Fi connected, playback stopped, BT off, zero SSH forks during sampling window) on FiiO M6 (`m6-linux-ramdiag`, Exynos 7270 dual Cortex-A53):

| Metric | Pre-1.6.3 baseline (`v1.5-m6`) | `v1.6.3-m6` optimized | Delta |
|---|---|---|---|
| `m6-wifi-broker` idle CPU | 18.7% of 1 core (~6 forks/s) | **0.00% of 1 core** (C `inotify`, 0 forks/s) | **−100%** |
| Wi-Fi IPC round-trip latency | 180–500 ms | **10 ms** | **−95%** |
| `m6-gabagool.sh` supervisor idle CPU | 7.3% of 1 core (1 fork/s) | **0.00% of 1 core** (`m6-deploy-watch` `inotify`) | **−100%** |
| `m6-dhcp-service.sh` idle CPU | periodic `ip`/`sed` forks every 15 s | **0.00% of 1 core** (zero-fork `read`, 60 s valid cadence) | **−100%** |
| CPU min-freq (`137 MHz`) residency | 17.8% | **82.9%** | **+65.1 pp** |
| CPU max-freq (`1014 MHz`) residency | 81.4% | **17.1%** | **−64.3 pp** |
| System context switches (`ctxt/s`) | 1,059.6 / s | **274.2 / s** | **−74%** |
| System interrupts (`intr/s`) | 456.2 / s | **169.7 / s** | **−63%** |
| Rescheduling IPI (`IPI0/s`) | 116.3 / s | **49.8 / s** | **−57%** |
| Player thread wakeups (`m6ui` + `tick_thread`) | 102/s + 107/s (100 Hz) | **22.9/s + 22.5/s** (20 Hz coalesced) | **−78%** |
| Audio thread wakeups (`m6pcm`, stopped) | 0.0 / s | **0.0 / s** (ES9018 `pcm=closed`) | unchanged |
| Player `VmRSS` / `VmHWM` (dark idle) | 11,208 / 11,740 kB | **10,696 / 11,340 kB** (lazy 1.5 MiB shadow) | **−4.6% / −3.4%** |

Display & render optimizations included in the same build:
- `m6_display.c`: 8-op 2×-unrolled ARM NEON RGB565→RGBA8888 (`vshrn_n_u16` + `vsri_n_u8`), verified bit-exact across all 65,536 RGB565 values on Cortex-A53.
- `lib/lvgl/lvgl.make`: compiled LVGL with `-O3` on ARM FiiO M6 (`FIIO_M6_LINUX`).
- `kernel-unix.c`: migrated tick timer from `CLOCK_REALTIME` to `CLOCK_MONOTONIC` (immune to NTP jumps) with `m6_tick_set_idle(bool)` 100 Hz ↔ 20 Hz coalescing.

## 2026-12-20 — Dark-screen playback + Wi-Fi wakeup, auto-rest & cpufreq optimization

Matched unplugged dark-screen playback runs (`/Music/zz-soak45.mp3`, 3.5 mm jack, `bl_power=4`, `dsim=0.00/s`, Wi-Fi 802.11 `power_save=on`, autonomous windows) on FiiO M6 (`08ef1b24` → `b5ae76ad`, see [POWER_PROFILE.md](POWER_PROFILE.md)):

| Metric | Baseline `v1.6.3-m6` (`c4ea1b7`) | Optimized Wi-Fi ON (`08ef1b24`) | Optimized + Auto-Rest (`b5ae76ad`) |
|---|---|---|---|
| CPU min-freq (`137 MHz`) residency | 48.7% | **86.0%** | **90.5%** *(+41.8 pp)* |
| CPU max-freq (`1014 MHz`) residency | 48.3% | **6.6%** | **5.3%** *(−43.0 pp)* |
| `cpu-sleep` (`state1`) exits/s (cpu0 / cpu1) | 131.9 / 115.5 / s | **53.6 / 39.6 / s** | **56.8 / 39.6 / s** |
| System context switches (`ctxt/s`) | 670.1 / s | **273.5 / s** | **259.9 / s** *(−61.2%)* |
| System interrupts (`intr/s`) | 387.8 / s | **177.5 / s** | **171.7 / s** *(−55.7%)* |
| Rescheduling IPI (`IPI0/s`) | 95.8 / s | **31.7 / s** | **26.9 / s** *(−71.9%)* |
| Wi-Fi IRQ (`scsc_wlbt/s`) | 1.58 / s | 1.45 / s | **0.00 / s** *(auto-wakes in 2 s)* |
| Dark UI loop rate (`battery.csv` `loops/min`) | ~301 / min (5.0 Hz) | ~302 / min (5.0 Hz) | **60 / min (1.00 Hz, −80%)** |
| Player wakeups (`m6ui` / `tick_thread` / `m6pcm`) | 92.7 / 99.6 / 48.4 / s | **20.2 / 20.0 / 11.6 / s** | **20.4 / 20.3 / 11.7 / s** |
| `sec-fuelgauge` current mean / median | −96.0 / −93.5 mA | **−81.7 / −70.0 mA** | **−67.6 / −71.0 mA** *(−30% mean)* |
| Audio XRUNs / `avail_max` | 0 / — | 0 / 10,240 frames | **0 / 6,144 frames** |

## 2026-12-25 — v1.6.5-m6 full-menu UI frame-time & stall benchmark

Matched automated 25-screen click-through + 3× Power sleep/wake sweep on FiiO M6 hardware (`ext4` microSD library with ~19,000 tracks / ~2,740 albums / ~1,390 artists / 322 genres, 2,740/2,740 server-enriched Offline Radio catalog, UI sounds ON, Wi-Fi connected, `perf-trace` frame logger enabled identically for both runs and removed after verification):

| Screen / Transition | `v1.6.3-m6` avg / worst (ms) | `v1.6.3-m6` >50 ms | `v1.6.5-m6` avg / worst (ms) | `v1.6.5-m6` >50 ms | Peak Delta |
|---|---|---|---|---|---|
| `Offline Radio` (cold catalog load) | 35.9 / 456.9 | 1 | **17.9 / 94.9** *(29.2 warm)* | 1 *(0 warm)* | **−79% (−94% warm)** |
| `Library Mix` (open + 3 flings) | 16.7 / 412.8 | 1 | **11.9 / 129.2** | 1 | **−69%** |
| `Back` transition (19 page pops) | 19.1 / 310.2 | 9 | **12.6 / 55.6** *(26.3 warm)* | **1** *(0 warm)* | **−82% (−92% warm)** |
| `For you` (smart counts + scroll) | 55.6 / 243.5 | 1 | **12.2 / 105.4** | 1 | **−57% (−78% avg)** |
| `Mood` station (open + flings) | 12.2 / 168.7 | 1 | **11.7 / 81.3** | 1 | **−52%** |
| `Loved` (open + flings) | 13.4 / 126.4 | 1 | **8.4 / 19.9** | **0** | **−84%** |
| `Mood Radio` list | 14.8 / 104.5 | 1 | **13.2 / 77.5** | 1 | **−26%** |
| `Settings` (open + 3 flings) | 12.9 / 103.1 | 1 | **11.5 / 48.7** | **0** | **−53%** |
| `Online Radio` | 17.5 / 97.3 | 2 | **14.6 / 47.0** | **0** | **−52%** |
| `Albums` (2,740 grid + 6 flings) | 10.1 / 92.2 | 1 | **11.4 / 38.2** | **0** | **−59%** |
| `Artist Radio` (1,239 artists + flings) | 11.3 / 85.3 | 1 | **10.3 / 48.6** | **0** | **−43%** |
| `Genres` (322 genres + flings) | 11.5 / 84.7 | 1 | **9.0 / 36.2** | **0** | **−57%** |
| `Songs` (~19,000 songs + 4 flings) | 11.5 / 77.8 | 1 | **11.2 / 46.5** | **0** | **−40%** |
| `Artists` (~1,390 artists + 4 flings) | 11.7 / 77.6 | 1 | **11.3 / 41.4** | **0** | **−47%** |
| `Music` hub | 26.0 / 69.9 | 1 | **15.2 / 39.5** | **0** | **−43%** |
| `Genre Radio` (100 genres + flings) | 10.5 / 65.5 | 1 | **11.4 / 44.5** | **0** | **−32%** |
| `Files` browser | 15.5 / 57.2 | 1 | **13.6 / 38.9** | **0** | **−32%** |
| `Playlists` | 12.7 / 51.1 | 1 | **5.0 / 15.0** | **0** | **−71%** |
| `Back from Cover Flow` | 22.0 / 41.8 | 0 | **17.3 / 17.3** | **0** | **−59%** |
| **3× Power Sleep/Wake UI stalls** | **784 / 793 / 797 ms** | **3 freezes** | **0 ms stall (8.7–24.9 ms frame)** | **0** | **−100%** |
| **Full Sweep Total** | **15.1 ms avg / 456.9 ms max** | **30** *(1,165 fr)* | **12.8 ms avg / 188.2 ms max** | **19** *(1,389 fr)* | **−59% max / −37% >50 ms** |

Key root causes resolved on hardware:
1. **DECON `FBIOBLANK` blocking UI thread (784–1,322 ms):** Offloaded to `m6_blank_worker` pthread in `m6_display.c`.
2. **ES9018Q2C DAC wake blocking UI thread on `sfx_play()` (~240 ms):** Offloaded `m6_open()` + `PREPARE` to `m6pcm` writer thread in `pcm-m6.c` with 15 s lit-screen hold and 3 s dark shutdown.
3. **Software `lv_snapshot_take()` page-slide spikes (250–310 ms):** Replaced with live NEON two-page transitions (`ps_room() == false` on M6) + `120 ms` `cpufreq` `boostpulse` (`fd 72`) on touch/button press.
4. **Unbuffered 1-byte `read()` & O(N·M) metadata scans (243–457 ms):** Replaced with 8 KiB `sl_lbuf`, open-addressing hash tables + virtualized `song_list` in `Offline Radio`, pre-folded `sq_idx` + per-album pre-scoring in `Search`, single-pass cached `smart_counts()` + `O(graves · log N)` taste lookup, background `find_worker` cover lookup, and off-thread `fsync()` in `m6_log_sync_worker` (`sloppy.log` + `last-song`).
