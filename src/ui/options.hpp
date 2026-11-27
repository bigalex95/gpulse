#pragma once

#include <string>
#include <vector>

#include "ui/panels.hpp"

namespace gp {

// Rows of the options overlay, top to bottom (UiState::options_row).
enum OptionRow : int {
    kOptTheme,
    kOptInterval,
    kOptGraph,
    kOptTemp,
    kOptGpu,
    kOptFontSize,
    kOptPanelFirst,                     // one toggle per panel in kAllPanels order
    kOptRowCount = kOptPanelFirst + 5,
};

struct OptionLine {
    std::string label, value;
};

// Label and current value of every row, kOptRowCount entries. With a snapshot the
// gpu row also names the adapter it selects ("1 · Radeon 680M").
std::vector<OptionLine> option_lines(const Config& cfg, const Snapshot* snap = nullptr);

// Centred "options" box over the dashboard; the selected row is highlighted.
// Drawn by draw_dashboard when ui.options_open. Clips like every widget.
void draw_options(DrawCtx& c);

}  // namespace gp
