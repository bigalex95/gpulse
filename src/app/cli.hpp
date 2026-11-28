#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "config/config.hpp"
#include "ui/theme.hpp"

namespace gp {

struct CliOptions {
    bool help = false, version = false;
    std::optional<std::string> demo;  // scenario; "--demo" alone -> "work"
    std::optional<std::string> theme;
    std::optional<int> interval_ms;
    std::optional<std::string> bad_interval;  // non-numeric --interval value (warning)
    std::optional<std::filesystem::path> config;
    bool install_shortcut = false, uninstall_shortcut = false;
    std::optional<int> font_size;  // --font-size N (only with --install-shortcut)
    bool config_cmd = false;         // "config" subcommand (first arg; only --config PATH after it)
    bool print_config_path = false;  // --print-config-path
    std::string error;  // non-empty: unknown flag or bad value (print help, exit 2)
};

// Flags: --demo [idle|work|game|ml], --theme NAME, --interval MS, --config PATH,
// --install-shortcut [--font-size N], --uninstall-shortcut, --print-config-path,
// --version, --help (-h). Subcommand: "config" as the first argument, followed only
// by an optional --config PATH; "config" anywhere else is an unknown argument.
// --font-size needs --install-shortcut and a number (its 6-32 range is checked by
// install_shortcut, exit 2); the two shortcut flags exclude each other. A missing value or one starting with "--" is an error;
// a non-numeric --interval is not (apply_overrides warns and keeps the config value).
CliOptions parse_cli(const std::vector<std::string>& args);

// Built-in themes followed by user themes; a user theme with a built-in name
// replaces that built-in in place.
std::vector<Theme> merge_themes(std::vector<Theme> user);

// Applies CLI overrides (this run only) and validates cfg.theme against `themes`.
// --interval outside 250-5000 is clamped, a non-numeric one ignored; an unknown theme (config or --theme)
// falls back to aurora. Each problem appends a warning.
void apply_overrides(const CliOptions& cli, Config& cfg, const std::vector<Theme>& themes,
                     std::vector<std::string>& warnings);

}  // namespace gp
