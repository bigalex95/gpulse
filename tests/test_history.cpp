#include <doctest/doctest.h>

#include "core/history.hpp"
#include "core/snapshot.hpp"

namespace {

gp::Snapshot make_snapshot(std::size_t cores) {
    gp::Snapshot s;
    s.cpu.total = 0.5;
    s.cpu.cores.assign(cores, 0.25);
    return s;
}

}  // namespace

TEST_CASE("History grows per-core buffers on demand") {
    gp::History h;
    for (int i = 0; i < 3; ++i) h.push(make_snapshot(16));
    CHECK(h.core_count() == 16);
    CHECK(h.core(15).size() == 3);
    CHECK(h.core(0).back_or(-1.0) == doctest::Approx(0.25));
    CHECK(h.cpu().size() == 3);
    CHECK(h.cpu().back_or(-1.0) == doctest::Approx(0.5));
}

TEST_CASE("History pushes no CPU sample for a snapshot without cores") {
    gp::History h;
    h.push(gp::Snapshot{});  // no CPU data (first frame, or no collector)
    CHECK(h.cpu().size() == 0);
    CHECK(h.core_count() == 0);
    h.push(make_snapshot(4));
    CHECK(h.cpu().size() == 1);
}

TEST_CASE("History pushes nothing for missing GPU util") {
    gp::History h;
    gp::Snapshot s = make_snapshot(4);
    gp::GpuSample g;
    g.name = "Radeon 680M";
    s.gpus.push_back(g);
    h.push(s);
    CHECK(h.gpu_count() == 1);
    CHECK(h.gpu_util(0).size() == 0);
    CHECK(h.gpu_vram(0).size() == 0);
}

TEST_CASE("History GPU util and VRAM ratio") {
    gp::History h;
    gp::Snapshot s = make_snapshot(1);
    gp::GpuSample g;
    g.util = 0.75;
    g.vram_used = 1024;
    g.vram_total = 4096;
    s.gpus.push_back(g);
    h.push(s);
    CHECK(h.gpu_util(0).back_or(-1.0) == doctest::Approx(0.75));
    CHECK(h.gpu_vram(0).back_or(-1.0) == doctest::Approx(0.25));
}

TEST_CASE("History mem ratio is used/total") {
    gp::History h;
    gp::Snapshot s = make_snapshot(1);
    s.mem.total = 1000;
    s.mem.used = 250;
    h.push(s);
    REQUIRE(h.mem().size() == 1);
    CHECK(h.mem().back_or(-1.0) == doctest::Approx(0.25));

    gp::Snapshot empty = make_snapshot(1);  // total == 0 -> nothing pushed
    h.push(empty);
    CHECK(h.mem().size() == 1);
}

TEST_CASE("History net rates only when net present") {
    gp::History h;
    h.push(make_snapshot(1));
    CHECK(h.net_rx().size() == 0);
    CHECK(h.net_tx().size() == 0);

    gp::Snapshot s = make_snapshot(1);
    s.net = gp::NetSample{"eth0", "10.0.0.2", 100.0, 50.0};
    h.push(s);
    CHECK(h.net_rx().back_or(-1.0) == doctest::Approx(100.0));
    CHECK(h.net_tx().back_or(-1.0) == doctest::Approx(50.0));
}

TEST_CASE("History out-of-range accessors return empty buffers") {
    gp::History h;
    CHECK(h.core_count() == 0);
    CHECK(h.gpu_count() == 0);
    CHECK(h.core(99).size() == 0);
    CHECK(h.gpu_util(3).size() == 0);
    CHECK(h.gpu_vram(3).size() == 0);
}
