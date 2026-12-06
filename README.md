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
assets/art/test.png       sample scene for the image and dialogue demos
third_party/stb_image.h   vendored image loader (v2.34)
third_party/miniaudio.h   vendored audio backend (v0.11.26)
src/
  CellGrid.hpp/.cpp       core cell buffer (no SDL dependency)
  Renderer.hpp            backend interface + options + input state
  SdlRenderer.hpp/.cpp    SDL2 font-atlas backend
  Font8x8.hpp             embedded public-domain 8x8 bitmap font
  image_to_cells.hpp/.cpp image -> CellGrid converter (no SDL)
  audio.hpp/.cpp          optional miniaudio blip synth (no files)
  text_box.hpp/.cpp       word-wrapped dialogue box + typewriter reveal
  grass_layer.hpp/.cpp    swaying grass layer (CellGrid only, no renderer)
  main.cpp                entry point, loops, FPS, test/image/dialogue demos
```

## Build and run (Linux)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/fallendice                        # dialogue demo over the test image
./build/fallendice --demo-text [png]      # same, optional background image
./build/fallendice --test                 # animated test pattern
./build/fallendice --audio-test           # 440 Hz tone for 1 second, then exit
./build/fallendice assets/art/test.png    # image-to-ASCII demo
```

In the dialogue demo, SPACE or ENTER reveals the current line instantly, then
advances to the next line. ESC quits. Move the mouse through the grass to push
blades aside; they spring back. The demo runs with no audio device; blips are
simply silent in that case.

The first configure fetches and builds SDL2 if the system does not provide it.
stb_image and miniaudio are vendored in `third_party/`, so no extra packages are
needed.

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

## Dialogue and audio tuning

The demo dialogue lives in `runDialogueDemo()` in `src/main.cpp`. Each line has a
speaker, text, and base pitch:

```cpp
{"Wanderer", "You're late. The dice fell hours ago.", 420.0f}
```

`TextBoxOptions` in `src/text_box.hpp` controls presentation:

- `charsPerSecond` — typewriter speed (default 30).
- `blipDurationMs` — requested blip length (default 25 ms). It is clamped to at
  most 80% of the current character interval, so blips do not overlap.
- `blipAmplitude` — peak volume of each character blip (default 0.25).
- `pitchJitter` — random pitch variation per blip (default 0.08 = ±8%).
- `blipEveryNthChar` — play a blip every N eligible characters (default 1; set 2
  if it is too busy).
- `waveform` — `Waveform::Sine`, `Waveform::Square`, or `Waveform::Triangle`
  (default `Square`).
- `maxBoxWidth` / `minBoxHeight` — box size in cells.
- `sideMargin` / `bottomMargin` — distance from the window edges.
- `borderColor`, `boxColor`, `textColor`, `speakerColor` — palette.

`Audio` synthesizes short blips in memory with miniaudio. It uses no audio files
and keeps sound optional: when no real playback device is available the game
continues silently. All blips share one text voice, so starting a new blip cuts
off the previous one. The envelope has a 2 ms linear attack followed by a linear
decay to zero, which keeps the start and end click-free. Spaces and punctuation
(`. , ! ? ; :`) are silent.

`--audio-test` plays a 1-second 440 Hz tone at full amplitude. Pressing B in the
dialogue demo plays one normal blip through the same path.

`Audio::init()` logs the chosen backend, device name, sample rate, format, and
channel count to stderr. Any `ma_device_init()` or `ma_device_start()` failure is
logged with the numeric `ma_result` and `ma_result_description()`; the game keeps
running without sound. The audio callback is the only thread that touches the
voice; `playBlip()` communicates through a small atomic SPSC queue.

## Grass tuning

The default `./fallendice` run converts the test image, draws the grass layer on
top of it, and keeps the dialogue box above the grass. The FPS counter stays in
the top-right corner.

If `assets/art/test_grass_mask.png` exists it is used as the coverage mask
(white = full grass) and re-sampled whenever the window is resized. Otherwise a
mask is generated in code: the bottom 40% of the grid, with a soft, noisy upper
edge.

`GrassLayerOptions` in `src/grass_layer.hpp` (values set in `runDialogueDemo()`
in `src/main.cpp`):

- `density` — global multiplier on mask coverage (default 0.85). Lower it to
  leave more of the scene visible.
- `windSpeed` — wind animation speed (default 1.0; 0 freezes the blades).
- `gustStrength` — strength of the slower gust wave crossing the screen
  (default 0.55).
- `swayAmount` — how far blades lean left/right (default 0.85).
- `updateRate` — blade/wind recomputation rate in Hz (default 60; 0 = every
  frame). Drop it to ~30 on the Raspberry Pi; wind still advances at real time,
  the blades just update less often.
- `disturbRadius` — cells around the cursor/player affected by a push (default
  4). `disturb()` also takes an optional per-call radius override.
- `disturbStrength` — impulse of that push (default 5).
- `backgroundTint` — 0..1 blend from grass colors toward the underlying cell
  color so blades sit in the scene (default 0.35).
- `baseColor` / `tipColor` — dark base and light tip greens; per-cell random
  variation picks a shade between them.
- `cellAspect` — cell height/width used to sample a mask PNG without stretching
  it (set from the renderer cell size).
- `seed` — changes the per-cell random pattern.

The layer only writes into `CellGrid`, allocates its buffers in `resize()`, and
uses no allocations in `update()`/`draw()`. Measured cost of update+draw alone:
about 0.1 ms/frame at 80x45 and 0.4 ms/frame at 160x90 on the development
machine, so there is ample headroom for 60 FPS.

## Milestones

1. **Done:** CMake project opens an SDL2 window; `CellGrid` + font-atlas
   renderer draws a colored-glyph test pattern; window is resizable; FPS counter
   in a corner.
2. **Done:** image-to-ASCII converter; `./build/fallendice <png>` renders a PNG
   as colored glyphs with edge glyphs, resizable, re-converted on resize.
3. **Done:** typewriter dialogue box with word wrap and optional Undertale-style
   blip sounds; demo over the converted test image.
4. **Done:** animated grass layer with wind sway, mask coverage, and a mouse
   disturbance hook.
5. **Next (not started):** JSON scene loader.
6. Music (.ogg).
7. Raspberry Pi and Windows builds.
