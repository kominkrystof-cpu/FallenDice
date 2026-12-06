#pragma once

#include "CellGrid.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fd {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;

    bool valid() const {
        return width > 0 && height > 0 &&
               rgba.size() == static_cast<std::size_t>(width) *
                                  static_cast<std::size_t>(height) * 4u;
    }
};

struct ImageToCellsOptions {
    // Low brightness -> first character, high brightness -> last character.
    std::string_view ramp = " .:-=+*#%@";

    // 1.0 = unchanged, >1 = more contrast, <1 = flatter.
    float contrast = 1.15f;

    // >1 darkens midtones, <1 brightens them.
    float gamma = 1.0f;

    // Cell height divided by cell width. Used to keep the image from being
    // squashed when the grid is drawn with tall ASCII cells.
    float cellAspect = 2.0f;

    // Background is the cell's average color multiplied by this.
    float backgroundDarken = 0.38f;

    // 0 = no edge glyphs; higher values require stronger edges.
    float edgeThreshold = 0.50f;
};

bool loadImage(const char* path, Image& image, std::string& error);

// Cover-fits the image into columns x rows, preserving its aspect ratio for a
// cell that is options.cellAspect times taller than it is wide.
CellGrid imageToCells(const Image& image, int columns, int rows,
                      const ImageToCellsOptions& options = ImageToCellsOptions{});

} // namespace fd
