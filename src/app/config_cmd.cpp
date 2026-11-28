#include "app/config_cmd.hpp"

#include <algorithm>
#include <csignal>
#include <iostream>
#include <string>
#include <utility>

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/color.hpp>

#include "app/cli.hpp"
#include "app_info.hpp"
#include "config/config.hpp"
#include "config/paths.hpp"
#include "platform/launcher.hpp"
#include "platform/tty.hpp"

namespace gp {

namespace {

ftxui::Color col(Rgb c) { return ftxui::Color::RGB(c.r, c.g, c.b); }

std::string path_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

const char* step_title(WizardStep st) {
    switch (st) {
    case WizardStep::Theme: return "Theme";
    case WizardStep::Interval: return "Update interval";
    case WizardStep::TempUnit: return "Temperature unit";
    case WizardStep::Graph: return "Graph style";
    case WizardStep::FontSize: return "Font size";
    case WizardStep::Summary: return "Summary";
    }
    return "";
}

void ignore_signal(int) {}

// Installs ignore_signal for `sig` and restores the previous handler on scope exit, so
// FTXUI's re-raise of a recorded SIGINT/SIGTERM after Loop() does not kill the process.
class SignalGuard {
public:
    explicit SignalGuard(int sig) : sig_(sig), old_(std::signal(sig, ignore_signal)) {}
    ~SignalGuard() {
        if (old_ != SIG_ERR) std::signal(sig_, old_);
    }
    SignalGuard(const SignalGuard&) = delete;
    SignalGuard& operator=(const SignalGuard&) = delete;

private:
    int sig_;
    void (*old_)(int);
};

}  // namespace

ftxui::Element render_wizard(const WizardState& s, const Theme& th,
                             const std::vector<std::string>& names) {
    using namespace ftxui;
    const WizardStep st = s.index < s.steps.size() ? s.steps[s.index] : WizardStep::Summary;
    const std::string pos = std::to_string(std::min(s.index + 1, s.steps.size())) + "/" +
                            std::to_string(s.steps.size());

    Elements rows;
    if (st == WizardStep::Summary) {
        for (const OptionLine& l : wizard_summary(s))
            rows.push_back(hbox({text("  " + l.label) | color(col(th.dim)) |
                                     size(WIDTH, GREATER_THAN, 20),
                                 text(l.value) | color(col(th.fg))}));
    } else {
        const auto choices = wizard_choices(s, names);
        const std::size_t sel = wizard_selected(s, names);  // may be 0 for an empty list
        for (std::size_t i = 0; i < choices.size(); ++i) {
            if (i == sel)
                rows.push_back(text("> " + choices[i] + " ") | bold | color(col(th.accent)) |
                               bgcolor(col(th.sel)) | focus);
            else
                rows.push_back(text("  " + choices[i]) | color(col(th.fg)));
        }
        if (choices.empty()) rows.push_back(text("  (none)") | color(col(th.faint)));
    }

    const std::string hints =
        st == WizardStep::Summary ? "Enter save · Esc back" : "↑↓ choose · Enter next · Esc back";
    return vbox({
               hbox({text(std::string(kAppName) + " setup") | bold | color(col(th.title)),
                     filler(), text(pos) | color(col(th.dim))}),
               text(step_title(st)) | color(col(th.accent)),
               separator() | color(col(th.faint)),
               vbox(std::move(rows)) | vscroll_indicator | yframe | flex,
               separator() | color(col(th.faint)),
               text(hints) | color(col(th.dim)),
           }) |
           color(col(th.fg)) | bgcolor(col(th.bg));
}

ConfigCmdCheck check_config_cmd(const std::filesystem::path& cfg_path, bool interactive) {
    if (cfg_path.empty()) return ConfigCmdCheck::NoConfigDir;
    if (!interactive) return ConfigCmdCheck::NotInteractive;
    return ConfigCmdCheck::Ok;
}

std::string config_cmd_error(ConfigCmdCheck c) {
    switch (c) {
    case ConfigCmdCheck::NoConfigDir: return "config dir unavailable; use --config PATH";
    case ConfigCmdCheck::NotInteractive: return "gpulse config needs an interactive terminal";
    case ConfigCmdCheck::Ok: return {};
    }
    return {};
}

bool run_wizard(WizardState& s, const std::vector<Theme>& themes_in) {
    const std::vector<Theme>& themes = themes_in.empty() ? builtin_themes() : themes_in;
    std::vector<std::string> names;
    for (const Theme& t : themes) names.push_back(t.name);
    auto theme_of = [&]() -> const Theme& {
        for (const Theme& t : themes)
            if (t.name == s.cfg.theme) return t;
        return themes.front();
    };

    auto screen = ftxui::ScreenInteractive::Fullscreen();
    screen.TrackMouse(false);
    screen.ForceHandleCtrlC(false);  // Ctrl+C cancels through the wizard instead

    auto renderer = ftxui::Renderer([&] { return render_wizard(s, theme_of(), names); });
    auto root = ftxui::CatchEvent(renderer, [&](ftxui::Event e) {
        using ftxui::Event;
        if (e == Event::CtrlC) {
            s.interrupted = true;
        } else if (e == Event::ArrowUp || e == Event::Character('k')) {
            wizard_key(s, WizardKey::Prev, names);
        } else if (e == Event::ArrowDown || e == Event::Character('j')) {
            wizard_key(s, WizardKey::Next, names);
        } else if (e == Event::Return) {
            wizard_key(s, WizardKey::Enter, names);
        } else if (e == Event::Escape) {
            wizard_key(s, WizardKey::Back, names);
        } else {
            return false;
        }
        if (s.done || s.cancelled || s.interrupted) screen.Exit();
        return true;
    });

    const SignalGuard sigint(SIGINT), sigterm(SIGTERM);
    screen.Loop(root);
    if (!s.done && !s.cancelled) s.interrupted = true;  // loop ended by a signal
    return s.done;
}

int run_config_command(const std::filesystem::path& cfg_path, bool first_run) {
    const ConfigCmdCheck chk = check_config_cmd(cfg_path, is_interactive_terminal());
    if (chk != ConfigCmdCheck::Ok) {
        std::cerr << kAppName << ": " << config_cmd_error(chk) << '\n';
        return 1;
    }

    ConfigLoad load = load_config_file(cfg_path);
    std::vector<std::string> warnings = std::move(load.warnings);
    const std::filesystem::path dir = config_dir();
    const std::vector<Theme> themes = merge_themes(
        dir.empty() ? std::vector<Theme>{} : load_user_themes(dir / "themes", &warnings));

    const int old_font = load.cfg.font_size;
#ifdef _WIN32
    constexpr bool windows = true;
#else
    constexpr bool windows = false;
#endif
    WizardState s = make_wizard(load.cfg, windows);
    run_wizard(s, themes);

    for (const std::string& w : warnings) std::cerr << kAppName << ": " << w << '\n';
    if (!wizard_should_save(s, first_run)) {
        std::cout << "no changes\n";
        return wizard_exit_code(s, true);
    }
    const Config& out = wizard_save_config(s, load.cfg);
    if (!save_config_file(cfg_path, out)) {
        std::cerr << kAppName << ": cannot write " << path_utf8(cfg_path) << '\n';
        return wizard_exit_code(s, false);
    }
    std::cout << "saved " << path_utf8(cfg_path) << '\n';
    if (windows && out.font_size != old_font && shortcut_installed())
        return wizard_exit_code(s, install_shortcut(out.font_size) == 0);
    return wizard_exit_code(s, true);
}

}  // namespace gp
