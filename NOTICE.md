# Credits and licences

GabagoolOS is free software under the GNU General Public License, version 2
or (at your option) any later version. The full text is in `docs/COPYING`.

## What it is built on

- **Rockbox** (https://www.rockbox.org), GPL v2 or later. The playback engine,
  codecs, DSP, database, plugins, the Doom and Game Boy ports and most of this
  tree are the work of the Rockbox project and its contributors. Their names
  are in `docs/CREDITS`.
- **Rockbox for the HiBy R1** fork (WillNHT, https://github.com/WillNHT/rockbox-hiby-r1),
  built on **bahusoid's Rockbox Audiobook Mod** (https://github.com/bahusoid/rockbox).
  The R1 port, the audiobook library and many device fixes come from these.
  The fork's own README is kept at `docs/README-rockbox-hiby-r1-fork.md`.
- **LVGL** 9 (https://lvgl.io), MIT licence (`lib/lvgl/LICENCE.txt`). Draws
  the GabagoolOS interface. Its copy of **lodepng** (zlib licence) reads and
  writes PNGs.
- **stb_image** (`lib/stb`), public domain or MIT.
- **libmad** (MP3) and **FAAD2** (AAC), GPL v2 or later, copied into
  `apps/sloppy/mad` and `apps/sloppy/faad` for internet radio. Their own
  `COPYING` files are beside them.
- The Game Boy core in `apps/sloppy/gb` is Rockbox's **rockboy** (from gnuboy),
  GPL v2.

## Fonts (SIL Open Font License 1.1)

- **Source Sans 3**, Adobe.
- **Shrikhand**, Jonny Pinhorn.
- **Noto Sans Hebrew**, **Noto Sans Arabic** and **Noto Sans SC**
  (Simplified Chinese, plus the traditional forms and Japanese kanji in the
  letter packs), Google.
- **Noto Sans KR** (Korean: every modern Hangul syllable and the jamo) and
  **Noto Sans Thai**, in the letter packs, Google.
- **Montserrat** (LVGL's built-in symbol font), Julieta Ulanovsky.

Licence texts: `sloppy-dev/fonts-src/` and `apps/sloppy/fonts/`.

## Data

- **Unicode Unihan database** (Unicode, Inc., Unicode licence): the readings,
  frequencies and character sets behind the pinyin keyboard and the Chinese
  letter packs (`sloppy-dev/kb/gen-pinyin.py`). Unicode's compatibility
  decompositions give the Arabic unshaping table.
- **Keyboard word lists** (`sloppy-dev/kb/words-*.txt`): written for
  GabagoolOS, not copied from a corpus.
- **Wallpapers** (`apps/sloppy/wallpapers/README.md`): the Orion Nebula by
  Bryan Goff (Unsplash Licence); the Pillars of Creation by NASA, ESA, CSA and
  STScI; the Nexus background and pulse from the Android Open Source Project
  (Apache 2.0, `NEXUS-NOTICE`).
- **Trivia**: the first quiz groups adapt factual topics from QuizWitz's 2026
  movie and TV roundup; the wording was written for GabagoolOS.

## Online services (used only when you turn on Wi-Fi and use the feature)

- **LRCLIB** (https://lrclib.net): lyrics.
- **radio-browser** (https://www.radio-browser.info): the internet radio
  directory. **ip-api.com** answers "which country am I in" for Radio near you.
- **AutoEq** by Jaakko Pasanen (https://github.com/jaakkopasanen/AutoEq):
  headphone correction profiles, fetched from GitHub.
- **ListenBrainz** (https://listenbrainz.org): scrobbling, with your own token.
- **NTP** (pool.ntp.org, time.windows.com): the clock.

No analytics, no tracking, no accounts with us.

## Not included

- No game cartridges. Bring your own and put them in `Games/`.
- The DOOM shareware episode (`doom1.wad`, id Software) ships unmodified in
  the player zip under its shareware terms; it is not part of this source.

## Bluetooth stack (FiiO M6 target only)

The M6's Bluetooth audio path is a prebuilt backend built from
[BTstack](https://github.com/bluekitchen/btstack) by BlueKitchen GmbH. Only
its A2DP-source example and the M6's SLink transport glue live in this tree
(`utils/m6-btstack/`); the library itself is linked, not vendored.

BTstack's licence carries a restriction that a plain BSD grant does not, and
it applies to this project as well:

> 4. Any redistribution, use, or modification is done solely for personal
>    benefit and not for any commercial purpose or for monetary gain.

Practically: GabagoolOS for the M6 is a non-commercial, personal project, which
this permits. Anyone who wants to sell a device or an image built from it must
not ship this backend and needs their own licence from BlueKitchen. The player
and the backend are separate binaries, so the backend can be left out of a
distribution without touching the GPL player.

## FiiO M6 port

The FiiO M6 target in this repository (native Linux hosted on the stock
Android kernel, M6 candidate launcher, M6 documentation) is a community port
maintained at https://github.com/ruslan-k/fiio-m6-gabagoolOS. It is not an official
FiiO firmware and is not affiliated with FiiO. The stock kernel, vendor
libraries and firmware images it runs on remain the property of their owners
and are not redistributed here.
