#include "app/first_run.hpp"

namespace gp {

Startup decide_startup(const CliOptions& cli, bool cfg_path_empty, bool cfg_exists,
                       bool interactive) {
    if (cfg_path_empty || cfg_exists || cli.demo) return Startup::Monitor;
    return interactive ? Startup::WizardThenMonitor : Startup::DefaultsThenMonitor;
}

}  // namespace gp
