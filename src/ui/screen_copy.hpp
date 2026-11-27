#pragma once

#include "core/color.hpp"

namespace ftxui {
class Screen;
}

namespace gp {

class Painter;

// Copies every painter cell into `screen` with its top-left at (x0, y0), clipping to
// the screen. Cells without a bg get `default_bg`. A wide glyph's tail cell ("") is
// copied as an empty character, FTXUI's convention for the second half of a
// fullwidth glyph (Screen::ToString skips it).
void copy_to_screen(const Painter& p, ftxui::Screen& screen, int x0, int y0, Rgb default_bg);

}  // namespace gp
