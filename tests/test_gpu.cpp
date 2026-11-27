#include <doctest/doctest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "collect/collector.hpp"
#include "collect/gpu/gpu_merge.hpp"
#include "collect/gpu/nvml.hpp"
#include "core/snapshot.hpp"

namespace {
constexpr uint64_t kLuidA = 0xF8A8;
constexpr uint64_t kLuidB = 0x0000000100001234ull;
}  // namespace

TEST_CASE("gpu: parse_engine_instance") {
    auto e = gp::parse_engine_instance("pid_19284_luid_0x00000000_0x0000F8A8_phys_0_eng_0_engtype_3D");
    REQUIRE(e.has_value());
    CHECK(e->pid == 19284);
    CHECK(e->luid == 0xF8A8);
    CHECK(e->engtype == "3D");

    auto v = gp::parse_engine_instance("pid_7_luid_0x00000001_0x00001234_phys_0_eng_3_engtype_Video Decode");
    REQUIRE(v.has_value());
    CHECK(v->pid == 7);
    CHECK(v->luid == kLuidB);
    CHECK(v->engtype == "Video Decode");

    CHECK(!gp::parse_engine_instance("").has_value());
    CHECK(!gp::parse_engine_instance("garbage").has_value());
    CHECK(!gp::parse_engine_instance("pid_x_luid_0x0_0x0_phys_0_eng_0_engtype_3D").has_value());
    CHECK(!gp::parse_engine_instance("pid_1_luid_0x00000000_0x0000F8A8_phys_0").has_value());
    CHECK(!gp::parse_engine_instance("_Total").has_value());
}

TEST_CASE("gpu: parse_luid_instance for adapter and process memory names") {
    auto a = gp::parse_luid_instance("luid_0x00000000_0x0000F8A8_phys_0");
    REQUIRE(a.has_value());
    CHECK(a->first == 0);  // no pid
    CHECK(a->second == kLuidA);

    auto p = gp::parse_luid_instance("pid_1234_luid_0x00000001_0x00001234_phys_0");
    REQUIRE(p.has_value());
    CHECK(p->first == 1234);
    CHECK(p->second == kLuidB);

    CHECK(!gp::parse_luid_instance("luid_0xZZ_0x00_phys_0").has_value());
    CHECK(!gp::parse_luid_instance("Total").has_value());
}

TEST_CASE("gpu: aggregate_engines sums per engtype and takes the max") {
    using EI = gp::EngineInstance;
    std::vector<std::pair<EI, double>> in = {
        {EI{1, kLuidA, "3D"}, 30},
        {EI{1, kLuidA, "3D"}, 20},
        {EI{1, kLuidA, "Copy"}, 10},
    };
    std::vector<gp::AdapterUse> adapters;
    std::vector<gp::ProcUse> procs;
    gp::aggregate_engines(in, adapters, procs);
    REQUIRE(procs.size() == 1);
    CHECK(procs[0].pid == 1);
    CHECK(procs[0].luid == kLuidA);
    CHECK(procs[0].engine == "3D");
    CHECK(procs[0].util == doctest::Approx(0.5));
    REQUIRE(adapters.size() == 1);
    CHECK(adapters[0].luid == kLuidA);
    CHECK(adapters[0].util == doctest::Approx(0.5));
}

TEST_CASE("gpu: aggregate_engines across pids, adapters and clamping") {
    using EI = gp::EngineInstance;
    std::vector<std::pair<EI, double>> in = {
        {EI{1, kLuidA, "3D"}, 40},
        {EI{2, kLuidA, "3D"}, 30},           // adapter A 3D = 70
        {EI{2, kLuidA, "Video Decode"}, 50},  // pid 2 -> 0.5 "Video Decode"
        {EI{3, kLuidB, "Compute_0"}, 150},    // clamps to 1
    };
    std::vector<gp::AdapterUse> adapters;
    std::vector<gp::ProcUse> procs = {{99, 0, "stale", 1.0}};  // outputs are replaced
    gp::aggregate_engines(in, adapters, procs);
    REQUIRE(procs.size() == 3);
    REQUIRE(adapters.size() == 2);
    for (const auto& p : procs) {
        if (p.pid == 1) CHECK(p.util == doctest::Approx(0.4));
        if (p.pid == 2) {
            CHECK(p.engine == "Video Decode");
            CHECK(p.util == doctest::Approx(0.5));
        }
        if (p.pid == 3) CHECK(p.util == doctest::Approx(1.0));
        CHECK(p.pid != 99);
    }
    for (const auto& a : adapters) {
        if (a.luid == kLuidA) CHECK(a.util == doctest::Approx(0.7));
        if (a.luid == kLuidB) CHECK(a.util == doctest::Approx(1.0));
    }
}

TEST_CASE("gpu: nvml_gate queries while active and for 5 s after") {
    std::optional<double> last;
    CHECK(!gp::nvml_gate(false, 0.0, last));  // never active: no NVML, no init
    CHECK(!last.has_value());
    CHECK(gp::nvml_gate(true, 10.0, last));
    CHECK(*last == 10.0);
    CHECK(gp::nvml_gate(false, 11.0, last));   // hysteresis
    CHECK(gp::nvml_gate(false, 14.9, last));
    CHECK(!gp::nvml_gate(false, 15.0, last));  // 5 s idle: stop
    CHECK(!gp::nvml_gate(false, 60.0, last));
    CHECK(gp::nvml_gate(true, 61.0, last));    // activity again
    CHECK(gp::nvml_gate(false, 62.0, last, 2.0));
    CHECK(!gp::nvml_gate(false, 63.0, last, 2.0));
}

TEST_CASE("gpu: nvml_active ignores idle contexts and sub-floor utilisation") {
    CHECK(!gp::nvml_active(0, 0.0, false));    // idle contexts: 0 B, 0 %
    CHECK(!gp::nvml_active(0, 0.001, false));  // background blip below 0.5 %
    CHECK(!gp::nvml_active(0, 0.0049, false));
    CHECK(gp::nvml_active(0, gp::kNvmlActiveUtil, false));
    CHECK(gp::nvml_active(0, 0.25, false));
    CHECK(gp::nvml_active(1, 0.0, false));     // dedicated memory in use
    CHECK(gp::nvml_active(0, 0.0, true));      // a process holds dedicated memory on it
}

TEST_CASE("gpu: guess_integrated") {
    constexpr uint64_t kMiB = 1024ull * 1024;
    CHECK(gp::guess_integrated(gp::GpuVendor::Amd, 512 * kMiB));
    CHECK(!gp::guess_integrated(gp::GpuVendor::Nvidia, 512 * kMiB));
    CHECK(gp::guess_integrated(gp::GpuVendor::Intel, 0));
    CHECK(!gp::guess_integrated(gp::GpuVendor::Amd, 8192 * kMiB));
    CHECK(!gp::guess_integrated(gp::GpuVendor::Amd, 1024 * kMiB));  // exactly 1 GiB: discrete
}

TEST_CASE("gpu: resolve_integrated prefers the DXCore flag") {
    constexpr uint64_t kMiB = 1024ull * 1024;
    // UMA carve-out: a 680M reporting 4 GiB "dedicated" is still integrated.
    CHECK(gp::resolve_integrated(true, gp::GpuVendor::Amd, 4096 * kMiB));
    CHECK(!gp::resolve_integrated(false, gp::GpuVendor::Amd, 256 * kMiB));
    // No DXCore answer (pre-2004 Windows, property unsupported): heuristic.
    CHECK(gp::resolve_integrated(std::nullopt, gp::GpuVendor::Amd, 256 * kMiB));
    CHECK(!gp::resolve_integrated(std::nullopt, gp::GpuVendor::Nvidia, 256 * kMiB));
}

TEST_CASE("gpu: vendor_from_pci") {
    CHECK(gp::vendor_from_pci(0x10DE) == gp::GpuVendor::Nvidia);
    CHECK(gp::vendor_from_pci(0x1002) == gp::GpuVendor::Amd);
    CHECK(gp::vendor_from_pci(0x8086) == gp::GpuVendor::Intel);
    CHECK(gp::vendor_from_pci(0x106B) == gp::GpuVendor::Apple);
    CHECK(gp::vendor_from_pci(0x1234) == gp::GpuVendor::Other);
}

TEST_CASE("gpu: vendor_from_name") {
    CHECK(gp::vendor_from_name("Apple M2 Pro") == gp::GpuVendor::Apple);
    CHECK(gp::vendor_from_name("AMD Radeon Pro 5500M") == gp::GpuVendor::Amd);
    CHECK(gp::vendor_from_name("Radeon Pro 560X") == gp::GpuVendor::Amd);
    CHECK(gp::vendor_from_name("Intel(R) UHD Graphics 630") == gp::GpuVendor::Intel);
    CHECK(gp::vendor_from_name("Intel Iris Plus Graphics") == gp::GpuVendor::Intel);
    CHECK(gp::vendor_from_name("NVIDIA GeForce GT 750M") == gp::GpuVendor::Nvidia);
    CHECK(gp::vendor_from_name("GeForce GTX 680") == gp::GpuVendor::Nvidia);
    CHECK(gp::vendor_from_name("GPU") == gp::GpuVendor::Other);
    CHECK(gp::vendor_from_name("") == gp::GpuVendor::Other);
}

TEST_CASE("gpu: apply_accel_stats on an Apple GPU") {
    gp::GpuSample g;
    g.vendor = gp::GpuVendor::Apple;
    g.integrated = true;
    gp::apply_accel_stats(g, 37, 512ll << 20, 999, 8192);
    REQUIRE(g.util.has_value());
    CHECK(*g.util == doctest::Approx(0.37));
    REQUIRE(g.shared_used.has_value());
    CHECK(*g.shared_used == (512ull << 20));
    CHECK(!g.vram_used.has_value());  // unified memory: no VRAM
    CHECK(!g.vram_total.has_value());
}

TEST_CASE("gpu: apply_accel_stats on a discrete AMD GPU") {
    gp::GpuSample g;
    g.vendor = gp::GpuVendor::Amd;
    gp::apply_accel_stats(g, 5, 123, 1ll << 30, 4096);
    CHECK(*g.util == doctest::Approx(0.05));
    REQUIRE(g.vram_used.has_value());
    CHECK(*g.vram_used == (1ull << 30));
    REQUIRE(g.vram_total.has_value());
    CHECK(*g.vram_total == 4096ull * 1024 * 1024);
    CHECK(!g.shared_used.has_value());
}

TEST_CASE("gpu: apply_accel_stats clamps and hides missing or invalid values") {
    gp::GpuSample g;
    g.vendor = gp::GpuVendor::Amd;
    gp::apply_accel_stats(g, 150, std::nullopt, 8ll << 30, 4096);
    CHECK(*g.util == 1.0);
    CHECK(*g.vram_used == *g.vram_total);  // used never exceeds total

    gp::GpuSample h;
    h.vendor = gp::GpuVendor::Amd;
    gp::apply_accel_stats(h, -3, std::nullopt, -1, 0);
    CHECK(*h.util == 0.0);
    CHECK(!h.vram_used.has_value());   // negative: invalid
    CHECK(!h.vram_total.has_value());  // 0 MB: unknown

    gp::GpuSample a;
    a.vendor = gp::GpuVendor::Apple;
    a.integrated = true;
    gp::apply_accel_stats(a, std::nullopt, -5, std::nullopt, std::nullopt);
    CHECK(!a.util.has_value());
    CHECK(!a.shared_used.has_value());

    // An Intel iGPU on an Intel Mac: system memory in use is shared memory.
    gp::GpuSample i;
    i.vendor = gp::GpuVendor::Intel;
    i.integrated = true;
    gp::apply_accel_stats(i, 10, 300ll << 20, std::nullopt, std::nullopt);
    CHECK(*i.shared_used == (300ull << 20));
    CHECK(!i.vram_used.has_value());
}

TEST_CASE("gpu: apply_accel_stats resets stale fields") {
    gp::GpuSample g;
    g.vendor = gp::GpuVendor::Amd;
    gp::apply_accel_stats(g, 50, std::nullopt, 100, 1);
    gp::apply_accel_stats(g, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    CHECK(!g.util.has_value());
    CHECK(!g.vram_used.has_value());
    CHECK(!g.vram_total.has_value());
}

TEST_CASE("gpu: linux_nvml_allowed") {
    CHECK(!gp::linux_nvml_allowed("suspended"));
    CHECK(!gp::linux_nvml_allowed("suspending"));
    CHECK(!gp::linux_nvml_allowed("suspended\n"));
    CHECK(gp::linux_nvml_allowed("active"));
    CHECK(gp::linux_nvml_allowed("resuming"));
    CHECK(gp::linux_nvml_allowed("unsupported"));
    CHECK(gp::linux_nvml_allowed(""));
}

TEST_CASE("gpu: linux_dgpu_poll suspended never polls") {
    std::optional<double> active, probe;
    CHECK(!gp::linux_dgpu_poll("suspended", "auto", 0.0, active, probe));
    CHECK(!gp::linux_dgpu_poll("suspending\n", "auto", 100.0, active, probe));
    CHECK(!probe.has_value());
    active = 99.0;  // even right after activity
    CHECK(!gp::linux_dgpu_poll("suspended", "auto", 100.0, active, probe));
}

TEST_CASE("gpu: linux_dgpu_poll probes an idle card every 30 s") {
    std::optional<double> active, probe;
    CHECK(gp::linux_dgpu_poll("active", "auto\n", 0.0, active, probe));  // first probe
    CHECK(*probe == 0.0);
    for (double t = 1.0; t < 30.0; t += 1.0) CHECK(!gp::linux_dgpu_poll("active", "auto", t, active, probe));
    CHECK(gp::linux_dgpu_poll("active", "auto", 30.0, active, probe));
    CHECK(*probe == 30.0);
    CHECK(!gp::linux_dgpu_poll("", "auto", 31.0, active, probe));
    CHECK(gp::linux_dgpu_poll("", "auto", 70.0, active, probe, 5.0, 10.0));  // custom probe interval
}

TEST_CASE("gpu: linux_dgpu_poll holds for 5 s after activity") {
    std::optional<double> active, probe;
    CHECK(gp::linux_dgpu_poll("active", "auto", 0.0, active, probe));
    active = 0.0;  // that poll showed activity
    CHECK(gp::linux_dgpu_poll("active", "auto", 1.0, active, probe));
    CHECK(gp::linux_dgpu_poll("active", "auto", 4.9, active, probe));
    CHECK(!gp::linux_dgpu_poll("active", "auto", 5.0, active, probe));  // hold over, probe not due
    CHECK(!gp::linux_dgpu_poll("active", "auto", 29.9, active, probe));
    CHECK(gp::linux_dgpu_poll("active", "auto", 30.0, active, probe));  // probe
    CHECK(gp::linux_dgpu_poll("active", "auto", 31.0, active, probe, 2.0, 30.0) == false);
}

TEST_CASE("gpu: linux_dgpu_poll polls every tick when runtime PM is off") {
    // power/control "on" (runtime PM disabled) or missing: the card can never
    // runtime-suspend, so throttling it would only blank its metrics.
    for (const char* control : {"on\n", "on", ""}) {
        std::optional<double> active, probe;
        for (double t = 0.0; t < 40.0; t += 1.0) CHECK(gp::linux_dgpu_poll("active", control, t, active, probe));
        CHECK(gp::linux_dgpu_poll("", control, 41.0, active, probe));
        CHECK(!gp::linux_dgpu_poll("suspended", control, 42.0, active, probe));  // never while suspended
    }
}

TEST_CASE("gpu: normalize_pci_bus_id") {
    CHECK(gp::normalize_pci_bus_id("00000000:01:00.0") == "0000:01:00.0");
    CHECK(gp::normalize_pci_bus_id("0000:0A:00.1") == "0000:0a:00.1");
    CHECK(gp::normalize_pci_bus_id("0000:03:00.0\n") == "0000:03:00.0");
    CHECK(gp::normalize_pci_bus_id("01:00.0") == "0000:01:00.0");
    CHECK(gp::normalize_pci_bus_id("") == "");
}

TEST_CASE("gpu: process name lookup never returns blank") {
    CHECK(!gp::process_name(4).empty());  // System: protected, but never blank
}

#ifdef _WIN32

#include <windows.h>

TEST_CASE("gpu: protected process name comes from the process snapshot") {
    // System (pid 4) cannot be opened by a normal user; the Toolhelp fallback names it.
    CHECK(gp::process_name(4) != "pid 4");
}

TEST_CASE("gpu: exited process shows pid <n>") {
    wchar_t cmd[] = L"cmd.exe /c exit";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    REQUIRE(CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                           &pi));
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);  // last handle: the process object (and pid) is released
    const uint32_t pid = pi.dwProcessId;
    CHECK(gp::process_name(pid) == "pid " + std::to_string(pid));
}

namespace {

// Sets an environment variable for the scope (CRT environment, seen by _dupenv_s).
struct ScopedEnv {
    std::string name;
    std::string old;
    bool had = false;
    ScopedEnv(const char* n, const char* v) : name(n) {
        char* cur = nullptr;
        std::size_t len = 0;
        if (_dupenv_s(&cur, &len, n) == 0 && cur) {
            had = true;
            old = cur;
        }
        std::free(cur);
        _putenv_s(n, v);
    }
    ~ScopedEnv() { _putenv_s(name.c_str(), had ? old.c_str() : ""); }
};

bool env_set(const char* n) {
    char* v = nullptr;
    std::size_t len = 0;
    const bool set = _dupenv_s(&v, &len, n) == 0 && v != nullptr;
    std::free(v);
    return set;
}

const char* opt(const std::optional<double>& v, const char* fmt, char* buf, std::size_t n) {
    if (!v) return "-";
    std::snprintf(buf, n, fmt, *v);
    return buf;
}

void print_sample(const gp::Snapshot& s) {
    const double mib = 1024.0 * 1024;
    char b1[32], b2[32], b3[32], b4[32];
    for (std::size_t i = 0; i < s.gpus.size(); ++i) {
        const auto& g = s.gpus[i];
        auto mb = [&](const std::optional<uint64_t>& v, char* buf) {
            if (!v) return "-";
            std::snprintf(buf, 32, "%.0f MiB", static_cast<double>(*v) / mib);
            return static_cast<const char*>(buf);
        };
        char m1[32], m2[32], m3[32];
        std::printf("gpu%zu: %s | vendor %d | integrated %d | util %s | vram %s / %s | shared %s\n", i,
                    g.name.c_str(), static_cast<int>(g.vendor), g.integrated ? 1 : 0,
                    opt(g.util ? std::optional<double>(*g.util * 100) : std::nullopt, "%.0f%%", b1, 32),
                    mb(g.vram_used, m1), mb(g.vram_total, m2), mb(g.shared_used, m3));
        std::printf("      temp %s | power %s / limit %s | clocks %s / %s MHz | pstate %s\n",
                    opt(g.temp_c, "%.0f C", b2, 32), opt(g.power_w, "%.2f W", b3, 32),
                    opt(g.power_limit_w, "%.2f W", b4, 32),
                    g.clock_core_mhz ? std::to_string(*g.clock_core_mhz).c_str() : "-",
                    g.clock_mem_mhz ? std::to_string(*g.clock_mem_mhz).c_str() : "-",
                    g.pstate ? ("P" + std::to_string(*g.pstate)).c_str() : "-");
    }
    for (const auto& p : s.gpu_procs)
        std::printf("proc pid %u %s gpu%d %s util %.1f%% vram %s\n", p.pid, p.name.c_str(), p.gpu_index,
                    p.engine.c_str(), p.util * 100,
                    p.vram ? (std::to_string(static_cast<uint64_t>(*p.vram / mib)) + " MiB").c_str() : "-");
}

void check_snapshot(const gp::Snapshot& s) {
    REQUIRE(s.gpus.size() >= 1);
    bool seen_integrated = false;
    for (const auto& g : s.gpus) {
        CHECK(!g.name.empty());
        if (g.util) {
            CHECK(*g.util >= 0.0);
            CHECK(*g.util <= 1.0);
        }
        // Discrete GPUs come first.
        if (g.integrated) seen_integrated = true;
        else CHECK(!seen_integrated);
    }
    for (const auto& p : s.gpu_procs) {
        CHECK(p.gpu_index >= 0);
        CHECK(static_cast<std::size_t>(p.gpu_index) < s.gpus.size());
        CHECK(!p.name.empty());
        CHECK(p.util >= 0.0);
        CHECK(p.util <= 1.0);
    }
}

// Hosted CI has only the Basic Render Driver, which the collector skips: those
// tests then have nothing to check. True (with a message) when that is the case.
bool no_hardware_gpu(const gp::Snapshot& s) {
    if (!s.gpus.empty()) return false;
    MESSAGE("no hardware GPU adapter: skipped");
    return true;
}

}  // namespace

TEST_CASE("windows gpu collector smoke") {
    auto c = gp::GpuCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s, true);
    if (no_hardware_gpu(s)) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    c->sample(s, true);
    check_snapshot(s);

    // NVML metrics appear only on NVIDIA adapters (and only while the gate is open).
    for (const auto& g : s.gpus)
        if (g.vendor != gp::GpuVendor::Nvidia) {
            CHECK(!g.temp_c.has_value());
            CHECK(!g.power_w.has_value());
        }

    // Non-proc ticks keep the caller's gpu_procs untouched.
    s.gpu_procs = {{12345, "sentinel", 0, "3D", 0.5, std::nullopt}};
    c->sample(s, false);
    check_snapshot(s);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].name == "sentinel");

    if (env_set("GPULSE_PRINT_SAMPLE")) {
        c->sample(s, true);
        print_sample(s);
        using Clock = std::chrono::steady_clock;
        constexpr int kN = 20;
        auto t0 = Clock::now();
        for (int i = 0; i < kN; ++i) c->sample(s, true);
        const double with_procs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / kN;
        t0 = Clock::now();
        for (int i = 0; i < kN; ++i) c->sample(s, false);
        const double without = std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / kN;
        std::printf("sample(s, true): %.2f ms/call | sample(s, false): %.2f ms/call\n", with_procs, without);
    }
}

// Owner's laptop (RTX 3050 Laptop + Radeon 680M): DXCore marks the 680M integrated
// whatever UMA carve-out it reports, and the discrete RTX is listed first. Other
// machines lack one of the two adapters and skip.
TEST_CASE("windows gpu collector: integrated flag on RTX 3050 + Radeon 680M") {
    auto c = gp::GpuCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s, false);
    if (no_hardware_gpu(s)) return;
    const auto find = [&](const char* needle) -> int {
        for (std::size_t i = 0; i < s.gpus.size(); ++i)
            if (s.gpus[i].name.find(needle) != std::string::npos) return static_cast<int>(i);
        return -1;
    };
    const int radeon = find("680M");
    const int rtx = find("RTX 3050");
    if (radeon < 0 || rtx < 0) {
        MESSAGE("not the RTX 3050 + Radeon 680M machine: skipped");
        return;
    }
    CHECK(s.gpus[static_cast<std::size_t>(radeon)].integrated);
    CHECK(!s.gpus[static_cast<std::size_t>(rtx)].integrated);
    CHECK(rtx == 0);
    if (env_set("GPULSE_PRINT_SAMPLE"))
        for (std::size_t i = 0; i < s.gpus.size(); ++i)
            std::printf("[%zu] %s integrated=%d\n", i, s.gpus[i].name.c_str(), s.gpus[i].integrated ? 1 : 0);
}

TEST_CASE("windows gpu collector without NVML (GPULSE_NO_NVML=1)") {
    ScopedEnv env("GPULSE_NO_NVML", "1");
    CHECK(gp::Nvml::load() == nullptr);
    auto c = gp::GpuCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s, true);
    if (no_hardware_gpu(s)) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    c->sample(s, true);
    check_snapshot(s);
    for (const auto& g : s.gpus) {
        CHECK(!g.temp_c.has_value());
        CHECK(!g.power_w.has_value());
        CHECK(!g.pstate.has_value());
        // PDH fallback: discrete VRAM from GPU Adapter Memory (an idle 0 B is still shown).
        if (!g.integrated) {
            CHECK(g.vram_used.has_value());
            CHECK(g.vram_total.has_value());
        }
    }
    if (env_set("GPULSE_PRINT_SAMPLE")) {
        std::printf("-- without NVML --\n");
        print_sample(s);
    }
}

TEST_CASE("windows gpu collector: reused snapshot holds no stale GPUs") {
    auto c = gp::GpuCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s, true);
    if (no_hardware_gpu(s)) return;
    const auto n = s.gpus.size();
    c->sample(s, false);
    CHECK(s.gpus.size() == n);
}

#endif  // _WIN32
