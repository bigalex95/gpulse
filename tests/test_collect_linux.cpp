#ifdef __linux__

#include <doctest/doctest.h>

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
