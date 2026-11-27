#pragma once

#include <array>
#include <map>
#include <vector>

#include "core/panel_id.hpp"
#include "ui/painter.hpp"

namespace gp {

// Port of the mockup's layout(). Body rows are 1 .. rows-2 (header row 0, footer
// row rows-1). >= 110 cols: two columns split at round(cols*.5), left cpu(5) over
// mem|io(4), right gpu(5) over procs(4); an empty column gives its width to the
// other. < 110 cols: one column in `order` (cpu 5, gpu 5, mem+io 4, procs 4; mem/io
// share one slot at the first of them in `order`). mem|io sit side by side when
// their rect is >= 70 wide, else stacked. `visible` is indexed by PanelId.
// `order` missing ids get appended in default order; duplicates are ignored.
// Returns empty when rows < 5; panels that would get w<=0 or h<=0 are omitted.
std::map<PanelId, Rect> compute_layout(int cols, int rows, const std::array<bool, 5>& visible,
                                       const std::vector<PanelId>& order);

}  // namespace gp
