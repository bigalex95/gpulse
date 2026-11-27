// Port of the mockup's drawMem.

#include "ui/panel_util.hpp"
#include "ui/panels.hpp"
#include "ui/widgets.hpp"

namespace gp {

namespace {

struct MemRow {
    const char* label;
    double v;
    Gradient g;
    std::string value;
};

std::string g1(double gib) { return pu::fixed(gib, 1) + "G"; }

}  // namespace

void draw_mem(DrawCtx& c, Rect r) {
    const Theme& t = c.th;
    const MemSample& m = c.snap.mem;
    const double tot = pu::gib(static_cast<double>(m.total));
    draw_box(c.p, r, t.border.mem, t, "mem", 3, m.total ? pu::fixed(tot, 1) + " GiB" : "");
    const int x = r.x + 2, y = r.y + 1, w = r.w - 4, h = r.h - 2;
    if (w < 12 || h < 1 || m.total == 0) return;

    const double used = pu::gib(static_cast<double>(m.used));
    const double avail = pu::gib(static_cast<double>(m.available));
    const double cache = std::min(pu::gib(static_cast<double>(m.cached)), avail);
    const int uw = pu::js_round(used / tot * w), cw = pu::js_round(cache / tot * w);
    for (int i = 0; i < w; ++i)
        c.p.put(x + i, y, "█", i < uw ? t.mem.at((i + .5) / w) : (i < uw + cw ? t.cache : t.faint));

    std::vector<MemRow> rows;
    rows.push_back({"used", used / tot, t.mem, g1(used)});
    rows.push_back({"avail", avail / tot, t.cpu, g1(avail)});
    rows.push_back({"cache", cache / tot, Gradient{{t.cache, mix(t.cache, Rgb{255, 255, 255}, .3)}},
                    g1(cache)});
    if (m.commit_used && m.commit_limit && *m.commit_limit) {
        const double cu = pu::gib(static_cast<double>(*m.commit_used));
        const double cl = pu::gib(static_cast<double>(*m.commit_limit));
        rows.push_back({"commit", cu / cl, t.mem, pu::fixed(cu, 1) + "/" + g1(cl)});
    }
    if (m.swap_used && m.swap_total && *m.swap_total) {
        const double su = pu::gib(static_cast<double>(*m.swap_used));
        const double st = pu::gib(static_cast<double>(*m.swap_total));
        rows.push_back({"swap", su / st, t.mem, pu::fixed(su, 1) + "/" + g1(st)});
    }
    int yy = y + 1;
    for (const MemRow& q : rows) {
        if (yy >= y + h) break;
        draw_gauge(c.p, x, yy++, w, q.label, q.v, q.g, q.value, t, 7);
    }
    const int gh = y + h - yy;
    if (gh >= 2)
        draw_graph(c.p, {x, yy, w, gh}, pu::samples(c.hist.mem()), t.mem, false, 1, pu::braille(c));
}

}  // namespace gp
