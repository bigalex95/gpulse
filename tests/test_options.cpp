#include <doctest/doctest.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "app/cli.hpp"
#include "collect/demo.hpp"
#include "config/config.hpp"
#include "core/history.hpp"
#include "ui/dashboard.hpp"
#include "ui/options.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"

namespace {

gp::Painter render_options(int cols, int rows, int row = 0) {
    gp::DemoCollector demo(1);
    demo.set_scenario("game");
    gp::History hist;
    gp::Snapshot snap;
    for (int i = 0; i < 20; ++i) {
        snap = demo.sample();
        hist.push(snap);
    }
    gp::Config cfg;
    gp::UiState ui;
    ui.clock = "12:34:56";
    ui.options_open = true;
    ui.options_row = row;
    gp::Painter p(cols, rows);
    gp::DrawCtx ctx{p, gp::builtin_themes().front(), cfg, snap, hist, ui};
    gp::draw_dashboard(ctx);
    return p;
}

}  // namespace

TEST_CASE("options overlay: drawn over the dashboard") {
    const gp::Painter p = render_options(120, 32, gp::kOptInterval);
    const std::string txt = p.text();
    CHECK(txt.find("options") != std::string::npos);
    CHECK(txt.find("theme") != std::string::npos);
    CHECK(txt.find("‹ 1000 ms ›") != std::string::npos);
    CHECK(txt.find("panel procs") != std::string::npos);
    CHECK(txt.find("o/esc close") != std::string::npos);

    // Selected row is highlighted with the theme selection colour.
    const gp::Theme& t = gp::builtin_themes().front();
    bool found = false;
    for (int y = 0; y < p.rows() && !found; ++y)
        if (p.row_text(y).find("interval") != std::string::npos)
            found = p.at(p.cols() / 2, y).bg == t.sel;
    CHECK(found);

    std::string dir;
#ifdef _MSC_VER
    char* buf = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&buf, &len, "GPULSE_RENDER_DIR") == 0 && buf) dir = buf;
    std::free(buf);
#else
    if (const char* d = std::getenv("GPULSE_RENDER_DIR")) dir = d;
#endif
    if (!dir.empty()) {
        std::ofstream out(dir + "/task-9-render-options.txt", std::ios::binary);
        out << txt << '\n';
    }
}

TEST_CASE("options overlay: tiny terminals do not crash") {
    for (int w : {1, 5, 20, 40, 80})
        for (int h : {1, 3, 5, 12, 14})
            for (int row : {0, gp::kOptRowCount - 1}) {
                const gp::Painter p = render_options(w, h, row);
                CHECK(p.cols() == w);
            }
    // A short terminal scrolls the list so the selected row stays visible.
    const gp::Painter p = render_options(80, 10, gp::kOptRowCount - 1);
    CHECK(p.text().find("panel procs") != std::string::npos);
}

TEST_CASE("options overlay: narrow box keeps its right border") {
    for (int w = 6; w <= 40; ++w) {
        CAPTURE(w);
        const gp::Painter p = render_options(w, 20, gp::kOptGraph);
        const int bh = gp::kOptRowCount + 4, by = (20 - bh) / 2;
        for (int y = by + 1; y < by + bh - 1; ++y) {
            CAPTURE(y);
            CHECK(p.at(w - 1, y).glyph == "│");
        }
    }
}

TEST_CASE("options: gpu row names the adapter when known") {
    gp::DemoCollector demo(1);
    const gp::Snapshot snap = demo.sample();  // [0] GeForce RTX 3050 Laptop, [1] Radeon 680M
    gp::Config cfg;
    cfg.gpu = "1";
    CHECK(gp::option_lines(cfg, &snap)[gp::kOptGpu].value == "1 · Radeon 680M");
    cfg.gpu = "auto";
    CHECK(gp::option_lines(cfg, &snap)[gp::kOptGpu].value == "auto · GeForce RTX 3050 Laptop");
    cfg.gpu = "7";  // out of range: no name to show
    CHECK(gp::option_lines(cfg, &snap)[gp::kOptGpu].value == "7");
    CHECK(gp::option_lines(cfg)[gp::kOptGpu].value == "7");
    const gp::Snapshot none;
    cfg.gpu = "auto";
    CHECK(gp::option_lines(cfg, &none)[gp::kOptGpu].value == "auto");
}

TEST_CASE("cli: flags") {
    auto o = gp::parse_cli({"--demo", "game", "--theme", "nord", "--interval", "500",
                            "--config", "x.conf"});
    CHECK(o.error.empty());
    CHECK(o.demo == "game");
    CHECK(o.theme == "nord");
    CHECK(o.interval_ms == 500);
    CHECK(o.config == std::filesystem::path("x.conf"));

    o = gp::parse_cli({"--demo", "--interval", "750"});
    CHECK(o.error.empty());
    CHECK(o.demo == "work");
    CHECK(o.interval_ms == 750);

    CHECK_FALSE(gp::parse_cli({"--bogus"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--demo", "space"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--interval"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--theme", "--interval", "500"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--interval", "--demo"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--config", "--help"}).error.empty());
    o = gp::parse_cli({"--interval", "fast"});
    CHECK(o.error.empty());
    CHECK_FALSE(o.interval_ms);
    CHECK(o.bad_interval == "fast");
    CHECK(gp::parse_cli({"--interval", "-5"}).interval_ms == -5);  // clamped later
    CHECK(gp::parse_cli({"--help"}).help);
    CHECK(gp::parse_cli({"--version"}).version);
}

TEST_CASE("cli: config subcommand") {
    auto o = gp::parse_cli({"config"});
    CHECK(o.error.empty());
    CHECK(o.config_cmd);

    o = gp::parse_cli({"config", "--config", "x.conf"});
    CHECK(o.error.empty());
    CHECK(o.config_cmd);
    REQUIRE(o.config);
    CHECK(*o.config == std::filesystem::path("x.conf"));

    CHECK_FALSE(gp::parse_cli({"--demo", "config"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"config", "--demo"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"config", "--bogus"}).error.empty());

    o = gp::parse_cli({"--print-config-path"});
    CHECK(o.error.empty());
    CHECK(o.print_config_path);
    CHECK_FALSE(gp::parse_cli({}).config_cmd);
}

TEST_CASE("cli: overrides clamp and fall back with warnings") {
    const auto themes = gp::merge_themes({});
    REQUIRE(themes.size() == 3);

    gp::Config cfg;
    std::vector<std::string> w;
    gp::apply_overrides(gp::parse_cli({"--interval", "100", "--theme", "btop"}), cfg, themes, w);
    CHECK(cfg.interval_ms == 250);
    CHECK(cfg.theme == "btop");
    REQUIRE(w.size() == 1);
    CHECK(w[0] == "--interval: 100 out of range (250-5000), using 250");

    cfg = {};
    w.clear();
    gp::apply_overrides(gp::parse_cli({"--interval", "9000", "--theme", "nope"}), cfg, themes, w);
    CHECK(cfg.interval_ms == 5000);
    CHECK(cfg.theme == "aurora");
    CHECK(w.size() == 2);

    cfg = {};
    cfg.interval_ms = 2000;
    w.clear();
    gp::apply_overrides(gp::parse_cli({"--interval", "fast"}), cfg, themes, w);
    CHECK(cfg.interval_ms == 2000);
    REQUIRE(w.size() == 1);
    CHECK(w[0] == "--interval: fast is not a number, using 2000");

    cfg = {};
    cfg.theme = "missing";
    w.clear();
    gp::apply_overrides(gp::parse_cli({}), cfg, themes, w);
    CHECK(cfg.theme == "aurora");
    REQUIRE(w.size() == 1);
    CHECK(w[0] == "theme: missing not found, using aurora");
}

TEST_CASE("cli: user themes extend and replace built-ins") {
    std::vector<std::string> errs;
    auto mine = gp::parse_theme("accent = #ff0000\n", "mine", errs);
    auto nord = gp::parse_theme("accent = #00ff00\n", "nord", errs);
    REQUIRE(mine);
    REQUIRE(nord);
    const auto all = gp::merge_themes({*mine, *nord});
    REQUIRE(all.size() == 4);
    CHECK(all[2].name == "nord");
    CHECK(all[2].accent == gp::Rgb{0, 255, 0});
    CHECK(all[3].name == "mine");
}
