#pragma once

#include "CellGrid.hpp"

namespace fd {

struct RendererOptions {
    const char* title = "FallenDice";
    int windowWidth = 1280;
    int windowHeight = 720;
    int cellWidth = 16;
    int cellHeight = 16;

    // Off only for profiling; the game normally presents in sync with the
    // display.
    bool vsync = true;
};

struct InputState {
    bool quit = false;
    bool advance = false;
    bool debugBlip = false;

    // Menu / overlay keys. escape is a plain ESC press; the story player uses
    // it to close the journal before treating it as a quit request.
    bool up = false;
    bool down = false;
    bool journalToggle = false;
    bool escape = false;

    // Mouse position in grid cells, updated when the pointer moves inside the
    // window. mouseMoved is true only on the frame the position changed.
    bool mouseMoved = false;
    int mouseCellX = -1;
    int mouseCellY = -1;
};

class Renderer {
public:
    virtual ~Renderer() = default;

    virtual bool init(const RendererOptions& options) = 0;
    virtual void shutdown() = 0;

    // Polls one frame of input. quit is true when the user asks to close the
    // window; advance is true on the frame SPACE or ENTER is pressed;
    // debugBlip is true on the frame B is pressed; mouseMoved is true on the
    // frame the pointer moved inside the window, with its cell coordinates.
    // up/down come from the arrow keys or W/S, journalToggle from J, and
    // escape from ESC.
    virtual InputState pollEvents() = 0;

    virtual void draw(const CellGrid& grid) = 0;
    virtual void present() = 0;

    // Current drawable size in cells. Backends update this as their window or
    // terminal changes size.
    virtual int gridWidth() const = 0;
    virtual int gridHeight() const = 0;
};

} // namespace fd
