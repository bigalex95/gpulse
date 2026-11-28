# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Project website at <https://bigalex95.github.io/gpulse/>, deployed to GitHub Pages from `site/`, with short install commands (`curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh`, `irm https://bigalex95.github.io/gpulse/install.ps1 | iex`). The raw GitHub URLs keep working.
- `gpulse config`: interactive setup wizard for theme, refresh interval, temperature unit, graph style and (Windows) font size.
- The setup wizard runs once on the first interactive launch, when no config file exists yet.
- `--print-config-path` prints the config file path.
- Installers run `gpulse config` when no config file exists yet and the terminal is interactive; `--no-config` (`install.sh`) and `-NoConfig` (`install.ps1`) skip it.

### Changed

- `--demo` no longer creates a config file when none exists.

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
