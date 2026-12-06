#pragma once

#include "CellGrid.hpp"
#include "image_to_cells.hpp"

#include <cstdint>
#include <vector>

namespace fd {

struct GrassLayerOptions {
    // Global multiplier on the density map (0 = no grass, 1 = full map).
    float density = 0.85f;

    // Animation speed of the wind phase. 0 freezes the blades.
    float windSpeed = 1.0f;

    // Strength of the slower gust wave that crosses the screen.
    float gustStrength = 0.55f;

    // How far a blade may lean, in glyph steps. 1.0 is the tuned default.
    float swayAmount = 0.85f;

    // Wind/blade recomputation rate in Hz. 0 = every frame. Lower this on the
    // Raspberry Pi; the wind still advances at real time, it just updates less
    // often.
    float updateRate = 60.0f;

    // Disturbance default radius in cells (disturb() can override it).
    float disturbRadius = 4.0f;

    // Impulse applied to nearby blades when disturbed.
    float disturbStrength = 5.0f;

    // 0 = pure grass palette, 1 = blades fully tinted toward the background
    // cell color underneath, so the layer blends with the scene.
    float backgroundTint = 0.35f;

    // Cell aspect (height / width) used when sampling a mask PNG, so the mask
    // keeps its proportions instead of stretching.
    float cellAspect = 2.0f;

    Color baseColor{18, 62, 28, 255};
    Color tipColor{126, 214, 96, 255};

    std::uint32_t seed = 0x9E3779B9u;
};

// A swaying grass layer drawn on top of an existing CellGrid. Holds no renderer
// state: it only writes glyphs/colors into the grid. All buffers are allocated
// on resize, so update()/draw() do not allocate.
class GrassLayer {
public:
    void configure(const GrassLayerOptions& options) { options_ = options; }
    const GrassLayerOptions& options() const { return options_; }

    // Optional grayscale coverage mask; white = full grass. The data is copied
    // and re-sampled on every resize. Call clearMask() to fall back to the
    // generated bottom-of-screen field.
    void setMask(const Image& mask);
    void clearMask();
    bool hasMask() const { return maskWidth_ > 0; }

    // Rebuilds density, seeds and cached blades for a new grid size.
    void resize(int columns, int rows);

    // Advances the wind and the disturbance springs when enough time has passed
    // for the configured update rate. dtSeconds is real elapsed time.
    void update(float dtSeconds);

    // Pushes nearby blades away from (cellX, cellY); they spring back.
    void disturb(int cellX, int cellY, float radius = 0.0f);

    // Draws cached blades into the grid, keeping each cell's existing
    // background so sparse grass leaves the scene visible.
    void draw(CellGrid& grid) const;

    int columns() const { return columns_; }
    int rows() const { return rows_; }

private:
    struct Blade {
        std::uint8_t glyph = 0; // 0 = no blade in this cell
        float shade = 0.0f;     // 0 = base color, 1 = tip color
    };

    void generateDefaultDensity();
    void sampleMaskDensity();
    void recomputeBlades();

    GrassLayerOptions options_{};

    int columns_ = 0;
    int rows_ = 0;

    std::vector<float> density_;   // 0..1 coverage per cell
    std::vector<std::uint32_t> seeds_; // precomputed per-cell random seed
    std::vector<float> bend_;      // current horizontal displacement
    std::vector<float> bendVelocity_;
    std::vector<Blade> blades_;    // cached output per cell

    int maskWidth_ = 0;
    int maskHeight_ = 0;
    std::vector<float> maskLuminance_;

    float windTime_ = 0.0f;
    float updateAccumulator_ = 0.0f;
};

} // namespace fd
