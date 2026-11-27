#include <doctest/doctest.h>

#include <cstdlib>
#include <fstream>
#include <string>

#include "collect/demo.hpp"
#include "config/config.hpp"
#include "core/history.hpp"
#include "ui/dashboard.hpp"
#include "ui/painter.hpp"
#include "ui/panels.hpp"
#include "ui/svg.hpp"
#include "ui/theme.hpp"

namespace {

const gp::Theme& aurora() { return gp::builtin_themes().front(); }

bool has(const std::string& s, const std::string& needle) {
    return s.find(needle) != std::string::npos;
}

}  // namespace

TEST_CASE("svg: header, size, background and escaping") {
    gp::Painter p(3, 1);
    p.put(0, 0, "a&b", gp::Rgb{255, 255, 255});
    const std::string svg = gp::painter_to_svg(p, aurora());
    CHECK(svg.rfind("<svg", 0) == 0);
    CHECK(has(svg, "width=\"27\""));
    CHECK(has(svg, "height=\"18\""));
    CHECK(has(svg, "fill=\"#0a0d14\""));
    CHECK(has(svg, "&amp;"));
    CHECK(has(svg, "<title>gpulse</title>"));
    CHECK(has(svg, "xml:space=\"preserve\""));
    CHECK(has(svg, "font-family=\"Cascadia Mono, Menlo, DejaVu Sans Mono, monospace\""));
    CHECK(has(svg, ">a&amp;b</text>"));
}

TEST_CASE("svg: escapes < > \" and splits runs by style") {
    gp::Painter p(6, 1);
    p.put(0, 0, "<\">", gp::Rgb{1, 2, 3});
    p.put(3, 0, "xy", gp::Rgb{4, 5, 6}, gp::Rgb{16, 32, 48}, true);
    const std::string svg = gp::painter_to_svg(p, aurora());
    CHECK(has(svg, ">&lt;&quot;&gt;</text>"));
    CHECK(has(svg, "fill=\"#010203\""));
    CHECK(has(svg, "font-weight=\"bold\""));
    CHECK(has(svg, ">xy</text>"));
    // one merged bg rect for the two cells at x = 27
    CHECK(has(svg, "<rect x=\"27\" y=\"0\" width=\"18\" height=\"18\" fill=\"#102030\"/>"));
}

TEST_CASE("svg: wide glyph gets its own text, trailing cell skipped") {
    gp::Painter p(4, 1);
    p.put(0, 0, "a\xe5\xad\x97" "b", gp::Rgb{1, 1, 1});  // a 字 b
    const std::string svg = gp::painter_to_svg(p, aurora());
    CHECK(has(svg, "x=\"9\" y=\"14\""));
    CHECK(has(svg, ">\xe5\xad\x97</text>"));
    CHECK(has(svg, "x=\"27\" y=\"14\""));  // b stays on its own cell
    CHECK(has(svg, ">b</text>"));
}

// Writes screenshot.svg when GPULSE_RENDER_DIR is set (no-op otherwise).
TEST_CASE("svg: README screenshot (GPULSE_RENDER_DIR)") {
    std::string dir;
#ifdef _MSC_VER
    char* buf = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&buf, &len, "GPULSE_RENDER_DIR") == 0 && buf) dir = buf;
    std::free(buf);
#else
    if (const char* d = std::getenv("GPULSE_RENDER_DIR")) dir = d;
#endif
    if (dir.empty()) return;
    gp::DemoCollector demo(1);
    demo.set_scenario("game");
    gp::History hist;
    gp::Snapshot snap;
    for (int i = 0; i < 60; ++i) {
        snap = demo.sample();
        hist.push(snap);
    }
    gp::Painter p(120, 36);
    gp::Config cfg;
    gp::UiState ui;
    ui.clock = "12:34:56";
    ui.have_sample = true;
    ui.gpu_count = static_cast<int>(snap.gpus.size());
    gp::DrawCtx ctx{p, aurora(), cfg, snap, hist, ui};
    gp::draw_dashboard(ctx);
    std::ofstream out(dir + "/screenshot.svg", std::ios::binary);
    out << gp::painter_to_svg(p, aurora());
}
