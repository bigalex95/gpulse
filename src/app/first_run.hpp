#pragma once

#include "app/cli.hpp"

namespace gp {

enum class Startup { Monitor, WizardThenMonitor, DefaultsThenMonitor };

// What a plain monitor launch does first (help/version/shortcut/--print-config-path and the
// "config" subcommand are handled before this in main). With a known config path that has
// no file yet and no --demo: the setup wizard on an interactive terminal, otherwise write
// the defaults. An existing config, --demo or an unknown config location (cfg_path_empty)
// go straight to the monitor. --theme etc. do not skip the first run.
Startup decide_startup(const CliOptions& cli, bool cfg_path_empty, bool cfg_exists,
                       bool interactive);

}  // namespace gp
