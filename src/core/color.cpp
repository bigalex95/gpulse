#include "core/color.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace gp {

namespace {

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

double clamp01(double t) { return t > 0.0 ? (t < 1.0 ? t : 1.0) : 0.0; }  // NaN -> 0

std::uint8_t lerp_channel(std::uint8_t a, std::uint8_t b, double t) {
    const double v = a + (static_cast<double>(b) - a) * t;
    return static_cast<std::uint8_t>(std::clamp(std::floor(v + 0.5), 0.0, 255.0));
}

}  // namespace

std::optional<Rgb> parse_hex(std::string_view s) {
    if (s.size() != 7 || s[0] != '#') return std::nullopt;
    std::uint8_t ch[3];
    for (std::size_t i = 0; i < 3; ++i) {
        const int hi = hex_digit(s[1 + i * 2]);
        const int lo = hex_digit(s[2 + i * 2]);
        if (hi < 0 || lo < 0) return std::nullopt;
        ch[i] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    return Rgb{ch[0], ch[1], ch[2]};
}

Rgb mix(Rgb a, Rgb b, double t) {
    t = clamp01(t);
    return {lerp_channel(a.r, b.r, t), lerp_channel(a.g, b.g, t), lerp_channel(a.b, b.b, t)};
}

Rgb gradient(std::span<const Rgb> stops, double t) {
    if (stops.empty()) return {0, 0, 0};
    if (stops.size() == 1) return stops[0];
    t = clamp01(t);
    const double p = t * static_cast<double>(stops.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(p), stops.size() - 2);
    return mix(stops[i], stops[i + 1], p - static_cast<double>(i));
}

}  // namespace gp
