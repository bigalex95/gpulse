#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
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
    std::vector<Device> devices();

    struct Api;

private:
    Nvml() = default;
    void* lib_ = nullptr;
    std::unique_ptr<Api> api_;
};

}  // namespace gp
