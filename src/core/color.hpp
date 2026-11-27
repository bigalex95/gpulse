#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace gp {

struct Rgb {
    std::uint8_t r, g, b;
    bool operator==(const Rgb&) const = default;
};

// Parses "#rrggbb" (case-insensitive). Anything else yields nullopt.
std::optional<Rgb> parse_hex(std::string_view s);

// Linear blend a -> b at t (clamped to 0..1), channels rounded half up.
Rgb mix(Rgb a, Rgb b, double t);

// Colour at t (clamped to 0..1) across equally spaced stops. One stop -> that stop.
// Empty span -> black.
Rgb gradient(std::span<const Rgb> stops, double t);

}  // namespace gp
