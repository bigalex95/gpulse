#include "ui/painter.hpp"

#include <algorithm>

#include "core/utf8.hpp"

namespace gp {

Painter::Painter(int cols, int rows)
    : cols_(std::max(cols, 0)),
      rows_(std::max(rows, 0)),
      cells_(static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_)) {}

int Painter::put(int x, int y, std::string_view utf8, Rgb fg, std::optional<Rgb> bg, bool bold) {
    const auto glyphs = utf8_glyphs(utf8);
    if (y >= 0 && y < rows_) {
        long long xx = x;
        for (const auto g : glyphs) {
            if (xx >= cols_) break;
            if (xx >= 0) {
                Cell& c = cells_[static_cast<std::size_t>(y) * cols_ + static_cast<std::size_t>(xx)];
                c.glyph.assign(g);
                c.fg = fg;
                if (bg) c.bg = bg;
                c.bold = bold;
            }
            ++xx;
        }
    }
    return static_cast<int>(glyphs.size());
}

void Painter::set_bg(int x, int y, int w, Rgb bg) {
    if (y < 0 || y >= rows_ || w <= 0) return;
    const long long from = std::max<long long>(x, 0);
    const long long to = std::min<long long>(static_cast<long long>(x) + w, cols_);
    for (long long xx = from; xx < to; ++xx)
        cells_[static_cast<std::size_t>(y) * cols_ + static_cast<std::size_t>(xx)].bg = bg;
}

const Cell& Painter::at(int x, int y) const {
    static const Cell blank{};
    if (!inside(x, y)) return blank;
    return cells_[static_cast<std::size_t>(y) * cols_ + static_cast<std::size_t>(x)];
}

std::string Painter::row_text(int y) const {
    std::string out;
    if (y < 0 || y >= rows_) return out;
    for (int x = 0; x < cols_; ++x) out += cells_[static_cast<std::size_t>(y) * cols_ + x].glyph;
    return out;
}

std::string Painter::text() const {
    std::string out;
    for (int y = 0; y < rows_; ++y) {
        if (y) out += '\n';
        out += row_text(y);
    }
    return out;
}

}  // namespace gp
