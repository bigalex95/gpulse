#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "config/config.hpp"
#include "core/snapshot.hpp"
#include "ui/theme.hpp"

namespace gp {

// Fullscreen FTXUI loop. A custom ftxui::Node paints the dashboard through a
// Painter and copies its cells into the FTXUI screen; a timer thread posts
// a private ftxui::Event::Special("gpulse-tick") every cfg.interval_ms, and each tick calls sample(),
// pushes it into the History and redraws. Settings changed in-app are written to
// `cfg_path`. `themes` empty -> built-in themes; `warnings` go to the footer.
// `on_disk` is the Config as loaded from the file (before CLI overrides and
// fallbacks; nullopt -> cfg): a save writes it plus only the settings changed
// in-app. Ctrl+C ends the loop normally. Returns the process exit code; the timer
// thread is joined before returning.
int run_app(Config cfg, std::filesystem::path cfg_path, std::function<Snapshot()> sample,
            std::vector<Theme> themes = {}, std::vector<std::string> warnings = {},
            std::optional<Config> on_disk = {});

}  // namespace gp
