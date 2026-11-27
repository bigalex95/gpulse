// Port of the mockup's drawCPU.

#include "ui/panel_util.hpp"
#include "ui/panels.hpp"
#include "ui/widgets.hpp"
#include "core/format.hpp"

namespace gp {

namespace {

// "AMD Ryzen 7 7735HS with Radeon Graphics" -> "Ryzen 7 7735HS"; drops (R)/(TM).
std::string cpu_display_name(std::string m) {
    for (std::string_view junk : {"(R)", "(TM)", "(tm)"})
        for (auto pos = m.find(junk); pos != std::string::npos; pos = m.find(junk))
            m.erase(pos, junk.size());
    if (const auto pos = m.find(" with "); pos != std::string::npos) m.erase(pos);
    if (m.rfind("AMD ", 0) == 0) m.erase(0, 4);
    while (!m.empty() && m.back() == ' ') m.pop_back();
    return m;
}

}  // namespace

void draw_cpu(DrawCtx& c, Rect r) {
    const Theme& t = c.th;
    const CpuSample& cpu = c.snap.cpu;
    const int ncore = static_cast<int>(cpu.cores.size());

    std::string right = cpu_display_name(cpu.model);
    if (cpu.freq_ghz) right += (right.empty() ? "" : " · ") + pu::fixed(*cpu.freq_ghz, 1) + " GHz";
    // Only where the OS exposes it (Linux hwmon); hidden otherwise, never a fake 0°C.
    if (cpu.temp_c) right += (right.empty() ? "" : " · ") + pu::temp_text(*cpu.temp_c, c.cfg.temp_unit);
    const std::string bottom = ncore > 0 ? std::to_string(ncore) + " threads" : "";
    draw_box(c.p, r, t.border.cpu, t, "cpu", 1, right, bottom);

    const int x = r.x + 2, y = r.y + 1, w = r.w - 4, h = r.h - 2;
    // No cores = no CPU data yet (or no collector): box only, never a fake TOTAL 0%.
    if (w < 12 || h < 1 || ncore == 0) return;
    const double tot = cpu.total;
    draw_gauge(c.p, x, y, w, "TOTAL", tot, t.cpu, fmt_pct(tot), t, 6);
    const int avail = h - 1;
    if (avail <= 0) return;

    auto ceil_div = [](int a, int b) { return (a + b - 1) / b; };
    int ncol = std::clamp((w + 2) / 26, 1, 4), crow = ceil_div(ncore, ncol);
    while (avail - crow < 2 && ncol < 8 && (w + 2) / (ncol + 1) >= 14) {
        ++ncol;
        crow = ceil_div(ncore, ncol);
    }
    if (avail < crow) {  // too small: one-line core heat strip
        c.p.put(x, y + 1, "cores", t.dim);
        for (int i = 0; i < ncore && 6 + i * 2 < w; ++i)
            c.p.put(x + 6 + i * 2, y + 1, "█", t.cpu.at(pu::clamp01(cpu.cores[i])));
        return;
    }
    const int gh = avail - crow;
    if (gh >= 1)
        draw_graph(c.p, {x, y + 1, w, gh}, pu::samples(c.hist.cpu()), t.cpu, false, 1,
                   pu::braille(c));
    const int cw = (w + 2) / ncol - 2;
    for (int i = 0; i < ncore; ++i) {
        const int col = i / crow, row = i % crow;
        const int cx = x + col * (cw + 2), cy = y + 1 + gh + row;
        const double v = cpu.cores[i];
        const std::string vs = fmt_pct(v);
        c.p.put(cx, cy, pu::pad_end("C" + std::to_string(i), 4), t.dim);
        const int sw = cw - 4 - pu::width(vs) - 1;
        if (sw > 0) draw_spark(c.p, cx + 4, cy, sw, pu::samples(c.hist.core(i)), t.cpu);
        c.p.put(cx + cw - pu::width(vs), cy, vs, t.cpu.at(pu::clamp01(v)), std::nullopt, true);
    }
}

}  // namespace gp
