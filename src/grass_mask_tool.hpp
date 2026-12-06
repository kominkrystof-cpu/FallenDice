#pragma once

#include <string>

namespace fd {

// Reads `inputPath`, marks green-dominant pixels in the lower half of the image
// as white (everything else black), blurs the result slightly and writes it as
// a grayscale PNG to `outputPath`. Used by `--make-grass-mask`.
bool writeGrassMask(const char* inputPath, const char* outputPath,
                    std::string& error, int* outWidth = nullptr,
                    int* outHeight = nullptr);

} // namespace fd
