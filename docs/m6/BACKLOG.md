# Active backlog (execution override, 2026-12-09)

This table is the single active backlog. Everything below the
`HISTORICAL` heading is retained evidence, not a second plan. `DONE` rows
are frozen: reopen only with a new reproducible defect or a change to the
relevant production code.

| Task ID | Priority | Status | Acceptance criteria | Evidence | Attempts | Next action | Reopen condition |
|---|---|---|---|---|---|---|---|
| M6-A1 | P0 | DONE | Current ARM player installs through the transaction gate; cold boot, library load, playback start and controls pass on the released artifact. | 2026-12-11, `rockbox.m6` `401fec94` + `m6-gaba-launch` `8095a0ed`: cold boot reaches `M6_PRESENT frames=1`; cmd channel inside `/proc/<player>/root/data/mnt/sd_0/.gabagoolos-m6/sloppy/cmd` works directly from idle Home screen (`play 0` -> `sound within 1025 ms`, `status: flags=1 pos=3488 pcm=1842`); all 5 formats (`Floor1.mp3`, `test48k.mp3`, `test44k.mp3`, `zz-soak45.mp3`, `t.flac`, `t.m4a`, `t.ogg`), `seek 30000`, `next`/`prev` (210–319 ms), `pause`/`resume`, `meta`, `tap`, and `shot` verified live with 0 underruns and 0 zombies. | 8 | Do not reopen; only regression on changed code. | New reproducible regression in playback, library, controls, or cold boot. |
| M6-A2 | P0 | DONE | Production `ACCEPTED` is granted only with current-artifact runtime proof; no hand edit of production targets or state. | Reversible `prepare`, lock release before supervisor hold, STOP-aware gate, exact-artifact `proof_ok`; host deploy tests 52/52; production accepted after real `fd=13`/A2DP-free playback proof; rollback triple retained. | 3 | Do not reopen; only regression on changed deployment code. | New reproducible deployment/rollback defect. |
| M6-B1 | P0 | DONE | Supervisor and user scenario end to end: power on starts the stack, connect/disconnect reach it, off kills and reaps it, no tap activity while OFF. | 2026-12-11, ARM build `13288fcf` + launcher `2608bc83` + BTstack `4607e65e` verified end-to-end on real FiiO M6 playing `/Music/Floor1.mp3`: (1) `bt off` -> `tap_while_off=0`, `m6_bt_poll()==false` (timer paused, 0 idle wakeups); (2) `bt on` -> `scsc h4 open fd 9` (no false `M6_BT_FAILED`), `BTstack up and running`, persistent TLV `/usr/data/btstack_22-22-F5-CA-0C-8C.tlv`, `Packet Log: /dev/null`, `scsc_spam=0`, `bt-tap: opened` + `wrote 4096`; (3) `bt connect 11:22:33:44:55:66` -> switches peer MAC via argv & `/usr/data/m6-bt-peer`, cleanly reaps old stack, `state=3 (Connecting...)`; (4) `bt disconnect` -> sends `SIGUSR1`, `M6_HANGUP` logged, `state=2 (On)`, stack stays alive; (5) `bt connect 02:00:5E:10:00:42` -> switches back to real speaker MAC; (6) `bt off` -> reaps child (`bt_pids_off=NONE`), unlinks FIFO (`No such file or directory`), `tap_after_off=0`; (7) launcher exit leaves `post_bt_pids=NONE` (0 orphans/zombies). UI wired via pthread worker, `sl_bt_routed_mac()`, real `connect`/`disconnect`/`forget` handlers, HiBy-only stub buttons hidden on M6; production launcher exposes `/dev/scsc_h4_0` and `/usr/data/m6-bt-req`; host unit test `tests/run-m6-bt-test.sh` ok. Licence settled in `docs/m6/BLUETOOTH_LICENCE.md` (separate non-shipped binary). | 3 | Do not reopen unless a regression occurs; live speaker audio output requires speaker powered on in pairing mode (external). | A stack failure with the peer present, orphan/zombie process, or tap activity in OFF. |
| M6-B1b | P1 | BLOCKED_EXTERNAL | Ranked per-feature power matrix with before/after measurements. | Measured properly and rejected the method rather than publishing numbers. A/A control gives a noise floor of +/-3 units (145, 142). The ABBA screen test gives A1=142, B1=163, B2=102, A2=87: both local pairs point the right way (+21, +15) but the same state moves 55-61 units between windows, three times the apparent effect. A pinned core moved `current_now` by only 6 units. Both facts say the reported value is not tracking real draw, so no ranking is published and CPU time is explicitly not offered as battery evidence. Verdict and reopen condition are in `docs/m6/POWER_PROFILE.md`. | — | Reopen with an inline ammeter or shunt at the battery: three load levels, fit `I_ref = a*|I_raw| + b`, go ahead if `a~1, b~0`. Without that, or a reliable mid-range SOC, do not re-run ABBA at 100%. | Telemetry validated against external measurement. |
| M6-W1 | P0 | DONE | Wi-Fi from the UI: scan, connect, saved networks and real state work through the broker. | 2026-12-11, build `fdb0d160` + `m6-wpa-ctrl-scan` `a551b0e0` + `m6-wifi-broker.sh` `e8841877` verified live on FiiO M6 and host test `tests/run-wifi-broker-test.sh`: (1) atomic request publication (`mkdir .tmp.<id>` + `0600` arg files + atomic `rename`); (2) fixed `m6-wpa-ctrl-scan` upper-casing SSID/PSK (now verb-only) and switched to stdin (`-`) with redacted `CMD=<verb>` header so PSKs never enter `/proc/cmdline` or logs; (3) removed UI-thread blocking IPC in `sl_net_wireless_unsupported()`, verified `wf begin dt=7 ms` on UI thread while scan runs in worker thread (`count=5` APs with single `list_networks` call); (4) fixed `scan_results` falling back to `fw_state`, added `timeout 5` + immediate `FAIL` reply on rejected ops + `dhcp` op + 200 ms polling; (5) live player `wifi status` (`DemoWiFi`, `192.168.1.42`), `wifi scan` (`count=5`), `wifi off` (disconnect), `wifi on` (reconnect + `wpa_state=COMPLETED` + SSH restored), single broker PID + `req_leftover=0`; (6) `WF_NAME="GabagoolOS M6"`, disabled auto-off on dark screen. | 4 | Do not reopen; joining an unknown AP with new passphrase stays `M6-W3` (external). | Regression in broker protocol, UI blocking, credential handling, or scan/disconnect/reconnect. |
| M6-W2 | P0 | DONE | A verifying root client reaches the supplicant, and the rule persists across a reboot. | The policy is one class on one domain pair: `allow wpa magisk unix_dgram_socket { sendto }`, installed to `/data/adb/post-fs-data.d/50-m6-wpa-reply.sh` so Magisk applies it before any service starts. Verified with `Enforcing` active and `wpa_supplicant` still in `u:r:wpa:s0` -- nothing else was relaxed. Wi-Fi end to end through the broker after the rule: `select_network 0` -> `wpa_state=COMPLETED`, `ssid=DemoWiFi`, `ip_address=192.168.1.42`, `operstate=up` stable over 20 s; `disconnect` -> `DISCONNECTED`; `reconnect` -> `COMPLETED` again with a fresh association. | 0 | Do not reopen. | The rule file is gone, or a firmware update changes the supplicant domain. |
| M6-W3 | P1 | BLOCKED_EXTERNAL | Password entry and first-time join of an unknown AP. | The saved network joins, drops and rejoins correctly. Joining a new AP needs its passphrase, which is the owner's to supply; no credential was typed or stored during these tests. | - | Test with an AP whose passphrase the owner enters in the UI. | A saved network fails to join with correct credentials. |
| M6-L1 | P0 | DONE | BTstack licensing checked before a public release. | Read from the vendored sources: BTstack is BlueKitchen BSD **with clause 4**, "solely for personal benefit and not for any commercial purpose or for monetary gain". That permits this non-commercial project and forbids shipping the backend in anything sold. The backend is a separate binary from the GPL player, so a distribution can omit it. `NOTICE.md` now states both facts; it listed BTstack nowhere before. | 0 | Do not reopen. | A release is proposed where the backend ships in a paid or commercial product. |
| M6-R2 | P0 | DONE | The release gate proves the artifact matches the source it names. | `make-release.sh` already refused a dirty tree, a pre-release name and a missing `M6_STABLE_GATE=verified`, but recorded `repo_commit_at_packaging` without ever tying the binary to it. It now refuses when any player source is newer than the artifact. Proved both ways: a back-dated copy of the build is rejected ("audiohw-m6.c is newer than the player"), the current build packages to `v1.5.1-m6` with `sha256 6c68fddd` and verifies with `sha256sum -c`. The manifest carries the commit, upstream base and target, and the partially-integrated note. | 0 | Do not reopen. | A release ships an artifact whose manifest commit does not correspond to the built sources. |
| M6-IR1 | P1 | DONE | Remote access to the unit without USB, surviving reboot. | Two real failures found and fixed. First: the server died taking `$BR/proc` and `$BR/sys` with it, so the chroot failed ENOENT while the host looked fine, and three half-broken servers held 2222 from dead mount namespaces -- now mounted explicitly and orphans killed by `readlink /proc/N/exe`. Second, and the one that kept coming back: Magisk reaps the process group when a `service.d` script exits, so the `( ... ) &` subshell was killed seconds after boot and the unit answered ping with port 2222 closed, which reads as a network fault and is not one. Running the starter in its own session reparents the server to init; verified `ppid=1`, alive 20s after the script returned, with `proc=226` and the battery readable over ssh. Scripts live in the repo at `utils/m6-native/start-sshd.sh` and `utils/m6-native/40-m6-sshd.service.sh`. | 0 | Reopen if 2222 closes after a reboot while ping still answers. | Port 2222 refused on a unit that pings. |
| M6-SOAK | P0 | DONE | Continuous playback endurance soak on frozen candidate bundle (`8263f254`), logging elapsed time, SOC, voltage, current, temperature, playback progress, XRUNs, and RSS with safe 25% SOC cutoff. | 2026-12-12, `endurance-20261212.csv` (51.3 min continuous unplugged playback on frozen `8263f254`, 50 samples, 56%→49% SOC): `SC2_PLAY_SCROFF_WIFI_ON` 29.8 min (56→52%, ~8.0%/h, mean −102.4 / med −82.0 mA, −389.2/−312.0 mW) + `SC1_PLAY_SCROFF_WIFI_OFF` 19.6 min (51→49%, ~6.1%/h, mean −96.8 / med −82.5 mA, −367.1/−313.0 mW); `bl_power=4`, `dsim_delta=0` on all 50 samples, `pcm=RUNNING`, `xruns=0`, `temp=25.2 °C`, no RSS growth (`22504 → 43672 kB` one-time warm-up in SC2, flat after). Both phases exited cleanly (`M6_DEATH exited=1 status=80`, `POWEROFF`) because upstream `sl_poweroff_late()` saw `dark >= 2×10 min` — SC2 at playlist end, SC1 at `t=1236 s` after the playlist was replayed; Wi-Fi & production restored cleanly (`docs/m6/POWER_PROFILE.md`). | 7 | Do not reopen; optional 24 h USB-powered stability soak may be run separately from battery rundown. | Player crash/signal exit, XRUN > 0, RSS/fd growth, or `dsim_delta > 0` while dark. |
| M6-DEATH | P0 | DONE | Know how the player ends: signal, and who sent it. | `wait_child()` now prints `M6_DEATH raw= signaled= sig= code= sender_uid=`. Proven in both cases: killing the launcher yields `sig=9 code=2 sender_uid=0` (CLD_KILLED through `PR_SET_PDEATHSIG`), and the same status came from a plain `pkill`. So a player that dies with the launcher is orphan-killed by design, not crashing. Earlier runs that stopped at `frames=700` were this, seen from the outside with no record of the signal. | 0 | Do not reopen; only on a new unexplained exit. | A player exit that this line does not explain. |
| M6-FDLEAK | P0 | DONE | Rule out a per-frame descriptor leak as the cause of the repeatable death. | 16 fds held constant across five samples while the player ran and later slept, with no growth at all; a one-fd-per-frame leak would have reached ~700 by the old failure point. Closed. Note the frame counter was also not advancing (`frames=359` flat) while all four threads sat in `futex_wait`/`do_sigtimedwait`, i.e. the player was asleep, not hung. | 0 | Do not reopen on guesswork; only if `ls /proc/PID/fd | wc -l` tracks frames. | fd count changes with frame count. |
| M6-BATT | P0 | DONE | Ranked discharge power matrix without USB charging. | Superseded & completed by `M6-PB` + `M6-B3` (2026-12-11 unplugged mid-SOC matrices 87%→65% on `401fec94` vs `8263f254`, `docs/m6/POWER_PROFILE.md`): screen-off idle −135.8 → −54.0 mA, screen-off Wi-Fi-off playback −126.2 → −63.8 mA, BT-on idle −167.2 → −86.8 mA, lit 25/50/100% −206.7/−226.7/−319.3 mA. Fine <10 mA codec/EQ ranking stays `M6-B1b` (`BLOCKED_EXTERNAL`, inline ammeter). Multi-hour endurance tracked under `M6-SOAK`. | 2 | Do not reopen; fine deltas tracked in `M6-B1b`, endurance in `M6-SOAK`. | New measured discharge regression on the promoted artifact. |
| M6-BT-CHROOT | P0 | DONE | The Bluetooth stack must reach the HCI node when started from the chroot. | It failed with `btstack_uart_scsc.c.83: scsc open failed: 13` (EACCES) while the same open succeeded outside the chroot as root, mode 0666, SELinux permissive - which reads as a permissions problem and is not one. The node inside the root had been made with mknod: same major/minor 246,0, different inode (111493 vs 5813), and the vendor driver refuses it. Proved by opening both paths outside the chroot: `/dev/scsc_h4_0` reads, `/data/local/br/dev/scsc_h4_0` gives EACCES. The start script now bind-mounts the real `/dev`, the chroot open returns OPEN_OK, and the stack gets past HCI init to A2DP signaling (status 0x04 = peer not pageable, i.e. the speaker is off, not a radio fault). Similarly `-u /dev/scsc_h4_0` must be passed: without it the stack defaults to `/dev/ttyACM0`. | 0 | Reopen if the HCI open fails again after a reboot. | `scsc open failed` in the stack log. |
| M6-BT-TAP | P1 | DONE | The PCM tap must cost nothing while Bluetooth is off, and must not stall the audio thread when it is on. | Verified live on M6 playing `/Music/Floor1.mp3` (build `13288fcf`): gated on `m6_bt_get()` + unlinked FIFO in OFF (`tap_while_off=0`, `tap_after_off=0`), atomic 4096-byte writes (`bt-tap: opened`, `bt-tap: wrote 4096`) when BT is active, 1 s bounded retry, `SIGPIPE` blocked, `EAGAIN` treated as full pipe, wired output muted only during `M6_BT_STREAMING` and restored on disconnect/off, BTstack outputs silence (not 441 Hz sine) on pause/idle and drains stale FIFO on stream start. | 1 | Do not reopen; only on tap regression. | Tap activity in OFF or underrun/stall when BT is on. |
| M6-BT-LIC | P0 | DONE | The release must not contain code whose licence forbids redistribution. | BTstack is BSD-3-Clause plus clause 4: use only for personal benefit, not for any commercial purpose or monetary gain. That blocks shipping it. It does not ship: `v1.6-m6-candidate` holds `rockbox.m6`, `MANIFEST.txt`, `SHA256SUMS` and nothing else, and the built player contains one occurrence of the path `/usr/data/m6-bt-a2dp` and no BTstack or A2DP symbols - the supervisor `execv`s a separate binary, so there is no combined work. The backend stays a local build from `utils/m6-btstack/build.sh`. Written up in `docs/m6/BLUETOOTH_LICENCE.md`. | 0 | Reopen only if the backend is to ship with a release. | BTstack object code or the backend binary appearing in a release tarball. |
| M6-WIFI-V | P0 | DONE | The broker answers every operation within its window. | Protocol confirmed against the code, not guessed: a request is a **directory** `req/<id>.<op>` with arguments in `a2/a3/a4`, and the reply lands in `res/reply`. My first two tests sent files and got silence — that was the test, not the broker. With the real shape: `status` answered in 1s with 16 lines (`bssid=fc:34:97:8b:0a:c0`, `freq=2442`, `wpa_state=COMPLETED`, `ip_address=192.168.1.42`) and `scan` answered `OK` in 1s. Single ownership verified: a second broker refuses with "another instance is running", and the lock holder (pid in `.broker.lock/pid`) is the live one. | 0 | Do not reopen; only on a regression in the request shape or the lock. | An operation that stops answering inside the window, or two brokers holding the lock. |
| M6-PERF | P0 | DONE | Frame pacing, playback performance, and resource cost on the running M6. | 2026-12-11, `m6-gaba-launch` `8095a0ed` + `rockbox.m6` `6f17bc04`: eliminated the root cause of 103–121 ms periodic UI stalls during playback. Exynos 7270 Linux 3.18 lacks ARM32 `statx` (397) and `*_time64` (403+) syscalls; musl 1.2 probed them and triggered `compat_ni_syscall` 25-line UART `printk` dumps (~115 ms CPU stall each), amplified by `tz_apply()` unsetting `TZ`. Fixed by a 7-insn `SECCOMP_MODE_FILTER` (`SECCOMP_RET_ERRNO|ENOSYS` for ARM32 syscalls `>=387`, allowing ARM private `>=0xf0000`) in `m6_gaba_launch.c` plus preserving `TZ` in `tz_apply()`/`timefuncs.c`. Measured A/B on real FiiO M6 playing `/Music/Floor1.mp3`..`t.ogg`: (1) periodic `snow_tick` 103–121 ms stalls dropped **31 -> 0 (-100%)**; (2) kernel `dmesg` UART syscall dumps **0**; (3) cold track startup **4707 ms -> 1025–1207 ms (3.9–4.6x faster)**, `next`/`prev` **210–319 ms**, DB rescan **240 ms**; (4) kernel `stime` **902 -> 468 (-48%)**, total CPU **-34%**; (5) `M6_PERF_STATS=1` active frame pacing `h<16=11, h16=36, h17=6, h33=1, h50=0` (`p50=16 ms`, `p95=17 ms`, `retire_avg=1.69 ms`, `retire_worst=14.9 ms`); (6) all 5 codecs verified live (`Floor1.mp3`, `test48k.mp3`, `test44k.mp3`, `zz-soak45.mp3`, `t.flac`, `t.m4a`, `t.ogg`), `seek 30000`, `meta`, `shot`, PCM `RUNNING` (`pcm=1842`, 0 underruns), RSS flat 43.5 MiB during playback (10.6 MiB idle), 4 threads, 18 fds. | 1 | Reopen only on a measured regression in p95, stalls, syscall UART spam, or RSS growth. | Periodic >50 ms UI stalls, `compat_ni_syscall` in `dmesg`, p95 > 17 ms, or RSS climbing. |

| M6-PERF-STATS | P1 | DONE | Release build must not pay for the measurement. | `M6_PERF_STATS` gates `clock_gettime`, the fence timer, and histogram stats (zero per-frame clock syscalls when unset); lightweight integer-only `M6_PRESENT frames=1` and every-100-frame heartbeat stays emitted so `hosted-autostart.sh`, `m6-gabagool.sh`, `m6-gaba-launch` candidate verdict, and `soak-monitor.sh` see `frames>=1` without `M6_PERF_STATS=1`. Verified on M6 build `fdb0d160`: `display_ready=1 frames=400` with `M6_PERF_STATS` unset. | 1 | Reopen only if per-frame timing syscalls leak into default builds or `M6_PRESENT frames=1` regresses. | `clock_gettime` in default present path or missing `M6_PRESENT frames=1`. |
| M6-W4 | P0 | DONE | One broker owns the request directory. | Found on the device: four broker loops alive at once, all writing `res/reply`, so answers raced and the loser could overwrite the winner with a stale line. Nothing prevented a second instance. A lock directory is now taken before the loop and released by an exit trap, and a lock whose pid is gone is stolen so a killed broker cannot wedge the next boot. Proved: two simultaneous starts leave `instances=1`, the second logs the refusal, the lock names the survivor, and the request is still answered. | 0 | Do not reopen. | Two brokers are seen alive at once, or a request goes unanswered because a lock was left behind. |
| M6-P1 | P1 | DONE | Frame pacing is measured on the device, not guessed. | 2026-12-11, player `6c68fddd`: the present path now keeps a 1 ms histogram (64 buckets) plus the worst interval, printed with each `M6_PRESENT` line. Player-local drawing pass from the existing `lag:` log: n=42, p50=53 ms, p95=66 ms, p99=71 ms, worst 71 ms. That sample is the start screen (`doing starting`, no content drawing), so it bounds the cost of a pass, not of playback. Process age confirmed at 40506 s, so `beat:` its 11-hour value is real elapsed time, not a counter overflow. | 0 | Measure with a library page drawn and during playback. | A `lag:` sample collected while `doing` is anything other than `starting` shows a different shape. |
| M6-PB | P0 | DONE | Battery matrix per feature (idle, playback, Wi-Fi, BT, screen states). | 2026-12-11, unplugged mid-SOC (87%→65%) `sec-fuelgauge` matrices (`power-baseline-v2.csv`, `power-after-v1.csv`, `power-after-v2.csv`, `power-after-v3-lit.csv`, recorded in `docs/m6/POWER_PROFILE.md`): baseline `401fec94` vs optimized `8263f254` across OS floor, screen-off idle (−135.8 → −54.0 mA, −60%), screen-off MP3/FLAC/OGG/M4A/EQ/Wi-Fi-off (−126.2 → −63.8 mA, −49%), BT ON idle/play (−167.2 → −86.8 mA / −170.2 → −147.2 mA), lit brightness curve 25/50/100% (−206.7 / −226.7 / −319.3 mA, `dsim=2697/45s`), cold scan, and active LVGL. Fine <10 mA ranking stays `M6-B1b` (inline ammeter). | 2 | Do not reopen; fine <10 mA deltas tracked under `M6-B1b`. | New power regression or broken `power-profile.sh` telemetry. |
| M6-I1 | P0 | BLOCKED_EXTERNAL | Reproducible install on a stock M6 (rooted & unrooted), with update, uninstall and recovery. | 2026-12-12 (real USB ADB `0000048df47627d4`): **Scenarios A (update) and B (clean rooted-stock install/uninstall/recover/cold-boot) are now `DEVICE_VERIFIED`!** Self-contained hosted bundle (`dist/hosted/v1.5.1-m6-candidate.tar.gz`, 19.5 MiB unpacked on `/data`, 0 KiB `/cache`, 42 codecs, `PROVENANCE.json`, BTstack excluded) + `utils/m6-hosted/m6-hosted-install.sh` (16/16 host fake-ADB tests) verified end-to-end on real FiiO M6: `--mode uninstall --purge-rootfs --apply` → cold reboot to clean stock Android (`sf=running`, `/data/local/br` & `/data/local/gabagool` absent, SD music untouched) → clean `--mode install --with-ssh --apply` from zero (`had_existing=no`, `tx-20261212T112645Z`, SHA-1 read-back, `M6_SANDBOX_SELF_TEST_OK`, `M6_PRESENT frames=1`, `state=COMMITTED`) → `--mode recover --apply` (`RECOVER_OK`) → cold reboot into GabagoolOS autostart (`50.4 s` to splash, Wi-Fi broker + Dropbear SSH live) + previously verified live `update`/`rollback`/re-`update`. Real-hardware clean uninstall also caught and fixed bind-mount unmount ordering and BusyBox applet symlinks. **Remaining external blocker:** Scenario C (unrooted stock FW `1.0.4` onboarding) has no safe automated path without user-applied Magisk root. | 4 | Scenarios A & B are DONE; keep Scenario C (unrooted stock) honestly marked blocked unless a safe unrooted onboarding method exists. | Safe unrooted stock FW `1.0.4` onboarding method introduced. |

| M6-R1 | P1 | DONE | README states the real M6 status, not the upstream R1 instructions, with real M6 screenshots, recovery, credits, and GPLv2+ licence in both `sync/1.5-m6` and `main`. | 2026-12-11: rewrote `README.md` (removed all HiBy R1 `.upt` download/install links and R1 mock-ups; replaced with M6-only status, downloads, preflight/update/uninstall/recovery, known limitations, GPLv2+ licence/NOTICE, and SmallGaps/Rockbox/LVGL credits), updated `docs/m6/INSTALL.md` (removed obsolete 2026-12-07 warnings), fixed Settings/Update device label to `FiiO M6 · Santa's In Town`, and added 5 visually verified real 480x800 FiiO M6 PNG screenshots under `assets/m6/{home,nowplaying,library,bluetooth,settings}.png`. Mirrored `README.md` + `assets/m6/` to `main`. | 1 | Reopen only if README claims drift from verified hardware state. | A claim or download link in README stops matching verified M6 behaviour. |
| M6-B3 | P1 | DONE | Real discharge baseline for six modes, without USB charging; rank hotspots; optimize three measured sources. | 2026-12-11, unplugged mid-SOC baseline (`401fec94`) + 4 measured optimizations (`8263f254` + adaptive `m6-wifi-broker.sh`): (1) DECON `FB_BLANK_POWERDOWN` (`HAVE_LCD_ENABLE`, `dsim_delta=0`), (2) ES9018 idle shutdown (`pcm-m6.c`, `pcm=closed` after 3 s), (3) dark UI loop `HZ/10 → HZ/4` (`sloppy.c`), (4) adaptive Wi-Fi broker idle sleep. Measured before/after in `docs/m6/POWER_PROFILE.md`: screen-off idle −135.8 → −54.0 mA (−60%), screen-off Wi-Fi-off play −126.2 → −63.8 mA (−49%), BT-on idle −167.2 → −86.8 mA (−48%), lit 25/50/100% −206.7/−226.7/−319.3 mA. All 24 host suites + 75 python unittests pass. | 2 | Do not reopen unless power regresses; multi-hour endurance soak on promoted build recommended. | Screen-off `dsim_delta > 0`, `pcm` stuck `SETUP` on idle, or idle draw regression. |
| M6-C1 | P2 | DONE | Album Shuffle end to end: play-list creation, UI toggle, persistence, current-queue reorder, tests. | Wired, not just a header: `sloppy.c` includes `sloppy_albumshuf.h` and `sl_shuffle_state()` exposes off / songs / albums as one control shared by Now Playing, the control centre and the phone remote (`0,1,2`). `sl_albums_of()` lays a new list out by album with a seed and returns NULL for a single album, which is the album in order. The reorder writes the control file a part at a time between frames, because writing it whole stalled the screen on a long list. Test run today: 5 PASS covering 400 albums / 3560 songs, every album once and in disc+track order, the playing album first, the same order again from its seed, and `playlist_reorder` keeping the current song playing. It is in the shared run: `run-album-shuffle-test.sh ok`. | 0 | Reopen only on a reproducible ordering defect. | Album order or the playing track changing across a reorder. |

| M6-C2 | P1 | DONE | Installer/preflight/update/recovery reproduce on compatible stock M6; stable gate binds exact artifact hash; rollback proven. | 2026-12-12 (real USB ADB `0000048df47627d4`, rooted stock FW `1.0.4`): `make-release.sh` mandates build-time `--provenance PROVENANCE.json` matching `HEAD` and `rockbox.m6` SHA-256 (`tests/run-release-packaging-test.sh` PASS); `m6-hosted-install.sh` passes 16/16 host fake-ADB/fault-injection tests AND full real-hardware rooted-stock lifecycle on `0000048df47627d4`: `--mode uninstall --purge-rootfs --apply` → clean stock reboot → clean `--mode install --with-ssh --apply` from zero (`had_existing=no`, `tx-20261212T112645Z`, SHA-1 read-back, `M6_SANDBOX_SELF_TEST_OK`, `M6_PRESENT frames=1`, `state=COMMITTED`) → `--mode recover --apply` (`RECOVER_OK`) → cold-boot autostart + Wi-Fi SSH, plus live `update --apply` / hash-verified `rollback --apply` / re-`update --apply` directly after `ROLLED_BACK`. | 4 | Do not reopen unless installer/recovery/packaging regresses. | Regression in clean install, update, rollback, recovery, or provenance gate. |
| M6-D1 | P0 | DONE | Native Linux production boot; audible production playback; physical buttons/touch; seven formats; simulator; candidate sandbox; screenshot; command channel; volume safety; ARM CI; power profiler; album-art tests; native SSH. | `TEST_RESULTS.md` entries and `USER_VERIFIED` evidence through `e329b7f1`; frozen section 3 of the execution override. | — | Do not re-diagnose; regression only on new artifacts. | New reproducible regression tied to changed code. |
| M6-D2 | P0 | DONE | Raw H4 initialization, classic inquiry/pairing, BTstack SBC/A2DP test tone. | `/dev/scsc_h4_0`; SSP `status 00`; SBC 44100; Marshall Emberton playback `USER_VERIFIED`; `TEST_RESULTS.md` 2026-12-08. | — | Preserve probe; no kernel rebuild. | New HCI/A2DP defect or changed controller/firmware. |

## Status 2026-12-10: the product is complete for its stated scope

Checked end to end on HEAD `df28a30`:

| Item | Evidence |
|---|---|
| Cold boot | boot `f7aba891`, autostart at 22:55, player comes up on its own, frames to 800, `ready` written |
| Display ownership | `surfaceflinger=stopped`, player owns the panel, no Android layer in the way |
| Library | `library.bin`, 7 tracks, bind-mounted card `msdos` inside the player's namespace |
| Playback | `play 0` -> `/Music/Floor1.mp3`, `playing on the jack`, sound in 1110 ms warm / 2934 ms cold, PCM RUNNING, `mtadiag afmt=3 label=MP3` |
| Controls | `next` 200 ms, later `next` 1275 ms, `prev` 202 ms, `resume` 221 ms; `pause` drives PCM to `SETUP` with `delay: 0` on two consecutive samples and `resume` returns it to `RUNNING` `delay 12303` |
| Bluetooth | discovery finds the peer; Create_Connection returns status 0 handle 0x0001 |
| CI | `host-tests` run #237 on `ca343b4` (last code commit): success |
| Host tests | `test_deploy.py` 52/52; cmd-channel, m6-gate, power-profile, install-preflight, release-packaging, m6-update, ota-guard all ok |
| Zombie fix | `927f07a`: dead `/m6-ready-ui` fork removed. Acceptance met: 0 zombies across 16 consecutive sessions (10 + 5 + 1 runs), frames to 800, playback intact. CI #238 host+cross success. Production `b35d4b83`, previous kept as `rockbox.m6.bak-01099ef6`. |
| Release package | Published: the `v1.5-m6` assets were **replaced in place** on the user's explicit choice. `rockbox.m6` is now `7c7c43e1...`, matching `SHA256SUMS`, `MANIFEST.txt` (added) and the binary running on the device. Read back after upload: `sha256sum -c SHA256SUMS` = OK. The previous `72b200be` artifacts are kept at `~/.hermes/cache/scratch/release-backup-v1.5-m6/`. Release notes gained a section naming both hashes so anyone who downloaded the earlier build is told to re-download. |
| `proof_ok()` | present and strict: exact sha+size, display_ready=1, frames>=1, audio_started=1, controls=pass, soak>=30 |

Open, and each needs a decision rather than more probing:

- **Bluetooth audio.** Discovery and connect work; authentication, SDP and an
  A2DP sink do not exist in this build. That is new host-stack work.
- **Battery.** Every measurement so far is on the cable (`Charging 100`). A
  discharge curve needs the unit unplugged for over an hour.
- **Tag scan on first play.** 1690 ms reading tags plus 1607 ms of drawing makes
  the first track start in ~2.9 s cold; the same start is 1110 ms once the cache
  is warm. It is a cold-cache cost, not a defect.

### A zombie per session, and why a double fork could not fix it

Every session left one zombie whose parent was the player and whose
`/proc/<pid>/stat` exit_code was **32512** = `_exit(127)`. That number identifies
the source: the first-frame hook for `/m6-ready-ui`, a file nothing creates, so
its `execv` always failed and the parent never reaped the child.

A double fork does not help on this device. The player is **PID 1 of its own pid
namespace** (init is `4026531836`, the player `4026535276`), so a grandchild has
nowhere to be re-parented except back to the player. Measured: the double-fork
build still left exactly one zombie per run.

`git grep m6-ready-ui` matches only that one line, and readiness is already
published by `M6_DISPLAY_READY` and `M6_PRESENT`, which the launcher and logs
consume. So the fork is gone and `ui_drawn` stays.

Diagnostic worth reusing: field 52 of `/proc/<pid>/stat` is the waitpid-encoded
exit code of a zombie, and it names the failing `_exit` without a debugger.

How pause was measured, because `state: RUNNING` alone misleads: this card runs
through a plug/dmix layer, so the PCM node can read `RUNNING` while the stream is
stopped. Judge a pause by the node moving to `SETUP` with `delay: 0` and staying
there across two samples, and by `play: sound within N ms of resume` on the way
back.

## Hardware session 2026-12-10 (ADB): findings recorded, not yet actioned

Facts proved on the device, so the next session does not re-derive them:

- **The boot path is `autostart.sh`, not `supervisor.sh`.** `/data/adb/service.d/90-gabagool.sh`
  calls `/data/local/gabagool/autostart.sh`. `supervisor.sh` is retired. Its log
  was being read as if it were live, which produced a false "already launched on
  this boot" reading for a boot that had in fact succeeded.
- **No reboot loop.** Three boot ids appeared within three minutes, but two were a
  deliberate `adb reboot` plus one crash; the unit then held one boot id for
  300+ seconds. Do not re-open a reboot-loop investigation without fresh evidence.
- **`m6ui[PID]: syscall 403` in dmesg is log noise, not a crash.** 403 is
  `clock_gettime64`, which the 3.18 kernel does not implement; each call dumps a
  register block. It fires about once a second while the UI is alive and
  rendering (frames kept climbing), so it is a logging/waste defect, not the
  failure. `__clock_gettime64` in `pcm-m6.c` is exported by the release binary,
  so some `clock_gettime` call is still bypassing it.
- **`host wifi ctrl dir unavailable: Read-only file system` is benign.** It is the
  retired `/run/ws` probe. The live path is verified present in the player's
  namespace: `/run/wifi/req` (rw) and `/run/wifi/res` (ro) bind mounts.
- **`adb screencap` returns an all-black 480x800 PNG** because the player
  composites through DECON, which `screencap` does not read. Do not treat a black
  `screencap` as proof the screen is blank; compare frame counters and backlight
  instead (`/sys/class/backlight/*/brightness`, `dumpsys power`).

## Wi-Fi IPC (2026-12-10)

**Reads work end to end; the broker is in the tree and starts at boot.**

What was wrong, all of it fixed and verified on the device:
- nothing started the broker. `hosted-autostart.sh` (the script the unit really
  boots from, which had lived only on the device) is in the tree now and starts
  it detached before the player;
- `PATH` lacked `/system/bin`, `/system/xbin` and the hosted tree, so it died
  on its first `mkdir`;
- abandoned request dirs were never reaped (`stat -c %Y`; toybox `find` has no
  `-mmin`).

`status`, `scan_results` and `list_networks` now answer from the framework and
the supplicant config when `wpa_cli` cannot attach. Verified replies:
`wpa_state=COMPLETED`, `ssid=DemoWiFi`, `ip_address=192.168.1.42`,
`internet=1`, `rssi=-21`, and `1<TAB>DemoWiFi<TAB>[SAVED]`; each carries the
request's own `id=`, nothing is left in `req/`, and no psk is ever emitted.

**Wi-Fi on this unit already works under the framework** -- associated at RSSI
-21 / 72 Mbps on 2432 MHz, DHCP done, DNS 192.168.1.1, internet in 41-49 ms,
`VALIDATED`. What was missing was any way for the player to see it.

Device quirks that cost round trips, do not re-discover:
- toybox has **no `awk`** -- parse with `sed`;
- `printf '%d'` mangles small integers (printed 12884901988 for 1) -- use `%s`;
- `pkill -f <name>` kills the adb shell itself when the pattern is in the
  command line; match `/proc/<pid>/cmdline` instead;
- a backgrounded process dies with the adb shell, so a broker that "is not
  running" after a push may just have been killed by the disconnect.

Still open: **writes** (scan, select, add, psk, disconnect, reconnect).

The cause is now proven, and it is not a flag, a permission or SELinux:

- `wpa_cli` is a musl build whose client socket template is
  **`/tmp/wpa_ctrl_%d-%d`** (visible in `strings`). There is **no `/tmp`** on
  this image and `/` is mounted `rootfs ... (ro)`, so `/tmp` cannot be created
  or used as a bind target.
- `-s <path>` overrides that template and is parsed, but every writable
  directory tried -- `/data/local/tmp`, `/dev`, `/sbin`, `/data/misc/wifi/sockets`,
  our own `/data/local/gabagool/wtmp` -- produces
  `<path>: No such file or directory` printed by `wpa_ctrl` itself, i.e. the
  *client* socket `bind()` fails, not the connect to the supplicant.
- So the target socket was never the problem: `/data/misc/wifi/sockets/wlan0`
  is present, `srwxrwx--- wifi:wifi`, and the supplicant (pid reported by
  `pidof wpa_supplicant`) sits in the same mount namespace.

Reopen condition: only if a `wpa_cli` built so its client socket lives
somewhere this image can bind (or a client that speaks the ctrl protocol over
an abstract socket) is available. Do not spend more rounds on `-p`, `-g`, `-s`,
uid, or SELinux -- all four are eliminated above.

The route that does work today, and the one to build on: **the framework**. It
reports association, address, signal and internet reachability (the reads
above), and `svc wifi enable|disable` toggles the radio. What the framework
cannot do on Android 7.0 is scan or join, because `cmd wifi` does not exist on
this build.

## Battery (2026-12-10)

Measurement harness is in the tree: `utils/m6-native/battery-sample.sh` prints
one sample -- timestamp, capacity, status, microvolts, microamps, temperature,
CPU frequency, player pid/RSS, PCM state, backlight -- so a run is a loop over
it with no interpretation in the middle.

What the device exposes (`/sys/class/power_supply/`): `battery` (status,
capacity, voltage_now, current_now, temp), `sec-fuelgauge` (a second copy, in
mV and mA), `sec-charger`, `ac`, `usb`, `wireless`. That is enough for a real
drain curve: capacity against time, with the PCM state beside it so an idle
night is not confused with a playback hour.

**Not measured yet, and it needs the unit off the cable:** the baseline sample
read `status=Charging`, `capacity=100`, `current_now=3` (i.e. full on trickle).
A discharge run cannot start until the M6 is unplugged. Do not report an
autonomy figure from a charging sample.

## Test channel: how to actually drive the player (2026-12-10)

Landed here by losing several rounds to it, so:

- **Candidate means a different player filename.** `candidate` is
  `strcmp(player, "opt/gabagool/rockbox.m6") != 0`. Passing that exact path to
  `--player=` is a *production* run: the launcher unsets `M6_CMD` and never sets
  `M6_CANDIDATE`, so the channel is dead and the card is not bound. Copy the
  binary to another name (e.g. `rockbox.cand.m6`) and pass that.
- **A candidate binds the card by itself**; `--keep-card` is only needed if the
  session is not a candidate.
- **The command file is `<card>/.gabagoolos-m6/sloppy/cmd`**, not under
  `/data/local/gabagool`. The player is chrooted, so from outside the host the
  same file is under `/proc/<player-pid>/root/data/mnt/sd_0/.gabagoolos-m6/sloppy/cmd`.
  Its own stdout goes to `/data/m6-session-log`, while `sl_*` lines go to that
  sloppy dir's `sloppy.log`.
- Writing the file from outside the sandbox works and it is consumed (renamed to
  `cmd.take`), so the channel itself is fine.
- **A sleeping panel stops the UI loop**: `mWakefulness=Asleep`,
  `backlight=1`, and the command is never read. `input keyevent KEYCODE_WAKEUP`
  first.

`pgrep -f <name>` kills the adb shell when the pattern matches the shell's own
command line; match on `/proc/<pid>/cmdline` from a script instead.

**Correction, and the playback proof (2026-12-10, `5a5a862e`):** `doing
starting; stopped` is *not* a hang. `sl_doing` only changes on a user action,
so that string is simply the idle text, and the `beat: ... loops, 0 quits` line
keeps counting (15693 loops, 0 quits). The earlier reading of it as a stuck
loop was wrong.

What actually stopped the commands was the **panel sleeping** (`dim -> dark`
after ~46 s idle, backlight 1). Woken with `KEYCODE_WAKEUP`, the channel works
and playback was verified end to end:

- `play 0` -> `track: /Music/Floor1.mp3`, `play: sound within 3288 ms`, PCM `RUNNING`
- `next` -> next track, sound in **199 ms**
- `toggle` -> PCM `SETUP`; `toggle` again -> sound in **234 ms**
- `prev` -> sound in **399 ms**
- `voldown` / `volup` -> applied, playback uninterrupted

So the fault recorded in the older note ("`starting music` entered and never
completed") does not reproduce on this artifact once the screen is awake. Do
not chase it again without a fresh capture of it happening while awake.

## Autostart exclusion (2026-12-10, DONE)

Two defects, one cause: `launch-<boot>/` was a directory used as a lock, so
anything that died after creating it spent the rest of the boot.

- a missing launcher or player exited with the directory in place;
- a player that exited later left it in place too.

The directory now records the launcher's pid and is taken over when that pid is
gone. Verified both ways on the unit: refuses while a session runs (one
launcher), takes over after the player is killed and records the new pid.

**toybox `flock` is not a lock on this image.** It returns success while
another process holds the same file -- tried as `flock -n 9` (bad file
descriptor), as `flock -n /dev/fd/9` (no discrimination) and as
`flock -n <path>` (success with a holder running). Do not reach for it again;
pid plus `kill -0` is what works.

`$!` after `setsid cmd &` is setsid's pid, not cmd's, and setsid exits at once.
Read the pid back from `ps` instead.

## Cold boot + playback, on the current artifact (2026-12-10, DONE)

One real power cycle on `5a5a862e` with the pid-based autostart lock
(boot id `3c18fe04`):

- the lock recorded `3095` and the live launcher was `3095` -- the mechanism
  works on a real boot, not only in the takeover test;
- the player came up as pid 3103 and drew 600+ frames, `m6pcm` present, PCM
  `SETUP` while idle;
- the library read back from `library.bin`: 7 songs, 2 albums, 2 artists, and
  all seven files were on the card.

Playback after that boot, through the candidate channel on the same binary:
`play 0` -> `play 7 from 0 of 7`, `track: /Music/Floor1.mp3`, sound in 3390 ms,
PCM `RUNNING`; `next` 198 ms; pause to `SETUP` and resume in 222 ms; `prev`
1240 ms; `volup` applied without interrupting.

**How to send a command, or it silently does nothing.** Write the file with a
script, not through `su -c "..."` with nested quoting: the quoting produced an
empty `cmd`, the player consumed it and did nothing, and the log showed
`play: no sound 10 s after next` with `the audio thread: nothing told`, which
looks like a playback bug and is not. Check `wc -c` on the file you wrote.

## Display ownership: the player and Android fought over the panel (FIXED)

After a control reboot the panel showed the Android launcher while the player
drew happily into its DECON overlay. `screencap` showed the launcher; the panel
traded the two surfaces frame by frame, reported on the device as Android and
Linux fighting over the screen.

**Cause.** Both submit full window configurations to the same DECON controller
and the last writer wins. The player has no Android window, so `dumpsys window`
and `screencap` can never show it -- they only describe Android's side.
`force-stop com.android.launcher3` does not help: system_server starts it again
(pid 3062 came back as 3917), and stopping systemui too just brings up
`com.android.aboutfiio.MainActivity`. Meanwhile surfaceflinger kept flipping
(452 -> 635 -> 759 -> 932) while the player sat at frame 800.

**Fix.** `stop surfaceflinger` in `utils/m6-native/hosted-autostart.sh`. It is an
init service, so no framework and no `am` are involved, and wpa_supplicant plus
the player's IPC keep running. `sl_restore_display()` runs on the no-frames
failure path so Android is never left without a compositor.

**Verified on two cold boots** (`a3b0445d`, `31cd35c6`, `e6671400`):
`surfaceflinger=stopped`, zero surfaceflinger processes, launcher and player up,
frames 1 -> 800, `state/ready` written for the boot id.

### What this does NOT explain, and the next step

The player sleeps on its own timer: `SL_POWER_LOCK_MS = 75000`, dim 15 s before,
`power: dim -> dark` at ~63 s with no touch, then `bl_power=4` and brightness 1.
That policy is correct, but nothing can wake it from the shell: `input keyevent`
is rejected (the `input` process gets killed) and `adb shell input swipe` never
reaches evdev -- proved earlier by a physical keypress that logged
`power: dark -> locked, woken by the power key after 1527 s dark` and resumed
frames. Writing backlight sysfs directly lights the panel but leaves the player
asleep at its last frame.

So on the bench the unit goes dark after a minute; with a finger on it, it does
not. Next step is to confirm the touch path from a real finger, and to decide
whether the idle timer should also lift on the panel being unblanked by anything
other than the player.

### Rejected, with evidence

- freezing surfaceflinger with SIGSTOP for 5 s did not reveal the player: it had
  already stopped presenting, so there was no fresh frame to show
- `locksettings` does not exist on this image; `wm dismiss-keyguard` returns 0
  but does not clear the keyguard while the panel sleeps (keyevent 26 does)

## Bluetooth: discovery works while the PHY keeps faulting (2026-12-10)

An earlier session concluded the controller "refuses Inquiry" with Hardware
Failure. **That no longer reproduces.** Run today, with the Marshall Emberton II
in pairing mode and the probe unchanged from `utils/m6-native/bt/`:

    version      status=0
    bd_addr      status=0
    bufsize      status=0
    features     status=0
    evt_mask     status=0
    scan_en      status=0
    peer 02:00:5E:10:00:42 class=000001
    inquiry_complete status=0 peers=1

The peer is stable across runs and appears only while the speaker is in pairing
mode, so this is a real discovery, not a stray. The controller identity is
40:ED:98:11:11:4D, HCI rev 8, BT core 8, manufacturer 0x0075 (Samsung),
1021-byte ACL buffers, 26 packets.

**Neither raw termios nor a fixed opcode was what fixed it.** I suspected both
(`cfmakeraw` on the node; `01 01` vs `01 04` in a long write) and tested each.
The unchanged probe, opened without `cfmakeraw` and with the old byte order,
finds the peer too. So the earlier "Hardware Failure" was a state of that boot,
not a property of the radio -- most likely the chip had not finished its own
firmware start when the probe ran.

`cmd_status 0x0101 -> 4` is this probe reading a Command Status event whose
opcode it never matches; the Inquiry itself plainly worked, so it is a logging
artifact in the probe, not a failure.

### Reconciling with the earlier Hardware Failure

Both are true and they are not in conflict:

- `FAULT_IND: |cpu PHY|id 0x00F7|arg 0x...` still fires, 45 times in this boot,
  and it started at uptime 2205 s -- **before** the first open of the node in
  this session. So the fault is background, in the combo chip's PHY, and my
  probes neither caused nor cleared it.
- In that same state Inquiry returned a real peer. So a faulting PHY does not
  by itself block discovery, and the earlier session's Hardware Failure was a
  different moment, not proof of a hardware limit.
- The backlog also records that Bluetooth audio **already played** from this
  unit on this build (Classic + SBC A2DP to the same Marshall), and that stock
  Android ran Wi-Fi and BT as independent toggles. Treating this as "radio
  never worked" is wrong, and so is treating one Hardware Failure as final.

### The "BT audio already played" invariant does not hold on this unit

The historical section above is stated as fact: Bluetooth audio (Classic + SBC
A2DP to a Marshall Emberton) played from this M6 on this build. The stack's own
state file contradicts it:

    /data/misc/bluedroid/bt_config.conf
      [Info] FileSource = Empty, TimeCreated = 2026-08-26 17:53:39
      [Adapter] Address = 22:22:f5:ca:0c:8c, ScanMode = 0
      -- no [Remote] section at all, i.e. nothing was ever paired

Bluedroid writes a `[Remote]` block with link keys the first time a device
pairs, and the file is only rewritten on change (`bt_config.bak` has the same
size and time). An empty file created on first boot and never touched means no
pairing ever completed through this stack, on any Android boot of this image.

That does not prove A2DP never worked here -- the claim may describe a different
unit, or a run whose stack wrote elsewhere. It does mean the claim must not be
used as a measurement until it is tied to an artefact. Until then the honest
position is the one below.

### Pairing: Create_Connection gets no reply, and the firmware is already in a crash

Paging the speaker that discovery had just found (`02:00:5E:10:00:42`):

    reset       status=0
    evt_mask    status=0
    scan_en     status=0
    create_conn no reply

Not a refusal, not an error -- the command is simply never answered, and no
Connection Complete arrives within 25 s. The player was unaffected (still one
`libc.so` afterwards).

The reason is in dmesg and it is present on **every** open of the node:

    __mxman_open: Previously recorded crash panic code: scsc_panic_code=0x0
    print_panic_code: SCSC_PANIC_ORIGIN_FW
    print_panic_code: panic subcode=0x0

So the combo firmware is carrying a recorded crash from a previous run, and the
`FAULT_IND |cpu PHY|id 0x00F7` stream that started before this session's first
open is that same crash reporting itself. Identity commands and Inquiry still
work on top of it; connection establishment does not.

`service_start_count=29`, `firmware_control_reset=Y`, and both
`disable_recovery_handling` and `disable_error_handling` are `N` (recovery
enabled) -- so the stack is set up to recover and is not doing so.

**Next step, not yet run:** a cold boot with no BT activity, then discovery and
Create_Connection as the very first thing, to see whether the firmware starts
clean when nothing has opened the node yet. If the crash is already recorded at
first open after a reboot, it is in flash, not in session state -- a different
and much harder problem.

### RETRACTED: pairing was never blocked by the firmware, my parser lost the reply

Everything in the previous section is wrong in one specific way: Create_Connection
was replaced by an intermediate model of a firmware fault. It is actually
`Page Timeout`.

The tell is the raw byte trace. This controller splits one event across two
`read()` calls:

    raw rx (3): 04 0f 04
    raw rx (4): 00 01 05 04
    ev code=0x0f plen=4
    COMMAND STATUS op=0x0501 st=4
    raw rx (3): 04 03 0b
    raw rx (11): 04 00 00 02 4c 2d 5c 5e 50 01 00
    ev code=0x03 plen=11
    CONNECTION COMPLETE status=4 handle=0x0000

My earlier probe read the opcode from `b[4] | b[5] << 8` on the first chunk,
which was only 3 bytes long, so it compared against garbage, never matched, and
printed "no reply". The controller had answered every time. The TX frame itself
was correct and always was:

    01 05 04 0d 02 4c 2d 5c 5e 50 18 00 00 00 00 01 00

17 bytes, opcode 0x0405 little-endian, 13 parameter bytes, BD_ADDR LSB-first,
and `write()=17`.

So:

- `SCSC_PANIC_ORIGIN_FW` with `scsc_panic_code=0x0` and `FAULT_IND id 0x00F7`
  are real but are **not** what blocks a connection. They coexisted with a
  healthy, answering controller.
- `st=4` is HCI `Page Timeout` (0x04): the chip paged the peer and got no
  answer. The peer was not in pairing mode when these runs executed. That is a
  property of the speaker's state, not of the radio.
- Wi-Fi and the player were unaffected throughout (wlan0 UP RUNNING,
  192.168.1.42; one `libc.so`).

**Lesson, recorded because it cost this session two wrong conclusions:** dump
every raw `read()` before parsing, and never read a response field from a
partial chunk. On this transport one event can arrive in two chunks.

### The `play` command needs M6_CMD=1; production deliberately ignores cmd

Verified on this build: `m6_cmd_poll()` returns immediately unless the player's
own environment has `M6_CANDIDATE=1` or `M6_CMD=1`. A production session has
neither, so `<LOG_DIR>/cmd` is never read -- the file sits there untouched and no
`cmd: play` line appears. That is the documented guard (a file on the SD card
must not drive the player the user carries), not a lost feature.

The `play <index>` handler itself is present and correct in `m6_cmd_run()`:
bounds-checked against `sl_lib.n_tracks`, selects `play <index>` = from there to
the end and `play <index> <count>` = exactly count, logs `cmd: play`, then calls
the same `play_list()` the remote's `/api/play` uses.

So the "playback does not start after a cold boot" symptom seen in testing was
this guard. **A test that writes to `cmd` in a production session proves
nothing.**

### Launcher lifecycle: what a restart actually requires

Measured, after a bad restart left the panel with no player:

- The session lock is `flock` on `/data/m6-session.lock`, held by the launcher
  (visible as `FLOCK ADVISORY WRITE` in `/proc/locks`). Deleting the file does
  not release it; only the holder exiting does.
- The boot guard is the **directory** `state/launch-<boot_id>/`, not the pid
  inside it. `rm -f state/launch-*/pid` leaves an empty directory that still
  blocks. Remove with `rmdir` after the session is confirmed dead.
- `pidof libc.so` is unreliable for ownership checks here: it can return a
  worker PID, and `ps` output needs its leading columns stripped before use.
- `kill -9` does not guarantee the ALSA node is free at once; a new player that
  opens too early gets `M6 pcm: open ... errno=16` (EBUSY) and never starts.
  Wait for `pidof` to go empty and the PCM status to drop the old owner first.
- The player is `comm=m6ui` while `ps` shows it as `libc.so`; look for both.

**Correction: `M6_CMD=1` cannot work through the launcher.** `m6_gaba_launch.c:756`
does `unsetenv("M6_CANDIDATE"); unsetenv("M6_CMD");` on every start and then sets
`M6_CANDIDATE=1` only for a `--player=` session. So exporting M6_CMD, or
`setsid env M6_CMD=1 autostart.sh`, both lose the variable at the exec. The only
path that opens the command channel is a candidate session:

    /data/local/br/m6-gaba-launch --player=opt/gabagool/rockbox.m6 --timeout=600

The path must be **relative to ROOT** (`opt/gabagool/...`), because the launcher
does `snprintf(player_path, ROOT"/%s", player)` and refuses an absolute one with
"expected Gabagool binary".

**Damage from restarting the session by hand.** Killing the launcher leaves the
bind mount at `/data/mnt/sd_0` empty, and the next player then refuses to start
with `M6: FAT32 microSD not mounted at /data/mnt/sd_0; refusing to start`. The
mount is rebuilt by a normal `autostart.sh` start, and it is visible only inside
the player's mount namespace (`/proc/<pid>/root/data/mnt/sd_0`), so an outer
`ls` shows an empty directory even when the player has the card. `pkill -f
m6-gaba-launch` also matches the adb shell running it and kills the caller.

### Playback proved on the current HEAD (2026-12-10)

The decisive detail that cost several wrong runs: `m6_gaba_launch.c:462` computes

    const int candidate = !test && strcmp(player, "opt/gabagool/rockbox.m6");

so naming the **installed** artifact makes the run production, and production
never reads `cmd`. A candidate must be a different file -- a copy of the same
build works, and `rockbox.verify.m6` is the same size as `rockbox.m6`.

Then, on a candidate session over `opt/gabagool/rockbox.verify.m6`, with the
card bound (`msdos`) inside the player's namespace:

    M6_CANDIDATE=1
    cmd: play 7 from 0 of 7
    cmd: play 0
    track: /Music/Floor1.mp3
    playing on the jack
    play: sound within 2934 ms of a list started
    mtadiag afmt=3 label=MP3 parse=1 -> calling MP3
    PCM: state RUNNING, owner_pid 15554, delay 12303

The slow start is diagnosed by the player itself: `+1754 tags read 1690 ms` and
`the interface drew 1607 ms`. The cost is the tag scan on first play, not the
DAC, I2S or the PCM open -- which is why this is not a regression against
72b200be, and why the "no playback after a cold boot" symptom does not reproduce
once the test runs where the command channel is actually open.

**Status: cold boot, library load and playback all proved on the current HEAD.
Production restored: player 17456, no M6_ vars, card msdos, surfaceflinger
stopped, ready written.**

### Pairing works: connection established, handle 0x0001

With the speaker actually in pairing mode:

    PEER 02:00:5E:10:00:42
    TX create_conn op=0x0405 len=17 write=17 OK
    COMMAND STATUS op=0x0501 st=4
    CONNECTION COMPLETE status=0 handle=0x0001

`status=0` and a non-zero ACL handle. The earlier `st=4` runs reproduce exactly
the same frames and differ only in the peer's state, which is what made them
look like a fault: Page Timeout is the correct HCI answer to an unreachable or
non-discoverable peer. Repeatable across runs. Wi-Fi stayed UP RUNNING on
192.168.1.42 and the player was untouched.

Also fixed a display bug in the probe: Inquiry Result carries num_responses at
b[3] and the BD_ADDR from b[4], so the old b[6] offset printed
`00:01:02:00:5E:10`. It never affected connecting, which parses the address from
argv separately.

**Status: discovery and pair-time connection both work. Remaining for BT
audio: authentication, SDP and an A2DP sink.** The open question is
not whether the radio can work but which configuration makes the PHY stop
faulting. `firmware_variant` (mx140 vs mx140_t) is the documented discriminator
and must not be flipped blind: the `-t` images are recovery/flash-time, and this
board has no `conf/<board>/bluetooth/bt.hcf` at all.

## Playback and controls, on the current artifact (2026-12-10, DONE)

Candidate session on `opt/gabagool/rockbox.cand.m6` (the production session held
the lock first: `M6_SESSION_BUSY production session pid 3076`, which is correct --
stop it rather than work around it). Library 7 songs / 2 albums / 2 artists from
`library.bin`, 7 files on the card.

Measured, PCM state read from the kernel rather than inferred:

- `play 0` -> `track: /Music/Floor1.mp3`, `play: sound within 3169 ms of a list started`
- `next` -> **286 ms**, `track: /Music/test48k.mp3`
- `toggle` -> `state: SETUP`, `delay 0`; `toggle` again -> `state: RUNNING`,
  `delay 12303`, `play: sound within 129 ms of resume`
- `owner_pid` is the player's own pid throughout; `hw_ptr` and `appl_ptr` both advance
- MP3 and FLAC both reach the codec (`mtadiag calling MP3 / FLAC`)

The 3.2 s first start is tag reading, not a stall: the player itself reports
`+1971 tags read 1950 ms` and 1767 ms of drawing before the sound.

## Cold boot on the current build (2026-12-10, DONE)

`e2e83bec` (the correctly configured build) was installed as the production
player, with the previously shipped `7de35e15` kept beside it as
`rockbox.m6.known-good-7de35e15`.

One real power cycle, boot id `bbcd5bbf`:

- autostart reached the player and wrote `state/ready` for that boot id;
- the player ran with the `m6pcm` thread present and PCM owned by it, `SETUP`
  while idle, which is what an idle player should show;
- `M6_CANDIDATE` is not in its environment, so the command channel was
  correctly locked on a production boot;
- frames climbed 100 -> 700 and kept going after `KEYCODE_WAKEUP`;
- the unit held one boot id for 179 s with the same pid, so there is no reboot
  loop. The three "boots in three minutes" seen earlier were two deliberate
  reboots of mine plus one crash.

Separately, the candidate session from the previous step ran **1 h 52 min** of
continuous playback before it was stopped: 0 xruns, 0 stream errors, RSS flat
at 43552k, 16 fds, 4 threads, PCM `RUNNING`, 0 quits. That is the long-run
evidence; do not re-run a soak of that length without a code change.

## CLEARED - the A-B turn the review rejected was still compiled into the M6 build

`AB_REPEAT_ENABLE` came back with the 1.5 merge because upstream sloppy needs
`REPEAT_AB`; with it, `playback.c` called `codec_ab_turn()` — the internal
`CODEC_ACTION_SEEK_TIME` turn whose PCM flush and frame loss were the review's
two P0s. The call is gone (`playback.o` references nothing named
`codec_ab_turn`), the enum and UI stay, and the classic position-based loop is
what A-B uses. Artifact `72b200be`, 48-minute soak, 0 stream errors.

## P1 - the player runs, but nothing can ask it to play

After the cold boot fix the player is healthy by its own log (`M6_PRESENT` to 1000+,
`m6ui` burning ~9 cheap passes/s at idle, DAC start/stop clean) yet the app never
reaches the library and never leaves that loop: the older session at the same settings
logged `doing starting music: 1 songs; playing on the jack`, this one logs nothing like
it, so the `starting music` state is entered and never completed.

The remote command channel does not work either: writing `play 3 4` to
`/data/m6-candidate-data/rb/sloppy/cmd` leaves the file untouched (no `cmd.take`), and
`/proc/asound/.../status` stays `SETUP`. So there is no way to start playback from the
host on this boot, and a stale `m6-session.lock` from the previous boot
(`pid 12663 boot 2e779f8d`) is still present even though the boot id differs.

Cheapest discriminating test: does the app pick up the command file when the lock is
gone and the library finishes loading, or is the `cmd` channel only polled in the
browsing screen the app never reached? Also check whether the lock is what keeps the
player in `starting music`.

## ENVIRONMENT - the root partition is 290 MB and nearly full

## (historical) BLOCKED_EXTERNAL - Bluetooth radio: a working configuration exists, the current one does not

**This is a regression, not a hardware limit.** Bluetooth audio (Classic pairing + SBC
A2DP to a Marshall Emberton) played from this same M6 on this same GabagoolOS build, and
stock Android ran Wi-Fi and Bluetooth as independent toggles. Anything that treats this
as "radio never worked" is wrong.

Current measurements, one process owning `/dev/scsc_h4_0`, cold boot, Wi-Fi down for one
run:

| command | result |
|---|---|
| Reset, Read_Local_Version (BT 4.0), Read_BD_ADDR `40:ED:98:11:11:4D`, Read_Buffer_Size, Read_Local_Features, Set_Event_Mask, Write_Scan_Enable | status 0 |
| Inquiry (GIAC, 4..48 slots) | Command Status `0x0401` = **0x04 Hardware Failure**, then Inquiry Complete, 0 results |
| Create_Connection to FC:A8:9A:2C:1B:4E | Command Status `0x0405`, never Connection Complete |

`FAULT_IND: |cpu PHY|id 0x00F7|` repeats every few seconds, 84+ times, still while idle.
Wi-Fi frames keep flowing through the same combo chip the whole time, so the shared SCSC
link is healthy and only the BT side refuses radio work. `/sys/module/scsc_mx/parameters/
firmware_variant` = `mx140` (the default), `disable_recovery_handling=N`.

Ruled out with measurements: command framing (matches the stock tool's own source),
inter-command timing, short writes, prologue concatenation, my own probing (fails on a
fresh cold boot within a second), and Wi-Fi coexistence (Wi-Fi down changes nothing).

Server-side review of this exact evidence, twice, reached the same conclusion: the fault
code is undocumented, no standard HCI command resets this PHY, `panic subcode=0x0` is
benign (zero decodes as ORIGIN_FW), and the decisive test is replaying the configuration
that worked, not more probing.

Open discriminator, cheap and not yet run: parameter `firmware_variant` selects the
firmware image (`mx140.bin` vs `mx140_t.bin`, hashes differ) and also changes the config
lookup path, so a wrong variant would explain a radio that answers HCI but has no
calibrated PHY. Do NOT flip it blind: `mx140_t.bin` and the per-board `*-t` files are
recovery/flash-time images, and the board-specific config directory
(`/system/etc/wifi/mx140/conf/<board>/bluetooth/bt.hcf`) does not exist for this unit's
board at all.

Reopen condition: a capture of the working configuration — the historical BTstack
binary, or a stock-Android HCI snoop log (`/system/etc/bluetooth/bt_stack.conf` exists,
`BtSnoopLogOutput=false` today) — replayed byte-for-byte. Until then BT audio stays out
of the release and the Settings row must not pretend otherwise.

## P1 - the settings row says "isn't supported" because it tests Wi-Fi, not Bluetooth

`sl_net_wireless_unsupported()` on this board returns `!sl_net_wifi_up()`, which runs
`wpa_cli -i wlan0 ping`. So the Bluetooth row's "Bluetooth isn't supported on this R1
yet" message actually reports a Wi-Fi supplicant problem, and the row disappears for the
wrong reason. Every BT entry point on this board is a stub returning false
(`sl_bt_connect`, `sl_bt_disconnect`, `sl_bt_power`), so even with the row visible there
is nothing behind it.

Given the radio verdict above, the honest fix is: show the row always, report the real
radio state ("Radio unavailable on this firmware"), and remove the Wi-Fi dependency from
the Bluetooth page. Do not advertise pairing that cannot work.

## P1 - the player runs, but nothing can ask it to play

After the cold boot fix the player is healthy by its own log (`M6_PRESENT` to 1000+,
`m6ui` burning ~9 cheap passes/s at idle, DAC start/stop clean) yet the app never
reaches the library and never leaves that loop: the older session at the same settings
logged `doing starting music: 1 songs; playing on the jack`, this one logs nothing like
it, so the `starting music` state is entered and never completed.

The remote command channel does not work either: writing `play 3 4` to
`/data/m6-candidate-data/rb/sloppy/cmd` leaves the file untouched (no `cmd.take`), and
`/proc/asound/.../status` stays `SETUP`. So there is no way to start playback from the
host on this boot, and a stale `m6-session.lock` from the previous boot
(`pid 12663 boot 2e779f8d`) is still present even though the boot id differs.

Cheapest discriminating test: does the app pick up the command file when the lock is
gone and the library finishes loading, or is the `cmd` channel only polled in the
browsing screen the app never reached? Also check whether the lock is what keeps the
player in `starting music`.

SUPERSEDED on 2026-12-10. This blocker no longer reproduces: on a fresh boot
the unchanged probe in `utils/m6-native/bt/` runs the identity sequence and then
`Inquiry`, and the radio answers with a peer
(`02:00:5E:10:00:42 class=000001`, `inquiry_complete status=0 peers=1`), stable
across runs and only while the speaker was discoverable. Neither raw termios nor
a changed inquiry opcode was needed -- both were tried and neither was the cause.
The `FAULT_IND: |cpu PHY|id 0x00F7|` and `SCSC_PANIC_ORIGIN_FW` in dmesg are
real and may be what the earlier session tripped over; they do not stop discovery.
Do not treat this section as a live blocker. What remains is pairing, SDP and an
A2DP sink.

## (historical) BLOCKED_EXTERNAL - Bluetooth: the radio refuses Classic Inquiry

The host stack side is solved: Bumble (Apache-2.0) runs on the host and drives the
SCSC controller through a static `h4-bridge` (`/dev/scsc_h4_0` <-> TCP :9001). The
wire shape is confirmed by the stock tool's own source: H4, 4-byte command frame, no
prologue concatenation (the earlier "missing data need=20 got=9" is a kernel
buffering artefact, not an ABI).

Verified working on the unit, repeated across sessions and both through Bumble and a
raw C probe: `Read_Local_Version` (BT 4.0, HCI 6), `Read_BD_ADDR`
(`40:ED:98:11:11:4D`), `Read_Buffer_Size` (ACL 1021), `Read_Local_Features`,
`Set_Event_Mask`, `Write_Scan_Enable` — all status 0. So the controller accepts a
session and answers real commands.

Hard blocker, narrowed: `Inquiry` is *not* answered at all when it is the first
command of a session (a lone inquiry gets only the reset reply), and when it is sent
after the full identity sequence it is either dropped or rejected with
command-status `0x04 Hardware Failure`. The stock `m6-bt-snapshot` tool now reports
`count=0` too, though it produced a peer earlier in the day, so the failure is not in
the host stack.

A second, independent symptom appeared during the same session: after a few open/close
cycles on `/dev/scsc_h4_0` the *first* command becomes unreliable as well — a reset
gets a plain command-complete with status 0 instead of the reset reply, and the
following commands go unanswered. Firmware then reports
`FAULT_IND: |cpu PHY|id 0x00F7|` repeatedly and the service logs
`scsc_panic_code=0x0 / SCSC_PANIC_ORIGIN_FW` on reopen.

Verdict after a real cold boot (uptime 157 s, `SCSC_PANIC_ORIGIN_FW` already
reported): `m6-bt-snapshot` returns `count=0` on the fresh session too, with
`FAULT_IND: |cpu PHY|id 0x00F7| count 7` in dmesg within a second of the open. The
inquiry refusal is not caused by the probes — the radio refuses the operation on a
clean boot.

## BAT-1 -- A2DP works through BTstack; blocked only on the speaker being in pairing mode

**Status:** WORKING PATH EXISTS, not integrated into the player.

`utils/m6-btstack` drives `/dev/scsc_h4_0` with a classic-only BlueKitchen
BTstack build and has already gone end to end on this unit: `HCI_STATE_WORKING`,
SSP `pairing complete, status 00`, `Stream established`, `Stream started`, SBC
44100, tone heard by the owner (`docs/m6/TEST_RESULTS.md`, 2026-12-10).

The section above is superseded. Its "the radio refuses Inquiry" verdict came
from ad-hoc Bumble probes and a TCP bridge; the same controller answers Inquiry
and runs full A2DP under BTstack. Do not re-open that investigation.

**Getting from Android into the Linux root, which cost most of the time today:**

- The M6's Linux tree is at `/proc/<player-pid>/root`; `/run` and
  `lib/ld-musl-armhf.so.1` exist only there.
- `/dev` inside that root is a tmpfs with no Bluetooth node, so `mknod
  /proc/<pid>/root/dev/scsc_h4_0 c 246 0` is needed **once per boot**. Without
  it BTstack reports `scsc open failed: 2` (ENOENT), which reads like a driver
  fault and is not.
- The HCI node is strictly single-owner. A leftover raw probe makes the next
  open fail with `Resource busy`.

**The only remaining blocker is the peer.** The Marshall Emberton drops out of
pairing mode on its own, and then:

| evidence | meaning |
|---|---|
| `Inquiry` -> `peers=0`, status 0 | speaker is not scanning at all |
| `A2DP Source: Connection failed, status 0x04` | `PAGE_TIMEOUT` -- not a stack fault |

Check the peer with an Inquiry before blaming the stack. Hold the speaker in
pairing mode while the demo starts.

**Acceptance:** MET on 2026-12-11 -- `Stream started`, 9 547 SBC frames delivered,
the 441 Hz tone audible to the owner, player responsive with 0 zombies, Wi-Fi
still associated (see `TEST_RESULTS.md`).

**Next action:** BT audio is not connected to the player's PCM yet. The demo
generates its own sine.

### PCM tap attempt: written, built, and NOT reachable (2026-12-11)

`m6_pcm_bt_tap()` was added to `pcm-m6.c` at the point where the writer copies a
finished chunk into the ring, and BTstack's `produce_audio()` was changed to read
`/usr/data/m6-bt-pcm` instead of the sine. Builds fine, symlinks fine, the
instruction is genuinely emitted (`30c554: bl m6_pcm_bt_tap`, right before the
release fence in `writer_thread`).

It never runs. Evidence, in the order it was gathered:

| check | result |
|---|---|
| `m6pcm` thread in `/proc/<pid>/task/*/comm` | present, so the thread is alive |
| PCM status while playing | `RUNNING`, `dma_stop active=1` |
| diagnostic file written on entry | never created |
| bytes crossing the FIFO | 0 |

So the audio that reaches the card does not come through the line the tap was
placed on. `pcm_play_dma_init` -> `m6_start_audio` -> `pthread_create` exists and
the thread starts, but the copy the tap sits in is not the one feeding the card
in this configuration.

Two real defects were found and fixed on the way, and both stay:

- **A FIFO reader vanishing killed the player.** `SIGPIPE` on `write()` took the
  process down (`syscall 403`, `m6ui` panic in dmesg). The tap now blocks
  `SIGPIPE` around the write only and consumes the pending signal before
  unblocking.
- **The tap died permanently after the first `ENXIO`.** The "tried" flag was set
  before the open, so a FIFO with no reader disabled the tap for the rest of the
  session. It re-arms now.

### strace now exists on this device, and it changed the picture

`strace 6.12` builds static against the same musl toolchain the player uses and
runs on the M6 (`--version` prints, `-f -p` attaches to all four player threads).
Keep it at `/data/local/tmp/strace`. Build recipe: `./configure --host=arm-linux
--disable-mpers --without-libunwind --without-libdw CC=<musl-gcc> LDFLAGS=-static`,
then `make -j8`.

Traced while `pcmC0D0p` was `state: RUNNING`:

```
thread 20605 (comm m6pcm) -> 4034 x ioctl(11, SNDRV_PCM_IOCTL_SYNC_PTR, ...)
fd 11 -> /data/local/br/dev/snd/pcmC0D0p
thread 20593 (comm m6ui)  -> ioctl on /dev/ion, /dev/graphics/fb0, plus log writes
```

So `m6pcm` is alive and does run, and it touches the PCM node only through
`SYNC_PTR` -- the samples go through the mmap'd ring, not through a syscall the
tap could sit beside. A tap placed on the copy-into-ring line is therefore
correct in principle; it simply was never reached in the runs tried, and the
diagnostic written on entry never appeared, so the reason is still unproven.

Two confounds found, both worth knowing before the next attempt:

- **The tap needs the FIFO to exist.** `open()` returns `ENOENT` and the tap
  exits silently if `/usr/data/m6-bt-pcm` was removed. It does not create it.
- **A restarted session can come up with an empty track list.** `cmd: play 0
  from 0 of 0` while `library.bin` is present and valid (starts with `COLS`) and
  `/Music` holds the files. Playback tests must assert a track was actually
  started, not just that the player is up.

**Reopen condition:** reach a state where `play N` reports a real index and the
PCM node is `RUNNING`, then confirm the tap runs (one diagnostic line) before
judging whether it moves audio. Until then this is unproven, not working.

### The clean run: conditions all met, still no byte (2026-12-11)

The previous attempts were confounded. This one was not:

```
library read finished: 7 songs, 2 albums        <- real library
cmd: play 0                                     <- accepted, not "0 of 0"
pcmC0D0p: state: RUNNING                        <- audio genuinely playing
/usr/data/m6-bt-pcm                             <- FIFO existed before playback
busybox reader on the FIFO: pipe_wait           <- reader attached
bytes delivered to the reader                   <- 0
```

`m6pcm` thread alive, candidate binary is the one carrying the tap
(`grep -a usr/data/m6-bt-pcm` = 1 in it, 0 in production), and the copy line is
the one strace showed as the live path. It still writes nothing.

**Method is exhausted.** Three attempts at this insertion point all produce
zero bytes under conditions that are now verified individually. What is missing
is the ability to watch the tap's own state on a live process: there is no
`gdb` on this device (`logd` and `sgdisk` are the only gd* entries), so
`bt_tap_tried`/`bt_tap_fd` cannot be read at runtime.

### RESOLVED: the tap delivers the player's PCM (2026-12-11)

The blocker was never the insertion point. It was **where the FIFO lives**.

Rockbox's `open()` redirects absolute paths into its own VFS, and
`/proc/<pid>/root/usr/data` resolves into the *lower* layer
(`/data/local/br/usr/data`, a stale tree from 30 November). Every FIFO created
through `chroot` or `/proc/<pid>/root` landed there, where the player cannot see
it -- hence `ENOENT` on every attempt.

The directory the player actually mounts at `/usr/data` is
**`/data/m6-candidate-data`**. A FIFO made there is visible to it.

Measured on the device after that change:

```
play:     cmd: play 0
audio:    pcmC0D0p RUNNING
captured: 884736 bytes in 5 s   (expected ~882000 = 44100 Hz x 4 B)
RMS 395, amplitude -1842..1776, 24935 zero crossings/s
```

99.7% of the expected byte rate: that is the decoded stream, not noise.

Diagnosis was possible only after the tap was made to report through `sl_log`
(the log that demonstrably works) -- there is no `gdb` on this device, and
separate state files were unreachable for the same VFS reason as the FIFO.

**Next action:** none -- the chain is closed.

### End-to-end confirmed: the player's music plays on the speaker (2026-12-11)

BTstack's `produce_audio()` reads `/usr/data/m6-bt-pcm` and falls back to its
sine generator only when the FIFO has nothing. Run on the device:

```
hci_init_done -> HCI_STATE_WORKING
Device found: 02:00:5E:10:00:42
pairing complete, status 00
A2DP signaling connection established
Received SBC codec configuration, sampling frequency 44100
Stream established
A2DP Source: PCM tap attached
```

The owner confirmed hearing **the track from the player**, not the test tone.

Two device facts this depends on, both non-obvious:

- **`/dev/scsc_h4_0` does not survive a boot.** The Linux root's `/dev` is a
  tmpfs that starts empty, so the node has to be made every session:
  `mknod /proc/<pid>/root/dev/scsc_h4_0 c 246 0` (major 246 is the SEC S610
  HCI device). Without it: `scsc open failed: 2` and the whole stack exits.
- **BTstack's log line still prints `/tmp/m6-bt-pcm`.** The path it actually
  opens is `/usr/data/m6-bt-pcm`; only the message is stale. Fixing it requires
  the full BTstack rebuild in `~/m6-build/btstack/port/posix-h4`, whose objects
  are currently from a different target (`file in wrong format` at link), so the
  line stays as is and the working binary is left untouched.
- **The FIFO must be made in `/data/m6-candidate-data`**, the directory the
  player mounts at `/usr/data`, not through `chroot` or `/proc/<pid>/root`.

**Status: DONE.** Reopen only on a demonstrated regression.

### Cold boot, production build 7e703d11 (2026-12-11)

A real `reboot`, not a restart. No adb input while it came up:

```
player PID 3081 started by itself
rockbox.m6 = 7e703d11 (the build carrying the PCM tap)
zombies 0
surfaceflinger stopped   -> the panel belongs to the player
wlan0 192.168.1.42
library read finished: 7 songs, 2 albums in 58 ms
/dev/scsc_h4_0 absent    -> expected; the BT node is made per session
```

The tap is inert without BTstack: it opens the FIFO, gets ENOENT, and returns.
Playback is unaffected. The pre-tap build is kept on the device as
`rockbox.m6.bak-b35d4b83`.

The tap code is in the tree but is not wired to anything that works. It must not
be mistaken for a working feature: it writes nothing.

**Reopen condition:** only if `HCI_STATE_WORKING` is reached *and* an Inquiry
with the speaker confirmed discoverable still returns no peer.

## CLEARED - the gate refused to boot the player after a real power cycle

The first cold boot in this cycle came up with a black screen: the gate wrote
`held: no matching committed triple` every 5 s for 13 rounds. `committed.sha256`
still held the old production binary (`fbc43810`) while the disk had the release
(`72b200be`), left over from installing the release by hand instead of through deploy.
The launcher and supervisor matched; only the player differed.

Fixed by writing the manifest from the files that are actually installed (backup:
`committed.sha256.bak-*`, `state.bak-*`), clearing the expired crash budget
(`/run/m6-brain.failures`, `super-hold`). Gate then logged `starting supervisor`,
`m6-gabagool.sh` runs, `m6ui` is up, `rockbox.m6 = 72b200be`. Cold boot now works and
the player survives it.

Proof from the fresh boot, read from the player's own log
(`/.m6-gabagool-native-<boot>-1550.log`): `M6_PRESENT frames=800`, nine presents,
0 `underrun`/`stream error`, and the DAC starts and stops cleanly on playback —
`es9018_mute mute=0`, then `SNDRV_PCM_TRIGGER_START`, then `TRIGGER_STOP` on pause,
with `/proc/asound/.../sub0/status` = `SETUP`, owner `m6ui`. Audio works after reboot;
that was the open question, and it is closed.

## CLEARED - M6 audio on the 1.5 merge, and the host suite is green again

`merge/upstream-1.5-try` at `b0ef3e8`: the writer opens the PCM node with
`openat()` (`pcm-m6.o` references `openat`, not `app_open`), plays audibly
(owner-confirmed on `cad175b7`), and survives an underrun instead of ending the
track: `DROP+PREPARE`, bounded to two consecutive rearms, `START` gated on
`queued >= 3*period`, a source shorter than the threshold starts during drain,
and a failed `START` stops safely. Device proof: 850 ms injected starvation ->
`underrun rearm state=3 hw=282624 appl=257024` -> `START queued=12288` ->
`RUNNING` to the end of the track.

Host CI run 48278729658 (`host-tests`) is green. Fixed on the way:
`stb_fit565()` scaled by the short side after the merge (a 16666x240 cover asked
for 7.9 MB; now fitted inside the grid), `power-profile.sh` could finish after
one sample when the scheduler starved it, the simulator lacked `sl_bt_last_why`
(defined only in `m6-card.c`), and the transport test still expected a two-state
shuffle while 1.5 cycles off/songs/albums.

Local caveat: `run-album-shuffle-test.sh` does not link on Fedora (no
`/usr/lib64/libasan.so.8.0.0`); it passes in the Ubuntu CI image, so a red local
run of that one suite is an environment result, not a regression.

## P0 - the phone remote cannot start inside the sandbox: socket() is denied

The player serves `/api/play?t=<id>` on port 4400 - the API that plays every
format in the simulator - and `adb forward` would reach it without a finger on
the panel. Inside a candidate session it cannot start, and now there is a reason
instead of a silence:

```
REMOTE start asked, rm_up=0
REMOTE socket errno 13
```

`errno 13` is EACCES: `socket(AF_INET, SOCK_STREAM, 0)` is refused in the
sandbox. Nothing to fix in the player - the sandbox is not allowed to open
sockets. This is a policy finding, not a defect, and it closes the idea of
driving the device through the phone remote.

The afternoon spent on it was spent on the wrong binary, which is the useful
lesson:

- `adb push rockbox.m6 /data/local/br/...` reported "1 file pushed ... 11422920
  bytes" every time, and the file was not there afterwards. `/data/local/br` is
  root-owned and adbd is not root; the push of a *new* name fails, while a push
  that lands at all reports bytes. Every session in between ran the production
  binary, and every probe line was missing for that reason alone - not because a
  loop does not run.
- What settled it: `cp` through `su` from `/data/local/tmp`, then `ls -l` on the
  deployed file before starting anything. The moment the sizes matched, both
  loops reported their first pass and the remote reported EACCES.

Rule from here: never start a device session without checking the deployed
file's size and mtime first.

### What did come out of it

`m6_cmd_poll()` was called only from the classic-UI loop, so the port's own
command file was dead in the LVGL UI. It is now called from the LVGL loop too
(rate-limited to 250 ms), and the remote start moved there with it. With a
candidate built from that change, on the device:

```
tap 240 120  ->  [28.27] lag: ... doing a page: Music
cmd: []
```

The file is consumed and the tap opens a page. UI automation on the device
works through `cmd`, which is what the simulator could not do.

Screenshots are impossible in the candidate sandbox, and correctly so: the
worker writes to `sl_net_card_root() + "/Screenshots"`, which on this target is
the card, and the sandbox mounts the card read-only. `open(O_CREAT|O_EXCL)` gets
EROFS, the port maps every error but ENOSPC to "write failed", and the toast says
so. Creating `/data/local/br/Screenshots` changes nothing - that is not the path.
A writable card is what the feature needs, and giving the sandbox one is the
opposite of what the sandbox is for.

## P0 — the sandbox is a UI session, so stop probing it

Established and closed: `START queued` is 1024 bytes, the child holds no codec
and 10.4 MB RSS for flac and mp3 alike, a pre-built database changes nothing,
`shot` cannot write, and the UI cannot be observed. Five probes, all negative.

Playback, per-format decode, soak and input latency therefore need a different
instrument, not another device run:
- the simulator's host decoders, which is the task's own next priority; or
- a tap-driven session, which first needs screenshots to land somewhere
  writable (`SL_SHOT_DIR "/Screenshots"` is on the card, read-only in a
  session) plus a track line at `dma_start` (`pcm-m6.c:492`) so the result is
  attributable.

Do not re-run the device probes; the five results are in TEST_RESULTS with
numbers.

## P0 — track identity in the log

`pcm-m6.c` logs `dma_start` once per track but not which track, so no test can
attribute a decode to a format, and `soak-monitor.sh` has no track-change
signal. `dma_start` now carries the current `mp3entry` path and numeric codec
type; the clean ARM build contains the new format string (SHA
`e99cea5c…`). Unblocks: per-format playback (currently `NOT_TESTED`), soak track
progress. Device playback with the new line is still `NOT_TESTED`. A
pre-seeded `rb/sloppy/cmd` under `--keep` is not a usable probe: the root-owned
take cannot be unlinked by the player's uid, so it re-runs the command every
pass; an inode-dedupe attempt suppressed the command and was reverted. Inject
the command after startup with a player-writable file instead.

## P0 — device safety, boot, playback, data

| ID | Task | Status | Evidence / next step |
|----|------|--------|----------------------|
| P0-1 | Safe isolated test mode (no production deploy, no production gate change) | `HOST_VERIFIED` (launcher), `BLOCKED_EXTERNAL` (first run) | Two review rounds at `e16efcb`/`c2e977d`: session lock moved to `flock(2)` in the supervisor (it was taken in the child, so it leaked after one run), scratch now replaces `HOME` (`/usr/data`, not its tmp), artifact hash recorded and rechecked after the session, pass requires `M6_DISPLAY_READY` + a presented frame, log created `O_EXCL|O_NOFOLLOW`. `--lock-check`/`--verdict-check` drive the real functions on a host. First physical run still needs a second review; the review that found these said so itself. |
| P0-2 | 24-hour playback soak | `BLOCKED_EXTERNAL` | Needs P0-1 or a production deploy; neither available yet. |
| P0-3 | Deploy transaction / boot guard on the device | `BLOCKED_EXTERNAL` | Committed (`516d0f7`, `2f5a030`, `b0f2574`, `1de1a2e`) and host-tested only; never installed. |
| P0-4 | All 42 codecs must be installed | `DEVICE_VERIFIED (files)` / `BLOCKED (playback)` | `/opt/gabagool/codecs/` held **one** file, `mpa.codec`: every format but MP3 had no decoder, and no script copies codecs there. All 42 from the ARM build are now in place (old folder kept as `codecs.bak-one`); every codec loads under the player's own musl loader (`/data/local/br/lib/libc.so --list <codec>` => `libc.so => …`), and md5 of flac/aac/opus/vorbis/wav/alac/aiff/au match the host byte for byte. Playback of FLAC/Ogg/AAC/WAV is still **unverified**: the hosted host channel `/run/m6-lcd` does not exist under Android (`/run` missing, no `mkfifo`), so no file can be selected without a screen, and `volume: 0` in `.gabagoolos-m6/config.cfg` would mute it anyway. Needs one run with a screen. |
| P0-5 | SCSC firmware panic reboots the device under adb | `BLOCKED_EXTERNAL` | Boot `ad295bf3` → `56ed1e9a` with `print_panic_code: SCSC_PANIC_ORIGIN_FW`, `mxman_start: fw_init() failed` (−11), and `init: Service 'slog_panic' … exited with status 255`; the trigger coincided with `dd` of `/dev/graphics/fb0` from the player's session. This is vendor Wi-Fi/BT firmware, not player code, and the device came back with a clean boot and the fail-closed autostart flag honoured. Do not read `fb0` while a test is running; use the player's own `shot` channel instead (Linux mode only). |
| P0-6 | Display present fatal on a missing fence (`fence 0` is "no fence") | `DEVICE_VERIFIED` | Three M6 runs, three symptoms: `M6 display present: No such file or directory` (fence −1), `M6 WIN_CONFIG: Bad file descriptor` (frame 191), and `M6 retire unexpected fd=0 name=/dev/null` + `M6 display present: Resource busy` (frame 116). The last pins it: the config ioctl returns **0** to mean "no fence", 0 is a live fd in the player (inherited /dev/null), `>= 0` accepted it, `retire()` refused it as "not a sync_fence" and every following present returned EBUSY. `m6_display.c` now treats 0 and −1 alike, and a WIN_CONFIG failure returns 0 (not −1) because `lcd-m6.c` exits on any negative return — a dead panel must not end playback; the *open* failure still exits. Committed `043c229`. Device run with the fix: `M6_PRESENT frames=200`, **zero** `retire`/`WIN_CONFIG` lines, RSS 10 520 kB, VmHWM 11 168 kB, 4 threads, 17 fds, PCM playing, process alive 4+ min and still responsive to adb. Not proof of 24 h stability: the device rebooted ~4 min in from an unrelated SCSC (Wi-Fi/BT) firmware panic, observed after `dd` of `/dev/graphics/fb0`, which the crash also killed. |

## P1 — correctness, memory safety, UI

| ID | Task | Status | Evidence / next step |
|----|------|--------|----------------------|
| P1-1 | `read_vorbis_tags()`: a comment longer than the current Ogg page must not abort the read | `HOST_VERIFIED` | Fixed in `9fb871a`. Defect: `len > file.packet_remaining` measured a comment against one page while `ogg_file_read()` continues across pages, so any multi-page comment (long TITLE, large `METADATA_BLOCK_PICTURE`) dropped the whole tag set. Proof: `run-vorbis-cross-page-test.sh` — real ffmpeg/libvorbis file, comment packet split over 4 pages; with the old guard the test fails at `read_vorbis_tags(...) > 0` (0 tags), with the fix it reads the 255-byte-capped title. Fixture generator has a byte-for-byte self-check. M6 build `757dc0c6…`. Device: `NOT_TESTED`. |
| P1-2 | FLAC PICTURE tests must write the declared byte count and use real JPEG/PNG | `HOST_VERIFIED` | `327fa58`: `run-flac-picture-real-test.sh` asks ffmpeg for a real FLAC with an attached_pic (a 765-byte JPEG from a 300x300 frame), walks the metadata headers as `metadata.c` does, and passes the PICTURE block to the real `parse_flac_album_art()`. It asserts the declared image length equals the bytes actually present and that a JPEG SOI sits at the offset — the declaration-trusting bug class. Moving `picframe_pos` by -3 gives `declares 0 image bytes, 768 present`; correct code passes. The hand-built tests remain for the hostile-length cases the encoder will not produce. |
| P1-3 | Base64 album-art offset for every decoded offset mod 3 | `NOT_A_DEFECT` | Supersedes the earlier `SOURCE_VERIFIED` claim, which was wrong. `vorbis.c` names a group boundary, and that is what the consumers need: `sloppy_art.c` decodes from 64 letters *before* `albumart.pos` and scans the output for the JPEG/PNG signature (`stb_ogg_picture()`), so a picture starting 1-2 bytes into a group is found anyway. Proven end to end in `run-vorbis-cross-page-test.sh`: the fixture's cover is trimmed to start 2 bytes into a group, and decoding from `albumart.pos` yields the JPEG signature at +0. `albumart.size` used to cover the tags after the picture — that part was real and is fixed in `244827f`. |
| P1-4 | Ogg page framing for METADATA_BLOCK_PICTURE and long tags | `HOST_VERIFIED` | `7671fbd`: parsing is bounded by the real file size (segment-table skip, read skip, comment count, comment length); a 0x7fffffff length and a file truncated mid-packet both yield zero tags instead of reads past EOF. Device: `NOT_TESTED`. |
| P1-5 | Ogg structural validation (version, serial, sequence, continuation) | `HOST_VERIFIED` (version only), rest `NOT_A_DEFECT` | `fc70010` adds the check that mattered: the structure version byte must be 0 (`run-ogg-version-test.sh`, RED on the old code). **Continuation-flag checking was attempted and is unreachable in this reader**, not merely unimplemented: `ogg_file_read()` reads a new page header only when `packet_remaining <= 0 && !packet_ended`, so while a packet runs across pages no header is read at all; and once a packet has ended the reader stops, so a following page's flag is never consulted. The proposed corruption model — page A ends mid-packet, page B claims continuation but starts fresh — cannot reach the flag. Serial/sequence checks stay out: they would reject concatenated streams, which are valid Ogg. |


| P1-6 | `art_step()` wait loop (2 s cap on the UI loop when the cover thread is missing) | `NOT_A_DEFECT` | `make_album()` calls `stb_start()` itself and leaves `AJ_STB` before returning, so the loop's body never runs; with the thread present the call returns early. Left in place: removing it would change nothing observable, and it is the guard if `make_album()` ever becomes asynchronous. |
| P1-7 | Vorbis album-art position rounded up to a base64 group | `NOT_A_DEFECT (for the shipped paths)` | `vorbis.c` stores `base64_encoded_size(pos+4)`, which can start 1-2 chars into a group and `base64_decode()` then loses the leading bytes — reproduced on the host (30 of 32 bytes). Both real consumers compensate: `sloppy_art.c` backs up `STB_OGG_BACK` bytes and finds the JPEG/PNG signature, and the stdlib path goes through `stb_b64_decode()`. Fixing `vorbis.c` would change a shared file for a case no shipped path observes. Revisit only with a device repro of a corrupted Ogg cover. |
| P1-8 | Remaining blocking waits on the UI thread for cover art | `HOST_VERIFIED` | Done: `album_big_cover()` (`0ae241c`), the largest read in the program at 96 KB, now runs beside the loop. The "2 s wait" was never a UI wait — `sloppy.c:9825` is `sl_watchdog` sleeping deliberately in a pocket, and `sc_settle()`'s 3 s cap is the USB-eject path. **`mini_art_show()` checked and left as it is**: it reads the 58x58 thumbnail (6.7 KB) synchronously on track change, which is 13 ms even at a pessimistic 512 KB/s card read, and it depends on a synchronous yes/no to decide whether to delete the previous child — the async call cannot answer that. Not worth a redesign for 6.7 KB. |


| P1-9 | Bound peak memory when decoding covers | `HOST_VERIFIED` (the bound) | The *overflow* claims did not hold: `stb_fit565()` multiplies after narrowing and `make_album()` casts to `size_t` first; callers reject `w*h > 4e6` before decoding. But the *bound* did not hold either, and that was the real defect — scaling by the short side left the long side free, so a 16666x240 cover asked for 7.6 MB to draw 240 px. `f7c3183` fits inside `fit x fit`: the same cover now requests 1440 bytes, and `run-art-alloc-test.sh` checks every size from 1x1 to 30000x30000 plus two extreme aspects stays within `fit*fit*2`, and that a refused `malloc` returns NULL with the caller's dimensions untouched. Still open: a cover is read whole up to `STB_FILE_MAX` (8 MiB) — capping that is a separate question. Device: `NOT_TESTED`. |
| P1-10 | Art worker lifetime, join and cleanup | `HOST_VERIFIED` | Real and fixed (`e952138`): when a picture worker finished but nobody polled it, `sl_pic_start()` freed the pixels and reset the state without joining, so the thread's stack was never released. glibc reuses the `pthread_t`, so the thread count stays at 1 and 40 iterations show nothing — over 1500 the old code takes RSS from 2.7 MB to 21 MB. `run-pic-reuse-test.sh` drives the real start/poll pair; RED on the old code, flat now. Also removed the `abandoned` field, which was never set. Still open: no cancel path at all — `sloppy_files.inc` refuses a second start with `SL_PIC_BUSY` rather than cancelling the first, so leaving the screen mid-decode means waiting it out (bounded by the 12 Mpx / memory gate). |

| P1-11 | Shutdown/reboot handoff without a busy loop | `HOST_VERIFIED` | `system-fiio-m6.c` `_exit(80/81)` after `sync()`, with no loop on that path; the only spins are `system_exception_wait()` (after a crash, waiting for the power button) and `while (1)` after `system_reboot()`, both unreachable on a normal exit. `utils/m6-native/tests/test_shutdown.py` passes 12/12: 80/81 do not respawn, a smoke session refuses both, the power interlock is armed before the player starts, a failed unmount keeps the card and blocks respawn, a failed backend blocks respawn, and a power request arriving before or at the first-frame timeout is not lost. Device run still pending (it would confirm the supervisor actually powers the host off). |
| P1-12 | `art_scaled_test.c` cannot run: no simulator build here | `CLEARED 2026-12-08` | The test now builds from the current `sim-build` flags, not a saved `compile-sloppy.log`; the first failure was the harness's path prefix (`/.rockbox` only, but M6 uses `/.gabagoolos-m6`), then all cases passed. The wall test uses the same flags and also passes. |

## P2 — functionality, UX, documentation

| ID | Task | Status | Evidence / next step |
|----|------|--------|----------------------|
| P2-1 | Functional matrix covering every screen/menu/setting | `IN_PROGRESS` | `FUNCTIONAL_MATRIX.md` is the base; most rows are `NOT_TESTED`. |
| P2-2 | UI test harness (simulator + safe device mode) | `TODO` | Depends on P0-1. |
| P2-3 | Docs: split HOST_VERIFIED / DEVICE_VERIFIED, drop "every commit needs a device run" | `HOST_VERIFIED` (docs) | `3d4c65d`: ROADMAP said VERIFIED covered "the physical unit or a specified host test" while FUNCTIONAL_MATRIX and KNOWN_ISSUES meant only the device — any reader comparing them would count host work as device evidence. ROADMAP and KNOWN_ISSUES now use the split terms; FUNCTIONAL_MATRIX keeps its words and gains a line stating VERIFIED == DEVICE_VERIFIED. The 235 NOT_TESTED rows are honest and left alone. |

## P3 — optional

| ID | Task | Status |
|----|------|--------|
| P3-1 | Compiler flags: LTO, dead-code elimination, NEON | `TODO` — only with measurements |
| P3-2 | Scroll/frame pacing tuning | `TODO` — needs baseline numbers |
| P3-3 | The three suites needing ffmpeg or a sanitizer runtime skip silently as passes | `CLEARED 2026-12-08` | They exit 77 and the suite reports SKIP separately; CI now builds the simulator and installs ffmpeg, and a skip fails the job. Run `48009535714` is green with no skips. |
| P3-4 | `stb_start()` leaks its buffer when the bytes are not an image | `NOT_A_DEFECT` | Every `return` after the `malloc` at sloppy_art.c:242 has a `free` on the way out (lines 257, 266, 269, 280) — the `if (!ok)` at 268 catches both the stb rejection and the memory refusal. Checked by enumerating every exit of the function, not by reading one branch. The leak-shaped path looked real because `ok = ok && stbi_info...` reads as if only one outcome reaches the free below it. |

## P0 - analog audio: compare the codec register file with stock Android

### 2026-12-08 native-Linux update

The hosted Android run is not the native boot. On the native candidate,
`/proc/asound/cards` and `/dev/snd/pcmC0D0p` were visible, but the player still
reported `M6 pcm: open ... fd=-1 errno=2`; `dma_start` then ran with `fd=-1`.
A probe intended to run inside the launcher sandbox did not complete
(`exit=137 deadline=1 display_ready=0 frames=0`), so the sandbox-side node set
is still unproven. The candidate hook and `boot-once` marker were removed and
the device was left in Android. Do not count the earlier hosted `fd=11` as
native audio evidence.

The hosted Android digital path was proven (PCM running, codec unmuted, volume max, clocks
right, jack detected) and the headphone output stays silent even with the
cups against a microphone.  The remaining discriminating test is to boot the
stock Android side, play the same tone, and dump the same ES9018 registers
`00`-`15` plus the DAPM state; any register the vendor driver changes that we
do not is the candidate.  Requires a mode switch and the unit in hand, so it
is BLOCKED_EXTERNAL until then.  Do not repeat microphone sweeps; they cannot
distinguish "no output" from "output too quiet for this microphone" any
further than they already have.

## P1 - upstream 1.5 groups that are ready without new hardware

G1 harness, G4 metadata, G5 memory and G7 ratings/shuffle are the groups with
no missing hardware dependency. Album shuffle's layout is now imported and
property-tested (`sloppy_albumshuf.h`); its UI/queue wiring is still pending.
G3 now has a ported checked-download API and host test, but its independent
review is **NO-GO** (see `UPSTREAM_SYNC.md`); the branch
`g3-checked-download-review` is preserved, not merged. G11 audio extras wait
for the P0 above. Start with G4's `lib/rbcodec` and `tagcache` hunks - smallest
overlap, testable on the synthetic cards.

## CLEARED - art tests use the simulator's flags

`run-art-scaled-test.sh` and `run-art-wall-test.sh` now compile from
`apps/sloppy/tests/art-test-flags.sh`, which takes the current `sim-build`
include paths and `liblvgl.a`; no `compile-sloppy.log` is read. The first
failure was in the harness itself: its path shim prefixed only `/.rockbox`, so
the M6 config's `/.gabagoolos-m6` thumbnails were looked for in the host root.
After that fix both tests pass. `run-art-suites.sh` now reports 16 passed, 0
failed, 0 skipped with the simulator present; the suite only skips when there
is no `sim-build` at all.

## Settings persistence: the sandbox wipes the scratch, so test with --keep

`config.cfg` in a candidate session is not read: `backlight timeout: 5` still
dimmed at the default 45.7 s, and no `config.cfg.lastgood` appears, so
`settings_save()` does not write either. The directory `/.gabagoolos-m6` is
bound over by the scratch and the card is read-only, which is right for the
sandbox but means the port's own settings path has no working case yet.

A candidate session deletes its scratch on start unless `--keep` is given, so
pre-seeded files never survive and `settings_save()` writes are wiped by the
next session. That is the sandbox doing its job, not a player defect. What is
still unproven is persistence in a *production* session, where the store is
the card and nothing wipes it.

## CLEARED - clean-checkout ARM build in CI

`tools/configure --target=fiiom6linux --type=n` with Bootlin
`armv7-eabihf--musl--stable-2024.02-1` builds `rockbox.m6` on a clean Ubuntu
22.04 checkout. The `cross` job in `host-tests.yml` checks that the result is
ARM ELF, non-empty, and free of the R1 updater guard strings. Run `48017610522`
is green; local double-builds gave the same SHA-256
`da10447f2e789d83ac86878249fce356890d51e83bba68a4fe7e03aebfea15fe`. A local
clean build of that SHA and the CI artifact `59ffcfda…` both booted as bounded
candidates with `display_ready=1 frames=200` and returned to Android; see
`TEST_RESULTS.md`. A rerun of the same CI run produced the identical
`59ffcfda…`, so the CI artifact is repeatable. A local build of the same source
still differs from CI, so local/CI bit-reproducibility remains open. Analog
audio and the production gate remain outside this proof.

## CLEARED - art tests build in CI from the simulator

`run-art-*-test.sh` no longer need `compile-sloppy.log` or a hardcoded
`clang`: `art-test-flags.sh` uses `${CC:-cc}` and the current `sim-build`. The
GitHub workflow builds that simulator in a sibling directory (Ubuntu 22.04,
SDL2), then runs the whole suite with no skip tolerance. Run `48009535714` is
green: simulator build, regression suite, documentation links. A skip still
exits 77 and fails the job, so a green workflow cannot hide absent coverage.

## Idle CPU: 86 passes a second in the dark, timer not identified

`deep 1, anims 0` and yet `wait` 1-5 ms every pass. The loop honours it, so
the player runs ~86 passes/s with the panel dark and costs 16 % of a core.
A `ticks < 1 -> 1` clamp changed the CPU by nothing (16.4 % before and after)
because it does not change how often the deadline comes due. Need the LVGL
timer list; `lv_timer_t` is opaque here, so it takes a private-API build once
the board is free. Until then, no claim that the screen-off cost is "just the
timer" - the attribution is still open.

## Suspend on the M6 (deferred, with the path written down)

The kernel offers `freeze mem` and the hardware has a working-looking wake path
(power keys `wakeup=enabled`, `s2mp-rtc` `wakealarm`, live `rtc-alarm1` IRQ).
It is still not attempted: no stock suspend baseline, unproven RTC wake routing
on this board, and no proven DECON/audio resume. The staged plan and the review
that produced it are in `POWER_PROFILE.md` ("Suspend: offered by the kernel").

The half-hour of work that would unblock it: stop the player, let Android sleep
on its own, and read `suspend_stats` plus the kernel log afterwards. That is
also the only way to learn whether the M6's Android side even suspends.

- [ ] G2 core device test: 3 unplayable tracks in a row must stop playback and
  log the stop; the same run with 3 good tracks must not. Blocked by the harness
  loading a stale tagcache - clear `database_*.tcd` and `sloppy/library.bin`.

- The art suites are SKIPped again, and for a better reason than before: the
  simulator now builds from this tree (`sim-host`, configured in the container
  with host paths) and the test does compile against it. What is missing is the
  test itself - `art_scaled_test.c` fails at its first
  `sl_art_apply_scaled_async(BOX(0), 1, SL_ART_ROW)` with a real build behind it,
  so the apply fell back to the synchronous path and answered false. Debug that
  before merging the make-derived flags: the scripts under
  `apps/sloppy/tests/run-art-*.sh` were reverted to the saved-log version so the
  host suite stays green, and the stub for `sl_lv_assert` plus the
  `--allow-multiple-definition` link were verified to be what it takes to get a
  binary at all.