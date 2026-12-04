#include <doctest/doctest.h>

#include "collect/procfs.hpp"

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace gp::procfs;

namespace {

constexpr const char* kStat16 = R"(cpu  1000 10 500 8000 200 30 20 5 0 0
cpu0 100 1 50 500 10 2 1 1 0 0
cpu1 100 1 50 500 10 2 1 1 0 0
cpu2 100 1 50 500 10 2 1 1 0 0
cpu3 100 1 50 500 10 2 1 1 0 0
cpu4 100 1 50 500 10 2 1 1 0 0
cpu5 100 1 50 500 10 2 1 1 0 0
cpu6 100 1 50 500 10 2 1 1 0 0
cpu7 100 1 50 500 10 2 1 1 0 0
cpu8 100 1 50 500 10 2 1 1 0 0
cpu9 100 1 50 500 10 2 1 1 0 0
cpu10 100 1 50 500 10 2 1 1 0 0
cpu11 100 1 50 500 10 2 1 1 0 0
cpu12 100 1 50 500 10 2 1 1 0 0
cpu13 100 1 50 500 10 2 1 1 0 0
cpu14 100 1 50 500 10 2 1 1 0 0
cpu15 100 1 50 500 10 2 1 1 0 0
intr 123456 0 0 0
ctxt 987654
btime 1700000000
processes 4242
procs_running 2
procs_blocked 0
softirq 1 2 3
)";

// cpu2 offline: only cpu0, cpu1, cpu3 listed.
constexpr const char* kStatSparse = "cpu  30 0 30 300 0 0 0 0 0 0\r\n"
                                    "cpu0 10 0 10 100 0 0 0 0 0 0\r\n"
                                    "cpu1 10 0 10 100 0 0 0 0 0 0\r\n"
                                    "cpu3 10 0 10 100 0 0 0 0 0 0\r\n"
                                    "intr 1\r\n";

constexpr const char* kCpuinfoRyzen = R"(processor	: 0
vendor_id	: AuthenticAMD
cpu family	: 25
model		: 68
model name	: AMD Ryzen 7 7735HS with Radeon Graphics
stepping	: 1

processor	: 1
vendor_id	: AuthenticAMD
model name	: AMD Ryzen 7 7735HS with Radeon Graphics
)";

constexpr const char* kCpuinfoPi = R"(processor	: 0
BogoMIPS	: 108.00
Features	: fp asimd evtstrm crc32 cpuid
CPU implementer	: 0x41
CPU part	: 0xd08

Hardware	: BCM2835
Revision	: c03111
Serial		: 100000001234abcd
Model		: Raspberry Pi 4 Model B Rev 1.1
)";

constexpr const char* kMeminfo = R"(MemTotal:       16000000 kB
MemFree:         2000000 kB
MemAvailable:    8000000 kB
Buffers:          100000 kB
Cached:          3000000 kB
SwapCached:            0 kB
SReclaimable:     500000 kB
SwapTotal:       4000000 kB
SwapFree:        3000000 kB
)";

constexpr const char* kMounts = R"(sysfs /sys sysfs rw,nosuid,nodev,noexec,relatime 0 0
proc /proc proc rw,nosuid,nodev,noexec,relatime 0 0
tmpfs /run tmpfs rw,nosuid,nodev,size=1600000k 0 0
/dev/nvme0n1p2 / btrfs rw,relatime,subvol=/@ 0 0
/dev/nvme0n1p2 /home btrfs rw,relatime,subvol=/@home 0 0
/dev/nvme0n1p1 /boot/efi vfat rw,relatime 0 0
/dev/sda1 /media/x/My\040Disk exfat rw,nosuid,nodev 0 0
/dev/sdb1 /mnt/Диск ext4 rw,relatime 0 0
/dev/loop0 /snap/core/1 squashfs ro,nodev 0 0
/dev/loop1 /snap/core/2 ext4 ro,nodev 0 0
drvfs /mnt/c 9p rw,noatime 0 0
garbage
)";

constexpr const char* kDiskstats = R"( 259       0 nvme0n1 100 0 4096 50 200 0 8192 100 0 150 150 0 0 0 0
 259       2 nvme0n1p2 10 0 2048 5 20 0 4096 10 0 15 15 0 0 0 0
   7       0 loop0 1 0 2 0 0 0 0 0 0 0 0
short line
)";

constexpr const char* kNetDev =
    R"(Inter-|   Receive                                                |  Transmit
 face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed
    lo:  123456     100    0    0    0     0          0         0   123456     100    0    0    0     0       0          0
wlp2s0: 987654321  5000    0    0    0     0          0         0 12345678   4000    0    0    0     0       0          0
)";

constexpr const char* kRoute = "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
                               "docker0\t000011AC\t00000000\t0001\t0\t0\t0\t0000FFFF\t0\t0\t0\n"
                               "wlp2s0\t00000000\t0100A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\n"
                               "eth0\t00000000\t0100A8C0\t0003\t0\t0\t700\t00000000\t0\t0\t0\n";

constexpr const char* kPciIds = "# comment line\n"
                                "10de  NVIDIA Corporation\n"
                                "\t1681  Some NVIDIA thing\n"
                                "1002  Advanced Micro Devices, Inc. [AMD/ATI]\n"
                                "\t1638  Cezanne [Radeon Vega Series / Radeon Vega Mobile Series]\n"
                                "\t\t1681  1638  Subdevice should be ignored\n"
                                "\t1681  Rembrandt [Radeon 680M]  \r\n"
                                "1022  Advanced Micro Devices, Inc. [AMD]\n";

}  // namespace

TEST_CASE("procfs: parse_proc_stat 16 cores") {
    auto v = parse_proc_stat(kStat16);
    REQUIRE(v.size() == 17);
    // busy = user+nice+system+irq+softirq+steal = 1000+10+500+30+20+5
    CHECK(v[0].busy == 1565);
    CHECK(v[0].total == 1565 + 8000 + 200);
    CHECK(v[1].busy == 100 + 1 + 50 + 2 + 1 + 1);
    CHECK(v[1].total == v[1].busy + 510);
}

TEST_CASE("procfs: parse_proc_stat with offline cpu and CRLF") {
    auto v = parse_proc_stat(kStatSparse);
    REQUIRE(v.size() == 4);
    CHECK(v[0].busy == 60);
    CHECK(v[3].total == 120);
}

TEST_CASE("procfs: parse_proc_stat tolerates garbage") {
    CHECK(parse_proc_stat("").empty());
    CHECK(parse_proc_stat("cpu x y z\nhello\n").empty());
}

TEST_CASE("procfs: busy_fraction") {
    CHECK(busy_fraction({100, 200}, {150, 300}) == doctest::Approx(0.5));
    CHECK(busy_fraction({100, 300}, {50, 200}) == 0);  // total went backwards
    CHECK(busy_fraction({100, 200}, {100, 200}) == 0);
    CHECK(busy_fraction({100, 200}, {400, 300}) == 1.0);  // clamped
    CHECK(busy_fraction({100, 200}, {50, 300}) == 0.0);   // busy backwards, clamped
}

TEST_CASE("procfs: parse_cpu_model") {
    CHECK(parse_cpu_model(kCpuinfoRyzen) == "AMD Ryzen 7 7735HS with Radeon Graphics");
    CHECK(parse_cpu_model(kCpuinfoPi) == "Raspberry Pi 4 Model B Rev 1.1");
    CHECK(parse_cpu_model("Hardware\t: BCM2835\n") == "BCM2835");
    CHECK(parse_cpu_model("").empty());
}

TEST_CASE("procfs: parse_meminfo") {
    auto m = parse_meminfo(kMeminfo);
    CHECK(m.total == 16000000ull * 1024);
    CHECK(m.available == 8000000ull * 1024);
    CHECK(m.cached == (100000ull + 3000000ull + 500000ull) * 1024);  // Buffers + Cached + SReclaimable
    CHECK(m.swap_total == 4000000ull * 1024);
    CHECK(m.swap_free == 3000000ull * 1024);
}

TEST_CASE("procfs: parse_meminfo without MemAvailable") {
    auto m = parse_meminfo("MemTotal: 1000 kB\nMemFree: 100 kB\nBuffers: 20 kB\nCached: 300 kB\n");
    CHECK(m.available == (100ull + 20 + 300) * 1024);
    CHECK(m.cached == (20ull + 300) * 1024);
    // An explicit MemAvailable of 0 is a value, not an absence.
    CHECK(parse_meminfo("MemTotal: 1000 kB\nMemFree: 100 kB\nMemAvailable: 0 kB\n").available == 0);
}

TEST_CASE("procfs: parse_mounts decodes escapes") {
    auto all = parse_mounts(kMounts);
    REQUIRE(all.size() == 11);
    CHECK(all[6].mount == "/media/x/My Disk");
    CHECK(all[7].mount == "/mnt/Диск");
    auto esc = parse_mounts("a /x\\011y\\134z\\012 ext4 rw 0 0\n");
    REQUIRE(esc.size() == 1);
    CHECK(esc[0].mount == "/x\ty\\z\n");
}

TEST_CASE("procfs: real_mounts filters and dedupes") {
    auto r = real_mounts(parse_mounts(kMounts));
    REQUIRE(r.size() == 4);
    CHECK(r[0].device == "/dev/nvme0n1p2");
    CHECK(r[0].mount == "/");
    CHECK(r[1].mount == "/boot/efi");
    CHECK(r[2].mount == "/media/x/My Disk");
    CHECK(r[3].mount == "/mnt/Диск");

    // shortest wins even if listed later
    auto r2 = real_mounts({{"/dev/a", "/home", "btrfs"}, {"/dev/a", "/", "btrfs"}});
    REQUIRE(r2.size() == 1);
    CHECK(r2[0].mount == "/");
}

TEST_CASE("procfs: real_mounts skips loop devices and knows more filesystems") {
    const MountEntry loop{"/dev/loop7", "/mnt/img", "ext4"};
    CHECK_FALSE(is_real_mount(loop));
    CHECK_FALSE(is_real_mount({"/dev/sda1", "/snap/x/1", "ext4"}));
    CHECK_FALSE(is_real_mount({"/dev/sda1", "/mnt/a", "squashfs"}));
    CHECK_FALSE(is_real_mount({"sshfs", "/mnt/a", "fuse.sshfs"}));
    CHECK(is_real_mount({"/dev/sda1", "/mnt/a", "ext4"}));
    for (const char* fs : {"bcachefs", "reiserfs", "udf", "fuseblk"}) CHECK(is_real_mount({"/dev/sdc1", "/mnt/c", fs}));

    auto r = real_mounts({loop, {"/dev/sdc1", "/mnt/c", "udf"}, {"/dev/loop1", "/snap/core/2", "squashfs"}});
    REQUIRE(r.size() == 1);
    CHECK(r[0].mount == "/mnt/c");
}

TEST_CASE("procfs: parse_diskstats") {
    auto d = parse_diskstats(kDiskstats);
    REQUIRE(d.count("nvme0n1p2") == 1);
    CHECK(d["nvme0n1p2"].read_bytes == 1048576);
    CHECK(d["nvme0n1p2"].write_bytes == 4096ull * 512);
    CHECK(d.count("short") == 0);
    CHECK(d.size() == 3);
}

TEST_CASE("procfs: parse_net_dev") {
    auto n = parse_net_dev(kNetDev);
    REQUIRE(n.count("wlp2s0") == 1);
    CHECK(n["wlp2s0"].rx == 987654321);
    CHECK(n["wlp2s0"].tx == 12345678);
    CHECK(n["lo"].rx == 123456);
    CHECK(n.size() == 2);
}

TEST_CASE("procfs: default_route_iface") {
    CHECK(default_route_iface(kRoute) == std::optional<std::string>("wlp2s0"));
    CHECK_FALSE(default_route_iface("Iface\tDestination\n").has_value());
}

TEST_CASE("procfs: default_route_iface prefers the lowest metric and ignores down routes") {
    const std::string head = "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n";
    // eth0 is listed first but has the higher metric.
    CHECK(default_route_iface(head +
                              "eth0\t00000000\t0100A8C0\t0003\t0\t0\t700\t00000000\t0\t0\t0\n"
                              "wlp2s0\t00000000\t0100A8C0\t0003\t0\t0\t100\t00000000\t0\t0\t0\n") ==
          std::optional<std::string>("wlp2s0"));
    // Lowest metric but not RTF_UP: skipped.
    CHECK(default_route_iface(head +
                              "wlp2s0\t00000000\t0100A8C0\t0002\t0\t0\t100\t00000000\t0\t0\t0\n"
                              "eth0\t00000000\t0100A8C0\t0003\t0\t0\t700\t00000000\t0\t0\t0\n") ==
          std::optional<std::string>("eth0"));
    // Equal metrics: the first row wins. A non-zero mask is not a default route.
    CHECK(default_route_iface(head +
                              "tun0\t00000000\t0100A8C0\t0003\t0\t0\t50\t80000000\t0\t0\t0\n"
                              "a0\t00000000\t0100A8C0\t0003\t0\t0\t10\t00000000\t0\t0\t0\n"
                              "b0\t00000000\t0100A8C0\t0003\t0\t0\t10\t00000000\t0\t0\t0\n") ==
          std::optional<std::string>("a0"));
}

TEST_CASE("procfs: default_route_iface_v6") {
    const std::string zero(32, '0');
    const std::string kLo = zero + " 00 " + zero + " 00 " + zero + " ffffffff 00000001 00000000 00200200 lo\n";
    const std::string kLink = "fe800000000000000000000000000000 40 " + zero + " 00 " + zero +
                              " 00000100 00000001 00000000 00000001 wlp5s0\n";
    const std::string kDef = zero + " 00 " + zero + " 00 fe80000000000000a00027fffe000001 00000400 00000001 " +
                             "00000000 00000003 wlp5s0\n";
    const std::string kDefEth = zero + " 00 " + zero + " 00 fe80000000000000a00027fffe000002 00000064 00000001 " +
                                "00000000 00000003 eth0\n";
    CHECK(default_route_iface_v6(kLo + kLink + kDef) == std::optional<std::string>("wlp5s0"));
    CHECK(default_route_iface_v6(kLo + kDef + kDefEth) == std::optional<std::string>("eth0"));  // metric 0x64 < 0x400
    CHECK_FALSE(default_route_iface_v6(kLo + kLink).has_value());  // reject route on lo, no gateway route
    CHECK_FALSE(default_route_iface_v6("garbage\n").has_value());
}

TEST_CASE("procfs: if_inet6_global") {
    const std::string kText =
        "fe80000000000000a00027fffe000001 02 40 20 80 wlp5s0\n"                  // link-local
        "20010db8000000000000000000000001 02 40 00 01 wlp5s0\n"                  // temporary
        "20010db8000000000000000000000002 02 40 00 80 wlp5s0\n"                  // stable
        "20010db8000000000000000000000003 02 40 00 c0 wlp5s0\n"                  // tentative
        "20010db8000000000000000000000009 03 40 00 80 eth0\n"
        "00000000000000000000000000000001 01 80 10 80 lo\n";
    CHECK(if_inet6_global(kText, "wlp5s0") == std::optional<std::string>("2001:db8::2"));
    CHECK(if_inet6_global(kText, "eth0") == std::optional<std::string>("2001:db8::9"));
    CHECK_FALSE(if_inet6_global(kText, "lo").has_value());
    CHECK_FALSE(if_inet6_global(kText, "nope").has_value());
    // Only a temporary address left: used.
    CHECK(if_inet6_global("20010db8000000000000000000000001 02 40 00 01 x0\n", "x0") ==
          std::optional<std::string>("2001:db8::1"));
    // RFC 5952 compression: longest zero run, first on a tie, single zero group not compressed.
    CHECK(if_inet6_global("20010db8000000000001000000000001 02 40 00 80 x0\n", "x0") ==
          std::optional<std::string>("2001:db8::1:0:0:1"));
    CHECK(if_inet6_global("20010db8000100000001000100010001 02 40 00 80 x0\n", "x0") ==
          std::optional<std::string>("2001:db8:1:0:1:1:1:1"));
    CHECK(if_inet6_global("2a010000000000000000000000000000 02 40 00 80 x0\n", "x0") ==
          std::optional<std::string>("2a01::"));
    // DAD failed (0x08) is skipped.
    CHECK_FALSE(if_inet6_global("20010db8000000000000000000000001 02 40 00 88 x0\n", "x0").has_value());
    // Non-ULA global beats ULA (fc00::/7), even a temporary one over a stable ULA.
    CHECK(if_inet6_global("fd000000000000000000000000000001 02 40 00 80 x0\n"
                          "20010db8000000000000000000000001 02 40 00 01 x0\n",
                          "x0") == std::optional<std::string>("2001:db8::1"));
    CHECK(if_inet6_global("fd000000000000000000000000000001 02 40 00 01 x0\n"
                          "fc000000000000000000000000000002 02 40 00 80 x0\n",
                          "x0") == std::optional<std::string>("fc00::2"));  // ULA only: stable first
    CHECK(if_inet6_global("fd000000000000000000000000000001 02 40 00 01 x0\n", "x0") ==
          std::optional<std::string>("fd00::1"));
    CHECK_FALSE(if_inet6_global("zz010db8000000000000000000000001 02 40 00 80 x0\n", "x0").has_value());
}

TEST_CASE("procfs: pick_fallback_iface skips virtual interfaces") {
    std::map<std::string, NetDev> devs{{"lo", {900, 900}},        {"docker0", {500, 500}}, {"br-1a2b3c", {400, 400}},
                                       {"veth1234", {300, 300}},  {"virbr0", {200, 200}},  {"tun0", {100, 100}},
                                       {"wlp5s0", {10, 10}},      {"eth0", {5, 5}}};
    CHECK(pick_fallback_iface(devs) == std::optional<std::string>("wlp5s0"));  // busiest real one
    devs.erase("wlp5s0");
    devs.erase("eth0");
    CHECK(pick_fallback_iface(devs) == std::optional<std::string>("tun0"));  // tunnel only when nothing else
    devs.erase("tun0");
    CHECK_FALSE(pick_fallback_iface(devs).has_value());
    CHECK_FALSE(pick_fallback_iface({}).has_value());
}

TEST_CASE("procfs: parse_uptime") {
    CHECK(parse_uptime("12345.67 1.0") == 12345);
    CHECK(parse_uptime("") == 0);
}

TEST_CASE("procfs: pci_ids_lookup") {
    CHECK(pci_ids_lookup(kPciIds, 0x1002, 0x1681) == std::optional<std::string>("Rembrandt [Radeon 680M]"));
    CHECK(pci_ids_lookup(kPciIds, 0x10DE, 0x1681) == std::optional<std::string>("Some NVIDIA thing"));
    CHECK_FALSE(pci_ids_lookup(kPciIds, 0x1002, 0x9999).has_value());
    CHECK_FALSE(pci_ids_lookup(kPciIds, 0x1022, 0x1681).has_value());
}

TEST_CASE("procfs: trim, read_file and read_u64") {
    CHECK(trim("  54000\r\n") == "54000");
    CHECK(trim(" \t\n").empty());

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("gpulse_procfs_" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    auto put = [&](const char* name, const std::string& text) { std::ofstream(dir / name, std::ios::binary) << text; };
    put("dec", "54000\n");
    put("hex", "0x10de\n");
    put("neg", "-5\n");
    put("junk", "12ab\n");
    put("empty", "");
    put("big", std::string(10000, 'x'));

    std::string buf;
    CHECK(read_file(dir / "big", buf));
    CHECK(buf.size() == 10000);
    CHECK(!read_file(dir / "missing", buf));
    CHECK(buf.empty());
    CHECK(read_u64(dir / "dec", buf) == 54000u);
    CHECK(read_u64(dir / "hex", buf, 16) == 0x10DEu);
    CHECK(!read_u64(dir / "neg", buf).has_value());
    CHECK(!read_u64(dir / "junk", buf).has_value());
    CHECK(!read_u64(dir / "empty", buf).has_value());
    CHECK(!read_u64(dir / "missing", buf).has_value());

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("parse_drm_fdinfo: amdgpu") {
    const auto d = parse_drm_fdinfo(
        "pos:\t0\nflags:\t02100002\nmnt_id:\t26\nino:\t1015\n"
        "drm-driver:\tamdgpu\n"
        "drm-client-id:\t48\n"
        "drm-pdev:\t0000:06:00.0\n"
        "drm-memory-vram:\t95940 KiB\n"
        "drm-memory-gtt: \t18432 KiB\n"
        "drm-memory-cpu: \t0 KiB\n"
        "amd-evicted-vram:\t0 KiB\n"
        "drm-shared-vram:\t81484 KiB\n"
        "drm-engine-gfx:\t59030709070 ns\n"
        "drm-engine-compute:\t0 ns\n");
    REQUIRE(d.has_value());
    CHECK(d->pdev == "0000:06:00.0");
    CHECK(d->client_id == 48);
    CHECK(d->memory == (95940ull + 18432ull) * 1024);
    CHECK(d->engine_ns.size() == 2);
    CHECK(d->engine_ns.at("gfx") == 59030709070ull);
    CHECK(d->engine_ns.at("compute") == 0);
    CHECK(d->engine_capacity.empty());
}

TEST_CASE("parse_drm_fdinfo: i915 engine capacity, uppercase pdev") {
    const auto d = parse_drm_fdinfo(
        "drm-driver: i915\ndrm-pdev: 0000:00:02.0\ndrm-client-id: 7\n"
        "drm-engine-render: 1000 ns\ndrm-engine-video: 2000 ns\ndrm-engine-capacity-video: 2\n"
        "drm-total-system: 4 MiB\ndrm-resident-system: 1 MiB\ndrm-purgeable-system: 9 MiB\n"
        "drm-total-stolen-system: 2 MiB\n");
    REQUIRE(d.has_value());
    CHECK(d->engine_ns.at("render") == 1000);
    CHECK(d->engine_ns.at("video") == 2000);
    CHECK(d->engine_capacity.at("video") == 2);
    CHECK(d->engine_capacity.count("render") == 0);
    CHECK(d->memory == (1ull + 2ull) * 1024 * 1024);  // resident wins over total; stolen-system region
    CHECK(parse_drm_fdinfo("drm-pdev: 0000:0A:00.0\ndrm-client-id: 1\n")->pdev == "0000:0a:00.0");
}

TEST_CASE("parse_drm_fdinfo: xe cycles, units, region precedence") {
    const auto d = parse_drm_fdinfo(
        "drm-driver: xe\ndrm-client-id: 3\ndrm-pdev: 0000:03:00.0\n"
        "drm-cycles-rcs: 500\ndrm-total-cycles-rcs: 1000\ndrm-cycles-ccs: 10\n"
        "drm-total-vram0: 2 GiB\ndrm-resident-vram0: 1 GiB\n"
        "drm-memory-gtt: 4096\n"
        "drm-total-cpu: 7 GiB\n"
        "drm-active-vram0: 5 GiB\n");
    REQUIRE(d.has_value());
    CHECK(d->cycles.at("rcs") == 500);
    CHECK(d->total_cycles.at("rcs") == 1000);
    CHECK(d->cycles.at("ccs") == 10);
    CHECK(d->total_cycles.count("ccs") == 0);
    CHECK(d->engine_ns.empty());
    CHECK(d->memory == (1ull << 30) + 4096);
}

TEST_CASE("parse_drm_fdinfo: required keys and garbage") {
    CHECK(!parse_drm_fdinfo("").has_value());
    CHECK(!parse_drm_fdinfo("drm-pdev: 0000:03:00.0\n").has_value());
    CHECK(!parse_drm_fdinfo("drm-client-id: 3\n").has_value());
    CHECK(!parse_drm_fdinfo("drm-pdev: 0000:03:00.0\ndrm-client-id: abc\n").has_value());
    CHECK(!parse_drm_fdinfo("pos: 0\nflags: 02\nnot a drm file\n").has_value());
    const auto d = parse_drm_fdinfo(
        "garbage\r\n: x\ndrm-\ndrm-engine-: 5 ns\ndrm-engine-gfx: nope\ndrm-memory-vram: 12 furlongs\n"
        "drm-memory-gtt: -3 KiB\ndrm-engine-gfx2: 9 ns\ndrm-pdev: 0000:03:00.0\r\ndrm-client-id: 9\r\n");
    REQUIRE(d.has_value());
    CHECK(d->client_id == 9);
    CHECK(d->pdev == "0000:03:00.0");
    CHECK(d->memory == 0);
    CHECK(d->engine_ns.size() == 1);
    CHECK(d->engine_ns.at("gfx2") == 9);
}
