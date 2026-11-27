#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "app/input.hpp"
#include "config/config.hpp"
#include "ui/options.hpp"
#include "ui/panels.hpp"

namespace {

using gp::Config;
using gp::Effect;
using gp::Key;
using gp::KeyEvent;
using gp::PanelId;
using gp::UiState;

const std::vector<std::string> kThemes{"aurora", "btop", "nord"};

KeyEvent ch(char32_t c) { return {Key::Char, c}; }

bool has(const std::vector<Effect>& fx, Effect e) {
    return std::find(fx.begin(), fx.end(), e) != fx.end();
}

bool shown(const Config& cfg, PanelId id) { return cfg.visible[static_cast<std::size_t>(id)]; }

}  // namespace

TEST_CASE("apply_key: digit toggles the panel and saves") {
    Config cfg;
    UiState ui;
    const auto fx = gp::apply_key(ch('3'), cfg, ui, kThemes);
    CHECK_FALSE(shown(cfg, PanelId::Mem));
    CHECK(has(fx, Effect::SaveConfig));
    CHECK(shown(cfg, PanelId::Cpu));
    gp::apply_key(ch('3'), cfg, ui, kThemes);
    CHECK(shown(cfg, PanelId::Mem));
    gp::apply_key(ch('5'), cfg, ui, kThemes);
    CHECK_FALSE(shown(cfg, PanelId::Procs));
}

TEST_CASE("apply_key: the last visible panel cannot be hidden") {
    Config cfg;
    UiState ui;
    for (char c : {'1', '2', '3', '4'}) gp::apply_key(ch(c), cfg, ui, kThemes);
    REQUIRE(shown(cfg, PanelId::Procs));
    const auto fx = gp::apply_key(ch('5'), cfg, ui, kThemes);
    CHECK(shown(cfg, PanelId::Procs));
    CHECK_FALSE(has(fx, Effect::SaveConfig));

    // Same guard through the options rows.
    gp::apply_key(ch('o'), cfg, ui, kThemes);
    for (int i = 0; i < gp::kOptPanelFirst + 4; ++i) gp::apply_key({Key::Down}, cfg, ui, kThemes);
    REQUIRE(ui.options_row == gp::kOptPanelFirst + 4);
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(shown(cfg, PanelId::Procs));
    // Showing another panel through the options is allowed.
    gp::apply_key({Key::Up}, cfg, ui, kThemes);
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    CHECK(shown(cfg, PanelId::Io));
}

TEST_CASE("apply_key: interval bounds") {
    Config cfg;
    UiState ui;
    cfg.interval_ms = 250;
    gp::apply_key(ch('+'), cfg, ui, kThemes);
    CHECK(cfg.interval_ms == 250);
    cfg.interval_ms = 5000;
    gp::apply_key(ch('-'), cfg, ui, kThemes);
    CHECK(cfg.interval_ms == 5000);

    cfg.interval_ms = 1000;
    auto fx = gp::apply_key(ch('+'), cfg, ui, kThemes);
    CHECK(cfg.interval_ms == 750);
    CHECK(has(fx, Effect::RestartTimer));
    CHECK(has(fx, Effect::SaveConfig));
    fx = gp::apply_key(ch('-'), cfg, ui, kThemes);
    CHECK(cfg.interval_ms == 1000);
    CHECK(has(fx, Effect::RestartTimer));
    gp::apply_key(ch('='), cfg, ui, kThemes);  // unshifted '+'
    CHECK(cfg.interval_ms == 750);
}

TEST_CASE("apply_key: t cycles the themes") {
    Config cfg;
    UiState ui;
    REQUIRE(cfg.theme == "aurora");
    auto fx = gp::apply_key(ch('t'), cfg, ui, kThemes);
    CHECK(cfg.theme == "btop");
    CHECK(has(fx, Effect::SaveConfig));
    gp::apply_key(ch('t'), cfg, ui, kThemes);
    CHECK(cfg.theme == "nord");
    gp::apply_key(ch('t'), cfg, ui, kThemes);
    CHECK(cfg.theme == "aurora");
}

TEST_CASE("apply_key: options menu changes the theme") {
    Config cfg;
    UiState ui;
    gp::apply_key(ch('o'), cfg, ui, kThemes);
    CHECK(ui.options_open);
    CHECK(ui.options_row == gp::kOptTheme);
    auto fx = gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.theme == "btop");
    CHECK(has(fx, Effect::SaveConfig));
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    CHECK(cfg.theme == "nord");
    // While open, dashboard keys do not apply.
    gp::apply_key(ch('3'), cfg, ui, kThemes);
    CHECK(shown(cfg, PanelId::Mem));
    gp::apply_key({Key::Esc}, cfg, ui, kThemes);
    CHECK_FALSE(ui.options_open);
    gp::apply_key(ch('o'), cfg, ui, kThemes);
    gp::apply_key(ch('o'), cfg, ui, kThemes);
    CHECK_FALSE(ui.options_open);
}

TEST_CASE("apply_key: options rows") {
    Config cfg;
    UiState ui;
    ui.gpu_count = 2;
    gp::apply_key(ch('o'), cfg, ui, kThemes);
    gp::apply_key({Key::Up}, cfg, ui, kThemes);
    CHECK(ui.options_row == 0);
    for (int i = 0; i < 20; ++i) gp::apply_key({Key::Down}, cfg, ui, kThemes);
    CHECK(ui.options_row == gp::kOptRowCount - 1);

    ui.options_row = gp::kOptInterval;
    auto fx = gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.interval_ms == 1250);
    CHECK(has(fx, Effect::RestartTimer));
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    CHECK(cfg.interval_ms == 1000);

    ui.options_row = gp::kOptGraph;
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.graph_style == Config::GraphStyle::Block);

    ui.options_row = gp::kOptTemp;
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    CHECK(cfg.temp_unit == Config::TempUnit::F);

    ui.options_row = gp::kOptGpu;
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.gpu == "0");
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.gpu == "1");
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.gpu == "auto");
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    CHECK(cfg.gpu == "1");

    ui.options_row = gp::kOptFontSize;
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.font_size == 11);
    cfg.font_size = 32;
    gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK(cfg.font_size == 32);
    cfg.font_size = 6;
    gp::apply_key({Key::Left}, cfg, ui, kThemes);
    CHECK(cfg.font_size == 6);

    ui.options_row = gp::kOptPanelFirst + 1;
    fx = gp::apply_key({Key::Right}, cfg, ui, kThemes);
    CHECK_FALSE(shown(cfg, PanelId::Gpu));
    CHECK(has(fx, Effect::SaveConfig));

    const auto lines = gp::option_lines(cfg);
    REQUIRE(lines.size() == static_cast<std::size_t>(gp::kOptRowCount));
    CHECK(lines[gp::kOptTheme].value == "aurora");
    CHECK(lines[gp::kOptGpu].value == "1");
}

TEST_CASE("merge_changes: saves only what the key changed") {
    Config disk;  // on-disk: aurora, 1000 ms
    Config live = disk;
    live.theme = "btop";      // --theme btop (this run only)
    live.interval_ms = 250;   // --interval 250 (this run only)
    UiState ui;

    Config before = live;
    auto fx = gp::apply_key(ch('3'), live, ui, kThemes);
    REQUIRE(has(fx, Effect::SaveConfig));
    disk = gp::merge_changes(disk, before, live);
    CHECK_FALSE(shown(disk, PanelId::Mem));
    CHECK(disk.theme == "aurora");
    CHECK(disk.interval_ms == 1000);

    // A setting the user does change in-app is taken from the live config.
    before = live;
    gp::apply_key(ch('-'), live, ui, kThemes);
    disk = gp::merge_changes(disk, before, live);
    CHECK(disk.interval_ms == 500);
    CHECK(disk.theme == "aurora");
    before = live;
    gp::apply_key(ch('t'), live, ui, kThemes);
    disk = gp::merge_changes(disk, before, live);
    CHECK(disk.theme == "nord");
    CHECK_FALSE(shown(disk, PanelId::Mem));
}

TEST_CASE("apply_key: quit, selection and unknown keys") {
    Config cfg;
    UiState ui;
    CHECK(has(gp::apply_key(ch('q'), cfg, ui, kThemes), Effect::Quit));
    CHECK(has(gp::apply_key({Key::Esc}, cfg, ui, kThemes), Effect::Quit));

    gp::apply_key({Key::Up}, cfg, ui, kThemes);
    CHECK(ui.selected_proc == 0);
    for (int i = 0; i < 50; ++i) gp::apply_key({Key::Down}, cfg, ui, kThemes);
    CHECK(ui.selected_proc == 50);  // the procs panel clamps at draw time

    const Config before = cfg;
    CHECK(gp::apply_key(ch('x'), cfg, ui, kThemes).empty());
    CHECK(gp::apply_key({Key::Other}, cfg, ui, kThemes).empty());
    CHECK(cfg == before);
}
