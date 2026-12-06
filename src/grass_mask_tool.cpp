#include "grass_mask_tool.hpp"

#include "image_to_cells.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace fd {
namespace {

// ---------------------------------------------------------------------------
// Minimal grayscale PNG writer (8-bit, no filtering).
//
// Only deflate's "stored" blocks are used, so the file is uncompressed but
// valid. That keeps the writer dependency-free; mask files are small and the
// output is meant to be edited by hand, not shipped.
// ---------------------------------------------------------------------------

std::uint32_t crc32(const std::uint8_t* data, std::size_t length) {
    static std::uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value & 1u) != 0u ? 0xEDB88320u ^ (value >> 1)
                                           : value >> 1;
            }
            table[i] = value;
        }
        ready = true;
    }

    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < length; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

std::uint32_t adler32(const std::uint8_t* data, std::size_t length) {
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (std::size_t i = 0; i < length; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void appendBigEndian(std::vector<std::uint8_t>& buffer, std::uint32_t value) {
    buffer.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFFu));
    buffer.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFFu));
    buffer.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
    buffer.push_back(static_cast<std::uint8_t>(value & 0xFFu));
}

bool writeChunk(std::FILE* file, const char type[4],
                const std::vector<std::uint8_t>& payload) {
    std::vector<std::uint8_t> chunk;
    chunk.reserve(payload.size() + 12);
    appendBigEndian(chunk, static_cast<std::uint32_t>(payload.size()));
    const std::uint8_t* typeBytes =
        reinterpret_cast<const std::uint8_t*>(type);
    chunk.insert(chunk.end(), typeBytes, typeBytes + 4);
    chunk.insert(chunk.end(), payload.begin(), payload.end());

    const std::uint32_t crc = crc32(chunk.data() + 4, chunk.size() - 4);
    appendBigEndian(chunk, crc);

    return std::fwrite(chunk.data(), 1, chunk.size(), file) == chunk.size();
}

bool writeGrayPng(const char* path, int width, int height,
                  const std::vector<std::uint8_t>& pixels,
                  std::string& error) {
    if (width <= 0 || height <= 0 ||
        pixels.size() != static_cast<std::size_t>(width) *
                             static_cast<std::size_t>(height)) {
        error = "invalid mask dimensions";
        return false;
    }

    // Raw scanlines: one filter byte (0 = none) followed by the pixel bytes.
    std::vector<std::uint8_t> raw;
    raw.reserve((static_cast<std::size_t>(width) + 1) *
                static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        const std::size_t rowStart =
            static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        raw.insert(raw.end(), pixels.begin() + rowStart,
                   pixels.begin() + rowStart + static_cast<std::size_t>(width));
    }

    // zlib stream: header, stored deflate blocks, Adler-32 trailer.
    std::vector<std::uint8_t> zlib;
    zlib.push_back(0x78);
    zlib.push_back(0x01);

    std::size_t offset = 0;
    do {
        const std::size_t count = std::min<std::size_t>(65535, raw.size() - offset);
        const bool last = offset + count == raw.size();
        zlib.push_back(last ? 1 : 0);
        zlib.push_back(static_cast<std::uint8_t>(count & 0xFFu));
        zlib.push_back(static_cast<std::uint8_t>((count >> 8) & 0xFFu));
        const std::uint16_t inverted = static_cast<std::uint16_t>(~count);
        zlib.push_back(static_cast<std::uint8_t>(inverted & 0xFFu));
        zlib.push_back(static_cast<std::uint8_t>((inverted >> 8) & 0xFFu));
        zlib.insert(zlib.end(), raw.begin() + offset,
                    raw.begin() + offset + count);
        offset += count;
    } while (offset < raw.size());

    appendBigEndian(zlib, adler32(raw.data(), raw.size()));

    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr) {
        error = std::strerror(errno);
        return false;
    }

    static const std::uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', '\r',
                                               '\n', 0x1A, '\n'};
    bool ok = std::fwrite(kSignature, 1, sizeof(kSignature), file) ==
              sizeof(kSignature);

    if (ok) {
        std::vector<std::uint8_t> ihdr;
        appendBigEndian(ihdr, static_cast<std::uint32_t>(width));
        appendBigEndian(ihdr, static_cast<std::uint32_t>(height));
        ihdr.push_back(8); // bit depth
        ihdr.push_back(0); // color type: grayscale
        ihdr.push_back(0); // compression
        ihdr.push_back(0); // filter
        ihdr.push_back(0); // interlace
        ok = writeChunk(file, "IHDR", ihdr);
    }
    if (ok) {
        ok = writeChunk(file, "IDAT", zlib);
    }
    if (ok) {
        ok = writeChunk(file, "IEND", {});
    }

    if (std::fclose(file) != 0) {
        ok = false;
    }
    if (!ok && error.empty()) {
        error = "failed writing PNG data";
    }
    return ok;
}

// Separable box blur with clamped edges; softens the mask's blocky outlines.
void blurMask(std::vector<std::uint8_t>& pixels, int width, int height,
              int radius) {
    if (radius <= 0 || width <= 0 || height <= 0) {
        return;
    }

    const auto clampIndex = [](int value, int limit) {
        return std::clamp(value, 0, limit - 1);
    };

    std::vector<std::uint8_t> horizontal(pixels.size());
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int sum = 0;
            for (int dx = -radius; dx <= radius; ++dx) {
                sum += pixels[static_cast<std::size_t>(y) *
                                  static_cast<std::size_t>(width) +
                              static_cast<std::size_t>(clampIndex(x + dx, width))];
            }
            horizontal[static_cast<std::size_t>(y) *
                           static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(sum / (2 * radius + 1));
        }
    }

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int sum = 0;
            for (int dy = -radius; dy <= radius; ++dy) {
                sum += horizontal[static_cast<std::size_t>(
                                      clampIndex(y + dy, height)) *
                                  static_cast<std::size_t>(width) +
                              static_cast<std::size_t>(x)];
            }
            pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                   static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(sum / (2 * radius + 1));
        }
    }
}

} // namespace

bool writeGrassMask(const char* inputPath, const char* outputPath,
                    std::string& error, int* outWidth, int* outHeight) {
    Image image;
    if (!loadImage(inputPath, image, error)) {
        return false;
    }

    // A pixel counts as grass when green clearly leads both other channels.
    constexpr int kGreenTolerance = 12;
    // Blur radius grows a little with image size but stays "slight".
    const int shortestSide = std::min(image.width, image.height);
    const int radius = std::clamp(shortestSide / 160, 1, 8);

    std::vector<std::uint8_t> mask(
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height),
        0);

    for (int y = 0; y < image.height; ++y) {
        if (y * 2 < image.height) {
            continue; // only the lower half can be grass
        }
        for (int x = 0; x < image.width; ++x) {
            const std::size_t index =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
                 static_cast<std::size_t>(x)) *
                4u;
            const int red = image.rgba[index + 0];
            const int green = image.rgba[index + 1];
            const int blue = image.rgba[index + 2];
            const bool dominant = green - red > kGreenTolerance &&
                                  green - blue > kGreenTolerance;
            mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
                 static_cast<std::size_t>(x)] = dominant ? 255 : 0;
        }
    }

    blurMask(mask, image.width, image.height, radius);

    if (!writeGrayPng(outputPath, image.width, image.height, mask, error)) {
        return false;
    }

    if (outWidth != nullptr) {
        *outWidth = image.width;
    }
    if (outHeight != nullptr) {
        *outHeight = image.height;
    }
    return true;
}

} // namespace fd
