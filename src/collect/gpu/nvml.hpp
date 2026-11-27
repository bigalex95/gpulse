#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gp {

// NVIDIA Management Library, loaded at runtime (nvml.dll from System32 on Windows,
// libnvidia-ml.so.1 elsewhere). No SDK dependency: the few structs are declared
// locally. Absence of the library is normal and silent.
class Nvml {
public:
    // nullptr when the library or nvmlInit_v2 is missing/failing, or when the
    // GPULSE_NO_NVML environment variable is set (non-empty, not "0").
    static std::unique_ptr<Nvml> load();
    ~Nvml();  // nvmlShutdown + unload
    Nvml(const Nvml&) = delete;
    Nvml& operator=(const Nvml&) = delete;

    struct Device {
        std::string name;
        std::string pci_bus_id;
        double util = 0;  // [0, 1]
        uint64_t mem_used = 0, mem_total = 0;
        bool util_valid = false, mem_valid = false;
        std::optional<double> temp_c, power_w, power_limit_w;
        std::optional<int> clock_core, clock_mem, pstate;
    };
    // Every device in NVML order. NVML initialises each GPU whose handle it gets,
    // so this wakes all of them; prefer device_by_pci() to target one card.
    std::vector<Device> devices();

    // One device by PCI bus id ("0000:01:00.0", any case/domain width) via the
    // optional nvmlDeviceGetHandleByPciBusId_v2: only that GPU is initialised.
    // nullopt when the symbol is missing or no device has that id.
    std::optional<Device> device_by_pci(std::string_view bus_id);

    // A process with a context on a device. vram empty when NVML does not report
    // it (common for graphics contexts); util = SM share in [0, 1], 0 when unknown.
    struct Proc {
        uint32_t pid;
        std::optional<uint64_t> vram;
        double util;
        std::string engine;  // "Compute" or "3D"
    };
    // Compute (_v3) + graphics (_v3) processes, util from nvmlDeviceGetProcessUtilization
    // (samples newer than the last call for that device). All three symbols are
    // optional: missing -> empty list / util 0. A pid in both lists appears once.
    std::vector<Proc> processes(std::size_t device_index);
    std::vector<Proc> processes_by_pci(std::string_view bus_id);

    // Test double without a library: device_by_pci answers through `device` (empty
    // -> nullopt), the other queries return nothing, and destruction (where the
    // real object calls nvmlShutdown) calls `on_shutdown`.
    struct Fake {
        std::function<std::optional<Device>(std::string_view bus_id)> device;
        std::function<void()> on_shutdown;
    };
    static std::unique_ptr<Nvml> fake(Fake f);

    struct Api;

private:
    Nvml() = default;
    std::unique_ptr<Fake> fake_;
    Device fill(void* handle);
    std::vector<Proc> processes_of(void* handle);
    void* lib_ = nullptr;
    std::unique_ptr<Api> api_;
    std::unordered_map<void*, unsigned long long> util_ts_;  // per device: last process sample time
};

}  // namespace gp
