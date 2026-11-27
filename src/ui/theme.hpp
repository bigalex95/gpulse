#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/color.hpp"

namespace gp {

struct Gradient {
    std::vector<Rgb> stops;
    Rgb at(double t) const;
};

struct Theme {
    std::string name;
    Rgb bg, fg, dim, faint, title, sel, accent;
    struct {
        Rgb cpu, gpu, mem, io, procs;
    } border;
    Gradient cpu, gpu, vram, mem, temp, pwr, net, net_up, disk;
    Rgb cache, nv, amd, intel;
};

// aurora, btop, nord (in that order). aurora is the fallback base for user themes.
const std::vector<Theme>& builtin_themes();

// Parses "key = value" lines ('#' starts a comment line). Missing or invalid keys
// inherit from aurora; problems are appended to `errors`. Returns nullopt only when
// no valid key was found at all.
std::optional<Theme> parse_theme(std::string_view text, std::string name,
                                 std::vector<std::string>& errors);

// Loads every *.theme file in `dir` (name = file stem). Missing dir -> empty.
// If `warnings` is given, it receives every per-file parse error plus a warning
// for each file skipped because it has no valid key.
std::vector<Theme> load_user_themes(const std::filesystem::path& dir,
                                    std::vector<std::string>* warnings = nullptr);

}  // namespace gp
