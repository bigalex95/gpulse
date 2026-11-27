#ifdef __APPLE__

#include <doctest/doctest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <thread>
#include <unistd.h>

#include "collect/collector.hpp"
#include "core/snapshot.hpp"

TEST_CASE("macos system collector smoke") {
    auto c = gp::SystemCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    s = gp::Snapshot{};
    c->sample(s);

    CHECK(s.cpu.cores.size() == std::thread::hardware_concurrency());
    for (double v : s.cpu.cores) {
        CHECK(v >= 0.0);
        CHECK(v <= 1.0);
    }
    CHECK(s.cpu.total >= 0.0);
    CHECK(s.cpu.total <= 1.0);
    CHECK(!s.cpu.model.empty());
    CHECK(!s.cpu.temp_c);
    CHECK(s.mem.total > 0);
    CHECK(s.mem.used <= s.mem.total);
    CHECK(!s.disks.empty());
    bool any_disk = false;
    for (const auto& d : s.disks) any_disk = any_disk || d.total > 0;
    CHECK(any_disk);
    CHECK(s.uptime_s > 0);
    if (s.net) {
        CHECK(s.net->rx_bps >= 0.0);
        CHECK(s.net->tx_bps >= 0.0);
    }
    if (s.battery) {
        CHECK(s.battery->percent >= 0);
        CHECK(s.battery->percent <= 100);
    }

    // Manual inspection: set GPULSE_PRINT_SAMPLE=1 to dump the sample.
    if (std::getenv("GPULSE_PRINT_SAMPLE")) {
        const double g = 1024.0 * 1024 * 1024;
        std::printf("cpu: %s | cores %zu | total %.1f%% | freq %s\n", s.cpu.model.c_str(), s.cpu.cores.size(),
                    s.cpu.total * 100, s.cpu.freq_ghz ? std::to_string(*s.cpu.freq_ghz).c_str() : "-");
        std::printf("mem: total %.2f used %.2f avail %.2f cached %.2f GiB\n", s.mem.total / g, s.mem.used / g,
                    s.mem.available / g, s.mem.cached / g);
        for (const auto& d : s.disks)
            std::printf("disk %s: %.1f/%.1f GiB read %s write %s B/s\n", d.name.c_str(), d.used / g, d.total / g,
                        d.read_bps ? std::to_string(*d.read_bps).c_str() : "-",
                        d.write_bps ? std::to_string(*d.write_bps).c_str() : "-");
        if (s.net)
            std::printf("net %s %s: rx %.0f tx %.0f B/s\n", s.net->iface.c_str(), s.net->ip.c_str(), s.net->rx_bps,
                        s.net->tx_bps);
        if (s.battery) std::printf("battery %d%% %s\n", s.battery->percent, s.battery->charging ? "AC" : "BAT");
        std::printf("uptime %llu s\n", static_cast<unsigned long long>(s.uptime_s));
    }
}

TEST_CASE("macos gpu collector smoke") {
    auto c = gp::GpuCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    s.gpu_procs = {{12345, "sentinel", 0, "3D", 0.5, std::nullopt}};
    c->sample(s, false);
    REQUIRE(s.gpu_procs.size() == 1);  // non-proc tick: untouched
    c->sample(s, true);
    CHECK(s.gpu_procs.empty());  // macOS v1: no per-process GPU data
    if (s.gpus.empty()) {
        MESSAGE("no IOAccelerator on this runner: skipped");
        return;
    }
    CHECK(s.gpus.size() >= 1);
    bool seen_integrated = false;
    for (const auto& g : s.gpus) {
        CHECK(!g.name.empty());
        if (g.integrated) {
            seen_integrated = true;
        } else {
            CHECK(!seen_integrated);  // discrete first
        }
        if (g.util) {
            CHECK(*g.util >= 0.0);
            CHECK(*g.util <= 1.0);
        }
        CHECK(!g.temp_c.has_value());
        CHECK(!g.power_w.has_value());
        if (g.vendor == gp::GpuVendor::Apple) {
            CHECK(g.integrated);
            CHECK(!g.vram_total.has_value());
        }
        if (g.vram_used && g.vram_total) {
            CHECK(*g.vram_used <= *g.vram_total);
        }
    }
    const auto n = s.gpus.size();
    c->sample(s, true);
    CHECK(s.gpus.size() == n);  // reused snapshot: no duplicates

    if (std::getenv("GPULSE_PRINT_SAMPLE"))
        for (const auto& g : s.gpus)
            std::printf("gpu %s: vendor %d integrated %d util %s shared %s vram %s/%s\n", g.name.c_str(),
                        static_cast<int>(g.vendor), g.integrated ? 1 : 0,
                        g.util ? std::to_string(*g.util).c_str() : "-",
                        g.shared_used ? std::to_string(*g.shared_used).c_str() : "-",
                        g.vram_used ? std::to_string(*g.vram_used).c_str() : "-",
                        g.vram_total ? std::to_string(*g.vram_total).c_str() : "-");
}

TEST_CASE("macos process_name") {
    CHECK(!gp::process_name(static_cast<uint32_t>(getpid())).empty());
    CHECK(gp::process_name(static_cast<uint32_t>(getpid())) != "pid " + std::to_string(getpid()));
    CHECK(gp::process_name(0x7ffffff0u) == "pid " + std::to_string(0x7ffffff0u));
}

#endif  // __APPLE__
