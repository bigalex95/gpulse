#include "collect/demo.hpp"

#include <algorithm>
#include <cmath>

namespace gp {

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;

struct Scenario {
    std::string_view name;
    double cpu, j, gpu, vram, igpu, ram, down, up, disk;
};

// Mockup SCN.
constexpr Scenario kScn[] = {
    {"idle", .07, .10, .02, .35, .08, 14.2, .05, .02, .5},
    {"work", .97, .05, .03, .40, .10, 17.7, .10, .05, 3},
    {"game", .45, .20, .93, 4.7, .05, 19.6, .6, .15, 8},
    {"ml", .30, .12, .98, 5.5, .07, 21.2, 1.2, .08, 40},
};
enum { kIdle, kWork, kGame, kMl };

constexpr double kNone = -1;  // "undefined" in the mockup's u/m maps

// Mockup PROCS: util target and VRAM target (GiB) per scenario, plus VRAM default.
struct ProcDef {
    uint32_t pid;
    const char* name;
    int gpu;  // 0 = RTX 3050, 1 = 680M
    const char* eng;
    double u[4];
    double m[4];
    double mdef;
};
constexpr ProcDef kProcs[10] = {
    {30412, "python.exe", 0, "Compute", {0, 0, 0, .95}, {kNone, kNone, kNone, 5.0}, 0},
    {27740, "Unity.exe", 0, "3D", {0, 0, .88, 0}, {kNone, kNone, 4.2, kNone}, 0},
    {6612, "NVIDIA Overlay.exe", 0, "3D", {0, 0, .02, 0}, {kNone, kNone, .12, kNone}, .03},
    {5120, "nvcontainer.exe", 0, "Copy", {0, 0, 0, .01}, {kNone, kNone, kNone, kNone}, .04},
    {4120, "dwm.exe", 1, "3D", {.06, .07, .03, .05}, {kNone, kNone, kNone, kNone}, .31},
    {18872, "chrome.exe", 1, "Video Decode", {.04, .05, 0, .03}, {kNone, kNone, kNone, kNone}, .42},
    {22184, "claude.exe", 1, "3D", {.02, .03, .01, .02}, {kNone, kNone, kNone, kNone}, .18},
    {9932, "Code.exe", 1, "3D", {.01, .02, 0, .02}, {kNone, kNone, kNone, kNone}, .15},
    {21928, "WindowsTerminal.exe", 1, "3D", {.01, .02, .01, .01}, {kNone, kNone, kNone, kNone}, .08},
    {14204, "ms-teams.exe", 1, "3D", {.01, .01, 0, 0}, {kNone, kNone, kNone, kNone}, .12},
};

double clamp(double v, double a, double b) { return std::max(a, std::min(b, v)); }

uint64_t bytes(double gib) { return static_cast<uint64_t>(std::llround(gib * kGiB)); }

}  // namespace

DemoCollector::DemoCollector(uint32_t seed) : rng_(seed) {
    core_now_.fill(.2);
    for (std::size_t i = 0; i < 10; ++i) proc_mem_[i] = kProcs[i].mdef;
    for (int i = 0; i < 260; ++i) step();  // mockup warm-up (scenario "work")
}

void DemoCollector::set_scenario(std::string_view name) {
    for (int i = 0; i < 4; ++i)
        if (kScn[i].name == name) scenario_ = i;
}

double DemoCollector::rnd() { return static_cast<double>(rng_()) / 4294967296.0; }

double DemoCollector::approach(double cur, double tgt, double rate, double jit) {
    return clamp(cur + (tgt - cur) * rate + (rnd() - .5) * jit, 0, 1);
}

double DemoCollector::burst() { return rnd() < .15 ? 5 + rnd() * 4 : .4 + rnd(); }

void DemoCollector::step() {
    ++tick_;
    const Scenario& sc = kScn[scenario_];
    double tot = 0;
    for (int i = 0; i < kCores; ++i) {
        double tgt = sc.cpu;
        if (scenario_ == kGame) tgt += (i % 8 < 4 ? .3 : -.15);
        if (scenario_ == kMl) tgt += (i == 0 || i == 8 ? .45 : -.05);
        if (scenario_ == kIdle && rnd() < .04) tgt += .6;
        core_now_[i] = approach(core_now_[i], clamp(tgt, 0, 1), .4, sc.j);
        tot += core_now_[i];
    }
    cpu_ = tot / kCores;
    freq_ = 2.9 + cpu_ * 1.6 + (rnd() - .5) * .1;

    gpu_ = approach(gpu_, sc.gpu, .35, .06);
    const double g = gpu_;
    vram_now_ = clamp(vram_now_ + (sc.vram - vram_now_) * .15 + (rnd() - .5) * .05, .1, 5.9);
    temp_ += ((42 + g * 36) - temp_) * .12 + (rnd() - .5) * .6;
    pwr_ = std::max(2.0, 3 + g * 68 + (rnd() - .5) * 3);
    clk_ = static_cast<int>(std::floor(210 + g * 1530 + (rnd() - .5) * 30 + .5));
    mclk_ = g > .1 ? 6001 : 405;
    pstate_ = g > .5 ? 0 : (g > .1 ? 2 : 8);
    igpu_ = approach(igpu_, sc.igpu, .3, .05);

    ram_ = clamp(ram_ + (sc.ram - ram_) * .08 + (rnd() - .5) * .05, 4, 30.5);
    cached_ = clamp(13.3 - (ram_ - 17.7) * .6, .5, 31.1 - ram_);
    commit_ = ram_ + 14.1;
    swap_ = clamp(1 + (ram_ - 17.7) * .3, .4, 13);

    down_ = sc.down * burst();
    up_ = sc.up * burst();
    for (std::size_t d = 0; d < disks_.size(); ++d) {
        const double k = d == 0 ? 1 : .6;
        disks_[d].r = sc.disk * k * burst();
        disks_[d].w = sc.disk * k * .5 * burst();
    }
    for (std::size_t i = 0; i < 10; ++i) {
        const ProcDef& p = kProcs[i];
        const double tgt = p.u[scenario_];
        proc_cur_[i] = tgt ? approach(proc_cur_[i], tgt, .4, tgt * .15) : proc_cur_[i] * .4;
        const double mt = p.m[scenario_] != kNone ? p.m[scenario_] : p.mdef;
        proc_mem_[i] += (mt - proc_mem_[i]) * .3;
    }
}

Snapshot DemoCollector::sample() {
    step();
    Snapshot s;
    s.cpu.model = "AMD Ryzen 7 7735HS with Radeon Graphics";
    s.cpu.total = cpu_;
    s.cpu.cores.assign(core_now_.begin(), core_now_.end());
    s.cpu.freq_ghz = freq_;

    s.mem.total = bytes(31.1);
    s.mem.used = bytes(ram_);
    s.mem.available = s.mem.total - s.mem.used;
    s.mem.cached = bytes(cached_);
    s.mem.commit_used = bytes(commit_);
    s.mem.commit_limit = bytes(45.6);
    s.mem.swap_used = bytes(swap_);
    s.mem.swap_total = bytes(13.2);

    const char* names[] = {"C:", "D:"};
    for (std::size_t d = 0; d < disks_.size(); ++d)
        s.disks.push_back({names[d], bytes(disks_[d].used), bytes(disks_[d].tot),
                           disks_[d].r * kMiB, disks_[d].w * kMiB});

    s.net = NetSample{"Wi-Fi", "192.168.1.35", down_ * 1e6 / 8, up_ * 1e6 / 8};

    GpuSample nv;
    nv.name = "NVIDIA GeForce RTX 3050 Laptop GPU";
    nv.vendor = GpuVendor::Nvidia;
    nv.util = gpu_;
    nv.vram_used = bytes(vram_now_);
    nv.vram_total = bytes(6.0);
    nv.temp_c = temp_;
    nv.power_w = pwr_;
    nv.clock_core_mhz = clk_;
    nv.clock_mem_mhz = mclk_;
    nv.pstate = pstate_;
    GpuSample amd;
    amd.name = "AMD Radeon 680M";
    amd.vendor = GpuVendor::Amd;
    amd.integrated = true;
    amd.util = igpu_;
    amd.shared_used = bytes(1.1);
    s.gpus = {nv, amd};

    for (std::size_t i = 0; i < 10; ++i) {
        const ProcDef& p = kProcs[i];
        s.gpu_procs.push_back({p.pid, p.name, p.gpu, p.eng, proc_cur_[i], bytes(proc_mem_[i])});
    }
    s.battery = BatterySample{79, false};
    s.uptime_s = 101700 + tick_;
    return s;
}

}  // namespace gp
