# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.1] - 2026-12-04

### Added

- Linux: per-process GPU usage for AMD and Intel GPUs, read from DRM client stats in `/proc/<pid>/fdinfo` (engine busy time and memory). NVIDIA keeps using NVML.
- Linux: NVIDIA GPUs are listed even when `nvidia-drm` is not loaded (found through `/sys/bus/pci/devices`).
- Linux: runtime-suspended GPUs show "asleep · power saving" and are never queried, so they stay asleep. An idle dGPU is probed only every 30 s and its last metrics are shown in between.
- Linux: hwmon temperature and power for GPUs NVML does not serve (for example nouveau).
- Project website at <https://bigalex95.github.io/gpulse/>, deployed to GitHub Pages from `site/`, with short install commands (`curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh`, `irm https://bigalex95.github.io/gpulse/install.ps1 | iex`). The raw GitHub URLs keep working.
- `gpulse config`: interactive setup wizard for theme, refresh interval, temperature unit, graph style and (Windows) font size.
- The setup wizard runs once on the first interactive launch, when no config file exists yet.
- `--print-config-path` prints the config file path.
- Installers run `gpulse config` when no config file exists yet and the terminal is interactive; `--no-config` (`install.sh`) and `-NoConfig` (`install.ps1`) skip it.

### Changed

- `--demo` no longer creates a config file when none exists.

### Fixed

- Linux: the monitor refuses to start without an interactive terminal.
- Linux: disks: mounts filtered by file system type, loop and snap mounts skipped, used percent matches `df`.
- Linux: CPU temperature prefers Tdie/Tctl and Package id 0, with a thermal zone fallback.
- Linux: several batteries are aggregated, and the charging state uses AC online.
- Linux: network picks the default route by metric, supports IPv6 default routes and ignores virtual interfaces in the fallback.
- Linux: memory cache includes Buffers, with a fallback when MemAvailable is missing.
- Windows: the setup wizard no longer starts when input is redirected from NUL.
- Website: theme folder, setup wording and Windows detection.

## [0.1.0] - 2026-11-28

### Added

- Windows terminal monitor with five panels: CPU, GPU, memory, I/O (disks and network) and GPU processes, with an adaptive one- or two-column layout.
- Per-process GPU usage list (NVML loaded at runtime when available).
- Built-in and user-defined colour themes.
- Plain-text config file (`--config`, `--theme`, `--interval` overrides).
- Interactive options menu and keyboard shortcuts.
- One-click Windows Terminal launcher shortcut with app icon (`--install-shortcut`).
- Demo mode with synthetic scenarios (`--demo idle|work|game|ml`).
- Linux collectors: CPU, memory, disks, network, battery, hwmon CPU temperature, NVIDIA (NVML) and AMD (amdgpu sysfs) GPUs.
- macOS collectors: CPU, memory, disks, network, battery and GPU utilisation (universal binary).
- Continuous integration on Windows, Linux and macOS.
- Tag-triggered GitHub releases with Windows zip, Linux and macOS tarballs and `SHA256SUMS.txt`.
- One-line installers: `install.ps1` for Windows, `install.sh` for Linux and macOS.
- README with installation, usage and configuration docs.
- Configuration and theme reference (`docs/configuration.md`, `docs/themes.md`) and a contributing guide.
