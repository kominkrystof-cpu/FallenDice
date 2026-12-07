#include "CellGrid.hpp"
#include "Renderer.hpp"
#include "SdlRenderer.hpp"
#include "audio.hpp"
#include "grass_layer.hpp"
#include "grass_mask_tool.hpp"
#include "image_to_cells.hpp"
#include "story_player.hpp"
#include "text_box.hpp"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

constexpr const char* kGlyphRamp = " .:-=+*#%@";

// `--grid COLSxROWS` / `--cell-size WxH` overrides; zero means "keep the
// demo's default".
struct ViewOptions {
    int columns = 0;
    int rows = 0;
    int cellWidth = 0;
    int cellHeight = 0;

    void applyTo(fd::RendererOptions& options) const {
        if (cellWidth > 0 && cellHeight > 0) {
            options.cellWidth = cellWidth;
            options.cellHeight = cellHeight;
        }
        if (columns > 0 && rows > 0) {
            options.windowWidth = columns * options.cellWidth;
            options.windowHeight = rows * options.cellHeight;
        }
    }
};

bool parseSize(const char* text, int& first, int& second) {
    int a = 0;
    int b = 0;
    char trailing = 0;
    if (std::sscanf(text, "%dx%d%c", &a, &b, &trailing) != 2) {
        return false;
    }
    if (a <= 0 || b <= 0 || a > 8192 || b > 8192) {
        return false;
    }
    first = a;
    second = b;
    return true;
}

fd::Color hsv(float hueDegrees, float saturation, float value,
              std::uint8_t alpha = 255) {
    float hue = std::fmod(hueDegrees, 360.0f);
    if (hue < 0.0f) {
        hue += 360.0f;
    }

    const float chroma = value * saturation;
    const float section = hue / 60.0f;
    const float secondary =
        chroma * (1.0f - std::fabs(std::fmod(section, 2.0f) - 1.0f));
    const float match = value - chroma;

    float red = 0.0f;
    float green = 0.0f;
    float blue = 0.0f;
    switch (static_cast<int>(section)) {
    case 0:
        red = chroma;
        green = secondary;
        break;
    case 1:
        red = secondary;
        green = chroma;
        break;
    case 2:
        green = chroma;
        blue = secondary;
        break;
    case 3:
        green = secondary;
        blue = chroma;
        break;
    case 4:
        red = secondary;
        blue = chroma;
        break;
    default:
        red = chroma;
        blue = secondary;
        break;
    }

    const auto channel = [match](float part) {
        return static_cast<std::uint8_t>(
            std::clamp((part + match) * 255.0f + 0.5f, 0.0f, 255.0f));
    };
    return fd::Color{channel(red), channel(green), channel(blue), alpha};
}

void drawCentered(fd::CellGrid& grid, int y, std::string_view text, fd::Color fg,
                  fd::Color bg) {
    const int x = (grid.width() - static_cast<int>(text.size())) / 2;
    grid.drawText(x, y, text, fg, bg);
}

void drawInfoPanel(fd::CellGrid& grid) {
    const int panelWidth = std::min(grid.width() - 4, 64);
    const int panelHeight = 10;
    if (panelWidth < 48 || grid.height() < panelHeight + 4) {
        return;
    }

    const int left = (grid.width() - panelWidth) / 2;
    const int top = (grid.height() - panelHeight) / 2;

    const fd::Color bg{10, 10, 18, 255};
    const fd::Color border{70, 190, 180, 255};
    const fd::Color divider{40, 80, 90, 255};

    for (int y = 0; y < panelHeight; ++y) {
        for (int x = 0; x < panelWidth; ++x) {
            grid.put(left + x, top + y, ' ', border, bg);
        }
    }

    for (int x = 1; x < panelWidth - 1; ++x) {
        grid.put(left + x, top, '-', border, bg);
        grid.put(left + x, top + panelHeight - 1, '-', border, bg);
    }
    for (int y = 1; y < panelHeight - 1; ++y) {
        grid.put(left, top + y, '|', border, bg);
        grid.put(left + panelWidth - 1, top + y, '|', border, bg);
    }
    grid.put(left, top, '+', border, bg);
    grid.put(left + panelWidth - 1, top, '+', border, bg);
    grid.put(left, top + panelHeight - 1, '+', border, bg);
    grid.put(left + panelWidth - 1, top + panelHeight - 1, '+', border, bg);

    drawCentered(grid, top + 1, "F A L L E N D I C E", {255, 205, 90, 255}, bg);
    drawCentered(grid, top + 2, "a story-driven ASCII RPG", {140, 210, 255, 255},
                 bg);

    for (int x = 1; x < panelWidth - 1; ++x) {
        grid.put(left + x, top + 3, '-', divider, bg);
    }

    drawCentered(grid, top + 4, "Milestone 3 - dialogue + blip audio",
                 {220, 220, 230, 255}, bg);
    drawCentered(grid, top + 5, "SPACE / ENTER advances dialogue",
                 {190, 230, 200, 255}, bg);
    drawCentered(grid, top + 6, "run: fallendice", {190, 230, 200, 255}, bg);
    drawCentered(grid, top + 8, "press ESC to quit", {150, 150, 170, 255}, bg);
}

fd::GrassLayerOptions defaultGrassOptions(float cellAspect) {
    fd::GrassLayerOptions options;
    options.density = 0.85f;
    options.windSpeed = 1.0f;
    options.gustStrength = 0.55f;
    options.swayAmount = 0.85f;
    options.updateRate = 60.0f;
    options.disturbRadius = 4.0f;
    options.disturbStrength = 5.0f;
    options.backgroundTint = 0.35f;
    options.cellAspect = cellAspect;
    options.baseColor = fd::Color{18, 62, 28, 255};
    options.tipColor = fd::Color{126, 214, 96, 255};
    return options;
}

void drawTestPattern(fd::CellGrid& grid, double seconds) {
    if (grid.empty()) {
        return;
    }

    const int width = grid.width();
    const int height = grid.height();
    const float time = static_cast<float>(seconds);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const float wave = std::sin(x * 0.16f + time * 1.1f) +
                               std::sin(y * 0.21f - time * 1.4f) +
                               std::sin((x + y) * 0.09f + time * 0.7f);
            const float value = std::clamp((wave + 3.0f) / 6.0f, 0.0f, 1.0f);
            const float hue = x * 3.5f + y * 2.5f + time * 30.0f;

            const fd::Color bg = hsv(hue, 0.65f, 0.05f + 0.12f * value);
            const fd::Color fg = hsv(hue + 160.0f, 0.8f, 0.55f + 0.4f * value);
            const int rampIndex =
                std::clamp(static_cast<int>(value * 9.0f), 0, 9);
            const std::uint32_t glyph =
                value < 0.10f ? ' ' : static_cast<unsigned char>(kGlyphRamp[rampIndex]);

            grid.put(x, y, glyph, fg, bg);
        }
    }

    for (int x = 0; x < width; ++x) {
        const float hue = static_cast<float>(x) * 360.0f /
                          static_cast<float>(std::max(1, width));
        const fd::Color bg = hsv(hue, 0.9f, 0.85f);
        const fd::Color fg = hsv(hue + 180.0f, 1.0f, 1.0f);
        grid.put(x, 0, static_cast<unsigned char>(kGlyphRamp[(x * 3) % 10]), fg,
                 bg);
    }

    drawInfoPanel(grid);

    constexpr std::string_view footer =
        "ESC quit  |  resize window  |  cell = glyph + fg + bg";
    const int footerX = (width - static_cast<int>(footer.size())) / 2;
    grid.drawText(footerX, height - 1, footer, {200, 200, 210, 255},
                  {8, 8, 14, 255});
}

int runTestPattern(const ViewOptions& view) {
    auto renderer = fd::makeSdlRenderer();

    fd::RendererOptions options;
    options.title = "FallenDice - Test Pattern";
    options.windowWidth = 1280;
    options.windowHeight = 720;
    options.cellWidth = 16;
    options.cellHeight = 16;
    view.applyTo(options);

    if (!renderer->init(options)) {
        return 1;
    }

    fd::CellGrid grid;
    int lastGridWidth = 0;
    int lastGridHeight = 0;

    double smoothedFps = 0.0;
    double elapsedSeconds = 0.0;
    Uint64 previousCounter = SDL_GetPerformanceCounter();
    const double counterFrequency =
        static_cast<double>(SDL_GetPerformanceFrequency());

    while (true) {
        const fd::InputState input = renderer->pollEvents();
        if (input.quit || input.escape) {
            break;
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        double frameSeconds = (now - previousCounter) / counterFrequency;
        previousCounter = now;
        if (frameSeconds <= 0.0) {
            frameSeconds = 1.0 / counterFrequency;
        }

        elapsedSeconds += frameSeconds;
        const double instantFps = 1.0 / frameSeconds;
        smoothedFps = smoothedFps == 0.0
                          ? instantFps
                          : smoothedFps + (instantFps - smoothedFps) * 0.1;

        const int gridWidth = renderer->gridWidth();
        const int gridHeight = renderer->gridHeight();
        if (gridWidth != lastGridWidth || gridHeight != lastGridHeight) {
            grid.resize(gridWidth, gridHeight);
            lastGridWidth = gridWidth;
            lastGridHeight = gridHeight;
        }

        drawTestPattern(grid, elapsedSeconds);

        char stats[64];
        std::snprintf(stats, sizeof(stats), "FPS %5.1f  %dx%d", smoothedFps,
                      grid.width(), grid.height());
        const int statsX =
            grid.width() - static_cast<int>(std::strlen(stats)) - 1;
        grid.drawText(statsX, 0, stats, fd::Color{255, 255, 255, 255},
                      fd::Color{0, 0, 0, 220});

        renderer->draw(grid);
        renderer->present();
    }

    renderer->shutdown();
    return 0;
}

int runImageDemo(const char* path, const ViewOptions& view) {
    fd::Image image;
    std::string error;
    if (!fd::loadImage(path, image, error)) {
        std::fprintf(stderr, "Failed to load image '%s': %s\n", path,
                     error.c_str());
        return 1;
    }
    std::fprintf(stderr, "Loaded %s (%dx%d)\n", path, image.width, image.height);

    auto renderer = fd::makeSdlRenderer();

    fd::RendererOptions options;
    options.title = "FallenDice - Image Demo";
    options.windowWidth = 1280;
    options.windowHeight = 720;
    options.cellWidth = 8;
    options.cellHeight = 16;
    view.applyTo(options);

    if (!renderer->init(options)) {
        return 1;
    }

    fd::ImageToCellsOptions conversion;
    conversion.cellAspect = static_cast<float>(options.cellHeight) /
                            static_cast<float>(options.cellWidth);

    fd::CellGrid grid;
    int lastGridWidth = -1;
    int lastGridHeight = -1;

    while (true) {
        const fd::InputState input = renderer->pollEvents();
        if (input.quit || input.escape) {
            break;
        }

        const int gridWidth = renderer->gridWidth();
        const int gridHeight = renderer->gridHeight();
        if (gridWidth != lastGridWidth || gridHeight != lastGridHeight) {
            grid = fd::imageToCells(image, gridWidth, gridHeight, conversion);
            lastGridWidth = gridWidth;
            lastGridHeight = gridHeight;
            std::fprintf(stderr, "Converted to %dx%d cells\n", gridWidth,
                         gridHeight);
        }

        renderer->draw(grid);
        renderer->present();
    }

    renderer->shutdown();
    return 0;
}

int runDialogueDemo(const char* path) {
    fd::Image image;
    std::string error;
    if (!fd::loadImage(path, image, error)) {
        std::fprintf(stderr, "Failed to load image '%s': %s\n", path,
                     error.c_str());
        return 1;
    }
    std::fprintf(stderr, "Loaded %s (%dx%d)\n", path, image.width, image.height);

    auto renderer = fd::makeSdlRenderer();

    fd::RendererOptions options;
    options.title = "FallenDice - Milestone 4";
    options.windowWidth = 1280;
    options.windowHeight = 720;
    options.cellWidth = 8;
    options.cellHeight = 16;

    if (!renderer->init(options)) {
        return 1;
    }

    fd::Audio audio;
    audio.init();
    std::fprintf(stderr,
                 "Dialogue demo: audio instance=%p enabled=%d (init/start "
                 "called)\n",
                 static_cast<void*>(&audio), audio.enabled() ? 1 : 0);

    fd::ImageToCellsOptions conversion;
    conversion.cellAspect = static_cast<float>(options.cellHeight) /
                            static_cast<float>(options.cellWidth);

    fd::TextBoxOptions textOptions;
    textOptions.charsPerSecond = 30.0f;
    textOptions.blipDurationMs = 25.0f;
    textOptions.blipAmplitude = 0.25f;
    textOptions.pitchJitter = 0.08f;
    textOptions.blipEveryNthChar = 1;
    textOptions.waveform = fd::Waveform::Square;
    textOptions.maxBoxWidth = 100;
    textOptions.minBoxHeight = 6;

    fd::TextBox textBox(textOptions);
    textBox.setLines({
        {"", "The old gate creaks open. Cold wind carries the smell of rain and rust.",
         200.0f},
        {"", "A small figure waits beneath the broken arch, watching you.",
         200.0f},
        {"Wanderer", "You're late. The dice fell hours ago.", 420.0f},
        {"", "She turns and walks into the dark. You follow.", 200.0f},
    });

    fd::GrassLayerOptions grassOptions = defaultGrassOptions(
        static_cast<float>(options.cellHeight) /
        static_cast<float>(options.cellWidth));

    fd::GrassLayer grass;
    grass.configure(grassOptions);
    {
        fd::Image mask;
        std::string maskError;
        constexpr const char* kMaskPath = "assets/art/test_grass_mask.png";
        if (fd::loadImage(kMaskPath, mask, maskError)) {
            grass.setMask(mask);
            std::fprintf(stderr, "Grass mask: %s (%dx%d)\n", kMaskPath,
                         mask.width, mask.height);
        } else {
            std::fprintf(stderr,
                         "Grass mask: %s unavailable (%s); using generated "
                         "bottom-field mask\n",
                         kMaskPath, maskError.c_str());
        }
    }

    fd::CellGrid background;
    fd::CellGrid grid;
    int lastGridWidth = -1;
    int lastGridHeight = -1;

    double smoothedFps = 0.0;
    Uint64 previousCounter = SDL_GetPerformanceCounter();
    const double counterFrequency =
        static_cast<double>(SDL_GetPerformanceFrequency());

    while (true) {
        const fd::InputState input = renderer->pollEvents();
        if (input.quit || input.escape) {
            break;
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        const double rawFrameSeconds =
            (now - previousCounter) / counterFrequency;
        const float frameSeconds =
            std::clamp(static_cast<float>(rawFrameSeconds), 0.0f, 0.1f);
        previousCounter = now;

        const double instantFps =
            rawFrameSeconds > 0.0 ? 1.0 / rawFrameSeconds : 0.0;
        smoothedFps = smoothedFps == 0.0
                          ? instantFps
                          : smoothedFps + (instantFps - smoothedFps) * 0.1;

        const int gridWidth = renderer->gridWidth();
        const int gridHeight = renderer->gridHeight();
        if (gridWidth != lastGridWidth || gridHeight != lastGridHeight) {
            background =
                fd::imageToCells(image, gridWidth, gridHeight, conversion);
            grass.resize(gridWidth, gridHeight);
            lastGridWidth = gridWidth;
            lastGridHeight = gridHeight;
            std::fprintf(stderr, "Converted to %dx%d cells\n", gridWidth,
                         gridHeight);
        }

        if (input.mouseMoved) {
            grass.disturb(input.mouseCellX, input.mouseCellY);
        }
        grass.update(frameSeconds);

        grid = background;
        grass.draw(grid);
        if (input.advance) {
            textBox.advance(grid.width(), grid.height());
        }
        if (input.debugBlip) {
            const float durationMs = textBox.blipDurationMs();
            std::fprintf(stderr,
                         "Dialogue demo: B pressed; normal blip 420 Hz, %.1f "
                         "ms, amplitude %.2f\n",
                         durationMs, textOptions.blipAmplitude);
            audio.playBlip(420.0f, durationMs, textOptions.blipAmplitude,
                           textOptions.waveform);
        }
        textBox.update(frameSeconds, grid.width(), grid.height(), audio);
        textBox.draw(grid);

        char stats[64];
        std::snprintf(stats, sizeof(stats), "FPS %5.1f  %dx%d", smoothedFps,
                      grid.width(), grid.height());
        const int statsX =
            grid.width() - static_cast<int>(std::strlen(stats)) - 1;
        grid.drawText(statsX, 0, stats, fd::Color{255, 255, 255, 255},
                      fd::Color{0, 0, 0, 220});

        renderer->draw(grid);
        renderer->present();
    }

    audio.shutdown();
    renderer->shutdown();
    return 0;
}

int runCheckStory(const char* path) {
    fd::Story story;
    const bool ok = story.load(path);
    for (const std::string& message : story.messages()) {
        std::fprintf(stderr, "story: %s\n", message.c_str());
    }
    std::fprintf(stderr,
                 "story: %s: %zu scenes, %zu chapters, %d error(s), %d "
                 "warning(s)\n",
                 path, story.scenes().size(), story.chapters().size(),
                 story.errorCount(), story.warningCount());
    if (!ok) {
        std::fprintf(stderr, "Story check failed.\n");
        return 1;
    }
    std::fprintf(stderr, "Story check passed.\n");
    return 0;
}

int runStory(const char* path, const ViewOptions& view) {
    auto renderer = fd::makeSdlRenderer();

    fd::RendererOptions options;
    options.title = "FallenDice - Milestone 5";
    options.windowWidth = 1280;
    options.windowHeight = 720;
    options.cellWidth = 8;
    options.cellHeight = 16;
    view.applyTo(options);

    if (!renderer->init(options)) {
        return 1;
    }

    fd::Audio audio;
    audio.init();

    fd::StoryPlayer::Options playerOptions;
    playerOptions.textBox.charsPerSecond = 30.0f;
    playerOptions.textBox.blipDurationMs = 25.0f;
    playerOptions.textBox.blipAmplitude = 0.25f;
    playerOptions.textBox.pitchJitter = 0.08f;
    playerOptions.textBox.blipEveryNthChar = 1;
    playerOptions.textBox.waveform = fd::Waveform::Square;
    playerOptions.textBox.maxBoxWidth = 100;
    playerOptions.textBox.minBoxHeight = 6;
    playerOptions.conversion.cellAspect = static_cast<float>(options.cellHeight) /
                                         static_cast<float>(options.cellWidth);
    playerOptions.grass = defaultGrassOptions(playerOptions.conversion.cellAspect);
    playerOptions.fadeSeconds = 0.30f;
    playerOptions.titleCardSeconds = 2.2f;

    fd::StoryPlayer player;
    if (!player.load(path, playerOptions)) {
        audio.shutdown();
        renderer->shutdown();
        return 1;
    }

    fd::CellGrid grid;
    int lastGridWidth = -1;
    int lastGridHeight = -1;

    double smoothedFps = 0.0;
    Uint64 previousCounter = SDL_GetPerformanceCounter();
    const double counterFrequency =
        static_cast<double>(SDL_GetPerformanceFrequency());

    while (true) {
        const fd::InputState input = renderer->pollEvents();
        if (input.quit || player.quitRequested()) {
            break;
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        const double rawFrameSeconds =
            (now - previousCounter) / counterFrequency;
        const float frameSeconds =
            std::clamp(static_cast<float>(rawFrameSeconds), 0.0f, 0.1f);
        previousCounter = now;

        const double instantFps =
            rawFrameSeconds > 0.0 ? 1.0 / rawFrameSeconds : 0.0;
        smoothedFps = smoothedFps == 0.0
                          ? instantFps
                          : smoothedFps + (instantFps - smoothedFps) * 0.1;

        const int gridWidth = renderer->gridWidth();
        const int gridHeight = renderer->gridHeight();
        if (gridWidth != lastGridWidth || gridHeight != lastGridHeight) {
            grid.resize(gridWidth, gridHeight);
            player.resize(gridWidth, gridHeight);
            lastGridWidth = gridWidth;
            lastGridHeight = gridHeight;
            std::fprintf(stderr, "Converted to %dx%d cells\n", gridWidth,
                         gridHeight);
        }

        player.update(input, frameSeconds, audio);
        player.draw(grid);

        char stats[64];
        std::snprintf(stats, sizeof(stats), "FPS %5.1f  %dx%d", smoothedFps,
                      grid.width(), grid.height());
        const int statsX =
            grid.width() - static_cast<int>(std::strlen(stats)) - 1;
        grid.drawText(statsX, 0, stats, fd::Color{255, 255, 255, 255},
                      fd::Color{0, 0, 0, 220});

        renderer->draw(grid);
        renderer->present();
    }

    audio.shutdown();
    renderer->shutdown();
    return 0;
}

int runMakeGrassMask(const char* inputPath) {
    // `foo/bar/test.png` -> `foo/bar/test_grass_mask.png`.
    std::string outputPath(inputPath);
    const std::size_t slash = outputPath.find_last_of("/\\");
    const std::size_t dot = outputPath.find_last_of('.');
    if (dot != std::string::npos &&
        (slash == std::string::npos || dot > slash)) {
        outputPath.erase(dot);
    }
    outputPath += "_grass_mask.png";

    std::string error;
    int width = 0;
    int height = 0;
    if (!fd::writeGrassMask(inputPath, outputPath.c_str(), error, &width,
                            &height)) {
        std::fprintf(stderr, "Failed to write grass mask from '%s': %s\n",
                     inputPath, error.c_str());
        return 1;
    }

    std::fprintf(stderr, "Wrote grass mask %s (%dx%d)\n", outputPath.c_str(),
                 width, height);
    return 0;
}

int runAudioTest() {
    fd::Audio audio;
    if (!audio.init()) {
        std::fprintf(stderr,
                     "Audio test: audio unavailable; no tone was played.\n");
        return 1;
    }

    std::fprintf(stderr,
                 "Audio test: playing 440 Hz for 1000 ms at amplitude 1.0\n");
    audio.playBlip(440.0f, 1000.0f, 1.0f);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));

    audio.shutdown();
    std::fprintf(stderr, "Audio test: done.\n");
    return 0;
}

void trimInPlace(std::string& text) {
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        text.clear();
        return;
    }
    const std::size_t last = text.find_last_not_of(" \t\r\n");
    text = text.substr(first, last - first + 1);
}

std::string readCpuModel() {
    std::ifstream file("/proc/cpuinfo");
    std::string line;
    std::string fallback;
    while (std::getline(file, line)) {
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        std::string key = line.substr(0, colon);
        std::string value = line.substr(colon + 1);
        trimInPlace(key);
        trimInPlace(value);
        if (key == "model name" || key == "Model" || key == "Hardware") {
            if (!value.empty()) {
                return value;
            }
        }
        if (key == "Processor" && fallback.empty()) {
            fallback = value;
        }
    }
    return fallback.empty() ? "unknown" : fallback;
}

void fillBenchmarkStatic(fd::CellGrid& grid) {
    for (int y = 0; y < grid.height(); ++y) {
        for (int x = 0; x < grid.width(); ++x) {
            const float wave = std::sin(x * 0.16f) + std::sin(y * 0.21f) +
                               std::sin((x + y) * 0.09f);
            const float value = std::clamp((wave + 3.0f) / 6.0f, 0.0f, 1.0f);
            const float hue = x * 3.5f + y * 2.5f;
            const fd::Color bg = hsv(hue, 0.65f, 0.05f + 0.12f * value);
            const fd::Color fg =
                hsv(hue + 160.0f, 0.8f, 0.55f + 0.4f * value);
            const int rampIndex =
                std::clamp(static_cast<int>(value * 9.0f), 0, 9);
            const std::uint32_t glyph =
                value < 0.10f
                    ? ' '
                    : static_cast<unsigned char>(kGlyphRamp[rampIndex]);
            grid.put(x, y, glyph, fg, bg);
        }
    }
}

void fillBenchmarkChanging(fd::CellGrid& grid, int frame) {
    const float time = static_cast<float>(frame);
    for (int y = 0; y < grid.height(); ++y) {
        for (int x = 0; x < grid.width(); ++x) {
            const float wave = std::sin(x * 0.16f + time * 1.1f) +
                               std::sin(y * 0.21f - time * 1.4f) +
                               std::sin((x + y) * 0.09f + time * 0.7f);
            const float value = std::clamp((wave + 3.0f) / 6.0f, 0.0f, 1.0f);
            const float hue = x * 3.5f + y * 2.5f + time * 30.0f;
            const fd::Color bg = hsv(hue, 0.65f, 0.05f + 0.12f * value);
            const fd::Color fg =
                hsv(hue + 160.0f, 0.8f, 0.55f + 0.4f * value);
            const int rampIndex = (x * 3 + y * 5 + frame * 7) % 10;
            const std::uint32_t glyph =
                static_cast<unsigned char>(kGlyphRamp[rampIndex]);
            grid.put(x, y, glyph, fg, bg);
        }
    }
}

enum class BenchmarkScene {
    Static,
    Grass,
    Changing,
};

struct BenchmarkCase {
    const char* name;
    int columns;
    int rows;
    BenchmarkScene scene;
};

constexpr int kBenchmarkWarmupFrames = 60;
constexpr int kBenchmarkMeasuredFrames = 300;

int runBenchmarkCase(const BenchmarkCase& benchmarkCase) {
    auto renderer = fd::makeSdlRenderer();

    fd::RendererOptions options;
    options.title = "FallenDice - Benchmark";
    options.cellWidth = 4;
    options.cellHeight = 8;
    options.windowWidth = benchmarkCase.columns * options.cellWidth;
    options.windowHeight = benchmarkCase.rows * options.cellHeight;
    options.vsync = false;

    if (!renderer->init(options)) {
        std::fprintf(stderr, "Benchmark: renderer init failed for %s\n",
                     benchmarkCase.name);
        return 1;
    }

    const int columns = renderer->gridWidth();
    const int rows = renderer->gridHeight();
    if (columns != benchmarkCase.columns || rows != benchmarkCase.rows) {
        std::fprintf(stderr,
                     "Benchmark: expected %dx%d cells, got %dx%d for %s\n",
                     benchmarkCase.columns, benchmarkCase.rows, columns, rows,
                     benchmarkCase.name);
        renderer->shutdown();
        return 1;
    }

    fd::CellGrid grid(columns, rows);
    fd::CellGrid background(columns, rows);
    fd::GrassLayer grass;

    if (benchmarkCase.scene == BenchmarkScene::Static) {
        fillBenchmarkStatic(grid);
    } else if (benchmarkCase.scene == BenchmarkScene::Grass) {
        fillBenchmarkStatic(background);
        fd::GrassLayerOptions grassOptions = defaultGrassOptions(
            static_cast<float>(options.cellHeight) /
            static_cast<float>(options.cellWidth));
        grassOptions.updateRate = 0.0f;
        grass.configure(grassOptions);
        grass.resize(columns, rows);
    }

    constexpr float kSceneDt = 1.0f / 60.0f;
    double frameSumMs = 0.0;
    double drawSumMs = 0.0;
    double frameWorstMs = 0.0;
    double drawWorstMs = 0.0;

    using Clock = std::chrono::steady_clock;
    for (int frame = 0; frame < kBenchmarkWarmupFrames + kBenchmarkMeasuredFrames;
         ++frame) {
        const Clock::time_point frameStart = Clock::now();

        switch (benchmarkCase.scene) {
        case BenchmarkScene::Static:
            break;
        case BenchmarkScene::Grass:
            grid = background;
            grass.update(kSceneDt);
            grass.draw(grid);
            break;
        case BenchmarkScene::Changing:
            fillBenchmarkChanging(grid, frame);
            break;
        }

        const Clock::time_point drawStart = Clock::now();
        renderer->draw(grid);
        const Clock::time_point drawEnd = Clock::now();
        renderer->present();
        const Clock::time_point frameEnd = Clock::now();

        if (frame >= kBenchmarkWarmupFrames) {
            const double frameMs =
                std::chrono::duration<double, std::milli>(frameEnd - frameStart)
                    .count();
            const double drawMs =
                std::chrono::duration<double, std::milli>(drawEnd - drawStart)
                    .count();
            frameSumMs += frameMs;
            drawSumMs += drawMs;
            frameWorstMs = std::max(frameWorstMs, frameMs);
            drawWorstMs = std::max(drawWorstMs, drawMs);
        }
    }

    renderer->shutdown();

    std::printf("%-26s %10.3f %10.3f %10.3f %10.3f\n", benchmarkCase.name,
                frameSumMs / static_cast<double>(kBenchmarkMeasuredFrames),
                frameWorstMs,
                drawSumMs / static_cast<double>(kBenchmarkMeasuredFrames),
                drawWorstMs);
    std::fflush(stdout);
    return 0;
}

int runBenchmark() {
    const BenchmarkCase cases[] = {
        {"160x45 static", 160, 45, BenchmarkScene::Static},
        {"160x90 grass", 160, 90, BenchmarkScene::Grass},
        {"240x135 static", 240, 135, BenchmarkScene::Static},
        {"300x170 static", 300, 170, BenchmarkScene::Static},
        {"300x170 changing", 300, 170, BenchmarkScene::Changing},
    };

    std::printf("FallenDice benchmark\n");
    std::printf("CPU: %s\n", readCpuModel().c_str());
    std::printf("%d frames after %d warm-up, vsync off, no audio\n\n",
                kBenchmarkMeasuredFrames, kBenchmarkWarmupFrames);
    std::printf("%-26s %10s %10s %10s %10s\n", "case", "avg frame",
                "worst frame", "avg draw", "worst draw");
    std::printf("%-26s %10s %10s %10s %10s\n", "", "ms", "ms", "ms", "ms");

    for (const BenchmarkCase& benchmarkCase : cases) {
        if (runBenchmarkCase(benchmarkCase) != 0) {
            return 1;
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    // Split out the view flags so the positional dispatch below is unchanged.
    ViewOptions view;
    std::vector<char*> args;
    args.push_back(argv[0]);

    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument != "--grid" && argument != "--cell-size") {
            args.push_back(argv[i]);
            continue;
        }

        int first = 0;
        int second = 0;
        if (i + 1 >= argc || !parseSize(argv[i + 1], first, second)) {
            std::fprintf(stderr,
                         "%s expects a size like 300x170 (usage: %s ",
                         argv[i], argv[0]);
            std::fprintf(stderr,
                         "[--grid COLSxROWS] [--cell-size WxH] [options])\n");
            return 1;
        }
        ++i;
        if (argument == "--grid") {
            view.columns = first;
            view.rows = second;
        } else {
            view.cellWidth = first;
            view.cellHeight = second;
        }
    }

    if (args.size() > 1) {
        const std::string_view argument = args[1];
        if (argument == "--audio-test") {
            return runAudioTest();
        }
        if (argument == "--benchmark") {
            return runBenchmark();
        }
        if (argument == "--check-story") {
            return runCheckStory(args.size() > 2 ? args[2]
                                                 : "assets/story/story.json");
        }
        if (argument == "--story") {
            return runStory(args.size() > 2 ? args[2] : "assets/story/story.json",
                            view);
        }
        if (argument == "--make-grass-mask") {
            return runMakeGrassMask(args.size() > 2 ? args[2]
                                                 : "assets/art/test.png");
        }
        if (argument == "--test") {
            return runTestPattern(view);
        }
        if (argument == "--demo-text") {
            return runDialogueDemo(args.size() > 2 ? args[2]
                                                   : "assets/art/test.png");
        }
        return runImageDemo(args[1], view);
    }
    return runStory("assets/story/story.json", view);
}
