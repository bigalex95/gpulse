# gpulse — design

Status: approved (mockup accepted 2026-11-27). Name: **gpulse** (GPU + pulse; plain "pulse" collides with PulseAudio's `~/.config/pulse/` on Linux).

## 1. Intent

A lightweight terminal system monitor in the spirit of btop, plus first-class GPU
monitoring. The owner moved from Linux to Windows, finds Task Manager hard to read,
and tried the alternatives:

- **btop4win** shows CPU/memory/disk/net, but GPU and temperatures need its LHM build,
  which loads the WinRing0 kernel driver. Microsoft Defender quarantines it
  (`VulnerableDriver:WinNT/Winring0`), so GPU never shows.
- **btop4win + nvitop split in Windows Terminal** works but is clumsy: both tools have
  fixed minimum sizes ("Terminal size too small"), the default font is too large, and
  nvitop's process list gets cut off.

What they want: open it with one click (taskbar), glance at CPU / GPU / memory load and
which processes are using the GPU, close it. Nothing may keep running in the
background — the machine is often fully loaded already.

Later the project goes public on the owner's GitHub and is tested on macOS and Linux,
so it must look and behave like a professional open-source tool: good docs, CI,
releases, one-line install.

## 2. Goals

1. **One native binary**, C++20 + [FTXUI](https://github.com/ArthurSonzogni/FTXUI).
   Budget while running at the default 1 s interval: < 15 MB RSS, < 1 % of one core.
   Starts in < 200 ms.
2. **Panels** exactly as in `design/gpulse-mockup.html` (the reference for look and
   layout):
   - `¹cpu` — total meter, braille history graph, per-thread strips (sparkline + %),
     CPU model and current clock in the title.
   - `²gpu` — for the primary (discrete) GPU: utilisation, VRAM, temperature, power
     gauges; mirrored graph (util up, VRAM down); P-state and clocks in the bottom
     border; a footer line for each secondary GPU (e.g. iGPU utilisation + shared memory).
   - `³mem` — stacked used/cache/free bar, then used, avail, cache, commit, swap, then
     a memory-usage graph if space remains.
   - `⁴io` — disks (usage + read/write rate), network (down/up rates, mirrored graph or
     sparklines), interface name + IP in the title.
   - `⁵gpu processes` — PID, name, GPU (which adapter), engine, usage bar, GPU %,
     VRAM; sorted by GPU % desc; selectable row.
   - Header: gpulse dot, name, clock (centre), uptime, battery, refresh interval.
     Footer: key hints and hidden panels.
3. **Adaptive layout — never refuses to draw.** Two columns at ≥ 110 cols, one
   column below that; every panel degrades gracefully (fewer rows → shorter graphs →
   compact one-line forms). The layout rules in the mockup's `layout()` and panel
   functions are the spec.
4. **Settings**, persisted, editable in-app and in a config file:
   - theme (built-in `aurora` (default), `btop`, `nord`; plus user `*.theme` files),
   - refresh interval (250 ms – 5 s),
   - visible panels and their order,
   - graph style (braille / block),
   - temperature unit (°C/°F),
   - preferred GPU when several are present.
   Keys: `1`–`5` toggle panels, `t` cycle theme, `+`/`-` interval, `↑↓` select,
   `o` options menu, `q`/`Esc` quit.
5. **Font size.** A terminal app cannot set the terminal's font. On Windows the
   launcher solves it: `gpulse --install-shortcut [--font-size N]` writes a Windows
   Terminal profile fragment (font size, padding, `closeOnExit`) and a Start-menu
   shortcut (gpulse icon) that opens a maximised WT window running gpulse in that
   profile. The user pins the shortcut to the taskbar (Windows does not allow
   programmatic pinning). On macOS/Linux the font is documented as a terminal setting.
6. **Cross-platform.** Windows 10/11 x64 is the primary target and must be fully
   verified on the owner's machine. Linux x64 and macOS (arm64 + x64) must build in CI
   and show every panel the OS can supply without root.
7. **Professional repository:** README with screenshot/GIF, feature list, install
   one-liners per OS, keybindings, config reference, theme format, build-from-source;
   `CONTRIBUTING.md`, `CHANGELOG.md`, MIT `LICENSE`, `.clang-format`, GitHub Actions
   CI (build + tests on all three OSes) and a tag-triggered release workflow that
   publishes binaries.

## 3. Non-goals

- A CPU process list (explicitly unwanted). GPU processes only.
- Process management (kill, renice) — maybe later.
- CPU temperature on Windows (requires a kernel driver; see anti-goals). Shown only
  where the OS exposes it without drivers or root (Linux hwmon). Not on macOS for v1.
- Remote monitoring, logging to files, alerts.

## 4. Anti-goals (a failure even if it works)

- Installs or loads any kernel driver, needs admin/root, or trips antivirus.
- Leaves anything running after it is closed (no service, tray icon or daemon).
- Uses noticeable CPU itself, or makes the user wait on start.
- Shows "terminal too small" instead of a usable compact view.

## 5. Constraints and known facts (owner's machine)

- Ryzen 7 7735HS (8C/16T), 31 GiB RAM, NVIDIA RTX 3050 6 GB Laptop (driver 582.05,
  NVML present via `nvidia-smi`), AMD Radeon 680M iGPU, Windows 11, system locale
  ru-RU (UI language Turkish/Russian). Two NTFS volumes C: and D:, Wi-Fi.
- **Localised performance counters:** `Get-Counter '\Processor(_Total)\...'` fails on
  this machine. All PDH queries must use `PdhAddEnglishCounterW`.
- NVML must be loaded dynamically (`nvml.dll` / `libnvidia-ml.so.1`); its absence is
  normal, not an error.
- Toolchain present: VS 2022 Build Tools, clang 23 (clang-cl), CMake 4.4, Ninja.
  vcpkg exists at `C:\dev\vcpkg` but the build must not require it.
- WSL is installed → Linux build can be smoke-tested locally. macOS only via CI.
- Terminal: Windows Terminal (truecolor). Fall back to 256 colours when
  `COLORTERM` does not advertise truecolor (FTXUI handles detection).

## 6. Approaches considered

| Approach | Trade-off | Verdict |
|---|---|---|
| **C++20 + FTXUI, single binary** | Lightest (btop-class), instant start, one file to ship; more code, rebuild per change | **Chosen** (owner: lightness matters most) |
| Python + Textual | Fastest to write; 50–70 MB RAM, 1–2 % CPU, ~1 s start, needs Python | Rejected: weight |
| btop4win + nvitop in a WT split | No code; fixed min sizes, big font, no GPU temps/process view fit, Defender alerts with LHM | Tried, rejected |

## 7. Data sources

| Metric | Windows | Linux | macOS |
|---|---|---|---|
| CPU total + per-thread | `NtQuerySystemInformation(SystemProcessorPerformanceInformation)` deltas | `/proc/stat` | `host_processor_info(PROCESSOR_CPU_LOAD_INFO)` |
| CPU model / clock | registry `HARDWARE\DESCRIPTION\System\CentralProcessor\0`; current clock via PDH `\Processor Information(_Total)\% Processor Performance` × base MHz | `/proc/cpuinfo`, `/sys/.../scaling_cur_freq` | `sysctl machdep.cpu.brand_string`; clock n/a on Apple Silicon (hide) |
| CPU temp | — | `/sys/class/hwmon` (k10temp, coretemp) | — |
| Memory | `GlobalMemoryStatusEx`, `GetPerformanceInfo` (commit, system cache) | `/proc/meminfo` | `host_statistics64(HOST_VM_INFO64)`, `sysctl hw.memsize`, `vm.swapusage` |
| Disks usage | `GetLogicalDriveStrings` + `GetDiskFreeSpaceExW` (fixed drives) | `/proc/mounts` + `statvfs` (real filesystems) | `getmntinfo` |
| Disk rates | PDH `\LogicalDisk(*)\Disk Read Bytes/sec` & `Write` | `/proc/diskstats` | IOKit `IOBlockStorageDriver` statistics |
| Network | `GetIfTable2` (up, non-loopback, highest traffic = primary), `GetAdaptersAddresses` for IP | `/proc/net/dev`, `getifaddrs` | `getifaddrs` + `if_data` |
| NVIDIA GPU | NVML: util, memory, temperature, power, clocks, P-state, name | NVML | — |
| Any GPU util + per-process | PDH `\GPU Engine(*)\Utilization Percentage` (instance name encodes pid, LUID, engine type) + `\GPU Process Memory(*)\Dedicated Usage` / `Shared Usage`; adapter names via DXGI `EnumAdapters1` matched by LUID | NVML `nvmlDeviceGetProcessUtilization` + running processes (NVIDIA only); amdgpu `gpu_busy_percent` sysfs for AMD totals; per-process for non-NVIDIA left for later | IOKit `IOAccelerator` `PerformanceStatistics` (`Device Utilization %`, in-use memory); no per-process |
| Process names | `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` + `QueryFullProcessImageNameW` | `/proc/<pid>/comm` | `proc_name` |
| Battery | `GetSystemPowerStatus` | `/sys/class/power_supply` | IOKit power sources |
| Uptime | `GetTickCount64` | `/proc/uptime` | `sysctl kern.boottime` |

On Windows the GPU-processes panel merges PDH (all adapters, engine type, per-process
utilisation) with NVML (temperature, power, clocks for NVIDIA). On a machine without
NVIDIA the GPU panel uses PDH totals and hides temperature/power gauges.

Missing metrics are hidden, never shown as fake zeros.

## 8. Architecture

```
src/
  main.cpp                 args, config load, run loop
  app/                     App (state, input handling, timer), options menu
  core/                    Snapshot structs, RingBuffer<T>, units/format helpers
  collect/                 Collector interface + per-OS implementations
    collector.hpp          struct Snapshot sample(); one call per tick
    win/ linux/ mac/       cpu, mem, disk, net, battery, uptime
    gpu/                   nvml_loader (dynamic), win_pdh_gpu, linux_amdgpu, mac_ioaccel
  ui/
    painter.hpp            cell grid (glyph, fg, bg, bold) → ftxui::Screen
    widgets.hpp            box, meter, spark, braille graph, gauge (ports of mockup)
    panels/                cpu, gpu, mem, io, procs, header, footer
    layout.cpp             layout(cols, rows, visible) → rects (port of mockup)
    theme.cpp              built-in themes + .theme file parser, gradients
  config/                  config file read/write, paths per OS
  platform/win/launcher    --install-shortcut: WT fragment + .lnk
tests/                     unit tests
```

- The UI does **not** use FTXUI's layout DSL for the dashboard; it paints cells
  directly (like the mockup), so the look matches the mockup 1:1. FTXUI provides
  terminal setup, input events, resize, colour output and the options-menu widgets.
- Sampling happens on the UI thread once per tick (all collectors are fast,
  non-blocking). No worker threads unless a collector proves slow.
- History: ring buffers of 500 samples per series.

## 9. Configuration

- Path: Windows `%APPDATA%\gpulse\gpulse.conf`; Linux `$XDG_CONFIG_HOME/gpulse/gpulse.conf`
  (default `~/.config/gpulse/`); macOS `~/.config/gpulse/gpulse.conf`.
- Format: commented `key = value` lines, like btop's config. Unknown keys are kept on
  rewrite; invalid values fall back to defaults with a footer warning.
- User themes: `<config dir>/themes/*.theme`, same keys as built-in themes
  (background, foreground, dim, faint, title, selection, accent, per-box border
  colours, gradients as 2–4 hex stops).
- CLI overrides: `--theme`, `--interval`, `--config <path>`, `--version`, `--help`,
  `--install-shortcut [--font-size N]`, `--uninstall-shortcut`.

## 10. Distribution

- GitHub Releases (tag `v*`): `gpulse-windows-x64.zip`, `gpulse-linux-x64.tar.gz`
  (statically linked libstdc++), `gpulse-macos-universal.tar.gz`, plus SHA256 sums.
- One-line installers in the repo:
  - Windows: `irm https://raw.githubusercontent.com/<owner>/gpulse/main/install.ps1 | iex`
    — downloads the latest release to `%LOCALAPPDATA%\Programs\gpulse`, adds it to the
    user PATH, runs `--install-shortcut`.
  - Linux/macOS: `curl -fsSL https://raw.githubusercontent.com/<owner>/gpulse/main/install.sh | sh`
    — installs to `~/.local/bin`.
  - Package managers (winget, Scoop, Homebrew tap, AUR) are follow-ups, documented as
    "planned".
- `<owner>` is a placeholder until the owner creates the GitHub repo.

## 11. Testing

- Unit tests (doctest via FetchContent): ring buffer, formatters, gradient maths,
  layout (rect sets for several sizes and panel combinations — no overlaps, nothing
  outside the screen, every visible panel gets a rect), painter + widgets rendered to
  text and compared to expectations, config and theme parsing round-trips.
- Collector smoke tests: values in range, two samples a tick apart produce sane
  deltas. Run on all CI OSes.
- Manual verification on the owner's machine: compare against Task Manager and
  `nvidia-smi` while running a GPU load.
- Resource check: measure gpulse's own RSS and CPU after 60 s.

## 12. Decisions settled during review (builder's calls, owner may override)

- **Name is one compile-time constant** (`APP_NAME` in CMake → generated header) used
  for binary, config dir, WT fragment, shortcut, release assets. Renaming = one change.
- **Panel order:** the two-column arrangement is fixed as in the mockup (left: cpu over
  mem|io; right: gpu over gpu-processes). Users can hide/show any panel and set the
  stacking order used in one-column mode (`panel_order = cpu gpu mem io procs`).
  Moving panels between columns is out of scope for v1.
- **CI:** workflows are written and run locally where possible (Windows natively,
  Linux in WSL). macOS and the release workflow are verified on the owner's first push;
  until then macOS support is best-effort.
- **Signing:** v1 ships unsigned. The PowerShell installer downloads with
  `Invoke-WebRequest` (no Mark-of-the-Web → no SmartScreen prompt). Windows code
  signing (e.g. Azure Trusted Signing) and macOS notarization are follow-ups; the
  macOS installer clears the quarantine attribute on the installed binary.
- **Owner's machine = dev machine.** Manual Windows checks (Task Manager /
  `nvidia-smi` comparison, shortcut install, RSS/CPU measurement) are run here.
- **No Windows Terminal:** `--install-shortcut` falls back to a shortcut that starts
  the exe directly in conhost and prints that the font must then be set in the
  console window properties.
- **Performance:** all sampling runs on one background sampler thread that publishes
  immutable snapshots to the UI thread; GPU-process (PDH `GPU Engine(*)`) enumeration
  runs at most once per second regardless of the UI interval. The < 1 % CPU budget is
  a target checked in manual verification, not a CI gate.

## 13. Left to the builder

FTXUI version (pin a recent stable tag), test framework details, code style specifics,
icon artwork for the Windows shortcut, exact README wording and screenshots, CI
caching.
