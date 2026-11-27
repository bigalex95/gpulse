# Contributing to gpulse

Thanks for your interest. Bug reports, platform reports (especially macOS and Linux
hardware we have not seen) and pull requests are welcome.

## Build and test

Requirements: CMake 3.24+, a C++20 compiler (Visual Studio 2022, GCC 11+ or Apple
Clang 15+), Ninja on Linux and macOS, and network access on the first configure
(FTXUI and doctest come from `FetchContent`).

| OS | Configure | Build | Test |
|---|---|---|---|
| Windows | `cmake --preset win` | `cmake --build --preset win` | `ctest --preset win` |
| Linux | `cmake --preset unix` | `cmake --build --preset unix` | `ctest --preset unix` |
| macOS | `cmake --preset macos` | `cmake --build --preset macos` | `ctest --preset macos` |

The `macos` preset builds a universal binary (arm64 + x86_64) with deployment target
11.0. That target has no floating-point `std::to_chars` / `std::from_chars` and no
`<format>`, so do not use them anywhere.

`gpulse --demo [idle|work|game|ml]` shows simulated data, which is handy for UI work on
a machine without the hardware in question.

CI (`.github/workflows/ci.yml`) builds and tests on Windows, Linux (Ubuntu 22.04) and
macOS on pushes to `main` and on pull requests, packages each build and runs the installers
against the package. Please make sure the tests pass locally on at least your own OS.

## Code style

- Format C++ with `clang-format` using the repository's `.clang-format` (LLVM base,
  4-space indent, 110 columns).
- Keep platform code behind `#ifdef _WIN32` / `__linux__` / `__APPLE__` in the
  per-OS source files under `src/collect/` and `src/platform/`; everything else stays
  portable.
- A metric the OS does not provide is left empty (`std::optional`) and hidden in the
  UI, never drawn as zero.
- No kernel drivers, no admin or root rights, nothing left running after exit. Changes
  that need any of these will not be accepted.

## Commit messages

Use [Conventional Commits](https://www.conventionalcommits.org/):
`feat:`, `fix:`, `docs:`, `test:`, `ci:`, `refactor:`, `build:`, `chore:`, with an
optional scope, e.g. `fix(linux): skip mounts without a device`. Keep the subject line
short and imperative, and explain the why in the body.

Do not add AI attribution lines (`Co-Authored-By:` an AI tool, "Generated with ...")
to commits or pull requests.

User-visible changes get a line in `CHANGELOG.md` under the upcoming version.

## Adding a collector or metric

Collectors are split so that the logic is testable on every OS:

1. **Pure parser** in a portable file: it takes text or plain values (file contents,
   counter values, dictionary numbers) and returns a struct. No file system or OS
   calls, never throws, skips malformed input. Examples: `src/collect/procfs.cpp`
   (Linux `/proc` and `/sys` text), `src/collect/macstat.cpp` (macOS numbers),
   `src/collect/win/pdh.cpp` (PDH instance names), `src/collect/gpu/gpu_merge.cpp`.
2. **Thin OS glue** in the per-OS collector (`src/collect/win/`, `src/collect/linux/`,
   `src/collect/mac/`, `src/collect/gpu/gpu_*.cpp`): read the files or call the APIs,
   hand the results to the parser, fill the `Snapshot` (`src/core/snapshot.hpp`).
3. **Fixture tests** in `tests/`: feed captured real-world text or values (including
   malformed and edge cases: missing files, offline CPUs, escaped mount names) to the
   parser. Linux collector tests build a fake `sys_root` directory tree so they run
   anywhere.

Collectors run on the background sampler thread and must stay cheap: no blocking
calls, and anything expensive (process enumeration, mount scans) at most once per
second. Do not touch a GPU that is asleep (see the runtime-PM check in
`src/collect/gpu/gpu_linux.cpp` and the NVML gate in `src/collect/gpu/gpu_win.cpp`).

## Regenerating the screenshot

`docs/screenshot.svg` is rendered from the demo collector by a test case, so it is
deterministic. After a UI change, build and run from the repository root:

```sh
# Windows (Git Bash)
GPULSE_RENDER_DIR=docs build/win/tests/Release/gpulse_tests -tc="svg: README screenshot*"
# Linux
GPULSE_RENDER_DIR=docs build/unix/tests/gpulse_tests -tc="svg: README screenshot*"
# macOS
GPULSE_RENDER_DIR=docs build/macos/tests/gpulse_tests -tc="svg: README screenshot*"
```

The test (`tests/test_svg.cpp`) does nothing unless `GPULSE_RENDER_DIR` is set.

## Regenerating the icon

`res/gpulse.ico` (Windows shortcut and executable icon) is drawn by a script:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/make_icon.ps1 [-Out res/gpulse.ico] [-Png preview.png]
```

It needs Windows PowerShell 5.1 (System.Drawing) and uses the aurora colours from
`src/ui/theme.cpp`.

## Releases

Maintainers bump the version in `CMakeLists.txt`, move the `CHANGELOG.md` section from
"unreleased" to a date, and push a `v*` tag. `.github/workflows/release.yml` checks
that the tag matches the CMake version and that the changelog has a section for it,
then builds, tests and publishes the archives and `SHA256SUMS.txt`.

## License

By contributing you agree that your contributions are licensed under the
[MIT License](LICENSE).
