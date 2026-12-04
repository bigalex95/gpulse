#include "collect/procfs.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>

namespace gp::procfs {

namespace {
bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }
}  // namespace

std::string_view trim(std::string_view s) {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}

bool read_file(const std::filesystem::path& p, std::string& out) {
    out.clear();
    std::FILE* f = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&f, p.c_str(), L"rb") != 0) f = nullptr;
#else
    f = std::fopen(p.c_str(), "rb");
#endif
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

std::optional<uint64_t> read_u64(const std::filesystem::path& p, std::string& buf, int base) {
    if (!read_file(p, buf)) return std::nullopt;
    std::string_view s = trim(buf);
    if (base == 16 && s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.remove_prefix(2);
    uint64_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (s.empty() || r.ec != std::errc{} || r.ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

namespace {

// Calls fn(line) for each line, without the '\n' and a trailing '\r'.
template <class Fn>
void for_each_line(std::string_view text, Fn&& fn) {
    while (!text.empty()) {
        size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        fn(line);
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// Splits on any whitespace into at most N fields; returns the field count.
template <size_t N>
size_t split_ws(std::string_view line, std::array<std::string_view, N>& out) {
    size_t n = 0;
    size_t i = 0;
    while (i < line.size() && n < N) {
        while (i < line.size() && is_space(line[i])) ++i;
        if (i >= line.size()) break;
        size_t j = i;
        while (j < line.size() && !is_space(line[j])) ++j;
        out[n++] = line.substr(i, j - i);
        i = j;
    }
    return n;
}

bool parse_u64(std::string_view s, uint64_t& out, int base = 10) {
    if (s.empty()) return false;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out, base);
    return ec == std::errc{} && p == s.data() + s.size();
}

// Leading integer part only ("12345.67" -> 12345).
bool parse_u64_prefix(std::string_view s, uint64_t& out) {
    if (s.empty()) return false;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p != s.data();
}

bool parse_hex4(std::string_view s, uint16_t& out) {
    if (s.size() < 4) return false;
    uint64_t v = 0;
    if (!parse_u64(s.substr(0, 4), v, 16)) return false;
    out = static_cast<uint16_t>(v);
    return true;
}

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

std::string unescape_octal(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 3 < s.size()) {
            char a = s[i + 1], b = s[i + 2], c = s[i + 3];
            auto oct = [](char ch) { return ch >= '0' && ch <= '7'; };
            if (oct(a) && oct(b) && oct(c)) {
                int v = (a - '0') * 64 + (b - '0') * 8 + (c - '0');
                out.push_back(static_cast<char>(v & 0xFF));
                i += 3;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

}  // namespace

std::vector<CpuTimes> parse_proc_stat(std::string_view text) {
    std::vector<CpuTimes> out;
    for_each_line(text, [&](std::string_view line) {
        if (!starts_with(line, "cpu")) return;
        std::array<std::string_view, 11> f{};
        size_t n = split_ws(line, f);
        // name + at least user nice system idle
        if (n < 5) return;
        std::string_view name = f[0];
        if (name != "cpu") {
            uint64_t idx = 0;
            if (!parse_u64(name.substr(3), idx)) return;
        }
        std::array<uint64_t, 10> v{};
        for (size_t i = 1; i < n; ++i) {
            if (!parse_u64(f[i], v[i - 1])) return;
        }
        // user nice system idle iowait irq softirq steal guest guest_nice
        uint64_t busy = v[0] + v[1] + v[2] + v[5] + v[6] + v[7];
        uint64_t total = busy + v[3] + v[4];
        if (name == "cpu") {
            if (!out.empty()) return;  // aggregate must come first and only once
        } else if (out.empty()) {
            return;  // per-core line without an aggregate before it
        }
        out.push_back({busy, total});
    });
    return out;
}

double busy_fraction(CpuTimes prev, CpuTimes cur) {
    if (cur.total <= prev.total) return 0;
    double dt = static_cast<double>(cur.total - prev.total);
    double db = static_cast<double>(cur.busy) - static_cast<double>(prev.busy);
    double f = db / dt;
    if (!(f > 0)) return 0;
    return f > 1 ? 1.0 : f;
}

std::string parse_cpu_model(std::string_view cpuinfo) {
    std::string_view model_name, model, hardware;
    bool have_mn = false, have_m = false, have_h = false;
    for_each_line(cpuinfo, [&](std::string_view line) {
        size_t colon = line.find(':');
        if (colon == std::string_view::npos) return;
        std::string_view key = trim(line.substr(0, colon));
        std::string_view val = trim(line.substr(colon + 1));
        if (key == "model name" && !have_mn) {
            model_name = val;
            have_mn = true;
        } else if (key == "Model" && !have_m) {
            model = val;
            have_m = true;
        } else if (key == "Hardware" && !have_h) {
            hardware = val;
            have_h = true;
        }
    });
    if (have_mn) return std::string(model_name);
    if (have_m) return std::string(model);
    if (have_h) return std::string(hardware);
    return {};
}

MemInfo parse_meminfo(std::string_view text) {
    MemInfo m;
    uint64_t cached = 0, sreclaimable = 0, buffers = 0, mem_free = 0;
    bool have_available = false;
    for_each_line(text, [&](std::string_view line) {
        size_t colon = line.find(':');
        if (colon == std::string_view::npos) return;
        std::string_view key = trim(line.substr(0, colon));
        std::array<std::string_view, 2> f{};
        if (split_ws(line.substr(colon + 1), f) < 1) return;
        uint64_t kb = 0;
        if (!parse_u64(f[0], kb)) return;
        uint64_t bytes = kb * 1024;
        if (key == "MemTotal") m.total = bytes;
        else if (key == "MemFree") mem_free = bytes;
        else if (key == "MemAvailable") {
            m.available = bytes;
            have_available = true;
        } else if (key == "Buffers") buffers = bytes;
        else if (key == "Cached") cached = bytes;
        else if (key == "SReclaimable") sreclaimable = bytes;
        else if (key == "SwapTotal") m.swap_total = bytes;
        else if (key == "SwapFree") m.swap_free = bytes;
    });
    m.cached = buffers + cached + sreclaimable;
    if (!have_available) m.available = mem_free + buffers + cached;
    return m;
}

std::vector<MountEntry> parse_mounts(std::string_view text) {
    std::vector<MountEntry> out;
    for_each_line(text, [&](std::string_view line) {
        std::array<std::string_view, 3> f{};
        if (split_ws(line, f) < 3) return;
        out.push_back({unescape_octal(f[0]), unescape_octal(f[1]), std::string(f[2])});
    });
    return out;
}

bool is_real_mount(const MountEntry& m) {
    static constexpr std::array<std::string_view, 16> kReal = {
        "ext2", "ext3", "ext4", "xfs", "btrfs", "f2fs", "zfs", "jfs", "vfat", "exfat", "ntfs", "ntfs3",
        "fuseblk", "bcachefs", "reiserfs", "udf"};
    if (std::find(kReal.begin(), kReal.end(), m.fstype) == kReal.end()) return false;
    return !starts_with(m.mount, "/snap/") && !starts_with(m.device, "/dev/loop");
}

std::vector<MountEntry> real_mounts(const std::vector<MountEntry>& mounts) {
    std::vector<MountEntry> out;
    for (const auto& m : mounts) {
        if (!is_real_mount(m)) continue;
        auto it = std::find_if(out.begin(), out.end(), [&](const MountEntry& e) { return e.device == m.device; });
        if (it == out.end()) {
            out.push_back(m);
        } else if (m.mount.size() < it->mount.size()) {
            *it = m;
        }
    }
    return out;
}

std::map<std::string, DiskIo> parse_diskstats(std::string_view text) {
    std::map<std::string, DiskIo> out;
    for_each_line(text, [&](std::string_view line) {
        std::array<std::string_view, 10> f{};
        if (split_ws(line, f) < 10) return;
        uint64_t rd = 0, wr = 0;
        if (!parse_u64(f[5], rd) || !parse_u64(f[9], wr)) return;
        out[std::string(f[2])] = {rd * 512, wr * 512};
    });
    return out;
}

std::map<std::string, NetDev> parse_net_dev(std::string_view text) {
    std::map<std::string, NetDev> out;
    for_each_line(text, [&](std::string_view line) {
        size_t colon = line.find(':');
        if (colon == std::string_view::npos) return;
        std::string_view name = trim(line.substr(0, colon));
        if (name.empty()) return;
        std::array<std::string_view, 9> f{};
        if (split_ws(line.substr(colon + 1), f) < 9) return;
        uint64_t rx = 0, tx = 0;
        if (!parse_u64(f[0], rx) || !parse_u64(f[8], tx)) return;
        out[std::string(name)] = {rx, tx};
    });
    return out;
}

std::optional<std::string> default_route_iface(std::string_view proc_net_route) {
    constexpr uint64_t kRtfUp = 0x1;
    std::optional<std::string> found;
    uint64_t best = 0;
    for_each_line(proc_net_route, [&](std::string_view line) {
        // Iface Destination Gateway Flags RefCnt Use Metric Mask ...
        std::array<std::string_view, 8> f{};
        if (split_ws(line, f) < 8) return;
        uint64_t flags = 0, metric = 0;
        if (f[1] != "00000000" || f[7] != "00000000") return;
        if (!parse_u64(f[3], flags, 16) || !(flags & kRtfUp) || !parse_u64(f[6], metric)) return;
        if (!found || metric < best) {
            found = std::string(f[0]);
            best = metric;
        }
    });
    return found;
}

std::optional<std::string> default_route_iface_v6(std::string_view proc_net_ipv6_route) {
    constexpr uint64_t kRtfUp = 0x1, kRtfReject = 0x200;
    constexpr std::string_view kZero = "00000000000000000000000000000000";
    std::optional<std::string> found;
    uint64_t best = 0;
    for_each_line(proc_net_ipv6_route, [&](std::string_view line) {
        // dest plen src src_plen next_hop metric refcnt use flags iface (metric, flags: hex)
        std::array<std::string_view, 10> f{};
        if (split_ws(line, f) < 10) return;
        uint64_t flags = 0, metric = 0;
        if (f[0] != kZero || f[1] != "00") return;
        if (!parse_u64(f[8], flags, 16) || !(flags & kRtfUp) || (flags & kRtfReject)) return;
        if (!parse_u64(f[5], metric, 16)) return;
        if (!found || metric < best) {
            found = std::string(f[9]);
            best = metric;
        }
    });
    return found;
}

namespace {

// 32 hex digits -> RFC 5952 text: lower case, no leading zeros, the longest run of two or
// more zero groups (first on a tie) as "::".
std::string format_ipv6(std::string_view hex32) {
    std::array<uint32_t, 8> g{};
    for (size_t i = 0; i < 8; ++i) {
        uint64_t v = 0;
        parse_u64(hex32.substr(i * 4, 4), v, 16);
        g[i] = static_cast<uint32_t>(v);
    }
    size_t best_at = 0, best_len = 0;
    for (size_t i = 0; i < 8;) {
        if (g[i] != 0) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < 8 && g[j] == 0) ++j;
        if (j - i > best_len) {
            best_at = i;
            best_len = j - i;
        }
        i = j;
    }
    if (best_len < 2) best_len = 0;
    std::string out;
    char buf[8];
    for (size_t i = 0; i < 8; ++i) {
        if (best_len && i == best_at) {
            out += "::";
            i += best_len - 1;
            continue;
        }
        if (!out.empty() && out.back() != ':') out += ':';
        std::snprintf(buf, sizeof buf, "%x", static_cast<unsigned>(g[i]));
        out += buf;
    }
    return out;
}

}  // namespace

std::optional<std::string> if_inet6_global(std::string_view proc_if_inet6, std::string_view iface) {
    constexpr uint64_t kTemporary = 0x01, kDadFailed = 0x08, kDeprecated = 0x20, kTentative = 0x40;
    // Preference: stable global, temporary global, stable ULA (fc00::/7), temporary ULA.
    std::optional<std::string> stable, temporary, ula_stable, ula_temporary;
    for_each_line(proc_if_inet6, [&](std::string_view line) {
        // addr ifindex prefixlen scope flags name (all hex; scope 0 = global)
        std::array<std::string_view, 6> f{};
        if (split_ws(line, f) < 6 || f[0].size() != 32 || f[5] != iface) return;
        uint64_t scope = 0, flags = 0, probe = 0;
        if (!parse_u64(f[3], scope, 16) || scope != 0 || !parse_u64(f[4], flags, 16)) return;
        if (flags & (kDadFailed | kDeprecated | kTentative)) return;
        for (size_t i = 0; i < 8; ++i)
            if (!parse_u64(f[0].substr(i * 4, 4), probe, 16)) return;
        parse_u64(f[0].substr(0, 2), probe, 16);
        const bool ula = (probe & 0xFE) == 0xFC;
        auto& slot = ula ? ((flags & kTemporary) ? ula_temporary : ula_stable)
                         : ((flags & kTemporary) ? temporary : stable);
        if (!slot) slot = format_ipv6(f[0]);
    });
    if (stable) return stable;
    if (temporary) return temporary;
    return ula_stable ? ula_stable : ula_temporary;
}

std::optional<std::string> pick_fallback_iface(const std::map<std::string, NetDev>& devs) {
    std::optional<std::string> real, tunnel;
    uint64_t real_best = 0, tunnel_best = 0;
    for (const auto& [name, d] : devs) {
        if (name == "lo" || starts_with(name, "docker") || starts_with(name, "br-") ||
            starts_with(name, "veth") || starts_with(name, "virbr"))
            continue;
        const bool is_tunnel = starts_with(name, "tun") || starts_with(name, "tap");
        auto& pick = is_tunnel ? tunnel : real;
        uint64_t& best = is_tunnel ? tunnel_best : real_best;
        const uint64_t total = d.rx + d.tx;
        if (!pick || total > best) {
            pick = name;
            best = total;
        }
    }
    return real ? real : tunnel;
}

uint64_t parse_uptime(std::string_view text) {
    std::array<std::string_view, 1> f{};
    if (split_ws(text, f) < 1) return 0;
    uint64_t v = 0;
    return parse_u64_prefix(f[0], v) ? v : 0;
}

std::optional<std::string> pci_ids_lookup(std::string_view pci_ids, uint16_t vendor, uint16_t device) {
    std::optional<std::string> found;
    bool in_vendor = false;
    bool done = false;
    for_each_line(pci_ids, [&](std::string_view line) {
        if (done || line.empty() || line.front() == '#') return;
        if (line.front() != '\t') {
            uint16_t v = 0;
            bool is_vendor = parse_hex4(line, v) && (line.size() == 4 || is_space(line[4]));
            if (in_vendor) {
                done = true;  // left our vendor block (next vendor or class section)
                return;
            }
            in_vendor = is_vendor && v == vendor;
            return;
        }
        if (!in_vendor || line.size() < 2 || line[1] == '\t') return;  // subdevice lines ignored
        std::string_view rest = line.substr(1);
        uint16_t d = 0;
        if (!parse_hex4(rest, d) || (rest.size() > 4 && !is_space(rest[4]))) return;
        if (d == device) {
            found = std::string(trim(rest.substr(4)));
            done = true;
        }
    });
    return found;
}

namespace {

// "95940 KiB" -> bytes; no unit = bytes. False on an unknown unit or a non-number.
bool parse_drm_size(std::string_view v, uint64_t& out) {
    v = trim(v);
    const size_t sp = v.find_first_of(" \t");
    if (!parse_u64(v.substr(0, sp), out)) return false;
    if (sp == std::string_view::npos) return true;
    const std::string_view unit = trim(v.substr(sp));
    uint64_t mul = 0;
    if (unit == "KiB") mul = 1024ull;
    else if (unit == "MiB") mul = 1024ull * 1024;
    else if (unit == "GiB") mul = 1024ull * 1024 * 1024;
    else return false;
    out = out > UINT64_MAX / mul ? UINT64_MAX : out * mul;
    return true;
}

// Counter value with an optional trailing unit word ("123 ns"); the number only.
bool parse_drm_count(std::string_view v, uint64_t& out) {
    v = trim(v);
    return parse_u64(v.substr(0, v.find_first_of(" \t")), out);
}

}  // namespace

std::optional<DrmFdinfo> parse_drm_fdinfo(std::string_view text) {
    DrmFdinfo r;
    bool have_pdev = false, have_client = false;
    // Per region: [0] resident, [1] memory, [2] total; each is the last valid value.
    std::map<std::string, std::array<std::optional<uint64_t>, 3>> regions;
    for_each_line(text, [&](std::string_view line) {
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos) return;
        const std::string_view key = trim(line.substr(0, colon));
        const std::string_view val = trim(line.substr(colon + 1));
        if (!starts_with(key, "drm-")) return;
        const std::string_view k = key.substr(4);
        uint64_t n = 0;
        auto region = [&](std::string_view prefix, size_t slot) {
            if (!starts_with(k, prefix) || k.size() == prefix.size()) return false;
            const std::string_view name = k.substr(prefix.size());
            if (name != "cpu" && parse_drm_size(val, n)) regions[std::string(name)][slot] = n;
            return true;
        };
        if (k == "pdev") {
            std::string s(val);
            for (char& c : s)
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            r.pdev = std::move(s);
            have_pdev = !r.pdev.empty();
        } else if (k == "client-id") {
            have_client = parse_u64(val, r.client_id);
        } else if (starts_with(k, "engine-capacity-")) {
            if (k.size() > 16 && parse_drm_count(val, n)) r.engine_capacity[std::string(k.substr(16))] = n;
        } else if (starts_with(k, "engine-")) {
            if (k.size() > 7 && parse_drm_count(val, n)) r.engine_ns[std::string(k.substr(7))] = n;
        } else if (starts_with(k, "total-cycles-")) {
            if (k.size() > 13 && parse_drm_count(val, n)) r.total_cycles[std::string(k.substr(13))] = n;
        } else if (starts_with(k, "cycles-")) {
            if (k.size() > 7 && parse_drm_count(val, n)) r.cycles[std::string(k.substr(7))] = n;
        } else {
            region("resident-", 0) || region("memory-", 1) || region("total-", 2);
        }
    });
    if (!have_pdev || !have_client) return std::nullopt;
    for (const auto& [name, v] : regions) {
        uint64_t b = 0;
        for (const auto& x : v)
            if (x) {
                b = *x;
                break;
            }
        r.memory += b;
    }
    return r;
}

}  // namespace gp::procfs
