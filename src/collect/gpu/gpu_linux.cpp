#if defined(__linux__)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "collect/collector.hpp"
#include "collect/gpu/gpu_merge.hpp"
#include "collect/gpu/nvml.hpp"
#include "collect/procfs.hpp"

namespace gp {

namespace {

namespace fs = std::filesystem;

constexpr uint64_t kProcMinVram = 32ull * 1024 * 1024;
constexpr double kProcMinUtil = 0.001;
constexpr const char* kPciIdsPaths[] = {"/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids"};

using procfs::read_file;
using procfs::read_u64;
using procfs::trim;

// "card0" -> 0; connectors ("card0-eDP-1") and anything else -> -1.
long card_number(std::string_view name) {
    if (name.substr(0, 4) != "card" || name.size() == 4) return -1;
    for (char c : name.substr(4))
        if (c < '0' || c > '9') return -1;
    return std::strtol(std::string(name.substr(4)).c_str(), nullptr, 10);
}

const char* vendor_label(GpuVendor v) {
    switch (v) {
        case GpuVendor::Nvidia: return "NVIDIA";
        case GpuVendor::Amd: return "AMD";
        case GpuVendor::Intel: return "Intel";
        case GpuVendor::Apple: return "Apple";
        default: return "Unknown";
    }
}

struct Card {
    fs::path dev;          // .../class/drm/cardN/device
    std::string bus_id;    // normalized "dddd:bb:dd.f"; empty when uevent lacks it
    GpuVendor vendor = GpuVendor::Other;
    std::string name;
    bool name_from_nvml = false;
    bool integrated = false;
    fs::path hwmon;        // first device/hwmon/hwmon* (AMD); empty when none
    std::optional<double> last_active, last_probe;  // linux_dgpu_poll state (discrete only)
};

// PCI GPUs under sys_root/class/drm in card-number order, duplicates (same bus id)
// dropped, then stably reordered: discrete first.
std::vector<Card> enumerate_cards(const fs::path& sys_root) {
    std::vector<std::pair<long, fs::path>> dirs;
    std::error_code ec;
    fs::directory_iterator it(sys_root / "class" / "drm", ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const long n = card_number(it->path().filename().string());
        if (n >= 0) dirs.emplace_back(n, it->path());
    }
    std::sort(dirs.begin(), dirs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    std::vector<Card> out;
    std::string buf;
    std::string pci_ids;
    bool pci_ids_read = false;
    for (const auto& [num, dir] : dirs) {
        Card c;
        c.dev = dir / "device";
        const auto vid = read_u64(c.dev / "vendor", buf, 16);
        if (!vid || *vid > 0xFFFF) continue;  // not a PCI device (simpledrm, vgem, ...)
        const auto did = read_u64(c.dev / "device", buf, 16).value_or(0) & 0xFFFF;
        c.vendor = vendor_from_pci(static_cast<uint16_t>(*vid));
        if (read_file(c.dev / "uevent", buf)) {
            std::string_view rest = buf;
            while (!rest.empty()) {
                const auto nl = rest.find('\n');
                const std::string_view line = rest.substr(0, nl);
                constexpr std::string_view kSlot = "PCI_SLOT_NAME=";
                if (line.substr(0, kSlot.size()) == kSlot) c.bus_id = normalize_pci_bus_id(line.substr(kSlot.size()));
                if (nl == std::string_view::npos) break;
                rest.remove_prefix(nl + 1);
            }
        }
        if (!c.bus_id.empty() &&
            std::any_of(out.begin(), out.end(), [&](const Card& x) { return x.bus_id == c.bus_id; }))
            continue;

        if (read_file(c.dev / "product_name", buf)) c.name = std::string(trim(buf));
        if (c.name.empty()) {
            if (!pci_ids_read) {
                pci_ids_read = true;
                for (const char* p : kPciIdsPaths)
                    if (read_file(p, pci_ids) && !pci_ids.empty()) break;
            }
            if (auto n = procfs::pci_ids_lookup(pci_ids, static_cast<uint16_t>(*vid), static_cast<uint16_t>(did));
                n && !n->empty())
                c.name = std::move(*n);
        }
        if (c.name.empty()) {
            char label[64];
            std::snprintf(label, sizeof label, "%s GPU [%04llx:%04llx]", vendor_label(c.vendor),
                          static_cast<unsigned long long>(*vid), static_cast<unsigned long long>(did));
            c.name = label;
        }

        uint64_t vram_total = 0;
        std::optional<bool> os_integrated;
        if (c.vendor == GpuVendor::Amd) {
            // amdgpu hides mem_info_vram_vendor when the VRAM vendor is unknown, as on
            // APUs, whose UMA carve-out (often 2-4 GiB) defeats the size heuristic.
            // Only trusted when the amdgpu memory attributes are there at all.
            if (const auto total = read_u64(c.dev / "mem_info_vram_total", buf)) {
                vram_total = *total;
                os_integrated = !fs::exists(c.dev / "mem_info_vram_vendor", ec);
                ec.clear();
            }
            std::vector<fs::path> hw;
            fs::directory_iterator h(c.dev / "hwmon", ec), hend;
            for (; !ec && h != hend; h.increment(ec)) hw.push_back(h->path());
            ec.clear();
            std::sort(hw.begin(), hw.end());
            if (!hw.empty()) c.hwmon = hw.front();
        }
        c.integrated = resolve_integrated(os_integrated, c.vendor, vram_total);
        out.push_back(std::move(c));
    }
    std::stable_partition(out.begin(), out.end(), [](const Card& x) { return !x.integrated; });
    return out;
}

class LinuxGpuCollector final : public GpuCollector {
public:
    LinuxGpuCollector(fs::path sys_root, NvmlLoader load, std::function<double()> now)
        : load_(std::move(load)), now_(std::move(now)) {
        if (!now_) {
            const auto t0 = std::chrono::steady_clock::now();
            now_ = [t0] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
        }
        try {
            cards_ = enumerate_cards(sys_root);
        } catch (...) {
            cards_.clear();  // out of memory at start-up: no GPUs listed
        }
    }

    void sample(Snapshot& snap, bool include_procs) override {
        // A reused Snapshot must not keep or duplicate data from the last sample.
        snap.gpus.clear();
        if (include_procs) snap.gpu_procs.clear();
        bool nvml_used = false;
        try {
            const double now = now_();
            snap.gpus.reserve(cards_.size());
            // Every card is pushed, polled or not, so gpu_procs' gpu_index = i matches
            // the card's position in snap.gpus.
            for (std::size_t i = 0; i < cards_.size(); ++i) {
                Card& c = cards_[i];
                GpuSample g;
                g.vendor = c.vendor;
                g.integrated = c.integrated;
                if (c.vendor == GpuVendor::Nvidia || c.vendor == GpuVendor::Amd) {
                    // Runtime-suspended card: querying it (NVML or amdgpu sysfs metrics)
                    // would wake it. An awake idle dGPU that can autosuspend
                    // (power/control "auto") is only probed every 30 s so its timer can
                    // expire (linux_dgpu_poll); integrated GPUs and cards with runtime PM
                    // off are polled every tick. Not polled -> name only.
                    std::string status, control;
                    read_file(c.dev / "power" / "runtime_status", status);
                    if (!c.integrated) read_file(c.dev / "power" / "control", control);
                    const bool poll = c.integrated
                                          ? linux_nvml_allowed(status)
                                          : linux_dgpu_poll(status, control, now, c.last_active, c.last_probe);
                    if (poll) {
                        const bool nv = c.vendor == GpuVendor::Nvidia;
                        nvml_used = nvml_used || nv;
                        const bool active = nv ? sample_nvidia(c, g, include_procs, i, snap) : sample_amd(c, g);
                        if (active) c.last_active = now;
                    }
                }
                g.name = c.name;
                snap.gpus.push_back(std::move(g));
            }
        } catch (...) {
            // Allocation failure: keep whatever was filled; never let it escape.
        }
        // No NVIDIA card polled this tick (hold expired, between probes, or
        // suspended): nvmlShutdown releases the device handles, which could keep an
        // RTD3 dGPU in D0. Re-initialised on the next poll, at most every 30 s idle.
        if (!nvml_used) nvml_.reset();
    }

private:
    // Fills NVML metrics (and processes on include_procs ticks). True when the card
    // is active: util >= kNvmlActiveUtil or a process holds VRAM on it.
    bool sample_nvidia(Card& c, GpuSample& g, bool include_procs, std::size_t index, Snapshot& snap) {
        if (!nvml_ && !nvml_absent_) {
            if (load_) nvml_ = load_();
            nvml_absent_ = !nvml_;  // library missing/failing: never retried
        }
        if (!nvml_ || c.bus_id.empty()) return false;
        // By PCI bus id: NVML initialises only this GPU, never a suspended sibling.
        const auto d = nvml_->device_by_pci(c.bus_id);
        if (!d) return false;
        if (!d->name.empty() && !c.name_from_nvml) {
            c.name = d->name;
            c.name_from_nvml = true;
        }
        bool active = false;
        if (d->util_valid) {
            g.util = d->util;
            active = d->util >= kNvmlActiveUtil;
        }
        if (d->mem_valid) {
            g.vram_used = d->mem_used;
            g.vram_total = d->mem_total;
        }
        g.temp_c = d->temp_c;
        g.power_w = d->power_w;
        g.power_limit_w = d->power_limit_w;
        g.clock_core_mhz = d->clock_core;
        g.clock_mem_mhz = d->clock_mem;
        g.pstate = d->pstate;
        if (!include_procs) return active;
        for (auto& p : nvml_->processes_by_pci(c.bus_id)) {
            if (p.vram.value_or(0) > 0) active = true;
            if (p.util < kProcMinUtil && p.vram.value_or(0) < kProcMinVram) continue;
            snap.gpu_procs.push_back(
                {p.pid, process_name(p.pid), static_cast<int>(index), std::move(p.engine), p.util, p.vram});
        }
        return active;
    }

    // amdgpu sysfs metrics. True when gpu_busy_percent >= kNvmlActiveUtil.
    bool sample_amd(const Card& c, GpuSample& g) {
        bool active = false;
        if (auto busy = read_u64(c.dev / "gpu_busy_percent", buf_)) {
            g.util = std::min(1.0, static_cast<double>(*busy) / 100.0);
            active = *g.util >= kNvmlActiveUtil;
        }
        const auto total = read_u64(c.dev / "mem_info_vram_total", buf_);
        const auto used = read_u64(c.dev / "mem_info_vram_used", buf_);
        if (total && *total > 0) g.vram_total = *total;
        if (used) g.vram_used = *used;
        if (c.integrated)
            if (auto gtt = read_u64(c.dev / "mem_info_gtt_used", buf_)) g.shared_used = *gtt;
        if (c.hwmon.empty()) return active;
        if (auto mc = read_u64(c.hwmon / "temp1_input", buf_)) g.temp_c = static_cast<double>(*mc) / 1000.0;
        auto uw = read_u64(c.hwmon / "power1_average", buf_);
        if (!uw) uw = read_u64(c.hwmon / "power1_input", buf_);
        if (uw) g.power_w = static_cast<double>(*uw) / 1e6;
        return active;
    }

    NvmlLoader load_;
    std::function<double()> now_;  // seconds, monotonic
    std::vector<Card> cards_;
    // Loaded when an NVIDIA card is polled, released (nvmlShutdown) after a tick
    // that polls none, loaded again on the next poll.
    std::unique_ptr<Nvml> nvml_;
    bool nvml_absent_ = false;  // a load failed: no NVML for this process
    std::string buf_;  // reused file buffer
};

}  // namespace

std::unique_ptr<GpuCollector> make_linux_gpu_collector(std::filesystem::path sys_root, NvmlLoader load_nvml,
                                                       std::function<double()> now) {
    return std::make_unique<LinuxGpuCollector>(std::move(sys_root), std::move(load_nvml), std::move(now));
}

std::unique_ptr<GpuCollector> GpuCollector::create() { return make_linux_gpu_collector(); }

}  // namespace gp

#endif  // __linux__
