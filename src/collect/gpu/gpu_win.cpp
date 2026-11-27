#ifdef _WIN32

#include <windows.h>
#include <dxgi.h>
#include <tlhelp32.h>
#include <wrl/client.h>
// initguid: define the DXCORE_ADAPTER_ATTRIBUTE_* GUIDs here (no dxcore.lib link,
// the factory comes from the runtime-loaded dxcore.dll).
#include <initguid.h>
#include <dxcore.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "collect/collector.hpp"
#include "collect/gpu/gpu_merge.hpp"
#include "collect/gpu/nvml.hpp"
#include "collect/win/pdh.hpp"
#include "core/utf8.hpp"

namespace gp {

namespace {

// File name via OpenProcess + QueryFullProcessImageNameW; empty on failure
// (exited, or protected like dwm.exe / System).
std::string open_process_name(uint32_t pid) {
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
    return out;
}

// pid -> exe name of every running process (one Toolhelp snapshot; names even
// protected processes without opening them). Empty map on failure.
std::unordered_map<uint32_t, std::string> snapshot_names() {
    std::unordered_map<uint32_t, std::string> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
        if (e.szExeFile[0]) out.emplace(e.th32ProcessID, wide_to_utf8(e.szExeFile));
    CloseHandle(snap);
    return out;
}

std::string pid_label(uint32_t pid) { return "pid " + std::to_string(pid); }

}  // namespace

std::string process_name(uint32_t pid) {
    std::string out = open_process_name(pid);
    if (out.empty()) {
        auto names = snapshot_names();
        if (auto it = names.find(pid); it != names.end()) out = std::move(it->second);
    }
    return out.empty() ? pid_label(pid) : out;
}

namespace {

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

uint64_t luid_key(const LUID& l) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(l.HighPart)) << 32) | l.LowPart;
}

// LUID -> DXCore IsIntegrated for every adapter DXCore reports it for. dxcore.dll
// is loaded at runtime from System32 (absent before Windows 10 2004): missing DLL,
// entry point or property -> empty map / no entry, and the caller falls back to
// guess_integrated. All COM objects are released before the DLL is freed.
std::unordered_map<uint64_t, bool> dxcore_integrated_by_luid() {
    std::unordered_map<uint64_t, bool> out;
    HMODULE dll = LoadLibraryExW(L"dxcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return out;
    using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
    const auto create =
        reinterpret_cast<CreateFactoryFn>(reinterpret_cast<void*>(GetProcAddress(dll, "DXCoreCreateAdapterFactory")));
    if (create) {
        Microsoft::WRL::ComPtr<IDXCoreAdapterFactory> factory;
        if (SUCCEEDED(create(__uuidof(IDXCoreAdapterFactory), reinterpret_cast<void**>(factory.GetAddressOf())))) {
            // D3D12 core compute lists every D3D12-capable adapter (graphics included);
            // D3D11 graphics adds any older one it misses.
            for (const GUID& attr : {DXCORE_ADAPTER_ATTRIBUTE_D3D12_CORE_COMPUTE, DXCORE_ADAPTER_ATTRIBUTE_D3D11_GRAPHICS}) {
                Microsoft::WRL::ComPtr<IDXCoreAdapterList> list;
                if (FAILED(factory->CreateAdapterList(1, &attr, __uuidof(IDXCoreAdapterList),
                                                      reinterpret_cast<void**>(list.GetAddressOf()))))
                    continue;
                const uint32_t n = list->GetAdapterCount();
                for (uint32_t i = 0; i < n; ++i) {
                    Microsoft::WRL::ComPtr<IDXCoreAdapter> a;
                    if (FAILED(list->GetAdapter(i, __uuidof(IDXCoreAdapter), reinterpret_cast<void**>(a.GetAddressOf()))))
                        continue;
                    if (!a->IsPropertySupported(DXCoreAdapterProperty::InstanceLuid) ||
                        !a->IsPropertySupported(DXCoreAdapterProperty::IsIntegrated))
                        continue;
                    LUID luid{};
                    bool integrated = false;
                    if (SUCCEEDED(a->GetProperty(DXCoreAdapterProperty::InstanceLuid, sizeof(luid), &luid)) &&
                        SUCCEEDED(a->GetProperty(DXCoreAdapterProperty::IsIntegrated, sizeof(integrated), &integrated)))
                        out.emplace(luid_key(luid), integrated);
                }
            }
        }
    }  // every ComPtr released here, before the DLL goes away
    FreeLibrary(dll);
    return out;
}

// Hardware adapters in DXGI order, software/Microsoft adapters and duplicate LUIDs
// skipped, then stably reordered: discrete first, integrated after (DXCore's
// IsIntegrated when available, else the dedicated-memory heuristic).
std::vector<Adapter> enumerate_adapters() {
    std::vector<Adapter> out;
    const auto dxcore = dxcore_integrated_by_luid();
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))))
        return out;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        const bool ok = SUCCEEDED(a->GetDesc1(&d));
        a->Release();
        if (!ok || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || d.VendorId == kVendorMicrosoft) continue;
        const uint64_t luid = luid_key(d.AdapterLuid);
        if (std::any_of(out.begin(), out.end(), [&](const Adapter& x) { return x.luid == luid; })) continue;
        Adapter ad;
        ad.name = wide_to_utf8(d.Description);
        ad.luid = luid;
        ad.vendor = d.VendorId > 0xFFFF ? GpuVendor::Other : vendor_from_pci(static_cast<uint16_t>(d.VendorId));
        ad.dedicated = d.DedicatedVideoMemory;
        const auto dx = dxcore.find(luid);        ad.integrated = resolve_integrated(dx == dxcore.end() ? std::nullopt : std::optional<bool>(dx->second),
                                           ad.vendor, ad.dedicated);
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
    WinGpuCollector() : adapters_(enumerate_adapters()), last_active_(adapters_.size()) {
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
            if (mem_q_.array("ded", buf_ded_)) sum_by_luid(buf_ded_, ded);
            if (mem_q_.array("shr", buf_shr_)) sum_by_luid(buf_shr_, shr);
        }
        // NVML gate (see nvml_gate/nvml_active): an NVIDIA adapter is active when PDH
        // shows dedicated memory in use, or the last engine enumeration showed
        // utilisation >= 0.5 % or a process with dedicated memory on its LUID (an
        // idle context does not count: dwm/System hold one on every adapter). NVML is queried while
        // active and 5 s after; otherwise PDH/DXGI values only, NVML metrics hidden.
        // nvmlInit itself is deferred until an NVIDIA adapter is first active.
        const double now = std::chrono::duration<double>(Clock::now() - t0_).count();
        std::vector<bool> gate(adapters_.size(), false);
        bool any_gate = false;
        for (std::size_t i = 0; i < adapters_.size(); ++i) {
            const Adapter& a = adapters_[i];
            if (a.vendor != GpuVendor::Nvidia) continue;
            const auto d = ded.find(a.luid);
            const auto u = adapter_util_.find(a.luid);  // empty when the last enumeration failed
            const bool active = nvml_active(d == ded.end() ? 0 : d->second,
                                            u == adapter_util_.end() ? 0.0 : u->second,
                                            proc_dedicated_.count(a.luid) > 0);
            gate[i] = nvml_gate(active, now, last_active_[i]);
            any_gate = any_gate || gate[i];
        }
        if (any_gate && !nvml_tried_) {
            nvml_tried_ = true;
            nvml_ = Nvml::load();
        }
        std::vector<Nvml::Device> devs;
        if (any_gate && nvml_) devs = nvml_->devices();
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
            if (gate[i] && nv[i] >= 0) {
                const Nvml::Device& d = devs[static_cast<std::size_t>(nv[i])];
                if (d.util_valid) g.util = d.util;
                // NVML v2 "used" excludes the driver-reserved amount, so DXGI's
                // dedicated size stays the denominator (NVML's total would flip the
                // scale as the gate toggles); it only fills in when DXGI has none.
                if (d.mem_valid) {
                    g.vram_used = d.mem_used;
                    if (a.dedicated == 0) g.vram_total = d.mem_total;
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
        proc_dedicated_.clear();
        if (!proc_q_.collect()) return;

        proc_q_.array("eng", buf_eng_);
        const PdhArray& eng = buf_eng_;
        std::vector<std::pair<EngineInstance, double>> parsed;
        parsed.reserve(eng.size());
        for (const auto& [inst, v] : eng)
            if (auto e = parse_engine_instance(wide_to_utf8(inst))) parsed.emplace_back(std::move(*e), v);
        if (parsed.empty()) return;  // rate not ready or counters unavailable: unknown

        std::vector<AdapterUse> adapters;
        std::vector<ProcUse> procs;
        aggregate_engines(parsed, adapters, procs);
        util_valid_ = true;
        for (const auto& a : adapters) adapter_util_[a.luid] = a.util;  // gate: nvml_active

        std::map<std::pair<uint32_t, uint64_t>, uint64_t> vram;
        proc_q_.array("pmem", buf_pmem_);
        for (const auto& [inst, v] : buf_pmem_)
            if (auto k = parse_luid_instance(wide_to_utf8(inst)); k && v >= 0) {
                vram[*k] += static_cast<uint64_t>(v);
                // A process counts as activity only with dedicated memory (or util,
                // covered above): dwm.exe, System and most UI apps keep an idle
                // context on every adapter, so mere presence would never close the gate.
                if (v > 0) proc_dedicated_.insert(k->second);
            }

        std::unordered_map<uint32_t, std::string> names;
        std::optional<std::unordered_map<uint32_t, std::string>> snap_names;  // at most once
        for (auto& p : procs) {
            const int gi = adapter_index(p.luid);
            if (gi < 0) continue;  // software/unknown adapter
            std::optional<uint64_t> mem;
            if (auto it = vram.find({p.pid, p.luid}); it != vram.end()) mem = it->second;
            if (p.util < kProcMinUtil && mem.value_or(0) < kProcMinVram) continue;
            auto nit = names.find(p.pid);
            if (nit == names.end()) {
                std::string n;
                if (auto cached = names_.find(p.pid); cached != names_.end()) n = std::move(cached->second);
                if (n.empty()) n = open_process_name(p.pid);
                if (n.empty()) {
                    if (!snap_names) snap_names = snapshot_names();
                    if (auto it = snap_names->find(p.pid); it != snap_names->end()) n = it->second;
                }
                if (n.empty()) n = pid_label(p.pid);
                nit = names.emplace(p.pid, std::move(n)).first;
            }
            out.push_back({p.pid, nit->second, gi, std::move(p.engine), p.util, mem});
        }
        names_ = std::move(names);  // pids gone from this enumeration are dropped
    }

    using Clock = std::chrono::steady_clock;

    std::vector<Adapter> adapters_;
    std::vector<std::optional<double>> last_active_;  // per adapter, NVML gate state
    std::unordered_set<uint64_t> proc_dedicated_;     // luids with a process holding dedicated memory
    Clock::time_point t0_ = Clock::now();
    std::unique_ptr<Nvml> nvml_;  // loaded on first activity
    bool nvml_tried_ = false;
    PdhQuery mem_q_;   // adapter memory, every tick
    PdhQuery proc_q_;  // engines + process memory, only on include_procs ticks
    // One reused PDH array result per counter key: each keeps its own length, so its
    // strings and capacity are reused across samples instead of reallocated.
    PdhArray buf_ded_, buf_shr_, buf_eng_, buf_pmem_;
    bool util_valid_ = false;
    std::unordered_map<uint64_t, double> adapter_util_;   // last PDH aggregate per luid
    std::unordered_map<uint32_t, std::string> names_;      // pid -> name, last enumeration
};

}  // namespace

std::unique_ptr<GpuCollector> GpuCollector::create() { return std::make_unique<WinGpuCollector>(); }

}  // namespace gp

#endif  // _WIN32
