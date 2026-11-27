#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/snapshot.hpp"

namespace gp {

// Portable parsing/aggregation of the Windows PDH GPU counters
// (\GPU Engine(*), \GPU Process Memory(*), \GPU Adapter Memory(*)).

// "pid_19284_luid_0x00000000_0x0000F8A8_phys_0_eng_0_engtype_3D":
// luid = high << 32 | low; engtype is the rest of the name (may contain spaces).
struct EngineInstance {
    uint32_t pid;
    uint64_t luid;
    std::string engtype;
};
std::optional<EngineInstance> parse_engine_instance(std::string_view name);

// "[pid_<n>_]luid_0x<high>_0x<low>[_...]" -> (pid or 0, luid).
std::optional<std::pair<uint32_t, uint64_t>> parse_luid_instance(std::string_view name);

struct AdapterUse {
    uint64_t luid;
    double util;  // [0, 1]
};
struct ProcUse {
    uint32_t pid;
    uint64_t luid;
    std::string engine;  // busiest engine type
    double util;         // [0, 1]
};

// Engine utilisation percentages -> per (pid, luid) and per luid usage. For each
// group, instances are summed per engtype; util = max over engtypes (/100, clamped
// to [0, 1]) and engine = that engtype. Both outputs are replaced, sorted by key.
void aggregate_engines(const std::vector<std::pair<EngineInstance, double>>& in,
                       std::vector<AdapterUse>& adapters, std::vector<ProcUse>& procs);

// NVML gate for one NVIDIA adapter. NVML device queries can keep an Optimus dGPU
// out of D3cold, while the WDDM/PDH counters do not wake it. So NVML is queried
// only while the adapter is `active` (PDH shows dedicated memory in use, engine
// utilisation, or a process using it) and for `hold_s` seconds after the last
// activity. Updates `last_active_s` and returns true when NVML may be queried now.
bool nvml_gate(bool active, double now_s, std::optional<double>& last_active_s, double hold_s = 5.0);

// Engine utilisation below this (0.5 %) is background noise, not activity.
inline constexpr double kNvmlActiveUtil = 0.005;

// `active` input of nvml_gate for one NVIDIA adapter: PDH dedicated memory in use
// (`adapter_dedicated` bytes), adapter engine utilisation at or above
// kNvmlActiveUtil, or a process holding dedicated memory on its LUID. Idle
// contexts (0 B, 0 %) that dwm/System keep on every adapter do not count.
bool nvml_active(uint64_t adapter_dedicated, double adapter_util, bool proc_dedicated_on_luid);

// Integrated-GPU heuristic: less than 1 GiB of dedicated memory and not NVIDIA.
bool guess_integrated(GpuVendor vendor, uint64_t dedicated_bytes);

// Integrated flag of a GPU: the OS answer when there is one, else guess_integrated.
// The heuristic alone misses integrated GPUs with a large UMA carve-out (Radeon
// 680M reporting 2-4 GiB). OS answers: Windows, DXCore IsIntegrated matched by
// LUID; Linux amdgpu, whether sysfs mem_info_vram_vendor exists (the kernel hides
// it when the VRAM vendor is unknown, as on APUs: absent -> integrated).
bool resolve_integrated(std::optional<bool> os_is_integrated, GpuVendor vendor, uint64_t dedicated_bytes);

// PCI vendor id -> vendor (0x10DE NVIDIA, 0x1002/0x1022 AMD, 0x8086 Intel, 0x106B Apple).
GpuVendor vendor_from_pci(uint16_t vendor_id);

// GPU marketing name -> vendor (macOS IOAccelerator "model"). Case-sensitive
// substrings: "Apple" -> Apple, "AMD"/"Radeon" -> Amd, "Intel" -> Intel,
// "NVIDIA"/"GeForce" -> Nvidia, else Other.
GpuVendor vendor_from_name(std::string_view name);

// macOS IOAccelerator "PerformanceStatistics" values -> sample fields; every
// field it owns (util, shared_used, vram_used, vram_total) is reset first, so a
// missing or invalid value hides the metric. util_pct ("Device Utilization %",
// 0-100) is clamped to [0, 1]. Apple or integrated GPUs (unified memory):
// in_use_sys_mem ("In use system memory", bytes) -> shared_used, no VRAM. Others:
// vram_used ("vramUsedBytes") and vram_total_mb ("VRAM,totalMB", MiB) -> bytes,
// used clamped to total. Negative byte counts and a 0 MB total are ignored.
void apply_accel_stats(GpuSample& g, std::optional<int64_t> util_pct, std::optional<int64_t> in_use_sys_mem,
                       std::optional<int64_t> vram_used, std::optional<int64_t> vram_total_mb);

// Linux: may a device with this sysfs power/runtime_status be queried (NVML,
// amdgpu sysfs metrics)? False only for "suspended"/"suspending": querying would
// wake a runtime-suspended dGPU. Missing file ("") or "unsupported" -> true.
bool linux_nvml_allowed(std::string_view runtime_status);

// May a discrete Linux GPU be polled (NVML or amdgpu sysfs) this tick? Suspended/
// suspending -> false. A card whose sysfs power/control is not "auto" (missing, or
// "on": runtime PM disabled) can never runtime-suspend -> true every tick. For an
// "auto" card, polling every second keeps resetting its autosuspend timer, so (as
// the Windows NVML gate) it is polled every tick only while the last poll showed
// activity within hold_s (the caller sets last_active_s = now after an active poll:
// util >= kNvmlActiveUtil or a process holding VRAM); otherwise one probe every
// probe_s, leaving an idle card >= probe_s - hold_s without queries to suspend.
// Updates last_probe_s when it grants a probe.
bool linux_dgpu_poll(std::string_view runtime_status, std::string_view power_control, double now_s,
                     std::optional<double>& last_active_s, std::optional<double>& last_probe_s,
                     double hold_s = 5.0, double probe_s = 30.0);

// Lowercase "dddd:bb:dd.f": NVML's 8-digit domain cut to its last 4 digits, a
// missing domain becomes "0000", surrounding whitespace trimmed.
std::string normalize_pci_bus_id(std::string_view id);

}  // namespace gp
