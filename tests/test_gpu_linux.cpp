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

// bus/pci/devices/<id>/driver -> .../drivers/<driver> (a symlink, as in sysfs); none when empty.
void set_pci_driver(const SysFixture& f, const std::string& id, const std::string& driver) {
    if (driver.empty()) return;
    fs::create_directory_symlink("../../../bus/pci/drivers/" + driver, f.root / "bus/pci/devices" / id / "driver");
}

// NVIDIA dGPU visible only under bus/pci/devices (nvidia-drm not loaded): no DRM node.
void write_pci_nvidia(const SysFixture& f, const std::string& runtime_status, const std::string& id = "0000:01:00.0",
                      const std::string& cls = "0x030200", const std::string& driver = "nvidia") {
    const std::string d = "bus/pci/devices/" + id + "/";
    f.write(d + "class", cls + "\n");
    f.write(d + "vendor", "0x10de\n");
    f.write(d + "device", "0x25a2\n");
    f.write(d + "power/runtime_status", runtime_status + "\n");
    f.write(d + "power/control", "auto\n");
    set_pci_driver(f, id, driver);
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
    int tick = 0;
    auto polled = [&] {
        // Held metrics are reported between probes, so a poll is told apart by a
        // value written fresh before each tick.
        const uint64_t used = (1000 + static_cast<uint64_t>(++tick)) * kMiB;
        f.write(d + "mem_info_vram_used", std::to_string(used) + "\n");
        c->sample(s, false);
        REQUIRE(s.gpus.size() == 1);
        CHECK(!s.gpus[0].name.empty());  // listed whether polled or not
        return s.gpus[0].vram_used == used;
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
    auto sample = [&] {  // true when this tick queried NVML
        const int before = queries;
        c->sample(s, true);
        REQUIRE(s.gpus.size() == 1);
        return queries > before;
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

TEST_CASE("linux gpu collector: NVIDIA dGPU without a DRM node is enumerated from bus/pci") {
    SysFixture f;
    write_amd_apu(f, "card1");
    write_pci_nvidia(f, "active");
    f.write("bus/pci/devices/0000:00:1f.3/class", "0x040300\n");  // audio: not a display device
    f.write("bus/pci/devices/0000:00:1f.3/vendor", "0x8086\n");
    f.write("bus/pci/devices/0000:05:00.0/class", "0x030000\n");  // the APU, also under DRM
    f.write("bus/pci/devices/0000:05:00.0/vendor", "0x1002\n");
    f.write("bus/pci/devices/0000:05:00.0/device", "0x1681\n");
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 2);  // APU deduped by bus id, audio skipped
    CHECK(s.gpus[0].vendor == gp::GpuVendor::Nvidia);  // discrete first
    CHECK(!s.gpus[0].integrated);
    CHECK(!s.gpus[0].name.empty());
    CHECK(s.gpus[1].vendor == gp::GpuVendor::Amd);
    CHECK(s.gpus[1].integrated);
    REQUIRE(s.gpus[1].util.has_value());  // the DRM entry won: sysfs metrics read
    CHECK(*s.gpus[1].util == doctest::Approx(0.37));
}

TEST_CASE("linux gpu collector: NVIDIA card in both DRM and bus/pci is listed once, NVML served") {
    SysFixture f;
    write_nvidia(f, "active", "card0", "on");
    write_pci_nvidia(f, "active", "0000:01:00.0", "0x030000");
    f.write("bus/pci/devices/0000:01:00.0/power/control", "on\n");
    auto c = gp::make_linux_gpu_collector(f.root, [] {
        gp::Nvml::Fake fk;
        fk.device = [](std::string_view id) {
            CHECK(id == "0000:01:00.0");
            return std::optional<gp::Nvml::Device>(fake_device(0.2));
        };
        return gp::Nvml::fake(std::move(fk));
    });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 1);
    CHECK(s.gpus[0].util.has_value());
}

TEST_CASE("linux gpu collector: virtio-gpu under a PCI device is not listed twice") {
    SysFixture f;
    // /sys/devices/.../0000:00:02.0/virtio0 is the DRM device; the PCI scan sees 0000:00:02.0.
    const std::string pci = "devices/pci0000:00/0000:00:02.0/";
    f.write(pci + "class", "0x030000\n");
    f.write(pci + "vendor", "0x1af4\n");
    f.write(pci + "device", "0x1050\n");
    f.write(pci + "virtio0/vendor", "0x1af4\n");
    f.write(pci + "virtio0/device", "0x0010\n");
    f.write(pci + "virtio0/uevent", "DRIVER=virtio_gpu\n");  // no PCI_SLOT_NAME
    fs::create_directories(f.root / "class/drm/card0");
    fs::create_directory_symlink(f.root / pci / "virtio0", f.root / "class/drm/card0/device");
    fs::create_directories(f.root / "bus/pci/devices");
    fs::create_directory_symlink(f.root / pci, f.root / "bus/pci/devices/0000:00:02.0");
    set_pci_driver(f, "0000:00:02.0", "virtio-pci");
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    gp::Snapshot s;
    c->sample(s, false);
    CHECK(s.gpus.size() == 1);
}

TEST_CASE("linux gpu collector: PCI-only devices need a real driver, vfio-pci and pci-stub are skipped") {
    SysFixture f;
    write_pci_nvidia(f, "active", "0000:01:00.0", "0x030200", "nvidia");
    write_pci_nvidia(f, "active", "0000:02:00.0", "0x030200", "vfio-pci");
    write_pci_nvidia(f, "active", "0000:03:00.0", "0x030000", "pci-stub");
    write_pci_nvidia(f, "active", "0000:04:00.0", "0x030000", "");  // no driver bound
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });
    gp::Snapshot s;
    c->sample(s, false);
    CHECK(s.gpus.size() == 1);  // only the nvidia-bound one
}

TEST_CASE("linux gpu collector: PCI-only NVIDIA card is polled through NVML by bus id") {
    SysFixture f;
    write_pci_nvidia(f, "active");
    std::string seen;
    auto c = gp::make_linux_gpu_collector(f.root, [&] {
        gp::Nvml::Fake fk;
        fk.device = [&](std::string_view id) {
            seen = std::string(id);
            return std::optional<gp::Nvml::Device>(fake_device(0.5));
        };
        return gp::Nvml::fake(std::move(fk));
    });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 1);
    CHECK(seen == "0000:01:00.0");
    REQUIRE(s.gpus[0].util.has_value());
    CHECK(*s.gpus[0].util == doctest::Approx(0.5));
    CHECK(s.gpus[0].name == "NVIDIA GeForce RTX 3050 Laptop GPU");
}

TEST_CASE("linux gpu collector: last metrics are held between probes, name stays") {
    SysFixture f;
    write_nvidia(f, "active");
    double util = 0.0, t = 0;
    int queries = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root,
        [&] {
            gp::Nvml::Fake fk;
            fk.device = [&](std::string_view) {
                ++queries;
                auto d = fake_device(util);
                d.temp_c = 41.0;
                d.power_w = 9.5;
                return std::optional<gp::Nvml::Device>(d);
            };
            return gp::Nvml::fake(std::move(fk));
        },
        [&] { return t; });
    gp::Snapshot s;
    c->sample(s, false);  // t = 0: probe
    REQUIRE(s.gpus.size() == 1);
    CHECK(queries == 1);
    util = 0.0;
    for (t = 1; t < 30; t += 1) {
        c->sample(s, false);
        REQUIRE(s.gpus.size() == 1);
        const auto& g = s.gpus[0];
        CHECK(!g.asleep);
        CHECK(g.name == "NVIDIA GeForce RTX 3050 Laptop GPU");
        REQUIRE(g.util.has_value());
        CHECK(*g.util == doctest::Approx(0.0));
        REQUIRE(g.temp_c.has_value());
        CHECK(*g.temp_c == doctest::Approx(41.0));
        REQUIRE(g.power_w.has_value());
        REQUIRE(g.vram_total.has_value());
    }
    CHECK(queries == 1);  // nothing queried between probes
}

TEST_CASE("linux gpu collector: suspended card is asleep, cache cleared, never queried") {
    SysFixture f;
    write_nvidia(f, "active");
    double t = 0;
    int queries = 0;
    auto c = gp::make_linux_gpu_collector(
        f.root,
        [&] {
            gp::Nvml::Fake fk;
            fk.device = [&](std::string_view) {
                ++queries;
                return std::optional<gp::Nvml::Device>(fake_device(0.0));
            };
            return gp::Nvml::fake(std::move(fk));
        },
        [&] { return t; });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 1);
    CHECK(!s.gpus[0].asleep);
    CHECK(s.gpus[0].util.has_value());

    write_nvidia(f, "suspended");
    t = 1;
    c->sample(s, false);
    CHECK(s.gpus[0].asleep);
    CHECK(!s.gpus[0].util.has_value());
    CHECK(!s.gpus[0].name.empty());
    CHECK(queries == 1);

    write_nvidia(f, "active");  // woken by someone else 2 s after our probe: not probed, 30 s rule applies
    t = 2;
    c->sample(s, false);
    CHECK(!s.gpus[0].asleep);
    CHECK(!s.gpus[0].util.has_value());
    CHECK(queries == 1);
    t = 29;
    c->sample(s, false);
    CHECK(queries == 1);
    t = 30;  // regular 30 s probe
    c->sample(s, false);
    CHECK(s.gpus[0].util.has_value());
    CHECK(queries == 2);

    write_nvidia(f, "suspended");
    t = 31;
    c->sample(s, false);
    CHECK(s.gpus[0].asleep);
    write_nvidia(f, "active");  // woken >= 5 s after the last probe (t = 30): probed at once
    t = 36;
    c->sample(s, false);
    CHECK(!s.gpus[0].asleep);
    CHECK(s.gpus[0].util.has_value());
    CHECK(queries == 3);
    t = 37;  // idle, between probes: the fresh probe is held
    c->sample(s, false);
    CHECK(s.gpus[0].util.has_value());
    CHECK(queries == 3);
    write_nvidia(f, "suspending");
    t = 38;
    c->sample(s, false);
    CHECK(s.gpus[0].asleep);
}

TEST_CASE("linux gpu collector: hwmon temperature and power for a card NVML does not serve") {
    SysFixture f;
    write_pci_nvidia(f, "active");
    const std::string d = "bus/pci/devices/0000:01:00.0/";
    f.write(d + "hwmon/hwmon3/temp1_input", "52000\n");
    f.write(d + "hwmon/hwmon3/power1_average", "18000000\n");
    auto c = gp::make_linux_gpu_collector(f.root, [] { return std::unique_ptr<gp::Nvml>(); });  // no NVML
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 1);
    const auto& g = s.gpus[0];
    CHECK(g.vendor == gp::GpuVendor::Nvidia);
    REQUIRE(g.temp_c.has_value());
    CHECK(*g.temp_c == doctest::Approx(52.0));
    REQUIRE(g.power_w.has_value());
    CHECK(*g.power_w == doctest::Approx(18.0));
    CHECK(!g.util.has_value());
}

TEST_CASE("linux gpu collector: hwmon of a card NVML serves is ignored") {
    SysFixture f;
    write_pci_nvidia(f, "active");
    const std::string d = "bus/pci/devices/0000:01:00.0/";
    f.write(d + "hwmon/hwmon3/temp1_input", "99000\n");
    auto c = gp::make_linux_gpu_collector(f.root, [] {
        gp::Nvml::Fake fk;
        fk.device = [](std::string_view) {
            auto dev = fake_device(0.1);
            dev.temp_c = 40.0;
            return std::optional<gp::Nvml::Device>(dev);
        };
        return gp::Nvml::fake(std::move(fk));
    });
    gp::Snapshot s;
    c->sample(s, false);
    REQUIRE(s.gpus.size() == 1);
    REQUIRE(s.gpus[0].temp_c.has_value());
    CHECK(*s.gpus[0].temp_c == doctest::Approx(40.0));
}

// ---- DRM fdinfo processes (AMD / Intel) ----

namespace {

// sys_root/class/drm/<node>/device with the PCI slot, as the kernel exposes each DRM node.
void write_drm_node(const SysFixture& f, const std::string& node, const std::string& slot) {
    f.write("class/drm/" + node + "/device/uevent", "PCI_SLOT_NAME=" + slot + "\n");
}

void write_intel(const SysFixture& f, const std::string& card = "card0") {
    const std::string d = "class/drm/" + card + "/device/";
    f.write(d + "vendor", "0x8086\n");
    f.write(d + "device", "0x46a6\n");
    f.write(d + "uevent", "DRIVER=i915\nPCI_SLOT_NAME=0000:00:02.0\n");
}

std::string fdinfo_text(const std::string& pdev, int client, const std::string& lines) {
    return "pos:\t0\nflags:\t02100002\ndrm-driver:\tx\ndrm-client-id:\t" + std::to_string(client) +
           "\ndrm-pdev:\t" + pdev + "\n" + lines;
}

std::string gfx_ns(uint64_t ns, uint64_t vram_kib = 0) {
    return "drm-memory-vram:\t" + std::to_string(vram_kib) + " KiB\ndrm-engine-gfx:\t" + std::to_string(ns) + " ns\n";
}

// proc/<pid>/fd/<fd> -> target (dangling is fine) and proc/<pid>/fdinfo/<fd>.
void add_fd(const SysFixture& f, int pid, int fd, const std::string& target, const std::string& info) {
    const fs::path p = f.root / "proc" / std::to_string(pid);
    fs::create_directories(p / "fd");
    fs::create_symlink(target, p / "fd" / std::to_string(fd));
    f.write(fs::path("proc") / std::to_string(pid) / "fdinfo" / std::to_string(fd), info);
}

void set_comm(const SysFixture& f, int pid, const std::string& name) {
    f.write(fs::path("proc") / std::to_string(pid) / "comm", name + "\n");
}

std::unique_ptr<gp::GpuCollector> fdinfo_collector(const SysFixture& f, double& t) {
    return gp::make_linux_gpu_collector(
        f.root, [] { return std::unique_ptr<gp::Nvml>(); }, [&t] { return t; }, f.root / "proc");
}

const gp::GpuProc* find_proc(const gp::Snapshot& s, uint32_t pid) {
    for (const auto& p : s.gpu_procs)
        if (p.pid == pid) return &p;
    return nullptr;
}

}  // namespace

TEST_CASE("linux gpu collector: AMD iGPU fdinfo client listed with index, memory and util") {
    SysFixture f;
    write_nvidia(f, "active", "card0", "on");  // index 0: the AMD iGPU is index 1
    write_amd_apu(f, "card1");
    write_drm_node(f, "renderD128", "0000:05:00.0");
    write_drm_node(f, "card1", "0000:05:00.0");
    set_comm(f, 100, "gamerun");
    add_fd(f, 100, 3, "/dev/dri/renderD128", fdinfo_text("0000:05:00.0", 48, gfx_ns(1000000000ull, 100 * 1024) +
                                                                                "drm-memory-gtt:\t8192 KiB\n"));
    double t = 10;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpus.size() == 2);
    REQUIRE(s.gpu_procs.size() == 1);
    const auto& p = s.gpu_procs[0];
    CHECK(p.pid == 100);
    CHECK(p.name == "gamerun");
    CHECK(p.gpu_index == 1);
    CHECK(p.engine == "3D");
    CHECK(p.util == doctest::Approx(0.0));  // first reading: no delta yet
    REQUIRE(p.vram.has_value());
    CHECK(*p.vram == 108 * kMiB);

    t = 12;  // 1 s of gfx time in 2 s
    f.write("proc/100/fdinfo/3", fdinfo_text("0000:05:00.0", 48, gfx_ns(2000000000ull, 100 * 1024)));
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].util == doctest::Approx(0.5));
    CHECK(*s.gpu_procs[0].vram == 100 * kMiB);

    t = 13;  // counter went backwards: 0
    f.write("proc/100/fdinfo/3", fdinfo_text("0000:05:00.0", 48, gfx_ns(500, 100 * 1024)));
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].util == doctest::Approx(0.0));

    t = 14;  // more than the wall time (bad counters): clamped to 1
    f.write("proc/100/fdinfo/3", fdinfo_text("0000:05:00.0", 48, gfx_ns(500 + 5000000000ull, 100 * 1024)));
    c->sample(s, true);
    CHECK(s.gpu_procs[0].util == doctest::Approx(1.0));
}

TEST_CASE("linux gpu collector: shared client counted once, first pid owns it") {
    SysFixture f;
    write_amd_apu(f, "card0");
    write_drm_node(f, "renderD128", "0000:05:00.0");
    write_drm_node(f, "card0", "0000:05:00.0");
    const auto info = fdinfo_text("0000:05:00.0", 5, gfx_ns(1, 64 * 1024));
    add_fd(f, 300, 7, "/dev/dri/renderD128", info);
    add_fd(f, 300, 8, "/dev/dri/card0", info);  // same client, second fd
    add_fd(f, 200, 4, "/dev/dri/renderD128", info);  // same client, other pid (inherited fd)
    // A different client of pid 300 adds up to the same process.
    add_fd(f, 300, 9, "/dev/dri/renderD128", fdinfo_text("0000:05:00.0", 6, gfx_ns(1, 64 * 1024)));
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 2);
    const auto* p200 = find_proc(s, 200);  // lowest pid owns client 5
    const auto* p300 = find_proc(s, 300);
    REQUIRE(p200);
    REQUIRE(p300);
    CHECK(*p200->vram == 64 * kMiB);
    CHECK(*p300->vram == 64 * kMiB);  // client 6 only
    CHECK(p300->name == "pid 300");   // no comm file
}

TEST_CASE("linux gpu collector: fds to non-DRM targets are not read, unreadable fd dir falls back to fdinfo") {
    SysFixture f;
    write_amd_apu(f, "card0");
    write_drm_node(f, "renderD128", "0000:05:00.0");
    const auto big = fdinfo_text("0000:05:00.0", 1, gfx_ns(1, 512 * 1024));
    add_fd(f, 10, 3, "/home/user/file.txt", big);   // valid-looking fdinfo behind a non-DRM fd
    add_fd(f, 11, 3, "/dev/dri/renderD999", big);   // DRM node unknown to any card
    add_fd(f, 12, 3, "socket:[1234]", big);
    // pid 13: fd dir not listable, fdinfo is (another user's process).
    f.write("proc/13/fdinfo/5", fdinfo_text("0000:05:00.0", 2, gfx_ns(1, 256 * 1024)));
    f.write("proc/13/fdinfo/6", "pos: 0\nflags: 0\n");  // not a DRM fd
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].pid == 13);
    CHECK(*s.gpu_procs[0].vram == 256 * kMiB);
}

TEST_CASE("linux gpu collector: suspended AMD dGPU clients are not listed, awake iGPU still is") {
    SysFixture f;
    write_amd_dgpu(f, 8192 * kMiB, "auto", "card0");
    f.write("class/drm/card0/device/power/runtime_status", "suspended\n");
    write_amd_apu(f, "card1");
    write_drm_node(f, "renderD128", "0000:03:00.0");  // dGPU
    write_drm_node(f, "renderD129", "0000:05:00.0");  // iGPU
    add_fd(f, 20, 3, "/dev/dri/renderD128", fdinfo_text("0000:03:00.0", 1, gfx_ns(1, 512 * 1024)));
    f.write("proc/21/fdinfo/3", fdinfo_text("0000:03:00.0", 2, gfx_ns(1, 512 * 1024)));  // no fd dir
    add_fd(f, 22, 3, "/dev/dri/renderD129", fdinfo_text("0000:05:00.0", 3, gfx_ns(1, 128 * 1024)));
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpus.size() == 2);
    CHECK(s.gpus[0].asleep);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].pid == 22);
    CHECK(s.gpu_procs[0].gpu_index == 1);
}

TEST_CASE("linux gpu collector: no eligible card means no /proc reads") {
    SysFixture f;
    write_amd_dgpu(f, 8192 * kMiB, "auto", "card0");
    f.write("class/drm/card0/device/power/runtime_status", "suspended\n");
    write_drm_node(f, "renderD128", "0000:03:00.0");
    add_fd(f, 20, 3, "/dev/dri/renderD128", fdinfo_text("0000:03:00.0", 1, gfx_ns(1, 512 * 1024)));
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    CHECK(s.gpu_procs.empty());
    // The card wakes: its client shows on the next include_procs tick.
    f.write("class/drm/card0/device/power/runtime_status", "active\n");
    t = 2;
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].pid == 20);
}

TEST_CASE("linux gpu collector: NVIDIA clients in fdinfo are ignored (NVML only)") {
    SysFixture f;
    write_nvidia(f, "active", "card0", "on");
    write_amd_apu(f, "card1");
    write_drm_node(f, "renderD128", "0000:01:00.0");
    write_drm_node(f, "renderD129", "0000:05:00.0");
    add_fd(f, 30, 3, "/dev/dri/renderD128", fdinfo_text("0000:01:00.0", 1, gfx_ns(1, 512 * 1024)));
    f.write("proc/31/fdinfo/3", fdinfo_text("0000:01:00.0", 2, gfx_ns(1, 512 * 1024)));
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    CHECK(s.gpu_procs.empty());
}

TEST_CASE("linux gpu collector: i915 engine capacity divides utilisation") {
    SysFixture f;
    write_intel(f);
    write_drm_node(f, "renderD128", "0000:00:02.0");
    const auto text = [](uint64_t render, uint64_t video) {
        return fdinfo_text("0000:00:02.0", 9,
                           "drm-engine-render:\t" + std::to_string(render) + " ns\ndrm-engine-video:\t" +
                               std::to_string(video) + " ns\ndrm-engine-capacity-video:\t2\n"
                               "drm-total-system:\t64 MiB\n");
    };
    add_fd(f, 40, 3, "/dev/dri/renderD128", text(0, 0));
    double t = 5;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].gpu_index == 0);
    CHECK(s.gpu_procs[0].engine == "3D");  // idle: gfx-like engine preferred
    t = 6;
    f.write("proc/40/fdinfo/3", text(250000000ull, 1000000000ull));  // render 0.25, video 2 slots: 0.5
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].util == doctest::Approx(0.5));
    CHECK(s.gpu_procs[0].engine == "Video");
}

TEST_CASE("linux gpu collector: xe cycles give utilisation from cycle deltas") {
    SysFixture f;
    write_intel(f);
    write_drm_node(f, "renderD128", "0000:00:02.0");
    const auto text = [](uint64_t cy, uint64_t total) {
        return fdinfo_text("0000:00:02.0", 4,
                           "drm-cycles-rcs:\t" + std::to_string(cy) + "\ndrm-total-cycles-rcs:\t" +
                               std::to_string(total) + "\ndrm-resident-vram0:\t48 MiB\n");
    };
    add_fd(f, 50, 3, "/dev/dri/renderD128", text(1000, 4000));
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    t = 2;
    f.write("proc/50/fdinfo/3", text(1250, 5000));
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].util == doctest::Approx(0.25));
    CHECK(s.gpu_procs[0].engine == "3D");
    CHECK(*s.gpu_procs[0].vram == 48 * kMiB);
}

TEST_CASE("linux gpu collector: small idle clients are filtered like NVML processes") {
    SysFixture f;
    write_amd_apu(f, "card0");
    write_drm_node(f, "renderD128", "0000:05:00.0");
    add_fd(f, 60, 3, "/dev/dri/renderD128", fdinfo_text("0000:05:00.0", 1, gfx_ns(1, 1024)));  // 1 MiB, idle
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    CHECK(s.gpu_procs.empty());
}

TEST_CASE("linux gpu collector: include_procs=false leaves gpu_procs alone") {
    SysFixture f;
    write_amd_apu(f, "card0");
    write_drm_node(f, "renderD128", "0000:05:00.0");
    add_fd(f, 70, 3, "/dev/dri/renderD128", fdinfo_text("0000:05:00.0", 1, gfx_ns(1, 256 * 1024)));
    double t = 1;
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    c->sample(s, true);
    REQUIRE(s.gpu_procs.size() == 1);
    f.write("proc/70/fdinfo/3", fdinfo_text("0000:05:00.0", 1, gfx_ns(1, 1024)));  // would now be filtered
    c->sample(s, false);
    REQUIRE(s.gpu_procs.size() == 1);
    CHECK(s.gpu_procs[0].pid == 70);
    CHECK(*s.gpu_procs[0].vram == 256 * kMiB);
    c->sample(s, true);  // a procs tick replaces it
    CHECK(s.gpu_procs.empty());
}

TEST_CASE("linux gpu collector: missing proc root and unreadable entries never fail") {
    SysFixture f;
    write_amd_apu(f, "card0");
    write_drm_node(f, "renderD128", "0000:05:00.0");
    double t = 1;
    {
        auto c = fdinfo_collector(f, t);  // no proc dir at all
        gp::Snapshot s;
        CHECK_NOTHROW(c->sample(s, true));
        CHECK(s.gpu_procs.empty());
        CHECK(s.gpus.size() == 1);
    }
    f.write("proc/12abc/fdinfo/3", fdinfo_text("0000:05:00.0", 1, gfx_ns(1, 256 * 1024)));  // not a pid
    f.write("proc/77", "not a directory\n");
    fs::create_directories(f.root / "proc/78/fd");  // empty fd dir
    add_fd(f, 79, 3, "/dev/dri/renderD128", "garbage without keys\n");
    add_fd(f, 80, 3, "/dev/dri/renderD128", "");  // empty fdinfo
    add_fd(f, 82, 3, "/dev/dri/renderD128", fdinfo_text("0000:09:00.0", 1, gfx_ns(1, 256 * 1024)));  // unknown pdev
    auto c = fdinfo_collector(f, t);
    gp::Snapshot s;
    CHECK_NOTHROW(c->sample(s, true));
    CHECK(s.gpu_procs.empty());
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
