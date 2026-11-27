// Port of the mockup's drawProcs.

#include "core/format.hpp"
#include "ui/panel_util.hpp"
#include "ui/panels.hpp"
#include "ui/widgets.hpp"

namespace gp {

namespace {

enum class Col { Pid, Name, Gpu, Eng, Bar, Pct, Mem };

struct Column {
    Col id;
    int x, w;
    bool right;
};

const char* head(Col c) {
    switch (c) {
        case Col::Pid: return "PID";
        case Col::Name: return "NAME";
        case Col::Gpu: return "GPU";
        case Col::Eng: return "ENGINE";
        case Col::Bar: return "USAGE";
        case Col::Pct: return "GPU%";
        case Col::Mem: return "VRAM";
    }
    return "";
}

double vram_gib(const GpuProc& p) { return p.vram ? pu::gib(static_cast<double>(*p.vram)) : 0.0; }

Rgb vendor_color(const Theme& t, const Snapshot& s, int gpu_index) {
    if (gpu_index < 0 || static_cast<std::size_t>(gpu_index) >= s.gpus.size()) return t.fg;
    switch (s.gpus[static_cast<std::size_t>(gpu_index)].vendor) {
        case GpuVendor::Nvidia: return t.nv;
        case GpuVendor::Amd: return t.amd;
        case GpuVendor::Intel: return t.intel;
        default: return t.fg;
    }
}

}  // namespace

void draw_procs(DrawCtx& c, Rect r) {
    const Theme& t = c.th;
    std::vector<const GpuProc*> list;
    for (const GpuProc& p : c.snap.gpu_procs)
        if (p.util > .003 || vram_gib(p) > .05) list.push_back(&p);
    std::stable_sort(list.begin(), list.end(), [](const GpuProc* a, const GpuProc* b) {
        if (a->util != b->util) return a->util > b->util;
        return vram_gib(*a) > vram_gib(*b);
    });
    const int count = static_cast<int>(list.size());
    draw_box(c.p, r, t.border.procs, t, "gpu processes", 5, "sort: gpu% ▼",
             std::to_string(count) + " active");
    const int x = r.x + 2, y = r.y + 1, w = r.w - 4, h = r.h - 2;
    if (w < 20 || h < 1) return;
    c.ui.selected_proc = std::clamp(c.ui.selected_proc, 0, std::max(0, count - 1));

    bool eng = true, bar = true;
    auto fixed = [&] { return 7 + 6 + (eng ? 14 : 0) + (bar ? 11 : 0) + 5 + 7; };
    if (w - fixed() < 10) eng = false;
    if (w - fixed() < 10) bar = false;
    const int name_w = w - fixed();
    std::vector<Column> cols;
    int cx = x;
    auto col = [&](Col id, int wd, bool right) {
        cols.push_back({id, cx, wd, right});
        cx += wd;
    };
    col(Col::Pid, 7, false);
    col(Col::Name, name_w, false);
    col(Col::Gpu, 6, false);
    if (eng) col(Col::Eng, 14, false);
    if (bar) col(Col::Bar, 11, false);
    col(Col::Pct, 5, true);
    col(Col::Mem, 7, true);
    for (const Column& k : cols) {
        const std::string txt = head(k.id);
        c.p.put(k.right ? k.x + k.w - pu::width(txt) : k.x, y, txt, t.dim, std::nullopt, true);
    }

    for (int i = 0; i < count && i + 1 < h; ++i) {
        const GpuProc& p = *list[static_cast<std::size_t>(i)];
        const int yy = y + 1 + i;
        const bool sel = i == c.ui.selected_proc;
        if (sel) c.p.set_bg(x - 1, yy, w + 2, t.sel);
        const std::optional<Rgb> bg = sel ? std::optional<Rgb>(t.sel) : std::nullopt;
        for (const Column& k : cols) {
            std::string txt;
            Rgb fg = t.fg;
            bool bold = false;
            switch (k.id) {
                case Col::Pid:
                    txt = std::to_string(p.pid);
                    fg = t.dim;
                    break;
                case Col::Name:
                    txt = utf8_truncate(p.name.empty() ? "pid " + std::to_string(p.pid) : p.name,
                                        static_cast<std::size_t>(std::max(k.w - 1, 0)));
                    fg = sel ? t.title : t.fg;
                    bold = sel;
                    break;
                case Col::Gpu:
                    txt = gpu_tag(c.snap, p.gpu_index);
                    fg = vendor_color(t, c.snap, p.gpu_index);
                    bold = true;
                    break;
                case Col::Eng:
                    txt = utf8_truncate(p.engine, 13);
                    fg = t.dim;
                    break;
                case Col::Bar:
                    draw_meter(c.p, k.x, yy, 9, p.util, t.gpu, t);
                    continue;
                case Col::Pct:
                    txt = fmt_pct(p.util);
                    fg = t.gpu.at(pu::clamp01(p.util));
                    bold = true;
                    break;
                case Col::Mem:
                    if (p.vram) txt = fmt_gib(static_cast<double>(*p.vram));
                    break;
            }
            c.p.put(k.right ? k.x + k.w - pu::width(txt) : k.x, yy, txt, fg, bg, bold);
        }
    }
}

}  // namespace gp
