#pragma once

#include <filesystem>
#include <iosfwd>
#include <string>
#include <string_view>

namespace gp {

// Font size accepted by --install-shortcut: 6-32 (same range as Config::font_size).
bool valid_font_size(int size);

// JSON string body: escapes '"', '\\' and control characters (< 0x20 as \u00XX).
// Other bytes, including UTF-8 sequences, are copied unchanged.
std::string json_escape(std::string_view s);

// Windows Terminal profile fragment for `exe` (profile name = APP_NAME):
// {"profiles":[{"name":..,"commandline":"\"<exe>\"","icon":"<exe>","font":{"size":N},
//  "padding":"2","closeOnExit":"always","hidden":false}]}. Paths are written as UTF-8.
std::string make_wt_fragment(const std::filesystem::path& exe, int font_size);

// --install-shortcut: writes the WT fragment to
// %LOCALAPPDATA%\Microsoft\Windows Terminal\Fragments\<APP>\<APP>.json and the Start-menu
// shortcut %APPDATA%\Microsoft\Windows\Start Menu\Programs\<APP>.lnk (wt.exe opening a
// maximised window in that profile; the exe itself when Windows Terminal is missing).
// Returns 0, 1 on failure, 2 for a font size outside 6-32. Non-Windows: prints that it
// is only supported on Windows and returns 1.
int install_shortcut(int font_size);

// --uninstall-shortcut: removes the fragment and the shortcut; missing files are fine
// ("nothing to remove" when neither exists). Exit 1 when the locations are unknown.
int uninstall_shortcut();

// Whether the Start-menu shortcut written by install_shortcut exists. Always false
// off Windows.
bool shortcut_installed();

#ifdef _WIN32
namespace detail {

struct LauncherPaths {
    std::filesystem::path fragment_file;  // ...\Fragments\<APP>\<APP>.json
    std::filesystem::path shortcut;       // ...\Programs\<APP>.lnk
    std::filesystem::path wt_exe;         // ...\WindowsApps\wt.exe (app execution alias)
};

// The real per-user locations (empty paths if %LOCALAPPDATA%/%APPDATA% are unset).
LauncherPaths default_launcher_paths();

// install_shortcut / uninstall_shortcut with injectable locations (tests use a temp dir).
int install_shortcut_at(const LauncherPaths& paths, const std::filesystem::path& exe,
                        int font_size, std::ostream& out);
int uninstall_shortcut_at(const LauncherPaths& paths, std::ostream& out);

}  // namespace detail
#endif

}  // namespace gp
