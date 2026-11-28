#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "app/wizard.hpp"
#include "config/config.hpp"

using gp::Config;
using gp::WizardKey;
using gp::WizardStep;

namespace {
const std::vector<std::string> kNames{"aurora", "btop", "nord"};

std::size_t find_choice(const std::vector<std::string>& v, const std::string& s) {
    for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i] == s) return i;
    return v.size();
}
}  // namespace

TEST_CASE("wizard: steps per platform") {
    using S = WizardStep;
    CHECK(gp::make_wizard({}, false).steps ==
          std::vector<S>{S::Theme, S::Interval, S::TempUnit, S::Graph, S::Summary});
    CHECK(gp::make_wizard({}, true).steps ==
          std::vector<S>{S::Theme, S::Interval, S::TempUnit, S::Graph, S::FontSize, S::Summary});
}

TEST_CASE("wizard: theme cycles and wraps") {
    auto s = gp::make_wizard({}, false);
    CHECK(gp::wizard_choices(s, kNames) == kNames);
    CHECK(gp::wizard_selected(s, kNames) == 0);
    gp::wizard_key(s, WizardKey::Next, kNames);
    CHECK(s.cfg.theme == "btop");
    CHECK(gp::wizard_selected(s, kNames) == 1);

    auto s2 = gp::make_wizard({}, false);
    gp::wizard_key(s2, WizardKey::Prev, kNames);
    CHECK(s2.cfg.theme == "nord");
}

TEST_CASE("wizard: unknown theme selects first and Next does not crash") {
    Config c;
    c.theme = "gone";
    auto s = gp::make_wizard(c, false);
    CHECK(gp::wizard_selected(s, kNames) == 0);
    gp::wizard_key(s, WizardKey::Next, kNames);
    CHECK(s.cfg.theme == "btop");
}

TEST_CASE("wizard: interval choices") {
    auto s = gp::make_wizard({}, false);
    gp::wizard_key(s, WizardKey::Enter, kNames);
    REQUIRE(s.steps[s.index] == WizardStep::Interval);
    CHECK(gp::wizard_choices(s, kNames) ==
          std::vector<std::string>{"250 ms", "500 ms", "1000 ms", "2000 ms", "5000 ms"});
    CHECK(gp::wizard_selected(s, kNames) == 2);
    gp::wizard_key(s, WizardKey::Next, kNames);
    CHECK(s.cfg.interval_ms == 2000);
    gp::wizard_key(s, WizardKey::Next, kNames);
    gp::wizard_key(s, WizardKey::Next, kNames);
    CHECK(s.cfg.interval_ms == 250);  // wraps
}

TEST_CASE("wizard: custom interval inserted in order") {
    Config c;
    c.interval_ms = 750;
    auto s = gp::make_wizard(c, false);
    gp::wizard_key(s, WizardKey::Enter, kNames);
    const auto ch = gp::wizard_choices(s, kNames);
    CHECK(ch == std::vector<std::string>{"250 ms", "500 ms", "750 ms", "1000 ms", "2000 ms",
                                         "5000 ms"});
    CHECK(gp::wizard_selected(s, kNames) == 2);
}

TEST_CASE("wizard: temp unit and graph style choices") {
    auto s = gp::make_wizard({}, false);
    gp::wizard_key(s, WizardKey::Enter, kNames);
    gp::wizard_key(s, WizardKey::Enter, kNames);
    REQUIRE(s.steps[s.index] == WizardStep::TempUnit);
    CHECK(gp::wizard_choices(s, kNames).size() == 2);
    CHECK(gp::wizard_selected(s, kNames) == 0);
    gp::wizard_key(s, WizardKey::Next, kNames);
    CHECK(s.cfg.temp_unit == Config::TempUnit::F);
    CHECK(gp::wizard_selected(s, kNames) == 1);

    gp::wizard_key(s, WizardKey::Enter, kNames);
    REQUIRE(s.steps[s.index] == WizardStep::Graph);
    CHECK(gp::wizard_choices(s, kNames).size() == 2);
    gp::wizard_key(s, WizardKey::Prev, kNames);
    CHECK(s.cfg.graph_style == Config::GraphStyle::Block);
}

TEST_CASE("wizard: font size choices include current value in order") {
    Config c;
    c.font_size = 11;
    auto s = gp::make_wizard(c, true);
    while (s.steps[s.index] != WizardStep::FontSize) gp::wizard_key(s, WizardKey::Enter, kNames);
    const auto ch = gp::wizard_choices(s, kNames);
    const auto i11 = find_choice(ch, "11");
    REQUIRE(i11 < ch.size());
    REQUIRE(i11 > 0);
    REQUIRE(i11 + 1 < ch.size());
    CHECK(ch[i11 - 1] == "10");
    CHECK(ch[i11 + 1] == "12");
    CHECK(gp::wizard_selected(s, kNames) == i11);
    gp::wizard_key(s, WizardKey::Next, kNames);
    CHECK(s.cfg.font_size == 12);
}

TEST_CASE("wizard: Enter to done, Back to cancel") {
    for (bool win : {false, true}) {
        auto s = gp::make_wizard({}, win);
        for (std::size_t i = 0; i + 1 < s.steps.size(); ++i)
            gp::wizard_key(s, WizardKey::Enter, kNames);
        CHECK(s.steps[s.index] == WizardStep::Summary);
        CHECK_FALSE(s.done);
        gp::wizard_key(s, WizardKey::Enter, kNames);
        CHECK(s.done);
        CHECK_FALSE(s.cancelled);
    }
    auto s = gp::make_wizard({}, false);
    gp::wizard_key(s, WizardKey::Enter, kNames);
    gp::wizard_key(s, WizardKey::Back, kNames);
    CHECK(s.index == 0);
    CHECK_FALSE(s.cancelled);
    gp::wizard_key(s, WizardKey::Back, kNames);
    CHECK(s.cancelled);
    CHECK_FALSE(s.done);
}

TEST_CASE("wizard: never touches visible, panel_order, gpu") {
    Config c;
    c.visible = {true, false, true, false, true};
    c.panel_order = {gp::PanelId::Procs, gp::PanelId::Cpu};
    c.gpu = "1";
    auto s = gp::make_wizard(c, true);
    const WizardKey seq[] = {WizardKey::Next, WizardKey::Prev,  WizardKey::Next, WizardKey::Enter,
                             WizardKey::Next, WizardKey::Enter, WizardKey::Prev, WizardKey::Enter,
                             WizardKey::Next, WizardKey::Back,  WizardKey::Next, WizardKey::Enter,
                             WizardKey::Enter, WizardKey::Next, WizardKey::Prev, WizardKey::Enter};
    for (WizardKey k : seq) {
        gp::wizard_key(s, k, kNames);
        CHECK(s.cfg.visible == c.visible);
        CHECK(s.cfg.panel_order == c.panel_order);
        CHECK(s.cfg.gpu == c.gpu);
    }
}

TEST_CASE("wizard: summary lists only wizard fields") {
    Config c;
    c.interval_ms = 2000;
    auto s = gp::make_wizard(c, false);
    auto sum = gp::wizard_summary(s);
    REQUIRE(sum.size() == 4);
    CHECK(sum[0].label == "theme");
    CHECK(sum[0].value == "aurora");
    CHECK(sum[1].label == "interval");
    CHECK(sum[1].value == "2000 ms");
    CHECK(sum[2].label == "temp unit");
    CHECK(sum[3].label == "graph style");

    auto sw = gp::wizard_summary(gp::make_wizard(c, true));
    REQUIRE(sw.size() == 5);
    CHECK(sw[4].label == "font size");
    CHECK(sw[4].value == "10");
}

TEST_CASE("wizard: should_save") {
    auto s = gp::make_wizard({}, false);
    s.done = true;
    CHECK(gp::wizard_should_save(s, false));
    CHECK(gp::wizard_should_save(s, true));
    s.done = false;
    s.cancelled = true;
    CHECK(gp::wizard_should_save(s, true));
    CHECK_FALSE(gp::wizard_should_save(s, false));
    s.cancelled = false;
    CHECK_FALSE(gp::wizard_should_save(s, false));
    // Ctrl+C / signal: a first run still saves (defaults), `gpulse config` does not.
    s.interrupted = true;
    CHECK(gp::wizard_should_save(s, true));
    CHECK_FALSE(gp::wizard_should_save(s, false));
}

TEST_CASE("wizard: keys are ignored once interrupted") {
    auto s = gp::make_wizard({}, false);
    s.interrupted = true;
    gp::wizard_key(s, WizardKey::Enter, kNames);
    CHECK(s.index == 0);
    CHECK_FALSE(s.done);
}

TEST_CASE("wizard: save config and exit code") {
    Config start;
    start.theme = "aurora";
    auto s = gp::make_wizard(start, false);
    s.cfg.theme = "nord";
    s.cancelled = true;
    CHECK(gp::wizard_save_config(s, start).theme == "nord");
    s.cancelled = false;
    s.interrupted = true;  // an interrupted run saves what it started from
    CHECK(gp::wizard_save_config(s, start).theme == "aurora");

    CHECK(gp::wizard_exit_code(s, true) == gp::kExitInterrupted);
    CHECK(gp::wizard_exit_code(s, false) == gp::kExitInterrupted);
    CHECK(gp::kExitInterrupted == 130);
    s.interrupted = false;
    CHECK(gp::wizard_exit_code(s, true) == 0);
    CHECK(gp::wizard_exit_code(s, false) == 1);
}
