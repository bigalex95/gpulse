#ifdef __linux__

#include <doctest/doctest.h>
#include <sys/statvfs.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>

#include "collect/collector.hpp"
#include "core/snapshot.hpp"

namespace fs = std::filesystem;

namespace {

// Temp fixture tree (proc/ + sys/), removed on scope exit.
struct Fixture {
    fs::path root;
    Fixture() {
        std::random_device rd;
        root = fs::temp_directory_path() / ("gpulse_fixture_" + std::to_string(rd()));
        fs::create_directories(root / "proc");
        fs::create_directories(root / "sys");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    fs::path proc() const { return root / "proc"; }
    fs::path sys() const { return root / "sys"; }
    void write(const fs::path& rel, const std::string& text) const {
        const fs::path p = root / rel;
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << text;
    }
};

constexpr const char* kMeminfo =
    "MemTotal:       16000000 kB\n"
    "MemFree:         2000000 kB\n"
    "MemAvailable:    8000000 kB\n"
    "Cached:          3000000 kB\n"
    "SwapTotal:       4000000 kB\n"
    "SwapFree:        3000000 kB\n";

}  // namespace

TEST_CASE("linux system collector: fixture tree with k10temp") {
    Fixture f;
    f.write("proc/stat",
            "cpu  100 0 100 800 0 0 0 0 0 0\n"
            "cpu0 50 0 50 400 0 0 0 0 0 0\n"
            "cpu1 50 0 50 400 0 0 0 0 0 0\n");
    f.write("proc/meminfo", kMeminfo);
    f.write("proc/uptime", "12345.67 50000.00\n");
    f.write("sys/class/hwmon/hwmon0/name", "k10temp\n");
    f.write("sys/class/hwmon/hwmon0/temp1_input", "54000\n");

    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s);
    f.write("proc/stat",
            "cpu  200 0 200 1000 0 0 0 0 0 0\n"
            "cpu0 150 0 50 400 0 0 0 0 0 0\n"
            "cpu1 50 0 150 600 0 0 0 0 0 0\n");
    c->sample(s);

    REQUIRE(s.cpu.cores.size() == 2);
    CHECK(s.cpu.cores[0] == doctest::Approx(1.0));
    CHECK(s.cpu.cores[1] == doctest::Approx(1.0 / 3.0));
    CHECK(s.cpu.total == doctest::Approx(0.5));
    REQUIRE(s.cpu.temp_c.has_value());
    CHECK(*s.cpu.temp_c == doctest::Approx(54.0));
    CHECK(s.mem.total == 16000000ull * 1024);
    CHECK(s.mem.used == 8000000ull * 1024);
    REQUIRE(s.mem.swap_total.has_value());
    CHECK(*s.mem.swap_used == 1000000ull * 1024);
    CHECK(!s.mem.commit_used.has_value());
    CHECK(s.uptime_s == 12345);
}

TEST_CASE("linux system collector: coretemp package label and cpufreq average") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("sys/class/hwmon/hwmon3/name", "coretemp\n");
    f.write("sys/class/hwmon/hwmon3/temp1_input", "40000\n");
    f.write("sys/class/hwmon/hwmon3/temp1_label", "Core 0\n");
    f.write("sys/class/hwmon/hwmon3/temp2_input", "61000\n");
    f.write("sys/class/hwmon/hwmon3/temp2_label", "Package id 0\n");
    f.write("sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "2000000\n");
    f.write("sys/devices/system/cpu/cpu1/cpufreq/scaling_cur_freq", "3000000\n");
    f.write("sys/class/power_supply/BAT0/type", "Battery\n");
    f.write("sys/class/power_supply/BAT0/capacity", "77\n");
    f.write("sys/class/power_supply/BAT0/status", "Charging\n");

    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.cpu.temp_c.has_value());
    CHECK(*s.cpu.temp_c == doctest::Approx(61.0));
    REQUIRE(s.cpu.freq_ghz.has_value());
    CHECK(*s.cpu.freq_ghz == doctest::Approx(2.5));
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 77);
    CHECK(s.battery->charging);

    f.write("sys/class/power_supply/BAT0/status", "Full\n");
    c->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->charging);  // plugged in at 100%
    f.write("sys/class/power_supply/BAT0/status", "Discharging\n");
    c->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(!s.battery->charging);
}

TEST_CASE("linux system collector: k10temp prefers Tdie over Tctl") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("sys/class/hwmon/hwmon2/name", "k10temp\n");
    f.write("sys/class/hwmon/hwmon2/temp1_input", "80000\n");
    f.write("sys/class/hwmon/hwmon2/temp1_label", "Tctl\n");
    f.write("sys/class/hwmon/hwmon2/temp2_input", "55000\n");
    f.write("sys/class/hwmon/hwmon2/temp2_label", "Tdie\n");
    f.write("sys/class/hwmon/hwmon2/temp3_input", "70000\n");
    f.write("sys/class/hwmon/hwmon2/temp3_label", "Tccd1\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.cpu.temp_c.has_value());
    CHECK(*s.cpu.temp_c == doctest::Approx(55.0));
}

TEST_CASE("linux system collector: k10temp with only Tctl or no labels") {
    {
        Fixture f;
        f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
        f.write("sys/class/hwmon/hwmon0/name", "k10temp\n");
        f.write("sys/class/hwmon/hwmon0/temp1_input", "49750\n");
        f.write("sys/class/hwmon/hwmon0/temp1_label", "Tctl\n");
        f.write("sys/class/hwmon/hwmon0/temp3_input", "70000\n");
        f.write("sys/class/hwmon/hwmon0/temp3_label", "Tccd1\n");
        gp::Snapshot s;
        gp::make_linux_system_collector(f.proc(), f.sys())->sample(s);
        REQUIRE(s.cpu.temp_c.has_value());
        CHECK(*s.cpu.temp_c == doctest::Approx(49.75));
    }
    {
        Fixture f;
        f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
        f.write("sys/class/hwmon/hwmon0/name", "k10temp\n");
        f.write("sys/class/hwmon/hwmon0/temp1_input", "41000\n");
        gp::Snapshot s;
        gp::make_linux_system_collector(f.proc(), f.sys())->sample(s);
        REQUIRE(s.cpu.temp_c.has_value());
        CHECK(*s.cpu.temp_c == doctest::Approx(41.0));
    }
}

TEST_CASE("linux system collector: thermal zone fallback when no CPU hwmon matches") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("sys/class/hwmon/hwmon0/name", "nvme\n");
    f.write("sys/class/hwmon/hwmon0/temp1_input", "30000\n");
    f.write("sys/class/thermal/thermal_zone0/type", "acpitz\n");
    f.write("sys/class/thermal/thermal_zone0/temp", "44000\n");
    f.write("sys/class/thermal/thermal_zone1/type", "x86_pkg_temp\n");
    f.write("sys/class/thermal/thermal_zone1/temp", "61000\n");
    gp::Snapshot s;
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    c->sample(s);
    REQUIRE(s.cpu.temp_c.has_value());
    CHECK(*s.cpu.temp_c == doctest::Approx(61.0));  // x86_pkg_temp beats acpitz

    Fixture g;
    g.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    g.write("sys/class/thermal/thermal_zone0/type", "iwlwifi_1\n");
    g.write("sys/class/thermal/thermal_zone0/temp", "33000\n");
    g.write("sys/class/thermal/thermal_zone1/type", "acpitz\n");
    g.write("sys/class/thermal/thermal_zone1/temp", "44000\n");
    gp::make_linux_system_collector(g.proc(), g.sys())->sample(s);
    REQUIRE(s.cpu.temp_c.has_value());
    CHECK(*s.cpu.temp_c == doctest::Approx(44.0));
}

TEST_CASE("linux system collector: battery found by type, not name") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    // Peripheral (mouse) battery first: scope Device is ignored.
    f.write("sys/class/power_supply/hidpp_battery_0/type", "Battery\n");
    f.write("sys/class/power_supply/hidpp_battery_0/scope", "Device\n");
    f.write("sys/class/power_supply/hidpp_battery_0/capacity", "5\n");
    f.write("sys/class/power_supply/hidpp_battery_0/status", "Discharging\n");
    f.write("sys/class/power_supply/CMB0/type", "Battery\n");
    f.write("sys/class/power_supply/CMB0/scope", "System\n");
    f.write("sys/class/power_supply/CMB0/capacity", "64\n");
    f.write("sys/class/power_supply/CMB0/status", "Discharging\n");
    gp::Snapshot s;
    gp::make_linux_system_collector(f.proc(), f.sys())->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 64);
    CHECK(!s.battery->charging);
}

TEST_CASE("linux system collector: battery charging rules with an AC adapter") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("sys/class/power_supply/BAT1/type", "Battery\n");
    f.write("sys/class/power_supply/BAT1/capacity", "80\n");
    f.write("sys/class/power_supply/BAT1/status", "Not charging\n");
    f.write("sys/class/power_supply/ACAD/type", "Mains\n");
    f.write("sys/class/power_supply/ACAD/online", "1\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->charging);  // charge limit while plugged in

    f.write("sys/class/power_supply/BAT1/status", "Full\n");
    c->sample(s);
    CHECK(s.battery->charging);

    f.write("sys/class/power_supply/ACAD/online", "0\n");  // unplugged: stale Full/Not charging
    c->sample(s);
    CHECK(!s.battery->charging);
    f.write("sys/class/power_supply/BAT1/status", "Not charging\n");
    c->sample(s);
    CHECK(!s.battery->charging);

    f.write("sys/class/power_supply/BAT1/status", "Charging\n");
    c->sample(s);
    CHECK(s.battery->charging);
}

TEST_CASE("linux system collector: two batteries are charge-weighted") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("sys/class/power_supply/BAT0/type", "Battery\n");
    f.write("sys/class/power_supply/BAT0/energy_now", "10000000\n");
    f.write("sys/class/power_supply/BAT0/energy_full", "20000000\n");
    f.write("sys/class/power_supply/BAT0/capacity", "50\n");
    f.write("sys/class/power_supply/BAT0/status", "Discharging\n");
    f.write("sys/class/power_supply/BAT1/type", "Battery\n");
    f.write("sys/class/power_supply/BAT1/energy_now", "40000000\n");
    f.write("sys/class/power_supply/BAT1/energy_full", "80000000\n");
    f.write("sys/class/power_supply/BAT1/capacity", "50\n");
    f.write("sys/class/power_supply/BAT1/status", "Charging\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 50);
    CHECK(s.battery->charging);

    f.write("sys/class/power_supply/BAT0/energy_now", "20000000\n");  // 100%: (20+40)/(20+80) = 60%
    f.write("sys/class/power_supply/BAT1/status", "Discharging\n");
    c->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 60);
    CHECK(!s.battery->charging);

    // No capacity file at all: derived from charge_* (single battery).
    Fixture g;
    g.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    g.write("sys/class/power_supply/macsmc-battery/type", "Battery\n");
    g.write("sys/class/power_supply/macsmc-battery/charge_now", "1500000\n");
    g.write("sys/class/power_supply/macsmc-battery/charge_full", "6000000\n");
    gp::make_linux_system_collector(g.proc(), g.sys())->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 25);
}

TEST_CASE("linux system collector: batteries with mixed energy and charge units use the capacity mean") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("sys/class/power_supply/BAT0/type", "Battery\n");
    f.write("sys/class/power_supply/BAT0/energy_now", "20000000\n");  // uWh
    f.write("sys/class/power_supply/BAT0/energy_full", "20000000\n");
    f.write("sys/class/power_supply/BAT0/capacity", "100\n");
    f.write("sys/class/power_supply/BAT0/status", "Discharging\n");
    f.write("sys/class/power_supply/BAT1/type", "Battery\n");
    f.write("sys/class/power_supply/BAT1/charge_now", "1000000\n");  // uAh: not comparable
    f.write("sys/class/power_supply/BAT1/charge_full", "4000000\n");
    f.write("sys/class/power_supply/BAT1/capacity", "25\n");
    f.write("sys/class/power_supply/BAT1/status", "Discharging\n");
    gp::Snapshot s;
    gp::make_linux_system_collector(f.proc(), f.sys())->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 63);  // mean(100, 25), not 88 from summing mixed units

    // Same unit family on both: weighted again.
    f.write("sys/class/power_supply/BAT0/energy_now", "");
    f.write("sys/class/power_supply/BAT0/energy_full", "");
    f.write("sys/class/power_supply/BAT0/charge_now", "4000000\n");
    f.write("sys/class/power_supply/BAT0/charge_full", "4000000\n");
    gp::make_linux_system_collector(f.proc(), f.sys())->sample(s);
    REQUIRE(s.battery.has_value());
    CHECK(s.battery->percent == 63);  // (4+1)/(4+4) = 62.5 -> 63
}

TEST_CASE("linux system collector: net picks the lowest-metric default route and skips virtual ifaces") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("proc/net/dev",
            "Inter-|   Receive |  Transmit\n"
            " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
            "    lo: 9000 1 0 0 0 0 0 0 9000 1 0 0 0 0 0 0\n"
            "docker0: 8000 1 0 0 0 0 0 0 8000 1 0 0 0 0 0 0\n"
            "gpt_eth: 100 1 0 0 0 0 0 0 100 1 0 0 0 0 0 0\n"
            "gpt_wlan: 200 1 0 0 0 0 0 0 200 1 0 0 0 0 0 0\n");
    const std::string head = "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n";
    f.write("proc/net/route", head +
                                  "gpt_eth\t00000000\t0100A8C0\t0003\t0\t0\t700\t00000000\t0\t0\t0\n"
                                  "gpt_wlan\t00000000\t0100A8C0\t0003\t0\t0\t600\t00000000\t0\t0\t0\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.net.has_value());
    CHECK(s.net->iface == "gpt_wlan");

    // No default route at all: busiest non-virtual interface, never lo/docker0.
    f.write("proc/net/route", head);
    auto c2 = gp::make_linux_system_collector(f.proc(), f.sys());
    c2->sample(s);
    REQUIRE(s.net.has_value());
    CHECK(s.net->iface == "gpt_wlan");
}

TEST_CASE("linux system collector: IPv6-only host uses ipv6_route and if_inet6") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    f.write("proc/net/dev",
            "Inter-|   Receive |  Transmit\n"
            " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
            "    lo: 9000 1 0 0 0 0 0 0 9000 1 0 0 0 0 0 0\n"
            "docker0: 8000 1 0 0 0 0 0 0 8000 1 0 0 0 0 0 0\n"
            "gpt6_eth: 100 1 0 0 0 0 0 0 100 1 0 0 0 0 0 0\n");
    f.write("proc/net/route", "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n");
    const std::string zero(32, '0');
    f.write("proc/net/ipv6_route",
            zero + " 00 " + zero + " 00 fe80000000000000a00027fffe000001 00000064 00000001 00000000 00000003 gpt6_eth\n" +
                zero + " 00 " + zero + " 00 " + zero + " ffffffff 00000001 00000000 00200200 lo\n");
    f.write("proc/net/if_inet6",
            "fe80000000000000a00027fffe000001 02 40 20 80 gpt6_eth\n"
            "20010db8000000000000000000000002 02 40 00 80 gpt6_eth\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.net.has_value());
    CHECK(s.net->iface == "gpt6_eth");
    CHECK(s.net->ip == "2001:db8::2");
}

TEST_CASE("linux system collector: disk percent follows df and unsupported mounts are skipped") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    const std::string dir = (f.root / "mnt").string();
    fs::create_directories(dir);
    f.write("proc/mounts",
            "/dev/gptest1 " + dir + " ext4 rw 0 0\n"
            "/dev/loop99 /nonexistent/gpulse/snap squashfs ro 0 0\n"
            "/dev/loop98 /nonexistent/gpulse/img ext4 rw 0 0\n"
            "gpulse-fuse /nonexistent/gpulse/fuse fuse.sshfs rw 0 0\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    REQUIRE(s.disks.size() == 1);
    const gp::DiskSample& d = s.disks[0];
    CHECK(d.name == dir);

    struct statvfs st {};
    REQUIRE(statvfs(dir.c_str(), &st) == 0);
    const uint64_t frsize = st.f_frsize ? st.f_frsize : st.f_bsize;
    const uint64_t slack = 256ull << 20;  // other processes write to the same filesystem meanwhile
    const auto near = [&](uint64_t a, uint64_t b) { return (a > b ? a - b : b - a) <= slack; };
    CHECK(near(d.used, (st.f_blocks - st.f_bfree) * frsize));
    CHECK(near(d.total, st.f_blocks * frsize));  // df's Size column
    CHECK(d.total >= d.used);
    REQUIRE(d.used_frac.has_value());  // df's percentage: used / (used + available to users)
    const double avail = static_cast<double>(st.f_bavail * frsize);
    const double expect = static_cast<double>(d.used) / (static_cast<double>(d.used) + avail);
    CHECK(*d.used_frac == doctest::Approx(expect).epsilon(0.01));
}

TEST_CASE("linux system collector: empty sys_root hides temp, freq and battery") {
    Fixture f;
    f.write("proc/stat", "cpu  1 0 1 8 0 0 0 0 0 0\ncpu0 1 0 1 8 0 0 0 0 0 0\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    // Stale values from a reused snapshot must be cleared too.
    s.cpu.temp_c = 99;
    s.cpu.freq_ghz = 9;
    s.battery = gp::BatterySample{50, true};
    s.disks.push_back({});
    c->sample(s);
    CHECK(!s.cpu.temp_c.has_value());
    CHECK(!s.cpu.freq_ghz.has_value());
    CHECK(!s.battery.has_value());
    CHECK(s.disks.empty());
    CHECK(!s.net.has_value());
    CHECK(s.mem.total == 0);  // no meminfo: nothing invented
}

TEST_CASE("linux system collector: missing roots never throw") {
    auto c = gp::make_linux_system_collector("/nonexistent/gpulse/proc", "/nonexistent/gpulse/sys");
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    CHECK_NOTHROW(c->sample(s));
    CHECK(s.cpu.cores.empty());
    CHECK(s.cpu.model.empty());
}

TEST_CASE("linux system collector: cpu lines 4 -> 3 resizes cores, values in [0, 1]") {
    Fixture f;
    f.write("proc/stat",
            "cpu  400 0 0 400 0 0 0 0 0 0\n"
            "cpu0 100 0 0 100 0 0 0 0 0 0\n"
            "cpu1 100 0 0 100 0 0 0 0 0 0\n"
            "cpu2 100 0 0 100 0 0 0 0 0 0\n"
            "cpu3 100 0 0 100 0 0 0 0 0 0\n");
    auto c = gp::make_linux_system_collector(f.proc(), f.sys());
    gp::Snapshot s;
    c->sample(s);
    CHECK(s.cpu.cores.size() == 4);
    f.write("proc/stat",
            "cpu  500 0 0 500 0 0 0 0 0 0\n"
            "cpu0 150 0 0 150 0 0 0 0 0 0\n"
            "cpu1 150 0 0 150 0 0 0 0 0 0\n"
            "cpu3 100 0 0 100 0 0 0 0 0 0\n");
    c->sample(s);
    REQUIRE(s.cpu.cores.size() == 3);
    for (double v : s.cpu.cores) {
        CHECK(v >= 0.0);
        CHECK(v <= 1.0);
    }
    CHECK(s.cpu.total == doctest::Approx(0.5));
    // Next tick uses the fresh 3-core baseline.
    f.write("proc/stat",
            "cpu  600 0 0 500 0 0 0 0 0 0\n"
            "cpu0 250 0 0 150 0 0 0 0 0 0\n"
            "cpu1 150 0 0 250 0 0 0 0 0 0\n"
            "cpu3 100 0 0 100 0 0 0 0 0 0\n");
    c->sample(s);
    REQUIRE(s.cpu.cores.size() == 3);
    CHECK(s.cpu.cores[0] == doctest::Approx(1.0));
    CHECK(s.cpu.cores[1] == doctest::Approx(0.0));
    CHECK(s.cpu.cores[2] == doctest::Approx(0.0));
}

TEST_CASE("linux system collector: real /proc smoke") {
    auto c = gp::SystemCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    c->sample(s);

    CHECK(s.cpu.cores.size() == std::thread::hardware_concurrency());
    for (double v : s.cpu.cores) {
        CHECK(v >= 0.0);
        CHECK(v <= 1.0);
    }
    CHECK(s.cpu.total >= 0.0);
    CHECK(s.cpu.total <= 1.0);
    CHECK(s.mem.total > 0);
    CHECK(s.mem.used <= s.mem.total);
    bool any_disk = false;
    for (const auto& d : s.disks) any_disk = any_disk || d.total > 0;
    CHECK(any_disk);
    CHECK(s.uptime_s > 0);
    CHECK(!gp::process_name(1).empty());
    CHECK(gp::process_name(0xFFFFFFF0u) == "pid " + std::to_string(0xFFFFFFF0u));

    // Manual inspection: set GPULSE_PRINT_SAMPLE=1 to dump the sample.
    if (std::getenv("GPULSE_PRINT_SAMPLE")) {
        std::printf("cpu: %s | cores %zu | total %.1f%% | freq %s | temp %s\n", s.cpu.model.c_str(),
                    s.cpu.cores.size(), s.cpu.total * 100,
                    s.cpu.freq_ghz ? std::to_string(*s.cpu.freq_ghz).c_str() : "-",
                    s.cpu.temp_c ? std::to_string(*s.cpu.temp_c).c_str() : "-");
        const double g = 1024.0 * 1024 * 1024;
        std::printf("mem: total %.2f used %.2f avail %.2f cached %.2f GiB", s.mem.total / g,
                    s.mem.used / g, s.mem.available / g, s.mem.cached / g);
        if (s.mem.swap_total)
            std::printf(" | swap %.2f/%.2f GiB", *s.mem.swap_used / g, *s.mem.swap_total / g);
        std::printf("\n");
        for (const auto& d : s.disks)
            std::printf("disk %s: %.1f/%.1f GiB read %s write %s B/s\n", d.name.c_str(), d.used / g,
                        d.total / g, d.read_bps ? std::to_string(*d.read_bps).c_str() : "-",
                        d.write_bps ? std::to_string(*d.write_bps).c_str() : "-");
        if (s.net)
            std::printf("net: %s ip %s rx %.0f tx %.0f B/s\n", s.net->iface.c_str(), s.net->ip.c_str(),
                        s.net->rx_bps, s.net->tx_bps);
        else
            std::printf("net: none\n");
        if (s.battery)
            std::printf("battery: %d%% %s\n", s.battery->percent, s.battery->charging ? "charging" : "discharging");
        else
            std::printf("battery: none\n");
        std::printf("uptime: %llu s | process_name(1): %s\n", static_cast<unsigned long long>(s.uptime_s),
                    gp::process_name(1).c_str());
    }
}

#endif  // __linux__
