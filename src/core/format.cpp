#include "core/format.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gp {

namespace {

constexpr double kKiB = 1024.0;
constexpr double kMiB = 1024.0 * kKiB;
constexpr double kGiB = 1024.0 * kMiB;

// NaN and negatives become 0.
double non_negative(double v) { return v > 0.0 ? v : 0.0; }

std::string fixed(double v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", std::clamp(decimals, 0, 9), v);
    return buf;
}

std::string whole(double v) { return fixed(std::round(v), 0); }

}  // namespace

std::string fmt_pct(double v01) {
    const double v = std::clamp(non_negative(v01), 0.0, 1.0);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%3d%%", static_cast<int>(std::lround(v * 100.0)));
    return buf;
}

std::string fmt_gib(double bytes, int decimals) {
    const double g = non_negative(bytes) / kGiB;
    if (g < 1.0) return whole(g * 1024.0) + "M";
    return fixed(g, decimals) + "G";
}

std::string fmt_rate_bytes(double bytes_per_s) {
    const double m = non_negative(bytes_per_s) / kMiB;
    if (m < 1.0) return whole(m * 1024.0) + "K/s";
    return fixed(m, m < 10.0 ? 1 : 0) + "M/s";
}

std::string fmt_rate_bits(double bytes_per_s) {
    const double mbit = non_negative(bytes_per_s) * 8.0 / 1e6;
    if (mbit < 1.0) return whole(mbit * 1000.0) + " Kbps";
    return fixed(mbit, 1) + " Mbps";
}

std::string fmt_uptime(std::uint64_t seconds) {
    const auto days = seconds / 86400;
    const auto hours = static_cast<unsigned>(seconds % 86400 / 3600);
    const auto minutes = static_cast<unsigned>(seconds % 3600 / 60);
    char buf[48];
    if (days > 0) {
        std::snprintf(buf, sizeof buf, "%llud %02u:%02u", static_cast<unsigned long long>(days), hours, minutes);
    } else {
        std::snprintf(buf, sizeof buf, "%02u:%02u", hours, minutes);
    }
    return buf;
}

}  // namespace gp
