# gpulse

A lightweight, btop-style terminal system monitor with first-class GPU monitoring,
for Windows, Linux and macOS.

Website: <https://bigalex95.github.io/gpulse/>

<p align="center"><img src="docs/screenshot.svg" alt="gpulse dashboard" width="900"></p>

## Features

- **Five panels:** CPU (total meter, history graph, per-thread strips, model and clock),
  GPU (utilisation, VRAM, temperature and power gauges, a line per secondary GPU),
  memory (used / cache / free, commit, swap), I/O (disk usage and rates, network rates,
  interface and IP) and GPU processes.
- **GPU processes:** PID, name, adapter, engine, GPU % and VRAM per process, sorted by
  GPU usage. No CPU process list by design.
- **Adaptive layout:** two columns at 110 columns and wider, one column below that.
  Panels shrink to compact forms instead of refusing to draw on a small terminal.
- **Themes:** built-in `aurora` (default), `btop` and `nord`, plus your own `.theme`
  files.
- **No drivers, no admin:** gpulse reads only what the OS exposes to a normal user.
  See [Privacy and safety](#privacy-and-safety).
- **Light footprint:** about 5 MB working set, 10.6 MB private memory and 0.47 s of CPU
  time per minute (under 1 % of one core), measured on a Ryzen 7 7735HS laptop under
  Windows 11 at the default 1 s interval, while other processes kept the CPU busy.

Metrics the OS does not provide are hidden, never drawn as fake zeros.

## Install

### One-line installers

Windows (PowerShell, no admin; installs to `%LOCALAPPDATA%\Programs\gpulse`, adds it to
the user `PATH` and creates a Start-menu shortcut):

```powershell
irm https://bigalex95.github.io/gpulse/install.ps1 | iex
```

Linux (x86_64) and macOS (installs to `~/.local/bin`, no root):

```sh
curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh
```

Both installers download the release archive and `SHA256SUMS.txt`, verify the
checksum and change nothing if the download or the check fails. Running them again
upgrades in place. The macOS installer clears the quarantine attribute on the binary
(v1 releases are not signed or notarized).

The short URLs are served by the project website. The same scripts are also available
from the repository, e.g.
`https://raw.githubusercontent.com/bigalex95/gpulse/main/install.sh` (or
`install.ps1`); those URLs keep working.

When no config file exists yet and the terminal is interactive, the installers run `gpulse config`
(see [Setup wizard](#setup-wizard)). If a config file already exists they print
`run 'gpulse config' to change settings`; without a terminal they print
`run 'gpulse config' to set up gpulse`. Pass `--no-config` (`install.sh`) or
`-NoConfig` (`install.ps1`) to skip this step:

```sh
curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh -s -- --no-config
```

```powershell
& ([scriptblock]::Create((irm https://bigalex95.github.io/gpulse/install.ps1))) -NoConfig
```

### Pin a version or change the install directory

| Variable | Meaning | Default |
|---|---|---|
| `GPULSE_VERSION` | Release to install, e.g. `0.1.0` | `latest` |
| `GPULSE_INSTALL_DIR` | Install directory | `%LOCALAPPDATA%\Programs\gpulse` / `~/.local/bin` |
| `GPULSE_REPO` | GitHub repository to download from | `bigalex95/gpulse` |

```powershell
$env:GPULSE_VERSION = '0.1.0'; irm https://bigalex95.github.io/gpulse/install.ps1 | iex
```

```sh
curl -fsSL https://bigalex95.github.io/gpulse/install.sh | GPULSE_VERSION=0.1.0 sh
# or
curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh -s -- --version 0.1.0
```

Explicit options win over the variables. `install.sh` also accepts `--prefix DIR`, `--source DIR` (install from a local
archive and `SHA256SUMS.txt`) and `--no-config`; `install.ps1` accepts `-Version`,
`-InstallDir`, `-Source` and `-NoConfig` when run as a script.

### Uninstall

Windows (removes the shortcut, the install directory and its `PATH` entry; your config
in `%APPDATA%\gpulse` is kept):

```powershell
& ([scriptblock]::Create((irm https://bigalex95.github.io/gpulse/install.ps1))) -Uninstall
```

Linux and macOS (removes the binary; `~/.config/gpulse` is kept):

```sh
curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh -s -- --uninstall
```

If you installed with `--prefix DIR` (or `GPULSE_INSTALL_DIR`), pass the same
`--prefix DIR` (or variable) to `--uninstall`.

### Manual download

Download the archive for your OS from the
[Releases](https://github.com/bigalex95/gpulse/releases) page:

| OS | Asset |
|---|---|
| Windows x64 | `gpulse-windows-x64.zip` |
| Linux x64 (libstdc++ linked statically) | `gpulse-linux-x64.tar.gz` |
| macOS (arm64 + x64 universal) | `gpulse-macos-universal.tar.gz` |

Verify it against `SHA256SUMS.txt` from the same release, then put the binary anywhere
on your `PATH`:

```sh
grep ' gpulse-linux-x64.tar.gz$' SHA256SUMS.txt | sha256sum -c -           # Linux
grep ' gpulse-macos-universal.tar.gz$' SHA256SUMS.txt | shasum -a 256 -c -  # macOS
```

```powershell
(Get-FileHash gpulse-windows-x64.zip -Algorithm SHA256).Hash   # compare with SHA256SUMS.txt
```

On macOS, a manually downloaded binary needs `xattr -d com.apple.quarantine gpulse`
before the first run.

### Package managers

Planned: winget, Scoop, Homebrew tap, AUR.

## Usage

Summary of `gpulse --help`:

```text
gpulse [options]
gpulse config [--config PATH]

  config             Interactive setup wizard for the config file

  --demo [SCENARIO]  Show simulated data: idle, work (default), game, ml
  --theme NAME       Theme for this run (aurora, btop, nord or a user theme)
  --interval MS      Refresh interval for this run, 250-5000
  --config PATH      Use this config file instead of the default
  --install-shortcut [--font-size N]
                     Windows: Start-menu shortcut opening a maximised Windows
                     Terminal profile with font size N (6-32, default: config)
  --uninstall-shortcut  Remove that shortcut and profile
  --print-config-path  Print the config file path and exit
  --version          Print version and exit
  --help             Print this help and exit
```

`--theme` and `--interval` apply to the current run only; they are not written to the
config file. `--print-config-path` prints the path of the config file in use (exit
code 1 if there is no config directory).

### Setup wizard

`gpulse config` opens an interactive setup wizard: theme, refresh interval
(250, 500, 1000, 2000 or 5000 ms), temperature unit, graph style and, on Windows, font
size (when the font size changes, the Windows Terminal shortcut is updated if it
exists), then a summary. `↑` `↓`
(or `k` `j`) choose, `Enter` goes to the next step and saves on the summary, `Esc` goes
back (on the first step it cancels). It needs an interactive terminal; only
`--config PATH` may follow `config`. Panels and GPU selection are not changed; use `o`
or the config file for those.

The wizard also runs once on first launch, when there is no config file yet and gpulse
runs in an interactive terminal; the monitor opens afterwards. See
[docs/configuration.md](docs/configuration.md#first-run-and-gpulse-config).

### Keys

| Key | Action |
|---|---|
| `1`–`5` | Show / hide the cpu, gpu, mem, io and gpu-processes panels (the last visible panel stays) |
| `t` | Next theme |
| `+` / `-` | Faster / slower refresh (250 ms steps, 250–5000 ms) |
| `↑` / `↓` | Select a row in the GPU processes panel |
| `o` | Options menu (`↑↓` move, `←` `→` `Enter` change, `o` or `Esc` close) |
| `q` / `Esc` | Quit |

Changes made with keys or in the options menu are saved to the config file.

## Font size

A terminal program cannot set the terminal's font, so gpulse handles it per OS:

- **Windows:** `gpulse --install-shortcut --font-size 9` creates a Windows Terminal
  profile with that font size and a Start-menu shortcut (gpulse icon) that opens it
  maximised. Pin the shortcut to the taskbar for one-click access. Without
  `--font-size` the `font_size` config value is used (default 10). The one-line
  installer runs `--install-shortcut` for you; `--uninstall-shortcut` removes both.
- **Linux and macOS:** set the font size in your terminal emulator's profile.

## Configuration

gpulse creates a commented config file on first run:

| OS | Path |
|---|---|
| Windows | `%APPDATA%\gpulse\gpulse.conf` |
| Linux | `$XDG_CONFIG_HOME/gpulse/gpulse.conf` (default `~/.config/gpulse/gpulse.conf`) |
| macOS | `~/.config/gpulse/gpulse.conf` |

Invalid values fall back to their defaults with a warning in the footer. Every key is
described in [docs/configuration.md](docs/configuration.md).

## Themes

Drop `*.theme` files into the `themes` folder next to the config file
(`%APPDATA%\gpulse\themes`, `~/.config/gpulse/themes`). The format and every key are
described in [docs/themes.md](docs/themes.md).

## Platform support

| Metric | Windows 10/11 | Linux | macOS |
|---|---|---|---|
| CPU total and per thread | yes | yes | yes |
| CPU model | yes | yes | yes |
| CPU clock | yes | yes | Intel only |
| CPU temperature | — | yes (hwmon, e.g. k10temp, coretemp) | — |
| Memory, cache, swap | yes | yes | yes |
| Disk usage | yes | yes | yes |
| Disk read/write rates | per disk | per disk | one total for all disks, shown on `/` only |
| Network rates, interface and IP | yes | yes | yes |
| Battery | yes | yes | yes |
| GPU utilisation and memory | all adapters (PDH) | NVIDIA (NVML), AMD (amdgpu) | yes (IOKit) |
| GPU temperature and power | NVIDIA (NVML) | NVIDIA (NVML), AMD (amdgpu hwmon) | — |
| GPU clocks and P-state | NVIDIA (NVML) | NVIDIA (NVML) | — |
| Per-process GPU usage | all adapters (PDH) | NVIDIA only | — |

"—" means the metric is hidden on that OS. macOS support is best-effort until it is
verified on real hardware; it is built and tested in CI on every push to `main` and
every pull request.

## Privacy and safety

- No kernel drivers, no services, no admin or root rights. gpulse only reads counters
  that the OS exposes to a normal user.
- Nothing keeps running after you quit: no daemon, tray icon or background task.
- The NVIDIA library (`nvml.dll` / `libnvidia-ml.so.1`) is loaded at runtime only if it
  is installed; without it gpulse runs normally. macOS has no NVML.
- gpulse does not wake a sleeping laptop dGPU. On Windows, NVML is queried only while
  PDH reports the NVIDIA adapter as active (and 5 s after). On Linux, a GPU whose
  runtime power state is `suspended` is never queried and stays listed by name only;
  an idle dGPU that can autosuspend is checked once every 30 s, and NVML is shut down
  between those checks so it holds no handle on the card.
- No network access, no telemetry. The only files gpulse writes are its config file
  and, with `--install-shortcut`, the Windows Terminal profile and the Start-menu
  shortcut.

## Build from source

Requirements: CMake 3.24 or newer, a C++20 compiler (Visual Studio 2022, GCC 11+ or
Apple Clang 15+), Ninja on Linux and macOS, and network access on the first configure
(FTXUI and doctest are fetched with CMake `FetchContent`).

| OS | Commands | Binary |
|---|---|---|
| Windows | `cmake --preset win` · `cmake --build --preset win` · `ctest --preset win` | `build/win/Release/gpulse.exe` |
| Linux | `cmake --preset unix` · `cmake --build --preset unix` · `ctest --preset unix` | `build/unix/gpulse` |
| macOS | `cmake --preset macos` · `cmake --build --preset macos` · `ctest --preset macos` | `build/macos/gpulse` (universal) |

See [CONTRIBUTING.md](CONTRIBUTING.md) for development notes and
[CHANGELOG.md](CHANGELOG.md) for release history.

## License

[MIT](LICENSE)
