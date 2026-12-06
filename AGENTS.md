# FallenDice — Agent Guide

## Vision

A story-driven ASCII RPG in C++17: narrative, choices, dialogue. This is **not** a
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
AGENTS.md
CMakeLists.txt
src/
  CellGrid.hpp/.cpp     core cell buffer (no SDL dependency)
  Renderer.hpp          backend interface + options
  SdlRenderer.hpp/.cpp  SDL2 font-atlas backend
  Font8x8.hpp           embedded public-domain 8x8 bitmap font
  main.cpp              entry point, loop, FPS, test pattern
```

## Build (Linux)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/fallendice
```

The first configure fetches and builds SDL2 if the system does not provide it.
SDL2 is the only external build dependency for milestone 1.

## Milestones

1. **Current:** CMake project opens an SDL2 window; `CellGrid` + font-atlas
   renderer draws a colored-glyph test pattern; window is resizable; FPS counter
   in a corner.
2. Image-to-ASCII converter.
3. Animated grass.
4. Typewriter dialogue with Undertale-style blip sound.
5. JSON scene loader.
6. Music (.ogg).
7. Raspberry Pi and Windows builds.
