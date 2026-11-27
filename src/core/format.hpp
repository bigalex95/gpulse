#pragma once

#include <cstdint>
#include <string>

namespace gp {

// Percentage of a 0..1 value, right-aligned to width 4 ("  5%", "100%"); clamps to 0..1.
std::string fmt_pct(double v01);

// Bytes as GiB ("17.7G"); below 1 GiB as whole MiB ("317M").
std::string fmt_gib(double bytes, int decimals = 1);

// Byte rate: "92M/s", "5.6M/s", below 1 MiB/s as whole KiB/s ("640K/s", "0K/s").
std::string fmt_rate_bytes(double bytes_per_s);

// Byte rate shown as decimal bits: "2.4 Mbps", below 1 Mbps "316 Kbps".
std::string fmt_rate_bits(double bytes_per_s);

// Uptime as "1d 04:15", or "04:15" when under a day.
std::string fmt_uptime(std::uint64_t seconds);

}  // namespace gp
