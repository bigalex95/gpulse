#if defined(__APPLE__)

#include <mach/mach.h>
#include <sys/types.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_var.h>  // struct if_data
#include <netinet/in.h>
#include <arpa/inet.h>
#include <libproc.h>

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "collect/collector.hpp"
#include "collect/macstat.hpp"
#include "collect/rate.hpp"

namespace gp {

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kSlowRefresh = std::chrono::seconds(10);  // mounts/statfs, battery, interface pick

// Owns one CoreFoundation reference from a Copy/Create call; CFRelease on scope exit.
class CfRef {
public:
    explicit CfRef(CFTypeRef r = nullptr) : r_(r) {}
    ~CfRef() {
        if (r_) CFRelease(r_);
    }
    CfRef(const CfRef&) = delete;
    CfRef& operator=(const CfRef&) = delete;
    CFTypeRef get() const { return r_; }

private:
    CFTypeRef r_;
};

// Owns one IOKit object (service, iterator); IOObjectRelease on scope exit.
class IoRef {
public:
    explicit IoRef(io_object_t o = IO_OBJECT_NULL) : o_(o) {}
    ~IoRef() {
        if (o_ != IO_OBJECT_NULL) IOObjectRelease(o_);
    }
    IoRef(const IoRef&) = delete;
    IoRef& operator=(const IoRef&) = delete;
    io_object_t get() const { return o_; }

private:
    io_object_t o_;
};

// Integer sysctl of 4 or 8 bytes (hw.memsize, hw.cpufrequency); nullopt when absent.
std::optional<uint64_t> sysctl_u64(const char* name) {
    uint64_t v64 = 0;
    size_t len = sizeof v64;
    if (sysctlbyname(name, &v64, &len, nullptr, 0) != 0) return std::nullopt;
    if (len == sizeof v64) return v64;
    if (len == sizeof(uint32_t)) {
        uint32_t v32 = 0;
        len = sizeof v32;
        if (sysctlbyname(name, &v32, &len, nullptr, 0) == 0 && len == sizeof v32) return v32;
    }
    return std::nullopt;
}

std::string sysctl_string(const char* name) {
    size_t len = 0;
    if (sysctlbyname(name, nullptr, &len, nullptr, 0) != 0 || len == 0) return {};
    std::string s(len, '\0');
    if (sysctlbyname(name, s.data(), &len, nullptr, 0) != 0) return {};
    s.resize(len);
    while (!s.empty() && (s.back() == '\0' || s.back() == ' ')) s.pop_back();
    return s;
}

// CFNumber value of `key` in `dict` as long long; nullopt when missing or not a number.
std::optional<long long> cf_number(CFDictionaryRef dict, CFStringRef key) {
    const CFTypeRef v = CFDictionaryGetValue(dict, key);  // Get rule: not owned
    if (!v || CFGetTypeID(v) != CFNumberGetTypeID()) return std::nullopt;
    long long out = 0;
    if (!CFNumberGetValue(static_cast<CFNumberRef>(v), kCFNumberLongLongType, &out)) return std::nullopt;
    return out;
}

std::optional<bool> cf_bool(CFDictionaryRef dict, CFStringRef key) {
    const CFTypeRef v = CFDictionaryGetValue(dict, key);
    if (!v || CFGetTypeID(v) != CFBooleanGetTypeID()) return std::nullopt;
    return CFBooleanGetValue(static_cast<CFBooleanRef>(v)) != 0;
}

bool cf_string_equals(CFDictionaryRef dict, CFStringRef key, CFStringRef expected) {
    const CFTypeRef v = CFDictionaryGetValue(dict, key);
    return v && CFGetTypeID(v) == CFStringGetTypeID() &&
           CFStringCompare(static_cast<CFStringRef>(v), expected, 0) == kCFCompareEqualTo;
}

// Summed "Bytes (Read)"/"Bytes (Write)" of every IOBlockStorageDriver's "Statistics"
// dictionary (all physical disks, internal and external). nullopt when IOKit fails.
std::optional<std::pair<uint64_t, uint64_t>> block_io_totals() {
    CFMutableDictionaryRef match = IOServiceMatching("IOBlockStorageDriver");
    if (!match) return std::nullopt;
    io_iterator_t it_raw = IO_OBJECT_NULL;
    // Consumes `match`. MACH_PORT_NULL selects the default main port (IOKitLib.h).
    if (IOServiceGetMatchingServices(MACH_PORT_NULL, match, &it_raw) != KERN_SUCCESS) return std::nullopt;
    const IoRef it(it_raw);
    uint64_t rd = 0, wr = 0;
    while (true) {
        const IoRef drv(IOIteratorNext(it.get()));
        if (drv.get() == IO_OBJECT_NULL) break;
        const CfRef stats(IORegistryEntryCreateCFProperty(drv.get(), CFSTR("Statistics"), kCFAllocatorDefault, 0));
        if (!stats.get() || CFGetTypeID(stats.get()) != CFDictionaryGetTypeID()) continue;
        const auto dict = static_cast<CFDictionaryRef>(stats.get());
        if (auto v = cf_number(dict, CFSTR("Bytes (Read)")); v && *v > 0) rd += static_cast<uint64_t>(*v);
        if (auto v = cf_number(dict, CFSTR("Bytes (Write)")); v && *v > 0) wr += static_cast<uint64_t>(*v);
    }
    return std::make_pair(rd, wr);
}

// Interfaces with their AF_LINK byte counters (struct if_data, 32-bit ifi_ibytes/ifi_obytes
// that wrap at 4 GiB; counter_rate turns a wrap into one 0 sample), flags and first IPv4.
std::vector<macstat::IfStat> list_interfaces() {
    std::vector<macstat::IfStat> out;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return out;
    const auto entry = [&out](const char* name) -> macstat::IfStat& {
        for (auto& s : out)
            if (s.name == name) return s;
        out.push_back(macstat::IfStat{});
        out.back().name = name;
        return out.back();
    };
    try {
        for (const ifaddrs* a = list; a; a = a->ifa_next) {
            if (!a->ifa_name || !a->ifa_addr) continue;
            const int family = a->ifa_addr->sa_family;
            if (family == AF_LINK) {
                macstat::IfStat& s = entry(a->ifa_name);
                s.up = (a->ifa_flags & IFF_UP) && (a->ifa_flags & IFF_RUNNING);
                s.loopback = (a->ifa_flags & IFF_LOOPBACK) != 0;
                if (a->ifa_data) {
                    const auto* d = static_cast<const if_data*>(a->ifa_data);
                    s.rx = d->ifi_ibytes;
                    s.tx = d->ifi_obytes;
                }
            } else if (family == AF_INET) {
                macstat::IfStat& s = entry(a->ifa_name);
                if (!s.ipv4.empty()) continue;
                char buf[INET_ADDRSTRLEN] = {};
                const auto* in = reinterpret_cast<const sockaddr_in*>(a->ifa_addr);
                if (inet_ntop(AF_INET, &in->sin_addr, buf, sizeof buf)) s.ipv4 = buf;
            }
        }
    } catch (...) {
        freeifaddrs(list);
        throw;
    }
    freeifaddrs(list);
    return out;
}

// Internal battery via IOPowerSources; nullopt on desktops (no InternalBattery source).
std::optional<BatterySample> read_battery() {
    const CfRef info(IOPSCopyPowerSourcesInfo());
    if (!info.get()) return std::nullopt;
    const CfRef list(IOPSCopyPowerSourcesList(info.get()));
    if (!list.get()) return std::nullopt;
    const auto arr = static_cast<CFArrayRef>(list.get());
    const CFIndex n = CFArrayGetCount(arr);
    for (CFIndex i = 0; i < n; ++i) {
        const CFDictionaryRef desc = IOPSGetPowerSourceDescription(info.get(), CFArrayGetValueAtIndex(arr, i));
        if (!desc) continue;  // Get rule: not owned
        if (!cf_string_equals(desc, CFSTR(kIOPSTypeKey), CFSTR(kIOPSInternalBatteryType))) continue;
        if (cf_bool(desc, CFSTR(kIOPSIsPresentKey)) == std::optional<bool>(false)) continue;
        const auto cur = cf_number(desc, CFSTR(kIOPSCurrentCapacityKey));
        const auto max = cf_number(desc, CFSTR(kIOPSMaxCapacityKey));
        if (!cur || !max) continue;
        const auto pct = macstat::battery_percent(*cur, *max);
        if (!pct) continue;
        // On AC (charging, or full and plugged in) counts as charging, as on Linux.
        const bool charging = cf_bool(desc, CFSTR(kIOPSIsChargingKey)).value_or(false) ||
                              cf_string_equals(desc, CFSTR(kIOPSPowerSourceStateKey), CFSTR(kIOPSACPowerValue));
        return BatterySample{*pct, charging};
    }
    return std::nullopt;
}

class MacSystemCollector final : public SystemCollector {
public:
    MacSystemCollector() : host_(mach_host_self()) {
        try {
            model_ = sysctl_string("machdep.cpu.brand_string");
            // Nominal clock; Intel only. Apple Silicon has no hw.cpufrequency -> hidden.
            if (auto hz = sysctl_u64("hw.cpufrequency"); hz && *hz > 0) freq_ghz_ = static_cast<double>(*hz) / 1e9;
            mem_total_ = sysctl_u64("hw.memsize").value_or(0);
            vm_size_t ps = 0;
            if (host_page_size(host_, &ps) == KERN_SUCCESS) page_size_ = ps;

            // Prime every delta-based source so the first sample() already has rates.
            read_cpu_ticks(prev_cpu_);
            const auto now = Clock::now();
            prev_io_ = block_io_totals();
            prev_io_t_ = now;
            const auto ifs = list_interfaces();
            pick(ifs, now);
            for (const auto& s : ifs)
                if (s.name == iface_) {
                    net_prev_rx_ = s.rx;
                    net_prev_tx_ = s.tx;
                    net_prev_iface_ = iface_;
                }
            net_prev_t_ = now;
        } catch (...) {
            // Out of memory at start-up: sample() fills what it can.
        }
    }

    ~MacSystemCollector() override {
        if (host_ != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), host_);
    }

    MacSystemCollector(const MacSystemCollector&) = delete;
    MacSystemCollector& operator=(const MacSystemCollector&) = delete;

    void sample(Snapshot& snap) override {
        // A reused Snapshot must not keep or duplicate data from the last sample.
        snap.cpu.model.clear();
        snap.cpu.total = 0;
        snap.cpu.cores.clear();
        snap.cpu.freq_ghz.reset();
        snap.cpu.temp_c.reset();  // macOS v1: no CPU temperature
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
            sample_battery(snap.battery, now);
            snap.uptime_s = uptime();
        } catch (...) {
            // Allocation failure: keep whatever was filled; never let it escape.
        }
    }

private:
    // Per-CPU ticks; false (out untouched) when the call fails.
    bool read_cpu_ticks(std::vector<macstat::CpuTicks>& out) const {
        natural_t ncpu = 0;
        processor_info_array_t info = nullptr;
        mach_msg_type_number_t count = 0;
        if (host_processor_info(host_, PROCESSOR_CPU_LOAD_INFO, &ncpu, &info, &count) != KERN_SUCCESS || !info)
            return false;
        bool ok = false;
        try {
            if (static_cast<std::size_t>(count) >= static_cast<std::size_t>(ncpu) * CPU_STATE_MAX) {
                const auto* load = reinterpret_cast<const processor_cpu_load_info*>(info);
                out.resize(ncpu);
                for (natural_t i = 0; i < ncpu; ++i) {
                    out[i].user = load[i].cpu_ticks[CPU_STATE_USER];
                    out[i].system = load[i].cpu_ticks[CPU_STATE_SYSTEM];
                    out[i].idle = load[i].cpu_ticks[CPU_STATE_IDLE];
                    out[i].nice = load[i].cpu_ticks[CPU_STATE_NICE];
                }
                ok = true;
            }
        } catch (...) {
        }
        // The kernel hands over a fresh VM region every call; return it.
        vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(info),
                      static_cast<vm_size_t>(count) * sizeof(integer_t));
        return ok;
    }

    void sample_cpu(CpuSample& cpu) {
        cpu.model = model_;
        cpu.freq_ghz = freq_ghz_;
        std::vector<macstat::CpuTicks> cur;
        if (!read_cpu_ticks(cur)) return;
        auto load = macstat::cpu_load(prev_cpu_, cur);
        cpu.total = load.total;
        cpu.cores = std::move(load.cores);
        prev_cpu_ = std::move(cur);
    }

    void sample_mem(MemSample& mem) {
        if (mem_total_ == 0 || page_size_ == 0) return;
        vm_statistics64_data_t vs{};
        mach_msg_type_number_t cnt = HOST_VM_INFO64_COUNT;
        if (host_statistics64(host_, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vs), &cnt) != KERN_SUCCESS)
            return;
        macstat::VmCounts c;
        c.page_size = page_size_;
        c.internal = vs.internal_page_count;
        c.purgeable = vs.purgeable_count;
        c.wired = vs.wire_count;
        c.compressor = vs.compressor_page_count;
        c.external = vs.external_page_count;
        mem = macstat::mem_from_vm(mem_total_, c);
        xsw_usage sw{};
        size_t len = sizeof sw;
        // Swap files are created on demand: total 0 means none yet -> hidden.
        if (sysctlbyname("vm.swapusage", &sw, &len, nullptr, 0) == 0 && len == sizeof sw && sw.xsu_total > 0) {
            mem.swap_total = sw.xsu_total;
            mem.swap_used = std::min(sw.xsu_used, sw.xsu_total);
        }
    }

    // Mount list and statfs space at most every 10 s.
    void refresh_mounts(Clock::time_point now) {
        if (mounts_valid_ && now - mounts_time_ < kSlowRefresh) return;
        mounts_valid_ = true;
        mounts_time_ = now;
        mounts_.clear();
        struct statfs* mnts = nullptr;  // libc-owned buffer, not freed
        const int n = getmntinfo(&mnts, MNT_NOWAIT);
        for (int i = 0; i < n && mnts; ++i) {
            const struct statfs& m = mnts[i];
            if (!macstat::mount_visible((m.f_flags & MNT_LOCAL) != 0, (m.f_flags & MNT_DONTBROWSE) != 0,
                                        m.f_mntonname))
                continue;
            if (m.f_blocks == 0 || m.f_bsize == 0) continue;
            DiskSample d;
            d.name = m.f_mntonname;
            // APFS reports the container's size and free space, so "/" shows the whole
            // container (system + data volumes) as Finder does.
            d.total = static_cast<uint64_t>(m.f_blocks) * m.f_bsize;
            d.used = static_cast<uint64_t>(m.f_blocks - std::min<uint64_t>(m.f_bfree, m.f_blocks)) * m.f_bsize;
            mounts_.push_back(std::move(d));
        }
    }

    // Per-mount I/O would need mapping each mount's BSD device to its IOMedia and up to
    // the IOBlockStorageDriver; v1 does not do that. The summed read/write rate of all
    // block storage drivers is attached to the "/" disk only; other disks have no rates
    // (hidden, not zero).
    void sample_disks(std::vector<DiskSample>& disks, Clock::time_point now) {
        refresh_mounts(now);
        disks = mounts_;
        const auto cur = block_io_totals();
        if (!cur) return;
        if (prev_io_) {
            const double dt = std::chrono::duration<double>(now - prev_io_t_).count();
            for (auto& d : disks)
                if (d.name == "/") {
                    d.read_bps = counter_rate(prev_io_->first, cur->first, dt);
                    d.write_bps = counter_rate(prev_io_->second, cur->second, dt);
                }
        }
        prev_io_ = cur;
        prev_io_t_ = now;
    }

    void pick(const std::vector<macstat::IfStat>& ifs, Clock::time_point now) {
        pick_valid_ = true;
        pick_time_ = now;
        const int i = macstat::pick_iface(ifs);
        iface_ = i < 0 ? std::string() : ifs[static_cast<std::size_t>(i)].name;
    }

    void sample_net(std::optional<NetSample>& net, Clock::time_point now) {
        const auto ifs = list_interfaces();
        const macstat::IfStat* cur = nullptr;
        for (const auto& s : ifs)
            if (s.name == iface_ && s.up && !s.ipv4.empty()) cur = &s;
        if (!pick_valid_ || now - pick_time_ >= kSlowRefresh || !cur) {
            pick(ifs, now);
            cur = nullptr;
            for (const auto& s : ifs)
                if (s.name == iface_) cur = &s;
        }
        if (!cur) {
            net_prev_iface_.clear();
            return;
        }
        NetSample s;
        s.iface = cur->name;
        s.ip = cur->ipv4;
        if (net_prev_iface_ == iface_) {
            const double dt = std::chrono::duration<double>(now - net_prev_t_).count();
            s.rx_bps = counter_rate(net_prev_rx_, cur->rx, dt);
            s.tx_bps = counter_rate(net_prev_tx_, cur->tx, dt);
        }  // primary changed: rates are 0 for this sample
        net_prev_rx_ = cur->rx;
        net_prev_tx_ = cur->tx;
        net_prev_iface_ = iface_;
        net_prev_t_ = now;
        net = std::move(s);
    }

    void sample_battery(std::optional<BatterySample>& battery, Clock::time_point now) {
        if (!battery_valid_ || now - battery_time_ >= kSlowRefresh) {
            battery_valid_ = true;
            battery_time_ = now;
            battery_ = read_battery();
        }
        battery = battery_;
    }

    static uint64_t uptime() {
        timeval boot{};
        size_t len = sizeof boot;
        if (sysctlbyname("kern.boottime", &boot, &len, nullptr, 0) != 0 || len != sizeof boot) return 0;
        const std::time_t now = std::time(nullptr);
        return now > boot.tv_sec ? static_cast<uint64_t>(now - boot.tv_sec) : 0;
    }

    mach_port_t host_;
    std::string model_;
    std::optional<double> freq_ghz_;
    uint64_t mem_total_ = 0, page_size_ = 0;

    std::vector<macstat::CpuTicks> prev_cpu_;

    bool mounts_valid_ = false;
    Clock::time_point mounts_time_;
    std::vector<DiskSample> mounts_;
    std::optional<std::pair<uint64_t, uint64_t>> prev_io_;
    Clock::time_point prev_io_t_;

    bool pick_valid_ = false;
    Clock::time_point pick_time_;
    std::string iface_;
    uint64_t net_prev_rx_ = 0, net_prev_tx_ = 0;
    std::string net_prev_iface_;
    Clock::time_point net_prev_t_;

    bool battery_valid_ = false;
    Clock::time_point battery_time_;
    std::optional<BatterySample> battery_;
};

}  // namespace

std::unique_ptr<SystemCollector> SystemCollector::create() { return std::make_unique<MacSystemCollector>(); }

// Temporary stub; the macOS GPU collector (gpu_mac.cpp) replaces it in a later task.
std::unique_ptr<GpuCollector> GpuCollector::create() { return nullptr; }

std::string process_name(uint32_t pid) {
    try {
        // proc_name copies the (up to 2*MAXCOMLEN) name NUL-terminated; <= 0 on failure.
        char buf[256] = {};
        if (proc_name(static_cast<int>(pid), buf, static_cast<uint32_t>(sizeof buf - 1)) > 0 && buf[0] != '\0')
            return std::string(buf);
        return "pid " + std::to_string(pid);
    } catch (...) {
        return "pid " + std::to_string(pid);
    }
}

void trim_working_set() {}

}  // namespace gp

#endif  // __APPLE__
