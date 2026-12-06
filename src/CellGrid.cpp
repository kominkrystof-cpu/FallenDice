#include "CellGrid.hpp"

#include <algorithm>

namespace fd {

CellGrid::CellGrid(int width, int height) {
    resize(width, height);
}

void CellGrid::resize(int width, int height) {
    width_ = std::max(0, width);
    height_ = std::max(0, height);
    cells_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_),
                  Cell{});
}

void CellGrid::clear(const Cell& cell) {
    std::fill(cells_.begin(), cells_.end(), cell);
}

void CellGrid::put(int x, int y, std::uint32_t glyph, Color fg, Color bg) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) {
        return;
    }
    Cell& cell = at(x, y);
    cell.glyph = glyph;
    cell.fg = fg;
    cell.bg = bg;
}

void CellGrid::drawText(int x, int y, std::string_view text, Color fg, Color bg) {
    const int startX = x;
    for (char raw : text) {
        const unsigned char ch = static_cast<unsigned char>(raw);
        if (ch == '\n') {
            x = startX;
            ++y;
            continue;
        }
        put(x, y, ch, fg, bg);
        ++x;
    }
}

} // namespace fd
