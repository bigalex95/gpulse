#include <doctest/doctest.h>

#include "app/cli.hpp"
#include "app/first_run.hpp"

TEST_CASE("first run: decide_startup") {
    using gp::Startup;
    using gp::decide_startup;
    const gp::CliOptions none{};

    // No config file yet: wizard on a terminal, defaults when piped/redirected.
    CHECK(decide_startup(none, false, false, true) == Startup::WizardThenMonitor);
    CHECK(decide_startup(none, false, false, false) == Startup::DefaultsThenMonitor);

    // Existing config: straight to the monitor.
    CHECK(decide_startup(none, false, true, true) == Startup::Monitor);
    CHECK(decide_startup(none, false, true, false) == Startup::Monitor);

    // --demo never writes a config or asks questions.
    gp::CliOptions demo;
    demo.demo = "work";
    CHECK(decide_startup(demo, false, false, true) == Startup::Monitor);

    // --theme alone does not skip the first-run wizard.
    gp::CliOptions theme;
    theme.theme = "nord";
    CHECK(decide_startup(theme, false, false, true) == Startup::WizardThenMonitor);

    // No known config location: nothing to write, run the monitor.
    CHECK(decide_startup(none, true, false, true) == Startup::Monitor);
    CHECK(decide_startup(none, true, false, false) == Startup::Monitor);
}
