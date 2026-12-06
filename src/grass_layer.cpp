#include "grass_layer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace fd {
namespace {

// Upright, leaning, and a few variety glyphs. Index 0 leans left, 2 leans
// right; 3-5 are the taller/looser blades.
constexpr char kBlades[] = {'/', '|', '\\', '\'', '"', '!'};

std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash01(std::uint32_t x) {
    return static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
}

float smoothstep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Cheap 1D value noise, used for the soft noisy edge of the generated field.
float valueNoise1D(float x, std::uint32_t seed) {
    const float base = std::floor(x);
    const int index = static_cast<int>(base);
    const float fraction = x - base;
    const std::uint32_t a =
        hash32(seed + static_cast<std::uint32_t>(index) * 0x9E3779B9u);
    const std::uint32_t b =
        hash32(seed + static_cast<std::uint32_t>(index + 1) * 0x9E3779B9u);
    const float blend = fraction * fraction * (3.0f - 2.0f * fraction);
    return hash01(a) + (hash01(b) - hash01(a)) * blend;
}

Color mixColor(const Color& a, const Color& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const auto channel = [t](std::uint8_t ca, std::uint8_t cb) {
        return static_cast<std::uint8_t>(
            static_cast<float>(ca) +
            (static_cast<float>(cb) - static_cast<float>(ca)) * t + 0.5f);
    };
    return Color{channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), 255};
}

} // namespace

void GrassLayer::setMask(const Image& mask) {
    maskWidth_ = 0;
    maskHeight_ = 0;
    maskLuminance_.clear();

    if (!mask.valid()) {
        if (columns_ > 0 && rows_ > 0) {
            generateDefaultDensity();
            recomputeBlades();
        }
        return;
    }

    maskWidth_ = mask.width;
    maskHeight_ = mask.height;
    maskLuminance_.resize(static_cast<std::size_t>(maskWidth_) *
                          static_cast<std::size_t>(maskHeight_));
    for (std::size_t i = 0; i < maskLuminance_.size(); ++i) {
        const std::size_t base = i * 4u;
        maskLuminance_[i] =
            0.2126f * static_cast<float>(mask.rgba[base + 0]) / 255.0f +
            0.7152f * static_cast<float>(mask.rgba[base + 1]) / 255.0f +
            0.0722f * static_cast<float>(mask.rgba[base + 2]) / 255.0f;
    }

    if (columns_ > 0 && rows_ > 0) {
        sampleMaskDensity();
        recomputeBlades();
    }
}

void GrassLayer::clearMask() {
    setMask(Image{});
}

void GrassLayer::resize(int columns, int rows) {
    columns_ = std::max(0, columns);
    rows_ = std::max(0, rows);

    const std::size_t count = static_cast<std::size_t>(columns_) *
                              static_cast<std::size_t>(rows_);

    density_.assign(count, 0.0f);
    seeds_.resize(count);
    bend_.assign(count, 0.0f);
    bendVelocity_.assign(count, 0.0f);
    blades_.assign(count, Blade{});

    for (int y = 0; y < rows_; ++y) {
        for (int x = 0; x < columns_; ++x) {
            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                static_cast<std::size_t>(x);
            seeds_[index] = hash32(options_.seed ^
                                   (static_cast<std::uint32_t>(x) * 73856093u) ^
                                   (static_cast<std::uint32_t>(y) * 19349663u));
        }
    }

    windTime_ = 0.0f;
    updateAccumulator_ = 0.0f;

    if (count == 0) {
        return;
    }

    if (maskWidth_ > 0 && maskHeight_ > 0) {
        sampleMaskDensity();
    } else {
        generateDefaultDensity();
    }
    recomputeBlades();
}

void GrassLayer::generateDefaultDensity() {
    // Grass fills the bottom 40% of the grid. The upper edge is a soft, noisy
    // band so it reads as wind-blown turf rather than a hard cut.
    const float edgeRow = static_cast<float>(rows_) * 0.60f;
    const float edgeBand = std::max(1.5f, static_cast<float>(rows_) * 0.06f);

    for (int x = 0; x < columns_; ++x) {
        const float coarse = valueNoise1D(static_cast<float>(x) * 0.13f,
                                          options_.seed ^ 0xA511E9B3u);
        const float fine = valueNoise1D(static_cast<float>(x) * 0.47f,
                                        options_.seed ^ 0x63D83595u);
        const float columnEdge =
            edgeRow + (coarse - 0.5f) * edgeBand * 2.4f +
            (fine - 0.5f) * edgeBand * 0.9f;

        for (int y = 0; y < rows_; ++y) {
            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                static_cast<std::size_t>(x);

            const float t = (static_cast<float>(y) - (columnEdge - edgeBand * 0.5f)) /
                            (edgeBand * 2.0f);
            const float coverage = smoothstep01(t);
            const float speckle = 0.70f + 0.30f * hash01(seeds_[index]);
            density_[index] = coverage * speckle;
        }
    }
}

void GrassLayer::sampleMaskDensity() {
    if (maskWidth_ <= 0 || maskHeight_ <= 0 || columns_ <= 0 || rows_ <= 0) {
        return;
    }

    // Cover-fit the mask into the grid (same framing rule as imageToCells) so
    // it keeps its proportions at any window size.
    const float cellAspect = std::max(0.05f, options_.cellAspect);
    const float displayAspect =
        static_cast<float>(columns_) / (static_cast<float>(rows_) * cellAspect);
    const float maskAspect =
        static_cast<float>(maskWidth_) / static_cast<float>(maskHeight_);

    float windowWidth = static_cast<float>(maskWidth_);
    float windowHeight = static_cast<float>(maskHeight_);
    if (maskAspect > displayAspect) {
        windowWidth = windowHeight * displayAspect;
    } else {
        windowHeight = windowWidth / displayAspect;
    }

    const float offsetX = (static_cast<float>(maskWidth_) - windowWidth) * 0.5f;
    const float offsetY = (static_cast<float>(maskHeight_) - windowHeight) * 0.5f;
    const float blockWidth = windowWidth / static_cast<float>(columns_);
    const float blockHeight = windowHeight / static_cast<float>(rows_);

    const auto sample = [&](float sourceX, float sourceY) {
        const int px = std::clamp(static_cast<int>(sourceX), 0, maskWidth_ - 1);
        const int py = std::clamp(static_cast<int>(sourceY), 0, maskHeight_ - 1);
        return maskLuminance_[static_cast<std::size_t>(py) *
                                  static_cast<std::size_t>(maskWidth_) +
                              static_cast<std::size_t>(px)];
    };

    for (int y = 0; y < rows_; ++y) {
        for (int x = 0; x < columns_; ++x) {
            float sum = 0.0f;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    const float sourceX =
                        offsetX + (static_cast<float>(x) +
                                   (static_cast<float>(sx) + 0.5f) * 0.5f) *
                                      blockWidth;
                    const float sourceY =
                        offsetY + (static_cast<float>(y) +
                                   (static_cast<float>(sy) + 0.5f) * 0.5f) *
                                      blockHeight;
                    sum += sample(sourceX, sourceY);
                }
            }

            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                static_cast<std::size_t>(x);
            density_[index] = std::clamp(sum * 0.25f, 0.0f, 1.0f);
        }
    }
}

void GrassLayer::update(float dtSeconds) {
    if (columns_ <= 0 || rows_ <= 0 || dtSeconds <= 0.0f) {
        return;
    }

    updateAccumulator_ += std::min(dtSeconds, 0.25f);
    const float interval =
        options_.updateRate > 0.0f ? 1.0f / options_.updateRate : 0.0f;
    if (interval > 0.0f && updateAccumulator_ < interval) {
        return;
    }

    const float step = std::min(updateAccumulator_, 0.25f);
    updateAccumulator_ = 0.0f;
    windTime_ += step * std::max(0.0f, options_.windSpeed);

    // Damped springs pull every blade back upright. Sub-stepping keeps the
    // integration stable when the update rate is low.
    constexpr float kStiffness = 70.0f;
    constexpr float kDamping = 11.0f;
    float remaining = step;
    while (remaining > 0.0f) {
        const float h = std::min(remaining, 1.0f / 120.0f);
        remaining -= h;
        for (std::size_t i = 0; i < bend_.size(); ++i) {
            float& bend = bend_[i];
            float& velocity = bendVelocity_[i];
            velocity += (-bend * kStiffness - velocity * kDamping) * h;
            bend += velocity * h;
            bend = std::clamp(bend, -3.0f, 3.0f);
        }
    }

    recomputeBlades();
}

void GrassLayer::disturb(int cellX, int cellY, float radius) {
    if (columns_ <= 0 || rows_ <= 0) {
        return;
    }

    const float reach = radius > 0.0f ? radius : options_.disturbRadius;
    if (reach <= 0.0f) {
        return;
    }

    const int minX = std::max(0, static_cast<int>(std::floor(
                                     static_cast<float>(cellX) - reach)));
    const int maxX = std::min(
        columns_ - 1,
        static_cast<int>(std::ceil(static_cast<float>(cellX) + reach)));
    const int minY = std::max(0, static_cast<int>(std::floor(
                                     static_cast<float>(cellY) - reach)));
    const int maxY = std::min(
        rows_ - 1,
        static_cast<int>(std::ceil(static_cast<float>(cellY) + reach)));

    const float reachSquared = reach * reach;

    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            const float dx = static_cast<float>(x - cellX);
            const float dy = static_cast<float>(y - cellY);
            const float distanceSquared = dx * dx + dy * dy;
            if (distanceSquared > reachSquared) {
                continue;
            }

            const float distance = std::sqrt(distanceSquared);
            float falloff = 1.0f - distance / reach;
            falloff *= falloff;

            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                static_cast<std::size_t>(x);

            float direction = 0.0f;
            if (dx != 0.0f) {
                direction = dx > 0.0f ? 1.0f : -1.0f;
            } else {
                direction = hash01(seeds_[index]) < 0.5f ? -1.0f : 1.0f;
            }

            const float impulse = options_.disturbStrength * falloff;
            bendVelocity_[index] += direction * impulse;
            bend_[index] =
                std::clamp(bend_[index] + direction * impulse * 0.15f, -3.0f,
                           3.0f);
        }
    }
}

void GrassLayer::recomputeBlades() {
    const float phase = windTime_ * 1.6f;
    const float gustPhase = windTime_ * 0.5f;
    const float densityScale = std::clamp(options_.density, 0.0f, 1.0f);
    const float gustStrength = options_.gustStrength;
    const float swayAmount = options_.swayAmount;

    for (int y = 0; y < rows_; ++y) {
        for (int x = 0; x < columns_; ++x) {
            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                static_cast<std::size_t>(x);
            Blade& blade = blades_[index];

            const float density =
                std::clamp(density_[index], 0.0f, 1.0f) * densityScale;
            if (density <= 0.01f) {
                blade.glyph = 0;
                continue;
            }

            const std::uint32_t seed = seeds_[index];
            if (hash01(seed ^ 0x51ED270Bu) >= density) {
                blade.glyph = 0;
                continue;
            }

            const float phaseJitter = (hash01(seed ^ 0x68BC21EBu) - 0.5f) * 2.4f;
            const float sway =
                std::sin(static_cast<float>(x) * 0.33f + phase + phaseJitter +
                         static_cast<float>(y) * 0.13f);
            const float gust =
                std::sin(gustPhase - static_cast<float>(x) * 0.05f +
                         static_cast<float>(y) * 0.03f);
            const float lean = (sway + gust * gustStrength) * swayAmount +
                               bend_[index];

            int glyphIndex = 1; // '|'
            if (lean < -0.5f) {
                glyphIndex = 0; // '/'
            } else if (lean > 0.5f) {
                glyphIndex = 2; // '\'
            }

            const float variation = hash01(seed ^ 0x1B56C4E9u);
            if (variation < 0.05f) {
                glyphIndex = 3; // '
            } else if (variation < 0.09f) {
                glyphIndex = 4; // "
            } else if (variation < 0.12f) {
                glyphIndex = 5; // !
            }

            const float shade =
                std::clamp(0.22f + density * 0.55f +
                               std::fabs(lean) * 0.12f +
                               (hash01(seed ^ 0x27D4EB2Fu) - 0.5f) * 0.28f,
                           0.0f, 1.0f);

            blade.glyph = static_cast<std::uint8_t>(kBlades[glyphIndex]);
            blade.shade = shade;
        }
    }
}

void GrassLayer::draw(CellGrid& grid) const {
    const int columns = std::min(columns_, grid.width());
    const int rows = std::min(rows_, grid.height());

    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(columns_) +
                static_cast<std::size_t>(x);
            const Blade& blade = blades_[index];
            if (blade.glyph == 0) {
                continue;
            }

            const Cell& underneath = grid.at(x, y);
            const Color grass = mixColor(options_.baseColor, options_.tipColor,
                                         blade.shade);
            const Color tinted =
                mixColor(grass, underneath.bg, options_.backgroundTint);
            grid.put(x, y, blade.glyph, tinted, underneath.bg);
        }
    }
}

} // namespace fd
