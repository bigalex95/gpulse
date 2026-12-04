// Port of the mockup's drawGPU, generalised to optional metrics and any number of
// secondary GPUs (one footer line each).

#include <charconv>

#include "core/format.hpp"
#include "ui/panel_util.hpp"
#include "ui/panels.hpp"
#include "ui/widgets.hpp"

namespace gp {

std::vector<std::size_t> gpu_order(const Config& cfg, const Snapshot& snap) {
    const std::size_t n = snap.gpus.size();
    std::size_t primary = 0;  // auto: first discrete GPU, else the first one
    for (std::size_t i = 0; i < n; ++i)
        if (!snap.gpus[i].integrated) {
            primary = i;
            break;
        }
    if (!cfg.gpu.empty() && cfg.gpu != "auto") {  // an index in range wins; otherwise auto
        std::size_t idx = 0;
        const char* b = cfg.gpu.data();
        const char* e = b + cfg.gpu.size();
        const auto res = std::from_chars(b, e, idx);
        if (res.ec == std::errc{} && res.ptr == e && idx < n) primary = idx;
    }
    std::vector<std::size_t> out;
    if (n == 0) return out;
    out.push_back(primary);
    for (std::size_t i = 0; i < n; ++i)
        if (i != primary) out.push_back(i);
    return out;
}

std::string gpu_display_name(const std::string& name) {
    std::string s = name;
    for (std::string_view pre : {"NVIDIA ", "AMD "})
        if (s.rfind(pre, 0) == 0) s.erase(0, pre.size());
    for (std::string_view suf : {" GPU", " Graphics"})
        if (s.size() > suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0)
            s.erase(s.size() - suf.size());
    return s;
}

std::string gpu_tag(const Snapshot& snap, int gpu_index) {
    if (gpu_index >= 0 && static_cast<std::size_t>(gpu_index) < snap.gpus.size()) {
        const std::string& name = snap.gpus[static_cast<std::size_t>(gpu_index)].name;
        std::size_t i = 0;
        while (i < name.size()) {
            while (i < name.size() && name[i] == ' ') ++i;
            std::size_t j = i;
            while (j < name.size() && name[j] != ' ') ++j;
            const std::string word = name.substr(i, j - i);
            if (word.find_first_of("0123456789") != std::string::npos)
                return utf8_truncate(word, 5);
            i = j;
        }
    }
    return "gpu" + std::to_string(gpu_index);
}

namespace {

struct GaugeRow {
    const char* label;
    double v;
    const Gradient* g;
    std::string value;
};

std::string bottom_label(const GpuSample& g) {
    if (g.asleep) return "asleep";
    std::string out;
    if (g.pstate) out = "P" + std::to_string(*g.pstate);
    std::string clk;
    if (g.clock_core_mhz && g.clock_mem_mhz)
        clk = std::to_string(*g.clock_core_mhz) + " / " + std::to_string(*g.clock_mem_mhz) + " MHz";
    else if (g.clock_core_mhz)
        clk = std::to_string(*g.clock_core_mhz) + " MHz";
    if (!clk.empty()) out += (out.empty() ? "" : " · ") + clk;
    return out;
}

std::string secondary_label(const GpuSample& g, std::size_t idx) {
    return g.integrated ? "iGPU " : pu::pad_end("GPU" + std::to_string(idx), 4) + " ";
}

// One footer line for a secondary GPU (mockup's iGPU row).
void secondary_line(DrawCtx& c, int x, int ry, int w, std::size_t idx) {
    const Theme& t = c.th;
    const GpuSample& g = c.snap.gpus[idx];
    const std::string lab = secondary_label(g, idx);
    if (g.asleep) {
        c.p.put(x, ry, lab, t.fg);
        c.p.put(x + pu::width(lab), ry, "asleep", t.dim);
        return;
    }
    const std::string val = g.util ? fmt_pct(*g.util) : "";
    std::string shared;
    if (g.shared_used) shared = "  shared " + fmt_gib(static_cast<double>(*g.shared_used));
    else if (g.vram_used) shared = "  vram " + fmt_gib(static_cast<double>(*g.vram_used));
    const int sw = std::min(24, static_cast<int>(std::floor(w * .3)));
    const int lw = pu::width(lab), vw = pu::width(val);
    const int mw = g.util ? w - lw - vw - pu::width(shared) - sw - 3 : -1;
    c.p.put(x, ry, lab, t.fg);
    if (g.util && mw > 2) draw_meter(c.p, x + lw, ry, mw, *g.util, t.gpu, t);
    const int vx = g.util ? x + lw + std::max(mw, 0) + 1 : x + lw;
    if (g.util) c.p.put(vx, ry, val, t.gpu.at(pu::clamp01(*g.util)), std::nullopt, true);
    c.p.put(vx + vw, ry, shared, t.dim);
    const auto& hist = c.hist.gpu_util(idx);
    if (g.util && sw > 3 && hist.size()) draw_spark(c.p, x + w - sw, ry, sw, pu::samples(hist), t.gpu);
}

}  // namespace

void draw_gpu(DrawCtx& c, Rect r) {
    const Theme& t = c.th;
    const auto order = gpu_order(c.cfg, c.snap);
    if (order.empty()) {
        draw_box(c.p, r, t.border.gpu, t, "gpu", 2);
        // Before the first sample "no GPU" would be a guess: box only.
        if (c.ui.have_sample && r.w - 4 >= 14 && r.h - 2 >= 1) c.p.put(r.x + 2, r.y + 1, "no GPU", t.dim);
        return;
    }
    const std::size_t gi = order[0];
    const GpuSample& g = c.snap.gpus[gi];
    draw_box(c.p, r, t.border.gpu, t, "gpu", 2, gpu_display_name(g.name), bottom_label(g));
    const int x = r.x + 2, y = r.y + 1, w = r.w - 4, h = r.h - 2;
    if (w < 14 || h < 1) return;

    const bool has_vram = g.vram_used && g.vram_total && *g.vram_total > 0;
    std::vector<GaugeRow> gauges;
    if (g.util) gauges.push_back({"GPU", *g.util, &t.gpu, fmt_pct(*g.util)});
    if (has_vram) {
        const double used = pu::gib(static_cast<double>(*g.vram_used));
        const double tot = pu::gib(static_cast<double>(*g.vram_total));
        gauges.push_back({"VRAM", used / tot, &t.vram, pu::fixed(used, 1) + "/" + pu::fixed(tot, 1) + "G"});
    }
    if (g.temp_c)
        gauges.push_back({"TEMP", (*g.temp_c - 30) / 60, &t.temp, pu::temp_text(*g.temp_c, c.cfg.temp_unit)});
    if (g.power_w) {  // scale: the board's enforced limit when known, else 80 W
        const double scale = g.power_limit_w && *g.power_limit_w > 0 ? *g.power_limit_w : 80.0;
        gauges.push_back({"PWR", *g.power_w / scale, &t.pwr, pu::fixed(*g.power_w, 1) + " W"});
    }

    if (g.asleep) gauges.clear();
    const int n = static_cast<int>(gauges.size());
    const bool two = w >= 54;
    const int gw = two ? (w - 3) / 2 : w;
    const int rows = g.asleep ? 1 : (two ? (n + 1) / 2 : n);  // asleep: one row for the notice
    for (int i = 0; i < n; ++i) {
        const int col = two ? i % 2 : 0, row = two ? i / 2 : i;
        const GaugeRow& q = gauges[static_cast<std::size_t>(i)];
        if (row < h) draw_gauge(c.p, x + col * (gw + 3), y + row, gw, q.label, q.v, *q.g, q.value, t);
    }
    if (g.asleep) c.p.put(x, y, utf8_truncate("asleep · power saving", static_cast<std::size_t>(w)), t.dim);

    const int ns = static_cast<int>(order.size()) - 1;
    const int ig_rows = ns == 0 ? 0 : (h >= rows + 6 + ns ? ns + 1 : (h >= rows + 2 + ns ? ns : 0));
    const int gh = h - rows - ig_rows;
    if (gh >= 2) {
        const int top = has_vram ? (gh + 1) / 2 : gh, bot = gh - top;
        draw_graph(c.p, {x, y + rows, w, top}, pu::samples(c.hist.gpu_util(gi)), t.gpu, false, 1,
                   pu::braille(c));
        if (bot)
            draw_graph(c.p, {x, y + rows + top, w, bot}, pu::samples(c.hist.gpu_vram(gi)), t.vram,
                       true, 1, pu::braille(c));
        if (g.util) c.p.put(x, y + rows, "util", t.dim);
        if (bot) c.p.put(x, y + rows + gh - 1, "vram", t.dim);
    }
    if (ig_rows) {
        if (ig_rows == ns + 1) {
            const int iy = y + h - ig_rows;
            std::string label;
            for (std::size_t k = 1; k < order.size(); ++k) {
                const GpuSample& s = c.snap.gpus[order[k]];
                const std::string kind = s.integrated ? "iGPU" : "GPU" + std::to_string(order[k]);
                label += " " + gpu_display_name(s.name) + " · " + kind + " ";
            }
            c.p.put(x, iy, pu::repeat("┄", w), t.faint);
            c.p.put(x + 1, iy, utf8_truncate(label, static_cast<std::size_t>(std::max(w - 2, 0))),
                    mix(t.border.gpu, t.fg, .4));
        }
        for (int k = 0; k < ns; ++k)
            secondary_line(c, x, y + h - ns + k, w, order[static_cast<std::size_t>(k) + 1]);
    }
}

}  // namespace gp
