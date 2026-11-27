# gpulse — Part 2 (Linux, macOS, CI, releases, installers, docs) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** gpulse builds and shows every panel the OS can supply without root on Linux x64 and macOS (arm64 + x64), is built and tested on all three OSes in GitHub Actions, ships tagged releases with one-line installers, and has a professional README and repo docs.

**Architecture:** Part 1 left a portable core and a `SystemCollector`/`GpuCollector` pair with Windows implementations and `nullptr` fallbacks elsewhere (`src/collect/collector.cpp`). Part 2 adds Linux and macOS implementations behind the same interfaces. All text parsing (procfs, sysfs, pci.ids, VM math) lives in portable pure functions tested on every OS; only the thin OS glue is platform-filtered. CI, packaging and installers are scripts that run locally (`--source`/`-Source` mode) before they ever touch a real release.

**Tech Stack:** C++20, CMake ≥ 3.25 presets, FTXUI v7.0.3, doctest v2.5.3; Linux procfs/sysfs + NVML (`libnvidia-ml.so.1`, runtime-loaded); macOS Mach (`host_processor_info`, `host_statistics64`), `sysctl`, IOKit + CoreFoundation; GitHub Actions; PowerShell 5.1+ and POSIX `sh` installers.

**Spec:** `docs/design.md` (§2 items 6–7, §7 Linux/macOS columns, §9, §10, §11, §12). Part 1 plan for reference: `docs/superpowers/plans/2026-11-27-gpulse-windows.md`.

## Global Constraints

- App name only from CMake `APP_NAME` (default `gpulse`, `gp::kAppName`); scripts and workflows keep it in one variable each. Version stays `0.1.0` until the release task.
- No kernel drivers, no root/admin, nothing left running after exit — on every OS.
- NVML loaded at runtime (`nvml.dll` / `libnvidia-ml.so.1`); absence is normal and silent. macOS has no NVML.
- Missing metrics are hidden, never drawn as fake zeros. CPU temperature only where the OS exposes it without root (Linux hwmon); none on macOS v1.
- Config path: Linux `$XDG_CONFIG_HOME/gpulse/gpulse.conf` (default `~/.config/gpulse/`), macOS `~/.config/gpulse/gpulse.conf` (already implemented in `src/config/paths.cpp`).
- Release assets (tag `v*`): `gpulse-windows-x64.zip`, `gpulse-linux-x64.tar.gz` (statically linked libstdc++), `gpulse-macos-universal.tar.gz`, plus `SHA256SUMS.txt`.
- Windows installer: `irm https://raw.githubusercontent.com/<owner>/gpulse/main/install.ps1 | iex` → `%LOCALAPPDATA%\Programs\gpulse`, user PATH, runs `--install-shortcut`; downloads with `Invoke-WebRequest`. Linux/macOS: `curl -fsSL https://raw.githubusercontent.com/<owner>/gpulse/main/install.sh | sh` → `~/.local/bin`; macOS installer clears the quarantine attribute. v1 is unsigned.
- `<owner>` stays a placeholder (`OWNER`) until the owner creates the GitHub repo; each script/README holds it in exactly one overridable place (`GPULSE_REPO`).
- Toolchains: MSVC (VS 2022), GCC ≥ 11 (Ubuntu 22.04 default, also the owner's WSL), Apple Clang ≥ 15. macOS deployment target 11.0 → no floating-point `std::to_chars`/`from_chars`, no `<format>`.
- Resource target unchanged: < 15 MB RSS, < 1 % of one core at 1 s, start < 200 ms. GPU-process enumeration ≤ once per 1000 ms.
- Commit messages: Conventional Commits, no AI attribution lines.
- Build/test: Windows `cmake --preset win` · `cmake --build --preset win` · `ctest --preset win`; Linux `--preset unix`; macOS `--preset macos`. Linux is verified locally in WSL: `wsl -e bash -lc "cd /mnt/c/dev/pulse && cmake --preset unix && cmake --build --preset unix && ctest --preset unix"`. macOS is verified only in CI.

## Review Focus

1. Linux machine with no GPU, no hwmon, no battery (VM, WSL, container): GPU panel shows "no GPU", no temperature, no BAT, no crash — tests in Tasks 3 and 4 with an empty `sys_root`.
2. CPU count changes between samples or `/proc/stat` lists fewer `cpuN` lines (offline/hotplug CPUs): cores resize, every value stays in [0, 1] — tests in Tasks 2 and 3.
3. Mount points with escapes (`\040`, non-ASCII) and btrfs subvolumes of one device: one disk per device, unescaped UTF-8 name — test in Task 2.
4. Laptop dGPU runtime-suspended on Linux: NVML is never touched, GPU stays listed without util/temp, so gpulse does not wake it — test in Task 4.
5. Installer re-run (upgrade), checksum mismatch, or gpulse running during install: clear error, previous install intact, never half-installed — tests in Task 11.

---

### Task 1: Three-OS build system

**Files:**
- Modify: `CMakeLists.txt`, `CMakePresets.json`, `src/collect/collector.cpp`, `tests/test_config.cpp`
- Test: build + `ctest` on Windows and in WSL

**Interfaces:**
- Produces: preset `macos` (configure/build/test; inherits `unix`, `binaryDir` `build/macos`, `CMAKE_OSX_ARCHITECTURES` `arm64;x86_64`, `CMAKE_OSX_DEPLOYMENT_TARGET` `11.0`, condition `hostSystemName == Darwin`). Source filters: on non-Linux drop `/src/collect/linux/` and `_linux\.cpp$`; on non-Apple drop `/src/collect/mac/` and `_mac\.cpp$` (alongside the existing win filter). `collector.cpp` fallbacks compile only when none of `_WIN32`, `__linux__`, `__APPLE__` is defined. Linux GCC: `target_link_options(gpulse PRIVATE -static-libstdc++ -static-libgcc)`. Apple: link `"-framework IOKit" "-framework CoreFoundation"` to `gpulse_core`.

- [ ] **Step 1:** Check the WSL toolchain: `wsl -e bash -lc "cmake --version; ninja --version; g++ --version"`. Needs CMake ≥ 3.25, Ninja, GCC ≥ 11. If missing, stop and give the owner the commands (`sudo apt install -y build-essential ninja-build git` and `sudo snap install cmake --classic` or `pip install --user cmake`); do not run sudo yourself.
- [ ] **Step 2:** Grep `src/` and `tests/` for `<format>`, `std::format`, floating `to_chars`/`from_chars`; replace any hit with the existing `snprintf`-based helpers in `src/core/format.cpp`.
- [ ] **Step 3:** Make `test_config.cpp`'s "config dir unavailable" case portable: on POSIX unset `XDG_CONFIG_HOME` and `HOME` with `unsetenv` (restore after) and expect `config_dir().empty()`.
- [ ] **Step 4:** Apply the CMake/preset changes above; move the non-Windows fallbacks in `collector.cpp` behind the new guard (Linux/macOS get real definitions in Tasks 3 and 6 — until then add temporary `create() → nullptr` stubs in `src/collect/linux/sys_linux.cpp` and `src/collect/mac/sys_mac.cpp` so every OS links).
- [ ] **Step 5:** Run the Windows and WSL build/test commands. Expected: both green; WSL `ldd build/unix/gpulse | grep libstdc++` prints nothing.
- [ ] **Step 6:** Commit `build: three-OS presets, platform source filters, static libstdc++ on Linux`.

### Task 2: Portable procfs/sysfs parsers

**Files:**
- Create: `src/collect/procfs.hpp`, `src/collect/procfs.cpp` (portable; not filtered)
- Test: `tests/test_procfs.cpp`

**Interfaces:**
- Produces (namespace `gp::procfs`, all pure, input = file text):
  - `struct CpuTimes { uint64_t busy = 0, total = 0; };` `std::vector<CpuTimes> parse_proc_stat(std::string_view)` — `[0]` = aggregate `cpu` line, then `cpuN` lines in file order; busy = user+nice+system+irq+softirq+steal, total = busy+idle+iowait (guest is already inside user).
  - `double busy_fraction(CpuTimes prev, CpuTimes cur)` — 0 when total delta ≤ 0, clamped to [0, 1].
  - `std::string parse_cpu_model(std::string_view cpuinfo)` — first `model name`, else `Model`, else `Hardware`; trimmed.
  - `struct MemInfo { uint64_t total = 0, available = 0, cached = 0, swap_total = 0, swap_free = 0; };` `MemInfo parse_meminfo(std::string_view)` — kB × 1024; cached = `Cached` + `SReclaimable`.
  - `struct MountEntry { std::string device, mount, fstype; };` `std::vector<MountEntry> parse_mounts(std::string_view)` (octal escapes like `\040` decoded); `std::vector<MountEntry> real_mounts(const std::vector<MountEntry>&)` — fstype in `ext2 ext3 ext4 xfs btrfs f2fs zfs jfs vfat exfat ntfs ntfs3 fuseblk`, mount not under `/snap/`, one entry per device (shortest mount path wins).
  - `struct DiskIo { uint64_t read_bytes = 0, write_bytes = 0; };` `std::map<std::string, DiskIo> parse_diskstats(std::string_view)` — key = device name (3rd field), sectors (6th, 10th field) × 512.
  - `struct NetDev { uint64_t rx = 0, tx = 0; };` `std::map<std::string, NetDev> parse_net_dev(std::string_view)`.
  - `std::optional<std::string> default_route_iface(std::string_view proc_net_route)` — first row with destination `00000000`.
  - `uint64_t parse_uptime(std::string_view)` — whole seconds.
  - `std::optional<std::string> pci_ids_lookup(std::string_view pci_ids, uint16_t vendor, uint16_t device)` — device line under the vendor block.

- [ ] **Step 1: Failing tests** — fixtures as raw string literals: 16-core `/proc/stat` → size 17; a second fixture with only `cpu0 cpu1 cpu3` → size 4 (Review Focus 2); `busy_fraction` with total going backwards → 0; Ryzen and Raspberry Pi `cpuinfo` → model strings; `meminfo` → cached = Cached+SReclaimable; mounts with `/media/x/My\040Disk` and `/mnt/Диск` → decoded names, two btrfs subvolumes of `/dev/nvme0n1p2` (`/` and `/home`) → one entry `/` (Review Focus 3), `tmpfs`/`proc`/`9p`/`/snap/core/1` dropped; diskstats `nvme0n1p2` read 2048 sectors → 1 048 576 bytes; net/dev `wlp2s0` rx/tx; route fixture → `wlp2s0`; uptime `"12345.67 1.0"` → 12345; pci.ids fixture `1002`/`1681` → `"Rembrandt [Radeon 680M]"`.
- [ ] **Step 2:** Run tests → FAIL (missing header).
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run tests on Windows and WSL → PASS.
- [ ] **Step 5:** Commit `feat(collect): portable procfs and sysfs parsers`.

### Task 3: Linux system collector

**Files:**
- Create: `src/collect/linux/sys_linux.cpp` (replaces the Task 1 stub)
- Modify: `src/collect/collector.hpp`, `src/ui/panel_cpu.cpp` (only if CPU temperature is not rendered yet)
- Test: `tests/test_collect_linux.cpp` (`#ifdef __linux__`)

**Interfaces:**
- Consumes: `gp::procfs::*` (Task 2), `counter_rate` (`src/collect/rate.hpp`).
- Produces: `std::unique_ptr<SystemCollector> make_linux_system_collector(std::filesystem::path proc_root = "/proc", std::filesystem::path sys_root = "/sys");` declared in `collector.hpp` under `#ifdef __linux__`; `SystemCollector::create()` calls it. `process_name(pid)` on Linux = trimmed `/proc/<pid>/comm`, fallback `pid <n>`. `trim_working_set()` stays a no-op.
- Sources: cores/total from `/proc/stat` deltas (cores vector resized to the current line count every sample); model `/proc/cpuinfo`; freq = mean of `sys/devices/system/cpu/cpu*/cpufreq/scaling_cur_freq` (kHz → GHz), hidden when none; temp = hwmon whose `name` is `k10temp`/`zenpower` (`temp1_input`), `coretemp` (label `Package id 0`, else `temp1_input`), `cpu_thermal` — m°C → °C, hidden when none; memory `meminfo` (used = total − available, swap from SwapTotal/SwapFree, commit fields empty); disks = `real_mounts` + `statvfs` (refresh every 10 s), rates from `diskstats` by the mount's device basename; net = `default_route_iface`, else highest rx+tx non-`lo` interface; IPv4 via `getifaddrs`; battery `sys/class/power_supply/BAT*/{capacity,status}` (`Charging` → charging); uptime `/proc/uptime`. The collector resets every field it owns at the start of `sample()` (same contract as Windows).
- UI: if `panel_cpu.cpp` does not already show `cpu.temp_c`, append `· 54°C` (or °F when `temp_unit == F`) after the clock in the cpu box title, as in the mockup's `drawCPU`.

- [ ] **Step 1: Failing tests** — fixture tree in a temp dir (`proc/stat`, `proc/meminfo`, `proc/uptime`, `sys/class/hwmon/hwmon0/{name,temp1_input}` = `k10temp`/`54000`) → two samples: cores size 2, `temp_c == 54`; empty `sys_root` → `temp_c`, `freq_ghz`, `battery` all empty (Review Focus 1); `/proc/stat` going from 4 to 3 cpu lines between samples → `cores.size()==3`, all in [0, 1] (Review Focus 2); real `/proc` smoke: `cores.size()==hardware_concurrency()`, `mem.total > 0`, at least one disk; `process_name(1)` non-empty.
- [ ] **Step 2:** Run in WSL → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run in WSL → PASS; Windows suite still green. Run `build/unix/gpulse` in WSL for 10 s: cpu, mem, io panels show real values; no GPU/BAT/temp shown in WSL (no fake zeros).
- [ ] **Step 5:** Commit `feat(collect): Linux CPU, memory, disk, network, battery collectors`.

### Task 4: Linux GPU collector (NVML + amdgpu sysfs)

**Files:**
- Create: `src/collect/gpu/gpu_linux.cpp`
- Modify: `src/collect/gpu/nvml.hpp/.cpp`, `src/collect/gpu/gpu_merge.hpp/.cpp`, `src/collect/gpu/gpu_win.cpp` (use `guess_integrated`)
- Test: `tests/test_gpu.cpp` (portable cases), `tests/test_gpu_linux.cpp` (`#ifdef __linux__`)

**Interfaces:**
- Produces:
  - In `gpu_merge.hpp` (portable): `bool guess_integrated(GpuVendor, uint64_t dedicated_bytes);` (moved from `gpu_win.cpp`: `dedicated < 1 GiB && vendor != Nvidia`); `GpuVendor vendor_from_pci(uint16_t vendor_id);` (0x10DE, 0x1002, 0x8086, 0x106B Apple); `bool linux_nvml_allowed(std::string_view runtime_status);` → false only for `suspended`/`suspending`; `std::string normalize_pci_bus_id(std::string_view)` → lowercase `dddd:bb:dd.f` (NVML's 8-digit domain cut to 4).
  - `Nvml` gains `struct Proc { uint32_t pid; std::optional<uint64_t> vram; double util; std::string engine; };` and `std::vector<Proc> processes(size_t device_index);` — `nvmlDeviceGetComputeRunningProcesses_v3` (engine `Compute`) + `nvmlDeviceGetGraphicsRunningProcesses_v3` (engine `3D`), util from `nvmlDeviceGetProcessUtilization` (`smUtil` %, keep the last timestamp per device); all three symbols optional (missing → empty list). `nvmlProcessInfo_t` v2 layout declared locally: `{ unsigned pid; unsigned long long usedGpuMemory; unsigned gpuInstanceId, computeInstanceId; }`.
  - `using NvmlLoader = std::function<std::unique_ptr<Nvml>()>;` and `std::unique_ptr<GpuCollector> make_linux_gpu_collector(std::filesystem::path sys_root = "/sys", NvmlLoader load_nvml = &Nvml::load);` (under `#ifdef __linux__`); `GpuCollector::create()` calls it with defaults.
- Behaviour: enumerate `sys/class/drm/card[0-9]+` (skip connector entries), read `device/vendor`, `device/device`, PCI slot from `device/uevent` (`PCI_SLOT_NAME`). Name: NVML name when matched by `normalize_pci_bus_id`; else `device/product_name`; else `pci_ids_lookup` over `/usr/share/hwdata/pci.ids` then `/usr/share/misc/pci.ids`; else `"<Vendor> GPU [vvvv:dddd]"`. NVIDIA: if `!linux_nvml_allowed(device/power/runtime_status)` → listed by name only (Review Focus 4); `Nvml::load()` deferred to the first time any NVIDIA device is allowed. AMD: `gpu_busy_percent` → util, `mem_info_vram_used/total`, `mem_info_gtt_used` → `shared_used` when integrated, `hwmon/hwmon*/temp1_input` (m°C), `power1_average` or `power1_input` (µW → W). Intel: listed by name, metrics hidden. Ordering discrete first; `gpu_procs` only from NVML and only when `include_procs`, names via `process_name`, same drop rule as Windows (util < 0.001 and VRAM < 32 MiB).

- [ ] **Step 1: Failing tests** — portable: `guess_integrated(Amd, 512 MiB)==true`, `(Nvidia, 512 MiB)==false`; `linux_nvml_allowed("suspended")==false`, `("active")==true`, `("")==true`; `normalize_pci_bus_id("00000000:01:00.0")=="0000:01:00.0"`; Linux fixture tree: AMD card (`vendor 0x1002`, `gpu_busy_percent 37`, vram 512 MiB total) → one GPU, util 0.37, `integrated`; NVIDIA card with `runtime_status suspended` → listed, `util`/`temp_c` empty, and a counting `load_nvml` passed to `make_linux_gpu_collector` was called 0 times over three samples; empty `sys_root` → `gpus.empty()` (Review Focus 1).
- [ ] **Step 2:** Run (Windows + WSL) → FAIL.
- [ ] **Step 3:** Implement; switch `gpu_win.cpp` to `guess_integrated`.
- [ ] **Step 4:** Run (Windows + WSL) → PASS; Windows smoke tests unchanged.
- [ ] **Step 5:** Commit `feat(collect): Linux GPU collector with NVML processes and amdgpu sysfs`.

### Task 5: Unicode width and invalid UTF-8 in the painter

**Files:**
- Modify: `src/core/utf8.hpp/.cpp`, `src/ui/painter.hpp/.cpp`, `src/app/app.cpp` (PainterNode)
- Test: `tests/test_widgets.cpp`

**Interfaces:**
- Produces: `int glyph_width(char32_t cp);` → 0 for combining marks (U+0300–036F, U+200D ZWJ, U+FE0F VS16), 2 for East Asian Wide/Fullwidth (U+1100–115F, U+2E80–A4CF, U+AC00–D7A3, U+F900–FAFF, U+FE30–FE4F, U+FF00–FF60, U+FFE0–FFE6, U+20000–3FFFD) and emoji (U+1F300–1F64F, U+1F900–1F9FF), else 1. `utf8_width` sums widths; `utf8_truncate` cuts by width (adds `…`, never splits a glyph). Invalid/overlong/surrogate sequences decode as U+FFFD (`"\xEF\xBF\xBD"`). `Painter::put` writes a wide glyph into cell x and marks x+1 with an empty glyph `""`; a wide glyph that would cross the right edge writes a space instead; `row_text` skips `""` cells. The FTXUI node copies `""` cells as empty characters (FTXUI's convention for the trailing half of a wide char).

- [ ] **Step 1: Failing tests** — `utf8_width("日本")==4`; `utf8_truncate("日本語.exe", 5)=="日本…"`; `utf8_glyphs("\xC0\xAF")` yields U+FFFD; a 10-col painter `put(9, 0, "日")` leaves row width 10 with a space at col 9; `put(0,0,"日x")` → `at(1,0).glyph==""`, `at(2,0).glyph=="x"`; the existing `Привет.exe` test unchanged.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run (Windows + WSL) → PASS.
- [ ] **Step 5:** Commit `fix(ui): double-width glyphs and invalid UTF-8 in the painter`.

### Task 6: macOS system collector

**Files:**
- Create: `src/collect/macstat.hpp/.cpp` (portable), `src/collect/mac/sys_mac.cpp` (replaces the Task 1 stub)
- Test: `tests/test_macstat.cpp` (portable), `tests/test_collect_mac.cpp` (`#ifdef __APPLE__`)

**Interfaces:**
- Produces (portable, namespace `gp::macstat`): `struct VmCounts { uint64_t page_size = 0, internal = 0, purgeable = 0, wired = 0, compressor = 0, external = 0; };` `MemSample mem_from_vm(uint64_t total, const VmCounts&)` — used = (internal − purgeable + wired + compressor) × page (Activity Monitor "Memory Used"), cached = (external + purgeable) × page, available = total − used; `bool mount_visible(bool local, bool dont_browse, std::string_view mount)` — local && !dont_browse && (mount == "/" || starts with `/Volumes/`).
- Sources (`sys_mac.cpp`): cores via `host_processor_info(PROCESSOR_CPU_LOAD_INFO)` deltas (`vm_deallocate` the array every call); model `sysctlbyname("machdep.cpu.brand_string")`; freq `hw.cpufrequency` when present (Intel), hidden on Apple Silicon; memory `hw.memsize` + `host_statistics64(HOST_VM_INFO64)` → `mem_from_vm`, swap `vm.swapusage`; disks `getmntinfo(MNT_NOWAIT)` filtered by `mount_visible`, name = mount point, rates from IOKit `IOBlockStorageDriver` `Statistics` (`Bytes (Read)`/`Bytes (Write)`) summed (attach to `/` only when per-mount mapping is unavailable — say which in the report); net = highest-traffic up, non-loopback interface with an IPv4 address (`getifaddrs`, `AF_LINK` `if_data` counters, `counter_rate` handles 32-bit wrap → 0); battery `IOPSCopyPowerSourcesInfo`; uptime from `kern.boottime`. No CPU temperature. `process_name` via `proc_name`.

- [ ] **Step 1: Failing tests** — portable: `mem_from_vm` with page 16384 and fixed counts → exact used/cached/available; `mount_visible(true,false,"/")`, `(true,false,"/Volumes/USB")` true, `(true,true,"/System/Volumes/VM")` false, `(false,false,"/Volumes/net")` false; `counter_rate(4294967290, 10, 1)==0` (Review: wrap). macOS smoke: two samples 500 ms apart → cores == `hardware_concurrency()`, `mem.total > 0`, at least one disk, no `temp_c`.
- [ ] **Step 2:** Run portable tests → FAIL.
- [ ] **Step 3:** Implement (macOS code compiles only in CI — keep it small and check every Mach/IOKit return code).
- [ ] **Step 4:** Portable tests PASS on Windows + WSL. The macOS code itself first compiles in CI on the owner's first push (Task 14, spec §12: "macOS … verified on the owner's first push; until then best-effort") — note any API you could not double-check in the report.
- [ ] **Step 5:** Commit `feat(collect): macOS CPU, memory, disk, network, battery collectors`.

### Task 7: macOS GPU collector (IOAccelerator)

**Files:**
- Create: `src/collect/gpu/gpu_mac.cpp`
- Modify: `src/collect/gpu/gpu_merge.hpp/.cpp`
- Test: `tests/test_gpu.cpp` (portable), `tests/test_collect_mac.cpp`

**Interfaces:**
- Produces: `GpuVendor vendor_from_name(std::string_view)` (portable: contains `Apple` → Apple, `AMD`/`Radeon` → Amd, `Intel` → Intel, `NVIDIA`/`GeForce` → Nvidia, else Other); `make_mac_gpu_collector()` (under `#ifdef __APPLE__`), used by `GpuCollector::create()`.
- Behaviour: iterate `IOServiceMatching("IOAccelerator")`; name from `IORegistryEntrySearchCFProperty(..., "model", kIORegistryIterateRecursively | kIORegistryIterateParents)` (CFString or CFData); `PerformanceStatistics` → `Device Utilization %` → util; Apple GPUs: `integrated = true`, `In use system memory` → `shared_used`, no `vram_total`; AMD on Intel Macs: `vramUsedBytes` and `VRAM,totalMB` when present. No temperature/power, no `gpu_procs` (spec §7). Discrete first.

- [ ] **Step 1: Failing tests** — `vendor_from_name("Apple M2 Pro")==Apple`, `("AMD Radeon Pro 5500M")==Amd`, `("Intel(R) UHD Graphics 630")==Intel`; macOS smoke: `gpus.size() >= 1` unless the runner has no accelerator (skip with MESSAGE like the Windows hosted-CI rule), util in [0, 1] when present, `gpu_procs.empty()`.
- [ ] **Step 2:** Run → FAIL. **Step 3:** Implement. **Step 4:** Portable PASS locally; macOS compile/test happens in Task 14's first CI run.
- [ ] **Step 5:** Commit `feat(collect): macOS GPU utilisation via IOAccelerator`.

### Task 8: CI workflow

**Files:**
- Create: `.github/workflows/ci.yml`

**Interfaces:**
- Produces: workflow `ci` on `push` and `pull_request`, jobs `windows` (`windows-2022`, presets `win`), `linux` (`ubuntu-22.04`, `sudo apt-get install -y ninja-build`, preset `unix`, then `ldd build/unix/gpulse` must not list `libstdc++`), `macos` (`macos-14`, `brew install ninja`, preset `macos`, then `lipo -archs build/macos/gpulse` must print both `x86_64` and `arm64`), `scripts` (`ubuntu-22.04`: `shellcheck install.sh tools/*.sh`; added in Tasks 10–11, the job skips missing files). Each build job: configure with `-DFETCHCONTENT_BASE_DIR=${{ github.workspace }}/.deps`, cache `.deps` keyed on `runner.os` + `hashFiles('CMakeLists.txt')`, build, `ctest --preset <p> --output-on-failure`. `env: APP_NAME: gpulse` at the top; `permissions: contents: read`.

- [ ] **Step 1:** Write the workflow.
- [ ] **Step 2:** Validate locally: `python -c` is unavailable on this machine, so parse with PowerShell `ConvertFrom-Yaml` if installed, else `wsl -e bash -lc "python3 -c 'import yaml,sys; yaml.safe_load(open(\".github/workflows/ci.yml\"))'"`. Expected: no error.
- [ ] **Step 3:** Run the Windows job's exact commands locally and the Linux job's in WSL. Expected: green.
- [ ] **Step 4:** Commit `ci: build and test on Windows, Linux and macOS`. (First real run happens on the owner's first push — Task 13.)

### Task 9: README screenshot renderer

**Files:**
- Create: `src/ui/svg.hpp`, `src/ui/svg.cpp`, `docs/screenshot.svg`
- Test: `tests/test_svg.cpp`

**Interfaces:**
- Produces: `std::string painter_to_svg(const Painter&, const Theme&, int cell_w = 9, int cell_h = 18);` — one background `<rect>` in `theme.bg`, one `<rect>` per run of equal cell bg, one `<text>` per run of equal fg/bold with `xml:space="preserve"`, `font-family="Cascadia Mono, Menlo, DejaVu Sans Mono, monospace"`, XML-escaped `& < > "`; wide-glyph `""` cells skipped.
- Generation: a doctest case that runs only when `GPULSE_RENDER_DIR` is set renders `draw_dashboard` at 120×36 with `DemoCollector` scenario `game`, 60 samples, aurora, `UiState::clock = "12:34:56"`, and writes `screenshot.svg` there; copy it to `docs/screenshot.svg`.

- [ ] **Step 1: Failing tests** — 3×1 painter with `"a&b"` → output contains `&amp;`, contains `fill="#0a0d14"` (aurora bg), starts with `<svg`, contains `width="27"`.
- [ ] **Step 2:** Run → FAIL. **Step 3:** Implement. **Step 4:** Run → PASS; generate `docs/screenshot.svg` and open it in the browser pane to check it looks like the dashboard.
- [ ] **Step 5:** Commit `docs: deterministic SVG screenshot of the dashboard`.

### Task 10: Packaging and release workflow

**Files:**
- Create: `tools/package.ps1`, `tools/package.sh`, `tools/changelog_section.sh`, `.github/workflows/release.yml`, `CHANGELOG.md`

**Interfaces:**
- Produces:
  - `tools/package.ps1 -Exe <path> -Out <dir>` → `<dir>/gpulse-windows-x64.zip` containing `gpulse.exe`, `LICENSE`, `README.md` (README may not exist until Task 12 — package whatever exists, warn on missing).
  - `tools/package.sh <asset-name> <binary> <out-dir>` → `<out-dir>/<asset-name>.tar.gz` with `gpulse`, `LICENSE`, `README.md`.
  - `tools/changelog_section.sh <version>` prints the body of `## [<version>]` from `CHANGELOG.md`; exit 1 when absent.
  - `CHANGELOG.md` (Keep a Changelog): `## [0.1.0] - unreleased` with the part 1 + part 2 feature list.
  - `release.yml` on `push: tags: ['v*']`: version guard (tag `vX.Y.Z` must equal `project(gpulse VERSION X.Y.Z` in `CMakeLists.txt`, else fail), three build jobs reusing the CI steps + packaging, upload artifacts; `release` job downloads them, writes `SHA256SUMS.txt` (`sha256sum *.zip *.tar.gz`, two-space format), `gh release create "$TAG" dist/* --title "gpulse $VERSION" --notes "$(tools/changelog_section.sh $VERSION)"`; `permissions: contents: write`.

- [ ] **Step 1:** Write the scripts; run `tools/package.ps1` on the Windows build and `tools/package.sh gpulse-linux-x64 build/unix/gpulse dist` in WSL. Expected: archives listing exactly the three files (`tar tzf`, `Expand-Archive` to temp).
- [ ] **Step 2:** `tools/changelog_section.sh 0.1.0` prints the section; `9.9.9` exits 1.
- [ ] **Step 3:** Write `release.yml`; YAML-parse it as in Task 8; `shellcheck tools/*.sh` in WSL (install with `sudo apt install shellcheck` via the owner if missing) → clean.
- [ ] **Step 4:** Commit `ci: release packaging and tag-triggered release workflow`.

### Task 11: One-line installers

**Files:**
- Create: `install.ps1`, `install.sh`
- Modify: `.github/workflows/ci.yml` (installer jobs)

**Interfaces:**
- `install.ps1`: `param([string]$Version = 'latest', [string]$Source, [string]$InstallDir = "$env:LOCALAPPDATA\Programs\gpulse", [switch]$Uninstall)`; repo slug `$Repo = if ($env:GPULSE_REPO) { $env:GPULSE_REPO } else { 'OWNER/gpulse' }`. Install: get `gpulse-windows-x64.zip` + `SHA256SUMS.txt` from `$Source` or `https://github.com/$Repo/releases/{latest/download|download/v$Version}/…` via `Invoke-WebRequest -UseBasicParsing`; verify SHA-256 (mismatch → error, nothing changed); refuse with a clear message while a `gpulse` process runs from `$InstallDir`; extract to a temp dir then replace `$InstallDir` contents; add `$InstallDir` to the user PATH if absent (case-insensitive, trailing `\` ignored); run `gpulse.exe --install-shortcut`. `-Uninstall`: `--uninstall-shortcut`, remove dir and PATH entry. Works on Windows PowerShell 5.1 and pwsh 7, also when piped to `iex` (no `$PSScriptRoot` reliance).
- `install.sh` (POSIX sh, `set -eu`): `install.sh [--version V] [--source DIR] [--prefix DIR] [--uninstall]`, prefix default `${GPULSE_INSTALL_DIR:-$HOME/.local/bin}`, `REPO=${GPULSE_REPO:-OWNER/gpulse}`. `uname -s` Linux + `uname -m` x86_64 → `gpulse-linux-x64.tar.gz`; Darwin (any arch) → `gpulse-macos-universal.tar.gz`; anything else → "not supported yet", exit 1. Download with `curl -fsSL` (fallback `wget -qO-`), verify with `sha256sum` or `shasum -a 256`, extract to `mktemp -d`, install to `<prefix>/.gpulse.tmp` then `mv` over `<prefix>/gpulse` (atomic, safe while running); macOS: `xattr -d com.apple.quarantine` (ignore failure); warn when prefix is not in PATH. `--uninstall` removes the binary.
- CI: in `windows`, `linux`, `macos` jobs after build: package to `dist`, install with `--source dist` into a temp prefix, run `gpulse --version` → `gpulse 0.1.0`, install again (upgrade), corrupt `dist/SHA256SUMS.txt` and expect a non-zero exit with the previous binary still runnable (Review Focus 5), uninstall → binary gone.

- [ ] **Step 1:** Write both scripts.
- [ ] **Step 2:** Run the CI scenario locally: Windows (pwsh and `powershell.exe`, temp `-InstallDir`, then also with gpulse running from it → refused) and WSL. Expected: every step behaves as listed; the real user PATH/shortcut are restored by `-Uninstall`.
- [ ] **Step 3:** Add the installer steps to `ci.yml`; `shellcheck install.sh` clean.
- [ ] **Step 4:** Commit `feat: one-line installers for Windows, Linux and macOS`.

### Task 12: README and repo docs

**Files:**
- Create: `README.md`, `CONTRIBUTING.md`, `docs/configuration.md`, `docs/themes.md`
- Modify: `CHANGELOG.md`

**Interfaces:**
- `README.md` sections in order: title + one-line pitch + `docs/screenshot.svg`; Features (five panels, GPU processes, adaptive layout, themes, no drivers/admin, light footprint with the measured numbers from part 1); Install (the three one-liners with `OWNER`, manual download from Releases, "planned: winget, Scoop, Homebrew tap, AUR"); Usage (CLI flags from `--help`, keybindings table `1–5 t + - ↑↓ o q Esc`); Font size (Windows `--install-shortcut --font-size N`; macOS/Linux set it in the terminal); Configuration (path per OS, link to `docs/configuration.md`); Themes (link to `docs/themes.md`); Platform support table (metric × Windows/Linux/macOS from design §7, "—" where hidden); Build from source (presets per OS); License (MIT).
- `docs/configuration.md`: every key with default and range exactly as `src/config/config.cpp` writes them (`theme interval_ms shown_panels panel_order graph_style temp_unit gpu font_size`), plus CLI overrides and the "invalid value → default + footer warning" rule.
- `docs/themes.md`: file location, every key from `src/ui/theme.cpp` (`bg fg dim faint title sel accent cache nv amd intel border_* grad_*`), 2–4 stop gradients, missing keys inherit aurora, a full example.
- `CONTRIBUTING.md`: build/test per OS, `.clang-format`, Conventional Commits without AI attribution lines, how to add a collector (pure parser + thin OS glue + fixture tests), how to regenerate `docs/screenshot.svg` and the icon.

- [ ] **Step 1:** Write the docs; every key/flag cross-checked against the source (list the checks in the report).
- [ ] **Step 2:** Open `README.md` rendered (browser pane on a local Markdown preview or GitHub after Task 13) — screenshot visible, links resolve to existing files.
- [ ] **Step 3:** Commit `docs: README, configuration and theme reference, contributing guide`.

### Task 13: Windows integrated-GPU detection (public-release hardening)

**Files:**
- Modify: `src/collect/gpu/gpu_win.cpp`, `src/collect/gpu/gpu_merge.hpp/.cpp`, `CMakeLists.txt` (no new link lib — dxcore is loaded at runtime)
- Test: `tests/test_gpu.cpp`

**Interfaces:**
- Produces: `bool resolve_integrated(std::optional<bool> dxcore_is_integrated, GpuVendor, uint64_t dedicated_bytes);` → the DXCore flag when present, else `guess_integrated`. Windows: `LoadLibraryExW(L"dxcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)` + `DXCoreCreateAdapterFactory` → for each adapter `DXCoreAdapterProperty::InstanceLuid` and `IsIntegrated`, matched to DXGI adapters by LUID; dxcore missing (pre-2004 Windows) → heuristic. Fixes the UMA-carve-out case (680M with 2–4 GB reported as discrete).

- [ ] **Step 1: Failing tests** — `resolve_integrated(true, Amd, 4 GiB)==true`, `(false, Amd, 256 MiB)==false`, `(nullopt, Amd, 256 MiB)==true`; Windows smoke on this machine: Radeon 680M `integrated`, RTX 3050 not, RTX at index 0.
- [ ] **Step 2:** Run → FAIL. **Step 3:** Implement. **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `fix(collect): detect integrated GPUs on Windows via DXCore`.

### Task 14: First publish (with the owner)

**Files:**
- Modify: `install.ps1`, `install.sh`, `README.md` (replace `OWNER`), `CHANGELOG.md` (release date)

- [ ] **Step 1:** Ask the owner for the GitHub owner name and whether the repo is public; they create the empty repo `gpulse` themselves.
- [ ] **Step 2:** Replace every `OWNER` with the real owner (one place per file + README one-liners); commit `chore: point installers and docs at the GitHub repo`.
- [ ] **Step 3:** With the owner's explicit go-ahead: add the remote, push `main`; watch the `ci` run until all jobs are green. This is the first time the macOS code (Tasks 6–7) compiles — fix compile/test failures in follow-up commits (`fix(collect): …`), one push per fix batch.
- [ ] **Step 4:** Set the `0.1.0` date in `CHANGELOG.md`, commit `chore: release 0.1.0`, and with the owner's go-ahead push tag `v0.1.0`; confirm the release has the three archives + `SHA256SUMS.txt` and notes from the changelog.
- [ ] **Step 5:** On this machine: uninstall the dev shortcut (`build\win\Release\gpulse.exe --uninstall-shortcut`), run the real Windows one-liner, open Start → gpulse, confirm it works and `%LOCALAPPDATA%\Programs\gpulse` is on PATH. In WSL: run the `install.sh` one-liner, then `gpulse --version`.
