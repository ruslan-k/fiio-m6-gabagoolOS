# Upstream sync: GabagoolOS 1.2.9 → 1.5 on FiiO M6

Status: **migration started.** First groups landed: eight redirect hops
(`18674b9`) and the original release year with its tagcache tag and magic bump
(`9bd3193`).

## Identity

- Original upstream version: **v1.2.9**
- Target upstream version: **v1.5** ("Santa's In Town")
- Common ancestor / merge base: `4521bd0b7e9439dbd2cda40cd0f6051315f2f47c` (v1.2.9)
- Upstream target: `6b6db49326069b4c8f53fd8b6005b12a90f0dc4c` (tag `v1.5`, one commit)
- M6 baseline: `71392aa` (tag `m6-pre-upstream-1.5`, branch `sync/1.2.9-m6`)
- Integration branch: `integration/upstream-1.5-m6`, worktree
  `gabagoolos/integration-1.5`
- Upstream remote: `origin` (`https://github.com/SmallGaps/gabagoolOS.git`),
  never pushed to. Our fork is `fork`
  (`https://github.com/ruslan-k/fiio-m6-gabagoolOS.git`).

## Shape of the diff

- Upstream v1.2.9..v1.5: **1 commit, 228 files** (113 added, 0 deleted).
- Our M6 work v1.2.9..HEAD: **205 files**.
- Overlapping files: **33** (list below) — these are the only real merge
  points; everything else is either upstream-only (195 files) or M6-only.
- Files by area in the upstream diff: `apps/sloppy` 178, `apps/` 15,
  `sloppy-dev/lang` 10, `lib/rbcodec` 10, `firmware/target` 8,
  `firmware/export` 2, `lib/lvgl` 1, `README.md`, `.export-rev`, `docs/`.

## Overlapping files (33)

```
apps/main.c
apps/settings_list.c
apps/tagcache.c
apps/tagcache.h
apps/SOURCES
apps/sloppy/sloppy.c
apps/sloppy/sloppy.h
apps/sloppy/sloppy_int.h
apps/sloppy/sloppy_art.c
apps/sloppy/sloppy_bluetooth.inc
apps/sloppy/sloppy_net.c
apps/sloppy/sloppy_playback.inc
apps/sloppy/sloppy_power.inc
apps/sloppy/sloppy_settings.inc
apps/sloppy/sloppy_lockplayer.inc
apps/sloppy/sloppy_report.inc
apps/sloppy/sloppy_search.inc
apps/sloppy/sloppy_lang_table.h
apps/sloppy/sloppy_lang_{cs,it,ja,nl,pl,pt,ru,zh}.h
apps/sloppy/tests/{batch_e.inc,bt_test.c,meta_fuzz.c,run-bt-tests.sh,run-meta-fuzz.sh,ui_test.c}
README.md
```

`apps/sloppy/sloppy.c`, `sloppy_net.c`, `sloppy_playback.inc`,
`sloppy_power.inc` and `sloppy_settings.inc` carry the bulk of our M6
adaptations (command channel, hosted ALSA, M6 power/battery nodes, sandbox
paths), so they must be resolved hunk by hunk against all three versions, not
by whole-file ours/theirs.

## Feature groups

Groups are ordered by the priority in the project brief. Each is migrated as
its own commit series with RED/GREEN tests.

| # | Group | Upstream files | Priority | Initial status |
|---|-------|----------------|----------|----------------|
| G1 | Host test harness + new test suites (abrepeat, album shuffle, artist art, playlist reorder, NES stubs) | `apps/sloppy/tests/*` | P1 | PLANNED |
| G2 | Playback correctness: faster track switching, recovery after repeatedly failing track | `sloppy_playback.inc`, `playback.c`, `pcmbuf.c` | P1 | PARTIAL - recovery code and host test ported; device regression pending |
| G3 | HTTPS certificate verification | `sloppy_net.c` | P1 | REVIEWED NO-GO — checked-download API + host test on `g3-checked-download-review`, not merged; P1 findings below |
| G4 | Library/metadata correctness (tagcache, rbcodec) | `tagcache.c`, `lib/rbcodec/*` | P1 | DONE - original release year shipped (`9bd3193`), host test passes; rest of the rbcodec diff is the same feature |
| G5 | Memory/resource optimisations | `apps/sloppy/*` | P1 | PLANNED |
| G6 | Bluetooth recovery | `sloppy_bluetooth.inc` | P1 | PLANNED |
| G7 | Star ratings, top rated, shuffle albums, A-B repeat | `sloppy_playback.inc`, `sloppy.c`, `tagcache` | P2 | PARTIAL — album-shuffle layout + property test imported and HOST-VERIFIED; UI/queue wiring pending; A-B core REVIEWED NO-GO and reverted, test on `abrepeat-review-d28b749` |
| G8 | Artist photos, original release year, multi-disc compilations | `sloppy_art.c`, `tagcache.c` | P2 | PLANNED |
| G9 | Jellyfin/Emby, hide apps and games, Control Centre, gestures, music count, translations | `sloppy_net.c`, `sloppy.c`, `lang/*` | P2 | PARTIAL — hide apps and games ported from v1.5 (order + hidden ids, eye toggle); file format and simulator toggle HOST-VERIFIED, restart persistence verified. The rest is PLANNED |
| G10 | Sleep with screen off (battery) | `sloppy_power.inc` | P2 | PLANNED — R1 numbers do not transfer, needs M6 measurement first |
| G11 | Audio extras (per-output EQ/crossfeed, line out, untouched mode, swap L/R, USB DAC, BT sound settings) | `sloppy_settings.inc`, `audiohw` | P3 | DEFERRED until analog output works |
| G12 | NES emulator | `apps/sloppy/nes/*` | P3 | DEFERRED |
| G13 | Cosmetic: snow, Santa, holiday mode | `sloppy.c` | P3 | DEFERRED |
| G14 | Infra: `.export-rev`, `lib/lvgl`, `docs/`, README | misc | P3 | PLANNED (docs part) |

### G3 checked-download review

The v1.5 `sl_net_dl_start_checked()` API, its Range continuation and a
standalone host test were ported and pass, but the independent review returned
**NO-GO** for production. The code is preserved on
`g3-checked-download-review` (commit `10f385b`), not in this branch.

P1 findings: the production Audiobookshelf caller still uses the legacy
downloader; `stop`/`done` are `volatile` rather than atomic; stop can block far
longer than the claimed second during DNS/TLS/send; HTTP 416 is treated as
whole without checking the remote size; 206 does not validate `Content-Range`
or the existing part's representation; an empty 200 leaves a stale part and
reports success; and the host test fakes the HTTP layer, so it does not prove
TLS certificate rejection, no-credential-on-failure, or real cancellation.

Re-land only after those are fixed and a local TLS integration test covers
certificate failure, wrong ranges, empty bodies and cancellation.

### G7 A-B repeat review

The upstream core was ported in `d28b749` and its 260-line host test passed,
but the independent review returned **NO-GO**: P0 for the PCM/DSP flush on an
internal turn and for an MP3 frame lost at the loop boundary; P1 for a pending
turn surviving marker changes, the 1000 ms seek heuristic, markers not owned by
their track, and a synthetic harness that never exercises the real seek/codec
paths. It was reverted in `b9e4fb1`; the work and test are preserved on branch
`abrepeat-review-d28b749`. Re-land only after those findings are fixed and the
test covers MP3/FLAC and the M6 config.

## Method

For every overlapping file:

1. Read the upstream hunk with `git diff v1.2.9 v1.5 -- <file>`.
2. Read our hunk with `git diff v1.2.9 HEAD -- <file>`.
3. Classify each hunk: M6-only, upstream-only, or conflicting intent.
4. Apply upstream-only hunks; adapt conflicting ones to the M6 semantics
   (hosted Linux, ALSA, sandbox paths, command channel, M6 power nodes).
5. Build the ARM target and the simulator.
6. Run `tests/run-all-host-tests.sh` plus the group's new test.
7. Device test only where the group touches runtime behaviour, against the
   `long`/`synth` synthetic cards.
8. Commit with upstream attribution (`Upstream: 6b6db49 <subject>`).

No whole-file `git checkout --theirs`. No rebase of our 205-file history. No
force push. M6 fixes landed after `71392aa` are merged forward into this
branch regularly so the two do not drift.

## Rejected / deferred

- Immediate merge of the upstream tree: rejected — 178 files collide with M6
  adaptations in `sloppy.c` alone.
- R1 hardware code inside G2/G6/G11 (DAC, mixer, USB gadget, charging,
  suspend, BT drivers): will not be taken without an Exynos 7270 adaptation.
- R1 sleep-mode battery figures: not claimed for M6 until measured.
- NES, holiday cosmetics: deferred behind P1/P2 works.

## Regression requirements per group

- G1: harness must run on the M6 tree without the R1-only assumptions
  (paths, `.rockbox`, SD layout).
- G2: `tests/run-device-transport-test.sh` stays green; new failing-track
  test must show a clean skip, not a crash or a stall.
- G3: certificate failure must fail closed; no plain-HTTP fallback.
- G4: Ogg tail-page regression (`run-ogg-library-test.sh`) and tagcache
  counts on both synthetic cards.
- G5: RSS/fd/thread ceilings measured before/after on the same scenario.
- G6: BT recovery must not patch over a missing controller; blocked when the
  M6 radio is not present.
- G10: idle/screen-off power measured on M6 before any suspend work; no
  hardware suspend before a proven wakeup path.

## 2026-12-08 - G2 scoping: what can move, and what cannot yet

Read the whole upstream hunk for "recovery after repeatedly failing track". It
is not a playback fix one can lift: the failure counter, the note that offers to
skip, and the car-mode "play by itself again" flag are one piece
(`sl_trouble_start` in `apps/sloppy/sloppy.c`, `trouble_note_tick` and
`trouble_skip_cb` in `sloppy_playback.inc`). Porting it means porting car mode's
restart policy with it - a behaviour change nobody asked for.

Decision: split G2. The portable core is "a track that fails almost immediately
counts, and after N in a row playback stops and says so", with no car-mode
involvement and no new UI. That goes in on its own with a host test; the note
and the car-mode rule stay deferred until the core is proven.
