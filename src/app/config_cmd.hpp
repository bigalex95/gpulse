#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <ftxui/dom/elements.hpp>

#include "app/wizard.hpp"
#include "ui/theme.hpp"

namespace gp {

enum class ConfigCmdCheck { Ok, NoConfigDir, NotInteractive };

// Whether `gpulse config` can run: it needs a config location (cfg_path not empty,
// checked first) and an interactive terminal.
ConfigCmdCheck check_config_cmd(const std::filesystem::path& cfg_path, bool interactive);

// Message for a failed check (empty for Ok).
std::string config_cmd_error(ConfigCmdCheck c);

// Fullscreen FTXUI wizard drawn in the colors of the theme selected in s.cfg.theme
// (first theme when unknown). Up/k, Down/j, Enter, Esc drive wizard_key; Ctrl+C,
// SIGINT and SIGTERM set s.interrupted. Returns when s.done, s.cancelled or
// s.interrupted; true when done.
bool run_wizard(WizardState& s, const std::vector<Theme>& themes);

// One wizard frame (title, step n/N, choices or summary, key hints) in `th`'s colors.
// `names` may be empty (the theme step then shows "(none)").
ftxui::Element render_wizard(const WizardState& s, const Theme& th,
                             const std::vector<std::string>& names);

// `gpulse config`: loads cfg_path, runs the wizard and saves when wizard_should_save
// (printing "saved <path>", else "no changes"). On Windows a changed font size refreshes
// an installed Start-menu shortcut. An interrupted first run saves the config it loaded
// (the defaults). Returns wizard_exit_code: kExitInterrupted (130) when interrupted,
// else 0 when saved or cancelled, 1 on error.
int run_config_command(const std::filesystem::path& cfg_path, bool first_run);

}  // namespace gp
