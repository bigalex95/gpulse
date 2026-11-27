#include "collect/gpu/nvml.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gp {

namespace {

// Minimal NVML ABI (nvml.h), declared locally.
using nvmlReturn_t = int;
constexpr nvmlReturn_t kNvmlSuccess = 0;
using nvmlDevice_t = struct nvmlDevice_st*;
struct nvmlUtilization_t {
    unsigned int gpu, memory;
};
struct nvmlMemory_t {
    unsigned long long total, free, used;
};
// v2 reports driver-reserved memory separately, so `used` matches nvidia-smi.
struct nvmlMemory_v2_t {
    unsigned int version;
    unsigned long long total, reserved, free, used;
};
constexpr unsigned int kMemoryV2 = static_cast<unsigned int>(sizeof(nvmlMemory_v2_t)) | (2u << 24);
struct nvmlPciInfo_t {
    char busIdLegacy[16];
    unsigned int domain, bus, device, pciDeviceId, pciSubSystemId;
    char busId[32];
};
// nvmlProcessInfo_t as taken by the _v3 process queries (v2 layout).
struct nvmlProcessInfo_t {
    unsigned int pid;
    unsigned long long usedGpuMemory;
    unsigned int gpuInstanceId, computeInstanceId;
};
struct nvmlProcessUtilizationSample_t {
    unsigned int pid;
    unsigned long long timeStamp;
    unsigned int smUtil, memUtil, encUtil, decUtil;
};
constexpr nvmlReturn_t kNvmlInsufficientSize = 7;              // NVML_ERROR_INSUFFICIENT_SIZE
constexpr unsigned long long kNvmlValueNotAvailable = ~0ull;   // NVML_VALUE_NOT_AVAILABLE
constexpr unsigned int kMaxProcs = 1024;                       // sanity cap on reported counts
constexpr int kTemperatureGpu = 0;           // NVML_TEMPERATURE_GPU
constexpr int kClockGraphics = 0;            // NVML_CLOCK_GRAPHICS
constexpr int kClockMem = 2;                 // NVML_CLOCK_MEM
constexpr int kPstateUnknown = 32;           // NVML_PSTATE_UNKNOWN
constexpr unsigned int kNameBufferSize = 96;  // NVML_DEVICE_NAME_V2_BUFFER_SIZE

void* open_library() {
#ifdef _WIN32
    // System32 only: never pick up a planted nvml.dll from the current/app directory.
    return LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
    return dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
}

void close_library(void* lib) {
    if (!lib) return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(lib));
#else
    dlclose(lib);
#endif
}

void* symbol(void* lib, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}

bool disabled_by_env() {
#ifdef _WIN32
    char* v = nullptr;
    std::size_t len = 0;
    bool off = false;
    if (_dupenv_s(&v, &len, "GPULSE_NO_NVML") == 0 && v) off = v[0] != '\0' && std::strcmp(v, "0") != 0;
    std::free(v);
    return off;
#else
    const char* v = std::getenv("GPULSE_NO_NVML");
    return v && v[0] != '\0' && std::strcmp(v, "0") != 0;
#endif
}

}  // namespace

struct Nvml::Api {
    nvmlReturn_t (*init)() = nullptr;
    nvmlReturn_t (*shutdown)() = nullptr;
    nvmlReturn_t (*count)(unsigned int*) = nullptr;
    nvmlReturn_t (*handle)(unsigned int, nvmlDevice_t*) = nullptr;
    nvmlReturn_t (*name)(nvmlDevice_t, char*, unsigned int) = nullptr;
    nvmlReturn_t (*util)(nvmlDevice_t, nvmlUtilization_t*) = nullptr;
    nvmlReturn_t (*memory)(nvmlDevice_t, nvmlMemory_t*) = nullptr;
    nvmlReturn_t (*memory_v2)(nvmlDevice_t, nvmlMemory_v2_t*) = nullptr;  // optional
    nvmlReturn_t (*temperature)(nvmlDevice_t, int, unsigned int*) = nullptr;
    nvmlReturn_t (*power)(nvmlDevice_t, unsigned int*) = nullptr;
    nvmlReturn_t (*power_limit)(nvmlDevice_t, unsigned int*) = nullptr;  // optional
    nvmlReturn_t (*clock)(nvmlDevice_t, int, unsigned int*) = nullptr;
    nvmlReturn_t (*pstate)(nvmlDevice_t, int*) = nullptr;
    nvmlReturn_t (*pci)(nvmlDevice_t, nvmlPciInfo_t*) = nullptr;  // optional
    // Optional (Linux collector):
    nvmlReturn_t (*handle_by_pci)(const char*, nvmlDevice_t*) = nullptr;
    nvmlReturn_t (*compute_procs)(nvmlDevice_t, unsigned int*, nvmlProcessInfo_t*) = nullptr;
    nvmlReturn_t (*graphics_procs)(nvmlDevice_t, unsigned int*, nvmlProcessInfo_t*) = nullptr;
    nvmlReturn_t (*proc_util)(nvmlDevice_t, nvmlProcessUtilizationSample_t*, unsigned int*,
                              unsigned long long) = nullptr;
};

std::unique_ptr<Nvml> Nvml::load() {
    if (disabled_by_env()) return nullptr;
    void* lib = open_library();
    if (!lib) return nullptr;
    auto api = std::make_unique<Api>();
    auto get = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(symbol(lib, name));
        return fn != nullptr;
    };
    const bool ok = get(api->init, "nvmlInit_v2") && get(api->shutdown, "nvmlShutdown") &&
                    get(api->count, "nvmlDeviceGetCount_v2") &&
                    get(api->handle, "nvmlDeviceGetHandleByIndex_v2") &&
                    get(api->name, "nvmlDeviceGetName") &&
                    get(api->util, "nvmlDeviceGetUtilizationRates") &&
                    get(api->memory, "nvmlDeviceGetMemoryInfo") &&
                    get(api->temperature, "nvmlDeviceGetTemperature") &&
                    get(api->power, "nvmlDeviceGetPowerUsage") &&
                    get(api->clock, "nvmlDeviceGetClockInfo") &&
                    get(api->pstate, "nvmlDeviceGetPerformanceState");
    get(api->pci, "nvmlDeviceGetPciInfo_v3");  // optional: pci_bus_id stays empty
    get(api->power_limit, "nvmlDeviceGetEnforcedPowerLimit");
    get(api->memory_v2, "nvmlDeviceGetMemoryInfo_v2");
    get(api->handle_by_pci, "nvmlDeviceGetHandleByPciBusId_v2");
    get(api->compute_procs, "nvmlDeviceGetComputeRunningProcesses_v3");
    get(api->graphics_procs, "nvmlDeviceGetGraphicsRunningProcesses_v3");
    get(api->proc_util, "nvmlDeviceGetProcessUtilization");
    if (!ok || api->init() != kNvmlSuccess) {
        close_library(lib);
        return nullptr;
    }
    std::unique_ptr<Nvml> n(new Nvml);
    n->lib_ = lib;
    n->api_ = std::move(api);
    return n;
}

std::unique_ptr<Nvml> Nvml::fake(Fake f) {
    std::unique_ptr<Nvml> n(new Nvml);
    n->fake_ = std::make_unique<Fake>(std::move(f));
    return n;
}

Nvml::~Nvml() {
    if (fake_) {
        if (fake_->on_shutdown) fake_->on_shutdown();
        return;
    }
    if (api_ && api_->shutdown) api_->shutdown();
    close_library(lib_);
}

Nvml::Device Nvml::fill(void* handle) {
    const auto h = static_cast<nvmlDevice_t>(handle);
    Device d;
    char name[kNameBufferSize] = {};
    if (api_->name(h, name, kNameBufferSize) == kNvmlSuccess) d.name = name;
    nvmlPciInfo_t pci{};
    if (api_->pci && api_->pci(h, &pci) == kNvmlSuccess) d.pci_bus_id.assign(pci.busId, strnlen(pci.busId, sizeof(pci.busId)));
    nvmlUtilization_t u{};
    if (api_->util(h, &u) == kNvmlSuccess) {
        d.util = u.gpu > 100 ? 1.0 : u.gpu / 100.0;
        d.util_valid = true;
    }
    nvmlMemory_v2_t m2{};
    m2.version = kMemoryV2;
    nvmlMemory_t m{};
    if (api_->memory_v2 && api_->memory_v2(h, &m2) == kNvmlSuccess && m2.total > 0) {
        d.mem_used = m2.used;
        d.mem_total = m2.total;
        d.mem_valid = true;
    } else if (api_->memory(h, &m) == kNvmlSuccess && m.total > 0) {
        d.mem_used = m.used;
        d.mem_total = m.total;
        d.mem_valid = true;
    }
    unsigned int v = 0;
    if (api_->temperature(h, kTemperatureGpu, &v) == kNvmlSuccess) d.temp_c = v;
    if (api_->power(h, &v) == kNvmlSuccess) d.power_w = v / 1000.0;
    if (api_->power_limit && api_->power_limit(h, &v) == kNvmlSuccess && v > 0)
        d.power_limit_w = v / 1000.0;
    if (api_->clock(h, kClockGraphics, &v) == kNvmlSuccess) d.clock_core = static_cast<int>(v);
    if (api_->clock(h, kClockMem, &v) == kNvmlSuccess) d.clock_mem = static_cast<int>(v);
    int ps = kPstateUnknown;
    if (api_->pstate(h, &ps) == kNvmlSuccess && ps >= 0 && ps <= 15) d.pstate = ps;
    return d;
}

std::vector<Nvml::Device> Nvml::devices() {
    std::vector<Device> out;
    if (fake_) return out;
    unsigned int n = 0;
    if (api_->count(&n) != kNvmlSuccess) return out;
    out.reserve(n);
    for (unsigned int i = 0; i < n; ++i) {
        nvmlDevice_t h = nullptr;
        if (api_->handle(i, &h) != kNvmlSuccess) continue;
        out.push_back(fill(h));
    }
    return out;
}

namespace {
// nvmlDeviceGetHandleByPciBusId_v2 wants a NUL-terminated "dddd:bb:dd.f".
bool pci_handle(nvmlReturn_t (*fn)(const char*, nvmlDevice_t*), std::string_view bus_id, nvmlDevice_t& h) {
    if (!fn || bus_id.empty() || bus_id.size() > 31) return false;
    char id[32] = {};
    std::memcpy(id, bus_id.data(), bus_id.size());
    return fn(id, &h) == kNvmlSuccess && h;
}
}  // namespace

std::optional<Nvml::Device> Nvml::device_by_pci(std::string_view bus_id) {
    if (fake_) return fake_->device ? fake_->device(bus_id) : std::nullopt;
    nvmlDevice_t h = nullptr;
    if (!pci_handle(api_->handle_by_pci, bus_id, h)) return std::nullopt;
    return fill(h);
}

std::vector<Nvml::Proc> Nvml::processes(std::size_t device_index) {
    if (fake_) return {};
    nvmlDevice_t h = nullptr;
    if (device_index > 0xFFFFFFFFu || api_->handle(static_cast<unsigned int>(device_index), &h) != kNvmlSuccess)
        return {};
    return processes_of(h);
}

std::vector<Nvml::Proc> Nvml::processes_by_pci(std::string_view bus_id) {
    if (fake_) return {};
    nvmlDevice_t h = nullptr;
    if (!pci_handle(api_->handle_by_pci, bus_id, h)) return {};
    return processes_of(h);
}

std::vector<Nvml::Proc> Nvml::processes_of(void* handle) {
    const auto h = static_cast<nvmlDevice_t>(handle);
    std::vector<Proc> out;
    using ListFn = nvmlReturn_t (*)(nvmlDevice_t, unsigned int*, nvmlProcessInfo_t*);
    auto query = [&](ListFn fn, const char* engine) {
        if (!fn) return;
        std::vector<nvmlProcessInfo_t> buf(32);
        for (int attempt = 0; attempt < 3; ++attempt) {
            unsigned int n = static_cast<unsigned int>(buf.size());
            const nvmlReturn_t r = fn(h, &n, buf.data());
            if (r == kNvmlInsufficientSize && n > buf.size() && n <= kMaxProcs) {
                buf.resize(n + 8);  // the list may grow between calls
                continue;
            }
            if (r != kNvmlSuccess) return;
            n = std::min<unsigned int>(n, static_cast<unsigned int>(buf.size()));
            for (unsigned int i = 0; i < n; ++i) {
                const auto& p = buf[i];
                std::optional<uint64_t> mem;
                if (p.usedGpuMemory != kNvmlValueNotAvailable) mem = p.usedGpuMemory;
                auto it = std::find_if(out.begin(), out.end(), [&](const Proc& x) { return x.pid == p.pid; });
                if (it == out.end()) {
                    out.push_back({p.pid, mem, 0.0, engine});
                } else if (mem && (!it->vram || *mem > *it->vram)) {
                    it->vram = mem;
                }
            }
            return;
        }
    };
    query(api_->compute_procs, "Compute");
    query(api_->graphics_procs, "3D");

    // Queried even with no processes listed, so the timestamp keeps advancing and a
    // later tick never picks up stale samples.
    if (api_->proc_util) {
        unsigned long long& last = util_ts_[handle];
        unsigned int n = 0;
        nvmlReturn_t r = api_->proc_util(h, nullptr, &n, last);
        if (r == kNvmlInsufficientSize && n > 0 && n <= kMaxProcs) {
            std::vector<nvmlProcessUtilizationSample_t> samples(n + 8);  // samples may arrive in between
            n = static_cast<unsigned int>(samples.size());
            r = api_->proc_util(h, samples.data(), &n, last);
            if (r == kNvmlSuccess) {
                n = std::min<unsigned int>(n, static_cast<unsigned int>(samples.size()));
                for (unsigned int i = 0; i < n; ++i) {
                    const auto& s = samples[i];
                    last = std::max(last, s.timeStamp);
                    const double u = s.smUtil > 100 ? 1.0 : s.smUtil / 100.0;
                    for (auto& p : out)
                        if (p.pid == s.pid) p.util = std::max(p.util, u);
                }
            }
        }
    }
    return out;
}

}  // namespace gp
