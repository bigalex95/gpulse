# gpulse website and first-run setup wizard — design

Date: 2026-11-28
Status: draft, awaiting approval

## Intent

Make gpulse easy to discover and easy to start using, in the spirit of
ohmyz.sh: a single attractive page that shows what gpulse is, plus one short
command to install it. Configuration happens once, during install, through a
short wizard. After that gpulse always just starts; settings are revisited
only through `gpulse config`.

Audience: new people who have never heard of gpulse. The site is a showcase
(screenshots and features), not just an install snippet.

## Goals

- Public one-page site on GitHub Pages: hero, animated screenshot, install
  command with copy button and OS tabs, features, themes, demo mode, links.
- Short install URLs served from the site:
  - `curl -fsSL https://bigalex95.github.io/gpulse/install.sh | sh`
  - `irm https://bigalex95.github.io/gpulse/install.ps1 | iex`
- In-app setup wizard (FTXUI), reachable as `gpulse config`.
- Installer runs the wizard at the end of a fresh install when a terminal is
  available.
- If the wizard never ran (no terminal during install), it runs once on the
  first interactive launch of gpulse, then gpulse continues into the monitor.
- Every later launch goes straight to the monitor.

## Non-goals

- Custom domain (can be added later via a `CNAME` file).
- Multi-page docs site, blog, i18n, analytics.
- Configuring panels (shown_panels / panel_order) in the wizard: they stay at
  defaults. Users can still change them via the `o` overlay or the config file.
- Replacing the existing `o` options overlay.

## Anti-goals (would count as failure even if it "works")

- The wizard appears again on a normal launch after it has been completed or
  skipped.
- The installer hangs or prompts in non-interactive contexts (CI, piped with
  no tty, `ci_installer_check.sh`).
- The site serves install scripts that differ from the ones in the repo.
- An upgrade (re-running the installer) re-asks questions or overwrites an
  existing config.

## Constraints and current state

- C++20, CMake, FTXUI v7.0.3 already linked; no other UI/prompt libraries.
- Config: `key = value` file at `%APPDATA%\gpulse\gpulse.conf` or
  `$XDG_CONFIG_HOME/gpulse/gpulse.conf` (`src/config/paths.cpp`). Saving
  preserves comments and is atomic (`src/config/config.hpp`).
- Today a missing config file is silently created with defaults
  (`src/main.cpp:112-117`).
- CLI has flags only, no subcommands (`src/app/cli.cpp`).
- Options overlay `o` (`src/ui/options.*`) already edits theme, interval,
  graph style, temp unit, gpu, font size, panels.
- Installers: `install.sh` (Linux x64, macOS universal) and `install.ps1`
  (Windows) download release assets and verify `SHA256SUMS.txt`.
  `install.ps1` calls `gpulse.exe --install-shortcut` at the end.
- No GitHub Pages or site exists yet. CI: `ci.yml`, `release.yml`.

## Approaches considered

Site:
- **A. Plain HTML/CSS single page in `site/`, deployed by a Pages workflow
  (chosen).** No build tooling, fast, matches the ohmyz.sh style; install
  scripts copied in at deploy time give short URLs.
- B. Static site generator (Astro/Hugo). Worth it only for many doc pages;
  extra tooling for one page.

Wizard:
- **A. Wizard inside the app, FTXUI, `gpulse config` (chosen).** One
  implementation for all platforms, reuses the options overlay, doubles as the
  "settings" command.
- B. Prompts inside install.sh / install.ps1. Duplicated logic in two shells,
  still needs a separate `gpulse config`.

## Design

### 1. Website

- Location: `site/` with `index.html`, `style.css`, a little vanilla JS
  (copy button, OS auto-detect to pick the default tab), and assets
  (reuse `docs/screenshot.svg`; theme previews).
- Screenshot: first version uses the existing static `docs/screenshot.svg`
  in a styled terminal frame. A real animated recording (e.g. `gpulse --demo`
  captured to GIF/animated SVG) is a follow-up, not part of this work.
- Sections, top to bottom: hero (name, one-line pitch, install command box
  with Linux/macOS | Windows tabs and copy button), screenshot,
  feature grid (CPU/GPU/memory/IO/processes, cross-platform, themes,
  low overhead), themes showcase, "try without hardware: `gpulse --demo`",
  footer (GitHub, releases, license, uninstall one-liner).
- Language: English (matches repo docs).
- Deployment: new workflow `.github/workflows/pages.yml`, on push to `main`
  touching `site/**`, `install.sh`, `install.ps1` (plus manual dispatch).
  It assembles `site/` + copies `install.sh` and `install.ps1` from repo root
  into the artifact, then deploys via `actions/deploy-pages`. Repo root stays
  the single source of truth for the scripts.
- README install section switches to the short URLs; the long
  raw.githubusercontent URLs keep working.

### 2. `gpulse config` and the wizard

- CLI: a leading positional `config` is a subcommand. `gpulse config` opens
  the wizard, saves, and exits. `--config PATH` still selects the file.
- Wizard steps (one screen each, Enter = next, Esc = back/cancel, live preview
  of theme where cheap):
  1. Theme
  2. Refresh interval
  3. Temperature unit (°C/°F)
  4. Graph style
  5. Windows only: font size for the shortcut
  6. Summary → Save
- No GPU step (call: counting GPUs needs the real collector, ~1 s startup;
  `gpu` stays at its default and is changeable via `o` or the file).
- Windows: when font size changes and the shortcut exists, `gpulse config`
  re-creates it itself (same code as `--install-shortcut`), so the setting
  takes effect without the installer.
- Pre-filled with current values (or defaults on first run).
- Save writes via the existing `save_config_file`, so comments and panel keys
  are preserved; panels are never touched.
- Cancel (Esc on first step / Ctrl+C) leaves the file unchanged. On a first
  run, cancel still writes defaults so the wizard does not reappear.
- Ctrl+C or a signal (interrupt) differs from Esc only in what follows: on a
  first run gpulse saves defaults and exits (exit 130) instead of opening the
  monitor. (Decided during implementation, 2026-11-28.)

### 3. First run

- On a normal launch, if the config file does not exist:
  - stdin and stdout are a TTY → run the wizard, save, then continue into the
    monitor in the same process.
  - otherwise → write defaults silently (today's behavior).
- `--demo`, `--version`, `--help`, and `--install-shortcut` never trigger the
  wizard.
- `--config PATH` pointing at a missing file behaves like any first run (the
  wizard writes to that path). Overrides such as `--theme`/`--interval` do not
  suppress the wizard; they apply on top of the saved config for that session.
- "Wizard has run" is defined by the config file existing; no extra marker.

### 4. Installer changes

- `install.sh`: after a successful install, if the config file does not yet
  exist and `/dev/tty` is readable and writable, run
  `gpulse config </dev/tty >/dev/tty`. Otherwise print
  "Run `gpulse config` to customize." New flag `--no-config` skips it.
  Config path is resolved by asking the binary rather than duplicating path
  logic (see "left to the builder").
- `install.ps1`: same rule; interactive check via
  `[Environment]::UserInteractive` and console not redirected. New switch
  `-NoConfig`. Shortcut creation stays as today; if the wizard changes font
  size, the shortcut is updated accordingly.
- Upgrades (config exists) never run the wizard; they print the hint.
- Version compatibility: Pages serves scripts from `main`, which may install
  an older release (latest before the next tag, or a pinned `--version`).
  The installer first runs `gpulse --print-config-path`; if that fails
  (binary predates this feature) it skips the wizard silently and prints
  nothing about `gpulse config`. No release-gated Pages deploy needed.
- `tools/ci_installer_check.sh` and CI installer jobs must keep passing
  without a tty (wizard skipped).

### 5. Tests

- CLI parsing of the `config` subcommand (`tests/test_main.cpp`).
- First-run decision logic as a pure function (config exists? tty? flags?)
  so it is unit-testable without a terminal.
- Wizard model (step list, platform/GPU-count dependent steps, apply to
  `Config`) tested headless, like `tests/test_options.cpp`.
- Installer: CI asserts no prompt/hang with no tty; shellcheck still clean.

## Left to the builder

- Exact visual design of the site (colors should echo the default theme),
  copy text, and theme preview images.
- Wizard widget layout and key hints; whether theme preview is live.
- Interval presets offered in step 2.
- Enabling GitHub Pages in repo settings (manual one-time step for the owner).
