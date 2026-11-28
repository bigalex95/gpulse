#include "app/wizard.hpp"

#include <algorithm>

namespace gp {

namespace {

constexpr int kIntervals[] = {250, 500, 1000, 2000, 5000};
constexpr int kFontSizes[] = {8, 10, 12, 14, 16, 18, 20};

// Presets plus `current` inserted in order when absent.
template <std::size_t N>
std::vector<int> with_current(const int (&presets)[N], int current) {
    std::vector<int> v(presets, presets + N);
    const auto it = std::lower_bound(v.begin(), v.end(), current);
    if (it == v.end() || *it != current) v.insert(it, current);
    return v;
}

std::size_t index_of(const std::vector<int>& v, int x) {
    const auto it = std::find(v.begin(), v.end(), x);
    return it == v.end() ? 0 : static_cast<std::size_t>(it - v.begin());
}

WizardStep current(const WizardState& s) {
    return s.index < s.steps.size() ? s.steps[s.index] : WizardStep::Summary;
}

std::size_t step_wrap(std::size_t i, std::size_t n, bool next) {
    return next ? (i + 1) % n : (i + n - 1) % n;
}

void cycle(WizardState& s, bool next, const std::vector<std::string>& theme_names) {
    Config& c = s.cfg;
    switch (current(s)) {
    case WizardStep::Theme: {
        if (theme_names.empty()) return;
        const auto it = std::find(theme_names.begin(), theme_names.end(), c.theme);
        // Unknown theme: selection shows index 0, so Next lands on 1 and Prev on the last.
        const std::size_t i = it == theme_names.end()
                                  ? 0
                                  : static_cast<std::size_t>(it - theme_names.begin());
        c.theme = theme_names[step_wrap(i, theme_names.size(), next)];
        return;
    }
    case WizardStep::Interval: {
        const auto v = with_current(kIntervals, c.interval_ms);
        c.interval_ms = v[step_wrap(index_of(v, c.interval_ms), v.size(), next)];
        return;
    }
    case WizardStep::FontSize: {
        const auto v = with_current(kFontSizes, c.font_size);
        c.font_size = v[step_wrap(index_of(v, c.font_size), v.size(), next)];
        return;
    }
    case WizardStep::TempUnit:
        c.temp_unit = c.temp_unit == Config::TempUnit::C ? Config::TempUnit::F : Config::TempUnit::C;
        return;
    case WizardStep::Graph:
        c.graph_style = c.graph_style == Config::GraphStyle::Braille ? Config::GraphStyle::Block
                                                                     : Config::GraphStyle::Braille;
        return;
    case WizardStep::Summary:
        return;
    }
}

}  // namespace

WizardState make_wizard(Config start, bool windows) {
    WizardState s;
    s.cfg = std::move(start);
    s.steps = {WizardStep::Theme, WizardStep::Interval, WizardStep::TempUnit, WizardStep::Graph};
    if (windows) s.steps.push_back(WizardStep::FontSize);
    s.steps.push_back(WizardStep::Summary);
    return s;
}

void wizard_key(WizardState& s, WizardKey k, const std::vector<std::string>& theme_names) {
    if (s.done || s.cancelled || s.interrupted) return;
    switch (k) {
    case WizardKey::Prev:
    case WizardKey::Next:
        cycle(s, k == WizardKey::Next, theme_names);
        return;
    case WizardKey::Enter:
        if (current(s) == WizardStep::Summary)
            s.done = true;
        else
            ++s.index;
        return;
    case WizardKey::Back:
        if (s.index == 0)
            s.cancelled = true;
        else
            --s.index;
        return;
    }
}

std::vector<std::string> wizard_choices(const WizardState& s,
                                        const std::vector<std::string>& theme_names) {
    std::vector<std::string> out;
    switch (current(s)) {
    case WizardStep::Theme:
        return theme_names;
    case WizardStep::Interval:
        for (int ms : with_current(kIntervals, s.cfg.interval_ms))
            out.push_back(std::to_string(ms) + " ms");
        return out;
    case WizardStep::FontSize:
        for (int pt : with_current(kFontSizes, s.cfg.font_size)) out.push_back(std::to_string(pt));
        return out;
    case WizardStep::TempUnit:
        return {"Celsius (°C)", "Fahrenheit (°F)"};
    case WizardStep::Graph:
        return {"braille", "block"};
    case WizardStep::Summary:
        return out;
    }
    return out;
}

std::size_t wizard_selected(const WizardState& s, const std::vector<std::string>& theme_names) {
    const Config& c = s.cfg;
    switch (current(s)) {
    case WizardStep::Theme: {
        const auto it = std::find(theme_names.begin(), theme_names.end(), c.theme);
        return it == theme_names.end() ? 0 : static_cast<std::size_t>(it - theme_names.begin());
    }
    case WizardStep::Interval:
        return index_of(with_current(kIntervals, c.interval_ms), c.interval_ms);
    case WizardStep::FontSize:
        return index_of(with_current(kFontSizes, c.font_size), c.font_size);
    case WizardStep::TempUnit:
        return c.temp_unit == Config::TempUnit::C ? 0 : 1;
    case WizardStep::Graph:
        return c.graph_style == Config::GraphStyle::Braille ? 0 : 1;
    case WizardStep::Summary:
        return 0;
    }
    return 0;
}

std::vector<OptionLine> wizard_summary(const WizardState& s) {
    const auto all = option_lines(s.cfg);
    std::vector<OptionLine> out;
    for (WizardStep st : s.steps) {
        int row = -1;
        switch (st) {
        case WizardStep::Theme: row = kOptTheme; break;
        case WizardStep::Interval: row = kOptInterval; break;
        case WizardStep::TempUnit: row = kOptTemp; break;
        case WizardStep::Graph: row = kOptGraph; break;
        case WizardStep::FontSize: row = kOptFontSize; break;
        case WizardStep::Summary: break;
        }
        if (row >= 0) out.push_back(all[static_cast<std::size_t>(row)]);
    }
    return out;
}

bool wizard_should_save(const WizardState& s, bool first_run) {
    return s.done || ((s.cancelled || s.interrupted) && first_run);
}

const Config& wizard_save_config(const WizardState& s, const Config& start) {
    return s.interrupted ? start : s.cfg;
}

int wizard_exit_code(const WizardState& s, bool ok) {
    if (s.interrupted) return kExitInterrupted;
    return ok ? 0 : 1;
}

}  // namespace gp
