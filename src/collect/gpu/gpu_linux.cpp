#if defined(__linux__)

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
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
// A card that wakes after a suspend is probed at once only when its last probe is at least
// this old; otherwise the normal 30 s schedule applies, so a GPU woken often by something
// else is not kept awake by our probes.
constexpr double kWakeProbeGap = 5.0;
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

// "renderD128" -> true; connectors and anything else -> false.
bool is_render_node(std::string_view name) {
    if (name.substr(0, 7) != "renderD" || name.size() == 7) return false;
    for (char c : name.substr(7))
        if (c < '0' || c > '9') return false;
    return true;
}

// Normalized PCI_SLOT_NAME of a uevent file's text; empty when absent.
std::string slot_from_uevent(std::string_view text) {
    constexpr std::string_view kSlot = "PCI_SLOT_NAME=";
    std::string_view rest = text;
    std::string slot;
    while (!rest.empty()) {
        const auto nl = rest.find('\n');
        const std::string_view line = rest.substr(0, nl);
        if (line.substr(0, kSlot.size()) == kSlot) slot = normalize_pci_bus_id(line.substr(kSlot.size()));
        if (nl == std::string_view::npos) break;
        rest.remove_prefix(nl + 1);
    }
    return slot;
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
    fs::path dev;          // .../class/drm/cardN/device, or .../bus/pci/devices/<id> (no DRM node)
    std::string bus_id;    // normalized "dddd:bb:dd.f"; empty when uevent lacks it
    GpuVendor vendor = GpuVendor::Other;
    std::string name;
    bool name_from_nvml = false;
    bool integrated = false;
    bool was_asleep = false;  // last tick saw it runtime-suspended
    fs::path hwmon;        // first device/hwmon/hwmon*; empty when none
    std::optional<double> last_active, last_probe;  // linux_dgpu_poll state (discrete only)
    std::optional<GpuSample> held;  // last polled metrics, reported between probes
};

// One enumeration candidate: the PCI device directory and, when known up front, its bus id.
struct Candidate {
    fs::path dev;
    std::string bus_id;
};

// True for a canonical "dddd:bb:dd.f" PCI bus id (lowercase hex), e.g. "0000:00:02.0".
bool is_pci_bus_id(std::string_view s) {
    if (s.size() != 12) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (i == 4 || i == 7) {
            if (c != ':') return false;
        } else if (i == 10) {
            if (c != '.') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

// Nearest component of the resolved device path, from the leaf up, that is a PCI bus id:
// for a virtio-gpu in a VM ".../0000:00:02.0/virtio0" it is the parent. Empty when none.
std::string pci_bus_id_from_path(const fs::path& dev) {
    std::error_code ec;
    const fs::path canon = fs::canonical(dev, ec);
    if (ec) return {};
    for (auto it = canon.end(); it != canon.begin();) {
        --it;
        const std::string name = normalize_pci_bus_id(it->string());
        if (is_pci_bus_id(name)) return name;
    }
    return {};
}

// PCI display-class device (class code 0x03xxxx), e.g. 0x030000 VGA, 0x030200 3D, 0x038000 other.
bool is_display_class(const fs::path& dev, std::string& buf) {
    const auto cls = read_u64(dev / "class", buf, 16);
    return cls && ((*cls >> 16) & 0xFF) == 0x03;
}

// PCI GPUs: the DRM cards under sys_root/class/drm in card-number order, then display-class
// devices under sys_root/bus/pci/devices without a DRM node (the driver, e.g. nvidia-drm,
// is not loaded, and bound to a real driver, not vfio-pci/pci-stub) in bus-id order. Duplicates (same bus id) dropped, then stably reordered:
// discrete first.
std::vector<Card> enumerate_cards(const fs::path& sys_root) {
    std::vector<std::pair<long, fs::path>> dirs;
    std::error_code ec;
    fs::directory_iterator it(sys_root / "class" / "drm", ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const long n = card_number(it->path().filename().string());
        if (n >= 0) dirs.emplace_back(n, it->path());
    }
    std::sort(dirs.begin(), dirs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    std::vector<Candidate> cands;
    for (const auto& d : dirs) cands.push_back({d.second / "device", {}});
    const std::size_t n_drm = cands.size();

    std::vector<fs::path> pci;
    ec.clear();
    fs::directory_iterator pit(sys_root / "bus" / "pci" / "devices", ec);
    for (; !ec && pit != end; pit.increment(ec)) pci.push_back(pit->path());
    std::sort(pci.begin(), pci.end());
    std::string buf;
    for (const auto& dir : pci) {
        if (!is_display_class(dir, buf)) continue;
        ec.clear();
        const std::string drv = fs::read_symlink(dir / "driver", ec).filename().string();
        if (ec || drv.empty() || drv == "vfio-pci" || drv == "pci-stub") continue;
        cands.push_back({dir, normalize_pci_bus_id(dir.filename().string())});
    }

    std::vector<Card> out;
    std::string pci_ids;
    bool pci_ids_read = false;
    for (std::size_t ci = 0; ci < cands.size(); ++ci) {
        Card c;
        c.dev = cands[ci].dev;
        c.bus_id = cands[ci].bus_id;
        const bool from_pci = ci >= n_drm;
        const auto vid = read_u64(c.dev / "vendor", buf, 16);
        if (!vid || *vid > 0xFFFF) continue;  // not a PCI device (simpledrm, vgem, ...)
        const auto did = read_u64(c.dev / "device", buf, 16).value_or(0) & 0xFFFF;
        c.vendor = vendor_from_pci(static_cast<uint16_t>(*vid));
        if (!from_pci && read_file(c.dev / "uevent", buf)) c.bus_id = slot_from_uevent(buf);
        if (c.bus_id.empty())  // no PCI_SLOT_NAME: nearest PCI bus id in the resolved device path
            c.bus_id = pci_bus_id_from_path(c.dev);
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
        }
        std::vector<fs::path> hw;
        fs::directory_iterator h(c.dev / "hwmon", ec), hend;
        for (; !ec && h != hend; h.increment(ec)) hw.push_back(h->path());
        ec.clear();
        std::sort(hw.begin(), hw.end());
        if (!hw.empty()) c.hwmon = hw.front();
        c.integrated = resolve_integrated(os_integrated, c.vendor, vram_total);
        out.push_back(std::move(c));
    }
    std::stable_partition(out.begin(), out.end(), [](const Card& x) { return !x.integrated; });
    return out;
}

class LinuxGpuCollector final : public GpuCollector {
public:
    LinuxGpuCollector(fs::path sys_root, NvmlLoader load, std::function<double()> now, fs::path proc_root)
        : load_(std::move(load)), now_(std::move(now)), proc_root_(std::move(proc_root)) {
        if (!now_) {
            const auto t0 = std::chrono::steady_clock::now();
            now_ = [t0] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
        }
        try {
            cards_ = enumerate_cards(sys_root);
        } catch (...) {
            cards_.clear();  // out of memory at start-up: no GPUs listed
        }
        try {
            map_drm_nodes(sys_root);
        } catch (...) {
            nodes_.clear();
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
                // Runtime-suspended card: querying it (NVML or amdgpu sysfs metrics) would
                // wake it, so nothing is read and the sample is marked asleep. An awake idle
                // dGPU that can autosuspend (power/control "auto") is only probed every 30 s
                // so its timer can expire (linux_dgpu_poll); integrated GPUs and cards with
                // runtime PM off are polled every tick. Between probes the last polled
                // metrics are reported again.
                std::string status, control;
                read_file(c.dev / "power" / "runtime_status", status);
                if (c.was_asleep && linux_nvml_allowed(status)) {
                    // First awake tick: probe now only if the last probe is old enough.
                    c.was_asleep = false;
                    if (!c.last_probe || now - *c.last_probe >= kWakeProbeGap) c.last_probe.reset();
                }
                if (!c.integrated) read_file(c.dev / "power" / "control", control);
                const bool allowed = linux_nvml_allowed(status);
                const bool poll = c.integrated ? allowed
                                               : linux_dgpu_poll(status, control, now, c.last_active, c.last_probe);
                if (!allowed) {
                    c.held.reset();
                    c.was_asleep = true;
                    g.asleep = true;
                } else if (poll) {
                    bool active = false;
                    if (c.vendor == GpuVendor::Nvidia) {
                        nvml_used = true;
                        // Not served by NVML (nouveau, library missing): hwmon like any other card.
                        const auto nv = sample_nvidia(c, g, include_procs, i, snap);
                        active = nv ? *nv : sample_hwmon(c, g);
                    } else if (c.vendor == GpuVendor::Amd) {
                        active = sample_amd(c, g);
                    } else {
                        sample_hwmon(c, g);
                    }
                    if (active) c.last_active = now;
                    c.held = g;
                } else if (c.held) {
                    g = *c.held;
                }
                g.name = c.name;
                snap.gpus.push_back(std::move(g));
            }
            if (include_procs) sample_fdinfo_procs(snap, now);
        } catch (...) {
            // Allocation failure: keep whatever was filled; never let it escape.
        }
        // No NVIDIA card polled this tick (hold expired, between probes, or
        // suspended): nvmlShutdown releases the device handles, which could keep an
        // RTD3 dGPU in D0. Re-initialised on the next poll, at most every 30 s idle.
        if (!nvml_used) nvml_.reset();
    }

private:
    // Fills NVML metrics (and processes on include_procs ticks). nullopt when NVML does
    // not serve the card; else whether it is active: util >= kNvmlActiveUtil or a
    // process holds VRAM on it.
    std::optional<bool> sample_nvidia(Card& c, GpuSample& g, bool include_procs, std::size_t index, Snapshot& snap) {
        if (!nvml_ && !nvml_absent_) {
            if (load_) nvml_ = load_();
            nvml_absent_ = !nvml_;  // library missing/failing: never retried
        }
        if (!nvml_ || c.bus_id.empty()) return std::nullopt;
        // By PCI bus id: NVML initialises only this GPU, never a suspended sibling.
        const auto d = nvml_->device_by_pci(c.bus_id);
        if (!d) return std::nullopt;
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

    // DRM node name ("card0", "renderD128") -> index in cards_, by PCI bus id.
    void map_drm_nodes(const fs::path& sys_root) {
        std::error_code ec;
        fs::directory_iterator it(sys_root / "class" / "drm", ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().string();
            if (card_number(name) < 0 && !is_render_node(name)) continue;
            const fs::path dev = it->path() / "device";
            std::string bus;
            if (read_file(dev / "uevent", buf_)) bus = slot_from_uevent(buf_);
            if (bus.empty()) bus = pci_bus_id_from_path(dev);
            if (bus.empty()) continue;
            for (std::size_t i = 0; i < cards_.size(); ++i)
                if (cards_[i].bus_id == bus) {
                    nodes_[name] = i;
                    break;
                }
        }
    }

    // Counters of one DRM client at its last reading.
    struct ClientPrev {
        double t = 0;
        std::map<std::string, uint64_t> engine_ns, cycles, total_cycles;
    };
    using ClientKey = std::pair<std::string, uint64_t>;  // (pdev, client id)

    // Engine name of fdinfo -> process engine label.
    static std::string engine_label(const std::string& name) {
        std::string e = name;
        for (char& c : e)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        const auto has = [&](std::string_view p) { return e.compare(0, p.size(), p) == 0; };
        if (has("gfx") || has("render") || has("rcs")) return "3D";
        if (has("compute") || has("ccs")) return "Compute";
        if (has("copy") || has("bcs") || has("dma") || has("sdma")) return "Copy";
        if (has("video-enhance") || has("vecs")) return "VideoEnhance";
        if (has("enc")) return "Encode";
        if (has("dec") || has("vcs") || has("video") || has("vcn") || has("jpeg")) return "Video";
        return name;
    }

    // Per-engine utilisation [0, 1] of one client since its previous reading. Engines of the
    // reading are always listed (0 without a usable previous value).
    static std::map<std::string, double> client_util(const procfs::DrmFdinfo& d, const ClientPrev* prev,
                                                     double now) {
        std::map<std::string, double> out;
        const double dt = prev ? now - prev->t : 0.0;
        const auto delta = [](const std::map<std::string, uint64_t>& p, const std::string& k, uint64_t cur)
            -> std::optional<double> {
            const auto it = p.find(k);
            if (it == p.end() || cur < it->second) return std::nullopt;
            return static_cast<double>(cur - it->second);
        };
        for (const auto& [e, ns] : d.engine_ns) {
            double u = 0;
            if (prev && dt > 0)
                if (const auto dn = delta(prev->engine_ns, e, ns)) {
                    const auto cap = d.engine_capacity.find(e);
                    const double k = cap != d.engine_capacity.end() && cap->second > 0 ? cap->second : 1.0;
                    u = *dn / (dt * 1e9 * k);
                }
            out[e] = std::clamp(u, 0.0, 1.0);
        }
        for (const auto& [e, cy] : d.cycles) {
            const auto tot = d.total_cycles.find(e);
            double u = 0;
            if (prev && tot != d.total_cycles.end())
                if (const auto dc = delta(prev->cycles, e, cy))
                    if (const auto dtot = delta(prev->total_cycles, e, tot->second); dtot && *dtot > 0)
                        u = *dc / *dtot;
            double& slot = out[e];
            slot = std::max(slot, std::clamp(u, 0.0, 1.0));
        }
        return out;
    }

    // AMD/Intel processes from DRM client stats in proc_root/<pid>/fdinfo/<fd>. Skips cards
    // that are asleep this tick (their client stats are never read) and NVIDIA (NVML only).
    // Every error just skips the entry.
    void sample_fdinfo_procs(Snapshot& snap, double now) {
        std::vector<char> eligible(cards_.size(), 0);
        bool any = false;
        for (std::size_t i = 0; i < cards_.size() && i < snap.gpus.size(); ++i)
            if (cards_[i].vendor != GpuVendor::Nvidia && !snap.gpus[i].asleep && !cards_[i].bus_id.empty())
                eligible[i] = any = 1;
        if (!any) return;
        try {
            std::error_code ec;
            std::vector<std::pair<uint32_t, fs::path>> pids;
            fs::directory_iterator it(proc_root_, ec), end;
            for (; !ec && it != end; it.increment(ec)) {
                const std::string name = it->path().filename().string();
                uint32_t pid = 0;
                const auto r = std::from_chars(name.data(), name.data() + name.size(), pid);
                if (name.empty() || r.ec != std::errc{} || r.ptr != name.data() + name.size()) continue;
                pids.emplace_back(pid, it->path());
            }
            std::sort(pids.begin(), pids.end());

            struct Agg {
                std::map<std::string, double> util;
                uint64_t memory = 0;
            };
            std::map<std::pair<uint32_t, std::size_t>, Agg> aggs;
            std::set<ClientKey> seen;
            std::map<ClientKey, ClientPrev> next;
            std::vector<std::string> fds;
            for (const auto& [pid, dir] : pids) {
                fds.clear();
                ec.clear();
                // fd dir unreadable (another user's process): fdinfo may still be readable.
                fs::directory_iterator fi(dir / "fd", ec);
                if (ec) {
                    ec.clear();
                    fi = fs::directory_iterator(dir / "fdinfo", ec);
                }
                for (; !ec && fi != end; fi.increment(ec)) fds.push_back(fi->path().filename().string());
                for (const auto& fd : fds) {
                    std::error_code lec;
                    const fs::path target = fs::read_symlink(dir / "fd" / fd, lec);
                    if (!lec) {
                        const std::string t = target.string();
                        constexpr std::string_view kDri = "/dev/dri/";
                        if (t.compare(0, kDri.size(), kDri) != 0) continue;
                        const auto n = nodes_.find(t.substr(kDri.size()));
                        if (n == nodes_.end() || !eligible[n->second]) continue;
                    }
                    if (!read_file(dir / "fdinfo" / fd, buf_)) continue;
                    const auto info = procfs::parse_drm_fdinfo(buf_);
                    if (!info) continue;
                    std::size_t card = cards_.size();
                    for (std::size_t i = 0; i < cards_.size(); ++i)
                        if (eligible[i] && cards_[i].bus_id == info->pdev) card = i;
                    if (card == cards_.size()) continue;
                    ClientKey key{info->pdev, info->client_id};
                    if (!seen.insert(key).second) continue;  // shared client: first pid owns it
                    const auto pv = clients_.find(key);
                    Agg& a = aggs[{pid, card}];
                    for (const auto& [e, u] : client_util(*info, pv == clients_.end() ? nullptr : &pv->second, now))
                        a.util[e] += u;
                    a.memory += info->memory;
                    next[std::move(key)] = {now, info->engine_ns, info->cycles, info->total_cycles};
                }
            }
            clients_ = std::move(next);

            std::string comm;
            for (const auto& [k, a] : aggs) {
                double util = 0;
                const std::string* best = nullptr;
                for (const auto& [e, u] : a.util)
                    if (u > util) {
                        util = u;
                        best = &e;
                    }
                util = std::min(util, 1.0);
                std::string engine;
                if (best) {
                    engine = engine_label(*best);
                } else if (!a.util.empty()) {  // idle: a gfx-like engine, else the first
                    engine = engine_label(a.util.begin()->first);
                    for (const auto& [e, u] : a.util)
                        if (engine_label(e) == "3D") engine = "3D";
                }
                if (util < kProcMinUtil && a.memory < kProcMinVram) continue;
                std::string name = "pid " + std::to_string(k.first);
                if (read_file(proc_root_ / std::to_string(k.first) / "comm", comm))
                    if (const auto t = trim(comm); !t.empty()) name = std::string(t);
                snap.gpu_procs.push_back({k.first, std::move(name), static_cast<int>(k.second), std::move(engine), util,
                                          a.memory > 0 ? std::optional<uint64_t>(a.memory) : std::nullopt});
            }
        } catch (...) {
            // Allocation failure: keep whatever was filled; never let it escape.
        }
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
        sample_hwmon(c, g);
        return active;
    }

    // hwmon temperature and power (any vendor). Never active: it has no utilisation.
    bool sample_hwmon(const Card& c, GpuSample& g) {
        if (c.hwmon.empty()) return false;
        if (auto mc = read_u64(c.hwmon / "temp1_input", buf_)) g.temp_c = static_cast<double>(*mc) / 1000.0;
        auto uw = read_u64(c.hwmon / "power1_average", buf_);
        if (!uw) uw = read_u64(c.hwmon / "power1_input", buf_);
        if (uw) g.power_w = static_cast<double>(*uw) / 1e6;
        return false;
    }

    NvmlLoader load_;
    std::function<double()> now_;  // seconds, monotonic
    std::vector<Card> cards_;
    // Loaded when an NVIDIA card is polled, released (nvmlShutdown) after a tick
    // that polls none, loaded again on the next poll.
    std::unique_ptr<Nvml> nvml_;
    bool nvml_absent_ = false;  // a load failed: no NVML for this process
    std::string buf_;  // reused file buffer
    fs::path proc_root_;
    std::map<std::string, std::size_t> nodes_;  // DRM node name -> index in cards_
    std::map<ClientKey, ClientPrev> clients_;   // last fdinfo reading per DRM client
};

}  // namespace

std::unique_ptr<GpuCollector> make_linux_gpu_collector(std::filesystem::path sys_root, NvmlLoader load_nvml,
                                                       std::function<double()> now, std::filesystem::path proc_root) {
    return std::make_unique<LinuxGpuCollector>(std::move(sys_root), std::move(load_nvml), std::move(now),
                                               std::move(proc_root));
}

std::unique_ptr<GpuCollector> GpuCollector::create() { return make_linux_gpu_collector(); }

}  // namespace gp

#endif  // __linux__
