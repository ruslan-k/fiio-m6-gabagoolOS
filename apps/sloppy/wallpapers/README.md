# Wallpaper sources

- `orion.jpg`: [Orion Nebula photograph by Bryan Goff](https://unsplash.com/photos/orion-nebula-astrophotography-f7YQo-eYHdM), used under the [Unsplash License](https://unsplash.com/license). Cropped to a portrait view for the 480×800 screen.
- `pillars.png`: [Pillars of Creation (NIRCam) in the Eagle Nebula](https://science.nasa.gov/asset/webb/pillars-of-creation-nircam-image/). Credit: NASA, ESA, CSA, STScI; image processing by Joseph DePasquale, Anton Koekemoer, and Alyssa Pagan (STScI). Cropped to fit 480×800.
- `red_roots.png`: original generated artwork for this project.
- `nexus_background.png`: the original [AOSP Nexus Live Wallpaper pyramid background](https://android.googlesource.com/platform/packages/wallpapers/Basic/+/refs/heads/eclair-passion-release/res/drawable-hdpi/pyramid_background.png), cropped to the screen. The four-color moving pulse effect follows the [original AOSP implementation](https://android.googlesource.com/platform/packages/wallpapers/Basic/+/refs/heads/eclair-passion-release/res/raw/nexus.rs), adapted for GabagoolOS and LVGL. AOSP's license text is in `NEXUS-NOTICE`.

## On the card (`card/`, copied to `.rockbox/wallpapers/` by the zip)

Raw 480×800 RGB565, read only when shown. Made with `make_card.swift` (`wp <source> <out> <x> <y> <zoom>`: the crop's
centre as a fraction of the picture, then the zoom), from the sizes named below; `card_previews.inc` holds the
picker's samples (every 8th pixel, see the generator in the commit).

- `horsehead`: [Horsehead Nebula (NIRCam)](https://esawebb.org/images/weic2411a/), publicationjpg, 0.72 0.5 1. Credit: ESA/Webb, NASA, CSA, K. Misselt (University of Arizona) and A. Abergel (IAS/University Paris-Saclay, CNRS). [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- `rho-ophiuchi`: [Rho Ophiuchi cloud complex](https://esawebb.org/images/weic2316a/), 0.5 0.5 1. Credit: NASA, ESA, CSA, STScI, K. Pontoppidan (STScI), A. Pagan (STScI).
- `cats-paw`: [Cat's Paw Nebula (NIRCam)](https://esawebb.org/images/weic2513a/), 0.5 0.5 1. Credit: NASA, ESA, CSA, STScI.
- `lynds-483`: [Lynds 483 (NIRCam)](https://esawebb.org/images/weic2503a/), 0.5 0.5 1. Credit: NASA, ESA, CSA, STScI.
- `red-spider`: [The Red Spider Nebula](https://esawebb.org/images/potm2510a/), 0.5 0.5 1. Credit: ESA/Webb, NASA & CSA, J. H. Kastner (Rochester Institute of Technology). CC BY 4.0.
- `herbig-haro`: [Herbig-Haro 46/47 (NIRCam)](https://esawebb.org/images/weic2319a/), 0.5 0.5 1. Credit: NASA, ESA, CSA, J. DePasquale (STScI).
- `ic-348`: [Star-forming region IC 348 (NIRCam)](https://esawebb.org/images/weic2619a/), 0.5 0.5 1. Credit: ESA/Webb, NASA, CSA, K. Luhman, C. Alves De Oliveira, M. Zamani (ESA/Webb). CC BY 4.0.
- `westerlund-1`: [Westerlund 1](https://esawebb.org/images/potm2409a/), 0.5 0.5 1. Credit: ESA/Webb, NASA & CSA, M. Zamani (ESA/Webb), M. G. Guarcello (INAF-OAPA) and the EWOCS team. CC BY 4.0.
- `red-panda`: [photo by Julien Mussard](https://unsplash.com/photos/red-panda-OApeDBma_zY), 2000 px wide, 0.5 0.5 1, [Unsplash License](https://unsplash.com/license).
- `hedgehog`: [photo by Arif Hidayat](https://unsplash.com/photos/hedgehog-on-white-sand-during-daytime-mGQ5-MTqRbQ), 2000 px wide, 0.5 0.5 1, Unsplash License.
- `fox`: [photo by Jeremy Hynes](https://unsplash.com/photos/brown-fox-on-green-grass-during-daytime-l_eSPV-eW8o), 2000 px wide, 0.45 0.62 1.25, Unsplash License.

Run `python3 make_embedded.py orion pillars red_roots nexus_background` on macOS to regenerate the RGB565 arrays and picker previews from these source images. The included arrays are the assets rendered by GabagoolOS; source images are retained for future crops.
