#pragma once

#include <string>
#include <vector>

#include "config/config.hpp"
#include "ui/panels.hpp"

namespace gp {

enum class Key { Char, Up, Down, Left, Right, Enter, Esc, Other };

struct KeyEvent {
    Key key;
    char32_t ch = 0;  // set when key == Char
};

enum class Effect { None, Redraw, Quit, SaveConfig, RestartTimer };

// Applies one key press to the settings and UI state (pure; no I/O).
// Dashboard: 1-5 toggle cpu gpu mem io procs, t next theme, +/= interval -250,
// - interval +250, Up/Down select process, o open options, q/Esc quit.
// Options open: Up/Down move row, Left/Right change value, Esc/o close.
// Never hides the last visible panel. Settings changes return SaveConfig (and
// RestartTimer for the interval); an unhandled key returns an empty vector.
std::vector<Effect> apply_key(const KeyEvent& ev, Config& cfg, UiState& ui,
                              const std::vector<std::string>& theme_names);

// Returns `disk` with every field that differs between `before` and `after` taken
// from `after`. Used for SaveConfig so one-run CLI overrides and fallbacks held in
// the live Config are not written unless the user changed that setting.
Config merge_changes(Config disk, const Config& before, const Config& after);

}  // namespace gp
