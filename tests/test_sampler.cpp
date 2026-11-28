#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include "app/sampler.hpp"
#include "core/snapshot.hpp"

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

TEST_CASE("sampler calls the source on its interval") {
    std::atomic<int> calls{0};
    std::atomic<int> notified{0};
    {
        gp::Sampler s([&](gp::Snapshot&, bool) { ++calls; }, 50ms, [&] { ++notified; });
        std::this_thread::sleep_for(300ms);
    }
    // Ideal is 6-7 (one at start, then every 50 ms); wide bounds for loaded machines.
    CHECK(calls.load() >= 3);
    CHECK(calls.load() <= 9);
    CHECK(notified.load() == calls.load());
}

TEST_CASE("sampler enumerates gpu processes at most once per second") {
    std::mutex m;
    std::vector<Clock::time_point> enums;
    int calls = 0;
    {
        gp::Sampler s(
            [&](gp::Snapshot&, bool include_procs) {
                std::lock_guard lk(m);
                ++calls;
                if (include_procs) enums.push_back(Clock::now());
            },
            50ms, [] {});
        std::this_thread::sleep_for(1200ms);
    }
    // Ideal is ~24; slow CI runners (macOS) coalesce timers, so only demand a few.
    REQUIRE(calls >= 4);
    REQUIRE(!enums.empty());  // the very first sample enumerates
    CHECK(enums.size() <= 2);
    for (std::size_t i = 1; i < enums.size(); ++i)
        CHECK(enums[i] - enums[i - 1] >= 950ms);
}

TEST_CASE("sampler destructor returns promptly at a long interval") {
    std::atomic<int> calls{0};
    auto s = std::make_unique<gp::Sampler>([&](gp::Snapshot&, bool) { ++calls; }, 5000ms,
                                           [] {});
    std::this_thread::sleep_for(100ms);  // first sample done, now waiting 5 s
    const auto t0 = Clock::now();
    s.reset();
    CHECK(Clock::now() - t0 < 200ms);
    CHECK(calls.load() == 1);
}

TEST_CASE("sampler publishes snapshots and carries gpu processes over") {
    std::atomic<int> n{0};
    gp::Sampler s(
        [&](gp::Snapshot& snap, bool include_procs) {
            snap.uptime_s = static_cast<uint64_t>(++n);
            snap.gpus.assign(1, gp::GpuSample{});  // collectors reset what they own
            if (include_procs) snap.gpu_procs.assign(1, gp::GpuProc{42, "x.exe", 0, "3D", .5, {}});
        },
        50ms, [] {});
    std::this_thread::sleep_for(200ms);
    auto a = s.latest();
    REQUIRE(a != nullptr);
    CHECK(a->uptime_s >= 2);
    REQUIRE(a->gpu_procs.size() == 1);  // carried over from the first (enumerating) sample
    CHECK(a->gpu_procs[0].pid == 42);
    std::this_thread::sleep_for(100ms);
    auto b = s.latest();
    CHECK(b->uptime_s > a->uptime_s);  // `a` kept its value: published copies are immutable
}

TEST_CASE("sampler set_interval wakes the thread immediately") {
    std::atomic<int> calls{0};
    gp::Sampler s([&](gp::Snapshot&, bool) { ++calls; }, 5000ms, [] {});
    std::this_thread::sleep_for(100ms);
    REQUIRE(calls.load() == 1);
    s.set_interval(50ms);
    std::this_thread::sleep_for(300ms);
    CHECK(calls.load() >= 4);
}

TEST_CASE("sampler wait_first returns the first sample quickly") {
    gp::Sampler s([](gp::Snapshot& snap, bool) { snap.uptime_s = 7; }, 5000ms, [] {});
    const auto t0 = Clock::now();
    auto first = s.wait_first(1000ms);
    CHECK(Clock::now() - t0 < 200ms);
    REQUIRE(first != nullptr);
    CHECK(first->uptime_s == 7);
}

TEST_CASE("sampler sleep_for inside a source is cut short by destruction") {
    std::atomic<bool> entered{false}, finished_sleep{true}, stop_seen{false};
    auto s = std::make_unique<gp::Sampler>(
        [&](gp::Snapshot&, bool) {
            entered = true;
            finished_sleep = gp::Sampler::sleep_for(5000ms);
            stop_seen = gp::Sampler::stop_requested();
        },
        5000ms, [] {});
    while (!entered) std::this_thread::sleep_for(5ms);
    CHECK_FALSE(gp::Sampler::stop_requested());  // not a sampler thread
    const auto t0 = Clock::now();
    s.reset();
    CHECK(Clock::now() - t0 < 200ms);
    CHECK_FALSE(finished_sleep.load());
    CHECK(stop_seen.load());
}

TEST_CASE("sampler sleep_for outside a sampler thread is a plain sleep") {
    const auto t0 = Clock::now();
    CHECK(gp::Sampler::sleep_for(20ms));
    CHECK(Clock::now() - t0 >= 20ms);
}

TEST_CASE("sampler survives a throwing source") {
    std::atomic<int> calls{0};
    {
        gp::Sampler s(
            [&](gp::Snapshot&, bool) {
                if (++calls == 1) throw std::runtime_error("boom");
            },
            50ms, [] {});
        // Wait for a few samples rather than a fixed time: slow runners stretch the period.
        const auto deadline = Clock::now() + 3000ms;
        while (calls.load() < 3 && Clock::now() < deadline) std::this_thread::sleep_for(10ms);
        CHECK(s.latest() != nullptr);
        CHECK(s.last_error() == "boom");
    }
    CHECK(calls.load() >= 3);
}
