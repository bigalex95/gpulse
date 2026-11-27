#pragma once

#include <span>
#include <string_view>

#include "core/color.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"

namespace gp {

// Ports of the mockup's box/meter/spark/graph/gauge. All clip to the painter and
// accept any Rect (negative, oversized, w/h <= 0) without writing outside it.

// Rounded frame with "┤¹title├" at the top-left; `right` (top) and `bottom` labels
// are drawn only when they fit. Nothing is drawn when w < 6 or h < 2.
void draw_box(Painter& p, Rect r, Rgb border, const Theme& t, std::string_view title, int num,
              std::string_view right = {}, std::string_view bottom = {});

// w cells of '■'; the first round(v*w) coloured at (i+.5)/w, the rest theme.faint.
void draw_meter(Painter& p, int x, int y, int w, double v, const Gradient& g, const Theme& t);

// Last w samples as '▁'..'█', right-aligned.
void draw_spark(Painter& p, int x, int y, int w, std::span<const double> data, const Gradient& g,
                double scale = 1);

// History graph, newest sample at the right. braille: 2 samples per cell, 4 dots per
// row; block: 1 sample per cell in eighths. Values <= 0.004 draw nothing, others at
// least one dot. inverted grows down from the top.
void draw_graph(Painter& p, Rect r, std::span<const double> data, const Gradient& g,
                bool inverted = false, double scale = 1, bool braille = true);

// "LABEL meter value" in w cells; the meter is omitted when it would be <= 2 cells.
void draw_gauge(Painter& p, int x, int y, int w, std::string_view label, double v,
                const Gradient& g, std::string_view value, const Theme& t, int label_w = 5);

}  // namespace gp
