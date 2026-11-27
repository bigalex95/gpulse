#pragma once

#include <string>

#include "ui/painter.hpp"
#include "ui/theme.hpp"

namespace gp {

// Renders the cell grid as a standalone SVG (README screenshot). One background rect
// in theme.bg, one rect per horizontal run of equal cell bg, one <text> per run of
// width-1 glyphs with equal fg/bold; a wide glyph gets its own <text> at its cell x
// and its trailing "" cell is skipped. Output is deterministic.
std::string painter_to_svg(const Painter& p, const Theme& th, int cell_w = 9, int cell_h = 18);

}  // namespace gp
