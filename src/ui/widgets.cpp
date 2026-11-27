#include "ui/widgets.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <string>

#include "core/utf8.hpp"

namespace gp {

namespace {

using ll = long long;

double clamp01(double v) { return v != v ? 0.0 : std::clamp(v, 0.0, 1.0); }

// JS Math.round (half up).
ll js_round(double v) { return static_cast<ll>(std::floor(v + 0.5)); }

// put() with 64-bit coordinates: anything outside int range is off-screen anyway.
ll put(Painter& p, ll x, ll y, std::string_view s, Rgb fg, std::optional<Rgb> bg = {},
       bool bold = false) {
    if (x < INT_MIN || x > INT_MAX || y < INT_MIN || y > INT_MAX)
        return static_cast<ll>(utf8_width(s));
    return p.put(static_cast<int>(x), static_cast<int>(y), s, fg, bg, bold);
}

// Visible index range [lo, hi) of a run of n cells starting at origin on an axis of size lim.
struct Span {
    ll lo, hi;
};
Span visible(ll origin, ll n, ll lim) {
    return {std::max<ll>(0, -origin), std::min<ll>(n, lim - origin)};
}

// Horizontal line of w cells: first, mid..., last.
void hline(Painter& p, ll x, ll y, ll w, const char* first, const char* mid, const char* last,
           Rgb c) {
    if (y < 0 || y >= p.rows()) return;
    const auto [lo, hi] = visible(x, w, p.cols());
    for (ll i = lo; i < hi; ++i)
        put(p, x + i, y, i == 0 ? first : (i == w - 1 ? last : mid), c);
}

const char* const SUP[] = {"", "¹", "²", "³", "⁴", "⁵"};
const char* const BL[] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
const unsigned BL_L[] = {0x01, 0x02, 0x04, 0x40};
const unsigned BL_R[] = {0x08, 0x10, 0x20, 0x80};

std::string braille(unsigned bits) {
    const unsigned cp = 0x2800 + bits;  // U+2800..U+28FF, 3-byte UTF-8
    std::string s(3, '\0');
    s[0] = static_cast<char>(0xE0 | (cp >> 12));
    s[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s[2] = static_cast<char>(0x80 | (cp & 0x3F));
    return s;
}

}  // namespace

void draw_box(Painter& p, Rect r, Rgb c, const Theme& t, std::string_view title, int num,
              std::string_view right, std::string_view bottom) {
    const ll x = r.x, y = r.y, w = r.w, h = r.h;
    if (w < 6 || h < 2) return;
    hline(p, x, y, w, "╭", "─", "╮", c);
    {
        const auto [lo, hi] = visible(y, h - 1, p.rows());
        for (ll i = std::max<ll>(lo, 1); i < hi; ++i) {
            put(p, x, y + i, "│", c);
            put(p, x + w - 1, y + i, "│", c);
        }
    }
    hline(p, x, y + h - 1, w, "╰", "─", "╯", c);

    ll px = x + 2;
    px += put(p, px, y, "┤", c);
    px += put(p, px, y, (num >= 0 && num <= 5) ? SUP[num] : "", mix(c, Rgb{255, 255, 255}, .35),
              std::nullopt, true);
    px += put(p, px, y, title, t.title, std::nullopt, true);
    px += put(p, px, y, "├", c);
    const ll room = w - (px - x) - 4;
    const ll rl = static_cast<ll>(utf8_width(right));
    if (!right.empty() && rl + 2 <= room) {
        const ll rx = x + w - 3 - rl;
        put(p, rx - 1, y, "┤", c);
        put(p, rx, y, right, t.fg);
        put(p, rx + rl, y, "├", c);
    }
    const ll bl = static_cast<ll>(utf8_width(bottom));
    if (!bottom.empty() && bl + 6 <= w) {
        const ll rx = x + w - 3 - bl;
        put(p, rx - 1, y + h - 1, "┤", c);
        put(p, rx, y + h - 1, bottom, t.dim);
        put(p, rx + bl, y + h - 1, "├", c);
    }
}

void draw_meter(Painter& p, int x, int y, int w, double v, const Gradient& g, const Theme& t) {
    if (w <= 0 || y < 0 || y >= p.rows()) return;
    const ll n = js_round(clamp01(v) * w);
    const auto [lo, hi] = visible(x, w, p.cols());
    for (ll i = lo; i < hi; ++i)
        put(p, ll{x} + i, y, "■", i < n ? g.at((i + .5) / w) : t.faint);
}

void draw_spark(Painter& p, int x, int y, int w, std::span<const double> data, const Gradient& g,
                double scale) {
    if (w <= 0 || y < 0 || y >= p.rows()) return;
    if (scale == 0 || scale != scale) scale = 1;
    const std::size_t dlen = std::min<std::size_t>(data.size(), static_cast<std::size_t>(w));
    const auto d = data.subspan(data.size() - dlen);
    const ll start = ll{x} + (w - static_cast<ll>(dlen));
    const auto [lo, hi] = visible(start, static_cast<ll>(dlen), p.cols());
    for (ll i = lo; i < hi; ++i) {
        const double n = clamp01(d[static_cast<std::size_t>(i)] / scale);
        const int k = std::min(7, static_cast<int>(std::floor(n * 8)));
        put(p, start + i, y, BL[k], g.at(n));
    }
}

void draw_graph(Painter& p, Rect r, std::span<const double> data, const Gradient& g, bool inverted,
                double scale, bool braille_style) {
    const ll x = r.x, y = r.y, w = r.w, h = r.h;
    if (w < 1 || h < 1) return;
    if (scale == 0 || scale != scale) scale = 1;
    const auto cols = visible(x, w, p.cols());
    const auto rows = visible(y, h, p.rows());
    if (cols.lo >= cols.hi || rows.lo >= rows.hi) return;

    const ll per = braille_style ? 2 : 1;  // samples per cell
    const ll n = w * per;
    const std::size_t dlen = static_cast<std::size_t>(std::min<ll>(static_cast<ll>(data.size()), n));
    const auto d = data.subspan(data.size() - dlen);
    const ll off = n - static_cast<ll>(dlen);
    auto val = [&](ll i) {
        const ll j = i - off;
        return j < 0 ? 0.0 : clamp01(d[static_cast<std::size_t>(j)] / scale);
    };
    const ll H = h * (braille_style ? 4 : 8);
    auto hgt = [&](double v) -> ll { return v <= 0.004 ? 0 : std::max<ll>(1, js_round(v * H)); };

    for (ll cx = cols.lo; cx < cols.hi; ++cx) {
        if (braille_style) {
            const ll ha = hgt(val(cx * 2)), hb = hgt(val(cx * 2 + 1));
            for (ll rr = rows.lo; rr < rows.hi; ++rr) {
                unsigned bits = 0;
                for (int k = 0; k < 4; ++k) {
                    const ll gi = rr * 4 + k;
                    if (inverted) {
                        if (gi < ha) bits |= BL_L[k];
                        if (gi < hb) bits |= BL_R[k];
                    } else {
                        if (gi >= H - ha) bits |= BL_L[k];
                        if (gi >= H - hb) bits |= BL_R[k];
                    }
                }
                if (!bits) continue;
                const double level = inverted ? (rr + .5) / h : 1 - (rr + .5) / h;
                put(p, x + cx, y + rr, braille(bits), g.at(level));
            }
        } else {
            const ll hv = hgt(val(cx));
            for (ll rr = rows.lo; rr < rows.hi; ++rr) {
                const ll from_edge = inverted ? rr : h - 1 - rr;
                const ll fill = std::clamp<ll>(hv - from_edge * 8, 0, 8);
                if (!fill) continue;
                const char* glyph = inverted ? (fill == 8 ? "█" : (fill >= 4 ? "▀" : "▔"))
                                             : BL[fill - 1];
                const double level = inverted ? (rr + .5) / h : 1 - (rr + .5) / h;
                put(p, x + cx, y + rr, glyph, g.at(level));
            }
        }
    }
}

void draw_gauge(Painter& p, int x, int y, int w, std::string_view label, double v,
                const Gradient& g, std::string_view value, const Theme& t, int label_w) {
    if (y < 0 || y >= p.rows()) return;
    const ll lw = static_cast<ll>(utf8_width(label));
    put(p, x, y, label, t.fg);
    {  // label.padEnd(label_w), padding only where visible
        const auto [lo, hi] = visible(ll{x} + lw, ll{label_w} - lw, p.cols());
        for (ll i = lo; i < hi; ++i) put(p, ll{x} + lw + i, y, " ", t.fg);
    }
    const ll vl = static_cast<ll>(utf8_width(value));
    const ll mw = ll{w} - label_w - vl - 1;
    const ll mx = ll{x} + label_w;
    if (mw > 2 && mx >= INT_MIN && mx <= INT_MAX)
        draw_meter(p, static_cast<int>(mx), y, static_cast<int>(std::min<ll>(mw, INT_MAX)), v, g, t);
    put(p, ll{x} + w - vl, y, value, g.at(clamp01(v)), std::nullopt, true);
}

}  // namespace gp
