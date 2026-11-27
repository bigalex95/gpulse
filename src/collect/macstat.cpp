#include "collect/macstat.hpp"

#include <algorithm>

namespace gp::macstat {

MemSample mem_from_vm(uint64_t total, const VmCounts& vm) {
    const uint64_t app = vm.internal - std::min(vm.purgeable, vm.internal);
    const uint64_t used_pages = app + vm.wired + vm.compressor;
    MemSample m;
    m.total = total;
    m.used = std::min(used_pages * vm.page_size, total);
    m.cached = (vm.external + vm.purgeable) * vm.page_size;
    m.available = total - m.used;
    return m;
}

bool mount_visible(bool local, bool dont_browse, std::string_view mount) {
    constexpr std::string_view kVolumes = "/Volumes/";
    return local && !dont_browse && (mount == "/" || mount.substr(0, kVolumes.size()) == kVolumes);
}

CpuLoad cpu_load(const std::vector<CpuTicks>& prev, const std::vector<CpuTicks>& cur) {
    CpuLoad out;
    if (prev.empty()) return out;
    out.cores.assign(cur.size(), 0.0);
    if (prev.size() != cur.size()) return out;
    // uint32_t subtraction is modular: a wrapped counter still gives the true delta.
    const auto delta = [](uint32_t a, uint32_t b) -> uint64_t { return static_cast<uint32_t>(b - a); };
    uint64_t busy_sum = 0, all_sum = 0;
    for (std::size_t i = 0; i < cur.size(); ++i) {
        const uint64_t busy = delta(prev[i].user, cur[i].user) + delta(prev[i].system, cur[i].system) +
                              delta(prev[i].nice, cur[i].nice);
        const uint64_t all = busy + delta(prev[i].idle, cur[i].idle);
        if (all > 0) out.cores[i] = std::min(1.0, static_cast<double>(busy) / static_cast<double>(all));
        busy_sum += busy;
        all_sum += all;
    }
    if (all_sum > 0) out.total = std::min(1.0, static_cast<double>(busy_sum) / static_cast<double>(all_sum));
    return out;
}

int pick_iface(const std::vector<IfStat>& ifs) {
    int best = -1;
    uint64_t best_total = 0;
    for (std::size_t i = 0; i < ifs.size(); ++i) {
        const IfStat& s = ifs[i];
        if (!s.up || s.loopback || s.ipv4.empty()) continue;
        const uint64_t total = s.rx + s.tx;
        if (best < 0 || total > best_total) {
            best = static_cast<int>(i);
            best_total = total;
        }
    }
    return best;
}

std::optional<int> battery_percent(long long current, long long max) {
    if (max <= 0 || current < 0) return std::nullopt;
    return static_cast<int>(std::min<long long>(100, current * 100 / max));
}

}  // namespace gp::macstat
