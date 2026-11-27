#ifdef _WIN32

#include <windows.h>
#include <dxgi.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "collect/collector.hpp"
#include "collect/gpu/gpu_merge.hpp"
#include "collect/gpu/nvml.hpp"
#include "collect/win/pdh.hpp"
#include "core/utf8.hpp"

namespace gp {

std::string process_name(uint32_t pid) {
    std::string out;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[1024];
        DWORD n = static_cast<DWORD>(std::size(buf));
        if (QueryFullProcessImageNameW(h, 0, buf, &n) && n > 0) {
            const std::wstring_view path(buf, n);
            const auto slash = path.find_last_of(L"\\/");
            out = wide_to_utf8(slash == std::wstring_view::npos ? path : path.substr(slash + 1));
        }
        CloseHandle(h);
    }
    if (out.empty()) out = "pid " + std::to_string(pid);
    return out;
}

namespace {

constexpr uint64_t kGiB = 1024ull * 1024 * 1024;
constexpr uint64_t kProcMinVram = 32ull * 1024 * 1024;
constexpr double kProcMinUtil = 0.001;
constexpr UINT kVendorMicrosoft = 0x1414;  // Basic Render Driver, remote/indirect display

struct Adapter {
    std::string name;
    uint64_t luid = 0;
    GpuVendor vendor = GpuVendor::Other;
    uint64_t dedicated = 0;
    bool integrated = false;
};

GpuVendor vendor_of(UINT id) {
    switch (id) {
        case 0x10DE: return GpuVendor::Nvidia;
        case 0x1002:
        case 0x1022: return GpuVendor::Amd;
        case 0x8086: return GpuVendor::Intel;
        default: return GpuVendor::Other;
    }
}

// Hardware adapters in DXGI order, software/Microsoft adapters and duplicate LUIDs
// skipped, then stably reordered: discrete first, integrated after.
std::vector<Adapter> enumerate_adapters() {
    std::vector<Adapter> out;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))))
        return out;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        const bool ok = SUCCEEDED(a->GetDesc1(&d));
        a->Release();
        if (!ok || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || d.VendorId == kVendorMicrosoft) continue;
        const uint64_t luid =
            (static_cast<uint64_t>(static_cast<uint32_t>(d.AdapterLuid.HighPart)) << 32) | d.AdapterLuid.LowPart;
        if (std::any_of(out.begin(), out.end(), [&](const Adapter& x) { return x.luid == luid; })) continue;
        Adapter ad;
        ad.name = wide_to_utf8(d.Description);
        ad.luid = luid;
        ad.vendor = vendor_of(d.VendorId);
        ad.dedicated = d.DedicatedVideoMemory;
        ad.integrated = ad.dedicated < kGiB && ad.vendor != GpuVendor::Nvidia;
        out.push_back(std::move(ad));
    }
    factory->Release();
    std::stable_partition(out.begin(), out.end(), [](const Adapter& x) { return !x.integrated; });
    return out;
}

// NVML device index per adapter (-1 = none): NVIDIA adapters matched by name in
// order; a single leftover NVIDIA adapter + single leftover device match anyway.
std::vector<int> match_nvml(const std::vector<Adapter>& adapters, const std::vector<Nvml::Device>& devs) {
    std::vector<int> m(adapters.size(), -1);
    std::vector<bool> used(devs.size(), false);
    for (std::size_t i = 0; i < adapters.size(); ++i) {
        if (adapters[i].vendor != GpuVendor::Nvidia) continue;
        for (std::size_t k = 0; k < devs.size(); ++k)
            if (!used[k] && devs[k].name == adapters[i].name) {
                m[i] = static_cast<int>(k);
                used[k] = true;
                break;
            }
    }
    std::vector<std::size_t> free_adapters, free_devs;
    for (std::size_t i = 0; i < adapters.size(); ++i)
        if (adapters[i].vendor == GpuVendor::Nvidia && m[i] < 0) free_adapters.push_back(i);
    for (std::size_t k = 0; k < devs.size(); ++k)
        if (!used[k]) free_devs.push_back(k);
    if (free_adapters.size() == 1 && free_devs.size() == 1)
        m[free_adapters[0]] = static_cast<int>(free_devs[0]);
    return m;
}

class WinGpuCollector final : public GpuCollector {
public:
    WinGpuCollector() : adapters_(enumerate_adapters()), nvml_(Nvml::load()) {
        mem_q_.add(L"\\GPU Adapter Memory(*)\\Dedicated Usage", "ded");
        mem_q_.add(L"\\GPU Adapter Memory(*)\\Shared Usage", "shr");
        proc_q_.add(L"\\GPU Engine(*)\\Utilization Percentage", "eng");
        proc_q_.add(L"\\GPU Process Memory(*)\\Dedicated Usage", "pmem");
        proc_q_.collect();  // engine utilisation is a rate: prime the baseline
    }

    void sample(Snapshot& snap, bool include_procs) override {
        // A reused Snapshot must not keep or duplicate data from the last sample.
        snap.gpus.clear();
        if (include_procs) {
            snap.gpu_procs.clear();
            collect_engines(snap.gpu_procs);
        }

        std::map<uint64_t, uint64_t> ded, shr;
        if (mem_q_.collect()) {
            sum_by_luid(mem_q_.array("ded"), ded);
            sum_by_luid(mem_q_.array("shr"), shr);
        }
        std::vector<Nvml::Device> devs;
        if (nvml_) devs = nvml_->devices();
        const std::vector<int> nv = match_nvml(adapters_, devs);

        snap.gpus.reserve(adapters_.size());
        for (std::size_t i = 0; i < adapters_.size(); ++i) {
            const Adapter& a = adapters_[i];
            GpuSample g;
            g.name = a.name;
            g.vendor = a.vendor;
            g.integrated = a.integrated;
            if (util_valid_) {
                const auto it = adapter_util_.find(a.luid);
                g.util = it == adapter_util_.end() ? 0.0 : it->second;  // no engine instance = idle
            }
            if (a.integrated) {
                if (auto it = shr.find(a.luid); it != shr.end()) g.shared_used = it->second;
            } else {
                if (auto it = ded.find(a.luid); it != ded.end()) g.vram_used = it->second;
                if (a.dedicated > 0) g.vram_total = a.dedicated;
            }
            if (nv[i] >= 0) {
                const Nvml::Device& d = devs[static_cast<std::size_t>(nv[i])];
                if (d.util_valid) g.util = d.util;
                if (d.mem_valid) {
                    g.vram_used = d.mem_used;
                    g.vram_total = d.mem_total;
                }
                g.temp_c = d.temp_c;
                g.power_w = d.power_w;
                g.power_limit_w = d.power_limit_w;
                g.clock_core_mhz = d.clock_core;
                g.clock_mem_mhz = d.clock_mem;
                g.pstate = d.pstate;
            }
            snap.gpus.push_back(std::move(g));
        }
    }

private:
    using PdhArray = std::vector<std::pair<std::wstring, double>>;

    static void sum_by_luid(const PdhArray& arr, std::map<uint64_t, uint64_t>& out) {
        for (const auto& [inst, v] : arr)
            if (auto k = parse_luid_instance(wide_to_utf8(inst)); k && v >= 0)  // 0 is a real value
                out[k->second] += static_cast<uint64_t>(v);
    }

    int adapter_index(uint64_t luid) const {
        for (std::size_t i = 0; i < adapters_.size(); ++i)
            if (adapters_[i].luid == luid) return static_cast<int>(i);
        return -1;
    }

    // GPU Engine + GPU Process Memory: per-adapter utilisation (kept for the
    // following non-proc ticks) and the process list.
    void collect_engines(std::vector<GpuProc>& out) {
        util_valid_ = false;
        adapter_util_.clear();
        if (!proc_q_.collect()) return;

        const PdhArray eng = proc_q_.array("eng");
        std::vector<std::pair<EngineInstance, double>> parsed;
        parsed.reserve(eng.size());
        for (const auto& [inst, v] : eng)
            if (auto e = parse_engine_instance(wide_to_utf8(inst))) parsed.emplace_back(std::move(*e), v);
        if (parsed.empty()) return;  // rate not ready or counters unavailable: unknown

        std::vector<AdapterUse> adapters;
        std::vector<ProcUse> procs;
        aggregate_engines(parsed, adapters, procs);
        util_valid_ = true;
        for (const auto& a : adapters) adapter_util_[a.luid] = a.util;

        std::map<std::pair<uint32_t, uint64_t>, uint64_t> vram;
        for (const auto& [inst, v] : proc_q_.array("pmem"))
            if (auto k = parse_luid_instance(wide_to_utf8(inst)); k && v >= 0)
                vram[*k] += static_cast<uint64_t>(v);

        std::unordered_map<uint32_t, std::string> names;
        for (auto& p : procs) {
            const int gi = adapter_index(p.luid);
            if (gi < 0) continue;  // software/unknown adapter
            std::optional<uint64_t> mem;
            if (auto it = vram.find({p.pid, p.luid}); it != vram.end()) mem = it->second;
            if (p.util < kProcMinUtil && mem.value_or(0) < kProcMinVram) continue;
            auto nit = names.find(p.pid);
            if (nit == names.end()) {
                auto cached = names_.find(p.pid);
                std::string n = cached != names_.end() ? std::move(cached->second) : process_name(p.pid);
                nit = names.emplace(p.pid, std::move(n)).first;
            }
            out.push_back({p.pid, nit->second, gi, std::move(p.engine), p.util, mem});
        }
        names_ = std::move(names);  // pids gone from this enumeration are dropped
    }

    std::vector<Adapter> adapters_;
    std::unique_ptr<Nvml> nvml_;
    PdhQuery mem_q_;   // adapter memory, every tick
    PdhQuery proc_q_;  // engines + process memory, only on include_procs ticks
    bool util_valid_ = false;
    std::unordered_map<uint64_t, double> adapter_util_;   // last PDH aggregate per luid
    std::unordered_map<uint32_t, std::string> names_;      // pid -> name, last enumeration
};

}  // namespace

std::unique_ptr<GpuCollector> GpuCollector::create() { return std::make_unique<WinGpuCollector>(); }

}  // namespace gp

#endif  // _WIN32
