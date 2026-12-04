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

// Values in bytes; cached = Buffers + Cached + SReclaimable (`free`'s buff/cache).
// Without MemAvailable (old kernels, some containers) available = MemFree + Buffers + Cached.
MemInfo parse_meminfo(std::string_view text);

struct MountEntry {
    std::string device, mount, fstype;
};

// /proc/mounts (or /proc/self/mounts); octal escapes (\040 etc.) decoded.
std::vector<MountEntry> parse_mounts(std::string_view text);

// True for a real block filesystem worth listing: known fstype, not under /snap/, not a
// loop device. Needs no stat call, so callers can apply it before touching the mount.
bool is_real_mount(const MountEntry& m);

// is_real_mount entries only, one per device (shortest mount path wins, ties: first).
// Order of first appearance is kept.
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

// Interface of the default route in /proc/net/route: destination and mask 0.0.0.0, RTF_UP
// set, lowest metric (ties: first row).
std::optional<std::string> default_route_iface(std::string_view proc_net_route);

// Same for /proc/net/ipv6_route: destination ::/0, RTF_UP set, not a reject route
// (the kernel's unreachable default on lo), lowest metric (ties: first row).
std::optional<std::string> default_route_iface_v6(std::string_view proc_net_ipv6_route);

// First global-scope address of `iface` in /proc/net/if_inet6, in RFC 5952 text form
// ("2001:db8::1"). Tentative and deprecated addresses are skipped; a stable address is
// preferred over a temporary (privacy) one.
std::optional<std::string> if_inet6_global(std::string_view proc_if_inet6, std::string_view iface);

// Busiest (rx+tx) interface of `devs` that is not virtual: lo, docker*, br-*, veth*, virbr*
// are never picked; tun*/tap* only when nothing else exists. nullopt when none qualifies.
std::optional<std::string> pick_fallback_iface(const std::map<std::string, NetDev>& devs);

// /proc/uptime -> whole seconds.
uint64_t parse_uptime(std::string_view text);

// Device name from pci.ids text (device line within the vendor block), trimmed.
std::optional<std::string> pci_ids_lookup(std::string_view pci_ids, uint16_t vendor, uint16_t device);

// DRM client stats of one /proc/<pid>/fdinfo/<fd> (kernel drm-usage-stats). Counters are
// per engine name ("gfx", "rcs", ...); memory is bytes over all regions but "cpu".
struct DrmFdinfo {
    std::string pdev;  // lowercase "dddd:bb:dd.f"
    uint64_t client_id = 0;
    std::map<std::string, uint64_t> engine_ns, engine_capacity, cycles, total_cycles;
    uint64_t memory = 0;
};

// Parses drm-pdev, drm-client-id, drm-engine-<e> (ns), drm-engine-capacity-<e>,
// drm-cycles-<e>, drm-total-cycles-<e> and memory: per region (not "cpu") drm-resident-<r>,
// else drm-memory-<r>, else drm-total-<r>, with KiB/MiB/GiB or no unit (bytes). drm-shared-*,
// drm-purgeable-*, drm-active-* and unknown keys are ignored. nullopt unless both drm-pdev and
// drm-client-id are present.
std::optional<DrmFdinfo> parse_drm_fdinfo(std::string_view text);

}  // namespace gp::procfs
