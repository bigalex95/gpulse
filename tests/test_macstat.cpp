#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "collect/macstat.hpp"
#include "collect/rate.hpp"

using gp::macstat::mem_from_vm;
using gp::macstat::mount_visible;
using gp::macstat::VmCounts;

TEST_CASE("macstat: mem_from_vm matches Activity Monitor Memory Used") {
    VmCounts vm;
    vm.page_size = 16384;
    vm.internal = 100000;
    vm.purgeable = 10000;
    vm.wired = 50000;
    vm.compressor = 20000;
    vm.external = 30000;
    const uint64_t total = 8ull * 1024 * 1024 * 1024;  // 8589934592
    const auto m = mem_from_vm(total, vm);
    CHECK(m.total == total);
    CHECK(m.used == 2621440000ull);       // (100000 - 10000 + 50000 + 20000) * 16384
    CHECK(m.cached == 655360000ull);      // (30000 + 10000) * 16384
    CHECK(m.available == 5968494592ull);  // total - used
    CHECK(!m.swap_total);
    CHECK(!m.commit_used);
}

TEST_CASE("macstat: mem_from_vm clamps inconsistent counts") {
    VmCounts vm;
    vm.page_size = 4096;
    vm.internal = 10;
    vm.purgeable = 20;  // purgeable > internal: no underflow
    vm.wired = 1000;
    const auto m = mem_from_vm(4096 * 100, vm);  // used would exceed total
    CHECK(m.used == m.total);
    CHECK(m.available == 0);
}

TEST_CASE("macstat: mount_visible") {
    CHECK(mount_visible(true, false, "/"));
    CHECK(mount_visible(true, false, "/Volumes/USB"));
    CHECK_FALSE(mount_visible(true, true, "/System/Volumes/VM"));
    CHECK_FALSE(mount_visible(false, false, "/Volumes/net"));
    CHECK_FALSE(mount_visible(true, false, "/System/Volumes/Data"));
    CHECK_FALSE(mount_visible(true, true, "/Volumes/Hidden"));
    CHECK_FALSE(mount_visible(true, false, "/VolumesX"));
}

TEST_CASE("macstat: 32-bit network counter wrap yields 0 (Review: wrap)") {
    CHECK(gp::counter_rate(4294967290ull, 10, 1) == 0);
}

using gp::macstat::battery_percent;
using gp::macstat::cpu_load;
using gp::macstat::CpuTicks;
using gp::macstat::IfStat;
using gp::macstat::pick_iface;

TEST_CASE("macstat: cpu_load per core and total from tick deltas") {
    const std::vector<CpuTicks> prev{{100, 50, 850, 0}, {0, 0, 1000, 0}};
    const std::vector<CpuTicks> cur{{150, 90, 950, 10}, {0, 0, 1100, 0}};
    const auto l = cpu_load(prev, cur);
    REQUIRE(l.cores.size() == 2);
    CHECK(l.cores[0] == doctest::Approx(0.5));  // 100 busy of 200
    CHECK(l.cores[1] == 0.0);
    CHECK(l.total == doctest::Approx(100.0 / 300.0));
}

TEST_CASE("macstat: cpu_load handles 32-bit tick wrap") {
    const std::vector<CpuTicks> prev{{4294967200u, 0, 0, 0}};
    const std::vector<CpuTicks> cur{{104, 0, 100, 0}};  // user advanced by 200
    const auto l = cpu_load(prev, cur);
    REQUIRE(l.cores.size() == 1);
    CHECK(l.cores[0] == doctest::Approx(2.0 / 3.0));
    CHECK(l.total == doctest::Approx(2.0 / 3.0));
}

TEST_CASE("macstat: cpu_load without baseline or with a changed CPU count") {
    const std::vector<CpuTicks> cur{{1, 1, 1, 1}, {2, 2, 2, 2}};
    const auto none = cpu_load({}, cur);
    CHECK(none.cores.empty());
    CHECK(none.total == 0.0);
    const auto changed = cpu_load({{0, 0, 0, 0}}, cur);
    REQUIRE(changed.cores.size() == 2);
    for (double v : changed.cores) CHECK(v == 0.0);
    CHECK(changed.total == 0.0);
    const auto idle = cpu_load(cur, cur);  // no ticks elapsed
    REQUIRE(idle.cores.size() == 2);
    CHECK(idle.cores[0] == 0.0);
    CHECK(idle.total == 0.0);
}

TEST_CASE("macstat: pick_iface takes the busiest up non-loopback IPv4 interface") {
    std::vector<IfStat> ifs{
        {"lo0", 900000, 900000, true, true, "127.0.0.1"},
        {"en0", 100, 0, true, false, "192.168.1.5"},
        {"en1", 1000, 1000, true, false, ""},          // no IPv4
        {"utun0", 50, 0, true, false, "10.0.0.2"},
        {"awdl0", 5000, 5000, false, false, "10.1.1.1"},  // down
    };
    CHECK(pick_iface(ifs) == 1);
    ifs[3].tx = 100;  // utun0: 150 > en0: 100
    CHECK(pick_iface(ifs) == 3);
    CHECK(pick_iface({}) == -1);
    CHECK(pick_iface({{"lo0", 1, 1, true, true, "127.0.0.1"}}) == -1);
}

TEST_CASE("macstat: battery_percent") {
    CHECK(battery_percent(50, 100) == 50);
    CHECK(battery_percent(4000, 5000) == 80);
    CHECK(battery_percent(120, 100) == 100);
    CHECK(!battery_percent(0, 0));
    CHECK(!battery_percent(-1, 100));
}
