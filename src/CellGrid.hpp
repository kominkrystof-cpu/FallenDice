#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace fd {

struct Color {
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;

    constexpr Color() = default;
    constexpr Color(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                    std::uint8_t alpha = 255)
        : r(red), g(green), b(blue), a(alpha) {}
};

struct Cell {
    std::uint32_t glyph = ' ';
    Color fg{};
    Color bg{0, 0, 0, 255};
};

class CellGrid {
public:
    CellGrid() = default;
    CellGrid(int width, int height);

    void resize(int width, int height);
    void clear(const Cell& cell = Cell{});

    void put(int x, int y, std::uint32_t glyph, Color fg, Color bg);
    void drawText(int x, int y, std::string_view text, Color fg, Color bg);

    int width() const { return width_; }
    int height() const { return height_; }
    bool empty() const { return cells_.empty(); }

    const Cell& at(int x, int y) const {
        return cells_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                      static_cast<std::size_t>(x)];
    }

    Cell& at(int x, int y) {
        return cells_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                      static_cast<std::size_t>(x)];
    }

    const std::vector<Cell>& cells() const { return cells_; }

private:
    int width_ = 0;
    int height_ = 0;
    std::vector<Cell> cells_;
};

} // namespace fd
