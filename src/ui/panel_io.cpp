// Port of the mockup's drawIO.

#include <algorithm>

#include "core/format.hpp"
#include "ui/panel_util.hpp"
#include "ui/panels.hpp"
#include "ui/widgets.hpp"

namespace gp {

namespace {

constexpr double kMinScale = 0.01 * 1e6 / 8;  // mockup's .01 Mbps floor, in bytes/s

double recent_max(const std::vector<double>& d, int n) {
    double m = kMinScale;
    const std::size_t from = d.size() > static_cast<std::size_t>(n) ? d.size() - n : 0;
    for (std::size_t i = from; i < d.size(); ++i) m = std::max(m, d[i]);
    return m;
}

constexpr int kDiskLabelMax = 8;  // glyphs; longer labels are truncated

// Short disk label: "/" for root, a Windows drive ("C:") unchanged, otherwise the last
// path component ("/mnt/backup" -> "backup", "/System/Volumes/Data" -> "Data").
std::string disk_label(const std::string& name) {
    if (name == "/" || name.empty()) return name;
    if (name.size() == 2 && name[1] == ':') return name;
    std::string_view s = name;
    while (s.size() > 1 && s.back() == '/') s.remove_suffix(1);
    const auto slash = s.rfind('/');
    if (slash != std::string_view::npos && slash + 1 < s.size()) s.remove_prefix(slash + 1);
    return utf8_truncate(std::string(s), kDiskLabelMax);
}

}  // namespace

void draw_io(DrawCtx& c, Rect r) {
    const Theme& t = c.th;
    const auto& net = c.snap.net;
    std::string right;
    if (net) right = net->iface + (net->iface.empty() || net->ip.empty() ? "" : " ") + net->ip;
    draw_box(c.p, r, t.border.io, t, "io", 4, right);
    const int x = r.x + 2, y = r.y + 1, w = r.w - 4, h = r.h - 2;
    if (w < 14 || h < 1) return;

    // Label column fits the longest shown label (capped), never narrower than the
    // original 4 cells (3-glyph label + gap), so "C:" layouts are unchanged.
    int label_w = 4;
    for (const DiskSample& d : c.snap.disks)
        if (d.total != 0) label_w = std::max(label_w, pu::width(disk_label(d.name)) + 1);

    int yy = y;
    const int end = y + h;
    for (const DiskSample& d : c.snap.disks) {
        if (yy >= end) break;
        if (d.total == 0) continue;  // no size known: hide the disk rather than show 0/0G
        const double v = d.used_frac ? std::clamp(*d.used_frac, 0.0, 1.0)
                                     : static_cast<double>(d.used) / static_cast<double>(d.total);
        const std::string val = std::to_string(pu::js_round(v * 100)) + "% " +
                                std::to_string(pu::js_round(pu::gib(static_cast<double>(d.used)))) +
                                "/" +
                                std::to_string(pu::js_round(pu::gib(static_cast<double>(d.total)))) +
                                "G";
        draw_gauge(c.p, x, yy++, w, disk_label(d.name), v, t.disk, val, t, label_w);
        if (h >= 8 && yy < end && (d.read_bps || d.write_bps)) {
            // Starts under the gauge (x + label_w); read takes 17 cells: arrow, gap,
            // 14-cell text, gap.
            const int sx = x + label_w;
            if (d.read_bps) {
                c.p.put(sx, yy, "▼", t.net.at(0));
                c.p.put(sx + 2, yy, pu::pad_end("read " + fmt_rate_bytes(*d.read_bps), 14), t.fg);
            }
            if (d.write_bps) {
                c.p.put(sx + 17, yy, "▲", t.net_up.at(0));
                c.p.put(sx + 19, yy, "write " + fmt_rate_bytes(*d.write_bps), t.fg);
            }
            ++yy;
        }
    }
    if (!net) return;

    const int net_rows = std::min(2, end - yy);
    const int gh = end - yy - net_rows;
    const std::vector<double> down = pu::samples(c.hist.net_rx()), up = pu::samples(c.hist.net_tx());
    const double dmax = recent_max(down, w * 2), umax = recent_max(up, w * 2);
    if (gh >= 3) {
        c.p.put(x, yy, pu::repeat("┄", w), t.faint);
        const int top = gh / 2, bot = gh - 1 - top;  // ceil((gh-1)/2)
        draw_graph(c.p, {x, yy + 1, w, top}, down, t.net, false, dmax, pu::braille(c));
        draw_graph(c.p, {x, yy + 1 + top, w, bot}, up, t.net_up, true, umax, pu::braille(c));
        yy += gh;
    }
    struct Line {
        const char* arrow;
        const std::vector<double>* data;
        const Gradient* g;
        const char* label;
        double now, scale;
    };
    const Line lines[] = {{"▼", &down, &t.net, "down", net->rx_bps, dmax},
                          {"▲", &up, &t.net_up, "up", net->tx_bps, umax}};
    for (int i = 0; i < net_rows; ++i) {
        const Line& l = lines[i];
        const std::string txt = pu::pad_end(l.label, 5) + fmt_rate_bits(l.now);
        c.p.put(x, yy, l.arrow, l.g->at(0), std::nullopt, true);
        c.p.put(x + 2, yy, txt, t.fg);
        const int sw = w - 2 - pu::width(txt) - 2;
        if (sw > 3 && gh < 3) draw_spark(c.p, x + w - sw, yy, sw, *l.data, *l.g, l.scale);
        ++yy;
    }
}

}  // namespace gp
