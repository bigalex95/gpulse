#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gp {

// Units: byte quantities are uint64_t bytes, rates are double bytes/s,
// utilisation is double in [0, 1]. Missing metrics are std::nullopt.

struct CpuSample {
    std::string model;
    double total = 0;
    std::vector<double> cores;
    std::optional<double> freq_ghz;
    std::optional<double> temp_c;
};

struct MemSample {
    uint64_t total = 0, used = 0, available = 0, cached = 0;
    std::optional<uint64_t> commit_used, commit_limit, swap_used, swap_total;
};

struct DiskSample {
    std::string name;
    uint64_t used = 0, total = 0;
    std::optional<double> used_frac;  // df's percentage (Linux): used / (used + avail); else used / total
    std::optional<double> read_bps, write_bps;
};

struct NetSample {
    std::string iface, ip;
    double rx_bps = 0, tx_bps = 0;
};

enum class GpuVendor { Nvidia, Amd, Intel, Apple, Other };

struct GpuSample {
    std::string name;
    GpuVendor vendor = GpuVendor::Other;
    bool integrated = false;
    bool asleep = false;  // dGPU runtime-suspended; metrics deliberately not read so it is not woken
    std::optional<double> util;
    std::optional<uint64_t> vram_used, vram_total, shared_used;
    std::optional<double> temp_c, power_w;
    std::optional<double> power_limit_w;  // enforced board limit (NVML); PWR gauge scale
    std::optional<int> clock_core_mhz, clock_mem_mhz, pstate;
};

struct GpuProc {
    uint32_t pid = 0;
    std::string name;
    int gpu_index = 0;
    std::string engine;
    double util = 0;
    std::optional<uint64_t> vram;
};

struct BatterySample {
    int percent = 0;
    bool charging = false;
};

struct Snapshot {
    CpuSample cpu;
    MemSample mem;
    std::vector<DiskSample> disks;
    std::optional<NetSample> net;
    std::vector<GpuSample> gpus;  // index 0 = primary (discrete preferred)
    std::vector<GpuProc> gpu_procs;
    std::optional<BatterySample> battery;
    uint64_t uptime_s = 0;
};

}  // namespace gp
