#ifdef _WIN32

#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <thread>

#include "collect/collector.hpp"
#include "collect/win/pdh.hpp"
#include "core/snapshot.hpp"

TEST_CASE("windows system collector smoke") {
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
    CHECK(s.mem.total > 0);
    CHECK(s.mem.used <= s.mem.total);
    bool any_disk = false;
    for (const auto& d : s.disks) any_disk = any_disk || d.total > 0;
    CHECK(any_disk);
    CHECK(s.uptime_s > 0);
    if (s.net) {
        CHECK(s.net->rx_bps >= 0.0);
        CHECK(s.net->tx_bps >= 0.0);
    }

    // Manual inspection: set GPULSE_PRINT_SAMPLE=1 to dump the sample.
    char* env = nullptr;
    std::size_t env_len = 0;
    const bool print = _dupenv_s(&env, &env_len, "GPULSE_PRINT_SAMPLE") == 0 && env != nullptr;
    std::free(env);
    if (print) {
        std::printf("cpu: %s | cores %zu | total %.1f%% | freq %s\n", s.cpu.model.c_str(),
                    s.cpu.cores.size(), s.cpu.total * 100,
                    s.cpu.freq_ghz ? std::to_string(*s.cpu.freq_ghz).c_str() : "-");
        const double g = 1024.0 * 1024 * 1024;
        std::printf("mem: total %.2f used %.2f avail %.2f cached %.2f GiB", s.mem.total / g,
                    s.mem.used / g, s.mem.available / g, s.mem.cached / g);
        if (s.mem.commit_used)
            std::printf(" | commit %.2f/%.2f swap %.2f/%.2f GiB", *s.mem.commit_used / g,
                        *s.mem.commit_limit / g, *s.mem.swap_used / g, *s.mem.swap_total / g);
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
        std::printf("uptime: %llu s\n", static_cast<unsigned long long>(s.uptime_s));
    }
}

TEST_CASE("windows system collector: reused snapshot holds no stale data") {
    auto c = gp::SystemCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s);
    const auto disks = s.disks.size();
    const bool has_battery = s.battery.has_value();
    c->sample(s);
    CHECK(s.disks.size() == disks);
    CHECK(s.battery.has_value() == has_battery);
    // Swap comes from the pagefile list: when present it never exceeds its size.
    if (s.mem.swap_total) {
        REQUIRE(s.mem.swap_used.has_value());
        CHECK(*s.mem.swap_used <= *s.mem.swap_total);
    }
}

TEST_CASE("pdh query: english counter path works on any locale") {
    gp::PdhQuery q;
    REQUIRE(q.add(L"\\Processor Information(_Total)\\% Processor Time", "cpu"));
    CHECK(q.collect());
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(q.collect());
    auto v = q.value("cpu");
    REQUIRE(v.has_value());
    CHECK(*v >= 0.0);
    CHECK(!q.value("missing").has_value());
}

#endif  // _WIN32
