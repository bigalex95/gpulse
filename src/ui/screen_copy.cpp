#include "ui/screen_copy.hpp"

#include <ftxui/screen/color.hpp>
#include <ftxui/screen/screen.hpp>

#include "ui/painter.hpp"

namespace gp {

void copy_to_screen(const Painter& p, ftxui::Screen& screen, int x0, int y0, Rgb default_bg) {
    for (int y = 0; y < p.rows(); ++y) {
        const int sy = y0 + y;
        if (sy < 0 || sy >= screen.dimy()) continue;
        for (int x = 0; x < p.cols(); ++x) {
            const int sx = x0 + x;
            if (sx < 0 || sx >= screen.dimx()) continue;
            const Cell& c = p.at(x, y);
            const Rgb bg = c.bg.value_or(default_bg);
            ftxui::Cell& out = screen.CellAt(sx, sy);
            out.character = c.glyph;
            out.foreground_color = ftxui::Color::RGB(c.fg.r, c.fg.g, c.fg.b);
            out.background_color = ftxui::Color::RGB(bg.r, bg.g, bg.b);
            out.bold = c.bold;
        }
    }
}

}  // namespace gp
