# Website and First-Run Setup Wizard Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship a one-page showcase site on GitHub Pages with short one-command installs, plus a `gpulse config` setup wizard that runs once on install/first launch and never again unless asked.

**Architecture:** A pure, unit-tested wizard model (`src/app/wizard.*`) drives a small FTXUI screen (`src/app/config_cmd.*`). A pure `decide_startup` function picks between wizard / silent defaults / monitor. Installers call `gpulse --print-config-path` to detect support, then `gpulse config` on a real terminal. The site is plain HTML/CSS/JS in `site/`, deployed with the install scripts by a Pages workflow.

**Tech Stack:** C++20, CMake presets, FTXUI v7.0.3, doctest; POSIX sh, PowerShell 5.1/7; static HTML/CSS/vanilla JS; GitHub Actions Pages.

**Spec:** `docs/superpowers/specs/2026-11-28-website-and-setup-wizard-design.md`

## Global Constraints

- Work on branch `feat/site-and-wizard`, not `main`.
- No Claude/AI attribution in commits, code comments or docs.
- Wizard never edits `visible` / `panel_order` / `gpu`.
- Wizard steps, in order: Theme, Interval, Temperature unit, Graph style, Font size (Windows only), Summary.
- Interval choices: 250, 500, 1000, 2000, 5000 ms. Font size choices: 8, 10, 12, 14, 16, 18, 20 (current value inserted in order if absent; range 6-32 stays authoritative).
- `--demo`, `--help`, `--version`, `--install-shortcut`, `--uninstall-shortcut`, `--print-config-path` never trigger the wizard.
- Installers must never prompt or block without a terminal; `--no-config` (sh) / `-NoConfig` (ps1) skip the wizard.
- Short URLs: `https://bigalex95.github.io/gpulse/install.sh` and `.../install.ps1`.
- Site language English; default palette from aurora: bg `#0a0d14`, fg `#c5cde0`, accent `#7af0c1`, sel `#1e2844`, dim `#5c6680`.
- Build/test: `cmake --preset win && cmake --build --preset win && ctest --preset win --output-on-failure` (`unix`/`macos` elsewhere). New `tests/*.cpp` files are globbed automatically.

## Review Focus

- Cancelling the wizard on a first run must still create the config file, or the wizard reappears on every launch → test `wizard_should_save` in Task 3.
- An existing config with a theme name not in the theme list (deleted user theme) must open the wizard on the first theme, not crash → test in Task 3.
- `gpulse config` when no config dir is available (empty path) must print an error and exit 1, not open a wizard that cannot save → test via `decide_config_cmd` in Task 4.
- `gpulse config` with extra args or after other flags (`gpulse --demo config`, `gpulse config --bogus`) must be a CLI error, not silently ignored → tests in Task 1.
- Installer upgrade (config exists) must not run the wizard and must not touch the config → check in Task 6 `ci_installer_check.sh`.

---

### Task 1: CLI — `config` subcommand and `--print-config-path`

**Files:**
- Modify: `src/app/cli.hpp:13-23`, `src/app/cli.cpp:21-77`, `src/main.cpp:24-42` (help text)
- Test: `tests/test_options.cpp` (next to "cli: flags")

**Interfaces:**
- Produces: `CliOptions::config_cmd` (`bool`), `CliOptions::print_config_path` (`bool`).

- [ ] **Step 1: Write failing tests** `TEST_CASE("cli: config subcommand")`:
  - `parse_cli({"config"})` → `error.empty()`, `config_cmd == true`.
  - `parse_cli({"config", "--config", "x.conf"})` → no error, `config_cmd`, `*config == "x.conf"`.
  - `parse_cli({"--demo", "config"})` → `error` non-empty (`config` only valid as first arg).
  - `parse_cli({"config", "--demo"})` → error (only `--config PATH` allowed after `config`).
  - `parse_cli({"config", "--bogus"})` → error.
  - `parse_cli({"--print-config-path"})` → no error, `print_config_path == true`.
- [ ] **Step 2: Run** `ctest --preset win --output-on-failure` → new cases FAIL.
- [ ] **Step 3: Implement** in `parse_cli`: if `args[0] == "config"`, set `config_cmd` and parse the rest allowing only `--config PATH`; anywhere else `config` is an unknown argument. Add `--print-config-path` flag. Add both to `print_help`.
- [ ] **Step 4: Run tests** → PASS.
- [ ] **Step 5: Commit** `feat(cli): add config subcommand and --print-config-path`

### Task 2: Startup decision and TTY detection

**Files:**
- Create: `src/app/first_run.hpp`, `src/app/first_run.cpp`, `src/platform/tty.hpp`, `src/platform/tty.cpp`
- Test: `tests/test_first_run.cpp`

**Interfaces:**
- Consumes: `CliOptions` (Task 1).
- Produces:
  - `enum class Startup { Monitor, WizardThenMonitor, DefaultsThenMonitor };`
  - `Startup decide_startup(const CliOptions& cli, bool cfg_path_empty, bool cfg_exists, bool interactive);`
  - `bool is_interactive_terminal();` — stdin and stdout both a TTY (`_isatty(_fileno(...))` on Windows, `isatty` elsewhere; one file with `#ifdef _WIN32`).

- [ ] **Step 1: Write failing tests** `TEST_CASE("first run: decide_startup")`:
  - `{}` cli, empty=false, exists=false, interactive=true → `WizardThenMonitor`.
  - same, interactive=false → `DefaultsThenMonitor`.
  - exists=true (any interactive) → `Monitor`.
  - `cli.demo = "work"`, exists=false, interactive=true → `Monitor`.
  - `cli.theme = "nord"`, exists=false, interactive=true → `WizardThenMonitor`.
  - cfg_path_empty=true → `Monitor`.
- [ ] **Step 2: Run** → FAIL (no such header).
- [ ] **Step 3: Implement** both files. (help/version/shortcut/print/config_cmd are handled before this is called in `main`, so they need no case here.)
- [ ] **Step 4: Run** → PASS.
- [ ] **Step 5: Commit** `feat(app): add first-run startup decision and tty check`

### Task 3: Wizard model (pure)

**Files:**
- Create: `src/app/wizard.hpp`, `src/app/wizard.cpp`
- Test: `tests/test_wizard.cpp`

**Interfaces:**
- Produces:
  ```cpp
  enum class WizardStep { Theme, Interval, TempUnit, Graph, FontSize, Summary };
  enum class WizardKey { Prev, Next, Enter, Back };   // Up/k, Down/j, Enter, Esc
  struct WizardState {
      Config cfg;
      std::vector<WizardStep> steps;
      std::size_t index = 0;
      bool done = false, cancelled = false;
  };
  WizardState make_wizard(Config start, bool windows);
  void wizard_key(WizardState& s, WizardKey k, const std::vector<std::string>& theme_names);
  std::vector<std::string> wizard_choices(const WizardState& s, const std::vector<std::string>& theme_names);
  std::size_t wizard_selected(const WizardState& s, const std::vector<std::string>& theme_names);
  std::vector<OptionLine> wizard_summary(const WizardState& s);   // reuse option_lines filtered to wizard fields
  bool wizard_should_save(const WizardState& s, bool first_run);  // done || (cancelled && first_run)
  ```
  Prev/Next cycle the current step's choice and write it into `cfg` immediately (enables live theme preview). Enter advances; Enter on Summary sets `done`. Back goes to previous step; Back on step 0 sets `cancelled`.

- [ ] **Step 1: Write failing tests**:
  - `make_wizard({}, false).steps` == `{Theme, Interval, TempUnit, Graph, Summary}`; with `true` includes `FontSize` before `Summary`.
  - Next on Theme with names `{"aurora","btop","nord"}` → `cfg.theme == "btop"`; Prev from "aurora" wraps to "nord".
  - Interval choices == `{"250 ms","500 ms","1000 ms","2000 ms","5000 ms"}`; Next from 1000 → `interval_ms == 2000`.
  - Config with `interval_ms = 750` → choices contain 750 in order, selected points at it.
  - Font choices with `font_size = 11` include 11 between 10 and 12.
  - Config with `theme = "gone"` → `wizard_selected == 0`, Next → `"btop"` (no crash).
  - Enter ×(steps-1) then Enter on Summary → `done`; Back on step 0 → `cancelled`.
  - Wizard never changes `visible`, `panel_order`, `gpu` after any key sequence.
  - `wizard_should_save`: done → true; cancelled+first_run → true; cancelled+!first_run → false.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → PASS.
- [ ] **Step 5: Commit** `feat(app): add setup wizard model`

### Task 4: Wizard screen and `gpulse config` command

**Files:**
- Create: `src/app/config_cmd.hpp`, `src/app/config_cmd.cpp`
- Modify: `src/platform/launcher.hpp`, `src/platform/launcher.cpp`, `src/platform/win/launcher.cpp`
- Test: `tests/test_config_cmd.cpp`

**Interfaces:**
- Consumes: Task 3 API; `load_config_file`, `save_config_file`, `merge_themes`, `load_user_themes`, `config_dir`, `install_shortcut`, `default_launcher_paths`.
- Produces:
  - `bool shortcut_installed();` in `launcher.hpp` (Windows: `exists(default_launcher_paths().shortcut)`; else `false`).
  - `enum class ConfigCmdCheck { Ok, NoConfigDir, NotInteractive };`
    `ConfigCmdCheck check_config_cmd(const std::filesystem::path& cfg_path, bool interactive);`
  - `bool run_wizard(WizardState& s, const std::vector<Theme>& themes);` — FTXUI `ScreenInteractive::Fullscreen()`, renders title "gpulse setup", step "n/N", choice list with selection highlighted in the current theme's colors, key hints `↑↓ choose · Enter next · Esc back`. Maps ↑/k→Prev, ↓/j→Next, Enter, Esc→Back, Ctrl+C→cancel. Returns when `done || cancelled`.
  - `int run_config_command(const std::filesystem::path& cfg_path, bool first_run);` — returns 0 saved/cancelled, 1 on error. Loads config, builds themes, runs wizard, saves if `wizard_should_save`, prints `saved <path>` or `no changes`. On Windows, if font size changed and `shortcut_installed()`, calls `install_shortcut(new_size)`.

- [ ] **Step 1: Write failing tests**: `check_config_cmd("", true) == NoConfigDir`; `check_config_cmd("a.conf", false) == NotInteractive`; `check_config_cmd("a.conf", true) == Ok`; on non-Windows `shortcut_installed() == false`.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement** the files above. Error texts: `config dir unavailable; use --config PATH` and `gpulse config needs an interactive terminal`.
- [ ] **Step 4: Run** → PASS.
- [ ] **Step 5: Commit** `feat(app): add gpulse config wizard screen`

### Task 5: Wire into `main`

**Files:**
- Modify: `src/main.cpp:84-130`
- Test: `tests/test_main.cpp` (if it exercises main-level logic; otherwise manual check below)

- [ ] **Step 1: Implement** after help/version:
  - `print_config_path`: print `cfg_path.string()` + newline, return 0; if empty return 1.
  - `config_cmd`: `check_config_cmd`; non-Ok → print error, return 1; else `return run_config_command(cfg_path, !exists(cfg_path))`.
  - Replace the "file missing" block (114-117) with `decide_startup(cli, cfg_path.empty(), exists, is_interactive_terminal())`: `WizardThenMonitor` → `run_config_command(cfg_path, true)` then reload with `load_config_file` before themes/overrides; `DefaultsThenMonitor` → existing silent save.
- [ ] **Step 2: Build and run full test suite** → all PASS.
- [ ] **Step 3: Manual check** (temp config path):
  - `gpulse --print-config-path` prints the platform path.
  - `gpulse --config %TEMP%\g1.conf` → wizard, finish → monitor opens; run again → monitor directly.
  - `gpulse --config %TEMP%\g2.conf`, Esc on first step → monitor opens; file exists; next run no wizard.
  - `gpulse config --config %TEMP%\g1.conf` → wizard pre-filled; change theme; file keeps comments and panel lines.
  - `echo | gpulse --config %TEMP%\g3.conf --demo` → no wizard. `gpulse --config %TEMP%\g4.conf < NUL` → no wizard, file created.
- [ ] **Step 4: Commit** `feat: run setup wizard on first interactive launch`

### Task 6: `install.sh` runs the wizard

**Files:**
- Modify: `install.sh` (flag loop 44-69, usage, tail 163-182), `tools/ci_installer_check.sh`

- [ ] **Step 1: Add** `--no-config` flag (`no_config=1`) and usage line.
- [ ] **Step 2: Add** `maybe_configure "$target"` after `"$target" --version`:
  ```sh
  maybe_configure() {
      [ "$no_config" = 1 ] && return 0
      cfg=$("$1" --print-config-path 2>/dev/null) || return 0   # older release: skip silently
      [ -n "$cfg" ] || return 0
      if [ -e "$cfg" ]; then say "run '$APP_NAME config' to change settings"; return 0; fi
      if [ -t 1 ] && { : </dev/tty; } 2>/dev/null; then
          "$1" config </dev/tty || say "setup skipped; run '$APP_NAME config' later"
      else
          say "run '$APP_NAME config' to set up gpulse"
      fi
  }
  ```
- [ ] **Step 3: Extend** `tools/ci_installer_check.sh`: with `XDG_CONFIG_HOME` pointed at a temp dir, the fresh install completes without blocking and creates no config file; after pre-creating a config with a marker comment, re-install leaves it byte-identical; `--no-config` is accepted.
- [ ] **Step 4: Run** `shellcheck install.sh tools/*.sh` → clean; run `ASSET=... tools/ci_installer_check.sh` on Linux/WSL → passes.
- [ ] **Step 5: Manual** on a real terminal: `sh install.sh --source dist --prefix /tmp/gp` with no config → wizard appears; also via `cat install.sh | sh -s -- --source dist --prefix /tmp/gp` (stdin is a pipe) → wizard still appears.
- [ ] **Step 6: Commit** `feat(install): run gpulse config after a fresh install`

### Task 7: `install.ps1` runs the wizard

**Files:**
- Modify: `install.ps1` (param 54-61, `Invoke-GpulseInstaller` tail 300-320, help comment)

- [ ] **Step 1: Add** `[switch]$NoConfig` to both param blocks and the final call.
- [ ] **Step 2: Add** after the shortcut block, before `& $exe --version`:
  - skip if `$NoConfig`;
  - `$cfg = & $exe --print-config-path 2>$null`; skip if `$LASTEXITCODE -ne 0` or empty;
  - if `Test-Path $cfg` → hint `run 'gpulse config' to change settings`;
  - elseif `[Environment]::UserInteractive -and -not [Console]::IsInputRedirected -and -not [Console]::IsOutputRedirected` → `& $exe config`;
  - else hint `run 'gpulse config' to set up gpulse`.
- [ ] **Step 3: Verify** in PowerShell 5.1 and 7: `.\install.ps1 -Source dist` with no config → wizard; again → hint only; `-NoConfig` → no wizard; `irm`-style: `Get-Content install.ps1 -Raw | iex` → wizard appears. If `ci.yml` runs the Windows installer, confirm the job still passes (redirected → no wizard).
- [ ] **Step 4: Commit** `feat(install): run gpulse config after a fresh Windows install`

### Task 8: Showcase site and Pages deploy

**Files:**
- Create: `site/index.html`, `site/style.css`, `site/main.js`, `.github/workflows/pages.yml`

- [ ] **Step 1: Build page** with sections: hero (name, pitch "A fast, good-looking GPU & system monitor for your terminal", install box with tabs `Linux / macOS` | `Windows` showing the short-URL commands and a Copy button), screenshot (`screenshot.svg` in a terminal-window frame), feature grid (CPU · GPU · Memory · IO · Processes; Windows/Linux/macOS; themes aurora/btop/nord + custom; `gpulse config` setup), "Try it without a GPU: `gpulse --demo`", footer (GitHub, Releases, uninstall commands from README, license). `main.js`: copy-to-clipboard with "Copied!" feedback; default tab from `navigator.userAgent` (Win → Windows). Aurora palette, monospace for commands, responsive down to 375 px. No external fonts/CDNs.
- [ ] **Step 2: Add** `pages.yml`: triggers `push` to `main` on paths `site/**`, `install.sh`, `install.ps1`, `docs/screenshot.svg`, plus `workflow_dispatch`; permissions `pages: write`, `id-token: write`; steps: checkout → `mkdir _site && cp -r site/. _site/ && cp install.sh install.ps1 docs/screenshot.svg _site/` → `actions/upload-pages-artifact` → `actions/deploy-pages`.
- [ ] **Step 3: Verify locally**: assemble `_site` as in the workflow, serve with `python -m http.server -d _site`, open in the browser pane: tabs switch, copy works, layout at 375 px and desktop, `/install.sh` downloads the script byte-identical to repo root.
- [ ] **Step 4: Commit** `feat(site): add gpulse showcase page and Pages deploy`

### Task 9: Docs

**Files:**
- Modify: `README.md:28-118`, `docs/configuration.md`, `CHANGELOG.md` (Unreleased)

- [ ] **Step 1:** README install commands → short URLs (keep raw URLs as a fallback note); add site link at top; document `gpulse config`, `--no-config` / `-NoConfig`, `--print-config-path`.
- [ ] **Step 2:** `docs/configuration.md`: "First run and `gpulse config`" section (when the wizard appears, what it sets, panels untouched).
- [ ] **Step 3:** CHANGELOG Unreleased: Added — website, setup wizard, `gpulse config`, installer flags.
- [ ] **Step 4: Commit** `docs: document site, setup wizard and installer flags`

### Owner's one-time step (not code)

- Repo Settings → Pages → Source: **GitHub Actions**. Until done, `pages.yml` deploy fails.
