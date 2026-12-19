# The radio globe's card files

Made by `sloppy-dev/gen-globe.swift` and copied to `.rockbox/globe/` by `tools/buildzip.pl`.

- `world.bin`: the world in equirectangular RGB565 (1024 x 512), with a plane of land, shore and sea and a plane
  of countries. Drawn from Natural Earth's 1:110m Admin 0 countries (public domain, naturalearthdata.com).
- `countries.txt`: each country's code, middle and name in the player's languages, from the same Natural Earth file.
- `dots.bin`: where stations are, one dot each two degrees, from the station directory radio-browser.info.

To make them again:

    swiftc -O sloppy-dev/gen-globe.swift -o gen-globe
    ./gen-globe ne_110m_admin_0_countries.geojson stations.json apps/sloppy/globe
