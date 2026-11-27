// Options overlay (the mockup has none; styled like its boxes and footer hints).

#include "ui/options.hpp"

#include <algorithm>

#include "ui/panel_util.hpp"
#include "ui/widgets.hpp"

namespace gp {

std::vector<OptionLine> option_lines(const Config& cfg) {
    std::vector<OptionLine> v;
    v.push_back({"theme", cfg.theme});
    v.push_back({"interval", std::to_string(cfg.interval_ms) + " ms"});
    v.push_back({"graph style", cfg.graph_style == Config::GraphStyle::Braille ? "braille" : "block"});
    v.push_back({"temp unit", cfg.temp_unit == Config::TempUnit::C ? "°C" : "°F"});
    v.push_back({"gpu", cfg.gpu});
    v.push_back({"font size", std::to_string(cfg.font_size)});
    for (PanelId id : kAllPanels)
        v.push_back({"panel " + std::string(to_string(id)),
                     cfg.visible[static_cast<std::size_t>(id)] ? "shown" : "hidden"});
    return v;
}

void draw_options(DrawCtx& c) {
    Painter& p = c.p;
    const Theme& t = c.th;
    const int W = p.cols(), H = p.rows();

    // border + rows + blank + hint + border
    const int bw = std::min(W, 40);
    const int bh = std::min(H, kOptRowCount + 4);
    if (bw < 6 || bh < 3) return;
    const int bx = pu::floor_div(W - bw, 2), by = pu::floor_div(H - bh, 2);

    const std::string blank(static_cast<std::size_t>(bw), ' ');
    for (int y = by; y < by + bh; ++y) p.put(bx, y, blank, t.fg, t.bg);
    draw_box(p, Rect{bx, by, bw, bh}, t.accent, t, "options", -1);

    const int inner = bw - 2;
    const bool hint = bh >= 6;  // room for blank + hint line
    const int vis = std::clamp(bh - 2 - (hint ? 2 : 0), 0, int{kOptRowCount});
    const int sel = std::clamp(c.ui.options_row, 0, kOptRowCount - 1);
    const int first = std::clamp(sel - vis + 1, 0, kOptRowCount - vis);
    const auto lines = option_lines(c.cfg);

    for (int i = 0; i < vis; ++i) {
        const int row = first + i, y = by + 1 + i;
        const bool on = row == sel;
        if (on) p.set_bg(bx + 1, y, inner, t.sel);
        const auto& ln = lines[static_cast<std::size_t>(row)];
        p.put(bx + 2, y, ln.label, on ? t.title : t.dim, std::nullopt, on);
        const int vx = bx + 2 + 13;
        if (vx + 2 >= bx + bw - 1) continue;
        const int room = bx + bw - 2 - vx;  // cells for "‹ value ›"
        const std::string val = utf8_truncate(ln.value, static_cast<std::size_t>(std::max(0, room - 4)));
        int x = vx;
        x += p.put(x, y, "‹ ", on ? t.accent : t.faint);
        x += p.put(x, y, val, t.fg, std::nullopt, on);
        p.put(x, y, " ›", on ? t.accent : t.faint);
    }

    if (hint) {
        const int y = by + bh - 2;
        static const char* const keys[][2] = {{"↑↓", "row"}, {"←→", "change"}, {"o/esc", "close"}};
        int x = bx + 2;
        for (const auto& k : keys) {
            if (x + pu::width(k[0]) + pu::width(k[1]) + 1 > bx + bw - 2) break;
            x += p.put(x, y, k[0], t.accent, std::nullopt, true);
            x += p.put(x, y, std::string(" ") + k[1] + "  ", t.dim);
        }
    }
}

}  // namespace gp
