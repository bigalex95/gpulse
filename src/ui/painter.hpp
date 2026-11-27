#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/color.hpp"

namespace gp {

struct Cell {
    std::string glyph = " ";
    Rgb fg{};
    std::optional<Rgb> bg;
    bool bold = false;
};

struct Rect {
    int x, y, w, h;
};

// Fixed-size cell grid (port of the mockup's Scr). Every write clips silently.
class Painter {
public:
    Painter(int cols, int rows);

    int cols() const { return cols_; }
    int rows() const { return rows_; }

    // Writes glyphs starting at (x, y). A wide glyph (glyph_width 2) fills cell x and
    // marks x+1 with an empty glyph ""; if an edge clips one half, the visible half
    // becomes " ". A combining mark joins the glyph this same call wrote just before
    // it (if ftxui::string_width of that cell stays the same); otherwise it is dropped.
    // Overwriting either half of an existing wide glyph blanks the other half. Sets fg
    // and bold on every written cell; bg only when given (otherwise the cell keeps its
    // bg). Returns the number of cells advanced (utf8_width), including clipped cells.
    int put(int x, int y, std::string_view utf8, Rgb fg, std::optional<Rgb> bg = {},
            bool bold = false);
    void set_bg(int x, int y, int w, Rgb bg);

    // Out-of-range coordinates return a blank cell.
    const Cell& at(int x, int y) const;
    std::string row_text(int y) const;
    std::string text() const;  // rows joined by '\n'

private:
    bool inside(long long x, long long y) const {
        return x >= 0 && x < cols_ && y >= 0 && y < rows_;
    }
    int cols_, rows_;
    std::vector<Cell> cells_;
};

}  // namespace gp
