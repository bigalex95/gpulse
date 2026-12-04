#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "core/snapshot.hpp"

#ifdef __linux__
#include <filesystem>
#include <functional>

#include "collect/gpu/nvml.hpp"
#endif

namespace gp {

// Fills the system part of a Snapshot: cpu, mem, disks, net, battery, uptime.
// Rate metrics need two samples; create() primes the baseline, so the first
// sample() taken >= ~100 ms later already has rates.
class SystemCollector {
public:
    // nullptr when the platform has no collector (callers treat it as "no system data").
    static std::unique_ptr<SystemCollector> create();
    virtual ~SystemCollector();
    virtual void sample(Snapshot& snap) = 0;
};

#ifdef __linux__
// Linux system collector reading procfs/sysfs under the given roots (tests pass a
// fixture tree). Missing or unreadable files hide their metrics; never throws.
std::unique_ptr<SystemCollector> make_linux_system_collector(std::filesystem::path proc_root = "/proc",
                                                             std::filesystem::path sys_root = "/sys");
#endif

// Fills Snapshot::gpus every call (discrete first, then integrated) and, when
// include_procs is true, Snapshot::gpu_procs. Per-process enumeration is the
// expensive part: callers pass include_procs at most once per 1000 ms and carry
// gpu_procs over on the other ticks (sample() leaves it untouched then).
class GpuCollector {
public:
    // nullptr when the platform has no GPU collector.
    static std::unique_ptr<GpuCollector> create();
    virtual ~GpuCollector();
    virtual void sample(Snapshot& snap, bool include_procs) = 0;
};

#ifdef __linux__
using NvmlLoader = std::function<std::unique_ptr<Nvml>()>;
// Linux GPU collector over sys_root/class/drm/card*: NVIDIA via NVML (loaded by
// load_nvml when an NVIDIA card is polled, released after a tick that polls none,
// never retried once a load fails), AMD via amdgpu sysfs, Intel listed by name.
// Suspended cards are listed without metrics and never queried; an idle awake dGPU
// that can autosuspend is probed only every 30 s (see linux_dgpu_poll). Missing
// files hide their metrics; never throws. On include_procs ticks, AMD and Intel processes
// come from the DRM client stats in proc_root/<pid>/fdinfo/<fd> (NVIDIA stays NVML-only;
// suspended cards are never read). `now` returns monotonic seconds (tests inject a clock);
// empty -> steady_clock.
std::unique_ptr<GpuCollector> make_linux_gpu_collector(std::filesystem::path sys_root = "/sys",
                                                       NvmlLoader load_nvml = &Nvml::load,
                                                       std::function<double()> now = {},
                                                       std::filesystem::path proc_root = "/proc");
#endif

#ifdef __APPLE__
// macOS GPU collector over the IOAccelerator services (enumerated once here):
// name from the registry "model", utilisation and memory from each sample's
// "PerformanceStatistics". No temperature, power or per-process data: gpu_procs
// is cleared on include_procs ticks. Never throws.
std::unique_ptr<GpuCollector> make_mac_gpu_collector();
#endif

// Executable file name of a process ("chrome.exe"); "pid <n>" when the process is
// gone, protected or nameless. Never empty.
std::string process_name(uint32_t pid);

// Releases pages touched only during collector start-up (PDH/DXGI initialisation)
// from the process working set; they are faulted back in only if used again.
// Call once after the collectors are created and have sampled. No-op off Windows.
void trim_working_set();

}  // namespace gp
