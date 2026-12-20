# M6 test results

## 2026-12-12 — frozen candidate (`8263f254`) grouped hardware regression & hosted installer

- **Artifact under test:** `rockbox.m6` SHA-256 `8263f254b65dae7f38d551892a36cbae494c5b0292e727b1ca4fbbdcec882fd1` (SHA-1 `5d4cbb239dbdf39ce1cddcc159ac533e91d6899c`), launcher `m6-gaba-launch` `8095a0ed`, hosted bundle `v1.5.1-m6-candidate` (`PROVENANCE.json`, 42 codecs, 18748 KiB unpacked on `/data`, 0 KiB `/cache`, BTstack excluded by filename and ELF-symbol audit).
- **Device identity:** `FiiO M6`, board `smdk7270`, firmware `1.0.4`, unplugged (`57% Discharging`, `3841 mV`).
- **Sandbox self-test:** `M6_SANDBOX_SELF_TEST_OK pid=1 ppid=0 caps=0 no_new_privs=1 sys=ro proc=ro raw_devices=absent backlight=fds pdeath=SIGKILL` (`exited=1 status=0`).
- **7-codec hardware playback (`pcm_alsa=RUNNING`, `pcm=1842`):** MP3 (`zz-reg-mp3.mp3`), FLAC (`zz-reg-flac.flac`), WAV (`zz-reg-wav.wav`), AAC (`zz-reg-aac.m4a`), Ogg Vorbis (`zz-reg-ogg.ogg`), Opus (`zz-reg-opus.opus`), ALAC (`zz-reg-alac.m4a`) — all 7 decoded live on hardware with advancing `pos` and ALSA `RUNNING`.
- **Transport, volume, metadata, art & screenshot:** `play`, `pause` (`flags=3`), `resume` (`flags=1`), `seek 20000` (`pos=20180`), `next`, `prev`, `voldown` (`vol=66 -> 64`, `vraw=-25 -> -27`), `volup` (`vol=66`), `meta` (`Floor 1-1 Ghetto Libretto`), album art cache (`art: album 0 done`), framebuffer `shot` saved to `/Screenshots/`.
- **DAC idle release & DECON power-down:** `DAC_ACTIVE pcm_alsa=RUNNING` -> after `stop` + 7 s `DAC_IDLE_7S pcm_alsa=closed` (the subsequent `DAC_RESTART` line in the automated runner hit an index-14 off-by-one bug in the runner script; DAC resume after idle shutdown on `8263f254` was previously confirmed in `M6-B3` `ALIVE_AFTER_3X_BLANK=YES`). Screen off: `bl_power=4 dsim_2s=0`; screen on: `bl_power=0 dsim_2s=125`.
- **Wi-Fi broker & BT status:** `WIFI_IP=192.168.1.42`, single `BROKER_LOCK=3120`, `wifi status` ok, `bt status` (`enabled=0 state=0 (Off)`, 0 orphans). Production `start-player.sh` restored cleanly with `M6_PRESENT frames=1 at t=1s`.
- **Hosted installer & host suites:** `tests/run-all-host-tests.sh` passed **25/25** shell suites (including `tests/run-hosted-install-test.sh` fake-ADB + fault-injection + mount-guard + `ROLLED_BACK` recovery + symlink cleanup + provenance checks) + **75/75** Python unittests; CI run `48868902233` (`afa035c2`) green (`cross`, `host`).
- **Autonomous battery endurance soak (`M6-SOAK`, `endurance-20261212.csv`, unplugged on `8263f254`):**
  - **51.3 min continuous playback** across 7-track MP3/FLAC/M4A/OGG sequence (`2026-12-11T20:29:24Z`–`21:20:56Z`, 50 samples):
    - `SC2_PLAY_SCROFF_WIFI_ON` (29.8 min, 30 samples): SOC **56% → 52%** (~8.0 %/h, ~12.4 h est.), mean **−102.4 mA** / median **−82.0 mA** (−389.2 / −312.0 mW), `3835 → 3793 mV`.
    - `SC1_PLAY_SCROFF_WIFI_OFF` (19.6 min, 20 samples): SOC **51% → 49%** (~6.1 %/h, ~16.3 h est.), mean **−96.8 mA** / median **−82.5 mA** (−367.1 / −313.0 mW), `3803 → 3794 mV`.
  - **Stability:** `bl_power=4`, `dsim_delta=0` on all 50 samples, `pcm_state=RUNNING`, `xruns=0`, `temp=25.2 °C` flat, no RSS growth (`22504 → 43672 kB` one-time warm-up in the first 4 samples of SC2, flat after). Both phases ended via intentional `sys_poweroff()` (`M6_DEATH exited=1 status=80`) — SC2 after the playlist finished, SC1 at `t=1236 s` because the playlist was replayed while `sl_poweroff_late()` already saw `dark >= 2×10 min`; Wi-Fi and production player restored cleanly (`192.168.1.42`, 47% SOC at collection, production player later exited on the same power-off rule and the unit is currently idle/off-screen).
- **Real USB ADB hosted installer & rollback verification (`0000048df47627d4`, `FiiO M6`, `smdk7270`, FW `1.0.4`, `m6-hosted-install.sh`):**
  - Real-hardware preflight caught and fixed 3 stock Android 7.0 edge cases: (1) toybox `tar` lacks `gunzip` → switched device staging archive to uncompressed `.tar`; (2) `/data/local/br/usr/bin/sha256sum` is a chroot musl binary failing `ENOENT` outside chroot → `check_device_hash_tool()` now tests actual execution (`sha256sum /dev/null`) and cleanly selects native `sha1sum`; (3) post-update activation now restarts `m6-wifi-broker.sh` alongside `start-player.sh`.
  - Passed end-to-end on real USB ADB: `--mode status`, `--mode update` dry-run (`/data avail=650392 KiB`, `/cache=0 KiB`), `m6-update.sh` dry-run (`ALREADY_INSTALLED`), live `--mode update --apply` (`tx-20261211T215001Z`, 54 s, SHA-1 read-back of 5 core binaries + `M6_SANDBOX_SELF_TEST_OK` + fresh `M6_PRESENT frames=1` + `state=COMMITTED`), live `--mode rollback --apply` (`ROLLBACK_OK`, hash-verified restore, `disabled=no`, Dropbear keys + local `m6-bt-a2dp` untouched), and live re-`update --apply` directly after `ROLLED_BACK` (`tx-20261211T215224Z`).
- **Bluetooth UI scan & forget fixes verified on hardware (`f1ee14bb`, `0000048df47627d4`):**
  - Fixed 4 root causes found during owner UI testing: (1) `m6_bt.c` `PR_SET_PDEATHSIG` previously fired `SIGKILL` when the transient `sl_bt_worker` pthread returned (leaving zombie `m6-bt-a2dp` with 0-byte log); now scoped to main thread (`tid == pid`) + `atexit(m6_bt_stop)` (PID-1 namespace guarantees cleanup on crash); (2) `m6_gaba_launch.c` now bind-mounts real `/dev/scsc_h4_0` inode (`6709`) and adds `bluetooth` (`1002`) supplementary gid (`--self-test` updated & verified); (3) wired real Classic GAP inquiry (`m6_bt_scan_start`/`m6_bt_scan_read`, `SIGUSR2`/`m6-bt-scan.req` → `m6-bt-scan.results` with EIR + remote names, `--idle` mode, removed conflicting boot inquiry in `main-scsc.c`); (4) fixed `SL_BT_JOB_FORGET` preserving stale `sl_bt_found` when snapshot was absent and cleared matching entry from scan results + disarmed auto-reconnect.
  - Verified: `tests/run-m6-bt-test.sh` (including detached worker-thread start, scan with names, and forget cleanup), `utils/m6-hosted/tests/run-launcher-args-test.sh`, live ADB update `tx-20261211T221956Z` (`sandbox self-test OK`, `M6_PRESENT frames=1`), live SCSC inquiry inside player chroot (`scsc h4 open fd 8`, `M6_SCAN_START`, `M6_SCAN_DONE`, `M6_INQUIRY_COMPLETE status=0x00`), and **owner `USER_VERIFIED` live UI Forget + Scan on FiiO M6 (2026-12-12)**.
- **Hosted power-off (`rc=80`), reboot (`rc=81`), and cold-boot autostart verified on hardware (`daed9fe9`, `9ca2248a`, `f1ee14bb`, `0000048df47627d4`):**
  - `utils/m6-hosted/start-player.sh`: added `hosted_handle_exit()` handling `rc=80` (`sync` + `setprop sys.powerctl shutdown` / `/system/bin/reboot -p`), `rc=81` (`sync` + `setprop sys.powerctl reboot` / `/system/bin/reboot`), and restoring `surfaceflinger` on unexpected crash (unless `.install.lock` is held); stops `surfaceflinger` on entry if running.
  - `utils/m6-native/hosted-autostart.sh`: launched via `setsid /system/bin/sh "$BASE/start-player.sh"` (so cold boot also honors `rc=80/81`), replaced fixed `sleep 30` with waiting for `/mnt/media_rw/external_sd` mount + `sleep 2`, and moved `settings put system screen_off_timeout 2147483647` before `stop surfaceflinger` with a 6 s watchdog + `screen_off_timeout.done` cache flag (eliminating a ~90 s `DeadObjectException` hang on Android Home with dead touch).
  - Verified: `utils/m6-native/tests/test_shutdown.py` (13/13 OK), live ADB update (`tx-20261212T083736Z`), live cold `adb reboot` (`GABAGOOL_READY_AT=80s`, `start-player.sh → m6-gaba-launch → rockbox.m6`, `M6_PRESENT frames=1`, `m6-wifi-broker.sh`, `dropbear`, `WIFI_IP=192.168.1.42`, zero `DeadObjectException`), CI `4895322` (`9ca2248a`) green (`cross` + `host`), and **owner `USER_VERIFIED` full power-off, cold boot, and menus/UI working on FiiO M6 (2026-12-12)**.
- **Bluetooth stability & UI 60 FPS smoothness optimization verified on hardware (`c133fdd4`, `m6-bt-a2dp` `9290db8e`, `0000048df47627d4`):**
  - **Bluetooth fixes:** (1) replaced raw 512 B FIFO short-read zero-fill in `a2dp_source_demo.c` with a 128 KiB ALSA-period-matched userspace PCM ring buffer (139 ms preroll > 92.88 ms ALSA period, 371 ms high-water > 279 ms track-start prefill), capped `samples_ready` backlog, immediate next-packet scheduling in `CAN_SEND_MEDIA_PACKET_NOW`, fixed `streaming=0` on stop, and added `M6_BT_STATS` + `M6_BT_DISCONNECTED` logging; (2) enabled `-O2 -mcpu=cortex-a53 -mfpu=neon-fp-armv8` in `utils/m6-btstack/build.sh` (previously `-O0`), raised `MAX_NR_CONTROLLER_ACL_BUFFERS` from `1` to `2` (`btstack_config.h`), and line-buffered stdout/stderr in `main-scsc.c` so `m6_bt.c` sees state transitions immediately; (3) added fixed-point linear resampling (`stream_rate → 44100 Hz`) for 48 kHz tracks + 10 ms writer sleep cap while BT streaming in `pcm-m6.c`, and matched `A2DP Source: Signaling released` / `M6_BT_DISCONNECTED` in `m6_bt.c`.
  - **UI smoothness fixes:** (1) enabled ARM32 NEON (`-O2 -mfpu=neon-fp-armv8`, removed `-mno-unaligned-access`) and LVGL hand-written NEON blenders (`LV_DRAW_SW_ASM_NEON` + `lv_blend_neon.S`); (2) enabled `sl_direct_ok` (`display: drawing in place`) on `FIIO_M6_LINUX`; (3) added zero-copy NEON `m6_display_present_rgb565()` (`vst4.8`) directly from Rockbox FB into ION backbuffer (skipping work when blanked); (4) added thread-safe `m6_touch_poll_now()` + sub-tick `m6_touch_wait_ms()` (`poll()` on `/dev/input/event1`) eliminating 10 ms tick quantization and `yield()` spin; (5) tuned Exynos 7270 `interactive` governor (`hispeed_freq=1014000`, `above_hispeed_delay=0`, `go_hispeed_load=55`, `timer_rate=10000`) in `start-player.sh` while keeping `137 MHz` idle minimum.
  - **Hardware verification:**
    - **Prolonged BT playback soak (4 min, 10,334 A2DP packets across `Floor1.mp3`, `test48k.mp3`, `test44k.mp3`, `zz-soak45.mp3` on speaker `02:00:5E:10:00:42`) + 50-packet Wi-Fi coexistence ping:** 0% Wi-Fi packet loss (`rtt 2.5/19.0/55.2 ms`), 0 BT disconnects, 0 XRUNs.
    - **2-minute lit-screen (`dark=0`) heavy menu navigation during live BT playback (78 continuous transitions across Home, Playlists, Bluetooth, Wi-Fi scans, Back):** **`M6_BT_STATS pkts=3876 ring_ms=255..261 under=0 over=0 stalled=0`**, **0 disconnects**, **0 XRUNs**, **0 navigation `lag:` lines**, and **`M6_PRESENT frames=1300 h<16=161 h16=427 h17=127 h33=4 h50=0 retire_avg=3.47 ms`** (99.4% locked 60 FPS; home boot time `731 ms → 557 ms`, `boot: drawn 30 ms → 17 ms`).
    - **Host & Python suites + GitHub CI:** `tests/run-all-host-tests.sh` **25/25 PASS** (including updated `tests/run-m6-bt-test.sh`) + **76/76** Python unittests OK; GitHub Actions CI run `48960012192` (`bd5859d`) **100% GREEN** (`host` ✓ 8m52s, `cross` ✓ 2m6s).
    - **Local frozen bundles refreshed on `bd5859d` (`c133fdd4`, no GitHub pre-release published per release-only policy):** `dist/hosted/v1.5.1-m6-candidate.tar.gz` (`7fc43b2f8dbb7eb0503a3f5375b386afc46d9be68845d11911c7b59f2b56df26`, `19512 KiB` unpacked, `HOSTED_SHA256SUMS_OK`, BTstack excluded) and `dist/binary/v1.5.1-m6-candidate.tar.gz` (`3f0be0a6d85f1e48dbc1661e9d226c4a50ca95e7923c43af95af64bb5d9a20f0`, `BINARY_SHA256SUMS_OK`).
- **Owner 3.5 mm + Bluetooth confirmation & 1-hour Wi-Fi + playback stability soak (`c133fdd4`, `docs/m6/data/soak-1h-wifi-20261212.csv`):**
  - **Owner `USER_VERIFIED` (2026-12-12):** 3.5 mm headphone output and Bluetooth audio confirmed working on `c133fdd4` / `9290db8e`.
  - **Phase 1 (Wi-Fi broker & link):** `wifi status` (`netsys=1 rc=0 state=1`, single `Broker lock PID: 2909`), `wifi scan` (`ok=1 count=5`), live `wifi off → wifi on` reconnect (`192.168.1.42` restored), 100-packet fast ping (`-i 0.1`): **0% loss**, avg `3.56 ms`, max `17.93 ms`.
  - **Phase 2 (60.1-minute continuous playback + Wi-Fi soak, `SOAK_1H_COMPLETE_60M`, 60/60 samples, `3607 s`):** continuous playback across `Floor1.mp3`, `test48k.mp3`, `test44k.mp3`, `zz-soak45.mp3`, `t.flac` with **600 minute-interval pings (700 total) → 0.00% packet loss (0/60 nonzero)**, mean RTT **`6.02 ms`**, overall max RTT **`22.95 ms`**; **6/6** live Wi-Fi scans and **2/2** live `wifi off → on` reconnect cycles during playback (`3/3` total); `pcm_state=RUNNING` and `player_alive=1` on all 60/60 samples, `threads=4`, `fds=15..18` (end `16`), `RSS=44.0..44.8 MiB` flat post-warmup, `temp=25.2 °C`, `stalls=0`, `0` leftover broker requests, clean production restore (`M6_PRESENT frames=1`).
- **Clean rooted-stock uninstall, install-from-zero, recovery & cold-boot verification (`0000048df47627d4`, `m6-hosted-install.sh`, `dist/hosted/v1.5.1-m6-candidate.tar.gz`):**
  - Real-hardware clean uninstall caught and fixed 2 installer bugs in `utils/m6-hosted/m6-hosted-install.sh`: (1) unmount `$BR_DIR` descendant mounts deepest-first *before* removing `$BASE_DIR` so Dropbear's `/data/local/br/data/local/gabagool` bind-mount is never left as `(deleted)` during `--purge-rootfs`; (2) install BusyBox applet symlinks (`ls`, `cat`, `ps`, `grep`, etc.) when `--with-ssh` is requested. `tests/run-hosted-install-test.sh` **16/16 PASS**.
  - Verified end-to-end on real FiiO M6 (`0000048df47627d4`):
    1. `--mode uninstall --purge-rootfs --apply` → `UNINSTALL_OK purge_rootfs=1` (`/data/local/br`, `/data/local/gabagool`, and GabagoolOS Magisk hooks completely removed; SD card music 7/7 untouched) → cold `adb reboot` into clean rooted stock Android (`CLEAN_STOCK_BOOT_OK`, `surfaceflinger=running`, `NO_GABAGOOL_PIDS`).
    2. Clean `--mode status` (`(none)`) → dry-run → live **`--mode install --with-ssh --apply`** from zero (`had_existing=no`, `tx-20261212T112645Z`, `/data` only `19484 KiB` unpacked, `/cache=0 KiB`, SHA-1 read-back of 5 core binaries, `M6_SANDBOX_SELF_TEST_OK`, fresh `M6_PRESENT frames=1`, `state=COMMITTED`, `INSTALL_OK`).
    3. `--mode recover --apply` → `RECOVER_OK` (staging cleaned, safe `disabled` fallback set).
    4. Cold `adb reboot` into clean-installed GabagoolOS → splash at `50.4 s`, `M6_PRESENT frames=1`, single Wi-Fi broker `2937`, Dropbear SSH `pid=2959` on `192.168.1.42:2222` (`WIFI_SSH_AFTER_CLEAN_INSTALL_OK`, `SSH_BUSYBOX_OK`), owner Dropbear keys + local `m6-bt-a2dp` + `btstack_*.tlv` restored intact.
- **Remaining optional / external items:** owner release policy is release-only (no GitHub pre-releases); `M6-I1` Scenario C (unrooted stock FW `1.0.4` onboarding without user-applied Magisk), `M6-W3` (UI password entry for an unknown AP), and `M6-B1b` (inline ammeter `<10 mA` power ranking) remain `BLOCKED_EXTERNAL`.

1|# M6 test results
2|
3|## 2026-12-09 — wire-level Wi-Fi gates, battery drain, and the release blocker fixes
4|
5|### Wi-Fi release gates (artifact `72b200be`, USB unplugged, power save on)
6|
7|- Packet loss: 3000 pings at 5/s to the gateway, 0 lost; min/avg/max
8|  1.31/21.6/1263 ms. The ~4 s stall pattern stays, so latency is documented as
9|  "acceptable for SSH and downloads, not for low-latency audio".
10|- Download: 100 MB over Wi-Fi in 17 s (46 Mbit/s), SHA-256 on the device matched
11|  the host copy byte for byte. Measured again at CPU max 676 MHz: 19 s, same
12|  file intact — the cap does not break streaming.
13|- Playback with Wi-Fi active: 30+ minutes of the long file, `stream error` 0,
14|  underruns recovered as usual.
15|- SSH: `sshd` listens on 0.0.0.0:2222, so LAN access works on 2222 while the
16|  adb forward stays on 22. Port 22 from the LAN is refused by design.
17|
18|### Battery with USB unplugged
19|
20|- Charging already stops at `Full`/`Trickle` (`chg_on=0`); with USB plugged the
21|  pack sits at 100% and ±7 mA, so drain cannot be measured while charging.
22|- Unplugged: 100% → 85% in 1.15 h, average -195 mA at 4.07 V, i.e. 13.0%/h with
23|  the screen at 70/255 and CPU capped at 676 MHz. That is roughly 7.5 h of
24|  playback on a full pack.
25|- Logger: `/data/battlog.csv`, one row per 30 s.
26|
27|### Blockers closed
28|
29|- Root partition was 86% full and a shadow deploy could not fit. Old copies
30|  (`m6-deploy/prod/new`, `stage`, `m6-rollback-30646`, `rockbox-voltest.m6`,
31|  synthetic images) were removed; the production rollback binary was kept at
32|  `/data/m6-rollback-stable.m6` (`fbc43810…`). Free space 42 → 81 MB.
33|- The shadow drill then exposed a real bug in `utils/m6-native/deploy/deploy.sh`:
34|  the doctor re-execs the script through `CALLER_CWD`, taken from a relative
35|  `$PWD`, so a relative invocation ran the wrong file (`deploy.sh: Permission
36|  denied`) and then reported `DEPLOY_JOURNAL_MISSING` because `stage_from` never
37|  ran in that process. `CALLER_CWD` is now pinned with `pwd -P`.
38|- M6-A1 is closed at the object level: `pcm-m6.o` has `openat` as its only
39|  guard-eligible undefined symbol and no `open`/`app_open`, so the Rockbox
40|  `open()` macro cannot rewrite `/dev/snd/pcmC0D0p`.
41|
42|## 2026-12-09 — A-B NO-GO code disabled, and a second 48-minute soak on the same artifact
43|
44|Artifact `72b200bee15bd4ced9609f0a317379583b79c5216062bb4925b1d48d40ed5e73`.
45|
46|The merge tree still had the decoder-accurate A-B turn compiled in
47|(`AB_REPEAT_ENABLE` is needed by upstream sloppy 1.5 for `REPEAT_AB`), and
48|`playback.c` called `codec_ab_turn()` from `audio_codec_update_elapsed` — the
49|two P0s the review rejected. The call is now gone; `playback.o` has no
50|reference to `codec_ab_turn` (verified with `nm` and `objdump`), A-B loops on
51|playback's position checks, and the enum/UI stay compiled.
52|
53|Soak on that artifact: one 2808 s file, no watcher. The UI reached 2909 s and
54|reported `stopped`; three underruns, each recovered with `streak=1`; `stream
55|error` count was 0; the player stayed alive (`pid 29277`). One earlier launch
56|was refused with `M6_SESSION_BUSY` because a previous candidate still held the
57|session; the run above is the one whose `/proc/<pid>/maps` showed
58|`/m6-newroot/.../rockbox-audiofix.m6` with the matching hash.
59|
60|Wi-Fi on the same boot, playback running, USB SSH aside: `ping -c 300 -i 0.2`
61|to the gateway gave 0% loss, min/avg/max 1.5/27.5/1173.8 ms — no loss, but a
62|1.17 s tail, so the high-latency finding stands and its cause is still open.
63|
64|Audibility was measured, not asserted: the host's USB capture device (Logitech
65|Brio 101, `plughw:2,0`) recorded through the same session, volume at maximum.
66|Playing gave mean -21.6 dB / peak -1.6 dB with 54.8% of the energy between
67|2 and 8 kHz; paused, the same room measured -40.4 dB / -29.2 dB and 23.6% in
68|that band. The signal follows the transport state, so the jack really carries
69|the track on `72b200be`.
70|
71|## 2026-12-09 — release build and a 48-minute single-file soak
72|
73|Artifact `07c39d38a0425cbd693cc1ec9c7598e5a6496f52c578411c922ae65982468591`
74|(built from `000bc4f`, no per-track PCM chatter). Owner confirmed audible music
75|on it before the soak.
76|
77|Soak: one 2808 s file (`zz-soak45.mp3`, twelve concatenated plays of the test
78|track) started through the cmd channel, no watcher, no restarts. The UI reached
79|2903 s and reported `stopped`; the player stayed alive until the launcher
80|timeout. Seven underruns occurred and every one recovered
81|(`underrun rearm … streak=1`), `stream error` count was 0. The stalls behind them
82|are visible in the same log as `lag: … 402 ms pass`, i.e. UI work blocking the
83|writer longer than the 372 ms buffer, not a dead stream.
84|
85|Host suite: `tests/run-all-host-tests.sh` passes locally with `EXIT=0` and no
86|SKIP once `libasan` is layered on the host (previously that one suite could only
87|run in the CI image). CI run `48307257427` is green on `5ee1d4d`; the docs-only
88|push after it is skipped by the new `paths-ignore`.
89|
90|## 2026-12-07 — first device run of the candidate sandbox (`06b37a0`)
91|
92|`DEVICE_VERIFIED` for the sandbox; the verdict check is not working yet.
93|
94|Run: the candidate was a copy of the installed, trusted `rockbox.m6`, so the
95|sandbox was under test and not the player.
96|
97|What the device proved:
98|
99|- the sandbox builds its private `/dev`, chroots and execs;
100|- the player reached the panel: `M6_DISPLAY_READY 480x800 RGB565->RGBA ION=2`,
101|  `M6_GABAGOOL_DECON_PRESENT_ACCEPTED 480x800`, `M6_PRESENT frames=100`;
102|- audio opened: `M6 pcm: mmap ready rate=44100 period=4096`, `dma_start`,
103|  `START queued=12288`, then `source ended`;
104|- the library scan started: `tagcache: scanning '/Music'`;
105|- the card was read-only from inside the chroot: a probe got `EROFS` writing to
106|  `/data/mnt/sd_0`, while the same path statfs'd as `0x4d44` (vfat);
107|- the installed player was untouched: sha256
108|  `926a225d45b2dd12efc05d1b78eb241aed5e2ea8...` before and after;
109|- clean exit: no `rockbox` process left, load 0.11, ADB responsive, lock not
110|  held.
111|
112|Two defects only the device could show, both fixed at `06b37a0`:
113|
114|- `mount(ROOT,ROOT,MS_BIND)` without `MS_REC` shadows every submit, so the card
115|  and the scratch vanished and the player refused to start. A host test could
116|  not have caught this: it needs the mounts to exist.
117|- the supplicant control directory was fatal when absent, and Android has no
118|  `/run`, so no hosted session could start at all.
119|
120|First verdict that matched reality, after one more fix (`fa9150a`):
121|
122|```
123|exit=137 deadline=1 display_ready=1 frames=100 verdict=CANDIDATE_PASS
124|sha 926a225d45b2dd12efc05d1b78eb241aed5e2ea8...
125|```
126|
127|Earlier records said `display_ready=0 frames=0`, and the log scan was not to
128|blame. The player never exits: it opened the PCM, drew and kept playing, so the
129|alarm fired, and the old handler called `_exit(4)` from the signal without
130|writing a record. The records that looked like failures were from earlier runs
131|that died at the card check. The deadline is now an end condition - the handler
132|records that it fired and kills the child - and a pass means the panel came up,
133|a frame went out, and the session ended either by exit 0 or by our own deadline.
134|A player that hangs before drawing still fails.
135|
136|### Synthetic card (`fa9150a` + this commit)
137|
138|`tests/make-synth-card.sh` builds a 32 MB vfat image with seven files of known
139|frequency, duration and rate (mp3 440 Hz, flac 554, wav 659, aac 880, vorbis
140|1046, opus 1318 at 48 kHz, alac 1760) and a `synth.tsv` of what each should be.
141|`--card=DIR` binds it instead of the user's card, under the same vfat check and
142|the same read-only remount, so a test session cannot even read their music.
143|
144|On the device: `mount -o loop,ro` needed `/dev/loop*`, which Magisk does not
145|create (only `/dev/block/loop*`); symlinks into `/dev` (a tmpfs, so they vanish
146|on reboot) were enough. The session then ran with
147|`deadline=1 display_ready=1 frames=1300 verdict=CANDIDATE_PASS`, and the log
148|shows `thread: codec created`, `pcm: dma_start`, `pcm: START queued=12288` and
149|`pcm: source ended` - one track decoded and played to its end.
150|
151|
152|### Per-format playback: not verifiable this way (`547c9de` + this)
153|
154|Seven single-format images exist and every session reaches the PCM. The next
155|question was whether the file is really played, and the answer is no - not in
156|this environment, and the earlier wording in this file ("played a source to its
157|end") was wrong.
158|
159|`source ended` is not tied to the track at all. Files of 12, 16 and 20 seconds,
160|and a 200 KB block of random bytes named `.mp3`, all report it at about 3.6 s
161|(36, 36, 37, 49 tenths). The log shows why: `START queued=12288` is about 70 ms
162|of 44.1 kHz stereo, the buffer drains and the source reports its end. The
163|session drew frames and produced no audio stream.
164|
165|Sending `toggle` through the command file does start a second stream
166|(`START queued` count goes to 2), but the second `source ended` then arrives at
167|36.4 s for the 12 s file and 36.6 s for the 32 s one - again a constant, not the
168|file's length. So neither the counters, the timing, nor the PCM rate separate
169|one format from another: every run resamples to 44100 and the rate field says
170|44100 for all of them.
171|
172|Status: `NOT_TESTED` for playback and decoding, and the reason is recorded here
173|so the same three measurements are not repeated.
174|
175|Two more hypotheses, both tested and both wrong:
176|
177|- *The tagcache rebuild interrupts audio.* A second session reusing the first
178|  one's scratch (`--keep`, database already built, `tagcache: scanning` count 0
179|  against 2) still reports `source ended` at 3.6 s. Nothing to do with the scan.
180|- *`shot` gives a screen to drive the UI by.* No `screenshot saved` line appears
181|  at all, and no png lands in the scratch: the destination is the card, which
182|  is read-only here.
183|
184|And the size tells the real story: `START queued` is 1024 bytes, about 6 ms of
185|44.1 kHz stereo, not the 12288 seen earlier. The audio engine is not running -
186|no track is decoded at all in this session - and `source ended` is simply the
187|token buffer draining. Every `M6 pcm:` line proves the PCM path was opened, and
188|nothing more.
189|
190|So playback, decoding, per-format verification, the soak and the UI harness are
191|all behind one thing: the player will not start a stream without a real UI
192|action, and the sandbox cannot observe the UI it would have to act on.
193|
194|One more probe, and it closes the line of enquiry rather than opening it. The
195|player child during a session (`M6_SANDBOX_CHILD`; a cmdline match finds the
196|launcher instead, which has the player path in its arguments):
197|
198|```
199|t2-flac child=8199  maps=25 threads=4 VmRSS 10592 kB  codecs mapped: none
200|t1-mp3  child=8255  maps=25 threads=4 VmRSS 10432 kB  codecs mapped: none
201|```
202|
203|A UI-only session, identical for two different formats, with no codec in memory
204|and no difference in RSS that a loaded codec would explain. (Weak on its own:
205|Rockbox reads a codec into a buffer rather than mapping it, so absence from
206|`maps` would not prove much - but nothing else grew either.)
207|
208|The one thing that would have named the format is now in the port: `abs_tick()`
209|logs `track: <path>` on every change, from the UI thread, because
210|`audio_current_track()` takes `id3_mutex` and calling it from the PCM path would
211|invert the locks. Built into `m6-arm-active` (11,422,920 bytes, sha256
212|`ea41e37fcf78f501…`). In a session it logs **nothing**, and that is the finding:
213|`path` never leaves empty, so no track is ever loaded.
214|
215|Taps do not help either. Eight real touch events down the left column of the
216|480x800 panel (y = 120..540, x = 240) through the same path a finger takes, and
217|no track appeared. The session is a browser with no selection, and nothing in the
218|command interface can make one.
219|
220|Stop-condition, recorded so it is not re-litigated: **the sandbox is a UI
221|session.** Verifying playback, per-format decode, the soak and input latency
222|there is not a matter of more probing - it needs the simulator's host decoders,
223|or a tap-driven session that can see what it taps. Until one of those exists,
224|those statuses are `NOT_TESTED` and no amount of additional device work will
225|change that.
226| What the device does prove is
227|the sandbox: panel, frames, codecs installed, card read-only, scratch-backed
228|database, no residue.
229|
230|Also learned: `next` and `toggle` through the command file do work (the file is
231|read and truncated), but against a stopped player they only move the selection,
232|so driving a playthrough that way needs a state machine the player does not
233|expose - and one file per card, which was the fallback, turned out not to prove
234|playback either (see above).
235|
236|## 2026-12-07 — candidate launcher and soak monitor, after review (`c2e977d`)
237|
238|`HOST_VERIFIED`. No device run: the review that shaped this found P0 defects, so
239|per its own conclusion nothing is launched on the M6 until a second review.
240|
241|Launcher (`utils/m6-hosted/m6_gaba_launch.c`), eight confirmed defects fixed:
242|the lock was taken in the child and read in the parent, so it was never released
243|and every record named the artifact `-`; the scratch was mounted over
244|`/usr/data/tmp` while `HOME` is `/usr/data`, so settings, caches and the library
245|database went to the user's directory; read-only depended on a flag; a bare
246|mkdir could not tell a dead owner from a live one; `sha256_file()`'s result was
247|ignored; exit 0 alone was a pass; and nothing stopped a candidate running beside
248|the installed player.
249|
250|Second review round replaced the mkdir lock with `flock(2)` — the rename
251|protocol could be stolen by two launchers that both read a stale owner — and
252|closed a retained-log path, unanchored marker matching, a hash/exec gap, a
253|silent record-write failure, and an env override that moved the lock aside.
254|
255|Soak monitor: the progress column held the sample counter. Progress now comes
256|from the kernel's PCM `tstamp` and the player's `M6_PRESENT` frame count, the
257|run is pinned to `boot_id` + `starttime` + `/proc/<pid>/exe`, only newly
258|appended bytes are scanned for faults, and rotation truncates through the same
259|inode so the writer's fd stays valid.
260|
261|Tests: `tests/run-all-host-tests.sh` runs six suites plus the unittest tree.
262|`--lock-check` and `--verdict-check` drive the real `lock_take()` and
263|`candidate_verdict()`; `tests/run-soak-monitor-test.sh` drives advancing,
264|frozen, stale-XRUN, swapped-pid and no-PCM cases with a fake player.
265|
266|A second review returned **NO-GO** for the first device run. Rechecked each
267|item; all but two held, and those were fixed at `746df32`:
268|
269|- **the persistent root was writable.** Dropping capabilities removes
270|  `CAP_DAC_OVERRIDE`, but the player is still uid 0 and
271|  `/data/local/br/opt/gabagool/rockbox.m6` is `-rwxr-xr-x root root` — writing
272|  it is ordinary ownership, not a capability. Candidate mode now binds the root
273|  onto itself and remounts it read-only; the scratch, card, `/sys` and `/proc`
274|  are separate mounts.
275|- **the verdict log was inside the sandbox.** It lived in the scratch, which is
276|  chrooted to `/usr/data`, so the candidate could unlink it or replace it with
277|  a symlink or a FIFO before the supervisor re-read the path: a false pass, a
278|  follow out of the sandbox, or a supervisor blocked for ever. It now lives
279|  beside the record under `/data`, unreachable after chroot.
280|- nothing closed inherited descriptors before exec; no deadline (now
281|  `--timeout`, default 120 s, `SIGALRM` kills the child and exits 4);
282|  `--keep` accepted a symlink as the scratch; `sha256_file()` ignored
283|  `ferror()`.
284|
285|Left open, with reasons:
286|
287|- a hash taken before and after cannot see an artifact swapped and restored in
288|  between.
289|- a player that lied on stderr would pass. Only a screenshot can settle that,
290|  which is what the device run is for.
291|
292|## 2026-12-07 — the device is measurable again (`76ac9ac`)
293|
294|`DEVICE_VERIFIED` for device state; the lock itself is `HOST_VERIFIED` plus
295|checked live on the device.
296|
297|| | before | after |
298||---|---|---|
299|| load average (1 min) | 278 | 0.63 |
300|| procs_running | 39 | 2 |
301|| threads | 1246 | 184 |
302|| watchdog copies | 437 | 1 (PID 1178) |
303|
304|The respawner was PID 2126, the `service.d` loop running since boot — not the
305|file. Renaming the file left it alive and respawning. Killing 2126 and its 332
306|children cleared the device in about three minutes without a reboot.
307|
308|The repo now holds the watchdog itself with a lock taken before the poll loop.
309|On the device: holder PID 1178 owns the lock, a second copy exits 0 without
310|reaching the loop. `tests/run-adb-watchdog-lock-test.sh` drives the real file —
311|live holder refused, dead holder taken over — 8 checks.
312|
313|`adb_watchdog.sh` is restored in `/data/adb/service.d/`; `init.svc.adbd` running
314|and 5555 listening, so ADB over network survives a reboot.
315|
316|## 2026-12-07 — one runner, and skip is not a pass (`d0fcb3a`)
317|
318|`HOST_VERIFIED`, Linux host.
319|
320|`tests/run-art-suites.sh` runs all fourteen art/Ogg/FLAC/launcher/gate suites
321|and keeps three outcomes apart. Before this, the three suites that need ffmpeg
322|or the sanitizer runtime exited 0 when they skipped, so a host without ffmpeg
323|reported a clean pass for work that had not run. They exit 77 now; the runner
324|counts SKIP separately and exits 77 itself if anything was skipped.
325|
326|Current host: 14 passed, 0 failed, 0 skipped.
327|
328|## 2026-12-07 — stb_image on damaged headers (`d93b898`)
329|
330|`HOST_VERIFIED`, Linux host, needs ffmpeg.
331|
332|`sloppy_art.c` probes with `stbi_info_from_memory()` before allocating at three
333|sites (258, 294, 363). `run-stb-corrupt-test.sh` feeds it every truncation
334|length of a real JPEG and PNG plus all eight single-bit flips in each of the
335|first 64 bytes: 1774 probes under ASan and UBSan, no report.
336|
337|Finding: twelve damaged JPEG headers report an absurd width — 524468x120 from
338|381 bytes. The `w*h <= 4000000` guard in `sloppy_art.c` rejects them, so no
339|allocation follows. `need_kb` is computed before the guard, so I checked the
340|arithmetic: the worst 16-bit case, 65535x65535, is 37 MB, inside int32.
341|
342|Not covered: the guard itself is asserted by inspection here, not by running
343|`sloppy_art.c` (needs LVGL), and PNG truncation reached the parser but produced
344|no header stb accepted.
345|
346|## 2026-12-07 — real FLAC with a real JPEG (`327fa58`)
347|
348|`HOST_VERIFIED`, Linux host, needs ffmpeg.
349|
350|`run-flac-picture-real-test.sh` generates a FLAC, attaches a 765-byte JPEG from
351|a 300x300 frame via ffmpeg's `attached_pic`, walks the metadata block headers
352|the way `metadata.c` does, and hands the PICTURE block to the real
353|`parse_flac_album_art()`.
354|
355|Checks: the block is accepted, the type is JPEG, the declared image length
356|equals the bytes present after the start offset, and `FF D8` sits at that
357|offset.
358|
359|RED: `*picframe_pos = pos - 3` -> `FAIL: block declares 0 image bytes, 768
360|present`. GREEN: `ok: 765 image bytes at 42, JPEG SOI`.
361|
362|## 2026-12-07 — late thumbnail dropped (`a1e422a`)
363|
364|`SOURCE_VERIFIED`; no test, no device run.
365|
366|The review's other open point: `sc_attach()` appends its image without checking
367|what the box already holds, so a thumbnail finishing after the full-size picture
368|painted over it. `sc_poll()` now drops a finished job whose box already has an
369|image.
370|
371|The test for this would be `art_scaled_test.c` (both completion orders, sync
372|fallback, failed decode, box deletion, slot exhaustion, under ASan and TSan,
373|which the review asked for). It cannot run here: it needs
374|`../build-support/compile-sloppy.log`, absent in this tree, and fails the same
375|way on unmodified HEAD. Rebuilding that dependency is the next task on the art
376|side.
377|
378|## 2026-12-07 — continuation-flag check abandoned, with the reason
379|
380|Attempted after review, then reverted; the tree is back at `f1ca2e8`.
381|
382|The proposed check ("a page may only claim to continue an open packet") cannot
383|fire in this reader:
384|
385|- `ogg_file_read()` reads a page header only inside
386|  `if (packet_remaining <= 0) { if (packet_ended) break; ... }`.
387|- While a packet spans pages, `packet_remaining > 0`, so no header is read and
388|  no flag can be inspected.
389|- Once a packet has ended, the reader breaks out, so the next page's flag is
390|  never reached either.
391|
392|The fixture itself built and behaved (page A: flags 0x02, last lace 255; page B:
393|flags 0x01), but both the honest and the lying file produced the same 568 bytes,
394|because the second page is not read on that path at all.
395|
396|Three attempts were spent here before the reason was found by reading the call
397|sequence rather than by trying more variants. Recorded so it is not retried.
398|
399|## 2026-12-07 — Ogg page version (`fc70010`)
400|
401|`HOST_VERIFIED`, Linux host.
402|
403|`run-ogg-version-test.sh` builds two 63-byte pages that differ in one byte (the
404|structure version, offset 4) and drives the real `file_read_page_header()`:
405|
406|- version 0 -> accepted
407|- version 1 -> refused
408|
409|RED on the old code: both were accepted. GREEN now.
410|
411|All other Ogg tests still pass: `run-vorbis-cross-page-test.sh`,
412|`run-ogg-picture-consumer-test.sh`, `run-base64-test.sh`,
413|`run-flac-picture-test.sh`.
414|
415|M6 build: `rockbox.m6` `88aa0c49950b276f…`.
416|
417|## 2026-12-07 — ASan/UBSan on the FLAC picture parser (`ac2f0b5`)
418|
419|`HOST_VERIFIED`, Linux host.
420|
421|`run-art-asan-test.sh` compiles `flac_picture_test.c` with
422|`-fsanitize=address,undefined` plus `san_link_dir()` (the runtime lives in
423|`/tmp/asanlib` because this host's `/usr` is read-only) and runs it with
424|`detect_leaks=1`.
425|
426|Result: clean, no report. The test makes nine `parse_flac_album_art()` calls on
427|real fixtures, so it is not a green run over an empty case.
428|
429|Attempted first and abandoned: wrapping the existing runner scripts with
430|`CC="gcc -fsanitize=..." LDFLAGS=...`. They build their own command lines and
431|never read `LDFLAGS`, so the link failed and the run proved nothing.
432|
433|Not done: the same pass on the Ogg/Vorbis path, and on `sloppy_art.c`'s own
434|worker code (it needs LVGL stubs).
435|
436|## 2026-12-07 — attach ordering (`23a0215`)
437|
438|`SOURCE_VERIFIED`; no device run (M6 at load 212, P0-0).
439|
440|Review of `0ae241c` found two faults, both confirmed by reading the code:
441|
442|- `sl_art_apply_scaled_async()` returns "queued", but `album_big_cover()`
443|  deleted the note under the box immediately. A job that then failed left the
444|  box blank.
445|- a slow job let `album_big_poll()` draw the full-size picture without removing
446|  the thumbnail, so the two stacked.
447|
448|Fixed where the picture lands: `sc_poll()` clears non-image children at attach,
449|and `album_big_poll()` deletes the thumbnail it replaces. `sc_poll()` is shared,
450|so every async caller gets the same guarantee.
451|
452|Not covered: no test exercises the attach ordering — `art_scaled_test.c` would
453|be the place, and it cannot run here (needs `../build-support/compile-sloppy.log`).
454|That is the open gap for this change.
455|
456|## 2026-12-07 — big cover off the UI thread (`0ae241c`)
457|
458|`SOURCE_VERIFIED` on the device path, `HOST_VERIFIED` for the pieces that can
459|run here. No device measurement: the M6 is at load 238 (P0-0).
460|
461|- `album_big_cover()` now calls `sl_art_apply_scaled_async()`. That function was
462|  already in use by the live tiles and tested by `art_scaled_test.c`; it falls
463|  back to `sl_art_apply_scaled()` when all slots are busy, so the old behaviour
464|  is the fallback.
465|- Host timing of the scale alone (`scale565`, 240->480 box filter): 1.72 ms.
466|  The card read of 96 KB is the larger cost and is what moved off the thread.
467|- `run-art-scaled-test.sh` cannot run here: it wants
468|  `../build-support/compile-sloppy.log`, which this tree does not have. It fails
469|  the same way on unmodified HEAD, so it is an infrastructure gap, not a
470|  regression.
471|
472|M6 build: `rockbox.m6` `d8ba47ef1a0ec0d0…`.
473|
474|## 2026-12-07 — picture worker reuse (`e952138`)
475|
476|`HOST_VERIFIED`, Linux host (glibc), no device run.
477|
478|`run-pic-reuse-test.sh` extracts the real `sl_pic_start()`/`sl_pic_poll()` from
479|`sloppy_art.c` and drives the "worker finished, never polled" path.
480|
481|- Old code, 1500 unpolled starts: RSS 2732 -> 21164 kB, `Threads` stays 1.
482|- Fixed code, same run: RSS 2668 -> 2668 kB.
483|- The `Threads` count does not move either way: glibc reuses the slot, so the
484|  leak is invisible to a thread count and needs the RSS check. 40 iterations
485|  also showed nothing — the loop has to be long.
486|- Also verified: a 2x2 PNG (CRCs checked) decodes through the honest
487|  start/poll path, 3 times, returning 1 each time.
488|
489|M6 build: `rockbox.m6` `ade72e73c5e5529f…`.
490|
491|## 2026-12-07 — cover sizing (`f7c3183`)
492|
493|`HOST_VERIFIED`, Linux host, no device run.
494|
495|- `run-art-alloc-test.sh` takes `stb_fit565()` out of `sloppy_art.c` and drives
496|  it directly. Requests: 1x1 -> 2 B, 240x240 -> 115200 B, 4000x3000 -> 86400 B,
497|  30000x30000 -> 115200 B, 16666x240 -> 1440 B, 240x16666 -> 1440 B,
498|  4000x1 -> 480 B. All within `fit*fit*2`. A refused allocation returns NULL
499|  with the caller's `out_w`/`out_h` untouched. A 10x6 image is not upscaled.
500|- The 16666x240 case is the defect: before the fix it requested 7.6 MB, since
501|  only the short side was capped.
502|- M6 build: `rockbox.m6` `879ecd649d56d2f8…`. One pre-existing `stb_image.h`
503|  `-Wunused-function` warning, unrelated to this change.
504|
505|## 2026-12-07 — host checkpoint at `4f8ae1b`
506|
507|All green, Linux host, gcc/shell only, no device run:
508|
509|- `utils/m6-native/tests` — 75 tests OK.
510|- `apps/sloppy/tests`: base64, flac-picture, flac-meta, vorbis-cross-page,
511|  library, ogg-picture-consumer — all pass.
512|- `tests/run-adb-watchdog-guard-test.sh` — the keep-alive guard counts 0/1/32
513|  watchdogs correctly by cmdline, ignores its own line, and a `ps` line naming
514|  only `/system/bin/sh` does not match (the trap that hid the leak).
515|- `tests/run-m6-gate-test.sh` — nine branches: admits a clean device; refuses
516|  changed boot_id, autostart not disabled, PCM busy, load 250, load 8.99,
517|  broken ps, unreadable fds, player already running.
518|
519|M6 build unchanged since `708cd4a1…` (`vorbis.c` untouched by today's later work).
520|
521|## 2026-12-07 — device unusable, so no device measurements
522|
523|`BLOCKED_EXTERNAL`. The M6 is on ADB (`init.svc.bootanim=stopped`, boot_id
524|`c74cdeeb-…`, unchanged all session) but not usable for testing:
525|
526|- load average 210-248, `/proc/stat` ~100 % system time with idle flat;
527|- 415 orphaned `/system/bin/sh` processes from a self-matching keep-alive guard
528|  (see BLOCKED_TASKS P0-0);
529|- `/proc` walks and `su`-forked commands take minutes; `m6-gaba-gate.sh` did not
530|  finish in 180 s.
531|
532|No playback, UI, latency, memory or power numbers were taken on the device in
533|this state, and none are reported. Host tests are unaffected.
534|
535|## 2026-12-07 — Ogg cover length and offset (`244827f`)
536|
537|`HOST_VERIFIED`, Linux host, gcc, no device run.
538|
539|- `apps/sloppy/tests/run-vorbis-cross-page-test.sh` — **passes**, with three RED
540|  checks that each fail the test when the corresponding part of the old code is
541|  put back:
542|  - RED 1 `len > file.packet_remaining`: zero tags (the pre-`9fb871a` guard).
543|  - RED 2 the page-local loop exit: `TITLE` read, `ARTIST` dropped.
544|  - RED 3 no picture-size check: a block claiming 32 bytes it does not carry is
545|    announced as a cover (`has_embedded_albumart == true`).
546|- The green run reads a real encoder's stream whose comment packet is spread
547|  over pages, with a real JPEG in a FLAC picture block. Cover announced at
548|  `albumart.pos 239`, `size 740`; decoding from that offset yields the JPEG
549|  signature (`ff d8 ff`) at +0. The fixture's cover is trimmed so its block
550|  starts two bytes into a base64 group, which is the mid-group case that the
551|  earlier `SOURCE_VERIFIED` P1-3 claim called a defect. It is not one for the
552|  shipped consumer; the end-to-end check is what proved that.
553|- A 48 KiB cover is announced (`albumart pos 279 size 64028`). An earlier
554|  attempt at this fix refused it, which the independent review caught and a
555|  direct run confirmed: the old code displayed it, the attempt did not. Not
556|  shipped.
557|- The same run with a file whose picture declares 32 bytes more than it has:
558|  no cover (`art 0`).
559|- `run-base64-test.sh`, `run-flac-picture-test.sh`, `run-flac-meta-test.sh`,
560|  `run-library-tests.sh`, `run-art-retry-test.sh` — all pass after the change.
561|- `run-ogg-picture-consumer-test.sh` — the consumer's own `stb_ogg_picture()`
562|  and `stb_b64*()`, extracted from `sloppy_art.c` at run time, decode the
563|  `(pos, size)` span for pictures starting at all three residues mod 3
564|  (38/39/40 bytes into the block, via picture descriptions of 0/1/2).  Each
565|  decodes to bytes identical to the JPEG on disk.
566|- A missing fixture now fails the suite instead of silently skipping its case.
567|- M6 target build (`fiiom6linux`, `m6-arm-active`): `rockbox.m6`
568|  `708cd4a143533bdf…`, `CC lib/rbcodec/metadata/vorbis.c` with no warning. Not
569|  installed on the device.
570|
571|**Independent review (chatgpt-use), four rounds.** Round 1 caught a P1 the
572|first attempt introduced: refusing covers larger than `id3->path`, when
573|`sloppy_art.c` reads the picture from the file by offset and every ordinary
574|embedded cover would have been lost. Round 2 found the size had been re-quoted
575|in base64 letters while `stb_start()` reads physical bytes; round 3 found the
576|length still measured against the comment *including* the tag name, and that
577|the residue fixtures never varied the residue. All corrected. Final verdict:
578|approve for device testing, no P0/P1 left in the hunk. The reviewer did not
579|execute the tests.
580|
581|Not covered: the device. `id3->path` is 1024 bytes on the M6 and 512 on the R1,
582|so the same code has a tighter cover limit there; nothing was run on either.
583|
584|## 2026-12-06 current p28 readback and one-shot handoff (`d7ddd9d`)
585|
586|- `VERIFIED` Read-only dump of mmcblk0p28: 5,242,880 bytes, SHA-256 `9d99f92273bd02e5a09c1748398dbc05889469a02e71860daa3d9d9e0f63123a`. Parsed uImage/gzip/newc has selector `/init` (28,112 bytes, SHA-256 `69b1991e99f150f91f68f4e9396585b5083af2059cb71ccb72f32438dd267ce0`), byte-identical to `/m6-init-selector` in Android. No partition writes.
587|- `VERIFIED` On disk: one-shot marker root:root 0644/17 bytes and ignored default marker root:root 0644/23 bytes. Source `m6-init-gabagool-default.c:123–135` requires 0600 at the second check. One-shot marker chmod 0600 and guard restore to saved 210 s script were read back before reboot. New Linux boot `6931fa88-6dd6-4a8e-b9f3-100bcb547fd0` accepted the flag and reached SSH via ADB forward; marker consumed, watchdog rebooted after ~180 s to Android boot `ad295bf3-116c-4b92-abed-8d6e41d63a60`, `sys.boot_completed=1`. Default marker remains 0644; one-shot flag absent after return.
588|- `BLOCKED` Gate under Linux logged `held: no matching committed triple` to uptime 183 s. `/data/m6-deploy/prod` absent; no player launched, so neither the new first-frame marker nor playback was tested on this run. No fake terminal state was written.
589|- `VERIFIED` Exact target BusyBox `grep -E '^[0-9a-f]{64}  rockbox.m6$'` matched a 64-digit probe (rc 0). This does **not** prove the gate's missing manifest or playback works.
590|- `VERIFIED` Full host suite after the checkpoint: **74/74 pass** in 46.254 s (`python3 -m unittest discover -s utils/m6-native/tests -p 'test_*.py'`); `sh -n` for boot guard and `git diff --check` also pass. A prior invocation was interrupted by its 180 s command timeout and is not evidence of failure. The pre-existing dirty `apps/sloppy/sloppy.c` was left untouched.
591|- `VERIFIED` (host sandbox, not physical device) chatgpt-use found that `supervise()` could accept an injected request in production despite CLI `accept` refusal. A sandbox test first failed with `DEPLOY_ACCEPTED`; after gating the watcher on `TOPMODE != prod`, the same test passed and the full suite passed **75/75** in 51.165 s; `sh -n` and `git diff --check` passed. Production deploy and player startup remain **BLOCKED**.
592|- `VERIFIED` (host sandbox only) `BootGuardTest` showed an empty `/run/m6-boot-accepted` falsely retained the default marker before the guard fix; exact-value-only guard passed after the fix, including corrupt content and both legitimate marker locations. Full suite **76/76** in 49.001 s; `sh -n` and `git diff --check` pass. The guard is **not device-installed**; no on-device acceptance claim.
593|- `VERIFIED` (host sandbox only) The guard now accepts only when the **current** `boot_id` matches `/.m6-gabagool-ready`, closing the stale-marker P1. New tests: current boot keeps default; old `/etc`+`/run` markers without a matching ready file and a previous-boot ready both disable it; empty/corrupt/missing ready disables it. Full suite **75/75** in 49.195 s; `sh -n`, `git diff --check` pass. Still **NOT_TESTED** on device; `rm`-failure handling unchanged.
594|
595|
596|Historical entries below describe the state **at the time of that test**; their "currently installed" labels are not the live state. See [PROGRESS.md](PROGRESS.md) for current hashes and GO/NO-GO.
597|
598|## 2026-12-06 independent gate review and isolated M6 rerun (`0488295`)
599|
600|- `FAILED` preimage `2a0e930`: chatgpt-use `m6-brain-gate-review-2a0e930-20261206` identified false permanent hold on normal gate sleep, unsynchronized single-file supervisor restore, and loss of `/run` transaction state after reboot. The previously stated LKG auto-update after 60 s was not implemented.
601|- `VERIFIED` candidate `0488295`: actual brain/gate scripts under an isolated test root passed 53/53 host tests (four new behavioral checks). Real `flock` contention for >10 gate retries, unfinished session for >10 retries, restoration to `RESTORED`, four genuine rapid supervisor/gate exits and a failed crash-budget write behaved as expected; no production triple files changed.
602|- `VERIFIED` physical M6 `/run/m6-gate-drill` copy: after SHA-matched script staging, path rewrites were checked to stay inside the drill directory. BusyBox yielded `DRILL_BUSY_HELD`, then `DRILL_UNFINISHED_HELD`, then `DRILL_RELEASED_AND_STARTED` with zero recorded crashes. The first trial was invalid because the test's lock fd was inherited by the background gate; it was corrected with `9>&-` before the successful trial. Device boot ID unchanged; no production process or file was touched. `sh -n` and `git diff --check` passed.
603|- `BLOCKED` production safety: installed `/etc` brain/gate hashes remain `ae8af513…`/`0f6a8f7f…` (not the fixed scripts); `/run/m6-session/prod` is tmpfs, and the deployer cannot take exclusive DEPLOY before requesting STOP while the gate owns shared DEPLOY. Neither production triple deployment nor reboot/poweroff is GO. Review of `0488295` is pending.
604|
605|## 2026-12-06 boot stub, gate and inittab installed (b0f33f1)
606|
607|- `VERIFIED` (device) topology corrected: the running handoff root is `/` on
608|  `/dev/mmcblk0p43` (live `/etc/inittab` has 10 lines; `::respawn:/etc/m6-brain.sh`);
609|  `/data/local/br` is a leftover bind of the blob strip and holds only an old
610|  inittab copy. `/m6-cache/compasos/root` exists but is not the live root. The
611|  earlier `df` data (290 MB root) that suggested near-full came from a different
612|  view; `du -skx /` on the live root is ~126 MB.
613|- `VERIFIED` (device) 1,298 stale `/.m6-gabagool-native-*.log` files from
614|  Dec 5 removed (5 MB); the two newest kept.
615|- `VERIFIED` (device) bootstrap installed atomically (stage → `sha256sum`
616|  check → `mv`, 512 KB free-space probe passed): `/etc/m6-brain.sh`
617|  `ae8af513…`, `/etc/m6-player-gate.sh` `0f6a8f7f…`, `/etc/inittab`
618|  `6dceb90c…`, plus `/etc/m6-gabagool.sh.lkg` `06ed6338…`. Backup of the
619|  previous supervisor and inittab in `/data/m6-bootstrap-backup-1796549538/`.
620|- `NOT_TESTED` the new boot path in a real boot: it only takes effect on the
621|  next boot, and a real power cycle is not yet authorised.
622|- `FAILED` (superseded): early sandbox checks exercised an old brain that restored only the supervisor from `.lkg` and incorrectly held on normal gate respawns. The review of `2a0e930` found both behaviors unsafe; see the new candidate/drill section above.
623|
624|## 2026-12-06 deploy protocol v2 + space reclamation (7d3b8af)
625|
626|- `VERIFIED` (host) 49/49 `unittest discover` pass, two consecutive runs, after
627|  the fail-closed protocol rewrite (global DEPLOY/EXEC locks, terminal states,
628|  hold-preserving failures, single production session dir).
629|- `VERIFIED` (device, temporary copy in `/run`) gate hold semantics: unfinished
630|  `INSTALLING`/`ARMED` session → gate alive but EXEC released (so `recover` can
631|  run); `RESTORED` → supervisor starts and a deployer cannot take DEPLOY or EXEC;
632|  after the player exits both locks are free.
633|- `VERIFIED` (device) shadow drill on the microSD still passes end to end
634|  (`DEPLOY_INSTALLED → DEPLOY_TIMEOUT → DEPLOY_RESTORED`), production triple
635|  unchanged (`cb0bb3c9…`, `e661581d…`, `06ed6338…`), player PID 15393.
636|- `VERIFIED` (device) space reclamation moved 5 player backups (57 MB) and two
637|  BT experiment dirs to `/run/m6-sd/m6-backups/2026-12-06/` with per-file digest
638|  readback; `/data/local/br/opt/gabagool` dropped from 78 MB to 11 MB. The live
639|  player digest was unchanged before and after. `df` is unusable for the root
640|  filesystem here (`df /m6-cache` errors, `/` reports empty), so free space must
641|  be judged by `du` and by real writes.
642|- `BLOCKED` initial production triple deployment: the bootstrap gate is installed, but its old logic must be replaced, persistent session state and a safe stop-before-lock protocol must be verified before invoking production `deploy.sh`.
643|
644|## 2026-12-06 baseline (native prepared unit)
645|
646|- `VERIFIED` read-only identity: USB serial `0000048df47627d4`, kernel `3.18.14-user-g70eb6b8-dirty`, native Linux and BusyBox PID 1; ADB transport works but `/system/bin/sh` is denied; SSH through verified USB forward tcp:32222→tcp:2222 works. Boot ID `bd67f010-4a1d-4811-a45d-2e9340135a83`, uptime >35,858 s at collection. No raw partition writes.
647|- `VERIFIED` installed player SHA-256 `cb0bb3c94d30909f83fa16fe89f19452382c8738c6b68915a9a5e96aa878e231`; root supervisor SHA-256 `06ed6338a2666d0be8eb815f4f664d710e467273ec4856b8a8d80e74ecbb1c1e`; launcher SHA-256 `e661581dd15cdae60ef015b47c32fb9f2fb4740ae5fbe5e60f7709719ee1af62`. These are device-installed preimages, not newly built candidates.
648|- `FAILED` requested shutdown: `sloppy.log` last line `power: off, the card let go`; launcher last line `M6_DISPLAY_CLOSED frames=1394 retired=1394 failed=0`; PID 27823 remained running ~4 h afterward, panel dark (`bl_power=4`), PCM `SETUP`, CPU 99.8% of one core over 12.15s. See [performance](PERFORMANCE.md) and [known issues](KNOWN_ISSUES.md).
649|- `VERIFIED` security boundary: PID 27823 UID 0, GID 1023, CapEff/CapBnd 0, PID namespace differs from global PID 1. The supervisor and launcher are root-owned; the SD is a vfat RW mount `/run/m6-sd` owned uid/gid 1023.
650|- `NOT_TESTED` today: fresh physical playback, shutdown/reboot after patch, cold start, Wi-Fi, BT, UI p50/p95/p99, current draw, leak stress and 24-hour playback. Previous owner-confirmed headphone MP3 playback (2026-12-05) is historical evidence only; it does not certify all formats/routes.
651|
652|## 2026-12-06 P0 shutdown candidate (guarded hardware presentation; shutdown NOT_TESTED)
653|
654|- Minimal M6-only code: `system-fiio-m6.c` exits 80/81 instead of invoking BusyBox power applets in the capless namespace; existing launcher propagates the exit code; root `m6-gabagool.sh` records a latch, syncs, checks ordinary SD unmount, preserves same-boot ready markers for the boot guards, and asks the global init to shut down/reboot. On cleanup/backend error it sleeps instead of re-entering BusyBox `::respawn`. No change to launcher, p28, kernel, bootloader, or user data.
655|- `VERIFIED` eight host tests of the **actual shell branch** using mocked `sync`, `umount`, `poweroff`, `reboot` and `sleep`: success 80/81, nonrequests 0/1/127/137/139/255, failed unmount and failed backend; latch blocks a simulated respawn; matching M6 `_exit` codes; exit 80/81 before or exactly at the first-frame timeout; and a real dummy child still alive at timeout is terminated/reaped before the supervisor can exit. Both timeout tests failed before their respective fixes and passed afterward. `sh -n` and `git diff --check` passed. Tests mock the privileged backend, not the device PMIC.
656|- `VERIFIED` clean isolated ARM32 musl build from `port-active` in `m6-arm-active` (not the dirty `port-pinned` tree); ELF 32-bit ARM EABI5 PIE; candidate SHA-256 `4d190872cf6eae5976a9d559974b6d32c42fb6ae49f72b0c70ae2864d1ccaa1f`, 11,418,824 bytes. Full build log: host-local `~/.hermes/cache/scratch/m6-build-active.log`; 141 warnings across the whole existing tree; compare warnings before calling any of them newly introduced. Incremental rebuild after the shell-only timeout fix returned 0 with the same binary SHA.
657|- Regression: M6 BT snapshot parser and generic BT/tick-stall tests passed in a pre-existing Ubuntu 22.04 container with working ASan/UBSan runtimes. Library test fails to compile (`strlcpy` undeclared in its fixture); tagcache USB fixture links with undefined `__threads` on this host; EQ test requires unavailable old revision `6e7387fb29`. These are test-harness limitations, not physical successes.
658|
659|## 2026-12-06 guarded M6 deployment and verified automatic restore
660|
661|- `VERIFIED` old player and supervisor had exact host-backed SHA-256 preimages. The one-use 120-second root watchdog was exercised in a host sandbox: it restored exact old player/supervisor from an unaccepted candidate and retained the candidate with the acceptance marker. On M6, an initial idle watchdog expired without modifying the old installation.
662|- `VERIFIED` candidate pair was copied to same-filesystem temporary paths, hashed, atomically renamed into `/data/local/br/opt/gabagool/rockbox.m6` and `/etc/m6-gabagool.sh`, synced, and read back via a fresh pinned SSH connection. Old PID 27823 (the ~100%-core shutdown spinner) was stopped by exact PID/start time; BusyBox respawn launched the candidate as PID 14967 on the same boot ID. Its own log recorded `GABA_NATIVE_SANDBOX_OK`, `M6_PRESENT frames=1`, `GABA_NATIVE_FIRST_FRAME`, `M6_PRESENT frames=200`, PCM DMA start/stop, and a Wi-Fi scan; its panel backlight sysfs read `bl_power=0`, brightness 91. This proves a software first frame, **not** visually inspected screen content or audio quality.
663|- `VERIFIED` the watchdog was deliberately **not accepted** without a trustworthy physical-screen check. At its deadline it logged `M6_AUTORESTORE` with the exact preimage hashes, stopped only the candidate, and BusyBox respawn launched the restored old player PID 15393 with its own first-frame log. Fresh SSH readback confirmed both original hashes and the unchanged boot ID. Deployment did not deliberately edit settings or music; the player did write its ordinary logs/cache. The USB camera frame was entirely black and cannot serve as visual evidence.
664|- `NOT_TESTED` the exit-80/81 handoff, root power backend, SD unmount, reboot/cold start, screen visibility, audible playback, and stability beyond the brief guarded run. **The currently installed pair is the old preimage, not the candidate.**
665|- `VERIFIED` read-only current boot: uptime >38,748 s (past both 180/210-second guards), both ready markers exist, host SD mountinfo reports `179:33` vfat on `/run/m6-sd`, and root `/run/m6-power-request` is absent. This does **not** establish safe early-boot failure handling or a post-poweroff recovery path.
666|- `VERIFIED` review of `c68d906` found launcher `PR_SET_PDEATHSIG` cleared by `setgid(1023)` (documented Linux behavior); review of `4f57586` found a lost wakeup in the first TERM-grace implementation; review of `e1ebfa5` flagged a PID-reuse window between child reap and clearing `child_pid`, plus signals before handler installation. The M6-only launcher candidate blocks TERM/INT/HUP across fork until the parent installs its handler, rearms PDEATHSIG after credential changes, confirms it with `PR_GET_PDEATHSIG` in self-test, uses a pipe parent-liveness handshake, and kills its exact child on termination. `waitid(WEXITED|WNOWAIT)` leaves the exited child's PID reserved until `child_pid` is cleared, then `waitpid` reaps it. ARM32 static launcher compiled with `-Wall -Wextra -Werror`; candidate SHA-256 `8a97fcb3d6128e26c4d285449e308be84aa9e3c8f950514a09f80a643364a847` matched temporary `/run` staging, and the real M6 `--self-test` passed: `pid=1 ppid=0 caps=0 no_new_privs=1 sys=ro proc=ro raw_devices=absent backlight=fds pdeath=SIGKILL`. Host C regression passed 10 consecutive runs: normal child exit 80/81, TERM-ignoring child killed/reaped (`rc=137`), and TERM while the parent waited on the handshake pipe. Eight shell shutdown tests also pass. Temporary staging was removed and read back absent; old installed launcher/player/supervisor hashes and player PID 15393 remained unchanged. **Real long-lived namespace child termination and production triple deployment are NOT_TESTED.**
667|- `VERIFIED` review of `ebd06f4` found two **conditional** P1 risks: inherited `SIGCHLD=SIG_IGN` could auto-reap and invalidate the reserved PID; an inherited blocked TERM would remain blocked when the parent restored its previous mask. The installed launcher showed `SigIgn=0x4` and `SigBlk=0` (so neither risk was observed in the current running process). The candidate now resets SIGCHLD to default before fork and explicitly unblocks TERM/INT/HUP in the parent; the child restores its original mask. A new host regression starts with SIGCHLD ignored and TERM blocked, exercises the production `prepare_signals`/`watch_child`/`wait_child`, and checks exit 80 plus the resulting mask. Ten host lifecycle runs and eight shell tests passed. New static ARM32 musl launcher SHA-256 `2651d55f0f1e636644f6969ffe91e867eaf647395e8fdb49b799890192075612` (`-Wall -Wextra -Werror`) matched after isolated `/run` staging on M6; real `--self-test` again confirmed PID 1, caps=0, `pdeath=SIGKILL`. Stage was removed and read back absent; installed old three-file hashes and player PID 15393 were unchanged. **Production deployment and long-lived namespace child cleanup are still NOT_TESTED.**
668|- `VERIFIED` physical M6 **isolated test-only** lifecycle: an ARM32 musl probe built from production `prepare_signals`/`watch_child`/`wait_child` spawned a capability-dropped PID-namespace init with `getpid()==1`, `getppid()==0`, `pdeath=SIGKILL` and SIGTERM ignored. It accessed no player, PCM or framebuffer. Initial probe runs SHA `0c171adb...` (TERM) and `c419b6f...` (parent death) completed, but the independent review of `e75aee8` found a **P0 in that test harness**: delayed `kill(getppid(),SIGTERM)` could target PID 1 if its parent died first; the extra sender also held the READY pipe. That version must not be rerun. No evidence it hit this failure in the completed runs.
669|- `VERIFIED` intermediate shell-driver rerun on M6 (probe SHA `376f68f8...`, no internal signal sender) gave TERM: parent=24599, child=24601, `rc=137`, child absent; SIGKILL: parent=24613, child=24616, shell `wait` 137, child absent. Review of `cd42d18` then found **P0 issues in the shell driver**: BusyBox may reap a background job early (PID reuse before `kill`), and its cleanup `kill` is TOCTOU against `/proc` start-time checks. **That shell driver must not be rerun**; it was removed from the repository.
670|- `VERIFIED` earlier C driver revision on M6 (driver SHA `70cfc34...`, probe SHA `376f68f8...`): `--device` TERM-only to probe PID 25481 produced probe `M6_PROBE_PASS ... rc=137` (namespace child 25482); `--parent-kill` SIGKILL of probe PID with child 25500 removed namespace PID 1 in 62 ms.
671|- `VERIFIED` final C driver + probe on physical M6 after review-driven hardening. Driver `--selfcheck` passes host and on device (resets inherited `SIGCHLD` ignore, rejects mismatched READY lines, exact `waitpid`). Device runs, driver SHA `4b1d016845ef8e66e5ec6e9004fb7a54372422065b0d613588a54768f50b86f0`, probe SHA `376f68f8...`: `--device` → `M6_DRIVER_PASS mode=--device parent=exit=0 child=26500`; `--parent-kill` → `M6_DRIVER_PASS mode=--parent-kill parent=SIGKILL child=26507`. The driver owns the probe as its unreaped child and signals only that PID, never a namespaced child; the probe keeps its own SIGALRM bounds. Staged binaries read back absent, both probe children gone from `/proc`, and installed launcher/supervisor/player hashes, boot ID and player PID 15393 unchanged. This supports the **lifecycle mechanism**, not production player shutdown, UI, audio or the power backend.
672|
673|## 2026-12-06 smoke-only power interlock
674|
675|- `VERIFIED` (host only) review of `3a93df4` flagged a **P0 for any guarded smoke deployment**: supervisor exit 80/81 armed the real SD `umount` + `/sbin/poweroff|reboot` pair, so a software smoke run could power the device off with no verified way to turn it back on. `utils/m6-native/m6-gabagool.sh` now honours `/run/m6-smoke-request`: a present latch at startup ends in `GABA_NATIVE_SMOKE_LATCHED` + hold (no mount, no player), and exit 80/81 with the latch logs `GABA_NATIVE_SMOKE_POWER_REFUSED` and holds **before** any `sync`, `umount` or power backend. `test_shutdown.py` grows to 10 tests, including a mutation test that deletes the runtime guard and asserts the run then reaches `umount` (proving the test can fail). `sh -n` and `git diff --check` pass. **Not deployed to M6; the installed old supervisor has none of this.**
676|
677|## 2026-12-06 deploy: shadow drill verified on the device
678|
679|- `VERIFIED` (device, boot id `bd67f010-4a1d-4811-a45d-2e9340135a83`) the
680|  transaction engine ran on real M6 hardware and storage in shadow mode:
681|  `M6_DEPLOY_SHADOW=/data/m6-deploy-shadow ... start 10 rollback-only` printed
682|  `DEPLOY_INSTALLED -> DEPLOY_TIMEOUT -> DEPLOY_RESTORED`; all three shadow
683|  targets returned to their original digests and `deploy-stop` was cleared.
684|- `VERIFIED` (device) the three production files were untouched by the drill
685|  and kept `cb0bb3c9…` (player), `e661581d…` (launcher), `06ed6338…`
686|  (supervisor); boot id and uptime continuity show no reboot occurred.
687|- `VERIFIED` (host) 38/38 `unittest discover` tests pass, three consecutive
688|  runs, including shadow isolation, rollback-only refusal in production,
689|  journaled swaps and `recover` after an interrupted install.
690|- `NOT_TESTED` production install: still blocked pending the player gate
691|  (quiescence) and `/data`-resident session (reboot recovery).
692|
693|## 2026-12-06 deploy transaction rewrite after review
694|
695|- `VERIFIED` (host sandbox) `utils/m6-native/deploy/deploy.sh` rewritten as a single-owner transaction: `ARMED -> ACTIVE -> RESTORING -> RESTORED`, `ACTIVE -> ACCEPTED`. Fixes the three P0s from the review of `3f4ae39`: the stop marker is now one constant read by both the supervisor (`/run/m6-deploy-stop`) and the deployer; `pidof` signalling is gone (launcher is matched by its own `/proc/*/cmdline`); the watchdog no longer triggers a rollback before staging, because `arm` runs while the originals are still in place and `ACTIVE` is only entered once the candidate digests appear.
696|- `VERIFIED` (host sandbox) rollback stages a verified copy of all three files next to their targets, verifies every back-up hash first, swaps with `mv -f`, re-checks the original digests, then clears the stop marker and `/run/m6-power-request` together. `accept` requires `ACTIVE`, a commit id echoed into the accept flag, and a live digest match.
697|- `VERIFIED` (host sandbox) `test_deploy.py` covers timeout restore, no-restore-while-armed, accept-keeps, accept twice, accept-before-active, tamper-while-ACTIVE, explicit restore, corrupt backup, duplicate manifest, and the supervisor sharing the stop marker — **25/25 tests pass** in `python3 -m unittest discover -s utils/m6-native/tests -p 'test_*.py'`.
698|- `NOT_TESTED` on M6: the transaction has never run on the device and no candidate triple is installed. Installed files remain the originals (`cb0bb3c9...`, `e661581d...`, `06ed6338...`).
699|
700|
701|- `VERIFIED` (host only) review of `58f542a` found a **P0 in the activation order**: setting the smoke flag after the first frame leaves a window where a player exit 80/81 reaches the real `umount`/power backend. The supervisor now arms `/run/m6-smoke-request` **before** launching the player (`GABA_NATIVE_SMOKE_ARMED`, abort on failure), and a separate persistent `/.m6-gabagool-smoke-hold` blocks respawn while the runtime flag only blocks power. Tests: 11 shutdown tests including a launch-order test and the runtime mutation test.
702|- `VERIFIED` (host sandbox only) new `utils/m6-native/deploy/deploy.sh` implements the triple-file watchdog: it identifies files by SHA-256 (never by PID), and on mismatch, timeout or `restore` rewrites the original bytes and modes through same-directory temp files plus `rename(2)`, confirming the original hashes afterwards. `test_deploy.py` covers timeout restore, accept keeps candidates, tamper-triggered immediate restore, explicit restore, bad manifest refusal, and status reporting — 6 tests. Combined suite: **17/17 pass**. Player `4d190872...` rebuilt unchanged; launcher `2651d55f...`.
703|- `VERIFIED` (device, read-only) busybox feature check before trusting the deploy script: `date +%s` works, `chown root:root` works as root, `/proc/<pid>/cmdline` is readable, `sha256sum`/`tr`/`grep` present, shell `read` splits fields. **`stat` is absent on M6**, so the restore path no longer calls `stat -c %a`: it copies bytes with `cat`, applies `${M6_DEPLOY_MODE-0755}`, restores timestamps with `touch -r`, and uses `mv -f`. Suite re-run after the change: 17/17.
704|- `NOT_TESTED` on M6: the deploy script has never run on the device, and no candidate triple is installed. **Installed files remain the originals** (`cb0bb3c9...`, `e661581d...`, `06ed6338...`).
705|
706|
707|- chatgpt-use reviewed remote commits `e4e41756`, `fd8c6c2`, `ec69f97`, `c68d906`, `4f57586`, `e1ebfa5`, `ebd06f4`, `1d1f136` (launcher source review PASS), `e75aee8`, `cd42d18`, `8f153b3`, `3a93df4` and `58f542a` (CHANGES_REQUIRED: smoke activation order). The activation order is fixed locally and a triple-file deploy watchdog now exists; both await independent review. Early-boot failure, visual screen verification and physical power recovery remain open. See [progress](PROGRESS.md).
708|- `VERIFIED` (host only) Guard rework after review: acceptance comes only from `/.m6-gabagool-ready` naming the current `boot_id`; an unremovable default parks (selector parity) instead of rebooting. 3 guard tests + full suite **75/75** in 52.364 s. The first version of this change was broken (`&&` assignment, `/dev/console` redirect order) and was caught by the tests before commit; no device install, no on-device claim.
709|- `VERIFIED` (compile + source check) `sloppy_art.c` now builds the off-UI thumb finder and card root on any non-simulator hosted target; before, the M6 compiled the stub and ran every thumb check on the UI thread. Guard checker: fails on old source (13 lines under the `HIBY_R1` guard), passes on the new one; `arm-buildroot-linux-musleabihf-gcc -c` with `-DAPPLICATION -DFIIO_M6_LINUX` OK; full `make` in `m6-arm-active` → `rockbox.m6` `7b1e7ca7…` (11,418,824 B, previous `fbc43810…`), no new warning from this file. Not on device. chatgpt-use review: PASS, with `CHANGES_REQUIRED` on the comment's overclaim (corrected) and a new P1 (transient failures cached as permanent `.miss`).
710|- `VERIFIED` (host test + compile) Art miss policy: `apps/sloppy/tests/art_retry_test.c` fails on the previous "always cache the miss" policy (4 failures) and passes on the new one (out of memory, too big for RAM, unreadable source, thumbnails unwritable are all retried; a real "no art" is still cached). Full `make` with the M6 toolchain links `rockbox.m6` `c24ae7e5…` with no new warning from `sloppy_art.c`. Not on device; on-device behaviour is unproven.
711|- `VERIFIED` (compile) Linked `rockbox.m6` `a30fd906…` with the find thread's attribute destroyed only at join time; no new warnings. Behaviour on device unproven.
712|- `VERIFIED` (host test + compile) Bounded art wait: the no-thread path waits at most 40 x 50 ms and lets a stuck decode finish in a later collect. The earlier `art_wait_test.c` was retired because it re-implemented the state machine instead of exercising `art_collect()`; the 2 s cap is a source constant, not a device measurement.
713|- `VERIFIED` (host test + compile) Tag-parser bounds: `flac_picture_test.c` (compiled against the real `parse_flac_album_art()` via the generated `flac_picture.inc`) — old parser: 4 failures (truncated block mis-parsed, unknown type not reset, absurd MIME length accepted, padding ignored); new parser: passes, plus the well-formed jpeg/png/gif cases. `base64_decode()` bounds check is no longer simulator-only. Full `make` → `rockbox.m6` `3e2abfde…`, no new warnings; 75/75 host tests. Not on device.
714|- `VERIFIED` (host test) `base64_decode()`: "TWFu"→"Man", "TQ=="→"M", two groups back to back, bytes below '+' and above 'z' decoded as nothing (old code returned garbage/`FAIL` for both), garbage after valid data stops at the garbage. Old decoder: 2 failures, new: `ok`.
715|- `VERIFIED` (host test + compile) FLAC block walk (`flac_meta_test.c`, real `get_flac_metadata()` from a generated fragment): broken PICTURE → track parses, no art; STREAMINFO of 10 bytes → `false`; valid cover larger than the read buffer → track parses, no art (documented limit, not a regression from the old code which would have stored an offset past the block). Old code crashed the host build on the first oversized-MIME case, so the test is known to discriminate. Full `make` → `rockbox.m6` `381b327b…`, no new warnings.
716|
717|## The seven formats, played in the simulator
718|
719|HOST_VERIFIED, not DEVICE_VERIFIED. The simulator (docs/m6/SIMULATOR.md) runs
720|the production app, serves the production remote API on 127.0.0.1:4400, and
721|plays a card of synthetic files. `tests/sim-playback-check.sh` plays each and
722|watches the reported position:
723|
724|```
725|wav 2740/3000  flac 2739/3000  mp3 2743/3030  aac 2739/3023
726|ogg 2660/3000  opus 2993/3006  alac 2693/3000        all PLAYED
727|```
728|
729|Each is a 3 s 440 Hz sine, so a decoder that produced noise or silence would
730|still advance the position - this proves the decoder runs and the stream
731|reaches the output, not that the samples are right. Comparing the samples is
732|the next step and needs an output capture, not a position.
733|
734|The device is unchanged: the same files there still cannot be started from the
735|sandbox, which never loads a track at all.
736|
737|## 15-minute monitored run in the simulator
738|
739|`tests/sim-soak.sh 15` - headless, detached player, the card queued, a sample
740|every 5 s of position, length, RSS, threads and CPU:
741|
742|```
743|verdict=PASS reason=OK elapsed=900s playing=750s rss_peak=26332kB
744|181 samples; threads 5 throughout; no stall, no restart, no growth
745|```
746|
747|HOST_VERIFIED. The 150 s that were not playing are the gaps between queue
748|rounds, not dropouts: a sample taken just after a track ends sees
749|`playing:false` before the next begins. What this does not prove is that the
750|audio was continuous or correct - only that the player never stalled while it
751|said it was playing, and that nothing grew.
752|## Candidate artefact identity, checked on the device
753|
754|`/data/m6-candidate-session.log` after a session whose candidate was built from
755|`97abfb2`:
756|
757|```
758|c4978ff15360f25015163570c75fed9d1ff0d2d75e58daf6d6c7b24632823065 player=opt/gabagool/rockbox.m6.candidate ...
759|```
760|
761|and `sha256sum` of that build on the host is
762|`c4978ff15360f25015163570c75fed9d1ff0d2d75e58daf6d6c7b24632823065`. Same bytes,
763|so the supervisor records the artefact it actually ran, not a neighbour.
764|
765|That matters because an earlier record carried `926a225d...` - the *production*
766|player's hash - under the same `player=...candidate` name. That was not a
767|launcher defect: the file at that path was then a copy of the production binary,
768|because the pushes into the root-owned directory had not landed. The hash told
769|the truth about the bytes even when the name did not.
770|
771|DEVICE_VERIFIED.
772|## Transport controls, through the player's own remote (host)
773|
774|Driven over `/api/*` against the simulator, token in
775|`<root>/.gabagoolos-m6/sloppy/remote-phones`:
776|
777|```
778|play:   playing=true pos=2140
779|pause:  playing=false, pos 2420 -> 2420 (frozen for 2 s)
780|volume: 100 -> 99 -> 100   (c=down, c=up)
781|next:   t-wav -> t-flac    (queue of all seven files)
782|prev:   t-flac -> t-wav
783|```
784|
785|HOST_VERIFIED for play, pause, volume down/up, next and prev.
786|
787|Two corrections that cost a round each and are worth writing down: the verbs are
788|`up`/`down` for volume (`voldown` is the name in the port's cmd file, not in the
789|API), and `next`/`prev` need a queue - `/api/play?t=N` builds a one-track list,
790|so skipping past it leaves nothing playing and the title reads "Unknown song".
791|
792|NOT tested this way: seek, shuffle, repeat, gapless, resume. The synthetic files
793|are three seconds long, which is shorter than a reliable measurement window.
794|## Seek, on a thirty-second file
795|
796|The three-second synthetic files are shorter than any seek test needs, so two
797|thirty-second files were generated with `ffmpeg` (`t-long-flac.flac`,
798|`t-long-mp3.mp3`, 440 and 660 Hz). The tagcache did not see them until its
799|database was removed and the player rescanned - "database: no changes" hides a
800|new file, which is its own small trap.
801|
802|```
803|play t=7 (t-long-flac):  pos=1393
804|seek?ms=20000:           pos=21362
805|seek?ms=2000:            pos=3366
806|```
807|
808|HOST_VERIFIED for seek. The parameter is `ms` (`/api/seek?ms=`), not `p` - and
809|`/api/vol?v=` for volume, though `c=up`/`c=down` work too.
810|
811|Note on the numbers: the position advances about 0.72 s per second of wall clock
812|in this headless run, so it is not a realtime reference - a seek is proven by the
813|jump, not by the rate.
814|
815|### Shuffle and repeat, same instrument
816|
817|```
818|shuffle: false -> true -> false -> true     (c=shuffle, read from /api/now)
819|repeat:  0 -> 1 -> 2 -> 0                   (c=repeat; 1 = all, 2 = one)
820|```
821|
822|HOST_VERIFIED. `/api/now` reports both (`"shuffle":true,"repeat":2`), so the
823|state is read back rather than assumed from the tap.
824|
825|Still NOT tested: gapless and resume. Gapless needs two files whose boundary is
826|seamless and an audio capture to prove there is no gap - the player's own `pos`
827|cannot show a 30 ms silence. Resume needs a real restart of the player, which in
828|the simulator means a fresh process and the same card.
829|## The transport checks have an instrument now
830|
831|`tests/api-transport-check.sh` starts a headless player of its own, drives the
832|transport over `/api/*`, reads every result back from `/api/now`, and kills only
833|the process it started. Thirteen checks: play, pause, resume, volume down/up,
834|next, prev, shuffle both ways, repeat both ways, seek. Last run:
835|
836|```
837|ok  play starts (true)              ok  volume down (100 -> 99)
838|ok  pause freezes the position      ok  volume up returns (100)
839|ok  pause reports stopped (false)   ok  next changes the track (t-flac -> t-mp3)
840|ok  resume moves the position       ok  prev comes back (t-flac)
841|ok  seek jumps (pos 21362)          ok  all transport checks pass
842|```
843|
844|Two traps it now encodes, each of which cost a failed run first:
845|
846|- **The player must start from its build tree.** Codecs are opened as
847|  `lib/rbcodec/codecs/<name>.codec`, relative to the working directory. Started
848|  from anywhere else, FLAC dies with `os_lc_open(...) failed` and playback stops
849|  after `Q_AUDIO_CODEC_COMPLETE: -1` - which reads like a decode bug and is a
850|  missing path. The earlier "it plays fine" runs were done from `sim-build`.
851|- **A cold start swallows the first play.** The script retries until
852|  `playing:true` instead of trusting a fixed sleep.
853|
854|Raw measurements are kept beside it: `tests/data/soak-15min-20261207.csv` is the
855|fifteen-minute soak, one sample every five seconds, 183 lines.
856|## Three verdicts, and a session that cannot borrow another's frames
857|
858|Found while checking the launcher on the M6 itself, after the deadline change.
859|
860|**A missing artefact was silently succeeding.** `su -c "...; echo rc=$?"` expanded
861|`$?` in the device shell before `su` ran, so the first measurement read 0 for a
862|launcher that had actually refused. With the quoting fixed, a missing candidate is
863|`expected Gabagool binary: No such file or directory`, rc=1, and **no record line
864|at all** - which is right: nothing ran, so nothing is recorded.
865|
866|**But on the way there, a real defect showed.** When the child died before it
867|created its session log, the supervisor scanned the previous session's log and
868|credited 300 frames and a ready panel to a run that never happened. The log is now
869|unlinked in the supervisor before the fork. Device evidence, both cases:
870|
871|```
872|candidate absent:   rc=1, record lines: 0
873|candidate present:  M6_CANDIDATE STARTUP exit=137 deadline=1 display_ready=1 frames=100
874|                    rc=4
875|                    record: <hash> player=...candidate exit=137 deadline=1
876|                            display_ready=1 frames=100 verdict=CANDIDATE_STARTUP
877|```
878|
879|The hash in the record is the deployed artifact's own, checked first by
880|`deploy-candidate.sh` (`c4978ff1...`, DEVICE_VERIFIED).
881|
882|DEVICE_VERIFIED for: a deadline run is startup evidence (exit 4, `STARTUP`), a
883|clean exit after drawing is `CANDIDATE_PASS` (exit 0), a missing artifact neither
884|passes nor writes a verdict, and a new session cannot inherit frames.
885|
886|Not claimed: that a `STARTUP` session played anything. Frames are the panel, not
887|the PCM. Playback proof needs the soak path, which reads audio progress.
888|## Screenshots reach the scratch, and a tap moves the UI - on the device
889|
890|The player wrote screenshots to `<card>/Screenshots`, and a sandboxed session has
891|the card read-only, so every shot died with `EROFS`. The card is now only the
892|preferred place: `shot_real()` asks `access(card, W_OK)` once and falls back to
893|`$HOME` when the card is not writable. Inside a candidate session `HOME` is the
894|session scratch, so the same `/Screenshots` name lands where the test data lives.
895|Production, where the card is writable, keeps writing to the card.
896|
897|On the M6, driven only through the command file and the player's own screenshot
898|path (no framebuffer reads):
899|
900|```
901|printf 'tap 123 261' > /data/m6-candidate-data/rb/sloppy/cmd
902|printf 'shot'        > /data/m6-candidate-data/rb/sloppy/cmd
903|```
904|
905|the player's log says
906|
907|```
908|cmd: tap 123 261
909|action 12 (pages 1)
910|doing a page: Playlists
911|screenshot saved: /Screenshots/gabagoolOS 2026-12-07 at 15.19.01.png
912|```
913|
914|and the file is at `/data/m6-candidate-data/Screenshots/` (6 069 bytes), pulled
915|and read: header "Playlists", back arrow, an honest empty state ("No saved
916|playlists found. Rockbox playlists in the Playlists folder will appear here."),
917|the "Spotify playlists" row, and the status bar at volume 66, 15:19, battery 100%.
918|
919|DEVICE_VERIFIED for: screenshot to scratch, command file acknowledgement (the
920|file is emptied after the command runs), and a tap that navigates to a named page.
921|
922|Simulator unchanged: its card is writable, so the same build still writes to
923|`simdisk/Screenshots` (new shot at 15:20:09).
924|
925|The command channel is still the plain file: one command per poll, no ids, no
926|result code. It is test-only because the file lives in the session scratch, which
927|only a candidate session mounts.
928|## FLAC plays on the M6, through the port's own playback path
929|
930|The command file grew one verb, `play <index>`, which calls the same
931|`play_list(&t,1,0,false)` the remote's `/api/play` uses. Not a tap on a list row:
932|the real playback start.
933|
934|Session: candidate `00476c84...` (DEVICE_VERIFIED by `deploy-candidate.sh`), card
935|the synthetic `t2-flac.img` mounted read-only, `--timeout=300`.
936|
937|```
938|cmd: play 0
939|play 1 tracks from 0: /Music/t2-flac.flac
940|now playing open
941|track: /Music/t2-flac.flac
942|playing on the jack
943|play: sound within 631 ms of a list started
944|```
945|
946|ALSA, two reads four seconds apart:
947|
948|```
949|state: RUNNING          state: RUNNING
950|hw_ptr : 462848         hw_ptr : 643072   appl_ptr: 655360
951|```
952|
953|180 224 frames in about four seconds - 44.1 kHz stereo, as the file says. The
954|screenshot of the same moment reads "t2-flac", "Unknown Artist", `0:14 / 0:16`,
955|"FLAC 16/44.1 kHz · 1/1", with the pause glyph up.
956|
957|End of the one-track list:
958|
959|```
960|track: -
961|doing back from Now Playing; stopped
962|ALSA: state SETUP
963|```
964|
965|DEVICE_PLAYBACK_VERIFIED for FLAC: codec named by the player, position advanced
966|past 80%, PCM frames advanced at the file's rate, and the queue ended as it
967|should with the page closing.
968|
969|Not covered by this run: the other six formats on the device, XRUN counting,
970|damaged-file negative control, and whether a human hears the right thing
971|(PHYSICAL_AUDIO_VERIFIED stays with the user).
972|
973|### 2026-12-07 — command channel still drives playback after the 128-byte buffer
974|
975|M6, candidate `d62e4b0b…`, card with an MP3 beside an Ogg:
976|
977|* `play 0` → `play 1 tracks from 0: /Music/t-mp3.mp3`;
978|* `shot` → `Screenshots/gabagoolOS 2026-12-07 at 16.14.54.png`, 29219 bytes;
979|* the picture shows Now Playing with **t-mp3**, `MP3 33 kbps · 1/1`, `0:01 / 0:03`
980|  and the pause glyph (playing).
981|
982|DEVICE_VERIFIED for the command channel itself (`play`, `shot`); the Ogg beside
983|the MP3 in the same folder is still absent from the library (see
984|KNOWN_ISSUES).
985|
986|### 2026-12-07 — all seven formats: indexed and started on the M6
987|
988|Candidate `dfa290ef…` (Ogg tail fix), card `synth.img` with one file per format:
989|
990|* `library read finished: 7 songs, 1 albums` (was 5 before the fix);
991|* `play 0…6` each produced `play 1 tracks from 0: <the expected file>` and a
992|  matching `track:` line: `t1-mp3.mp3`, `t2-flac.flac`, `t3-wav.wav`,
993|  `t4-aac.m4a`, `t5-vorbis.ogg`, `t6-opus.opus`, `t7-alac.m4a`;
994|* PCM `RUNNING` with advancing `hw_ptr` was measured separately for FLAC
995|  (`462848→643072`), Ogg (`155648`) and Opus.
996|
997|DEVICE_PLAYBACK_VERIFIED for track identity + start for all seven. Still open:
998|per-track PCM/XRUN sweep and the physical (audible) confirmation, which needs
999|the headphones plugged into the player (BLOCKED_EXTERNAL).
1000|
1001|### 2026-12-07 — per-track PCM sweep, all seven formats (candidate)
1002|
1003|Same card as the identity run, 2 s per track, `state` and `hw_ptr` read from
1004|`/proc/asound/card0/pcm0p/sub0/status` (data in
1005|`tests/data/pcm-sweep-20261207.csv`):
1006|
1007|| track | state | hw_ptr |
1008||---|---|---|
1009|| MP3 | RUNNING→RUNNING | 12288→102400 |
1010|| FLAC | RUNNING→RUNNING | 151552→245760 |
1011|| WAV | RUNNING→RUNNING | 294912→389120 |
1012|| AAC | RUNNING→RUNNING | 438272→532480 |
1013|| Vorbis | RUNNING→RUNNING | 581632→671744 |
1014|| Opus | RUNNING→RUNNING | 12288→106496 |
1015|| ALAC | RUNNING→RUNNING | 16384→110592 |
1016|
1017|Every track advanced ~90 k frames in 2 s (~45 k/s at 44.1 kHz), state never
1018|left RUNNING, and the log had zero `xrun`/`underrun`/decoder-error lines.
1019|DEVICE_PLAYBACK_VERIFIED (frames + state + identity) for all seven; physical
1020|audibility still needs the jack plugged in.
1021|
1022|### 2026-12-07 — damaged-file negative control (candidate dfa290ef)
1023|
1024|Card with one good MP3 (5 s) and one truncated copy of it (2000 bytes, header
1025|intact, frames cut off):
1026|
1027|* the library indexes both (`2 songs`) — an MP3 with a valid first frame is a
1028|  track even when the body is missing, which is the honest outcome;
1029|* `play 0` → `/Music/good.mp3`, plays;
1030|* `play 1` → `/Music/bad.mp3` starts, then `track: -` 1.2 s later: the decoder
1031|  runs out of data and the player ends the track;
1032|* no crash, no hang, the session process exits on its own.
1033|
1034|### 2026-12-07 — Ogg tail page is validated, not assumed (candidate 0f8ab033)
1035|
1036|`get_ogg_metadata()` used to remember the newest `OggS` in the 64 kB tail and
1037|believe it. Audio payload and trailing tags can contain those bytes, so the
1038|offset is now validated: complete 27-byte header, `stream_structure_version 0`,
1039|a non-empty segment table that fits the read, and — first choice — a page that
1040|ends exactly at EOF. If nothing ends at EOF (trailing ID3v1-style tag), the
1041|newest structurally valid page is used instead. Reads retry on `EINTR`, offsets
1042|are `off_t`, and the window size comes from `sizeof(id3->path)`.
1043|
1044|Device, card with the same 5 s Vorbis twice — one copy with 128 trailing tag
1045|bytes, one with 128 junk bytes that start with `OggS`:
1046|
1047|* `library read finished: 2 songs` — both files indexed;
1048|* `play 0` -> `/Music/trailing.ogg`, `play 1` -> `/Music/junk.ogg`, PCM
1049|  `hw_ptr 241664` and rising.
1050|
1051|Host regression `tests/run-ogg-library-test.sh` now builds both fixtures and
1052|requires `usable=1 empty=0` plus both names in the metadata log (the flags alone
1053|do not count files). Simulator rebuilt with the new parser: ok. `run-all-host-tests.sh`: rc=0, no SKIP.
1054|
1055|### 2026-12-07 — Ogg page validation, round two (candidate b38a7bc5)
1056|
1057|Second review round found four real holes; the file now:
1058|
1059|* validates each `OggS` hit where it is found instead of keeping 64 offsets,
1060|  so a payload full of fake headers cannot evict the real page;
1061|* scans up to 1 MB of tail (was 64 kB) so a file followed by a tag block keeps
1062|  its last page inside the window;
1063|* allows nsegs=0? No: a zero-segment page is legal Ogg but carries no granule,
1064|  and accepting it let a tag block starting with `OggS` beat the real page;
1065|* reads exactly 27 bytes with a retry loop for short reads and `EINTR`;
1066|* rejects a granule that does not fit 32 bits or is the -1 marker, and refuses
1067|  a file whose sample rate is zero instead of dividing by it;
1068|* restores the file offset before each window read — the nested validation
1069|  seeks had silently displaced it, which made every Ogg fail.
1070|
1071|Device, `/data/local/tmp/tail` (5 s Vorbis + trailing tag; + 128 junk bytes
1072|starting with `OggS`): `library read finished: 2 songs`, both play, PCM
1073|`hw_ptr 241664`. Seven-track card: `7 songs`, `play 4` -> `t5-vorbis.ogg`.
1074|
1075|Host regression now builds four fixtures (long Ogg, trailing junk page,
1076|300 fake headers, zero sample rate) and requires all three good ones read with
1077|`usable=1 empty=0`; the zero-rate file must not crash the scan. Simulator
1078|rebuilt in the podman image; `run-all-host-tests.sh`: rc=0, no SKIP.
1079|
1080|Not done from the review (explicit, see the comment in ogg.c): the Ogg CRC is
1081|not verified — a false page would also have to end exactly at EOF — and the
1082|64-bit granule above 32 bits is refused rather than used.
1083|
1084|### 2026-12-07 — transport verbs on the test channel (candidate f37b004a)
1085|
1086|`m6_cmd_poll` grew `stop`, `pause`, `resume`, `seek <ms>` and `status`. The
1087|status line is written to the player log, so a test reads the decoder state
1088|instead of scraping pixels:
1089|
1090|    status: flags=3 track=/Music/t7-alac.m4a pos=1021 len=5000
1091|
1092|Measured on the M6, seven-track card:
1093|
1094|* `play 6`, then `pause` -> `flags=3` (PLAY|PAUSE), `pos=1021` frozen;
1095|* `resume` -> `flags=1`, position advanced to 1857 ms;
1096|* `seek 1000` on a live track -> `pos=1000`; `seek 999999` is clamped to
1097|  `length-250` instead of ending the track;
1098|* `stop` -> `flags=0`, no track;
1099|* `next`/`prev` keep their upstream behaviour: `play <index>` builds a
1100|  one-track queue, so a skip ends that queue rather than switching tracks.
1101|
1102|### 2026-12-07 — command file loses nothing; device transport regression
1103|
1104|`m6_cmd_poll` truncated the command file after every read, so a command the
1105|host wrote while the player was between `pread` and `ftruncate` was destroyed
1106|(observed as a status line that never appeared). It now reads through a
1107|persistent offset, executes one complete line per pass, and empties the file
1108|only after every byte was acted on.
1109|
1110|`tests/run-device-transport-test.sh` starts the candidate, waits out the
1111|library scan, then drives `play`, `pause`, `resume`, `seek 1000`, `stop` and a
1112|five-command burst, asserting the last status line after each step. A pipe
1113|inside `su -c` is eaten by the outer shell, so log parsing stays on the host.
1114|
1115|Passed on the M6 with a 60 s FLAC card: `burst: 4 -> 9, 5 sent`,
1116|`transport-test: ok`. Host suite and simulator rebuild: rc=0.
1117|
1118|### 2026-12-07 — R1 updater is absent from the M6 build
1119|
1120|`apps/SOURCES` already routes `FIIO_M6_LINUX && !SIMULATOR` to the
1121|`sloppy_ota_m6.c` stub (install false, upload 403, status NOKIE), while the
1122|simulator keeps the R1 updater.  Verified on the artifacts themselves:
1123|
1124|* `m6-arm-active/rockbox.m6`: 0 hits for `rockbox.r1`, `PLAN %s`,
1125|  `.rockbox/update/`;
1126|* `sim-build/rockboxui`: 1 / 1 / 16 hits, as expected for the R1 path.
1127|
1128|`tests/run-ota-guard-test.sh` now asserts both halves and is part of
1129|`run-all-host-tests.sh`; it fails if the M6 source routing ever picks the R1
1130|updater back up or if the ARM artifact grows any R1 OTA marker.
1131|
1132|### 2026-12-07 - soak monitor: atomic lock, real CLK_TCK, thermal/battery aborts
1133|
1134|`soak-monitor.sh` now claims its single-instance lock with `mkdir` (two
1135|monitors started together cannot both win), computes CPU from utime+stime
1136|over the measured elapsed time with the kernel's CLK_TCK (getconf is absent on
1137|the M6, so 100 is the verified fallback: a busy loop for 6 s moved 601 ticks),
1138|treats `hw_ptr` as the progress signal ahead of tstamp and frames, leaves
1139|missing frames telemetry empty instead of 0, and aborts on battery <= 10 %,
1140|battery >= 45 C or SoC >= 75 C.
1141|
1142|Two Android shell facts this depended on, both measured on the device:
1143|
1144|* `${12}` is `$1` followed by a literal `2` - positional parameters past nine
1145|  need `shift`;
1146|* `tail -1` and `head -1` are silently wrong in toybox (they print the whole
1147|  input and exit 0); only `tail -n 1` / `head -n 1` work.
1148|
1149|Tests: `run-soak-monitor-test.sh` gained thermal and battery abort cases and a
1150|second-monitor case; all pass. Device smoke with a fake player and a fake PCM
1151|node wrote header + 4 clean rows, frames and hw_ptr populated, CPU 0 % for a
1152|sleeping player.
1153|
1154|### 2026-12-07 - original release year (upstream 1.5)
1155|
1156|Ported the first G4 hunk: `original_year` in `struct mp3entry`, ID3 TDOR /
1157|TORY / TOR frames and the `originalyear` / `originaldate` user text, MP4
1158|`originaldate`/`year`, and the tagcache tag `tag_origyear`.  The tag database
1159|magic moved to `0x54434811`, which makes an existing database rebuild itself
1160|once; no migration is attempted, and nothing touches the user's card during
1161|tests.
1162|
1163|`apps/sloppy/tests/run-meta-origyear-test.sh` calls the real `parse_tag` and
1164|checks: a date gives its year, the first tag wins over a later one, the name is
1165|case-insensitive, junk gives 0.  It is in `run-all-host-tests.sh`.  ARM and
1166|simulator both build with the new field.
1167|
1168|### 2026-12-07 - original release year verified on the device
1169|
1170|New test-only verb `meta <path>` logs the tags of one file through the same
1171|reader the library scan uses.  With `t1-mp3.mp3` rewritten to carry a v2.4
1172|TDOR of 1991-05-02 and put on the synthetic card, the candidate on the M6
1173|logged:
1174|
1175|```
1176|meta: title=OrigYear Test year=0 origyear=1991 artist=M6
1177|```
1178|
1179|That is the first end-to-end confirmation of a G4 change on hardware
1180|(DEVICE_VERIFIED for the parser; the tagcache column itself is exercised by the
1181|same `get_metadata` result and the schema bump).
1182|
1183|Two operational notes from the same run: the launcher refuses to start unless
1184|a FAT32 card is mounted at `/data/mnt/sd_0`, and inside the sandbox the card
1185|root is `/`, so `meta` takes a card-relative path (`/Music/tdor.mp3`), not a
1186|host path.
1187|
1188|### 2026-12-07 - playback starts at half a second (upstream 1.5)
1189|
1190|`apps/pcmbuf.c`: with `HAVE_SLOPPY_UI`, playback now starts at `DATA_LEVEL(2)`
1191|instead of the full watermark, as upstream 1.5 does.  The other half of that
1192|pair - the interface yielding to the decoder whenever `pcmbuf_is_lowdata()` -
1193|was already in our `sloppy.c`, so the change did not land alone.
1194|
1195|Device, candidate `99f2ec8` (sha1), FLAC 44.1/16 on the synthetic long card:
1196|
1197|- 60 s of playback, still "playing on the jack" at the end, `0` matches for
1198|  XRUN / underrun / panic / fault in the log;
1199|- the player's own line `play: sound within 631 ms of a list started` on the
1200|  first play of a session; three stop/play cycles logged 0.29 s, 0.63 s and
1201|  0.88 s from `cmd: play` to `track:`, i.e. it is not a clean distribution and
1202|  no before/after difference is claimed.
1203|
1204|Deferred from the same upstream hunk: the album-shuffle crossfade exception,
1205|which needs `sloppy_shuffle_albums` (G8) before it can exist.
1206|
1207|### 2026-12-07 - a corrupt track stops cleanly
1208|
1209|Candidate `99f2ec8` on the bad card (`junk.ogg`, `trailing.ogg`): `play 0`
1210|started `trailing.ogg`; `play 1` started `junk.ogg`, which logged
1211|`track: -` about 3.5 s later while the process stayed alive. So a decode
1212|failure stops playback and returns to the stopped state - no hang, no crash,
1213|no runaway process. The upstream 1.5 "recovery after a repeatedly failing
1214|track" item therefore has nothing to fix in this observed case; it is marked
1215|NOT_A_DEFECT, not ported blind.
1216|
1217|## 2026-12-07 - a clean power-off is not a candidate failure
1218|
1219|The one-hour idle soak ended at 6.5 minutes because the player powered itself
1220|off after the default ten idle minutes: `sloppy.log` shows
1221|`system event a0000000` then `power: off, the card let go`, the child exited
1222|80, and the launcher recorded `exit=80 ... verdict=CANDIDATE_FAIL`. Exit 80 is
1223|`_exit(80)` in `system-fiio-m6.c` - the player asking the supervisor to power
1224|the unit off, by design.
1225|
1226|`candidate_verdict()` now returns a third outcome for exit 80, recorded as
1227|`CANDIDATE_POWEROFF` and treated as a finished run, not a failure. A power-off
1228|with no frame drawn is still nothing. Evidence: `--verdict-check` on the host
1229|and on the built ARM launcher (`sha256
1230|d8c79cdebea0dc7fd547983aafde150eb1192d6f0a6f62af522f9673c7ff1ca8`,
1231|`M6_VERDICT_CHECK_OK`), host suite pass, and the soak was restarted with
1232|`idle poweroff: 0`. That setting lives on the card - `/.gabagoolos-m6` is a
1233|symlink to it (`ROCKBOX_DIR` is `/.gabagoolos-m6`) - not in the player's data
1234|directory, and the first attempt put it in the wrong place and powered off
1235|again at 600 s exactly as before.
1236|
1237|## 2026-12-07 - the metadata dispatcher is instrumented at last
1238|
1239|`apps/sloppy/tests/instrument-metadata.sh` reported `39 ok, 1 failed` and had
1240|done so for as long as the script existed: `lib/rbcodec/metadata/metadata.c`
1241|used `errno` in a diagnostic without including `<errno.h>`. The Rockbox build
1242|got away with it through include order; the standalone sanitizer compile did
1243|not, so the one file that dispatches every parser was the one file ASan never
1244|saw. Fixed with the include: `40 ok, 0 failed`. The ARM rebuild is byte
1245|identical to the artifact on the device (`f4c94e38...`), so this changes no
1246|code, only what the tests can see.
1247|
1248|## 2026-12-07 - the metadata fuzz harness runs for the first time
1249|
1250|`apps/sloppy/tests/run-meta-fuzz.sh` could not run as documented:
1251|
1252|- `[ -n "$KEEP_WORK" ]` under `set -u` aborted the script whenever KEEP_WORK
1253|  was unset, so the only documented invocation was the failing one.
1254|- `tag_table.h` was never put in the build directory, so `make -j8` stopped at
1255|  `tools/database/database.o` before compiling anything under test.
1256|- After those two, the link failed with nine `undefined reference to sl_log`:
1257|  the port's diagnostic calls in `metadata.c` and `tagcache.c` have no
1258|  definition in the database tool or the fuzzer. `metadata.c` now defines a
1259|  no-op under `__PCTOOL__`; the player keeps its own in `sloppy.c`.
1260|
1261|Evidence inside `localhost/m6-gabagool-fuzz:22.04` (buildroot image plus
1262|ffmpeg; the host cannot link ASan because its runtime `libasan.so.8` is not in
1263|the live root): 15 seeds x 50 mutants = 750 damaged files, `rc=0`, no
1264|`runtime error` or AddressSanitizer line. 200 mutants per seed also pass. The
1265|ARM rebuild is still byte identical (`f4c94e38...`).
1266|
1267|## 2026-12-07 - the CI was red, and had been all along
1268|
1269|The workflow had never been looked at after it was pushed; `gh run list` shows
1270|every run since the first one failing. The first real CI run found three
1271|things the local suite could not:
1272|
1273|- `m6-gaba-gate.sh` compared the load average with `$((10#$whole$frac))`.
1274|  Ubuntu's `/bin/sh` is dash, which has no `base#` arithmetic: every gate case
1275|  came back `rc=2`, `arithmetic expression: expecting EOF: "10#000"`. Rewritten
1276|  with `sed 's/^0*//'`, which both shells accept.
1277|- `run-ogg-picture-consumer-test.sh` read `/tmp/vorbis-cross.ogg` and told the
1278|  reader another test made it. On a clean runner that file does not exist, so
1279|  the pair only passed on a machine where something had left it behind. Both
1280|  now call `make-vorbis-fixtures.sh`, which builds what is missing and returns
1281|  77 - a skip - when the machine cannot encode Vorbis.
1282|- `run-all-host-tests.sh` exits 77 when any suite is skipped, by design. The
1283|  workflow treated 77 as a failure, so a clean runner could never be green.
1284|  The step now turns 77 into a warning and says why.
1285|
1286|After the fixes: `success`, 1m35s, run 47863720381 on `58646eb`, with
1287|`host tests pass, 3 suite(s) skipped`.
1288|
1289|## 2026-12-07 - a config file in the sandbox changes nothing
1290|
1291|Two idle runs ended at 600 s with `system event a0000000` (BUTTON_POWER) and
1292|`power: off, the card let go`, whatever `config.cfg` said. Trying to make the
1293|soak longer found the reason:
1294|
1295|- settings live in `/.gabagoolos-m6`, which in a candidate session is a bind
1296|  of `<scratch>/rb` over the card's directory, and the card itself is
1297|  remounted read-only;
1298|- a `config.cfg` placed there is either hidden by that bind or ignored: with
1299|  `backlight timeout: 5` the panel still dimmed at 45.7 s, the default;
1300|- a save would have left `config.cfg.lastgood` behind; there is none, so no
1301|  save happens either.
1302|
1303|The `tap 240,400` idea did not work either: the tap landed at 600 s, and the
1304|player powered off at 600.29 s anyway, so an injected tap is not what the idle
1305|timer counts.
1306|
1307|The real cause is in the launcher, not in `settings.c`: a candidate session
1308|starts with `rm_rf(scratch)` unless `--keep` is passed (`m6_launch.c:508`), so
1309|a `config.cfg` placed there beforehand is deleted before the player ever reads
1310|it. `--keep` exists for exactly this. A soak that needs a setting seeds the
1311|scratch and passes `--keep`; the earlier "settings do not load" reading was
1312|wrong and is corrected here.
1313|
1314|## 2026-12-07 - the command file is a test channel, not an interface
1315|
1316|`m6_cmd_poll()` read `<data>/sloppy/cmd` in every build, production included.
1317|The verbs are harmless (`play`, `seek`, `tap`, `shot`, `meta`), but a file on
1318|a card the user can put in a card reader should not be able to drive the
1319|player at all - it is a test channel and the goal says so.
1320|
1321|Now the launcher sets `M6_CANDIDATE=1` for a candidate session, `M6_CMD=1`
1322|marks a debug run, and anything else ignores the file. Same artifact, one
1323|`getenv` at the top of the poll.
1324|
1325|## 2026-12-08 - the first gate was not a gate (chatgpt-use review)
1326|
1327|The first cut of the command-channel gate checked `getenv(...) != NULL`, and
1328|chatgpt-use rejected it: the launcher never cleared the variables it did not
1329|set, so a production launch that inherited `M6_CANDIDATE` or `M6_CMD` - or an
1330|empty one, or `0` - would have enabled the channel; and a failed `setenv` in a
1331|candidate session would have left the tests silently without a channel.
1332|
1333|Applied as asked: the launcher `unsetenv`s both marks and, in a candidate
1334|session, fails the launch if it cannot set `M6_CANDIDATE=1`; the player
1335|accepts only the exact value `1`. Positive device check is in the soak
1336|section; the production-path negative check stays open until a production
1337|install gate exists, and it is written down as such rather than assumed.
1338|
1339|## 2026-12-08 - one hour of idle, and the monitor that called it a failure
1340|
1341|Run: candidate `f4c94e38...`, `--keep` with `idle poweroff: 0` seeded, synthetic
1342|FAT card, no playback, unit on USB at 100 %. Started 1796661291, last sample
1343|1796664909: 119 samples at 30 s = 59.5 minutes, ended by the monitor, not by
1344|the player - `power: off` never appeared in the log.
1345|
1346|- RSS 10 124 kB and VmHWM 10 760 kB, flat from the first sample to the last
1347|- threads 4, fds 15, unchanged
1348|- CPU 11 % of one core, unchanged while the panel was dark
1349|- SoC 25 C, battery 4193-4194 mV (charging, so the current reading is useless)
1350|- no XRUN lines, PCM closed throughout
1351|
1352|The monitor ended with `ABORT PCM never running (state 'closed') for 3600 s`.
1353|That is the monitor being wrong, not the run: an idle soak has no PCM to
1354|advance. `SOAK_MODE=idle` now skips the progress rule and keeps every fault and
1355|thermal/battery abort; `SOAK_MODE=playback` (the default) still aborts on a
1356|closed or frozen PCM. Both are covered in `run-soak-monitor-test.sh`, including
1357|the same closed-PCM file under both modes.
1358|
1359|## 2026-12-08 - the channel gate, on the device
1360|
1361|Launcher `l6` sha1 `9186527b...`, player `b7db37f0...` (11 427 036 bytes).
1362|
1363|- Started with `M6_CMD=1` exported in the launching shell. The player's own
1364|  `/proc/<pid>/environ` afterwards holds `M6_CANDIDATE=1` and no `M6_CMD` - the
1365|  launcher clears what it did not set, as the review asked.
1366|- `status` written to the command file ran: `status: flags=0 track= pos=0
1367|  len=0`, then `cmd: status`, and the file went back to 0 bytes.
1368|- The negative case - the production path - is not tested here: a production
1369|  launch is `--player=opt/gabagool/rockbox.m6`, and pretending to be production
1370|  would mean touching the installed binary. It stays open until a production
1371|  install gate exists, instead of being argued from the candidate run.
1372|
1373|## 2026-12-08 - the binary replacement has a tool, and a fake device to prove it
1374|
1375|`utils/m6-native/m6-update.sh`: one binary, one tree, dry run by default; it
1376|refuses a wrong model/board, a wrong sha256, a missing target, too little free
1377|space, and a flat battery that is not charging. Install order is push -> verify
1378|sha1 -> back up -> verify the backup's sha1 -> rename -> read the sha1 back;
1379|a read-back that matches neither the old nor the new binary restores the backup
1380|and fails.
1381|
1382|Host: `tests/run-m6-update-test.sh` drives it against a fake `adb` with a fake
1383|device tree (15 checks: dry run, bad sha, wrong model, missing target, flat
1384|battery, charging override, happy path, backup bytes and backup sha1). It is in
1385|`run-all-host-tests.sh`, so CI runs it.
1386|
1387|Device: candidate tree, `alpha.2 -> alpha.1 -> alpha.2`, each step read-back
1388|verified, backups `rockbox.m6.candidate.bak-1796668378` (alpha.2 bytes) and
1389|`.bak-1796668398` (alpha.1 bytes) left in place. The production path was not
1390|touched - the tool takes `--root`, and pretending to be production is not a
1391|test.
1392|
1393|## 2026-12-08 - the update tool after review: state it cannot prove is not a state it guesses
1394|
1395|chatgpt-use's review of the first version found real holes, and each is closed
1396|with a test rather than a sentence:
1397|
1398|- unreadable `df` or battery was a warning (`say "warning: ..."`) and the write
1399|  went ahead; now both are fail-closed.
1400|- a root or target carrying a quote, a space, a glob or `..` went into a root
1401|  shell; now `--root` must be under `/data` and both paths are character-checked
1402|  before anything runs.
1403|- the pushed file was verified, but the *staged* copy in the tree was not; now
1404|  the staged copy's sha1 is checked before the rename, and the staging name is
1405|  unique per run.
1406|- the read-back could be unreadable and the old code would "restore" blind;
1407|  now an unreadable read-back is `RECOVERY_REQUIRED` (nothing is touched), and
1408|  the restore path itself is atomic: stage, verify the staged sha1, `sync`,
1409|  rename, `sync`, verify.
1410|- `mv` over a running binary is safe because the inode is what runs; `cp -p`
1411|  keeps the mode, checked by a test that a 755 binary stays 755.
1412|- one snapshot file is hashed (sha256) and pushed, and its sha1 is what the
1413|  device verifies, so the identity checked is the identity installed.
1414|
1415|Host: 29 checks in `tests/run-m6-update-test.sh`, including a poisoned read-back
1416|that must restore the old binary and leave no staging or temp behind.
1417|Device: `alpha.2 -> alpha.1 -> alpha.2`, each step `INSTALLED` with a verified
1418|read-back; `alpha.2` again reports `ALREADY_INSTALLED` and writes nothing.
1419|
1420|## 2026-12-08 - the launcher's ownership rule, found by using the tool on the device
1421|
1422|After `m6-update.sh` replaced the candidate, the launcher refused to start it:
1423|`expected Gabagool binary`. The check is not about the bytes - it is
1424|`lstat` on the player, requiring `st_uid == 0` and no group or world write
1425|bits. A file pushed by adb belongs to the `shell` user, `cp -p` kept that
1426|owner, and the install looked fine by sha1 while being unusable by the very
1427|program that runs it.
1428|
1429|Fix: the tool now does `chown 0:0` and `chmod 755` on the staged file, checks
1430|`stat -c %u:%a` equals `0:755` before the rename, removes the staging on any
1431|failure, and warns after the rename if the installed file is not `0:755`.
1432|Host tests cover the failing-`chown` branch (33 checks).
1433|
1434|Lesson recorded where it belongs: a sha1 read-back proves the bytes, not that
1435|the file can be executed by the loader that owns the rules.
1436|
1437|## 2026-12-08 - playback still works with the coin gate
1438|
1439|Same candidate build that carries the dark gate: synthetic card on loop5,
1440|`play 0` over the test channel, three status reads two seconds apart -
1441|
1442|```
1443|[24.82] cmd: play 0
1444|[26.78] status: flags=1 track=/Music/t1-mp3.mp3 pos=1699 len=5041 loops=2928 wait=3 dark=0
1445|[28.80] status: flags=1 track=/Music/t1-mp3.mp3 pos=3762 len=5041 loops=3088 wait=3 dark=0
1446|[30.82] status: flags=0 track= pos=0 len=0
1447|```
1448|
1449|Position advances, the track ends on its own, and the screen-on path (where the
1450|coin warm-up still runs) is unaffected.
1451|
1452|## 2026-12-08 - next and previous, on a queue that has somewhere to go
1453|
1454|`play <index>` built a one-track queue, so `next` and `prev` had nothing to
1455|move to and the first attempt proved only that a one-track list stays put. The
1456|test channel now takes `play <index> <count>`, clamped to what the library has
1457|and logged - `cmd: play 5 from 0 of 8` - so the queue is a fact, not an
1458|assumption.
1459|
1460|Transcript on the synthetic card (8 tracks), one command every 2 s:
1461|
1462|```
1463|cmd: play 5 from 0 of 8
1464|status: flags=1 track=/Music/t1-mp3.mp3   pos=1699 len=5041
1465|cmd: next
1466|status: flags=1 track=/Music/t2-flac.flac pos=1625 len=5000
1467|cmd: next
1468|status: flags=1 track=/Music/t3-wav.wav   pos=1820 len=5000
1469|cmd: prev            (elapsed ~3.8 s)
1470|cmd: prev            (1 s later)
1471|status: flags=1 track=/Music/t2-flac.flac pos=1718 len=5000
1472|```
1473|
1474|So: `next` walks the queue; `prev` past 3 s returns to the start of the
1475|current track (the documented behaviour, and the code says so at the call
1476|site); `prev` again inside 3 s goes to the previous track.
1477|

## 2026-12-11 - A2DP reproduced after a reboot, with the speaker in pairing mode

Re-ran the BTstack path from a clean boot to check that yesterday's result was
not a one-off. Same binary (`a2dp_source_demo`, md5 `4dc866bd0149ab0e37e1e3d6`),
peer `02:00:5E:10:00:42`.

```
hci.c.1997: hci_init_done -> HCI_STATE_WORKING
hci.c.513:  pairing started, ssp 1, initiator 1, requested level 2
hci.c.552:  pairing complete, status 00
avdtp.c.1013: Connection opened l2cap_signaling_cid 0x81, avdtp_cid 0x01, con_handle 0x02
A2DP Source: Received SBC codec configuration, sampling frequency 44100
A2DP Source: Stream established a2dp_cid 0x01, local_seid 0x01, remote_seid 0x01
A2DP Source: Stream started, a2dp_cid 0x01, local_seid 0x01
```

Media actually flowed: 9 547 outbound HCI ACL frames of 678 bytes each, control
sequence number advancing continuously (`...24ef`, `...24f0`, `...24f1`), each
answered by the controller with a 1305-byte credit return. The owner confirmed
the 441 Hz tone on the Marshall Emberton.

Clean shutdown by SIGINT: the demo exits, `/dev/scsc_h4_0` is released (no FD
holder left), the player keeps running with 0 zombies and `frames=800`, and
`wlan0` stays at 192.168.1.42.

What made the run work, and the two things that cost time before it did:

- The node has to exist inside the player's root:
  `mknod /proc/<pid>/root/dev/scsc_h4_0 c 246 0`, once per boot. Without it the
  transport reports `scsc open failed: 2` (ENOENT).
- The speaker must be in pairing mode *at the moment the demo starts*. When it
  has drifted out it answers nothing, and an Inquiry returns `peers=0` in
  seconds -- so check the peer first instead of reading `status 0x04` as a
  stack fault.
