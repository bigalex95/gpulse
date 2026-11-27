#ifdef _WIN32

#include <winsock2.h>
#include <ws2ipdef.h>  // before iphlpapi.h: enables netioapi.h (GetIfTable2)
#include <windows.h>
#include <iphlpapi.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <iterator>
#include <string>
#include <vector>

#include "collect/collector.hpp"
#include "collect/rate.hpp"
#include "collect/win/pdh.hpp"
#include "core/utf8.hpp"

namespace gp {

namespace {

using Clock = std::chrono::steady_clock;

// SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION (winternl.h hides the field names).
struct ProcPerf {
    LARGE_INTEGER idle, kernel, user;  // kernel includes idle
    LARGE_INTEGER dpc, interrupt;
    ULONG interrupt_count;
};
// SYSTEM_PAGEFILE_INFORMATION; sizes are in pages.
struct PageFileInfo {
    ULONG next_entry_offset;
    ULONG total_size, total_in_use, peak_usage;
    struct {
        USHORT length, maximum_length;
        PWSTR buffer;
    } name;
};
constexpr ULONG kSystemProcessorPerformanceInformation = 8;
constexpr ULONG kSystemPageFileInformation = 18;
constexpr LONG kStatusInfoLengthMismatch = static_cast<LONG>(0xC0000004L);
using NtQsiFn = LONG(WINAPI*)(ULONG, PVOID, ULONG, PULONG);

constexpr wchar_t kCpuKey[] = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
constexpr auto kSlowRefresh = std::chrono::seconds(10);  // drive list, route, IP, interface pick

std::wstring reg_string(const wchar_t* key, const wchar_t* name) {
    wchar_t buf[256];
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

DWORD reg_dword(const wchar_t* key, const wchar_t* name) {
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS)
        return 0;
    return v;
}

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

std::string ipv4_string(const SOCKADDR* sa) {
    const auto* in = reinterpret_cast<const sockaddr_in*>(sa);
    const auto& b = in->sin_addr.S_un.S_un_b;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", b.s_b1, b.s_b2, b.s_b3, b.s_b4);
    return buf;
}

using PdhArray = std::vector<std::pair<std::wstring, double>>;

std::optional<double> drive_value(const PdhArray& v, wchar_t letter) {
    for (const auto& [name, val] : v)
        if (name.size() == 2 && name[1] == L':' && static_cast<wchar_t>(std::towupper(name[0])) == letter)
            return val;
    return std::nullopt;
}

struct IfPick {
    bool found = false;
    uint64_t luid = 0, in = 0, out = 0;
    std::string alias;
};

// Interface the routing table uses toward a public IPv4 (no traffic is sent);
// 0 when there is no route.
uint64_t route_luid() {
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.S_un.S_un_b = {8, 8, 8, 8};
    DWORD index = 0;
    if (GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&dst), &index) != NO_ERROR) return 0;
    NET_LUID luid{};
    if (ConvertInterfaceIndexToLuid(index, &luid) != NO_ERROR) return 0;
    return luid.Value;
}

// Primary interface: the routed one (preferred_luid) when it is up; otherwise
// up, not loopback/tunnel/filter layer, highest total octets.
IfPick pick_interface(uint64_t preferred_luid) {
    IfPick best;
    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table) return best;
    const MIB_IF_ROW2* best_row = nullptr;
    uint64_t best_total = 0;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& r = table->Table[i];
        if (r.OperStatus != IfOperStatusUp) continue;
        if (preferred_luid != 0 && r.InterfaceLuid.Value == preferred_luid) {
            best_row = &r;
            break;
        }
        if (r.Type == IF_TYPE_SOFTWARE_LOOPBACK || r.Type == IF_TYPE_TUNNEL) continue;
        // Lightweight filter layers (WFP, QoS) mirror the real adapter's counters.
        if (r.InterfaceAndOperStatusFlags.FilterInterface) continue;
        const uint64_t total = r.InOctets + r.OutOctets;
        if (!best_row || total > best_total) {
            best_row = &r;
            best_total = total;
        }
    }
    if (best_row) {
        best.found = true;
        best.luid = best_row->InterfaceLuid.Value;
        best.in = best_row->InOctets;
        best.out = best_row->OutOctets;
        best.alias = wide_to_utf8(best_row->Alias);
    }
    FreeMibTable(table);
    return best;
}

// Fresh counters of a known interface (GetIfEntry2); not found when it is gone
// or no longer up. The alias is carried over from `prev` (same interface).
IfPick read_interface(const IfPick& prev) {
    IfPick r;
    MIB_IF_ROW2 row{};
    row.InterfaceLuid.Value = prev.luid;
    if (GetIfEntry2(&row) != NO_ERROR || row.OperStatus != IfOperStatusUp) return r;
    r.found = true;
    r.luid = prev.luid;
    r.in = row.InOctets;
    r.out = row.OutOctets;
    r.alias = prev.alias;
    return r;
}

class WinSystemCollector final : public SystemCollector {
public:
    WinSystemCollector() {
        if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"))
            ntqsi_ = reinterpret_cast<NtQsiFn>(
                reinterpret_cast<void*>(GetProcAddress(ntdll, "NtQuerySystemInformation")));
        model_ = trim(wide_to_utf8(reg_string(kCpuKey, L"ProcessorNameString")));
        base_mhz_ = reg_dword(kCpuKey, L"~MHz");

        has_perf_ = pdh_.add(L"\\Processor Information(_Total)\\% Processor Performance", "perf");
        pdh_.add(L"\\LogicalDisk(*)\\Disk Read Bytes/sec", "disk_r");
        pdh_.add(L"\\LogicalDisk(*)\\Disk Write Bytes/sec", "disk_w");

        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        page_size_ = si.dwPageSize;

        // Prime every delta-based source so the first sample() already has rates.
        pdh_.collect();
        read_cpu_times(prev_cpu_);
        const auto now = Clock::now();
        refresh_route(now);
        net_prev_ = pick_interface(route_luid_);
        net_prev_t_ = now;
        pick_valid_ = true;
        pick_time_ = now;
    }

    void sample(Snapshot& snap) override {
        // A reused Snapshot must not keep or duplicate data from the last sample.
        snap.cpu.freq_ghz.reset();
        snap.cpu.temp_c.reset();
        snap.mem = MemSample{};
        snap.disks.clear();
        snap.net.reset();
        snap.battery.reset();

        pdh_ok_ = pdh_.collect();
        sample_cpu(snap.cpu);
        sample_mem(snap.mem);
        sample_swap(snap.mem);
        sample_disks(snap.disks);
        sample_net(snap.net);
        sample_battery(snap.battery);
        snap.uptime_s = GetTickCount64() / 1000;
    }

private:
    bool read_cpu_times(std::vector<ProcPerf>& out) {
        if (!ntqsi_) return false;
        if (out.size() < 64) out.resize(64);
        for (;;) {
            ULONG got = 0;
            const auto bytes = static_cast<ULONG>(out.size() * sizeof(ProcPerf));
            const LONG st = ntqsi_(kSystemProcessorPerformanceInformation, out.data(), bytes, &got);
            if (st == 0) {
                out.resize(got / sizeof(ProcPerf));
                return true;
            }
            if (st != kStatusInfoLengthMismatch || out.size() >= 4096) return false;
            out.resize(out.size() * 2);  // buffer too small: grow
        }
    }

    // Pagefile usage from SystemPageFileInformation; no pagefile -> swap fields stay empty.
    void sample_swap(MemSample& mem) {
        if (!ntqsi_ || page_size_ == 0) return;
        if (pf_buf_.empty()) pf_buf_.resize(1024);
        for (;;) {
            ULONG got = 0;
            const LONG st = ntqsi_(kSystemPageFileInformation, pf_buf_.data(),
                                   static_cast<ULONG>(pf_buf_.size()), &got);
            if (st == kStatusInfoLengthMismatch && pf_buf_.size() < 64 * 1024) {
                pf_buf_.resize(std::max<std::size_t>(pf_buf_.size() * 2, got));
                continue;
            }
            if (st != 0 || got < sizeof(PageFileInfo)) return;
            break;
        }
        uint64_t total_pages = 0, used_pages = 0;
        std::size_t off = 0;
        for (;;) {
            if (off + sizeof(PageFileInfo) > pf_buf_.size()) break;
            const auto* pf = reinterpret_cast<const PageFileInfo*>(pf_buf_.data() + off);
            total_pages += pf->total_size;
            used_pages += pf->total_in_use;
            if (pf->next_entry_offset == 0) break;
            off += pf->next_entry_offset;
        }
        if (total_pages == 0) return;
        mem.swap_total = total_pages * page_size_;
        mem.swap_used = used_pages * page_size_;
    }

    void sample_cpu(CpuSample& cpu) {
        cpu.model = model_;
        const bool ok = read_cpu_times(cur_cpu_);
        if (ok && !prev_cpu_.empty() && cur_cpu_.size() == prev_cpu_.size()) {
            if (cores_.size() != cur_cpu_.size()) cores_.assign(cur_cpu_.size(), 0.0);
            uint64_t sum_busy = 0, sum_all = 0;
            for (std::size_t i = 0; i < cur_cpu_.size(); ++i) {
                const auto& a = prev_cpu_[i];
                const auto& b = cur_cpu_[i];
                const LONGLONG d_idle = b.idle.QuadPart - a.idle.QuadPart;
                const LONGLONG d_all =
                    (b.kernel.QuadPart - a.kernel.QuadPart) + (b.user.QuadPart - a.user.QuadPart);
                if (d_all <= 0) continue;  // no time elapsed: keep the previous value
                const auto all = static_cast<uint64_t>(d_all);
                const auto idle = static_cast<uint64_t>(std::clamp<LONGLONG>(d_idle, 0, d_all));
                cores_[i] = static_cast<double>(all - idle) / static_cast<double>(all);
                sum_busy += all - idle;
                sum_all += all;
            }
            if (sum_all > 0) total_ = static_cast<double>(sum_busy) / static_cast<double>(sum_all);
        }
        if (ok) prev_cpu_.swap(cur_cpu_);
        cpu.cores = cores_;
        cpu.total = total_;
        if (pdh_ok_ && has_perf_ && base_mhz_ > 0)
            if (auto p = pdh_.value("perf")) cpu.freq_ghz = base_mhz_ * (*p / 100.0) / 1000.0;
    }

    static void sample_mem(MemSample& mem) {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (!GlobalMemoryStatusEx(&ms)) return;
        mem.total = ms.ullTotalPhys;
        mem.available = ms.ullAvailPhys;
        mem.used = mem.total - std::min(mem.available, mem.total);

        PERFORMANCE_INFORMATION pi{};
        if (!GetPerformanceInfo(&pi, sizeof(pi))) return;
        const uint64_t page = pi.PageSize;
        mem.cached = static_cast<uint64_t>(pi.SystemCache) * page;
        const uint64_t commit_used = static_cast<uint64_t>(pi.CommitTotal) * page;
        const uint64_t commit_limit = static_cast<uint64_t>(pi.CommitLimit) * page;
        mem.commit_used = commit_used;
        mem.commit_limit = commit_limit;
    }

    // Fixed drives and their used/total space, re-queried at most every 10 s.
    void refresh_drives(Clock::time_point now) {
        if (drives_valid_ && now - drives_time_ < kSlowRefresh) return;
        drives_valid_ = true;
        drives_time_ = now;
        drives_.clear();
        wchar_t drives[256];
        const DWORD n = GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)), drives);
        if (n == 0 || n >= std::size(drives)) return;
        for (const wchar_t* d = drives; *d; d += wcslen(d) + 1) {
            if (GetDriveTypeW(d) != DRIVE_FIXED) continue;
            ULARGE_INTEGER free_caller{}, total{}, free_total{};
            if (!GetDiskFreeSpaceExW(d, &free_caller, &total, &free_total)) continue;
            const auto letter = static_cast<wchar_t>(std::towupper(d[0]));
            DiskSample s;
            s.name = std::string(1, static_cast<char>(letter)) + ":";
            s.total = total.QuadPart;
            s.used = total.QuadPart - std::min(free_total.QuadPart, total.QuadPart);
            drives_.push_back({letter, std::move(s)});
        }
    }

    // Space from the 10 s drive cache; read/write rates from PDH every sample.
    void sample_disks(std::vector<DiskSample>& disks) {
        refresh_drives(Clock::now());
        // Empty when the PDH collect failed: rates stay hidden.
        if (!pdh_ok_ || !pdh_.array("disk_r", reads_)) reads_.clear();
        if (!pdh_ok_ || !pdh_.array("disk_w", writes_)) writes_.clear();
        disks.reserve(drives_.size());
        for (const auto& [letter, cached] : drives_) {
            DiskSample s = cached;
            s.read_bps = drive_value(reads_, letter);
            s.write_bps = drive_value(writes_, letter);
            disks.push_back(std::move(s));
        }
    }

    // IPv4 of the primary interface; GetAdaptersAddresses at most every 10 s
    // or when the primary interface changes.
    void refresh_ip(uint64_t luid, Clock::time_point now) {
        if (ip_valid_ && luid == ip_luid_ && now - ip_time_ < kSlowRefresh) return;
        if (luid != ip_luid_) ip_.clear();  // never show another interface's address
        ip_luid_ = luid;
        ip_valid_ = false;  // set only when GetAdaptersAddresses succeeds
        constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
        if (gaa_buf_.empty()) gaa_buf_.resize(16 * 1024);
        for (int attempt = 0; attempt < 3; ++attempt) {
            auto size = static_cast<ULONG>(gaa_buf_.size());
            auto* head = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(gaa_buf_.data());
            const ULONG st = GetAdaptersAddresses(AF_INET, flags, nullptr, head, &size);
            if (st == ERROR_BUFFER_OVERFLOW) {
                gaa_buf_.resize(size);
                continue;
            }
            if (st != NO_ERROR) return;
            ip_valid_ = true;
            ip_time_ = now;
            ip_.clear();
            for (auto* a = head; a; a = a->Next) {
                if (a->Luid.Value != luid) continue;
                for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
                    if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET) {
                        ip_ = ipv4_string(u->Address.lpSockaddr);
                        return;
                    }
                return;
            }
            return;
        }
    }

    // Routed interface toward the internet, re-queried at most every 10 s.
    void refresh_route(Clock::time_point now) {
        if (route_valid_ && now - route_time_ < kSlowRefresh) return;
        route_valid_ = true;
        route_time_ = now;
        route_luid_ = route_luid();
    }

    // Full interface scan (GetIfTable2) at most every 10 s, or when the cached
    // primary interface can no longer be read; GetIfEntry2 on it otherwise.
    void sample_net(std::optional<NetSample>& net) {
        const auto now = Clock::now();
        const bool due = !pick_valid_ || now - pick_time_ >= kSlowRefresh;
        IfPick cur;
        if (!due && net_prev_.found) cur = read_interface(net_prev_);
        if (due || (net_prev_.found && !cur.found)) {
            refresh_route(now);
            cur = pick_interface(route_luid_);
            pick_valid_ = true;
            pick_time_ = now;
        }
        if (cur.found) {
            NetSample s;
            s.iface = cur.alias;
            if (net_prev_.found && net_prev_.luid == cur.luid) {
                const double dt = std::chrono::duration<double>(now - net_prev_t_).count();
                s.rx_bps = counter_rate(net_prev_.in, cur.in, dt);
                s.tx_bps = counter_rate(net_prev_.out, cur.out, dt);
            }  // primary changed: rates are 0 for this sample
            refresh_ip(cur.luid, now);
            s.ip = ip_;
            net = std::move(s);
        }
        net_prev_ = cur;
        net_prev_t_ = now;
    }

    static void sample_battery(std::optional<BatterySample>& battery) {
        SYSTEM_POWER_STATUS ps{};
        if (!GetSystemPowerStatus(&ps)) return;
        if ((ps.BatteryFlag & 128) || ps.BatteryFlag == 255 || ps.BatteryLifePercent > 100) return;
        battery = BatterySample{ps.BatteryLifePercent, (ps.BatteryFlag & 8) != 0};
    }

    NtQsiFn ntqsi_ = nullptr;
    std::string model_;
    DWORD base_mhz_ = 0;
    PdhQuery pdh_;
    bool has_perf_ = false;
    bool pdh_ok_ = false;
    uint64_t page_size_ = 0;
    std::vector<unsigned char> pf_buf_;  // SystemPageFileInformation, reused

    std::vector<ProcPerf> prev_cpu_, cur_cpu_;
    std::vector<double> cores_;
    double total_ = 0;

    PdhArray reads_, writes_;  // reused PDH disk rate arrays
    bool drives_valid_ = false;
    Clock::time_point drives_time_;
    std::vector<std::pair<wchar_t, DiskSample>> drives_;  // (letter, space), 10 s cache

    IfPick net_prev_;
    Clock::time_point net_prev_t_;
    bool pick_valid_ = false;
    Clock::time_point pick_time_;
    bool route_valid_ = false;
    uint64_t route_luid_ = 0;
    Clock::time_point route_time_;
    bool ip_valid_ = false;
    uint64_t ip_luid_ = 0;
    Clock::time_point ip_time_;
    std::string ip_;
    std::vector<unsigned char> gaa_buf_;
};

}  // namespace

std::unique_ptr<SystemCollector> SystemCollector::create() {
    return std::make_unique<WinSystemCollector>();
}

void trim_working_set() {
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

}  // namespace gp

#endif  // _WIN32
