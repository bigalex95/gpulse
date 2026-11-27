// Ports of the mockup's drawHeader and drawFooter.

#include <ctime>

#include "app_info.hpp"
#include "core/format.hpp"
#include "ui/panel_util.hpp"
#include "ui/panels.hpp"

namespace gp {

namespace {

std::string local_clock() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof buf, "%H:%M:%S", &tm);
    return buf;
}

}  // namespace

void draw_header(DrawCtx& c) {
    const Theme& t = c.th;
    Painter& p = c.p;
    const int W = p.cols();
    const bool on = c.ui.tick % 2 == 0;
    p.put(1, 0, "●", on ? t.accent : mix(t.accent, t.bg, .6));
    p.put(3, 0, kAppName, t.title, std::nullopt, true);
    const std::string clock = c.ui.clock ? *c.ui.clock : local_clock();
    p.put(pu::floor_div(W - 8, 2), 0, clock, t.title, std::nullopt, true);

    struct Seg {
        std::string txt;
        Rgb col;
    };
    std::vector<Seg> right;
    if (c.snap.uptime_s > 0) right.push_back({"up " + fmt_uptime(c.snap.uptime_s), t.dim});  // 0 = unknown
    if (c.snap.battery) {
        right.push_back({right.empty() ? "BAT " : "  BAT ", t.dim});
        right.push_back({std::to_string(c.snap.battery->percent) + "%", t.fg});
    }
    right.push_back({right.empty() ? "⟳ " : "  ⟳ ", t.dim});
    right.push_back({std::to_string(c.cfg.interval_ms) + "ms", t.fg});
    int total = 0;
    for (const Seg& s : right) total += pu::width(s.txt);
    int rx = W - 1 - total;
    if (rx > 12 + 8)
        for (const Seg& s : right) rx += p.put(rx, 0, s.txt, s.col);
}

void draw_footer(DrawCtx& c) {
    const Theme& t = c.th;
    Painter& p = c.p;
    const int W = p.cols(), y = p.rows() - 1;
    static const char* const keys[][2] = {
        {"q", "quit"}, {"+/-", "interval"}, {"t", "theme"}, {"1-5", "panels"}, {"↑↓", "select"},
        {"o", "options"}};
    int x = 1;
    for (const auto& k : keys) {
        if (x + pu::width(k[0]) + pu::width(k[1]) + 3 > W) break;
        x += p.put(x, y, k[0], t.accent, std::nullopt, true);
        x += p.put(x, y, std::string(" ") + k[1] + "   ", t.dim);
    }

    std::string hidden;
    for (PanelId id : kAllPanels)
        if (!c.cfg.visible[static_cast<std::size_t>(id)])
            hidden += (hidden.empty() ? "hidden: " : " ") + std::string(to_string(id));
    const int hw = pu::width(hidden);

    if (!c.ui.warnings.empty()) {  // newest warning right-aligned, hidden list to its left
        const std::string& warn = c.ui.warnings.front();
        const int room = W - 1 - x - 2;
        const int room_both = hidden.empty() ? room : room - hw - 2;
        const bool both = !hidden.empty() && room_both >= std::min(pu::width(warn), 12);
        const int wroom = both || hidden.empty() ? room_both : room;
        if (wroom >= 4) {
            const std::string txt = utf8_truncate(warn, static_cast<std::size_t>(wroom));
            const int wx = W - 1 - pu::width(txt);
            p.put(wx, y, txt, t.temp.at(1));
            if (both) p.put(wx - 2 - hw, y, hidden, t.dim);
            return;
        }
    }
    if (!hidden.empty() && x + hw + 2 < W) p.put(W - hw - 1, y, hidden, t.dim);
}

}  // namespace gp
