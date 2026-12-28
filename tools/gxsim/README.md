# gxsim: WiiMC's interface drawn off the Wii

Runs WiiMC's real drawing code (libwiigui, FreeTypeGX, the `Menu_Draw*` routines of
`video.cpp`, the Pandora pages) on a small software stand-in for the Wii's graphics
chip, and writes the 640 x 480 frames it would put on screen. Made for tim47 (the pixel
grid) to see and test what cannot be seen without a Wii.

    ./build.sh <WiiMC>/source out -DNEW     # needs g++, libpng, libjpeg, freetype
    mkdir -p frames && ./out/sim frames     # light.ppm, stations.ppm, song.ppm + the placement test
    python3 show.py frames light            # the frame as a wide-screen TV shows it (stretched)

- `gx.cpp`: the stand-in (textured quads, nearest or bilinear filtering, blending; it samples
  pixels where the Wii does). `stub/`: just enough of libogc's headers.
- `scene.cpp`: the test scenes and the placement test: the same thing drawn at eight
  neighbouring positions must come out as the same pixels, only moved.
- Without `-DNEW` it builds against a source tree from before tim47, for a before picture
  (`cmp.py` puts the two side by side, magnified; it expects frames in /tmp/gx/old and /tmp/gx/new).
- The Pandora scenes read test covers from /tmp/pvart/0.jpg to 8.jpg if they are there.
- It shows what WiiMC hands to the video output. The Wii's stretch from 640 pixels to the
  TV signal, and the TV itself, are not part of it.
- `build_set.sh`, `settings.cpp`, `settings_extract.py` (tim58): the Settings pages. The page functions are
  taken from menu.cpp as they are; a "user" with a pointer and a d-pad opens every group, checks that every
  setting is explained and its text fits, and picks every choice. `out/sim frames` (add `43` for a 4:3 screen).

`build_hold.sh <source> <out>` and `<out>/sim`: a held d-pad in the real file list, with the two bars that never take the focus (`hold.cpp`). Compile an older source with a third argument `-DOLD`.
