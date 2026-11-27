#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <string_view>

#include "core/snapshot.hpp"

namespace gp {

// Port of the mockup's simulation (SCN scenarios, PROCS list, step()): 16 cores,
// RTX 3050 6 GB Laptop + Radeon 680M iGPU. Deterministic for a given seed.
class DemoCollector {
public:
    explicit DemoCollector(uint32_t seed = 1);

    // "idle" | "work" | "game" | "ml"; anything else is ignored. Default "work".
    void set_scenario(std::string_view name);

    // Advances the simulation one step and returns the new state.
    Snapshot sample();

private:
    static constexpr int kCores = 16;
    struct Disk {
        double r = 0, w = 0, used, tot;
    };

    double rnd();  // Math.random(): [0, 1)
    double approach(double cur, double tgt, double rate, double jit);
    double burst();
    void step();

    std::mt19937 rng_;
    int scenario_ = 1;  // index into the scenario table (work)
    uint64_t tick_ = 0;
    std::array<double, kCores> core_now_{};
    double cpu_ = 0, freq_ = 3.2, gpu_ = 0, igpu_ = 0, vram_now_ = .4, temp_ = 48, pwr_ = 5;
    int clk_ = 210, mclk_ = 405, pstate_ = 8;
    double ram_ = 17.7, cached_ = 13.3, commit_ = 31.8, swap_ = 1.0, down_ = 0, up_ = 0;
    std::array<Disk, 2> disks_{Disk{0, 0, 357, 475}, Disk{0, 0, 279, 476}};
    std::array<double, 10> proc_cur_{}, proc_mem_{};
};

}  // namespace gp
