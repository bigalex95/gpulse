#if defined(__linux__)

#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "collect/collector.hpp"
#include "collect/procfs.hpp"
#include "collect/rate.hpp"

namespace gp {

namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr auto kSlowRefresh = std::chrono::seconds(10);  // mounts/statvfs, route, interface pick, IP
constexpr std::size_t kMaxFreqCpus = 64;                // cpufreq files read per sample (cost cap)

// Reads a whole file into `out` (reused buffer). Missing/unreadable -> false, `out` empty.
// procfs/sysfs files report size 0, so read until EOF.
bool read_file(const fs::path& p, std::string& out) {
    out.clear();
    std::FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    char buf[4096];
    for (;;) {
        const std::size_t n = std::fread(buf, 1, sizeof buf, f);
        out.append(buf, n);
        if (n < sizeof buf) break;
    }
    std::fclose(f);
    return true;
}

std::string_view trim(std::string_view s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string_view::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Integer content of a sysfs file (e.g. "54000\n"); nullopt when absent or not a number.
std::optional<long long> read_ll(const fs::path& p, std::string& buf) {
    if (!read_file(p, buf)) return std::nullopt;
    const std::string s(trim(buf));
    if (s.empty()) return std::nullopt;
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != '\0') return std::nullopt;
    return v;
}

bool starts_with(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

// "cpu12" -> true; "cpufreq", "cpuidle" -> false.
bool is_cpu_dir(std::string_view name) {
    if (!starts_with(name, "cpu") || name.size() == 3) return false;
    return std::all_of(name.begin() + 3, name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// Entries of a directory, sorted by name; empty when it does not exist.
std::vector<fs::path> list_dir(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    fs::directory_iterator it(dir, ec), end;
    for (; !ec && it != end; it.increment(ec)) out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return out;
}

// CPU temperature input file: hwmon named k10temp/zenpower (temp1_input), coretemp
// (the "Package id 0" input, else temp1_input) or cpu_thermal. Empty when none.
fs::path find_cpu_temp(const fs::path& sys_root) {
    std::string buf;
    for (const auto& dir : list_dir(sys_root / "class" / "hwmon")) {
        if (!read_file(dir / "name", buf)) continue;
        const std::string_view name = trim(buf);
        if (name == "k10temp" || name == "zenpower" || name == "cpu_thermal") return dir / "temp1_input";
        if (name == "coretemp") {
            for (const auto& f : list_dir(dir)) {
                const std::string fname = f.filename().string();
                if (!starts_with(fname, "temp") || fname.size() < 7 ||
                    fname.compare(fname.size() - 6, 6, "_label") != 0)
                    continue;
                if (read_file(f, buf) && trim(buf) == "Package id 0")
                    return dir / (fname.substr(0, fname.size() - 6) + "_input");
            }
            return dir / "temp1_input";
        }
    }
    return {};
}

// scaling_cur_freq files of the first kMaxFreqCpus CPUs (numeric order).
std::vector<fs::path> find_cpufreq(const fs::path& sys_root) {
    std::vector<std::pair<long, fs::path>> cpus;
    for (const auto& dir : list_dir(sys_root / "devices" / "system" / "cpu")) {
        const std::string name = dir.filename().string();
        if (!is_cpu_dir(name)) continue;
        std::error_code ec;
        const fs::path f = dir / "cpufreq" / "scaling_cur_freq";
        if (fs::exists(f, ec)) cpus.emplace_back(std::strtol(name.c_str() + 3, nullptr, 10), f);
    }
    std::sort(cpus.begin(), cpus.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<fs::path> out;
    for (std::size_t i = 0; i < cpus.size() && i < kMaxFreqCpus; ++i) out.push_back(std::move(cpus[i].second));
    return out;
}

// /proc/diskstats name of a mount's device: "/dev/sda2" -> "sda2"; symlinks such as
// /dev/mapper/vg-root or /dev/disk/by-uuid/... resolve to their target ("dm-0").
std::string disk_key(const std::string& device) {
    if (!starts_with(device, "/dev/")) return fs::path(device).filename().string();
    std::error_code ec;
    const fs::path real = fs::canonical(device, ec);
    return (ec ? fs::path(device) : real).filename().string();
}

// IPv4 address of `iface` via getifaddrs; empty when it has none.
std::string iface_ipv4(const std::string& iface) {
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return {};
    std::string ip;
    for (const ifaddrs* a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !a->ifa_name || iface != a->ifa_name)
            continue;
        char buf[INET_ADDRSTRLEN] = {};
        const auto* in = reinterpret_cast<const sockaddr_in*>(a->ifa_addr);
        if (inet_ntop(AF_INET, &in->sin_addr, buf, sizeof buf)) ip = buf;
        break;
    }
    freeifaddrs(list);
    return ip;
}

struct MountDisk {
    std::string key;  // diskstats name
    DiskSample space;  // name, used, total
};

class LinuxSystemCollector final : public SystemCollector {
public:
    LinuxSystemCollector(fs::path proc_root, fs::path sys_root)
        : proc_(std::move(proc_root)), sys_(std::move(sys_root)) {
        try {
            if (read_file(proc_ / "cpuinfo", buf_)) model_ = procfs::parse_cpu_model(buf_);
            temp_path_ = find_cpu_temp(sys_);
            freq_paths_ = find_cpufreq(sys_);
            battery_dir_ = find_battery();

            // Prime every delta-based source so the first sample() already has rates.
            if (read_file(proc_ / "stat", buf_)) prev_cpu_ = procfs::parse_proc_stat(buf_);
            const auto now = Clock::now();
            if (read_file(proc_ / "diskstats", buf_)) prev_io_ = procfs::parse_diskstats(buf_);
            prev_io_t_ = now;
            if (read_file(proc_ / "net" / "dev", buf_)) {
                const auto devs = procfs::parse_net_dev(buf_);
                pick_iface(devs, now);
                if (auto it = devs.find(iface_); it != devs.end()) {
                    net_prev_ = it->second;
                    net_prev_iface_ = iface_;
                }
            }
            net_prev_t_ = now;
        } catch (...) {
            // Out of memory at start-up: sample() fills what it can.
        }
    }

    void sample(Snapshot& snap) override {
        // A reused Snapshot must not keep or duplicate data from the last sample.
        snap.cpu.model.clear();
        snap.cpu.total = 0;
        snap.cpu.cores.clear();
        snap.cpu.freq_ghz.reset();
        snap.cpu.temp_c.reset();
        snap.mem = MemSample{};
        snap.disks.clear();
        snap.net.reset();
        snap.battery.reset();
        snap.uptime_s = 0;
        try {
            const auto now = Clock::now();
            sample_cpu(snap.cpu);
            sample_mem(snap.mem);
            sample_disks(snap.disks, now);
            sample_net(snap.net, now);
            sample_battery(snap.battery);
            if (read_file(proc_ / "uptime", buf_)) snap.uptime_s = procfs::parse_uptime(buf_);
        } catch (...) {
            // Allocation failure: keep whatever was filled; never let it escape.
        }
    }

private:
    fs::path find_battery() const {
        for (const auto& dir : list_dir(sys_ / "class" / "power_supply"))
            if (starts_with(dir.filename().string(), "BAT")) return dir;
        return {};
    }

    void sample_cpu(CpuSample& cpu) {
        cpu.model = model_;
        if (read_file(proc_ / "stat", buf_)) {
            auto cur = procfs::parse_proc_stat(buf_);
            if (!cur.empty() && !prev_cpu_.empty()) {
                cpu.total = procfs::busy_fraction(prev_cpu_[0], cur[0]);
                const std::size_t n = cur.size() - 1;
                cpu.cores.resize(n);
                if (cur.size() == prev_cpu_.size()) {
                    for (std::size_t i = 0; i < n; ++i)
                        cpu.cores[i] = procfs::busy_fraction(prev_cpu_[i + 1], cur[i + 1]);
                } else {
                    // CPU count changed (hotplug/offline): per-core deltas would pair
                    // different CPUs, so this one sample shows every core at the aggregate
                    // fraction (always valid); `cur` becomes the fresh baseline for next tick.
                    std::fill(cpu.cores.begin(), cpu.cores.end(), cpu.total);
                }
            }
            if (!cur.empty()) prev_cpu_ = std::move(cur);
        }
        if (!temp_path_.empty())
            if (auto mc = read_ll(temp_path_, buf_)) cpu.temp_c = static_cast<double>(*mc) / 1000.0;
        double sum_khz = 0;
        int n = 0;
        for (const auto& p : freq_paths_)
            if (auto khz = read_ll(p, buf_); khz && *khz > 0) {
                sum_khz += static_cast<double>(*khz);
                ++n;
            }
        if (n > 0) cpu.freq_ghz = sum_khz / n / 1e6;
    }

    void sample_mem(MemSample& mem) {
        if (!read_file(proc_ / "meminfo", buf_)) return;
        const auto mi = procfs::parse_meminfo(buf_);
        if (mi.total == 0) return;
        mem.total = mi.total;
        mem.available = std::min(mi.available, mi.total);
        mem.used = mi.total - mem.available;
        mem.cached = mi.cached;
        if (mi.swap_total > 0) {
            mem.swap_total = mi.swap_total;
            mem.swap_used = mi.swap_total - std::min(mi.swap_free, mi.swap_total);
        }
    }

    // Mount list and statvfs space at most every 10 s.
    void refresh_mounts(Clock::time_point now) {
        if (mounts_valid_ && now - mounts_time_ < kSlowRefresh) return;
        mounts_valid_ = true;
        mounts_time_ = now;
        mounts_.clear();
        if (!read_file(proc_ / "mounts", buf_)) return;
        auto parsed = procfs::parse_mounts(buf_);
        // Read-only mounts (WSL's kernel-headers disk, recovery partitions, ro bind mounts)
        // are noise; a read-only root (immutable distros) is still the system disk. Filtered
        // before real_mounts' per-device dedupe so a device whose shortest mount is ro still
        // shows up via its rw mount. Only block devices are stat'ed (no network fs stalls).
        parsed.erase(std::remove_if(parsed.begin(), parsed.end(),
                                    [](const procfs::MountEntry& m) {
                                        if (m.mount == "/" || !starts_with(m.device, "/dev/")) return false;
                                        struct statvfs st {};
                                        return statvfs(m.mount.c_str(), &st) == 0 && (st.f_flag & ST_RDONLY);
                                    }),
                     parsed.end());
        for (const auto& m : procfs::real_mounts(parsed)) {
            struct statvfs st {};
            if (statvfs(m.mount.c_str(), &st) != 0 || st.f_blocks == 0) continue;
            const uint64_t frsize = st.f_frsize ? st.f_frsize : st.f_bsize;
            MountDisk d;
            d.key = disk_key(m.device);
            d.space.name = m.mount;
            d.space.total = static_cast<uint64_t>(st.f_blocks) * frsize;
            d.space.used = static_cast<uint64_t>(st.f_blocks - std::min(st.f_bfree, st.f_blocks)) * frsize;
            mounts_.push_back(std::move(d));
        }
    }

    // Space from the 10 s cache; read/write rates from /proc/diskstats every sample.
    void sample_disks(std::vector<DiskSample>& disks, Clock::time_point now) {
        refresh_mounts(now);
        std::map<std::string, procfs::DiskIo> cur;
        const bool have_io = read_file(proc_ / "diskstats", buf_);
        if (have_io) cur = procfs::parse_diskstats(buf_);
        const double dt = std::chrono::duration<double>(now - prev_io_t_).count();
        disks.reserve(mounts_.size());
        for (const auto& m : mounts_) {
            DiskSample s = m.space;
            const auto c = cur.find(m.key);
            const auto p = prev_io_.find(m.key);
            if (c != cur.end() && p != prev_io_.end()) {
                s.read_bps = counter_rate(p->second.read_bytes, c->second.read_bytes, dt);
                s.write_bps = counter_rate(p->second.write_bytes, c->second.write_bytes, dt);
            }
            disks.push_back(std::move(s));
        }
        if (have_io) {
            prev_io_ = std::move(cur);
            prev_io_t_ = now;
        }
    }

    // Primary interface: the default route's, else the busiest non-lo one (by rx+tx).
    void pick_iface(const std::map<std::string, procfs::NetDev>& devs, Clock::time_point now) {
        pick_valid_ = true;
        pick_time_ = now;
        std::string pick;
        if (read_file(proc_ / "net" / "route", buf_))
            if (auto r = procfs::default_route_iface(buf_); r && devs.count(*r)) pick = *r;
        if (pick.empty()) {
            uint64_t best = 0;
            for (const auto& [name, d] : devs) {
                if (name == "lo") continue;
                const uint64_t total = d.rx + d.tx;
                if (pick.empty() || total > best) {
                    pick = name;
                    best = total;
                }
            }
        }
        if (pick != iface_ || !ip_valid_ || now - ip_time_ >= kSlowRefresh) {
            ip_ = pick.empty() ? std::string() : iface_ipv4(pick);
            ip_valid_ = true;
            ip_time_ = now;
        }
        iface_ = std::move(pick);
    }

    void sample_net(std::optional<NetSample>& net, Clock::time_point now) {
        if (!read_file(proc_ / "net" / "dev", buf_)) {
            net_prev_iface_.clear();
            return;
        }
        const auto devs = procfs::parse_net_dev(buf_);
        if (!pick_valid_ || now - pick_time_ >= kSlowRefresh || !devs.count(iface_)) pick_iface(devs, now);
        const auto it = devs.find(iface_);
        if (it == devs.end()) {
            net_prev_iface_.clear();
            return;
        }
        NetSample s;
        s.iface = iface_;
        s.ip = ip_;
        if (net_prev_iface_ == iface_) {
            const double dt = std::chrono::duration<double>(now - net_prev_t_).count();
            s.rx_bps = counter_rate(net_prev_.rx, it->second.rx, dt);
            s.tx_bps = counter_rate(net_prev_.tx, it->second.tx, dt);
        }  // primary changed: rates are 0 for this sample
        net = std::move(s);
        net_prev_ = it->second;
        net_prev_iface_ = iface_;
        net_prev_t_ = now;
    }

    void sample_battery(std::optional<BatterySample>& battery) {
        if (battery_dir_.empty()) return;
        const auto cap = read_ll(battery_dir_ / "capacity", buf_);
        if (!cap || *cap < 0 || *cap > 100) return;
        // "Full" = plugged in at 100%: counts as charging (on AC).
        bool charging = false;
        if (read_file(battery_dir_ / "status", buf_)) {
            const std::string_view st = trim(buf_);
            charging = st == "Charging" || st == "Full";
        }
        battery = BatterySample{static_cast<int>(*cap), charging};
    }

    fs::path proc_, sys_;
    std::string buf_;  // reused file buffer
    std::string model_;
    fs::path temp_path_, battery_dir_;
    std::vector<fs::path> freq_paths_;

    std::vector<procfs::CpuTimes> prev_cpu_;

    bool mounts_valid_ = false;
    Clock::time_point mounts_time_;
    std::vector<MountDisk> mounts_;
    std::map<std::string, procfs::DiskIo> prev_io_;
    Clock::time_point prev_io_t_;

    bool pick_valid_ = false;
    Clock::time_point pick_time_;
    std::string iface_;
    bool ip_valid_ = false;
    Clock::time_point ip_time_;
    std::string ip_;
    procfs::NetDev net_prev_;
    std::string net_prev_iface_;
    Clock::time_point net_prev_t_;
};

}  // namespace

std::unique_ptr<SystemCollector> make_linux_system_collector(std::filesystem::path proc_root,
                                                             std::filesystem::path sys_root) {
    return std::make_unique<LinuxSystemCollector>(std::move(proc_root), std::move(sys_root));
}

std::unique_ptr<SystemCollector> SystemCollector::create() { return make_linux_system_collector(); }

// Temporary stub so Linux links; GpuCollector::create moves to gpu_linux.cpp in Task 4.
std::unique_ptr<GpuCollector> GpuCollector::create() { return nullptr; }

std::string process_name(uint32_t pid) {
    std::string buf;
    try {
        if (read_file("/proc/" + std::to_string(pid) + "/comm", buf)) {
            const std::string_view name = trim(buf);
            if (!name.empty()) return std::string(name);
        }
    } catch (...) {
    }
    return "pid " + std::to_string(pid);
}

void trim_working_set() {}

}  // namespace gp

#endif  // __linux__
