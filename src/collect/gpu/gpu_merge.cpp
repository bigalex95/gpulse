#include "collect/gpu/gpu_merge.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <map>

#include "collect/procfs.hpp"

namespace gp {

namespace {

bool eat(std::string_view& s, std::string_view prefix) {
    if (s.substr(0, prefix.size()) != prefix) return false;
    s.remove_prefix(prefix.size());
    return true;
}

template <class T>
bool eat_num(std::string_view& s, T& out, int base) {
    const char* b = s.data();
    const char* e = b + s.size();
    const auto r = std::from_chars(b, e, out, base);
    if (r.ec != std::errc{} || r.ptr == b) return false;
    s.remove_prefix(static_cast<std::size_t>(r.ptr - b));
    return true;
}

// "luid_0x<high>_0x<low>" at the front of s.
bool eat_luid(std::string_view& s, uint64_t& luid) {
    uint32_t hi = 0, lo = 0;
    if (!eat(s, "luid_0x") || !eat_num(s, hi, 16) || !eat(s, "_0x") || !eat_num(s, lo, 16)) return false;
    luid = (uint64_t{hi} << 32) | lo;
    return true;
}

double clamp_pct(double pct) { return std::clamp(pct / 100.0, 0.0, 1.0); }

// Sum per engtype, then the busiest engtype.
struct EngSums {
    std::map<std::string, double, std::less<>> by_type;
    std::pair<std::string, double> busiest() const {
        std::pair<std::string, double> best{"", -1.0};
        for (const auto& [t, v] : by_type)
            if (v > best.second) best = {t, v};
        return best;
    }
};

}  // namespace

std::optional<std::pair<uint32_t, uint64_t>> parse_luid_instance(std::string_view s) {
    uint32_t pid = 0;
    if (eat(s, "pid_") && (!eat_num(s, pid, 10) || !eat(s, "_"))) return std::nullopt;
    uint64_t luid = 0;
    if (!eat_luid(s, luid)) return std::nullopt;
    if (!s.empty() && s.front() != '_') return std::nullopt;
    return std::pair{pid, luid};
}

std::optional<EngineInstance> parse_engine_instance(std::string_view s) {
    EngineInstance e{};
    if (!eat(s, "pid_") || !eat_num(s, e.pid, 10) || !eat(s, "_")) return std::nullopt;
    if (!eat_luid(s, e.luid)) return std::nullopt;
    constexpr std::string_view kEng = "_engtype_";
    const auto at = s.find(kEng);
    if (at == std::string_view::npos) return std::nullopt;
    e.engtype = std::string(s.substr(at + kEng.size()));
    return e;
}

void aggregate_engines(const std::vector<std::pair<EngineInstance, double>>& in,
                       std::vector<AdapterUse>& adapters, std::vector<ProcUse>& procs) {
    std::map<std::pair<uint32_t, uint64_t>, EngSums> per_proc;
    std::map<uint64_t, EngSums> per_adapter;
    for (const auto& [e, pct] : in) {
        if (!(pct > 0)) {  // idle (or NaN) instance: still marks the group as present
            per_proc[{e.pid, e.luid}].by_type.try_emplace(e.engtype, 0.0);
            per_adapter[e.luid].by_type.try_emplace(e.engtype, 0.0);
            continue;
        }
        per_proc[{e.pid, e.luid}].by_type[e.engtype] += pct;
        per_adapter[e.luid].by_type[e.engtype] += pct;
    }
    procs.clear();
    procs.reserve(per_proc.size());
    for (const auto& [key, sums] : per_proc) {
        auto [type, pct] = sums.busiest();
        procs.push_back({key.first, key.second, std::move(type), clamp_pct(pct)});
    }
    adapters.clear();
    adapters.reserve(per_adapter.size());
    for (const auto& [luid, sums] : per_adapter) adapters.push_back({luid, clamp_pct(sums.busiest().second)});
}

bool nvml_gate(bool active, double now_s, std::optional<double>& last_active_s, double hold_s) {
    if (active) {
        last_active_s = now_s;
        return true;
    }
    return last_active_s && now_s - *last_active_s < hold_s;
}

bool nvml_active(uint64_t adapter_dedicated, double adapter_util, bool proc_dedicated_on_luid) {
    return adapter_dedicated > 0 || adapter_util >= kNvmlActiveUtil || proc_dedicated_on_luid;
}

bool guess_integrated(GpuVendor vendor, uint64_t dedicated_bytes) {
    constexpr uint64_t kGiB = 1024ull * 1024 * 1024;
    return dedicated_bytes < kGiB && vendor != GpuVendor::Nvidia;
}

bool resolve_integrated(std::optional<bool> os_is_integrated, GpuVendor vendor, uint64_t dedicated_bytes) {
    return os_is_integrated ? *os_is_integrated : guess_integrated(vendor, dedicated_bytes);
}

GpuVendor vendor_from_pci(uint16_t vendor_id) {
    switch (vendor_id) {
        case 0x10DE: return GpuVendor::Nvidia;
        case 0x1002:
        case 0x1022: return GpuVendor::Amd;
        case 0x8086: return GpuVendor::Intel;
        case 0x106B: return GpuVendor::Apple;
        default: return GpuVendor::Other;
    }
}

GpuVendor vendor_from_name(std::string_view name) {
    const auto has = [name](std::string_view s) { return name.find(s) != std::string_view::npos; };
    if (has("Apple")) return GpuVendor::Apple;
    if (has("AMD") || has("Radeon")) return GpuVendor::Amd;
    if (has("Intel")) return GpuVendor::Intel;
    if (has("NVIDIA") || has("GeForce")) return GpuVendor::Nvidia;
    return GpuVendor::Other;
}

void apply_accel_stats(GpuSample& g, std::optional<int64_t> util_pct, std::optional<int64_t> in_use_sys_mem,
                       std::optional<int64_t> vram_used, std::optional<int64_t> vram_total_mb) {
    g.util.reset();
    g.shared_used.reset();
    g.vram_used.reset();
    g.vram_total.reset();
    if (util_pct) g.util = clamp_pct(static_cast<double>(*util_pct));
    if (g.vendor == GpuVendor::Apple || g.integrated) {
        if (in_use_sys_mem && *in_use_sys_mem >= 0) g.shared_used = static_cast<uint64_t>(*in_use_sys_mem);
        return;
    }
    constexpr int64_t kMaxMb = std::numeric_limits<int64_t>::max() / (1024 * 1024);
    if (vram_total_mb && *vram_total_mb > 0 && *vram_total_mb <= kMaxMb)
        g.vram_total = static_cast<uint64_t>(*vram_total_mb) * 1024 * 1024;
    if (vram_used && *vram_used >= 0) {
        g.vram_used = static_cast<uint64_t>(*vram_used);
        if (g.vram_total) g.vram_used = std::min(*g.vram_used, *g.vram_total);
    }
}

bool linux_nvml_allowed(std::string_view runtime_status) {
    const std::string_view s = procfs::trim(runtime_status);
    return s != "suspended" && s != "suspending";
}

bool linux_dgpu_poll(std::string_view runtime_status, std::string_view power_control, double now_s,
                     std::optional<double>& last_active_s, std::optional<double>& last_probe_s, double hold_s,
                     double probe_s) {
    if (!linux_nvml_allowed(runtime_status)) return false;
    if (procfs::trim(power_control) != "auto") return true;  // runtime PM off: never suspends
    if (last_active_s && now_s - *last_active_s < hold_s) return true;
    if (!last_probe_s || now_s - *last_probe_s >= probe_s) {
        last_probe_s = now_s;
        return true;
    }
    return false;
}

std::string normalize_pci_bus_id(std::string_view id) {
    id = procfs::trim(id);
    if (id.empty()) return {};
    std::string out(id);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    const auto first = out.find(':');
    if (first == std::string::npos) return out;
    if (out.find(':', first + 1) == std::string::npos) return "0000:" + out;  // "bb:dd.f"
    if (first > 4) out.erase(0, first - 4);
    return out;
}

}  // namespace gp
