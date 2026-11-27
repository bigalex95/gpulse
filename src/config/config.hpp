#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "core/panel_id.hpp"

namespace gp {

struct Config {
    std::string theme = "aurora";
    int interval_ms = 1000;  // 250-5000
    std::array<bool, 5> visible{true, true, true, true, true};  // indexed by PanelId
    std::vector<PanelId> panel_order{PanelId::Cpu, PanelId::Gpu, PanelId::Mem, PanelId::Io,
                                     PanelId::Procs};
    enum class GraphStyle { Braille, Block } graph_style = GraphStyle::Braille;
    enum class TempUnit { C, F } temp_unit = TempUnit::C;
    std::string gpu = "auto";
    int font_size = 10;  // 6-32

    bool operator==(const Config&) const = default;
};

struct ConfigLoad {
    Config cfg;
    std::vector<std::string> warnings;
};

// Parses "key = value" lines ('#' starts a comment line, a leading UTF-8 BOM is
// skipped). Keys: theme interval_ms shown_panels panel_order graph_style temp_unit
// gpu font_size. Invalid values keep the default and add a warning of the form
// "<key>: <value> <problem>, using <default>". Unknown keys are ignored silently.
ConfigLoad parse_config(std::string_view text);

// Rewrites known keys of `original_text` in place, keeps comments, unknown keys and
// line order, and appends missing keys (each with a one-line comment above).
std::string write_config(const Config& cfg, std::string_view original_text);

// Missing file -> defaults, no warning.
ConfigLoad load_config_file(const std::filesystem::path& file);

// Creates the parent directory, merges into the existing file (if any) via
// write_config and writes atomically (temp file + rename). False on any failure.
bool save_config_file(const std::filesystem::path& file, const Config& cfg);

}  // namespace gp
