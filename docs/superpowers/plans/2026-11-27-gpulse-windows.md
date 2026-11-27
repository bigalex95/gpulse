# gpulse — Part 1 (Windows app) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A working `gpulse.exe` on Windows: all five panels with real data, themes/settings, `--demo` mode, and a one-click Windows Terminal shortcut.

**Architecture:** Platform-independent core (snapshot model, history, theme, config, painter, widgets, layout, panels) ported from `design/gpulse-mockup.html`; FTXUI only for terminal I/O, input and resize. A background sampler thread runs per-OS collectors and publishes immutable snapshots. Part 2 (separate plan) adds Linux/macOS collectors, CI, releases, installers and README.

**Tech Stack:** C++20, CMake ≥ 3.25, FTXUI v7.0.3, doctest v2.5.3 (both via FetchContent), Win32 (NtQuerySystemInformation, PDH, IP Helper, DXGI, Shell COM), NVML loaded at runtime.

**Spec:** `docs/design.md` (visual/behaviour reference: `design/gpulse-mockup.html`)

## Global Constraints

- App name comes only from CMake `APP_NAME` (default `gpulse`) via the generated `app_info.hpp`; version `0.1.0`.
- No kernel drivers, no admin rights, nothing left running after exit.
- NVML is loaded at runtime (`nvml.dll`); absence is normal, never an error message.
- Every PDH counter is added with `PdhAddEnglishCounterW` (owner's locale is ru-RU; localized names fail).
- Missing metrics are hidden, never drawn as fake zeros.
- Refresh interval 250–5000 ms, default 1000 ms; GPU-process enumeration at most once per 1000 ms.
- History ring buffers hold 500 samples.
- Two-column layout at ≥ 110 columns, one column below; nothing ever prints "terminal too small".
- Config: `%APPDATA%\gpulse\gpulse.conf`, `key = value`, unknown keys preserved.
- Resource target while running at 1 s: < 15 MB RSS, < 1 % of one core, start < 200 ms.
- Commit messages: Conventional Commits, no AI attribution lines.
- Build/test commands (used by every task):
  `cmake --preset win` · `cmake --build --preset win` · `ctest --preset win`

## Review Focus

1. Terminal shrunk to tiny sizes (1×1, 20×5, 40×12) must not crash or draw outside the screen — test in Task 8.
2. No NVIDIA GPU / `nvml.dll` missing: GPU panel falls back to PDH totals and hides TEMP/PWR gauges — test in Task 11.
3. GPU process exits or is protected (access denied) between counter read and name lookup: row shows `pid <n>`, never blank or crash — test in Task 11.
4. Counters that go backwards (adapter reconnect, first sample): rates are 0, never negative or huge — test in Task 10.
5. Non-ASCII names (Cyrillic/Turkish process or interface names): UTF-8 conversion and truncation on code-point boundaries — test in Task 8.

---

### Task 1: Project scaffold

**Files:**
- Create: `CMakeLists.txt`, `CMakePresets.json`, `src/core/app_info.hpp.in`, `src/main.cpp`, `tests/CMakeLists.txt`, `tests/test_main.cpp`, `.gitignore`, `.clang-format`, `LICENSE`

**Interfaces:**
- Produces: target `gpulse_core` (static lib, all non-`main` sources), executable `gpulse`, test executable `gpulse_tests` (doctest, registered with CTest). Header `app_info.hpp` (generated into the build dir) with `namespace gp { inline constexpr std::string_view kAppName = "@APP_NAME@"; inline constexpr std::string_view kVersion = "@PROJECT_VERSION@"; }`.

- [ ] **Step 1:** `CMakeLists.txt`: `project(gpulse VERSION 0.1.0 LANGUAGES CXX)`, `set(APP_NAME gpulse CACHE STRING ...)`, C++20, FetchContent FTXUI `v7.0.3` (`FTXUI_BUILD_EXAMPLES/DOCS/TESTS OFF`) and doctest `v2.5.3`, `configure_file` for `app_info.hpp`, `OUTPUT_NAME ${APP_NAME}`. MSVC: `/W4 /utf-8 /permissive-`, static runtime (`MSVC_RUNTIME_LIBRARY MultiThreaded$<$<CONFIG:Debug>:Debug>`), define `WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE`.
- [ ] **Step 2:** `CMakePresets.json`: configure preset `win` (generator "Visual Studio 17 2022", arch x64, binaryDir `build/win`), build preset `win` (config Release), test preset `win` (config Release, output on failure). Also `unix` preset (Ninja, Release, `build/unix`) for Part 2.
- [ ] **Step 3:** `src/main.cpp`: handles `--version` (prints `gpulse 0.1.0`) and `--help`; anything else prints help for now. `tests/test_main.cpp`: `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` plus `TEST_CASE("app info") { CHECK(gp::kAppName == "gpulse"); }`.
- [ ] **Step 4:** `.gitignore` (`build/`, `.vs/`, `*.user`), `.clang-format` (LLVM base, 4-space indent, ColumnLimit 110), MIT `LICENSE` with copyright "gpulse contributors".
- [ ] **Step 5:** Run the three build/test commands, then `build/win/Release/gpulse.exe --version`. Expected: tests pass; prints `gpulse 0.1.0`.
- [ ] **Step 6:** Commit `chore: scaffold CMake project with FTXUI and doctest`.

### Task 2: Core utilities — ring buffer, formatting, colors

**Files:**
- Create: `src/core/ring_buffer.hpp`, `src/core/format.hpp/.cpp`, `src/core/color.hpp/.cpp`
- Test: `tests/test_core.cpp`

**Interfaces:**
- Produces:
  - `template<class T> class RingBuffer { explicit RingBuffer(size_t cap = 500); void push(T); size_t size() const; const T& operator[](size_t i) const /*0 = oldest*/; std::vector<T> last(size_t n) const /*oldest→newest*/; T back_or(T def) const; };`
  - `std::string fmt_pct(double v01)` → right-aligned width 4 (`"  5%"`, `"100%"`), clamps to 0–1.
  - `std::string fmt_gib(double bytes, int decimals = 1)` → `"17.7G"`, below 1 GiB `"317M"`.
  - `std::string fmt_rate_bytes(double bytes_per_s)` → `"92M/s"`, `"5.6M/s"`, `"640K/s"`, `"0K/s"`.
  - `std::string fmt_rate_bits(double bytes_per_s)` → `"2.4 Mbps"`, `"316 Kbps"`.
  - `std::string fmt_uptime(uint64_t seconds)` → `"1d 04:15"` / `"04:15"`.
  - `struct Rgb { uint8_t r, g, b; bool operator==(const Rgb&) const = default; };`
  - `std::optional<Rgb> parse_hex(std::string_view)` (accepts `#rrggbb` only), `Rgb mix(Rgb a, Rgb b, double t)`, `Rgb gradient(std::span<const Rgb> stops, double t)` (clamped; 1 stop → that stop; equal segments between stops).

- [ ] **Step 1: Write failing tests** — `RingBuffer` drops oldest past capacity (`cap 3`, push 1..5 → `[3,4,5]`), `last(10)` on 2 items returns 2; `fmt_pct(0.05)=="  5%"`, `fmt_pct(1.2)=="100%"`; `fmt_gib(17.7*GiB)=="17.7G"`, `fmt_gib(0.31*GiB)=="317M"`; `fmt_rate_bits(316000/8.0)=="316 Kbps"`; `fmt_uptime(101700)=="1d 04:15"`; `parse_hex("#2ec4b6")=={0x2e,0xc4,0xb6}`, `parse_hex("2ec4b6")` empty; `gradient({black,white},0.5)=={128,128,128}` (round half up), `gradient(stops,-1)==stops[0]`, 3 stops at t=0.5 == middle stop.
- [ ] **Step 2:** Build + `ctest --preset win`. Expected: compile failure (missing headers).
- [ ] **Step 3:** Implement the listed functions.
- [ ] **Step 4:** Run tests. Expected: PASS.
- [ ] **Step 5:** Commit `feat(core): ring buffer, formatters and color gradients`.

### Task 3: Themes

**Files:**
- Create: `src/ui/theme.hpp/.cpp`
- Test: `tests/test_theme.cpp`

**Interfaces:**
- Consumes: `Rgb`, `parse_hex`, `gradient` (Task 2).
- Produces:
  - `struct Gradient { std::vector<Rgb> stops; Rgb at(double t) const; };`
  - `struct Theme { std::string name; Rgb bg, fg, dim, faint, title, sel, accent; struct { Rgb cpu, gpu, mem, io, procs; } border; Gradient cpu, gpu, vram, mem, temp, pwr, net, net_up, disk; Rgb cache, nv, amd, intel; };`
  - `const std::vector<Theme>& builtin_themes()` → `aurora`, `btop`, `nord` with the exact hex values from the mockup's `THEMES` object (`intel` = `#3b82f6` in all three).
  - `std::optional<Theme> parse_theme(std::string_view text, std::string name, std::vector<std::string>& errors)` — `key = value` lines, `#` comments; keys: `bg fg dim faint title sel accent cache nv amd intel border_cpu border_gpu border_mem border_io border_procs grad_cpu grad_gpu grad_vram grad_mem grad_temp grad_pwr grad_net grad_net_up grad_disk`; gradients are 2–4 space-separated hex colors. Missing keys inherit from `aurora`. Returns empty only when the text has no valid key at all.
  - `std::vector<Theme> load_user_themes(const std::filesystem::path& dir)` (all `*.theme` files, name = file stem).

- [ ] **Step 1: Failing tests** — three built-ins in order, `aurora.bg == #0a0d14`, `btop.cpu.stops.size()==3`; parse a theme with only `bg = #101010` → bg changed, fg equals aurora's; bad hex `fg = red` → error recorded, fg inherited; gradient with 5 colors → error, inherited.
- [ ] **Step 2:** Run tests → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run tests → PASS.
- [ ] **Step 5:** Commit `feat(ui): built-in and user themes`.

### Task 4: Config

**Files:**
- Create: `src/config/config.hpp/.cpp`, `src/config/paths.hpp/.cpp`
- Test: `tests/test_config.cpp`

**Interfaces:**
- Produces:
  - `enum class PanelId { Cpu, Gpu, Mem, Io, Procs };` (in `src/core/panel_id.hpp`, used by layout/UI) with `std::string_view to_string(PanelId)` → `cpu gpu mem io procs`.
  - `struct Config { std::string theme = "aurora"; int interval_ms = 1000; std::array<bool,5> visible{true,true,true,true,true}; std::vector<PanelId> panel_order{Cpu,Gpu,Mem,Io,Procs}; enum class GraphStyle{Braille,Block} graph_style = Braille; enum class TempUnit{C,F} temp_unit = C; std::string gpu = "auto"; int font_size = 10; };`
  - `struct ConfigLoad { Config cfg; std::vector<std::string> warnings; };`
  - `ConfigLoad parse_config(std::string_view text);` keys: `theme interval_ms shown_panels (space list) panel_order graph_style (braille|block) temp_unit (c|f) gpu font_size (6–32)`. Out-of-range/invalid → default + warning `"interval_ms: 99999 out of range (250-5000), using 1000"`.
  - `std::string write_config(const Config&, std::string_view original_text);` — rewrites known keys in place, keeps comments and unknown keys, appends missing keys with a one-line comment above each.
  - `std::filesystem::path config_dir();` (Windows `%APPDATA%\<APP_NAME>`, else `$XDG_CONFIG_HOME/<APP_NAME>` or `$HOME/.config/<APP_NAME>`), `config_file()` = dir / `<APP_NAME>.conf`.
  - `ConfigLoad load_config_file(const std::filesystem::path&)` (missing file → defaults, no warning) and `bool save_config_file(const std::filesystem::path&, const Config&)` (creates dir, writes atomically via temp + rename).

- [ ] **Step 1: Failing tests** — empty text → defaults; `interval_ms = 99999` → 1000 + warning; `shown_panels = cpu gpu` → mem/io/procs hidden; `my_key = 1` and `# note` survive `write_config` round-trip; `theme = nord` round-trips; save then load in a temp dir equals the saved config.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(config): config file parse, write and paths`.

### Task 5: Snapshot model and history

**Files:**
- Create: `src/core/snapshot.hpp`, `src/core/history.hpp/.cpp`
- Test: `tests/test_history.cpp`

**Interfaces:**
- Produces (all byte quantities `uint64_t` bytes, rates `double` bytes/s, utilisation `double` 0–1):
  - `struct CpuSample { std::string model; double total = 0; std::vector<double> cores; std::optional<double> freq_ghz; std::optional<double> temp_c; };`
  - `struct MemSample { uint64_t total = 0, used = 0, available = 0, cached = 0; std::optional<uint64_t> commit_used, commit_limit, swap_used, swap_total; };`
  - `struct DiskSample { std::string name; uint64_t used = 0, total = 0; std::optional<double> read_bps, write_bps; };`
  - `struct NetSample { std::string iface, ip; double rx_bps = 0, tx_bps = 0; };`
  - `enum class GpuVendor { Nvidia, Amd, Intel, Apple, Other };`
  - `struct GpuSample { std::string name; GpuVendor vendor; bool integrated = false; std::optional<double> util; std::optional<uint64_t> vram_used, vram_total, shared_used; std::optional<double> temp_c, power_w; std::optional<int> clock_core_mhz, clock_mem_mhz, pstate; };`
  - `struct GpuProc { uint32_t pid; std::string name; int gpu_index; std::string engine; double util; std::optional<uint64_t> vram; };`
  - `struct BatterySample { int percent; bool charging; };`
  - `struct Snapshot { CpuSample cpu; MemSample mem; std::vector<DiskSample> disks; std::optional<NetSample> net; std::vector<GpuSample> gpus /*index 0 = primary (discrete preferred)*/; std::vector<GpuProc> gpu_procs; std::optional<BatterySample> battery; uint64_t uptime_s = 0; };`
  - `class History { public: void push(const Snapshot&); const RingBuffer<double>& cpu() const; const RingBuffer<double>& core(size_t i) const; const RingBuffer<double>& gpu_util(size_t gpu) const; const RingBuffer<double>& gpu_vram(size_t gpu) const /*used/total*/; const RingBuffer<double>& mem() const /*used/total*/; const RingBuffer<double>& net_rx() const; const RingBuffer<double>& net_tx() const; size_t core_count() const; size_t gpu_count() const; };` — grows per-core/per-GPU buffers on demand; missing values push nothing.

- [ ] **Step 1: Failing tests** — push 3 snapshots with 16 cores → `core_count()==16`, `core(15).size()==3`; snapshot without GPU util → `gpu_util(0).size()==0`; mem ratio = used/total.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(core): snapshot model and history`.

### Task 6: Painter and widgets

**Files:**
- Create: `src/ui/painter.hpp/.cpp`, `src/ui/widgets.hpp/.cpp`, `src/core/utf8.hpp/.cpp`
- Test: `tests/test_widgets.cpp`

**Interfaces:**
- Consumes: `Rgb`, `Gradient`, `Theme`.
- Produces:
  - `std::vector<std::string_view> utf8_glyphs(std::string_view)`, `size_t utf8_width(std::string_view)` (code points; every glyph used by gpulse is 1 cell), `std::string utf8_truncate(std::string_view, size_t width)` (adds `…` when cut, never splits a code point), `std::string wide_to_utf8(std::wstring_view)` (Windows only, `WideCharToMultiByte(CP_UTF8)`).
  - `struct Cell { std::string glyph = " "; Rgb fg{}; std::optional<Rgb> bg; bool bold = false; };`
  - `struct Rect { int x, y, w, h; };`
  - `class Painter { public: Painter(int cols, int rows); int cols() const; int rows() const; int put(int x, int y, std::string_view utf8, Rgb fg, std::optional<Rgb> bg = {}, bool bold = false) /*returns glyph count, clips silently*/; void set_bg(int x, int y, int w, Rgb bg); const Cell& at(int x, int y) const; std::string row_text(int y) const; std::string text() const /*rows joined by \n*/; };`
  - Widgets (exact ports of the mockup functions of the same name):
    `void draw_box(Painter&, Rect, Rgb border, const Theme&, std::string_view title, int num, std::string_view right = {}, std::string_view bottom = {});` (rounded `╭╮╰╯`, title as `┤¹title├`, right/bottom labels only when they fit)
    `void draw_meter(Painter&, int x, int y, int w, double v, const Gradient&, const Theme&);` (`■`, cell i coloured at `(i+.5)/w`, empty cells `theme.faint`)
    `void draw_spark(Painter&, int x, int y, int w, std::span<const double>, const Gradient&, double scale = 1);` (`▁▂▃▄▅▆▇█`, right-aligned)
    `void draw_graph(Painter&, Rect, std::span<const double>, const Gradient&, bool inverted = false, double scale = 1, bool braille = true);` (2 samples per cell, dot bits left `0x01 0x02 0x04 0x40`, right `0x08 0x10 0x20 0x80`, values ≤ 0.004 draw nothing, others ≥ 1 dot; block style uses `▁…█` 1 sample per cell)
    `void draw_gauge(Painter&, int x, int y, int w, std::string_view label, double v, const Gradient&, std::string_view value, const Theme&, int label_w = 5);`

- [ ] **Step 1: Failing tests** — box 10×4 corners `╭ ╮ ╰ ╯` at the right cells and title text `cpu` in row 0; meter w=10 v=0.5 → 5 cells with fg ≠ faint; graph 1×1 with data `{1.0, 0.0}` → glyph U+2847 (`⡇`, left column full); same inverted → U+2847 as well; data `{0.25,0.25}` h=1 → bottom dots only U+28C0; `put` at x=-2 / beyond cols writes nothing and does not throw; `utf8_truncate("Привет.exe", 5)=="Прив…"`.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement (port from `design/gpulse-mockup.html`).
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(ui): cell painter and widgets`.

### Task 7: Layout

**Files:**
- Create: `src/ui/layout.hpp/.cpp`
- Test: `tests/test_layout.cpp`

**Interfaces:**
- Consumes: `Rect`, `PanelId`, `Config::visible`, `Config::panel_order`.
- Produces: `std::map<PanelId, Rect> compute_layout(int cols, int rows, const std::array<bool,5>& visible, const std::vector<PanelId>& order);` — port of mockup `layout()`: body rows `1 … rows-2`; ≥ 110 cols → left column `cpu`(weight 5) over `mem|io`(4), right `gpu`(5) over `procs`(4), split at `round(cols*0.5)`, a column with nothing visible gives its width to the other; < 110 cols → one column in `order` (weights cpu 5, gpu 5, mem+io 4, procs 4); mem|io side by side when their rect is ≥ 70 wide, else stacked; returns empty when `rows < 5`.

- [ ] **Step 1: Failing tests** — for sizes {170×45, 120×32, 109×40, 80×44, 60×14, 20×5}: rects inside `[0,cols)×[1,rows-1)`, pairwise non-overlapping, every visible panel present (except when rows < 5 → empty); 170×45 → `cpu.x==0`, `gpu.x==85`; 109 cols → all rects `x==0`; hide gpu+procs at 170 cols → `cpu.w==170`; order `{Procs,Cpu,...}` at 80 cols → procs above cpu.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(ui): adaptive layout`.

### Task 8: Panels, header and footer

**Files:**
- Create: `src/ui/panels.hpp`, `src/ui/panel_cpu.cpp`, `panel_gpu.cpp`, `panel_mem.cpp`, `panel_io.cpp`, `panel_procs.cpp`, `src/ui/chrome.cpp` (header/footer), `src/ui/dashboard.hpp/.cpp`
- Create: `src/collect/demo.hpp/.cpp` (port of mockup simulation)
- Test: `tests/test_panels.cpp`

**Interfaces:**
- Consumes: Painter, widgets, Theme, Config, Snapshot, History, compute_layout.
- Produces:
  - `struct UiState { int selected_proc = 0; bool options_open = false; int options_row = 0; std::vector<std::string> warnings; int tick = 0; };`
  - `struct DrawCtx { Painter& p; const Theme& th; const Config& cfg; const Snapshot& snap; const History& hist; UiState& ui; };`
  - `void draw_cpu(DrawCtx&, Rect); void draw_gpu(DrawCtx&, Rect); void draw_mem(DrawCtx&, Rect); void draw_io(DrawCtx&, Rect); void draw_procs(DrawCtx&, Rect); void draw_header(DrawCtx&); void draw_footer(DrawCtx&);`
  - `void draw_dashboard(DrawCtx&);` — layout + all panels + options overlay (Task 9) when open.
  - `class DemoCollector { public: explicit DemoCollector(uint32_t seed = 1); void set_scenario(std::string_view idle|work|game|ml); Snapshot sample(); };` — same numbers and process list as the mockup's `SCN`/`PROCS`; 16 cores, RTX 3050 6 GB + Radeon 680M.
  - Panel rules exactly as the mockup's `drawCPU/drawGPU/drawMem/drawIO/drawProcs/drawHeader/drawFooter`, plus: GPU gauges only for present optionals; secondary GPUs each get a footer line (`iGPU` label when `integrated`); procs sorted by util desc then VRAM desc, names via `utf8_truncate`; °F when `temp_unit == F`; `graph_style == Block` → `draw_graph(..., braille=false)`; config warnings shown right-aligned in the footer.

- [ ] **Step 1: Failing tests** — render `draw_dashboard` with 20 `DemoCollector` samples at {170×45, 120×32, 80×44, 40×12, 20×5, 1×1}: no exception, all cells inside painter; at 170×45 text contains `cpu`, `gpu processes`, `mem`, `io`, `GeForce RTX 3050`; snapshot with GPU temp/power absent → no `TEMP`/`PWR` in output; procs row order matches util desc; a proc named `Привет_очень_длинное_имя.exe` at 80×44 renders without broken UTF-8 (every `row_text` is valid UTF-8).
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement panels (port), chrome and `DemoCollector`.
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(ui): dashboard panels and demo data`.

### Task 9: Interactive app shell (FTXUI), keys, options menu

**Files:**
- Create: `src/app/app.hpp/.cpp`, `src/app/input.hpp/.cpp`, `src/ui/options.cpp`
- Modify: `src/main.cpp`
- Test: `tests/test_input.cpp`

**Interfaces:**
- Consumes: everything above; `ftxui::ScreenInteractive::Fullscreen()`.
- Produces:
  - `enum class Key { Char, Up, Down, Left, Right, Enter, Esc, Other };` `struct KeyEvent { Key key; char32_t ch = 0; };`
  - `enum class Effect { None, Redraw, Quit, SaveConfig, RestartTimer };` `std::vector<Effect> apply_key(const KeyEvent&, Config&, UiState&, const std::vector<std::string>& theme_names);` — dashboard: `1`–`5` toggle panel (in `Config::visible` order cpu gpu mem io procs) + SaveConfig, `t` next theme + SaveConfig, `+` interval −250 (min 250), `-` +250 (max 5000) + RestartTimer + SaveConfig, Up/Down move `selected_proc`, `o` open options, `q`/Esc quit. Options open: Up/Down move row, Left/Right change value, Esc/`o` close; rows: theme, interval, graph style, temp unit, gpu (`auto` or index), font size (used by `--install-shortcut`), and one toggle per panel.
  - `int run_app(Config cfg, std::filesystem::path cfg_path, std::function<Snapshot()> sample);` — fullscreen FTXUI loop; a custom `ftxui::Node` copies `Painter` cells into `ftxui::Screen` (truecolor `ftxui::Color::RGB`, bold); a timer thread posts `ftxui::Event::Custom` every `interval_ms`; on tick: `sample()`, `History::push`, redraw. (Task 12 replaces direct `sample()` with the sampler.) Check FTXUI 7's actual pixel/cell accessor names in the fetched headers before writing the Node.
  - `main`: flags `--demo [idle|work|game|ml]`, `--theme NAME`, `--interval MS`, `--config PATH`, `--version`, `--help`; loads config + user themes from `config_dir()/themes`.

- [ ] **Step 1: Failing tests** — `apply_key('3')` hides mem and returns SaveConfig; `+` at 250 stays 250; `-` at 5000 stays 5000; `t` cycles aurora→btop→nord→aurora; `o` then Right on theme row changes theme; `q` returns Quit; Down past list end is clamped later by the procs panel (state may exceed, draw clamps).
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement `apply_key`, options overlay drawing, `run_app`, `main` flags.
- [ ] **Step 4:** Run tests → PASS. Then `build/win/Release/gpulse.exe --demo game` in Windows Terminal: panels animate, keys work, resize reflows, `q` exits and the config file appears under `%APPDATA%\gpulse`.
- [ ] **Step 5:** Commit `feat(app): interactive FTXUI shell, keys and options menu`.

### Task 10: Windows system collectors (CPU, memory, disks, network, battery, uptime)

**Files:**
- Create: `src/collect/collector.hpp`, `src/collect/rate.hpp`, `src/collect/win/sys_win.cpp`, `src/collect/win/pdh.hpp/.cpp`
- Test: `tests/test_rate.cpp`, `tests/test_collect_win.cpp` (Windows only)

**Interfaces:**
- Produces:
  - `class SystemCollector { public: static std::unique_ptr<SystemCollector> create(); virtual ~SystemCollector(); virtual void sample(Snapshot&) = 0; /*fills cpu, mem, disks, net, battery, uptime*/ };`
  - `double counter_rate(uint64_t prev, uint64_t cur, double seconds);` → 0 when `cur < prev`, `seconds <= 0`, or first sample.
  - `class PdhQuery { public: bool add(std::wstring_view english_path, std::string key); bool collect(); std::optional<double> value(std::string_view key) const; std::vector<std::pair<std::wstring,double>> array(std::string_view key) const /*wildcard instances*/; };` — wraps `PdhOpenQuery`, `PdhAddEnglishCounterW`, `PdhCollectQueryData`, `PdhGetFormattedCounterArrayW` (`PDH_FMT_DOUBLE | PDH_FMT_NOCAP100`).
  - Sources: per-core via `NtQuerySystemInformation(SystemProcessorPerformanceInformation)` deltas (`busy = 1 - idle/(kernel+user)`, kernel includes idle); model from registry `HKLM\HARDWARE\DESCRIPTION\System\CentralProcessor\0\ProcessorNameString` (trimmed); freq = `~MHz` × PDH `\Processor Information(_Total)\% Processor Performance` / 100; memory `GlobalMemoryStatusEx` + `GetPerformanceInfo` (cached = SystemCache × PageSize, commit = CommitTotal/CommitLimit × PageSize; swap = commit_limit − physical total, swap_used = max(0, commit_used − (total − available))); fixed drives via `GetLogicalDriveStringsW` + `GetDriveTypeW == DRIVE_FIXED` + `GetDiskFreeSpaceExW`, rates from PDH `\LogicalDisk(C:)\Disk Read Bytes/sec` / `Write`; network: `GetIfTable2`, operational, non-loopback, non-tunnel interface with the highest total octets is primary, IPv4 via `GetAdaptersAddresses`, name = `Alias` converted with `wide_to_utf8`; battery `GetSystemPowerStatus` (absent when `BatteryFlag == 128`); uptime `GetTickCount64()/1000`.

- [ ] **Step 1: Failing tests** — `counter_rate(100, 50, 1)==0`, `counter_rate(0, 1000, 0.5)==2000`; Windows smoke: two samples 500 ms apart → `cpu.cores.size()==std::thread::hardware_concurrency()`, all in [0,1], `mem.total > 0`, `mem.used <= mem.total`, at least one disk with `total > 0`, `!cpu.model.empty()`.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(collect): Windows CPU, memory, disk, network collectors`.

### Task 11: GPU collectors — NVML (runtime-loaded) + Windows PDH GPU engines

**Files:**
- Create: `src/collect/gpu/nvml.hpp/.cpp`, `src/collect/gpu/gpu_win.cpp`, `src/collect/gpu/gpu_merge.hpp/.cpp`
- Test: `tests/test_gpu.cpp`

**Interfaces:**
- Produces:
  - `class Nvml { public: static std::unique_ptr<Nvml> load(); /*nullptr if library or nvmlInit_v2 missing*/ ~Nvml(); /*nvmlShutdown, FreeLibrary*/ struct Device { std::string name; std::string pci_bus_id; double util; uint64_t mem_used, mem_total; std::optional<double> temp_c, power_w; std::optional<int> clock_core, clock_mem, pstate; }; std::vector<Device> devices(); };` — function pointers via `GetProcAddress`/`dlsym`: `nvmlInit_v2 nvmlShutdown nvmlDeviceGetCount_v2 nvmlDeviceGetHandleByIndex_v2 nvmlDeviceGetName nvmlDeviceGetUtilizationRates nvmlDeviceGetMemoryInfo nvmlDeviceGetTemperature nvmlDeviceGetPowerUsage nvmlDeviceGetClockInfo nvmlDeviceGetPerformanceState nvmlDeviceGetPciInfo_v3`; declare the few NVML structs locally (no SDK dependency).
  - `struct EngineInstance { uint32_t pid; uint64_t luid; std::string engtype; };` `std::optional<EngineInstance> parse_engine_instance(std::string_view)` for names like `pid_19284_luid_0x00000000_0x0000F8A8_phys_0_eng_0_engtype_3D` (luid = high<<32 | low; engtype may contain spaces, e.g. `Video Decode`).
  - `struct AdapterUse { uint64_t luid; double util; };` `struct ProcUse { uint32_t pid; uint64_t luid; std::string engine; double util; };`
    `void aggregate_engines(const std::vector<std::pair<EngineInstance,double>>&, std::vector<AdapterUse>&, std::vector<ProcUse>&);` — per (pid, luid): sum instances per engtype, util = max over engtypes, engine = that engtype; per luid: same rule over all pids. Values are percentages → divide by 100, clamp to 1.
  - `class GpuCollector { public: static std::unique_ptr<GpuCollector> create(); void sample(Snapshot&, bool include_procs); };` — Windows: DXGI `CreateDXGIFactory1` + `EnumAdapters1` (skip `DXGI_ADAPTER_FLAG_SOFTWARE`) for name, LUID, vendor id (0x10DE Nvidia, 0x1002 AMD, 0x8086 Intel), `DedicatedVideoMemory`; integrated = `DedicatedVideoMemory < 1 GiB` and vendor ≠ Nvidia; PDH `\GPU Engine(*)\Utilization Percentage`, `\GPU Process Memory(*)\Dedicated Usage`, `\GPU Adapter Memory(*)\Dedicated Usage` and `Shared Usage`; NVML devices matched to the Nvidia DXGI adapter by name (single NVIDIA GPU) and override util/VRAM, add temp/power/clocks/pstate. Order: discrete first. Process names via `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` + `QueryFullProcessImageNameW` → file name; failure → `pid <n>`. Procs with util < 0.001 and VRAM < 32 MiB are dropped.

- [ ] **Step 1: Failing tests** — `parse_engine_instance` on the example above → pid 19284, luid 0xF8A8, engtype `3D`; with `engtype_Video Decode` → `Video Decode`; garbage → empty; `aggregate_engines` with pid 1 `3D` 30 + `3D` 20 + `Copy` 10 on luid A → ProcUse util 0.5 engine `3D`, AdapterUse A 0.5; name lookup for pid 4 (System) returns a non-empty string; Windows smoke: `GpuCollector::create()->sample(s, true)` → `s.gpus.size() >= 1`, no NVML required (also run with `GPULSE_NO_NVML=1` env, which makes `Nvml::load` return nullptr → GPU entries have no `temp_c`).
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run → PASS.
- [ ] **Step 5:** Commit `feat(collect): GPU utilisation, VRAM and per-process usage on Windows`.

### Task 12: Background sampler and real-data wiring

**Files:**
- Create: `src/app/sampler.hpp/.cpp`
- Modify: `src/app/app.cpp`, `src/main.cpp`
- Test: `tests/test_sampler.cpp`

**Interfaces:**
- Consumes: `SystemCollector`, `GpuCollector`, `DemoCollector`.
- Produces: `class Sampler { public: using Source = std::function<void(Snapshot&, bool include_procs)>; Sampler(Source, std::chrono::milliseconds interval, std::function<void()> on_new); ~Sampler(); /*joins*/ void set_interval(std::chrono::milliseconds); std::shared_ptr<const Snapshot> latest() const; };` — own thread, condition-variable sleep (wakes immediately on destruction or interval change), `include_procs` true when ≥ 1000 ms since the last proc enumeration (otherwise previous `gpu_procs` are carried over), `on_new` posts the FTXUI custom event. `run_app` takes a `Sampler::Source` instead of `sample()`.

- [ ] **Step 1: Failing tests** — fake source counting calls with interval 50 ms → after 300 ms, 4–8 calls; `include_procs` true at most once per 1000 ms over 1.2 s; destructor returns within 200 ms while interval is 5000 ms.
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement and wire: default source = `SystemCollector` + `GpuCollector`; `--demo` = `DemoCollector`.
- [ ] **Step 4:** Run → PASS. Manual verification on this machine: run `gpulse` next to Task Manager and `nvidia-smi -l 1`; CPU total, RAM used, disk usage, GPU util/VRAM/temperature agree within a few percent; a GPU load (e.g. a browser WebGL demo or `python` CUDA script) appears in `gpu processes` with the right adapter. Measure after 60 s: `Get-Process gpulse | Select WorkingSet64, CPU` → < 15 MB, CPU time grows < 0.6 s per minute.
- [ ] **Step 5:** Commit `feat(app): background sampler with real collectors`.

### Task 13: Windows one-click launcher

**Files:**
- Create: `src/platform/win/launcher.hpp/.cpp`, `res/gpulse.ico`, `res/gpulse.rc`
- Modify: `src/main.cpp`, `CMakeLists.txt` (add `.rc` on Windows)
- Test: `tests/test_launcher.cpp`

**Interfaces:**
- Produces:
  - `std::string make_wt_fragment(const std::filesystem::path& exe, int font_size);` → JSON `{"profiles":[{"name":"gpulse","commandline":"\"<exe>\"","icon":"<exe>","font":{"size":N},"padding":"2","closeOnExit":"always","hidden":false}]}` with backslashes and quotes escaped.
  - `int install_shortcut(int font_size); int uninstall_shortcut();` — writes the fragment to `%LOCALAPPDATA%\Microsoft\Windows Terminal\Fragments\gpulse\gpulse.json`; creates `%APPDATA%\Microsoft\Windows\Start Menu\Programs\gpulse.lnk` via `IShellLinkW`/`IPersistFile`: target `%LOCALAPPDATA%\Microsoft\WindowsApps\wt.exe`, args `--maximized -w new nt -p gpulse`, icon = exe; when `wt.exe` is missing, target = exe itself and print the console-font note. Prints: where files went, "close all Windows Terminal windows once so it picks up the new profile", and "pin: Start → gpulse → right-click → Pin to taskbar". Uninstall removes both, ignores missing files.
  - `main` flags `--install-shortcut [--font-size N]` (default `Config::font_size`), `--uninstall-shortcut`.
  - Icon: 16/32/48/256 px `.ico` — a pulse/heartbeat line in the aurora gradient on a dark rounded square (generate with a small script; commit the result).

- [ ] **Step 1: Failing tests** — `make_wt_fragment("C:\\a b\\gpulse.exe", 9)` parses as JSON-like text containing `"size":9` and `"commandline":"\"C:\\\\a b\\\\gpulse.exe\""`; font size outside 6–32 rejected by `install_shortcut` with exit code 2 (call the validation helper `bool valid_font_size(int)`).
- [ ] **Step 2:** Run → FAIL.
- [ ] **Step 3:** Implement launcher, icon, resource.
- [ ] **Step 4:** Run tests → PASS. Manual: `gpulse --install-shortcut --font-size 10`, close all WT windows, open Start → gpulse: maximised WT, small font, dashboard visible; pin to taskbar; `--uninstall-shortcut` removes it. Remove the earlier temporary "Monitor" shortcut/fragment created during exploration (desktop + Start menu `Monitor.lnk`, `Fragments\Monitor`) after asking the owner.
- [ ] **Step 5:** Commit `feat(win): one-click Windows Terminal launcher and app icon`.
