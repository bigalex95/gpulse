#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/snapshot.hpp"

// Portable helpers for the macOS system collector (src/collect/mac/sys_mac.cpp).
// Pure functions, compiled and tested on every OS.
namespace gp::macstat {

// Page counts from host_statistics64(HOST_VM_INFO64) plus the page size.
// internal = internal_page_count, purgeable = purgeable_count, wired = wire_count,
// compressor = compressor_page_count, external = external_page_count.
struct VmCounts {
    uint64_t page_size = 0, internal = 0, purgeable = 0, wired = 0, compressor = 0, external = 0;
};

// Memory split as Activity Monitor shows it:
//   used      = (internal - purgeable + wired + compressor) * page   ("Memory Used")
//   cached    = (external + purgeable) * page                         ("Cached Files")
//   available = total - used
// Inconsistent counts are clamped (used never exceeds total, nothing underflows).
// Swap/commit fields stay empty.
MemSample mem_from_vm(uint64_t total, const VmCounts& vm);

// A mount is listed when it is local, not flagged MNT_DONTBROWSE, and is either the
// root volume or under /Volumes/ (hides the sealed-system /System/Volumes/* helpers).
bool mount_visible(bool local, bool dont_browse, std::string_view mount);

// One CPU's tick counters from host_processor_info(PROCESSOR_CPU_LOAD_INFO)
// (cpu_ticks[CPU_STATE_USER/SYSTEM/IDLE/NICE]). The kernel counters are 32-bit and wrap.
struct CpuTicks {
    uint32_t user = 0, system = 0, idle = 0, nice = 0;
};

struct CpuLoad {
    double total = 0;           // busy fraction over all CPUs, [0, 1]
    std::vector<double> cores;  // per CPU, [0, 1]
};

// Busy fractions between two tick samples; deltas use modular 32-bit arithmetic so a
// wrapped counter still yields the right delta. Empty `prev` -> no cores. A changed CPU
// count cannot pair CPUs: cores are sized to `cur` at 0 for that one sample.
CpuLoad cpu_load(const std::vector<CpuTicks>& prev, const std::vector<CpuTicks>& cur);

// One interface as seen by getifaddrs: AF_LINK byte counters, flags, first IPv4.
struct IfStat {
    std::string name;
    uint64_t rx = 0, tx = 0;
    bool up = false, loopback = false;
    std::string ipv4;  // empty when the interface has none
};

// Index of the busiest (rx + tx) interface that is up, not loopback and has an IPv4
// address; the first one wins ties. -1 when none qualifies.
int pick_iface(const std::vector<IfStat>& ifs);

// Battery percent from IOPS "Current Capacity"/"Max Capacity" (Apple Silicon reports
// max = 100). nullopt when max <= 0 or current < 0; clamped to 100.
std::optional<int> battery_percent(long long current, long long max);

}  // namespace gp::macstat
