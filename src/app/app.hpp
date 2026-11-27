#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "app/sampler.hpp"
#include "config/config.hpp"
#include "core/snapshot.hpp"
#include "ui/theme.hpp"

namespace gp {

// Fullscreen FTXUI loop. A custom ftxui::Node paints the dashboard through a
// Painter and copies its cells into the FTXUI screen. A background Sampler runs
// `source` every cfg.interval_ms and posts a private
// ftxui::Event::Special("gpulse-tick") after each sample; on that event the UI
// thread takes the newest snapshot, pushes it into the History and redraws.
// Settings changed in-app are written to `cfg_path`. `themes` empty -> built-in
// themes; `warnings` go to the footer. `on_disk` is the Config as loaded from the
// file (before CLI overrides and fallbacks; nullopt -> cfg): a save writes it plus
// only the settings changed in-app. Ctrl+C ends the loop normally. Returns the
// process exit code; the sampler thread is joined before returning. Before the
// first frame it waits up to `first_wait` for the first sample (0: draw at once,
// empty until the first sample arrives).
int run_app(Config cfg, std::filesystem::path cfg_path, Sampler::Source source,
            std::vector<Theme> themes = {}, std::vector<std::string> warnings = {},
            std::optional<Config> on_disk = {},
            std::chrono::milliseconds first_wait = std::chrono::milliseconds(100));

}  // namespace gp
