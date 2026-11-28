#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "config/config.hpp"
#include "ui/options.hpp"

namespace gp {

// Pure model of the `gpulse config` setup wizard (no terminal). Rendered elsewhere.
// Edits only theme, interval_ms, temp_unit, graph_style and font_size.
enum class WizardStep { Theme, Interval, TempUnit, Graph, FontSize, Summary };
enum class WizardKey { Prev, Next, Enter, Back };  // Up/k, Down/j, Enter, Esc

struct WizardState {
    Config cfg;
    std::vector<WizardStep> steps;
    std::size_t index = 0;
    bool done = false, cancelled = false;
    bool interrupted = false;  // ended by Ctrl+C or SIGINT/SIGTERM (set by run_wizard)
};

// Exit code of a wizard run ended by Ctrl+C or a signal (128 + SIGINT, as shells use).
inline constexpr int kExitInterrupted = 130;

// Steps: Theme, Interval, TempUnit, Graph, [FontSize when windows], Summary.
WizardState make_wizard(Config start, bool windows);

// Prev/Next cycle the current step's choice (wrapping) and write it into cfg at once.
// Enter advances; Enter on Summary sets done. Back goes one step back; Back on the
// first step sets cancelled. No-op once done, cancelled or interrupted.
void wizard_key(WizardState& s, WizardKey k, const std::vector<std::string>& theme_names);

// Labels of the current step's choices (empty on Summary). Interval and font size
// include the current value, inserted in order, when it is not a preset.
std::vector<std::string> wizard_choices(const WizardState& s,
                                        const std::vector<std::string>& theme_names);

// Index into wizard_choices of the current value (0 when unknown or on Summary).
std::size_t wizard_selected(const WizardState& s, const std::vector<std::string>& theme_names);

// option_lines rows for the fields the wizard edits, in step order.
std::vector<OptionLine> wizard_summary(const WizardState& s);

// done || ((cancelled || interrupted) && first_run): a cancelled or interrupted first
// run still writes its config, so the wizard does not appear again.
bool wizard_should_save(const WizardState& s, bool first_run);

// Config to write when wizard_should_save: `start` (what the wizard began with, the
// defaults on a first run) when interrupted, else s.cfg.
const Config& wizard_save_config(const WizardState& s, const Config& start);

// Exit code of a wizard run: kExitInterrupted when interrupted (whether or not the save
// worked), else 0 when ok, 1 when not.
int wizard_exit_code(const WizardState& s, bool ok);

}  // namespace gp
