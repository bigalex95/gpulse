#pragma once

#include "ui/panels.hpp"

namespace gp {

// Port of the mockup's draw(): header, compute_layout + every visible panel, the
// "all panels hidden" hint, footer. Below 5 rows (empty layout) only the header
// (row 0) and footer (last row) are drawn.
void draw_dashboard(DrawCtx& c);

}  // namespace gp
