#include "collect/gpu/nvml.hpp"

#include <cstdlib>
#include <cstring>
#include <type_traits>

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
    if (!ok || api->init() != kNvmlSuccess) {
        close_library(lib);
        return nullptr;
    }
    std::unique_ptr<Nvml> n(new Nvml);
    n->lib_ = lib;
    n->api_ = std::move(api);
    return n;
}

Nvml::~Nvml() {
    if (api_ && api_->shutdown) api_->shutdown();
    close_library(lib_);
}

std::vector<Nvml::Device> Nvml::devices() {
    std::vector<Device> out;
    unsigned int n = 0;
    if (api_->count(&n) != kNvmlSuccess) return out;
    out.reserve(n);
    for (unsigned int i = 0; i < n; ++i) {
        nvmlDevice_t h = nullptr;
        if (api_->handle(i, &h) != kNvmlSuccess) continue;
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
        out.push_back(std::move(d));
    }
    return out;
}

}  // namespace gp
