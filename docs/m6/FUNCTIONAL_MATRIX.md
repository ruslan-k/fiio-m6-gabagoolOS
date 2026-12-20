# FiiO M6 functional matrix

Status vocabulary: **VERIFIED** (`DEVICE_VERIFIED` on physical FiiO M6), **HOST_VERIFIED**, **FAILED**, **BLOCKED_EXTERNAL**, **NOT_TESTED**, **UNSUPPORTED**.
Evidence lives in [BACKLOG.md](BACKLOG.md), [TEST_RESULTS.md](TEST_RESULTS.md), and [POWER_PROFILE.md](POWER_PROFILE.md). The top Hardware & User Journeys section below is reconciled to `main` (`bd5859d` / `c133fdd4`, 2026-12-12); the lower static page inventory remains a retained `sync/1.2.9-m6` (`6cc9aab`) traversal checklist rather than proof of per-page device testing.

## Hardware and user journeys

### Audio

- **DEVICE_VERIFIED (`USER_VERIFIED` 2026-12-12)** - Analog 3.5 mm jack playback and 7-codec hardware decoding (MP3 44.1/48 kHz, FLAC, WAV, AAC/M4A, Ogg Vorbis, Opus, ALAC) verified on FiiO M6 (`8263f254` & `c133fdd4`, `pcm_alsa=RUNNING`, 0 underruns; owner confirmed 3.5 mm + Bluetooth audio on `c133fdd4`).
- **HOST_VERIFIED** - on a freshly generated card, six files (MP3, FLAC, WAV, AAC/M4A, Vorbis, Opus) each advance from 0 to the end of their file (`tests/run-sim-playback-test.sh`; 6/6 `PLAYED`).
- **DEVICE_VERIFIED** - transport verbs (`play`, `pause`, `resume`, `seek`, `next`, `prev`, `stop`, `voldown`, `volup`, `status`, `shot`, `tap`, `meta`) and ESS ES9018Q2C DAC idle shutdown (`pcm_alsa=closed` after 3 s idle) + resume (`M6-A1`, `M6-B3`, 2026-12-12 regression).
- **DEVICE_VERIFIED** - file tags through the scan's own reader (`meta` logs `origyear=1991` on TDOR files and track metadata on `/Music/Floor1.mp3`).
- **HOST_VERIFIED** - transport on a freshly generated card: play, pause, resume, seek, next/prev over a six-track queue, shuffle (including Album Shuffle `run-album-shuffle-test.sh`), and repeat cycles (13/13, `tests/run-sim-transport-test.sh`), plus 15-minute simulator soak (`tests/sim-soak.sh`).
- **NOT_TESTED** - gapless, crossfade, equalizer/DSP audible presets (EQ + Meier crossfeed ran cleanly during `M6-PB` power profiling; fine power delta stays `M6-B1b` `BLOCKED_EXTERNAL`).

### Media

- **DEVICE_VERIFIED** - microSD scan writes `library.bin` (~240 ms incremental rescan), album art decoding/caching (`art: album 0 done`), and framebuffer screenshots (`/Screenshots/*.png`).
- **HOST_VERIFIED** - album art parsers (FLAC PICTURE, Ogg, base64, stb_image on 1774 damaged inputs under ASan, `run-art-suites.sh`), Album Shuffle (`run-album-shuffle-test.sh`), bad-track handling (`run-bad-track-test.sh`).
- **NOT_TESTED (device UI traversal)** - file manager write/rename/delete, playlists/favorites/history editing, audiobooks/podcasts/music servers.

### Connectivity

- **DEVICE_VERIFIED (1-hour soak)** - Wi-Fi broker (`m6-wifi-broker.sh` + `m6-wpa-ctrl-scan` stdin IPC + narrow Magisk SELinux reply rule), non-blocking scan, saved network connect/disconnect/reconnect, DHCP, and persistent key-only SSH on port 2222 (`M6-W1`, `M6-W2`, `M6-W4`, `M6-IR1`; 60.1-minute `soak-1h-wifi-20261212.csv` on `c133fdd4`: 700 pings with 0.00% loss, 6.02 ms avg / 22.95 ms max RTT, 6/6 live scans, 3/3 live disconnect/reconnect cycles, 0 leftover requests).
- **BLOCKED_EXTERNAL** - Wi-Fi first-time join of an unknown AP with UI password entry (`M6-W3`, requires owner AP passphrase).
- **DEVICE_VERIFIED (stack, supervisor, UI scan/forget & prolonged A2DP streaming)** - Bluetooth H4 (`/dev/scsc_h4_0` bind-mounted with `bluetooth` gid `1002`), `m6_bt` supervisor lifecycle (`on`/`connect`/`disconnect`/`off`, zero-wakeup OFF, PCM tap gating, 0 orphans/zombies, `M6-B1`, `M6-BT-CHROOT`, `M6-BT-TAP`), live Classic GAP inquiry scan with remote names + UI Forget (`3e7f5301`, `USER_VERIFIED` 2026-12-12), and prolonged A2DP SBC streaming with 128 KiB ALSA-matched ring buffer, `-O2` NEON SBC encoding, 48 kHz tap resampling, and Wi-Fi coexistence (`bd5859d` / `9290db8e`: 4-min soak + 2-min 78-transition lit-screen menu navigation on `02:00:5E:10:00:42`, `under=0 over=0 stalled=0`, 0% Wi-Fi ping loss, 0 disconnects). Public GPLv2+ bundles intentionally exclude `m6-bt-a2dp` due to BTstack BSD-3 clause 4 (`M6-L1`, `M6-BT-LIC`).
- **DEVICE_VERIFIED (clean rooted stock & updates) / BLOCKED_EXTERNAL (unrooted stock)** - hosted installer/updater/rollback/recover/uninstall (`utils/m6-hosted/m6-hosted-install.sh`, `tests/run-hosted-install-test.sh` 16/16 host scenarios, plus full real USB ADB lifecycle on FiiO M6 `0000048df47627d4`: `--mode uninstall --purge-rootfs --apply` → clean stock reboot → clean `--mode install --with-ssh --apply` `tx-20261212T112645Z` → `--mode recover --apply` → cold-boot autostart + Wi-Fi SSH, plus live `update`/`rollback`/re-`update`) and single-binary `m6-update.sh` (`tests/run-m6-update-test.sh`). Unrooted stock FW `1.0.4` onboarding remains `BLOCKED_EXTERNAL` (`M6-I1` Scenario C).
- **NOT_TESTED** - USB storage mode, remote AirPlay/scrobble.

### System / UX

- **DEVICE_VERIFIED** - 480x800 DECON display rendering (`bd5859d` / `c133fdd4`: ARM32 NEON LVGL blenders + direct-mode `display: drawing in place` + zero-copy NEON `m6_display_present_rgb565` + sub-tick `m6_touch_wait_ms` + responsive `interactive` governor: `M6_PRESENT frames=1300 h<16=161 h16=427 h17=127 h33=4 h50=0 retire_avg=3.47 ms`, 99.4% locked 60 FPS across 78 live menu transitions, 0 navigation lags, home boot `557 ms`), DECON `FB_BLANK_POWERDOWN` (`bl_power=4`, `dsim_delta=0` while dark, `M6-B3`), hosted cold-boot autostart (`autostart.sh` + `M6_PRESENT frames=1` fallback to Android), battery telemetry & unplugged mid-SOC power matrix (`M6-PB`, `M6-B3`).
- **DEVICE_VERIFIED** - 51.3-minute autonomous battery endurance playback soak (`M6-SOAK`, `endurance-20261212.csv`: Wi-Fi ON ~8.0%/h, Wi-Fi OFF ~6.1%/h, `dsim=0`, `xruns=0`, `RSS=43672 kB` flat) and 60.1-minute continuous Wi-Fi + playback stability soak on `c133fdd4` (`soak-1h-wifi-20261212.csv`: 60/60 `pcm=RUNNING`, 0.00% ping loss across 700 pings, 6/6 live scans, 3/3 live reconnects, `RSS=44.0..44.8 MiB`, `fds=15..18`, `stalls=0`).
- **DEVICE_VERIFIED** - hosted full power-off (`rc=80`), reboot (`rc=81`), and cold-boot autostart (`daed9fe9`, `9ca2248a`, `utils/m6-native/tests/test_shutdown.py` 13/13, live `adb reboot` after clean install `50.4 s` to splash, `USER_VERIFIED` full power-off + cold boot + UI menus on FiiO M6 2026-12-12); saved-volume boot (`tests/run-saved-volume-test.sh`).

## Static Settings hub and nested hubs

These are the actual `set_entry` constructors for Settings, Customization and Library; the UI may conditionally hide an entry. Each requires a physical action/result check.

| Hub | Row | Status | Source |
|---|---|---|---|
| `set_entries` | Bluetooth | NOT_TESTED | `sloppy_settings.inc:817` |
| `set_entries` | Wi-Fi | NOT_TESTED | `sloppy_settings.inc:818` |
| `set_entries` | Scrobbling | NOT_TESTED | `sloppy_settings.inc:819` |
| `set_entries` | Music servers | NOT_TESTED | `sloppy_settings.inc:820` |
| `set_entries` | Playback | NOT_TESTED | `sloppy_settings.inc:821` |
| `set_entries` | Sound | NOT_TESTED | `sloppy_settings.inc:822` |
| `set_entries` | Sound effects | NOT_TESTED | `sloppy_settings.inc:823` |
| `set_entries` | Customization | NOT_TESTED | `sloppy_settings.inc:824` |
| `set_entries` | Screen sleep | NOT_TESTED | `sloppy_settings.inc:825` |
| `set_entries` | Buttons | NOT_TESTED | `sloppy_settings.inc:826` |
| `set_entries` | Notification Center | NOT_TESTED | `sloppy_settings.inc:827` |
| `set_entries` | Time and power | NOT_TESTED | `sloppy_settings.inc:828` |
| `set_entries` | Library | NOT_TESTED | `sloppy_settings.inc:829` |
| `set_entries` | Software update | NOT_TESTED | `sloppy_settings.inc:830` |
| `set_entries` | Advanced | NOT_TESTED | `sloppy_settings.inc:831` |
| `set_custom_entries` | Theme | NOT_TESTED | `sloppy_settings.inc:856` |
| `set_custom_entries` | Accent color | NOT_TESTED | `sloppy_settings.inc:857` |
| `set_custom_entries` | Home layout | NOT_TESTED | `sloppy_settings.inc:858` |
| `set_custom_entries` | Settings layout | NOT_TESTED | `sloppy_settings.inc:859` |
| `set_custom_entries` | Settings icon | NOT_TESTED | `sloppy_settings.inc:860` |
| `set_custom_entries` | USB mode screen | NOT_TESTED | `sloppy_settings.inc:861` |
| `set_custom_entries` | Home wallpaper | NOT_TESTED | `sloppy_settings.inc:862` |
| `set_custom_entries` | Lock wallpaper | NOT_TESTED | `sloppy_settings.inc:863` |
| `set_custom_entries` | Lock screen | NOT_TESTED | `sloppy_settings.inc:864` |
| `set_custom_entries` | Now Playing | NOT_TESTED | `sloppy_settings.inc:865` |
| `set_custom_entries` | Cover Flow | NOT_TESTED | `sloppy_settings.inc:866` |
| `set_custom_entries` | Screensaver | NOT_TESTED | `sloppy_settings.inc:867` |
| `set_custom_entries` | Language | NOT_TESTED | `sloppy_settings.inc:868` |
| `set_custom_entries` | Text size | NOT_TESTED | `sloppy_settings.inc:869` |
| `set_custom_entries` | Keyboards | NOT_TESTED | `sloppy_settings.inc:870` |
| `set_custom_entries` | Lyrics | NOT_TESTED | `sloppy_settings.inc:871` |
| `set_library_entries` | All songs | NOT_TESTED | `sloppy_settings.inc:889` |
| `set_library_entries` | Albums | NOT_TESTED | `sloppy_settings.inc:890` |
| `set_library_entries` | Artists | NOT_TESTED | `sloppy_settings.inc:891` |
| `set_library_entries` | Album artists | NOT_TESTED | `sloppy_settings.inc:892` |
| `set_library_entries` | Files | NOT_TESTED | `sloppy_settings.inc:893` |
| `set_library_entries` | Library options | NOT_TESTED | `sloppy_settings.inc:894` |
| `set_library_entries` | Lyrics and covers | NOT_TESTED | `sloppy_settings.inc:895` |
| `set_library_entries` | Update database | NOT_TESTED | `sloppy_settings.inc:896` |

## Page constructors (including dynamic titles)

One row per `page_new(...)` call site in Sloppy. Nonliteral expressions are shown verbatim and must be expanded against actual runtime conditions; multiple call sites may open the same visible page.

| Page title expression | Status | Source |
|---|---|---|
| `const char *title` | NOT_TESTED | `sloppy.c:2460` |
| `""` | NOT_TESTED | `sloppy.c:4946` |
| `"Albums"` | NOT_TESTED | `sloppy.c:5621` |
| `"Songs"` | NOT_TESTED | `sloppy.c:5788` |
| `name` | NOT_TESTED | `sloppy.c:6154` |
| `"Album artists"` | NOT_TESTED | `sloppy.c:6210` |
| `TG_NAME(id)` | NOT_TESTED | `sloppy.c:6250` |
| `"Artists"` | NOT_TESTED | `sloppy.c:6338` |
| `name` | NOT_TESTED | `sloppy.c:6416` |
| `"Genres"` | NOT_TESTED | `sloppy.c:6447` |
| `"Years"` | NOT_TESTED | `sloppy.c:6488` |
| `"Reset all settings?"` | NOT_TESTED | `sloppy.c:7175` |
| `"Music"` | NOT_TESTED | `sloppy.c:7433` |
| `"Dual boot screen"` | NOT_TESTED | `sloppy.c:7533` |
| `"Open Rockbox?"` | NOT_TESTED | `sloppy.c:7542` |
| `"2048"` | NOT_TESTED | `sloppy_2048.inc:456` |
| `v->title` | NOT_TESTED | `sloppy_abs.inc:238` |
| `have ? s.name : "Audiobookshelf"` | NOT_TESTED | `sloppy_abs.inc:1213` |
| `"Settings icon"` | NOT_TESTED | `sloppy_appearance.inc:909` |
| `"Theme"` | NOT_TESTED | `sloppy_appearance.inc:997` |
| `"Home layout"` | NOT_TESTED | `sloppy_appearance.inc:1069` |
| `"Now Playing"` | NOT_TESTED | `sloppy_appearance.inc:1253` |
| `"USB mode screen"` | NOT_TESTED | `sloppy_appearance.inc:1322` |
| `"Cover Flow"` | NOT_TESTED | `sloppy_appearance.inc:1336` |
| `"Lock screen"` | NOT_TESTED | `sloppy_appearance.inc:1355` |
| `"Screen sleep"` | NOT_TESTED | `sloppy_appearance.inc:1408` |
| `"Sound effects"` | NOT_TESTED | `sloppy_appearance.inc:1419` |
| `for_wall ? "Wallpaper color" : "Accent color"` | NOT_TESTED | `sloppy_appearance.inc:1599` |
| `lock ? "Lock wallpaper" : "Home wallpaper"` | NOT_TESTED | `sloppy_appearance.inc:1752` |
| `"Arcade"` | NOT_TESTED | `sloppy_arcade.inc:382` |
| `r->name` | NOT_TESTED | `sloppy_arcade.inc:1279` |
| `title` | NOT_TESTED | `sloppy_arcade.inc:1414` |
| `name` | NOT_TESTED | `sloppy_arcade.inc:1432` |
| `"Pairing"` | NOT_TESTED | `sloppy_bluetooth.inc:999` |
| `mac ? "Rename" : "Player name"` | NOT_TESTED | `sloppy_bluetooth.inc:1177` |
| `"SBC quality"` | NOT_TESTED | `sloppy_bluetooth.inc:1221` |
| `d->name` | NOT_TESTED | `sloppy_bluetooth.inc:1250` |
| `"Forget device?"` | NOT_TESTED | `sloppy_bluetooth.inc:1317` |
| `"Bluetooth"` | NOT_TESTED | `sloppy_bluetooth.inc:1538` |
| `"Receive from phone"` | NOT_TESTED | `sloppy_bluetooth.inc:1896` |
| `""` | NOT_TESTED | `sloppy_books.inc:643` |
| `view == BK_V_FINISHED ? "Finished" : "Continue listening"` | NOT_TESTED | `sloppy_books.inc:849` |
| `key` | NOT_TESTED | `sloppy_books.inc:877` |
| `which == AB_S_SERIES ? "Series" : "Authors"` | NOT_TESTED | `sloppy_books.inc:913` |
| `"Library"` | NOT_TESTED | `sloppy_books.inc:1072` |
| `"Audiobooks"` | NOT_TESTED | `sloppy_books.inc:1141` |
| `pls_name` | NOT_TESTED | `sloppy_browse.inc:239` |
| `"Rename"` | NOT_TESTED | `sloppy_browse.inc:320` |
| `t` | NOT_TESTED | `sloppy_browse.inc:351` |
| `t` | NOT_TESTED | `sloppy_browse.inc:525` |
| `"Playlists"` | NOT_TESTED | `sloppy_browse.inc:622` |
| `"Playroom"` | NOT_TESTED | `sloppy_browse.inc:682` |
| `"Car mode"` | NOT_TESTED | `sloppy_car.inc:329` |
| `"Flip a Coin"` | NOT_TESTED | `sloppy_chance.inc:940` |
| `"Magic 8 Ball"` | NOT_TESTED | `sloppy_chance.inc:1578` |
| `"Chess"` | NOT_TESTED | `sloppy_chess.inc:1720` |
| `"Clicker"` | NOT_TESTED | `sloppy_clicker.inc:377` |
| `"Erase GabagoolOS data?"` | NOT_TESTED | `sloppy_erase.inc:120` |
| `name` | NOT_TESTED | `sloppy_files.inc:580` |
| `k < 0 ? "New folder" : "Rename"` | NOT_TESTED | `sloppy_files.inc:696` |
| `"Already there"` | NOT_TESTED | `sloppy_files.inc:841` |
| `title` | NOT_TESTED | `sloppy_files.inc:1106` |
| `t` | NOT_TESTED | `sloppy_files.inc:1448` |
| `fm_base(path)` | NOT_TESTED | `sloppy_files.inc:1707` |
| `fm_base(path)` | NOT_TESTED | `sloppy_files.inc:1868` |
| `title` | NOT_TESTED | `sloppy_files.inc:2085` |
| `"Flappy Bird"` | NOT_TESTED | `sloppy_flappy.inc:893` |
| `"Here lies..."` | NOT_TESTED | `sloppy_grave.inc:231` |
| `"Skip Graveyard"` | NOT_TESTED | `sloppy_grave.inc:380` |
| `title` | NOT_TESTED | `sloppy_history.inc:365` |
| `title` | NOT_TESTED | `sloppy_history.inc:601` |
| `"For you"` | NOT_TESTED | `sloppy_history.inc:837` |
| `"Lyrics and covers"` | NOT_TESTED | `sloppy_libjob.inc:202` |
| `"Pin to start"` | NOT_TESTED | `sloppy_metro.inc:1573` |
| `"Metronome"` | NOT_TESTED | `sloppy_metronome.inc:195` |
| `b` | NOT_TESTED | `sloppy_mixtape.inc:375` |
| `"Choose Food"` | NOT_TESTED | `sloppy_pet.inc:588` |
| `pet.crisis ? "Needs Help" : "Manic"` | NOT_TESTED | `sloppy_pet.inc:646` |
| `"End Pet Life?"` | NOT_TESTED | `sloppy_pet.inc:726` |
| `"Pocket Pet"` | NOT_TESTED | `sloppy_pet.inc:772` |
| `"Choose a Pet"` | NOT_TESTED | `sloppy_pet.inc:941` |
| `"Name Your Pet"` | NOT_TESTED | `sloppy_pet.inc:998` |
| `"Games"` | NOT_TESTED | `sloppy_pet.inc:1134` |
| `titles[kind]` | NOT_TESTED | `sloppy_pet_games.inc:1036` |
| `"Song info"` | NOT_TESTED | `sloppy_playback.inc:125` |
| `"Save preset"` | NOT_TESTED | `sloppy_playback.inc:2341` |
| `t` | NOT_TESTED | `sloppy_playback.inc:2843` |
| `"Find headphones"` | NOT_TESTED | `sloppy_playback.inc:2886` |
| `"Headphones"` | NOT_TESTED | `sloppy_playback.inc:2903` |
| `t` | NOT_TESTED | `sloppy_playback.inc:3116` |
| `"Equalizer"` | NOT_TESTED | `sloppy_playback.inc:3145` |
| `"Tone tuning"` | NOT_TESTED | `sloppy_playback.inc:3508` |
| `"Playback"` | NOT_TESTED | `sloppy_playback.inc:3552` |
| `"Sleep timer"` | NOT_TESTED | `sloppy_playback.inc:4148` |
| `"Display & lock"` | NOT_TESTED | `sloppy_playback.inc:4178` |
| `"Podcasts"` | NOT_TESTED | `sloppy_podcast.inc:398` |
| `"Unfollow"` | NOT_TESTED | `sloppy_podcast.inc:833` |
| `""` | NOT_TESTED | `sloppy_podcast.inc:869` |
| `"Find a podcast"` | NOT_TESTED | `sloppy_podcast.inc:993` |
| `pod_find_q` | NOT_TESTED | `sloppy_podcast.inc:1025` |
| `""` | NOT_TESTED | `sloppy_podcast.inc:1110` |
| `"Add by address"` | NOT_TESTED | `sloppy_podcast.inc:1178` |
| `"Import or export"` | NOT_TESTED | `sloppy_podcast.inc:1207` |
| `"Downloads"` | NOT_TESTED | `sloppy_podcast.inc:1368` |
| `"24 Points"` | NOT_TESTED | `sloppy_points.inc:319` |
| `"Music Bip Bop Smarty"` | NOT_TESTED | `sloppy_quiz.inc:2279` |
| `"Music Bip Bop Smarty"` | NOT_TESTED | `sloppy_quiz.inc:2555` |
| `"Sloppy FM"` | NOT_TESTED | `sloppy_radio.inc:1594` |
| `"Ragdoll"` | NOT_TESTED | `sloppy_ragdoll.inc:1004` |
| `"Contents"` | NOT_TESTED | `sloppy_reader.inc:789` |
| `name` | NOT_TESTED | `sloppy_reader.inc:844` |
| `"Books"` | NOT_TESTED | `sloppy_reader.inc:1183` |
| `"Phone remote"` | NOT_TESTED | `sloppy_remote.inc:371` |
| `"Screensaver"` | NOT_TESTED | `sloppy_saver.inc:352` |
| `"User token"` | NOT_TESTED | `sloppy_scrobble.inc:196` |
| `"Last.fm"` | NOT_TESTED | `sloppy_scrobble.inc:283` |
| `"Last.fm password"` | NOT_TESTED | `sloppy_scrobble.inc:336` |
| `"Scrobbling"` | NOT_TESTED | `sloppy_scrobble.inc:392` |
| `artists ? "Artists" : "Albums"` | NOT_TESTED | `sloppy_search.inc:120` |
| `scope == SQ_SCOPE_SETTINGS ? "Search settings" : "Search"` | NOT_TESTED | `sloppy_search.inc:716` |
| `"Advanced"` | NOT_TESTED | `sloppy_settings.inc:1254` |
| `"Settings"` | NOT_TESTED | `sloppy_settings.inc:1275` |
| `"Customization"` | NOT_TESTED | `sloppy_settings.inc:1300` |
| `"Library options"` | NOT_TESTED | `sloppy_settings.inc:1341` |
| `"Folders to scan"` | NOT_TESTED | `sloppy_settings.inc:1427` |
| `"Split on"` | NOT_TESTED | `sloppy_settings.inc:1494` |
| `"Keep together"` | NOT_TESTED | `sloppy_settings.inc:1517` |
| `"Your library"` | NOT_TESTED | `sloppy_settings.inc:1576` |
| `"Settings layout"` | NOT_TESTED | `sloppy_settings.inc:1638` |
| `"Impulse responses"` | NOT_TESTED | `sloppy_settings.inc:1797` |
| `"Sound"` | NOT_TESTED | `sloppy_settings.inc:2091` |
| `"Buttons"` | NOT_TESTED | `sloppy_settings.inc:2240` |
| `"Notification Center"` | NOT_TESTED | `sloppy_settings.inc:2530` |
| `"Arrange Music"` | NOT_TESTED | `sloppy_settings.inc:2610` |
| `"Arrange apps and games"` | NOT_TESTED | `sloppy_settings.inc:2667` |
| `"Time and power"` | NOT_TESTED | `sloppy_settings.inc:2733` |
| `"Lyrics"` | NOT_TESTED | `sloppy_settings.inc:2834` |
| `"Language"` | NOT_TESTED | `sloppy_settings.inc:2911` |
| `slot ? "Second keyboard" : "First keyboard"` | NOT_TESTED | `sloppy_settings.inc:2948` |
| `"Keyboards"` | NOT_TESTED | `sloppy_settings.inc:2969` |
| `"Text size"` | NOT_TESTED | `sloppy_settings.inc:3001` |
| `"Screenshot"` | NOT_TESTED | `sloppy_shot.inc:313` |
| `"Snake"` | NOT_TESTED | `sloppy_snake.inc:1651` |
| `"Spacey Lines"` | NOT_TESTED | `sloppy_spacey.inc:446` |
| `"Freaky Spoon"` | NOT_TESTED | `sloppy_spoon.inc:1583` |
| `spo.name[0] ? spo.name : "Spotify playlist"` | NOT_TESTED | `sloppy_spotify.inc:206` |
| `"Spotify playlists"` | NOT_TESTED | `sloppy_spotify.inc:276` |
| `"Find a station"` | NOT_TESTED | `sloppy_stations.inc:500` |
| `"Internet radio"` | NOT_TESTED | `sloppy_stations.inc:536` |
| `hero ? "" : v->title` | NOT_TESTED | `sloppy_subsonic.inc:193` |
| `"Search"` | NOT_TESTED | `sloppy_subsonic.inc:981` |
| `"Music servers"` | NOT_TESTED | `sloppy_subsonic.inc:1257` |
| `id ? s.name : "Add a server"` | NOT_TESTED | `sloppy_subsonic.inc:1329` |
| `"Sudoku"` | NOT_TESTED | `sloppy_sudoku.inc:501` |
| `"Start over?"` | NOT_TESTED | `sloppy_taste.inc:719` |
| `"Your taste"` | NOT_TESTED | `sloppy_taste.inc:2303` |
| `"Hidden artists"` | NOT_TESTED | `sloppy_taste.inc:2460` |
| `"Previous version"` | NOT_TESTED | `sloppy_update.inc:269` |
| `"Software update"` | NOT_TESTED | `sloppy_update.inc:396` |
| `"Wi-Fi"` | NOT_TESTED | `sloppy_wifi.inc:763` |
| `ssid` | NOT_TESTED | `sloppy_wifi.inc:824` |
| `"Other network"` | NOT_TESTED | `sloppy_wifi.inc:902` |
| `"Transfer music"` | NOT_TESTED | `sloppy_wifi.inc:958` |
| `"Time zone"` | NOT_TESTED | `sloppy_wifi.inc:1054` |

Inventory checksum: **39** Settings/Customization/Library static entries and **164** `page_new` call sites, counted from this source snapshot. Not yet a complete runtime inventory: row actions, conditional submenus, generated search/file/library rows and dialogs need traversal. Do not change `NOT_TESTED` to `VERIFIED` without a corresponding physical observation and regression check.
