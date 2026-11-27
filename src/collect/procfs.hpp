#pragma once

// Parsers for Linux procfs/sysfs text (and pci.ids). Portable: the parsers take file
// contents, never touch the filesystem, never throw, and skip malformed lines, so they
// are unit-tested on every OS. read_file/read_u64 are the small file helpers the
// Linux collectors share.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gp::procfs {

// s without leading/trailing whitespace.
std::string_view trim(std::string_view s);

// Whole file into `out` (reused buffer). Missing/unreadable -> false, `out` empty.
// procfs/sysfs files report size 0, so this reads until EOF.
bool read_file(const std::filesystem::path& p, std::string& out);

// Unsigned integer file content ("54000\n"; base 16 accepts a "0x" prefix).
// nullopt when absent, empty, negative or not entirely a number.
std::optional<uint64_t> read_u64(const std::filesystem::path& p, std::string& buf, int base = 10);

struct CpuTimes {
    uint64_t busy = 0, total = 0;
};

// [0] = aggregate "cpu" line, then "cpuN" lines in file order (offline CPUs are absent).
// busy = user+nice+system+irq+softirq+steal; total = busy+idle+iowait.
std::vector<CpuTimes> parse_proc_stat(std::string_view text);

// Busy share of the interval; 0 when the total did not advance, clamped to [0, 1].
double busy_fraction(CpuTimes prev, CpuTimes cur);

// First "model name", else "Model", else "Hardware"; trimmed. Empty if none.
std::string parse_cpu_model(std::string_view cpuinfo);

struct MemInfo {
    uint64_t total = 0, available = 0, cached = 0, swap_total = 0, swap_free = 0;
};

// Values in bytes; cached = Cached + SReclaimable.
MemInfo parse_meminfo(std::string_view text);

struct MountEntry {
    std::string device, mount, fstype;
};

// /proc/mounts (or /proc/self/mounts); octal escapes (\040 etc.) decoded.
std::vector<MountEntry> parse_mounts(std::string_view text);

// Real block filesystems only, not under /snap/, one entry per device (shortest mount
// path wins, ties: first). Order of first appearance is kept.
std::vector<MountEntry> real_mounts(const std::vector<MountEntry>& mounts);

struct DiskIo {
    uint64_t read_bytes = 0, write_bytes = 0;
};

// /proc/diskstats keyed by device name; sector counts x 512.
std::map<std::string, DiskIo> parse_diskstats(std::string_view text);

struct NetDev {
    uint64_t rx = 0, tx = 0;
};

// /proc/net/dev keyed by interface name; byte counters.
std::map<std::string, NetDev> parse_net_dev(std::string_view text);

// Interface of the first /proc/net/route row with destination 00000000.
std::optional<std::string> default_route_iface(std::string_view proc_net_route);

// /proc/uptime -> whole seconds.
uint64_t parse_uptime(std::string_view text);

// Device name from pci.ids text (device line within the vendor block), trimmed.
std::optional<std::string> pci_ids_lookup(std::string_view pci_ids, uint16_t vendor, uint16_t device);

}  // namespace gp::procfs
