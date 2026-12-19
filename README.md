# GabagoolOS

A music player interface for the HiBy R1, built on Rockbox.

GabagoolOS replaces the R1's screens with its own: a tile or list home, a fast
library that stays smooth at tens of thousands of songs, a Now Playing screen
with synced lyrics, a parametric equalizer with AutoEq, internet radio,
audiobooks with bookmarks, Bluetooth and AirPlay. The extras (games, a pocket
pet, a quiz) are there if you want them and out of the way if you don't.

Builds, install steps and the way back to stock are on the
[releases page](https://github.com/SmallGaps/gabagoolOS/releases) and the
[project site](https://smallgaps.github.io/gabagoolOS/).

## Where things are

| Area | Path |
| --- | --- |
| The GabagoolOS interface (LVGL) | `apps/sloppy/` |
| Its tests and the screen audit | `apps/sloppy/tests/` |
| Font, keyboard and language generators | `sloppy-dev/` |
| R1 device code | `firmware/target/hosted/hiby/`, `apps/hiby_bluetooth.c` |
| The boot menu | `bootloader/hibyos_linux.c` |
| Boot-menu image patcher | `tools/r1_patcher/r1_patcher.sh` |
| Everything else | upstream Rockbox |

Files and functions are still named `sloppy_*`: the project's working name
before it became GabagoolOS.

## Building

The player is a Rockbox "hosted" build for the R1's MIPS Linux.

```sh
mkdir build && cd build
../tools/configure --target=hibyr1 --type=N
make -j"$(nproc)" && make zip          # rockbox.zip for the card
```

You need Rockbox's MIPS toolchain (`tools/rockboxdev.sh`, target `y`). The
boot menu is `--type=B`; `tools/r1_patcher/r1_patcher.sh <stock r1.upt>
bootloader.r1` puts it into a copy of HiBy's own update file.

The interface also builds on a desktop for tests: see `apps/sloppy/tests/`.

## How it was made

GabagoolOS was written with heavy help from AI coding tools, steered,
reviewed and tested by people on real R1s. It is tested the boring way: a
harness that drives every screen in every theme, language and text size and
fails on any clipped, overlapping, too-faint or too-small element; fuzzing;
AddressSanitizer runs; and numeric proofs for the equalizer's DSP against
Rockbox's original filters.

## Licence

GPL v2 or later, like Rockbox. Credits for everything this is built on are in
[NOTICE.md](NOTICE.md).
