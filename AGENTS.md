# FallenDice — Agent Notes

The full project guide, build commands, layout, tuning knobs, and milestone list
live in **README.md**. Read it before making changes.

Critical rules:

- C++17 + CMake (vendored stb_vorbis is C); must build on Linux, Raspberry Pi
  (weak GPU), and Windows.
- Minimal dependencies: SDL2, stb_image, stb_vorbis, miniaudio, nlohmann/json
  (vendor or FetchContent; fresh clone builds with one command).
- `CellGrid` (glyph + fg + bg per cell) is the only draw target for game code.
- Renderers are swappable behind the `Renderer` interface.
- Audio is optional; the game must run with no audio device.
- Story content lives in JSON data files, never hardcoded.
- Keep code small and readable; no premature abstraction.
- Commit per milestone and stop for review before starting the next one.
