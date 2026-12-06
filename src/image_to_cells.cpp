#include "image_to_cells.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wconversion"
#endif
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace fd {
namespace {

struct Rgba {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;
};

float clamp01(float value) {
    return std::clamp(value, 0.0f, 1.0f);
}

float luminance(const Rgba& color) {
    return 0.2126f * color.r + 0.7152f * color.g + 0.0722f * color.b;
}

std::uint8_t toByte(float value) {
    return static_cast<std::uint8_t>(clamp01(value) * 255.0f + 0.5f);
}

Rgba pixelAt(const Image& image, int x, int y) {
    const std::size_t index =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
         static_cast<std::size_t>(x)) *
        4u;
    constexpr float kScale = 1.0f / 255.0f;
    return Rgba{static_cast<float>(image.rgba[index + 0]) * kScale,
                static_cast<float>(image.rgba[index + 1]) * kScale,
                static_cast<float>(image.rgba[index + 2]) * kScale,
                static_cast<float>(image.rgba[index + 3]) * kScale};
}

Rgba sampleBilinear(const Image& image, float x, float y) {
    x = std::clamp(x, 0.0f, static_cast<float>(image.width - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(image.height - 1));

    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const int x1 = std::min(x0 + 1, image.width - 1);
    const int y1 = std::min(y0 + 1, image.height - 1);
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);

    const Rgba p00 = pixelAt(image, x0, y0);
    const Rgba p10 = pixelAt(image, x1, y0);
    const Rgba p01 = pixelAt(image, x0, y1);
    const Rgba p11 = pixelAt(image, x1, y1);

    const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
    const Rgba top{mix(p00.r, p10.r, fx), mix(p00.g, p10.g, fx),
                   mix(p00.b, p10.b, fx), mix(p00.a, p10.a, fx)};
    const Rgba bottom{mix(p01.r, p11.r, fx), mix(p01.g, p11.g, fx),
                      mix(p01.b, p11.b, fx), mix(p01.a, p11.a, fx)};
    return Rgba{mix(top.r, bottom.r, fy), mix(top.g, bottom.g, fy),
                mix(top.b, bottom.b, fy), mix(top.a, bottom.a, fy)};
}

} // namespace

bool loadImage(const char* path, Image& image, std::string& error) {
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load(path, &width, &height, &channels, 4);
    if (pixels == nullptr) {
        const char* reason = stbi_failure_reason();
        error = reason != nullptr ? reason : "unknown image loading error";
        return false;
    }

    image.width = width;
    image.height = height;
    image.rgba.assign(pixels,
                      pixels + static_cast<std::size_t>(width) *
                                   static_cast<std::size_t>(height) * 4u);
    stbi_image_free(pixels);
    return true;
}

CellGrid imageToCells(const Image& image, int columns, int rows,
                      const ImageToCellsOptions& options) {
    CellGrid grid(std::max(0, columns), std::max(0, rows));
    if (!image.valid() || columns <= 0 || rows <= 0 || options.ramp.empty()) {
        return grid;
    }

    const float cellAspect = std::max(0.05f, options.cellAspect);
    const float displayAspect =
        static_cast<float>(columns) / (static_cast<float>(rows) * cellAspect);
    const float imageAspect = static_cast<float>(image.width) /
                              static_cast<float>(image.height);

    // Cover-fit: crop the source to the display aspect so the image is not
    // squashed, then sample one block per cell.
    float windowWidth = static_cast<float>(image.width);
    float windowHeight = static_cast<float>(image.height);
    if (imageAspect > displayAspect) {
        windowWidth = windowHeight * displayAspect;
    } else {
        windowHeight = windowWidth / displayAspect;
    }

    const float offsetX =
        (static_cast<float>(image.width) - windowWidth) * 0.5f;
    const float offsetY =
        (static_cast<float>(image.height) - windowHeight) * 0.5f;
    const float blockWidth = windowWidth / static_cast<float>(columns);
    const float blockHeight = windowHeight / static_cast<float>(rows);

    struct Sample {
        Rgba color;
        float luminance = 0.0f;
    };

    std::vector<Sample> samples(static_cast<std::size_t>(columns) *
                                static_cast<std::size_t>(rows));

    constexpr int kSamplesPerAxis = 5;
    constexpr float kSampleStep = 1.0f / static_cast<float>(kSamplesPerAxis);
    constexpr float kSampleCount =
        static_cast<float>(kSamplesPerAxis * kSamplesPerAxis);

    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            Rgba sum{};
            for (int sampleY = 0; sampleY < kSamplesPerAxis; ++sampleY) {
                for (int sampleX = 0; sampleX < kSamplesPerAxis; ++sampleX) {
                    const float sourceX =
                        offsetX +
                        (static_cast<float>(x) +
                         (static_cast<float>(sampleX) + 0.5f) * kSampleStep) *
                            blockWidth;
                    const float sourceY =
                        offsetY +
                        (static_cast<float>(y) +
                         (static_cast<float>(sampleY) + 0.5f) * kSampleStep) *
                            blockHeight;
                    const Rgba pixel = sampleBilinear(image, sourceX, sourceY);
                    sum.r += pixel.r;
                    sum.g += pixel.g;
                    sum.b += pixel.b;
                    sum.a += pixel.a;
                }
            }

            Sample& sample =
                samples[static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(columns) +
                        static_cast<std::size_t>(x)];
            sample.color = Rgba{sum.r / kSampleCount, sum.g / kSampleCount,
                                sum.b / kSampleCount, sum.a / kSampleCount};
            sample.luminance = luminance(sample.color);
        }
    }

    const auto luminanceAt = [&](int x, int y) {
        x = std::clamp(x, 0, columns - 1);
        y = std::clamp(y, 0, rows - 1);
        return samples[static_cast<std::size_t>(y) *
                           static_cast<std::size_t>(columns) +
                       static_cast<std::size_t>(x)]
            .luminance;
    };

    const int lastRampIndex = static_cast<int>(options.ramp.size()) - 1;

    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            const Sample& sample =
                samples[static_cast<std::size_t>(y) *
                            static_cast<std::size_t>(columns) +
                        static_cast<std::size_t>(x)];

            float brightness =
                clamp01((sample.luminance - 0.5f) * options.contrast + 0.5f);
            if (options.gamma > 0.0f) {
                brightness = std::pow(brightness, options.gamma);
            }

            int rampIndex = static_cast<int>(
                std::lround(brightness * static_cast<float>(lastRampIndex)));
            rampIndex = std::clamp(rampIndex, 0, lastRampIndex);
            char glyph = options.ramp[static_cast<std::size_t>(rampIndex)];

            if (options.edgeThreshold > 0.0f) {
                const float gx =
                    -luminanceAt(x - 1, y - 1) + luminanceAt(x + 1, y - 1) -
                    2.0f * luminanceAt(x - 1, y) +
                    2.0f * luminanceAt(x + 1, y) -
                    luminanceAt(x - 1, y + 1) + luminanceAt(x + 1, y + 1);
                const float gy =
                    -luminanceAt(x - 1, y - 1) -
                    2.0f * luminanceAt(x, y - 1) -
                    luminanceAt(x + 1, y - 1) +
                    luminanceAt(x - 1, y + 1) +
                    2.0f * luminanceAt(x, y + 1) +
                    luminanceAt(x + 1, y + 1);
                const float magnitude =
                    std::sqrt(gx * gx + gy * gy) * 0.25f;

                if (magnitude >= options.edgeThreshold) {
                    const float absX = std::fabs(gx);
                    const float absY = std::fabs(gy);
                    if (absX > absY * 1.5f) {
                        glyph = '|';
                    } else if (absY > absX * 1.5f) {
                        glyph = gy > 0.0f ? '_' : '-';
                    } else {
                        glyph = gx * gy >= 0.0f ? '/' : '\\';
                    }
                }
            }

            const Rgba& color = sample.color;
            const Color fg{toByte(color.r), toByte(color.g), toByte(color.b),
                           toByte(color.a)};
            const Color bg{toByte(color.r * options.backgroundDarken),
                           toByte(color.g * options.backgroundDarken),
                           toByte(color.b * options.backgroundDarken),
                           toByte(color.a)};
            grid.put(x, y, static_cast<unsigned char>(glyph), fg, bg);
        }
    }

    return grid;
}

} // namespace fd
