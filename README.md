# FallenDice

A story-driven ASCII RPG in C++17.

## Vision

FallenDice is narrative-first: choices, dialogue, and a story. This is **not** a
dice-mechanics game despite the name.

Visual target: full-color ASCII where every cell has its own glyph, foreground
color, and background color. Pixel-art scenes are converted into glyph grids,
with animated grass, dense shading, and 60+ FPS.

## Hard rules

- **Language/build:** C++17 + CMake (the vendored OGG decoder is C). Must build
  on Linux, Raspberry Pi (ARM, weak GPU), and Windows.
- **Dependencies:** keep them minimal — SDL2 (window + input), miniaudio (single
  header, audio), stb_image (single header), stb_vorbis (single file, OGG),
  nlohmann/json or similar. Vendor headers or use CMake `FetchContent` so a
  fresh clone builds with one command.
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
assets/art/test.png       sample scene for the demos and the story
assets/art/test_grass_mask.png  grass coverage mask for that scene
assets/audio/test_theme.ogg  placeholder looping music
assets/audio/test_underground.ogg  placeholder looping music
assets/story/story.json   story entry point (speakers, start, chapters)
assets/story/ch1.json     chapter 1 scenes
third_party/stb_image.h   vendored image loader (v2.34)
third_party/stb_vorbis.c  vendored OGG Vorbis decoder (v1.25)
third_party/miniaudio.h   vendored audio backend (v0.11.26)
third_party/json.hpp      vendored nlohmann/json (v3.11.3, single header)
src/
  CellGrid.hpp/.cpp       core cell buffer (no SDL dependency)
  Renderer.hpp            backend interface + options + input state
  SdlRenderer.hpp/.cpp    SDL2 font-atlas backend
  Font8x8.hpp             embedded public-domain 8x8 bitmap font
  image_to_cells.hpp/.cpp image -> CellGrid converter (no SDL)
  audio.hpp/.cpp          optional miniaudio blip synth + streamed OGG music
  text_box.hpp/.cpp       word-wrapped dialogue box, typewriter, choices
  grass_layer.hpp/.cpp    swaying grass layer (CellGrid only, no renderer)
  grass_mask_tool.hpp/.cpp  --make-grass-mask (mask trace + PNG writer)
  story.hpp/.cpp          story model: chapters, scenes, conditions, loader
  story_player.hpp/.cpp   playback: choices, journal, fades, chapter cards
  main.cpp                entry point, loops, FPS, demo modes
```

## Build and run (Linux)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/fallendice                        # play assets/story/story.json
./build/fallendice --story [json]         # play another story file
./build/fallendice --check-story [json]   # validate the story and exit
./build/fallendice --make-grass-mask assets/art/test.png  # write a mask PNG
./build/fallendice --demo-text [png]      # hardcoded dialogue + audio demo
./build/fallendice --test                 # animated test pattern
./build/fallendice --audio-test           # 440 Hz tone for 1 second, then exit
./build/fallendice --benchmark            # CPU + frame-time table, then exit
./build/fallendice assets/art/test.png    # image-to-ASCII demo

# grid size: --grid COLSxROWS picks the window size from the cell size, and
# --cell-size WxH changes the glyph cell. Both work with the story demo, the
# image demo and --test.
./build/fallendice --grid 300x170 --cell-size 4x8   # 300x170 cells, 1200x1360 px
./build/fallendice --grid 240x135 --cell-size 4x8
```

`--grid` without `--cell-size` uses the demo's default cell size (8x16 for the
story and image demos, 16x16 for `--test`). `--cell-size` without `--grid`
keeps the default 1280x720 window, so the cell count follows from it. Resizing
the window still overrides both while the game runs.

In the story: SPACE or ENTER finishes revealing the current line, then advances
to the next one. At a choice list, W/S or the up/down arrows move the `>`
marker and SPACE or ENTER confirms; choices whose conditions fail are hidden. J
opens the journal overlay, and J or ESC closes it. ESC closes the journal or
quits. Move the mouse through the grass to push blades aside; they spring back.
Blips and music are silent when no audio device exists. The other modes keep
the same controls they had (SPACE/ENTER advance, ESC quits).

The first configure fetches and builds SDL2 if the system does not provide it.
stb_image, stb_vorbis, and miniaudio are vendored in `third_party/`, so no extra
packages are needed.

## Image-to-cells tuning

Defaults live in `src/image_to_cells.hpp` (`ImageToCellsOptions`):

- `ramp` — brightness ramp, default `" .:-=+*#%@"`. Reorder or replace characters.
- `contrast` — 1.0 = unchanged; higher spreads the ramp.
- `gamma` — >1 darkens midtones, <1 brightens them.
- `cellAspect` — cell height / width, default 2.0. The demo derives it from the
  renderer cell size (8x16 -> 2.0); change the cell size with `--cell-size`.
- `backgroundDarken` — background = cell average color * this (default 0.38).
- `edgeThreshold` — Sobel strength needed to use `| / \ - _` glyphs (default
  0.5; set to 0 to disable edge glyphs).

The converter cover-fits the image (crops overflow) and is re-run whenever the
window size changes.

## Cell count and rendering performance

The grid is just window size divided by cell size, so `--grid 300x170
--cell-size 4x8` gives a 1200x1360 window with 51,000 cells. `SdlRenderer`
composes the grid into an offscreen render target and repaints only the cells
that changed since the previous frame, then blits that target to the screen:

- Cell changes are found by comparing each cell against a cached copy of the
  cell grid; unchanged cells cost nothing.
- Backgrounds and glyphs are each submitted as one `SDL_RenderGeometry` call.
  Glyph texture coordinates come from a precomputed table.
- Vertex and index storage is allocated once per grid size and reused, so a
  frame does not allocate.
- If a renderer cannot give a render target, it falls back to redrawing every
  cell directly, which is what older versions did.

Measured on an Intel i5-4300M / HD 4600 laptop, 1280x720 to 1200x1360 windows,
vsync off, best of repeated runs (draw = build vertices + submit; total adds the
buffer swap, which the compositor can throttle):

| cells | workload | before | after |
|---|---|---|---|
| 160x45 | static | 4.3 ms (draw 2.6) | 2.0 ms (draw 0.1) |
| 240x135 | static | 9.7 ms (draw 6.5) | 2.0 ms (draw 0.1) |
| 300x170 | static | 12.2 ms (draw 8.2) | 2.0 ms (draw 0.1) |
| 300x170 | every cell moving | 13.0 ms (draw 7.5) | 10.6 ms (draw 8.4) |

A scene where the art holds still and only the grass animates lands between the
last two rows. Weak GPUs (Raspberry Pi) stay smooth at smaller cell counts;
below 60 FPS the frame time simply grows, nothing is dropped or corrupted.

`./build/fallendice --benchmark` runs five of these workloads at a fixed 4x8
cell size: 160x45 static, 160x90 with animated grass over a static background
(no particles), 240x135 static, 300x170 static, and 300x170 with every cell
changing. Each case runs 300 frames after 60 warm-up frames with vsync off and
no audio, then the process exits with code 0.

The benchmark writes the machine's CPU model (from `/proc/cpuinfo`) and a small
table to stdout. Frame time covers scene generation, `Renderer::draw()`, and
`present()`; the draw column is only the `Renderer::draw()` call. It works
headless:

```sh
SDL_VIDEODRIVER=dummy ./build/fallendice --benchmark
```

## Dialogue and audio tuning

The hardcoded demo dialogue (used by `--demo-text`, not by the story) lives in
`runDialogueDemo()` in `src/main.cpp`. Each line has a speaker, text, and base
pitch:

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

Music is streamed from `.ogg` files through `Audio::playMusic()` (miniaudio +
stb_vorbis), loops until stopped, and fades per scene as described in the story
format above. `--audio-test` plays a 1-second 440 Hz tone at full amplitude.
Pressing B in the dialogue demo plays one normal blip through the same path.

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

## Story format

`assets/story/story.json` is the entry point; `--story <file>` plays another one.
Nothing about the story is hardcoded in C++ — the player only knows this format.

```json
{
  "speakers": { "Narrator": 175, "Wanderer": 420 },
  "start": "gate",
  "chapters": [
    { "id": "ch1", "file": "ch1.json", "title": "The Old Gate" },
    { "id": "ch2", "file": "ch2.json", "title": "Below the Gate" }
  ]
}
```

- `speakers` — speaker name to blip pitch in Hz (unknown speakers use 200 Hz).
- `start` — the first scene, as `"scene"` (searched in the first chapter) or
  `"chapter:scene"`.
- `chapters` — ordered list. `file` is resolved relative to `story.json` and
  holds `{ "scenes": { ... } }`; an entry may instead carry inline `"scenes"`.
  A story can also skip `chapters` and put `"scenes"` at the top level, in which
  case scene ids are bare.

Every scene is addressed as `chapterId:sceneId`. When a scene belongs to a
different chapter than the previous one, the game fades out, shows a short title
card with the chapter number and title, and fades the new scene in.

A chapter file looks like this:

```json
{
  "scenes": {
    "gate": {
      "background": "assets/art/test.png",
      "grass_mask": "assets/art/test_grass_mask.png",
      "music": "assets/audio/test_theme.ogg",
      "music_volume": 0.4,
      "music_fade": 1.0,
      "lines": [
        { "speaker": "Wanderer", "text": "You're late." }
      ],
      "on_enter": {
        "set": { "visited_gate": true },
        "journal": "The gate smells of rust."
      },
      "choices": [
        {
          "text": "Pick up the lantern",
          "goto": "courtyard",
          "requires": { "flag": "has_lantern", "==": false },
          "set": { "has_lantern": true, "trust_wanderer": "+1" },
          "journal": "A brass lantern, still warm."
        },
        { "text": "Walk on", "goto": "courtyard" }
      ]
    },
    "road": {
      "background": "assets/art/test.png",
      "lines": [ "You walk back down the road." ],
      "goto": "ch2:stairs"
    }
  }
}
```

Scene fields:

- `background` — PNG path, resolved from the working directory (usually the repo
  root). Re-converted when the window is resized.
- `grass_mask` — optional PNG; white = full grass. Falls back to the generated
  bottom-of-screen mask when absent.
- `music` — optional OGG Vorbis path, resolved from the working directory. Omit
  it to keep the current track playing; use `"stop"` or `""` to fade it out.
  A track starts when the scene is entered and loops until changed.
- `music_volume` — music gain from 0 to 1 (default 0.45).
- `music_fade` — fade-in/out time in seconds (default 0.8).
- `lines` — shown one at a time through the typewriter box. `speaker` is
  optional, and a bare string is accepted as a narrator line.
- `choices` — drawn inside the text box after the last line. `text` and `goto`
  are required; `requires`, `set`, and `journal` are optional. Choices whose
  `requires` fails are hidden.
- `on_enter` — applied when the scene is entered: `set` flags and append one
  `journal` entry.
- `goto` — target for a scene without choices. A scene with no choices and no
  `goto` ends the story.

A `goto` of `"scene"` stays in the current chapter; `"chapter:scene"` crosses
chapters.

Music is streamed from `.ogg` files (Vorbis) and mixed under the dialogue blips.
The same path is not restarted when the next scene uses it, so a chapter can set
the music once and omit it on later scenes. `music_volume` and `music_fade` can
be tuned per scene. Missing files produce a warning in `--check-story` and the
scene plays silently; the game still runs when no audio device exists. The
bundled `assets/audio/test_*.ogg` files are placeholders for story authoring.

Conditions in `requires` (and inside `on_enter`/choices):

- `{ "flag": "has_lantern" }` — flag set / non-zero.
- `{ "flag": "trust", ">=": 2 }` — also `>`, `<=`, `<`, `==`, `!=`.
- `{ "not": <condition> }`, `{ "all": [ ... ] }`, `{ "any": [ ... ] }`.

Flag values in `set`: `true`/`false`, an integer (absolute), or `"+1"` /
`"-2"` (relative to the current value).

Flags and the journal live for the whole run, so they carry across chapters; the
journal is shown with J. Neither is saved to disk yet.

`--check-story` validates the story without opening a window: JSON syntax,
chapter files, duplicate scene ids, unknown `goto` targets, missing background
or grass images, missing music files, and unknown speakers. Errors print to
stderr and exit non-zero; warnings (missing `grass_mask`, missing music, scenes
without a background) do not.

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
5. **Done:** data-driven story from JSON: chapters, scenes, typewriter
   dialogue, conditional choices, flags, a journal overlay, fades and chapter
   title cards.
6. **Done:** performance at high cell counts: `--grid`/`--cell-size` flags, a
   cached scene target with per-cell dirty tracking, one geometry call per
   layer, and no per-frame allocations (300x170 at 60 FPS on a laptop).
7. **Done:** looping `.ogg` music with per-scene tracks, volume and fades.
8. **Next:** Raspberry Pi and Windows builds.
