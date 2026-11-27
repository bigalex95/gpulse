#ifdef __linux__

#include <doctest/doctest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>

#include "collect/collector.hpp"
#include "collect/gpu/nvml.hpp"
#include "core/snapshot.hpp"

namespace fs = std::filesystem;

namespace {

// Temp fake sys tree, removed on scope exit.
struct SysFixture {
    fs::path root;
    SysFixture() {
        std::random_device rd;
        root = fs::temp_directory_path() / ("gpulse_gpu_fixture_" + std::to_string(rd()));
        fs::create_directories(root);
    }
    ~SysFixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    SysFixture(const SysFixture&) = delete;
    SysFixture& operator=(const SysFixture&) = delete;

    void write(const fs::path& rel, const std::string& text) const {
        const fs::path p = root / rel;
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << text;
    }
};

constexpr uint64_t kMiB = 1024ull * 1024;

// AMD APU: 512 MiB carve-out, 37 % busy, hwmon temp + power.
void write_amd_apu(const SysFixture& f, const std::string& card = "card1") {
    const std::string d = "class/drm/" + card + "/device/";
    f.write(d + "vendor", "0x1002\n");
    f.write(d + "device", "0x1681\n");
    f.write(d + "uevent", "DRIVER=amdgpu\nPCI_CLASS=30000\nPCI_SLOT_NAME=0000:05:00.0\n");
    f.write(d + "gpu_busy_percent", "37\n");
    f.write(d + "mem_info_vram_total", std::to_string(512 * kMiB) + "\n");
    f.write(d + "mem_info_vram_used", std::to_string(100 * kMiB) + "\n");
    f.write(d + "mem_info_gtt_used", std::to_string(2048 * kMiB) + "\n");
    f.write(d + "hwmon/hwmon4/temp1_input", "45000\n");
    f.write(d + "hwmon/hwmon4/power1_input", "12500000\n");
    f.write("class/drm/" + card + "-eDP-1/status", "connected\n");  // connector: not a card
}

void write_nvidia(const SysFixture& f, const std::string& runtime_status, const std::string& card = "card0",
                  const std::string& control = "auto") {
    const std::string d = "class/drm/" + card + "/device/";
    f.write(d + "vendor", "0x10de\n");
    f.write(d + "device", "0x25a2\n");
    f.write(d + "uevent", "DRIVER=nvidia\nPCI_SLOT_NAME=0000:01:00.0\n");
    f.write(d + "power/runtime_status", runtime_status + "\n");
    f.write(d + "power/control", control + "\n");
}

// amdgpu dGPU: mem_info_vram_vendor present (discrete), runtime PM `control`.
void write_amd_dgpu(const SysFixture& f, uint64_t vram, const std::string& control,
                    const std::string& card = "card0") {
    const std::string d = "class/drm/" + card + "/device/";
    f.write(d + "vendor", "0x1002\n");
    f.write(d + "device", "0x73bf\n");
    f.write(d + "uevent", "DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n");
    f.write(d + "mem_info_vram_total", std::to_string(vram) + "\n");
    f.write(d + "mem_info_vram_vendor", "samsung\n");
    f.write(d + "power/runtime_status", "active\n");
    if (!control.empty()) f.write(d + "power/control", control + "\n");
    f.write(d + "gpu_busy_percent", "0\n");
}

// Fake NVML device with the given utilisation, valid memory.
gp::Nvml::Device fake_device(double util) {
    gp::Nvml::Device d;
    d.name = "NVIDIA GeForce RTX 3050 Laptop GPU";
    d.util = util;
    d.util_valid = true;
    d.mem_used = 100 * 1024 * 1024;
    d.mem_total = 4096ull * 1024 * 1024;
    d.mem_valid = true;
    return d;
}

}  // namespace

TEST_CASE("linux gpu collector: amdgpu sysfs metrics") {
    SysFixture f;
    write_amd_apu(f);
    f.write("class/drm/card1/device/product_name", "AMD Radeon 680M\n");
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpus.size() == 1);
    const auto& g = s.gpus[0];
    CHECK(g.name == "AMD Radeon 680M");
    CHECK(g.vendor == gp::GpuVendor::Amd);
    CHECK(g.integrated);
    REQUIRE(g.util.has_value());
    CHECK(*g.util == doctest::Approx(0.37));
    REQUIRE(g.vram_total.has_value());
    CHECK(*g.vram_total == 512 * kMiB);
    REQUIRE(g.vram_used.has_value());
    CHECK(*g.vram_used == 100 * kMiB);
    REQUIRE(g.shared_used.has_value());
    CHECK(*g.shared_used == 2048 * kMiB);
    REQUIRE(g.temp_c.has_value());
    CHECK(*g.temp_c == doctest::Approx(45.0));
    REQUIRE(g.power_w.has_value());
    CHECK(*g.power_w == doctest::Approx(12.5));
    CHECK(s.gpu_procs.empty());
}

TEST_CASE("linux gpu collector: power1_average preferred, missing files hidden") {
    SysFixture f;
    const std::string d = "class/drm/card0/device/";
    f.write(d + "vendor", "0x1002\n");
    f.write(d + "device", "0x73bf\n");
    f.write(d + "uevent", "PCI_SLOT_NAME=0000:03:00.0\n");
    f.write(d + "mem_info_vram_total", std::to_string(16384 * kMiB) + "\n");
    f.write(d + "mem_info_vram_vendor", "hynix\n");
    f.write(d + "hwmon/hwmon2/power1_average", "200000000\n");
    f.write(d + "hwmon/hwmon2/power1_input", "1000000\n");
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 1);
    const auto& g = s.gpus[0];
    CHECK(!g.integrated);
    CHECK(!g.name.empty());
    CHECK(!g.util.has_value());
    CHECK(!g.vram_used.has_value());
    CHECK(!g.shared_used.has_value());
    CHECK(!g.temp_c.has_value());
    REQUIRE(g.power_w.has_value());
    CHECK(*g.power_w == doctest::Approx(200.0));
}

TEST_CASE("linux gpu collector: suspended NVIDIA dGPU never touches NVML") {
    SysFixture f;
    write_amd_apu(f, "card1");
    write_nvidia(f, "suspended", "card0");
    int calls = 0;
    auto c = gp::make_linux_gpu_collector(f.root, [&] {
        ++calls;
        return std::unique_ptr<gp::Nvml>();
    });
    gp::Snapshot s;
    for (int i = 0; i < 3; ++i) c->sample(s, true);
    CHECK(calls == 0);
    REQUIRE(s.gpus.size() == 2);
    const auto& nv = s.gpus[0];  // discrete first
    CHECK(nv.vendor == gp::GpuVendor::Nvidia);
    CHECK(!nv.integrated);
    CHECK(!nv.name.empty());
    CHECK(!nv.util.has_value());
    CHECK(!nv.temp_c.has_value());
    CHECK(!nv.vram_used.has_value());
    CHECK(s.gpus[1].vendor == gp::GpuVendor::Amd);
    CHECK(s.gpus[1].integrated);
}

TEST_CASE("linux gpu collector: NVML loaded lazily, once, when a card is allowed") {
    SysFixture f;
    write_nvidia(f, "suspended");
    int calls = 0;
    auto c = gp::make_linux_gpu_collector(f.root, [&] {
        ++calls;
        return std::unique_ptr<gp::Nvml>();  // library absent
    });
    gp::Snapshot s;
    c->sample(s, true);
    CHECK(calls == 0);
    write_nvidia(f, "active");
    for (int i = 0; i < 3; ++i) c->sample(s, true);
    CHECK(calls == 1);
    REQUIRE(s.gpus.size() == 1);
    CHECK(!s.gpus[0].util.has_value());  // no NVML: metrics hidden, card still listed
}

TEST_CASE("linux gpu collector: idle AMD dGPU probed every 30 s, busy one every tick") {
    SysFixture f;
    const std::string d = "class/drm/card0/device/";
    write_amd_dgpu(f, 16384 * kMiB, "auto");
    double t = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root, [] { return std::unique_ptr<gp::Nvml>(); }, [&] { return t; });
    gp::Snapshot s;
    auto polled = [&] {
        c->sample(s, false);
        REQUIRE(s.gpus.size() == 1);
        CHECK(!s.gpus[0].name.empty());  // listed whether polled or not
        return s.gpus[0].util.has_value();
    };
    CHECK(polled());  // t = 0: first probe
    for (t = 1; t < 30; t += 1) CHECK(!polled());
    t = 30;
    CHECK(polled());  // next probe
    f.write(d + "gpu_busy_percent", "50\n");
    t = 31;
    CHECK(!polled());  // activity unseen until the next probe
    t = 60;
    CHECK(polled());  // probe sees 50 %: hold starts
    t = 61;
    CHECK(polled());
    f.write(d + "gpu_busy_percent", "0\n");
    t = 62;
    CHECK(polled());  // within 5 s of the last active poll (61)
    t = 65.5;
    CHECK(polled());
    t = 66;
    CHECK(!polled());  // hold over, next probe at 90
    t = 90;
    CHECK(polled());
}

TEST_CASE("linux gpu collector: AMD dGPU with runtime PM off polled every tick") {
    for (const std::string control : {"on", ""}) {  // "on" or no power/control file
        SysFixture f;
        write_amd_dgpu(f, 8192 * kMiB, control);
        double t = 0;
        auto c = gp::make_linux_gpu_collector(
            f.root, [] { return std::unique_ptr<gp::Nvml>(); }, [&] { return t; });
        gp::Snapshot s;
        for (t = 0; t < 40; t += 1) {
            c->sample(s, false);
            REQUIRE(s.gpus.size() == 1);
            CHECK(!s.gpus[0].integrated);
            CHECK(s.gpus[0].util.has_value());
        }
    }
}

TEST_CASE("linux gpu collector: amdgpu APU with a large carve-out is integrated") {
    SysFixture f;
    write_amd_apu(f, "card1");  // no mem_info_vram_vendor: the kernel hides it on APUs
    const std::string d = "class/drm/card1/device/";
    f.write(d + "mem_info_vram_total", std::to_string(2048 * kMiB) + "\n");
    f.write(d + "power/runtime_status", "active\n");
    f.write(d + "power/control", "auto\n");
    f.write(d + "gpu_busy_percent", "0\n");
    double t = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root, [] { return std::unique_ptr<gp::Nvml>(); }, [&] { return t; });
    gp::Snapshot s;
    for (t = 0; t < 10; t += 1) {  // integrated: every tick, never the 30 s dGPU probe
        c->sample(s, false);
        REQUIRE(s.gpus.size() == 1);
        const auto& g = s.gpus[0];
        CHECK(g.integrated);
        CHECK(g.util.has_value());
        REQUIRE(g.vram_total.has_value());
        CHECK(*g.vram_total == 2048 * kMiB);
        REQUIRE(g.shared_used.has_value());  // GTT read for integrated GPUs
        CHECK(*g.shared_used == 2048 * kMiB);
    }
}

TEST_CASE("linux gpu collector: amdgpu with mem_info_vram_vendor is discrete, listed first") {
    SysFixture f;
    write_amd_apu(f, "card0");                // APU on the lower card number
    write_amd_dgpu(f, 512 * kMiB, "auto", "card1");  // small VRAM, but vram_vendor says discrete
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 2);
    CHECK(!s.gpus[0].integrated);
    CHECK(!s.gpus[0].shared_used.has_value());
    CHECK(s.gpus[1].integrated);
}

TEST_CASE("linux gpu collector: NVML shut down when per-tick polling stops, re-initialised lazily") {
    SysFixture f;
    write_nvidia(f, "active");
    int loads = 0, shutdowns = 0, queries = 0;
    double util = 0.0;
    double t = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root,
        [&] {
            ++loads;
            gp::Nvml::Fake fk;
            fk.device = [&](std::string_view) {
                ++queries;
                return std::optional<gp::Nvml::Device>(fake_device(util));
            };
            fk.on_shutdown = [&] { ++shutdowns; };
            return gp::Nvml::fake(std::move(fk));
        },
        [&] { return t; });
    gp::Snapshot s;
    auto sample = [&] {
        c->sample(s, true);
        REQUIRE(s.gpus.size() == 1);
        return s.gpus[0].util.has_value();
    };

    CHECK(sample());  // t = 0: probe initialises NVML
    CHECK(loads == 1);
    CHECK(shutdowns == 0);
    CHECK(s.gpus[0].name == "NVIDIA GeForce RTX 3050 Laptop GPU");
    t = 1;
    CHECK(!sample());  // idle: probe over -> nvmlShutdown
    CHECK(shutdowns == 1);
    for (t = 2; t < 30; t += 1) CHECK(!sample());
    CHECK(loads == 1);
    CHECK(shutdowns == 1);
    CHECK(queries == 1);
    CHECK(s.gpus[0].name == "NVIDIA GeForce RTX 3050 Laptop GPU");  // name kept while released

    t = 30;
    CHECK(sample());  // next probe re-initialises
    CHECK(loads == 2);
    t = 31;
    CHECK(!sample());
    CHECK(shutdowns == 2);

    util = 0.5;  // busy: kept through the activity hold
    t = 60;
    CHECK(sample());
    CHECK(loads == 3);
    util = 0.0;
    for (t = 61; t < 65; t += 1) CHECK(sample());
    CHECK(loads == 3);
    CHECK(shutdowns == 2);
    t = 65;
    CHECK(!sample());  // 5 s after the last active poll (60): hold expired
    CHECK(shutdowns == 3);

    write_nvidia(f, "suspended");
    const int q = queries;
    for (t = 90; t < 130; t += 1) CHECK(!sample());
    CHECK(queries == q);  // no NVML call while suspended
    CHECK(loads == 3);
    CHECK(shutdowns == 3);
}

TEST_CASE("linux gpu collector: NVML kept for an NVIDIA card with runtime PM off") {
    SysFixture f;
    write_nvidia(f, "active", "card0", "on");
    int loads = 0, shutdowns = 0;
    double t = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root,
        [&] {
            ++loads;
            gp::Nvml::Fake fk;
            fk.device = [](std::string_view) { return std::optional<gp::Nvml::Device>(fake_device(0.0)); };
            fk.on_shutdown = [&] { ++shutdowns; };
            return gp::Nvml::fake(std::move(fk));
        },
        [&] { return t; });
    gp::Snapshot s;
    for (t = 0; t < 40; t += 1) {
        c->sample(s, false);
        REQUIRE(s.gpus.size() == 1);
        CHECK(s.gpus[0].util.has_value());
    }
    CHECK(loads == 1);
    CHECK(shutdowns == 0);
    c.reset();
    CHECK(shutdowns == 1);
}

TEST_CASE("linux gpu collector: integrated GPU polled every tick") {
    SysFixture f;
    write_amd_apu(f);
    double t = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root, [] { return std::unique_ptr<gp::Nvml>(); }, [&] { return t; });
    f.write("class/drm/card1/device/gpu_busy_percent", "0\n");
    gp::Snapshot s;
    for (t = 0; t < 10; t += 1) {
        c->sample(s, false);
        REQUIRE(s.gpus.size() == 1);
        CHECK(s.gpus[0].util.has_value());
    }
}

TEST_CASE("linux gpu collector: unknown device falls back to vendor label") {
    SysFixture f;
    const std::string d = "class/drm/card0/device/";
    f.write(d + "vendor", "0x8086\n");
    f.write(d + "device", "0xfffe\n");
    f.write(d + "uevent", "PCI_SLOT_NAME=0000:00:02.0\n");
    f.write("class/drm/card9/status", "x\n");  // no device/vendor: not a PCI GPU, skipped
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpus.size() == 1);
    CHECK(s.gpus[0].name == "Intel GPU [8086:fffe]");
    CHECK(s.gpus[0].vendor == gp::GpuVendor::Intel);
    CHECK(s.gpus[0].integrated);
    CHECK(!s.gpus[0].util.has_value());
}

TEST_CASE("linux gpu collector: empty sys_root lists no GPU and clears stale data") {
    SysFixture f;
    int calls = 0;
    auto c = gp::make_linux_gpu_collector(f.root, [&] {
        ++calls;
        return std::unique_ptr<gp::Nvml>();
    });
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    s.gpus.push_back({});
    s.gpu_procs.push_back({});
    c->sample(s, false);
    CHECK(s.gpus.empty());
    CHECK(s.gpu_procs.size() == 1);  // non-proc tick leaves gpu_procs untouched
    c->sample(s, true);
    CHECK(s.gpu_procs.empty());
    CHECK(calls == 0);

    auto missing = gp::make_linux_gpu_collector("/nonexistent/gpulse/sys", [] { return std::unique_ptr<gp::Nvml>(); });
    CHECK_NOTHROW(missing->sample(s, true));
    CHECK(s.gpus.empty());
}

TEST_CASE("linux gpu collector: real system smoke") {
    auto c = gp::GpuCollector::create();
    REQUIRE(c != nullptr);
    gp::Snapshot s;
    CHECK_NOTHROW(c->sample(s, true));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK_NOTHROW(c->sample(s, true));
    for (const auto& g : s.gpus) {
        CHECK(!g.name.empty());
        if (g.util) {
            CHECK(*g.util >= 0.0);
            CHECK(*g.util <= 1.0);
        }
    }
    for (const auto& p : s.gpu_procs) {
        CHECK(p.gpu_index >= 0);
        CHECK(static_cast<std::size_t>(p.gpu_index) < s.gpus.size());
        CHECK(p.util >= 0.0);
        CHECK(p.util <= 1.0);
    }
    if (std::getenv("GPULSE_PRINT_SAMPLE")) {
        for (const auto& g : s.gpus)
            std::printf("gpu: %s | vendor %d | integrated %d | util %s\n", g.name.c_str(),
                        static_cast<int>(g.vendor), g.integrated ? 1 : 0,
                        g.util ? std::to_string(*g.util).c_str() : "-");
        if (s.gpus.empty()) std::printf("gpu: none\n");
    }
}

#endif  // __linux__
