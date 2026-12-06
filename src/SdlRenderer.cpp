#include "SdlRenderer.hpp"

#include "Font8x8.hpp"

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace fd {
namespace {

constexpr int kGlyphPixels = 8;
constexpr int kAtlasColumns = 16;
constexpr int kAtlasRows = 8;
constexpr int kAtlasWidth = kAtlasColumns * kGlyphPixels;
constexpr int kAtlasHeight = kAtlasRows * kGlyphPixels;

SDL_Color toSdlColor(const Color& color) {
    return SDL_Color{color.r, color.g, color.b, color.a};
}

void addQuad(std::vector<SDL_Vertex>& vertices, std::vector<int>& indices, float x,
             float y, float width, float height, SDL_Color color, float u0, float v0,
             float u1, float v1) {
    const int base = static_cast<int>(vertices.size());

    SDL_Vertex vertex;
    vertex.color = color;

    vertex.position = SDL_FPoint{x, y};
    vertex.tex_coord = SDL_FPoint{u0, v0};
    vertices.push_back(vertex);

    vertex.position = SDL_FPoint{x + width, y};
    vertex.tex_coord = SDL_FPoint{u1, v0};
    vertices.push_back(vertex);

    vertex.position = SDL_FPoint{x + width, y + height};
    vertex.tex_coord = SDL_FPoint{u1, v1};
    vertices.push_back(vertex);

    vertex.position = SDL_FPoint{x, y + height};
    vertex.tex_coord = SDL_FPoint{u0, v1};
    vertices.push_back(vertex);

    indices.push_back(base + 0);
    indices.push_back(base + 1);
    indices.push_back(base + 2);
    indices.push_back(base + 2);
    indices.push_back(base + 3);
    indices.push_back(base + 0);
}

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

        renderer_ = SDL_CreateRenderer(
            window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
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
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
        SDL_RenderClear(renderer_);

        bgVertices_.clear();
        bgIndices_.clear();
        glyphVertices_.clear();
        glyphIndices_.clear();

        const int columns = std::min(grid.width(), gridWidth_);
        const int rows = std::min(grid.height(), gridHeight_);
        const std::size_t maxQuads =
            static_cast<std::size_t>(std::max(0, columns)) *
            static_cast<std::size_t>(std::max(0, rows));

        if (bgVertices_.capacity() < maxQuads * 4) {
            bgVertices_.reserve(maxQuads * 4);
            bgIndices_.reserve(maxQuads * 6);
            glyphVertices_.reserve(maxQuads * 4);
            glyphIndices_.reserve(maxQuads * 6);
        }

        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < columns; ++x) {
                const Cell& cell = grid.at(x, y);
                const float pixelX = static_cast<float>(x * cellWidth_);
                const float pixelY = static_cast<float>(y * cellHeight_);

                const bool isOpaqueBlack = cell.bg.a == 255 && cell.bg.r == 0 &&
                                           cell.bg.g == 0 && cell.bg.b == 0;
                if (cell.bg.a != 0 && !isOpaqueBlack) {
                    addQuad(bgVertices_, bgIndices_, pixelX, pixelY,
                            static_cast<float>(cellWidth_),
                            static_cast<float>(cellHeight_), toSdlColor(cell.bg),
                            0.0f, 0.0f, 0.0f, 0.0f);
                }

                if (cell.glyph != ' ' && cell.glyph != 0 && cell.fg.a != 0) {
                    std::uint32_t glyph = cell.glyph;
                    if (glyph < 32 || glyph > 126) {
                        glyph = '?';
                    }

                    const float u0 = static_cast<float>((glyph % kAtlasColumns) *
                                                        kGlyphPixels) /
                                     static_cast<float>(kAtlasWidth);
                    const float v0 = static_cast<float>((glyph / kAtlasColumns) *
                                                        kGlyphPixels) /
                                     static_cast<float>(kAtlasHeight);
                    const float u1 =
                        u0 + static_cast<float>(kGlyphPixels) / kAtlasWidth;
                    const float v1 =
                        v0 + static_cast<float>(kGlyphPixels) / kAtlasHeight;

                    addQuad(glyphVertices_, glyphIndices_, pixelX, pixelY,
                            static_cast<float>(cellWidth_),
                            static_cast<float>(cellHeight_), toSdlColor(cell.fg), u0,
                            v0, u1, v1);
                }
            }
        }

        if (!bgIndices_.empty()) {
            SDL_RenderGeometry(renderer_, nullptr, bgVertices_.data(),
                               static_cast<int>(bgVertices_.size()),
                               bgIndices_.data(),
                               static_cast<int>(bgIndices_.size()));
        }
        if (!glyphIndices_.empty()) {
            SDL_RenderGeometry(renderer_, fontTexture_, glyphVertices_.data(),
                               static_cast<int>(glyphVertices_.size()),
                               glyphIndices_.data(),
                               static_cast<int>(glyphIndices_.size()));
        }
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

    bool sdlInitialized_ = false;
    bool running_ = true;
    int lastMouseX_ = -1;
    int lastMouseY_ = -1;

    std::vector<SDL_Vertex> bgVertices_;
    std::vector<int> bgIndices_;
    std::vector<SDL_Vertex> glyphVertices_;
    std::vector<int> glyphIndices_;
};

} // namespace

std::unique_ptr<Renderer> makeSdlRenderer() {
    return std::make_unique<SdlRenderer>();
}

} // namespace fd
