#include "ui/dashboard.hpp"

#include "ui/layout.hpp"
#include "ui/options.hpp"
#include "ui/panel_util.hpp"

namespace gp {

void draw_dashboard(DrawCtx& c) {
    draw_header(c);
    const auto rects = compute_layout(c.p.cols(), c.p.rows(), c.cfg.visible, c.cfg.panel_order);
    auto draw = [&](PanelId id, void (*fn)(DrawCtx&, Rect)) {
        if (const auto it = rects.find(id); it != rects.end()) fn(c, it->second);
    };
    draw(PanelId::Cpu, draw_cpu);
    draw(PanelId::Gpu, draw_gpu);
    draw(PanelId::Mem, draw_mem);
    draw(PanelId::Io, draw_io);
    draw(PanelId::Procs, draw_procs);
    bool any = false;
    for (bool v : c.cfg.visible) any = any || v;
    if (!any)
        c.p.put(pu::floor_div(c.p.cols(), 2) - 14, pu::floor_div(c.p.rows(), 2),
                "all panels hidden — press 1-5", c.th.dim);
    draw_footer(c);
    if (c.ui.options_open) draw_options(c);
}

}  // namespace gp
