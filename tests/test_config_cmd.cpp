#include <doctest/doctest.h>

#include "app/config_cmd.hpp"
#include "platform/launcher.hpp"

#include <string>
#include <vector>

#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>

TEST_CASE("config command: check_config_cmd") {
    using gp::ConfigCmdCheck;
    using gp::check_config_cmd;
    // No config location is reported before the terminal check.
    CHECK(check_config_cmd("", true) == ConfigCmdCheck::NoConfigDir);
    CHECK(check_config_cmd("", false) == ConfigCmdCheck::NoConfigDir);
    CHECK(check_config_cmd("a.conf", false) == ConfigCmdCheck::NotInteractive);
    CHECK(check_config_cmd("a.conf", true) == ConfigCmdCheck::Ok);
}

TEST_CASE("config command: check messages") {
    using gp::ConfigCmdCheck;
    CHECK(gp::config_cmd_error(ConfigCmdCheck::NoConfigDir) ==
          "config dir unavailable; use --config PATH");
    CHECK(gp::config_cmd_error(ConfigCmdCheck::NotInteractive) ==
          "gpulse config needs an interactive terminal");
    CHECK(gp::config_cmd_error(ConfigCmdCheck::Ok).empty());
}

namespace {
std::string frame(const gp::WizardState& s, const std::vector<std::string>& names, int w, int h) {
    auto screen = ftxui::Screen::Create(ftxui::Dimension::Fixed(w), ftxui::Dimension::Fixed(h));
    ftxui::Render(screen, gp::render_wizard(s, gp::builtin_themes().front(), names));
    return screen.ToString();
}
}  // namespace

TEST_CASE("config command: wizard frame") {
    const std::vector<std::string> names = {"aurora", "btop", "nord"};
    gp::WizardState s = gp::make_wizard(gp::Config{}, false);
    const std::string f = frame(s, names, 60, 20);
    CHECK(f.find("gpulse setup") != std::string::npos);
    CHECK(f.find("1/5") != std::string::npos);
    CHECK(f.find("nord") != std::string::npos);
    CHECK(f.find("Enter next") != std::string::npos);

    s.index = s.steps.size() - 1;  // summary
    const std::string sum = frame(s, names, 60, 20);
    CHECK(sum.find("5/5") != std::string::npos);
    CHECK(sum.find("Enter save") != std::string::npos);
}

TEST_CASE("config command: wizard frame survives tiny terminals and no themes") {
    gp::WizardState s = gp::make_wizard(gp::Config{}, true);
    for (int w : {0, 1, 3, 10})
        for (int h : {0, 1, 2, 5}) {
            CHECK_NOTHROW(frame(s, {}, w, h));
            CHECK_NOTHROW(frame(s, {"aurora"}, w, h));
        }
    CHECK(frame(s, {}, 40, 12).find("(none)") != std::string::npos);
}

#ifndef _WIN32
TEST_CASE("config command: no shortcut off Windows") {
    CHECK_FALSE(gp::shortcut_installed());
}
#endif
