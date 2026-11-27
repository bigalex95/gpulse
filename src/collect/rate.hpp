#pragma once

#include <cstdint>

namespace gp {

// Per-second rate of a monotonically increasing counter. Returns 0 when the counter
// went backwards (wrap, adapter reset) or the interval is not positive, so callers
// never see negative or huge spikes. Pass prev == cur on the first sample.
inline double counter_rate(uint64_t prev, uint64_t cur, double seconds) {
    if (seconds <= 0 || cur < prev) return 0;
    return static_cast<double>(cur - prev) / seconds;
}

}  // namespace gp
