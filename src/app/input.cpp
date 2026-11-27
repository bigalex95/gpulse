#include "app/input.hpp"

#include <algorithm>
#include <charconv>

#include "ui/options.hpp"

namespace gp {

namespace {

constexpr int kIntervalMin = 250, kIntervalMax = 5000, kIntervalStep = 250;
constexpr int kFontMin = 6, kFontMax = 32;

using Fx = std::vector<Effect>;

const Fx kSaved{Effect::Redraw, Effect::SaveConfig};
const Fx kRedraw{Effect::Redraw};

int visible_count(const Config& cfg) {
    return static_cast<int>(std::count(cfg.visible.begin(), cfg.visible.end(), true));
}

// Flips panel `i`, refusing to hide the last visible one.
Fx toggle_panel(Config& cfg, std::size_t i) {
    if (cfg.visible[i] && visible_count(cfg) <= 1) return kRedraw;
    cfg.visible[i] = !cfg.visible[i];
    return kSaved;
}

Fx step_theme(Config& cfg, const std::vector<std::string>& names, int dir) {
    if (names.empty()) return kRedraw;
    const auto it = std::find(names.begin(), names.end(), cfg.theme);
    const int n = static_cast<int>(names.size());
    int idx = it == names.end() ? (dir > 0 ? -1 : 0) : static_cast<int>(it - names.begin());
    idx = ((idx + dir) % n + n) % n;
    if (names[static_cast<std::size_t>(idx)] == cfg.theme) return kRedraw;
    cfg.theme = names[static_cast<std::size_t>(idx)];
    return kSaved;
}

Fx step_interval(Config& cfg, int delta) {
    const int next = std::clamp(cfg.interval_ms + delta, kIntervalMin, kIntervalMax);
    if (next == cfg.interval_ms) return kRedraw;
    cfg.interval_ms = next;
    return {Effect::Redraw, Effect::RestartTimer, Effect::SaveConfig};
}

// "auto" -> -1, "<n>" -> n, anything else -> -1.
int gpu_index(const std::string& s) {
    int v = -1;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size() || v < 0) return -1;
    return v;
}

// Cycles auto, 0 .. gpu_count-1.
Fx step_gpu(Config& cfg, int gpu_count, int dir) {
    const int n = std::max(0, gpu_count) + 1;  // slot 0 = auto
    int slot = gpu_index(cfg.gpu) + 1;
    if (slot >= n) slot = 0;
    slot = ((slot + dir) % n + n) % n;
    const std::string next = slot == 0 ? std::string("auto") : std::to_string(slot - 1);
    if (next == cfg.gpu) return kRedraw;
    cfg.gpu = next;
    return kSaved;
}

Fx change_option(Config& cfg, const UiState& ui, const std::vector<std::string>& themes,
                 int dir) {
    switch (ui.options_row) {
        case kOptTheme: return step_theme(cfg, themes, dir);
        case kOptInterval: return step_interval(cfg, dir * kIntervalStep);
        case kOptGraph:
            cfg.graph_style = cfg.graph_style == Config::GraphStyle::Braille
                                  ? Config::GraphStyle::Block
                                  : Config::GraphStyle::Braille;
            return kSaved;
        case kOptTemp:
            cfg.temp_unit =
                cfg.temp_unit == Config::TempUnit::C ? Config::TempUnit::F : Config::TempUnit::C;
            return kSaved;
        case kOptGpu: return step_gpu(cfg, ui.gpu_count, dir);
        case kOptFontSize: {
            const int next = std::clamp(cfg.font_size + dir, kFontMin, kFontMax);
            if (next == cfg.font_size) return kRedraw;
            cfg.font_size = next;
            return kSaved;
        }
        default:
            if (ui.options_row >= kOptPanelFirst && ui.options_row < kOptRowCount)
                return toggle_panel(cfg, static_cast<std::size_t>(ui.options_row - kOptPanelFirst));
            return kRedraw;
    }
}

Fx options_key(const KeyEvent& ev, Config& cfg, UiState& ui,
               const std::vector<std::string>& themes) {
    switch (ev.key) {
        case Key::Up: ui.options_row = std::max(0, ui.options_row - 1); return kRedraw;
        case Key::Down: ui.options_row = std::min(kOptRowCount - 1, ui.options_row + 1); return kRedraw;
        case Key::Left: return change_option(cfg, ui, themes, -1);
        case Key::Right:
        case Key::Enter: return change_option(cfg, ui, themes, +1);
        case Key::Esc: ui.options_open = false; return kRedraw;
        case Key::Char:
            if (ev.ch == U'o' || ev.ch == U'O') {
                ui.options_open = false;
                return kRedraw;
            }
            if (ev.ch == U'q') return {Effect::Quit};
            return {};
        default: return {};
    }
}

}  // namespace

Config merge_changes(Config disk, const Config& before, const Config& after) {
    auto take = [&](auto member) {
        if (before.*member != after.*member) disk.*member = after.*member;
    };
    take(&Config::theme);
    take(&Config::interval_ms);
    take(&Config::visible);
    take(&Config::panel_order);
    take(&Config::graph_style);
    take(&Config::temp_unit);
    take(&Config::gpu);
    take(&Config::font_size);
    return disk;
}

std::vector<Effect> apply_key(const KeyEvent& ev, Config& cfg, UiState& ui,
                              const std::vector<std::string>& theme_names) {
    if (ui.options_open) return options_key(ev, cfg, ui, theme_names);

    switch (ev.key) {
        case Key::Up: ui.selected_proc = std::max(0, ui.selected_proc - 1); return kRedraw;
        case Key::Down: ++ui.selected_proc; return kRedraw;
        case Key::Esc: return {Effect::Quit};
        case Key::Char: break;
        default: return {};
    }

    const char32_t c = ev.ch;
    if (c >= U'1' && c <= U'5') return toggle_panel(cfg, static_cast<std::size_t>(c - U'1'));
    switch (c) {
        case U't': return step_theme(cfg, theme_names, +1);
        case U'+':
        case U'=': return step_interval(cfg, -kIntervalStep);
        case U'-': return step_interval(cfg, +kIntervalStep);
        case U'o':
            ui.options_open = true;
            ui.options_row = std::clamp(ui.options_row, 0, kOptRowCount - 1);
            return kRedraw;
        case U'q': return {Effect::Quit};
        default: return {};
    }
}

}  // namespace gp
