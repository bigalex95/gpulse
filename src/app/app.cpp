#include "app/app.hpp"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/color.hpp>
#include <ftxui/screen/screen.hpp>

#include "app/input.hpp"
#include "core/history.hpp"
#include "ui/dashboard.hpp"
#include "ui/painter.hpp"

namespace gp {

namespace {

// Paints into a Painter sized to the node's box and copies every cell into the
// FTXUI screen (truecolor; FTXUI downgrades on terminals without it).
class PainterNode : public ftxui::Node {
public:
    using DrawFn = std::function<void(Painter&)>;
    PainterNode(DrawFn draw, Rgb bg) : draw_(std::move(draw)), bg_(bg) {}

    void ComputeRequirement() override {
        requirement_ = {};
        requirement_.flex_grow_x = requirement_.flex_grow_y = 1;
        requirement_.flex_shrink_x = requirement_.flex_shrink_y = 1;
    }

    void Render(ftxui::Screen& screen) override {
        const int w = box_.x_max - box_.x_min + 1, h = box_.y_max - box_.y_min + 1;
        if (w <= 0 || h <= 0) return;
        Painter p(w, h);
        draw_(p);
        for (int y = 0; y < h; ++y) {
            const int sy = box_.y_min + y;
            if (sy < 0 || sy >= screen.dimy()) continue;
            for (int x = 0; x < w; ++x) {
                const int sx = box_.x_min + x;
                if (sx < 0 || sx >= screen.dimx()) continue;
                const Cell& c = p.at(x, y);
                const Rgb bg = c.bg.value_or(bg_);
                ftxui::Cell& out = screen.CellAt(sx, sy);
                out.character = c.glyph;
                out.foreground_color = ftxui::Color::RGB(c.fg.r, c.fg.g, c.fg.b);
                out.background_color = ftxui::Color::RGB(bg.r, bg.g, bg.b);
                out.bold = c.bold;
            }
        }
    }

private:
    DrawFn draw_;
    Rgb bg_;
};

KeyEvent to_key(const ftxui::Event& e) {
    using ftxui::Event;
    if (e == Event::ArrowUp) return {Key::Up};
    if (e == Event::ArrowDown) return {Key::Down};
    if (e == Event::ArrowLeft) return {Key::Left};
    if (e == Event::ArrowRight) return {Key::Right};
    if (e == Event::Return) return {Key::Enter};
    if (e == Event::Escape) return {Key::Esc};
    if (e.is_character()) {
        const std::string s = e.character();
        if (s.size() == 1 && static_cast<unsigned char>(s[0]) < 0x80)
            return {Key::Char, static_cast<char32_t>(s[0])};
    }
    return {Key::Other};
}

// Posts a tick every `interval` until stopped; restart() re-arms the wait.
class Ticker {
public:
    Ticker(int interval_ms, std::function<void()> on_tick)
        : interval_ms_(interval_ms), on_tick_(std::move(on_tick)), thread_([this] { run(); }) {}
    ~Ticker() { stop(); }
    Ticker(const Ticker&) = delete;
    Ticker& operator=(const Ticker&) = delete;

    void restart(int interval_ms) {
        {
            std::lock_guard lk(m_);
            interval_ms_ = interval_ms;
            ++generation_;
        }
        cv_.notify_all();
    }

    void stop() {
        {
            std::lock_guard lk(m_);
            stopping_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

private:
    void run() {
        std::unique_lock lk(m_);
        while (!stopping_) {
            const auto gen = generation_;
            const bool woken = cv_.wait_for(lk, std::chrono::milliseconds(interval_ms_),
                                            [&] { return stopping_ || generation_ != gen; });
            if (woken) continue;  // stop or restart
            lk.unlock();
            on_tick_();
            lk.lock();
        }
    }

    std::mutex m_;
    std::condition_variable cv_;
    int interval_ms_;
    std::uint64_t generation_ = 0;
    bool stopping_ = false;
    std::function<void()> on_tick_;
    std::thread thread_;  // last: starts after every other member is initialised
};

void ignore_signal(int) {}

// Installs ignore_signal for `sig` and restores the previous handler on scope exit.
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

int run_app(Config cfg, std::filesystem::path cfg_path, std::function<Snapshot()> sample,
            std::vector<Theme> themes, std::vector<std::string> warnings,
            std::optional<Config> on_disk) {
    Config disk = on_disk.value_or(cfg);
    const ftxui::Event tick = ftxui::Event::Special("gpulse-tick");
    if (themes.empty()) themes = builtin_themes();
    std::vector<std::string> names;
    for (const Theme& t : themes) names.push_back(t.name);
    auto theme_of = [&]() -> const Theme& {
        for (const Theme& t : themes)
            if (t.name == cfg.theme) return t;
        return themes.front();
    };

    History hist;
    Snapshot snap = sample();
    hist.push(snap);
    UiState ui;
    ui.warnings = std::move(warnings);
    ui.gpu_count = static_cast<int>(snap.gpus.size());
    bool save_failed = false;

    auto screen = ftxui::ScreenInteractive::Fullscreen();
    screen.TrackMouse(false);

    auto renderer = ftxui::Renderer([&] {
        const Theme& th = theme_of();
        return std::make_shared<PainterNode>(
            [&](Painter& p) {
                DrawCtx ctx{p, th, cfg, snap, hist, ui};
                draw_dashboard(ctx);
            },
            th.bg);
    });

    std::unique_ptr<Ticker> ticker;
    auto root = ftxui::CatchEvent(renderer, [&](ftxui::Event e) {
        if (e == tick) {
            snap = sample();
            hist.push(snap);
            ++ui.tick;
            ui.gpu_count = static_cast<int>(snap.gpus.size());
            return true;
        }
        const KeyEvent k = to_key(e);
        if (k.key == Key::Other) return false;  // Ctrl+C etc. stay with FTXUI
        const Config before = cfg;
        const auto fx = apply_key(k, cfg, ui, names);
        for (Effect f : fx) {
            switch (f) {
                case Effect::Quit: screen.Exit(); break;
                case Effect::SaveConfig:
                    disk = merge_changes(std::move(disk), before, cfg);
                    if (!save_config_file(cfg_path, disk) && !save_failed) {
                        save_failed = true;
                        const std::u8string u8 = cfg_path.u8string();
                        ui.warnings.insert(ui.warnings.begin(),
                                           "config: cannot write " +
                                               std::string(u8.begin(), u8.end()));
                    }
                    break;
                case Effect::RestartTimer:
                    if (ticker) ticker->restart(cfg.interval_ms);
                    break;
                case Effect::None:
                case Effect::Redraw: break;
            }
        }
        return !fx.empty();
    });

    ticker = std::make_unique<Ticker>(cfg.interval_ms,
                                      [&screen, tick] { screen.PostEvent(tick); });

    // FTXUI records Ctrl+C/SIGTERM, ends the loop, then (App::Internal::PostMain)
    // restores the handler it found at Install and re-raises the signal. With the
    // CRT default that would kill the process inside Loop(); a no-op handler makes
    // the re-raise harmless so Loop() returns and we shut down normally.
    const SignalGuard sigint(SIGINT), sigterm(SIGTERM);
    screen.Loop(root);
    ticker->stop();  // joined before `screen` is destroyed
    return 0;
}

}  // namespace gp
