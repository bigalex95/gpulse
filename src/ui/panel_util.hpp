#pragma once

// Small helpers shared by the panel ports (internal to src/ui).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "core/ring_buffer.hpp"
#include "core/utf8.hpp"
#include "ui/panels.hpp"

namespace gp::pu {

inline double clamp01(double v) { return v != v ? 0.0 : std::clamp(v, 0.0, 1.0); }

// JS Math.round (half up) and Math.floor(a / b) for ints.
inline int js_round(double v) { return static_cast<int>(std::floor(v + 0.5)); }
inline int floor_div(int a, int b) {
    return static_cast<int>(std::floor(static_cast<double>(a) / b));
}

inline int width(std::string_view s) { return static_cast<int>(utf8_width(s)); }

// v.toFixed(decimals)
inline std::string fixed(double v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

inline double gib(double bytes) { return bytes / (1024.0 * 1024.0 * 1024.0); }

inline std::string repeat(std::string_view glyph, int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += glyph;
    return s;
}

// s.padEnd(n) in glyphs.
inline std::string pad_end(std::string s, int n) {
    const int w = width(s);
    if (w < n) s.append(static_cast<std::size_t>(n - w), ' ');
    return s;
}

inline std::vector<double> samples(const RingBuffer<double>& rb) { return rb.last(rb.size()); }

// "54°C" / "129°F" (rounded half up).
inline std::string temp_text(double c, Config::TempUnit u) {
    if (u == Config::TempUnit::F) return std::to_string(js_round(c * 9 / 5 + 32)) + "°F";
    return std::to_string(js_round(c)) + "°C";
}

inline bool braille(const DrawCtx& c) { return c.cfg.graph_style == Config::GraphStyle::Braille; }

}  // namespace gp::pu
