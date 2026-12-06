#include "SdlRenderer.hpp"

#include "Font8x8.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace fd {
namespace {

constexpr int kGlyphPixels = 8;
constexpr int kAtlasColumns = 16;
constexpr int kAtlasRows = 8;
constexpr int kAtlasWidth = kAtlasColumns * kGlyphPixels;
constexpr int kAtlasHeight = kAtlasRows * kGlyphPixels;

struct GlyphUv {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
};

// Texture coordinates for every glyph, so drawing a cell never divides.
const std::array<GlyphUv, 128>& glyphUvTable() {
    static const std::array<GlyphUv, 128> table = [] {
        std::array<GlyphUv, 128> values{};
        const float glyphU = static_cast<float>(kGlyphPixels) /
                             static_cast<float>(kAtlasWidth);
        const float glyphV = static_cast<float>(kGlyphPixels) /
                             static_cast<float>(kAtlasHeight);
        for (int glyph = 0; glyph < 128; ++glyph) {
            const int column = glyph % kAtlasColumns;
            const int row = glyph / kAtlasColumns;
            const float u0 = static_cast<float>(column * kGlyphPixels) /
                             static_cast<float>(kAtlasWidth);
            const float v0 = static_cast<float>(row * kGlyphPixels) /
                             static_cast<float>(kAtlasHeight);
            values[static_cast<std::size_t>(glyph)] =
                GlyphUv{u0, v0, u0 + glyphU, v0 + glyphV};
        }
        return values;
    }();
    return table;
}

inline SDL_Color toSdlColor(const Color& color) {
    return SDL_Color{color.r, color.g, color.b, color.a};
}

// Appends one quad (4 vertices) in a fixed order. ensureCapacity() builds the
// matching index pattern once, so indices never have to be rebuilt.
inline void addQuad(std::vector<SDL_Vertex>& vertices, float x, float y,
                    float width, float height, SDL_Color color,
                    const GlyphUv& uv) {
    SDL_Vertex vertex;
    vertex.color = color;

    vertex.position = SDL_FPoint{x, y};
    vertex.tex_coord = SDL_FPoint{uv.u0, uv.v0};
    vertices.push_back(vertex);

    vertex.position = SDL_FPoint{x + width, y};
    vertex.tex_coord = SDL_FPoint{uv.u1, uv.v0};
    vertices.push_back(vertex);

    vertex.position = SDL_FPoint{x + width, y + height};
    vertex.tex_coord = SDL_FPoint{uv.u1, uv.v1};
    vertices.push_back(vertex);

    vertex.position = SDL_FPoint{x, y + height};
    vertex.tex_coord = SDL_FPoint{uv.u0, uv.v1};
    vertices.push_back(vertex);
}

const GlyphUv kSolidUv{0.0f, 0.0f, 0.0f, 0.0f};

class SdlRenderer final : public Renderer {
public:
    ~SdlRenderer() override { shutdown(); }

    bool init(const RendererOptions& options) override {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return false;
        }
        sdlInitialized_ = true;

        cellWidth_ = std::max(1, options.cellWidth);
        cellHeight_ = std::max(1, options.cellHeight);

        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

        window_ = SDL_CreateWindow(options.title, SDL_WINDOWPOS_CENTERED,
                                   SDL_WINDOWPOS_CENTERED,
                                   std::max(320, options.windowWidth),
                                   std::max(240, options.windowHeight),
                                   SDL_WINDOW_RESIZABLE);
        if (window_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
            shutdown();
            return false;
        }

        Uint32 rendererFlags = SDL_RENDERER_ACCELERATED;
        if (options.vsync) {
            rendererFlags |= SDL_RENDERER_PRESENTVSYNC;
        }
        renderer_ = SDL_CreateRenderer(window_, -1, rendererFlags);
        if (renderer_ == nullptr) {
            std::fprintf(stderr,
                         "Accelerated renderer unavailable (%s); trying software.\n",
                         SDL_GetError());
            renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
        }
        if (renderer_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
            shutdown();
            return false;
        }

        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

        if (!createFontTexture()) {
            shutdown();
            return false;
        }

        updateGridSize();
        return true;
    }

    void shutdown() override {
        if (sceneTexture_ != nullptr) {
            SDL_DestroyTexture(sceneTexture_);
            sceneTexture_ = nullptr;
            sceneWidth_ = 0;
            sceneHeight_ = 0;
        }
        previousCells_.clear();
        if (fontTexture_ != nullptr) {
            SDL_DestroyTexture(fontTexture_);
            fontTexture_ = nullptr;
        }
        if (renderer_ != nullptr) {
            SDL_DestroyRenderer(renderer_);
            renderer_ = nullptr;
        }
        if (window_ != nullptr) {
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }
        if (sdlInitialized_) {
            SDL_Quit();
            sdlInitialized_ = false;
        }
    }

    InputState pollEvents() override {
        InputState input;
        SDL_Event event;
        while (SDL_PollEvent(&event) != 0) {
            if (event.type == SDL_QUIT) {
                running_ = false;
            } else if (event.type == SDL_KEYDOWN && event.key.repeat == 0) {
                const SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE) {
                    input.escape = true;
                } else if (key == SDLK_SPACE || key == SDLK_RETURN ||
                           key == SDLK_KP_ENTER) {
                    input.advance = true;
                } else if (key == SDLK_b) {
                    input.debugBlip = true;
                } else if (key == SDLK_UP || key == SDLK_w) {
                    input.up = true;
                } else if (key == SDLK_DOWN || key == SDLK_s) {
                    input.down = true;
                } else if (key == SDLK_j) {
                    input.journalToggle = true;
                }
            }
        }
        updateGridSize();

        int mouseX = 0;
        int mouseY = 0;
        SDL_GetMouseState(&mouseX, &mouseY);
        const bool insideWindow =
            window_ != nullptr && SDL_GetMouseFocus() == window_;
        if (insideWindow && (mouseX != lastMouseX_ || mouseY != lastMouseY_)) {
            input.mouseMoved = true;
            lastMouseX_ = mouseX;
            lastMouseY_ = mouseY;
        }
        if (insideWindow) {
            input.mouseCellX = mouseX / cellWidth_;
            input.mouseCellY = mouseY / cellHeight_;
        }

        input.quit = !running_;
        return input;
    }

    void draw(const CellGrid& grid) override {
        if (renderer_ == nullptr) {
            return;
        }

        updateGridSize();

        int outputWidth = 0;
        int outputHeight = 0;
        SDL_GetRendererOutputSize(renderer_, &outputWidth, &outputHeight);
        const bool cached = ensureSceneTexture(outputWidth, outputHeight);

        const int columns = std::min(grid.width(), gridWidth_);
        const int rows = std::min(grid.height(), gridHeight_);
        if (columns <= 0 || rows <= 0) {
            clearOutput(cached);
            return;
        }

        const std::size_t cellCount = static_cast<std::size_t>(columns) *
                                      static_cast<std::size_t>(rows);
        ensureCapacity(cellCount);

        // Without a render target every cell must be redrawn each frame; with
        // one, only the cells that differ from the previous frame are.
        const bool fullRedraw = !cached || fullRedraw_ ||
                                previousCells_.size() != cellCount;
        if (previousCells_.size() != cellCount) {
            previousCells_.resize(cellCount);
        }

        bgVertices_.clear();
        glyphVertices_.clear();

        const auto& uvs = glyphUvTable();
        const float cellPixelWidth = static_cast<float>(cellWidth_);
        const float cellPixelHeight = static_cast<float>(cellHeight_);
        Cell* previous = previousCells_.data();

        for (int y = 0; y < rows; ++y) {
            const float pixelY = static_cast<float>(y * cellHeight_);
            for (int x = 0; x < columns; ++x) {
                const std::size_t index =
                    static_cast<std::size_t>(y) *
                        static_cast<std::size_t>(columns) +
                    static_cast<std::size_t>(x);
                const Cell& cell = grid.at(x, y);
                Cell& previousCell = previous[index];
                if (!fullRedraw &&
                    std::memcmp(&cell, &previousCell, sizeof(Cell)) == 0) {
                    continue;
                }
                previousCell = cell;

                const float pixelX = static_cast<float>(x * cellWidth_);

                // The cached scene keeps old pixels, so every redrawn cell is
                // filled (a transparent background is filled black).
                const Color& background =
                    cell.bg.a == 0 ? Color{0, 0, 0, 255} : cell.bg;
                addQuad(bgVertices_, pixelX, pixelY, cellPixelWidth,
                        cellPixelHeight, toSdlColor(background), kSolidUv);

                if (cell.glyph != ' ' && cell.glyph != 0 && cell.fg.a != 0) {
                    std::uint32_t glyph = cell.glyph;
                    if (glyph < 32 || glyph > 126) {
                        glyph = '?';
                    }
                    addQuad(glyphVertices_, pixelX, pixelY, cellPixelWidth,
                            cellPixelHeight, toSdlColor(cell.fg),
                            uvs[glyph]);
                }
            }
        }

        if (cached) {
            SDL_SetRenderTarget(renderer_, sceneTexture_);
            if (fullRedraw) {
                SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
                SDL_RenderClear(renderer_);
            }
        } else {
            SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
            SDL_RenderClear(renderer_);
        }

        if (!bgVertices_.empty()) {
            SDL_RenderGeometry(
                renderer_, nullptr, bgVertices_.data(),
                static_cast<int>(bgVertices_.size()), quadIndices_.data(),
                static_cast<int>(bgVertices_.size() / 4 * 6));
        }
        if (!glyphVertices_.empty()) {
            SDL_RenderGeometry(
                renderer_, fontTexture_, glyphVertices_.data(),
                static_cast<int>(glyphVertices_.size()), quadIndices_.data(),
                static_cast<int>(glyphVertices_.size() / 4 * 6));
        }

        if (cached) {
            SDL_SetRenderTarget(renderer_, nullptr);
            SDL_RenderClear(renderer_);
            SDL_RenderCopy(renderer_, sceneTexture_, nullptr, nullptr);
        }

        fullRedraw_ = false;
    }

    void present() override {
        if (renderer_ != nullptr) {
            SDL_RenderPresent(renderer_);
        }
    }

    int gridWidth() const override { return gridWidth_; }
    int gridHeight() const override { return gridHeight_; }

private:
    bool createFontTexture() {
        std::array<std::uint32_t, kAtlasWidth * kAtlasHeight> pixels{};

        for (int glyph = 0; glyph < 128; ++glyph) {
            for (int row = 0; row < kGlyphPixels; ++row) {
                const std::uint8_t bits = kFont8x8[glyph][row];
                for (int column = 0; column < kGlyphPixels; ++column) {
                    if ((bits & (1u << column)) == 0) {
                        continue;
                    }
                    const int x = (glyph % kAtlasColumns) * kGlyphPixels + column;
                    const int y = (glyph / kAtlasColumns) * kGlyphPixels + row;
                    pixels[static_cast<std::size_t>(y) * kAtlasWidth + x] =
                        0xFFFFFFFFu;
                }
            }
        }

        fontTexture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888,
                                         SDL_TEXTUREACCESS_STATIC, kAtlasWidth,
                                         kAtlasHeight);
        if (fontTexture_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
            return false;
        }

        if (SDL_UpdateTexture(fontTexture_, nullptr, pixels.data(),
                              kAtlasWidth * static_cast<int>(sizeof(std::uint32_t))) !=
            0) {
            std::fprintf(stderr, "SDL_UpdateTexture failed: %s\n", SDL_GetError());
            return false;
        }

        SDL_SetTextureBlendMode(fontTexture_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(fontTexture_, SDL_ScaleModeNearest);
        return true;
    }

    void updateGridSize() {
        int width = 0;
        int height = 0;
        if (renderer_ != nullptr) {
            SDL_GetRendererOutputSize(renderer_, &width, &height);
        }
        gridWidth_ = std::max(1, width / cellWidth_);
        gridHeight_ = std::max(1, height / cellHeight_);
    }

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* fontTexture_ = nullptr;

    int cellWidth_ = 16;
    int cellHeight_ = 16;
    int gridWidth_ = 1;
    int gridHeight_ = 1;

    // The composed grid is cached in a render target; each frame only the
    // cells that changed are repainted, then the target is blitted once.
    SDL_Texture* sceneTexture_ = nullptr;
    int sceneWidth_ = 0;
    int sceneHeight_ = 0;
    bool fullRedraw_ = true;
    std::vector<Cell> previousCells_;

    bool sdlInitialized_ = false;
    bool running_ = true;
    int lastMouseX_ = -1;
    int lastMouseY_ = -1;

    std::vector<SDL_Vertex> bgVertices_;
    std::vector<SDL_Vertex> glyphVertices_;
    std::vector<int> quadIndices_;

    void ensureCapacity(std::size_t cellCount) {
        const std::size_t vertexCount = cellCount * 4;
        if (bgVertices_.capacity() < vertexCount) {
            bgVertices_.reserve(vertexCount);
            glyphVertices_.reserve(vertexCount);
        }
        if (quadIndices_.size() < cellCount * 6) {
            quadIndices_.resize(cellCount * 6);
            for (std::size_t quad = 0; quad < cellCount; ++quad) {
                int* index = quadIndices_.data() + quad * 6;
                const int base = static_cast<int>(quad * 4);
                index[0] = base + 0;
                index[1] = base + 1;
                index[2] = base + 2;
                index[3] = base + 2;
                index[4] = base + 3;
                index[5] = base + 0;
            }
        }
    }

    void clearOutput(bool cached) {
        if (cached) {
            SDL_SetRenderTarget(renderer_, sceneTexture_);
            SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
            SDL_RenderClear(renderer_);
            SDL_SetRenderTarget(renderer_, nullptr);
        }
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
        SDL_RenderClear(renderer_);
    }

    bool ensureSceneTexture(int width, int height) {
        if (width <= 0 || height <= 0 ||
            !SDL_RenderTargetSupported(renderer_)) {
            return false;
        }
        if (sceneTexture_ != nullptr && sceneWidth_ == width &&
            sceneHeight_ == height) {
            return true;
        }

        if (sceneTexture_ != nullptr) {
            SDL_DestroyTexture(sceneTexture_);
            sceneTexture_ = nullptr;
        }
        sceneTexture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888,
                                          SDL_TEXTUREACCESS_TARGET, width,
                                          height);
        if (sceneTexture_ == nullptr) {
            std::fprintf(stderr,
                         "Scene target unavailable (%s); drawing directly.\n",
                         SDL_GetError());
            return false;
        }

        SDL_SetTextureBlendMode(sceneTexture_, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(sceneTexture_, SDL_ScaleModeNearest);
        sceneWidth_ = width;
        sceneHeight_ = height;
        fullRedraw_ = true;
        return true;
    }
};

} // namespace

std::unique_ptr<Renderer> makeSdlRenderer() {
    return std::make_unique<SdlRenderer>();
}

} // namespace fd
