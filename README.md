# FallenDice

A story-driven ASCII RPG in C++17.

## Vision

FallenDice is narrative-first: choices, dialogue, and a story. This is **not** a
dice-mechanics game despite the name.

Visual target: full-color ASCII where every cell has its own glyph, foreground
color, and background color. Pixel-art scenes are converted into glyph grids,
with animated grass, dense shading, and 60+ FPS.

## Hard rules

- **Language/build:** C++17, CMake. Must build on Linux, Raspberry Pi (ARM, weak
  GPU), and Windows.
- **Dependencies:** keep them minimal — SDL2 (window + input), miniaudio (single
  header, audio), stb_image (single header), nlohmann/json or similar. Vendor
  headers or use CMake `FetchContent` so a fresh clone builds with one command.
- **Draw target:** a `CellGrid` (glyph + fg + bg per cell) is the *only* thing game
  code draws to. No game code talks to SDL/OpenGL/terminal directly.
- **Swappable renderers:** renderers live behind a `Renderer` interface. SDL2
  bitmap-font-atlas backend now; ANSI truecolor terminal backend later.
- **Audio is optional:** the game must run normally when no audio device exists.
- **Content is data:** story content lives in JSON files, never hardcoded —
  scenes, dialogue, choices, conditions, flags. A scene graph with state flags
  and a journal.
- **Keep it small:** readable code, no premature abstraction. Prefer simple,
  direct solutions that fit in a few files.
- **Commit per milestone.** Do not start the next milestone until the current one
  is reviewed and approved.

## Layout

```
README.md                 project guide (this file)
AGENTS.md                 short agent note pointing here
CMakeLists.txt
assets/art/test.png       sample scene for the image demo
third_party/stb_image.h   vendored image loader (v2.34)
src/
  CellGrid.hpp/.cpp       core cell buffer (no SDL dependency)
  Renderer.hpp            backend interface + options
  SdlRenderer.hpp/.cpp    SDL2 font-atlas backend
  Font8x8.hpp             embedded public-domain 8x8 bitmap font
  image_to_cells.hpp/.cpp image -> CellGrid converter (no SDL)
  main.cpp                entry point, loops, FPS, test pattern, image demo
```

## Build and run (Linux)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/fallendice                        # animated test pattern
./build/fallendice assets/art/test.png    # image-to-ASCII demo
```

The first configure fetches and builds SDL2 if the system does not provide it.
stb_image is vendored in `third_party/`, so no extra package is needed.

## Image-to-cells tuning

Defaults live in `src/image_to_cells.hpp` (`ImageToCellsOptions`):

- `ramp` — brightness ramp, default `" .:-=+*#%@"`. Reorder or replace characters.
- `contrast` — 1.0 = unchanged; higher spreads the ramp.
- `gamma` — >1 darkens midtones, <1 brightens them.
- `cellAspect` — cell height / width, default 2.0. The demo derives it from the
  renderer cell size (8x16 -> 2.0); change the demo cell size in `runImageDemo()`
  in `src/main.cpp`.
- `backgroundDarken` — background = cell average color * this (default 0.38).
- `edgeThreshold` — Sobel strength needed to use `| / \ - _` glyphs (default
  0.5; set to 0 to disable edge glyphs).

The converter cover-fits the image (crops overflow) and is re-run whenever the
window size changes.

## Milestones

1. **Done:** CMake project opens an SDL2 window; `CellGrid` + font-atlas
   renderer draws a colored-glyph test pattern; window is resizable; FPS counter
   in a corner.
2. **Done:** image-to-ASCII converter; `./build/fallendice <png>` renders a PNG
   as colored glyphs with edge glyphs, resizable, re-converted on resize.
3. **Next (not started):** Animated grass.
4. Typewriter dialogue with Undertale-style blip sound.
5. JSON scene loader.
6. Music (.ogg).
7. Raspberry Pi and Windows builds.
