#include "ui/painter.hpp"

#include <algorithm>

#include <ftxui/screen/string.hpp>

#include "core/utf8.hpp"

namespace gp {

Painter::Painter(int cols, int rows)
    : cols_(std::max(cols, 0)),
      rows_(std::max(rows, 0)),
      cells_(static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_)) {}

int Painter::put(int x, int y, std::string_view utf8, Rgb fg, std::optional<Rgb> bg, bool bold) {
    const bool row_ok = y >= 0 && y < rows_;
    Cell* row = row_ok ? &cells_[static_cast<std::size_t>(y) * cols_] : nullptr;
    auto in = [&](long long i) { return row_ok && i >= 0 && i < cols_; };
    // Before overwriting cell i, blank the other half of a wide glyph it belongs to.
    auto unpair = [&](long long i) {
        if (!in(i)) return;
        if (row[i].glyph.empty()) {
            if (i > 0) row[i - 1].glyph = " ";
        } else if (i + 1 < cols_ && row[i + 1].glyph.empty()) {
            row[i + 1].glyph = " ";
        }
    };
    auto write = [&](long long i, std::string_view g) {
        Cell& c = row[i];
        c.glyph.assign(g);
        c.fg = fg;
        if (bg) c.bg = bg;
        c.bold = bold;
    };

    long long xx = x;
    long long last = -1;  // cell holding the last glyph this call wrote in full
    for (const auto g : utf8_glyphs(utf8)) {
        const int w = glyph_width(utf8_codepoint(g));
        if (w == 0) {
            // Combining mark: joins the glyph this call just wrote, only if FTXUI
            // agrees it adds no width there; otherwise (or with nothing before) dropped.
            if (last >= 0) {
                std::string& prev = row[last].glyph;
                const int before = ftxui::string_width(prev);
                const std::size_t len = prev.size();
                prev.append(g);
                if (ftxui::string_width(prev) != before) prev.resize(len);
            }
        } else if (w == 1) {
            last = -1;
            if (in(xx)) {
                unpair(xx);
                write(xx, g);
                last = xx;
            }
        } else {
            last = -1;
            const bool lead = in(xx), tail = in(xx + 1);
            if (lead) unpair(xx);
            if (tail) unpair(xx + 1);
            if (lead && tail) {
                write(xx, g);
                write(xx + 1, "");
                last = xx;
            } else if (lead || tail) {
                write(lead ? xx : xx + 1, " ");  // half clipped by an edge
            }
        }
        xx += w;
    }
    return static_cast<int>(xx - x);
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
    // A wide glyph's tail cell holds "", so the result is exactly cols_ cells wide.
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
