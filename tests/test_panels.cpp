#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string>
#include <tuple>
#include <vector>

#include "collect/demo.hpp"
#include "config/config.hpp"
#include "core/history.hpp"
#include "core/snapshot.hpp"
#include "core/utf8.hpp"
#include "ui/dashboard.hpp"
#include "ui/painter.hpp"
#include "ui/panels.hpp"
#include "ui/theme.hpp"

namespace {

const gp::Theme& aurora() { return gp::builtin_themes().front(); }

bool valid_utf8(const std::string& s) {
    std::size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        int n = 0;
        if (c < 0x80) n = 0;
        else if ((c & 0xE0) == 0xC0 && c >= 0xC2) n = 1;
        else if ((c & 0xF0) == 0xE0) n = 2;
        else if ((c & 0xF8) == 0xF0 && c <= 0xF4) n = 3;
        else return false;
        for (int k = 1; k <= n; ++k) {
            if (i + k >= s.size()) return false;
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += n + 1;
    }
    return true;
}

// Feeds `n` demo samples into history; returns the last snapshot.
gp::Snapshot feed(gp::DemoCollector& demo, gp::History& hist, int n) {
    gp::Snapshot s;
    for (int i = 0; i < n; ++i) {
        s = demo.sample();
        hist.push(s);
    }
    return s;
}

gp::Painter render(int cols, int rows, const gp::Snapshot& snap, const gp::History& hist,
                   const gp::Config& cfg = {}, gp::UiState* state = nullptr) {
    gp::Painter p(cols, rows);
    gp::UiState local;
    gp::UiState& ui = state ? *state : local;
    ui.clock = "12:34:56";
    gp::DrawCtx ctx{p, aurora(), cfg, snap, hist, ui};
    gp::draw_dashboard(ctx);
    return p;
}

int row_of(const gp::Painter& p, const std::string& needle) {
    for (int y = 0; y < p.rows(); ++y)
        if (p.row_text(y).find(needle) != std::string::npos) return y;
    return -1;
}

}  // namespace

TEST_CASE("panels: dashboard renders at every size without throwing") {
    gp::DemoCollector demo(1);
    demo.set_scenario("game");
    gp::History hist;
    const gp::Snapshot snap = feed(demo, hist, 20);
    const int sizes[][2] = {{170, 45}, {120, 32}, {80, 44}, {40, 12}, {20, 5}, {1, 1}};
    for (const auto& sz : sizes) {
        CAPTURE(sz[0]);
        CAPTURE(sz[1]);
        gp::Painter p(1, 1);
        CHECK_NOTHROW(p = render(sz[0], sz[1], snap, hist));
        CHECK(p.cols() == sz[0]);
        CHECK(p.rows() == sz[1]);
        for (int y = 0; y < p.rows(); ++y) {
            CHECK(gp::utf8_width(p.row_text(y)) == static_cast<std::size_t>(sz[0]));
            CHECK(valid_utf8(p.row_text(y)));
        }
    }
}

TEST_CASE("panels: 170x45 shows every panel") {
    gp::DemoCollector demo(1);
    demo.set_scenario("game");
    gp::History hist;
    const gp::Snapshot snap = feed(demo, hist, 20);
    const std::string text = render(170, 45, snap, hist).text();
    for (const char* s : {"cpu", "gpu processes", "mem", "io", "GeForce RTX 3050", "TEMP", "PWR",
                          "gpulse", "12:34:56", "quit", "iGPU"})
        CHECK_MESSAGE(text.find(s) != std::string::npos, s);
}

TEST_CASE("panels: header and footer still drawn below 5 rows") {
    gp::DemoCollector demo(1);
    gp::History hist;
    const gp::Snapshot snap = feed(demo, hist, 3);
    const gp::Painter p = render(80, 3, snap, hist);
    CHECK(p.row_text(0).find("gpulse") != std::string::npos);
    CHECK(p.row_text(2).find("quit") != std::string::npos);
}

TEST_CASE("panels: absent GPU temp/power hide their gauges") {
    gp::DemoCollector demo(1);
    demo.set_scenario("game");
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 20);
    for (auto& g : snap.gpus) {
        g.temp_c.reset();
        g.power_w.reset();
    }
    const std::string text = render(170, 45, snap, hist).text();
    CHECK(text.find("TEMP") == std::string::npos);
    CHECK(text.find("PWR") == std::string::npos);
    CHECK(text.find("VRAM") != std::string::npos);
}

namespace {
// Filled cells of the meter right of `label` on its row (fill = non-faint "■").
std::pair<int, int> meter_fill(const gp::Painter& p, const std::string& label) {
    const int y = row_of(p, label);
    if (y < 0) return {-1, -1};
    for (int x = 0; x + 2 < p.cols(); ++x) {
        if (p.at(x, y).glyph != std::string(1, label[0]) ||
            p.at(x + 1, y).glyph != std::string(1, label[1]) ||
            p.at(x + 2, y).glyph != std::string(1, label[2]))
            continue;
        int filled = 0, total = 0;
        int i = x + 3;
        while (i < p.cols() && p.at(i, y).glyph == " ") ++i;
        for (; i < p.cols() && p.at(i, y).glyph == "■"; ++i, ++total)
            if (!(p.at(i, y).fg == aurora().faint)) ++filled;
        return {filled, total};
    }
    return {-1, -1};
}
}  // namespace

TEST_CASE("panels: PWR gauge scales by the GPU power limit when known") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    snap.gpus[0].power_w = 40.0;

    snap.gpus[0].power_limit_w.reset();  // fallback scale 80 W -> half
    auto [f80, t80] = meter_fill(render(170, 45, snap, hist), "PWR");
    REQUIRE(t80 > 4);
    CHECK(f80 == doctest::Approx(t80 / 2.0).epsilon(0.1));

    snap.gpus[0].power_limit_w = 40.0;  // at the limit -> full
    auto [f40, t40] = meter_fill(render(170, 45, snap, hist), "PWR");
    REQUIRE(t40 > 4);
    CHECK(f40 == t40);

    snap.gpus[0].power_limit_w = 0.0;  // nonsense limit -> fallback scale
    auto [f0, t0] = meter_fill(render(170, 45, snap, hist), "PWR");
    CHECK(f0 == f80);
    CHECK(t0 == t80);
}

TEST_CASE("panels: temperature in Fahrenheit") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    snap.gpus[0].temp_c = 50.0;
    gp::Config cfg;
    cfg.temp_unit = gp::Config::TempUnit::F;
    const std::string text = render(170, 45, snap, hist, cfg).text();
    CHECK(text.find("122°F") != std::string::npos);
    CHECK(text.find("°C") == std::string::npos);
}

TEST_CASE("panels: procs sorted by util desc") {
    gp::DemoCollector demo(1);
    demo.set_scenario("work");
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 20);
    snap.gpu_procs = {
        {1, "low.exe", 1, "3D", 0.10, 100ull << 20},
        {2, "high.exe", 0, "3D", 0.80, 1ull << 30},
        {3, "mid.exe", 0, "Compute", 0.40, 50ull << 20},
        {4, "tie_big.exe", 1, "3D", 0.10, 500ull << 20},
    };
    const gp::Painter p = render(170, 45, snap, hist);
    const int high = row_of(p, "high.exe"), mid = row_of(p, "mid.exe");
    const int big = row_of(p, "tie_big.exe"), low = row_of(p, "low.exe");
    REQUIRE(high > 0);
    CHECK(high < mid);
    CHECK(mid < big);
    CHECK(big < low);  // equal util: larger VRAM first
}

TEST_CASE("panels: selected proc is clamped to the list") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 20);
    snap.gpu_procs = {
        {1, "a.exe", 0, "3D", 0.50, std::nullopt},
        {2, "b.exe", 0, "3D", 0.40, std::nullopt},
        {3, "c.exe", 1, "3D", 0.30, std::nullopt},
    };
    gp::UiState ui;
    ui.selected_proc = 999;
    render(170, 45, snap, hist, {}, &ui);
    CHECK(ui.selected_proc == 2);
    ui.selected_proc = -5;
    render(170, 45, snap, hist, {}, &ui);
    CHECK(ui.selected_proc == 0);
}

TEST_CASE("panels: auto gpu prefers the discrete GPU") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    std::swap(snap.gpus[0], snap.gpus[1]);  // iGPU first, dGPU second
    for (auto& p : snap.gpu_procs) p.gpu_index = 1 - p.gpu_index;
    const gp::Painter p = render(170, 45, snap, hist);
    const int title = row_of(p, "┤²gpu├");
    REQUIRE(title >= 0);
    CHECK(p.row_text(title).find("GeForce RTX 3050 Laptop") != std::string::npos);
    CHECK(row_of(p, "Radeon 680M · iGPU") > title);
    CHECK(row_of(p, "iGPU ■") > title);
}

TEST_CASE("panels: asleep primary GPU shows a dim notice and the asleep label") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    auto& g = snap.gpus[0];
    REQUIRE(!g.integrated);
    g = {};  // asleep, no metrics
    g.name = "GeForce RTX 3060";
    g.vendor = gp::GpuVendor::Nvidia;
    g.asleep = true;
    const gp::Painter p = render(170, 45, snap, hist);
    const int title = row_of(p, "┤²gpu├");
    REQUIRE(title >= 0);
    const int notice = row_of(p, "asleep · power saving");
    REQUIRE(notice > title);
    int x = 0;
    while (x < p.cols() && p.at(x, notice).glyph != "a") ++x;
    REQUIRE(x < p.cols());
    CHECK(p.at(x, notice).fg == aurora().dim);
    CHECK(row_of(p, "PWR") < 0);  // no gauges
    int label_rows = 0;  // the bottom label, besides the notice
    for (int y = 0; y < p.rows(); ++y) {
        const std::string row = p.row_text(y);
        if (row.find("asleep") != std::string::npos && row.find("power saving") == std::string::npos) ++label_rows;
    }
    CHECK(label_rows == 1);
}

TEST_CASE("panels: asleep secondary GPU shows its label then dim asleep") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    REQUIRE(snap.gpus.size() >= 2);
    REQUIRE(snap.gpus[1].integrated);
    const std::string name = snap.gpus[1].name;
    snap.gpus[1] = {};
    snap.gpus[1].name = name;
    snap.gpus[1].integrated = true;
    snap.gpus[1].asleep = true;
    const gp::Painter p = render(170, 45, snap, hist);
    const int row = row_of(p, "iGPU asleep");
    CHECK(row >= 0);
}

TEST_CASE("panels: disk with unknown size is hidden") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    snap.disks.push_back({"E:", 0, 0, std::nullopt, std::nullopt, std::nullopt});
    const std::string text = render(170, 45, snap, hist).text();
    CHECK(text.find("E:") == std::string::npos);
    CHECK(text.find("0/0G") == std::string::npos);
    CHECK(text.find("C:") != std::string::npos);
}

TEST_CASE("panels: non-ASCII process name at 80x44 stays valid UTF-8") {
    gp::DemoCollector demo(1);
    demo.set_scenario("game");
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 20);
    snap.gpu_procs.push_back({777, "Привет_очень_длинное_имя.exe", 0, "3D", 0.99, 1ull << 30});
    const gp::Painter p = render(80, 44, snap, hist);
    for (int y = 0; y < p.rows(); ++y) {
        CAPTURE(y);
        CHECK(valid_utf8(p.row_text(y)));
    }
    CHECK(p.text().find("Привет") != std::string::npos);
}

TEST_CASE("panels: block graph style and missing data do not crash") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 20);
    gp::Config cfg;
    cfg.graph_style = gp::Config::GraphStyle::Block;
    CHECK_NOTHROW(render(170, 45, snap, hist, cfg));
    gp::Snapshot empty;  // no cores, no gpus, no net, zero memory
    gp::History none;
    for (int c : {1, 20, 80, 170})
        for (int r : {1, 5, 12, 45}) CHECK_NOTHROW(render(c, r, empty, none));
}

TEST_CASE("panels: no-data frame before the first sample shows no fake values") {
    const gp::Snapshot empty;  // what the UI draws until the real collectors deliver
    const gp::History none;
    for (const auto& sz : {std::pair{170, 45}, std::pair{80, 44}}) {
        CAPTURE(sz.first);
        gp::UiState ui;
        ui.have_sample = false;
        const gp::Painter p = render(sz.first, sz.second, empty, none, {}, &ui);
        const std::string text = p.text();
        CHECK(text.find("TOTAL") == std::string::npos);  // no "TOTAL 0%" meter
        CHECK(text.find("0%") == std::string::npos);
        CHECK(text.find("no GPU") == std::string::npos);
        CHECK(text.find("up 00:00") == std::string::npos);
        CHECK(row_of(p, "cpu") >= 0);  // boxes and titles stay
        CHECK(row_of(p, "gpu") >= 0);
    }
}

TEST_CASE("panels: no GPU is said only once a sample arrived") {
    const gp::Snapshot empty;
    const gp::History none;
    gp::UiState ui;
    ui.have_sample = true;
    CHECK(render(170, 45, empty, none, {}, &ui).text().find("no GPU") != std::string::npos);
}

TEST_CASE("panels: config gpu index picks the primary") {
    gp::DemoCollector demo(1);
    gp::History hist;
    const gp::Snapshot snap = feed(demo, hist, 5);
    gp::Config cfg;
    cfg.gpu = "1";
    const gp::Painter p = render(170, 45, snap, hist, cfg);
    // the GeForce becomes a secondary line; the gpu panel title shows the Radeon
    const int radeon = row_of(p, "Radeon 680M");
    REQUIRE(radeon >= 0);
    CHECK(p.row_text(radeon).find("┤²gpu├") != std::string::npos);
}

TEST_CASE("panels: out-of-range gpu index falls back to the auto choice") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    REQUIRE(snap.gpus.size() == 2);
    std::swap(snap.gpus[0], snap.gpus[1]);  // [0] Radeon 680M (integrated), [1] GeForce
    REQUIRE(snap.gpus[0].integrated);
    REQUIRE_FALSE(snap.gpus[1].integrated);
    gp::Config cfg;
    cfg.gpu = "7";
    CHECK(gp::gpu_order(cfg, snap) == std::vector<std::size_t>{1, 0});  // discrete, not 0
    const gp::Painter p = render(170, 45, snap, hist, cfg);
    const int geforce = row_of(p, "GeForce RTX 3050");
    REQUIRE(geforce >= 0);
    CHECK(p.row_text(geforce).find("┤²gpu├") != std::string::npos);
}

TEST_CASE("panels: footer shows hidden panels and warnings") {
    gp::DemoCollector demo(1);
    gp::History hist;
    const gp::Snapshot snap = feed(demo, hist, 5);
    gp::Config cfg;
    cfg.visible[static_cast<int>(gp::PanelId::Io)] = false;
    gp::UiState ui;
    ui.warnings = {"interval_ms: 9 out of range, using 1000"};
    const gp::Painter p = render(170, 45, snap, hist, cfg, &ui);
    const std::string foot = p.row_text(44);
    CHECK(foot.find("hidden: io") != std::string::npos);
    CHECK(foot.find("interval_ms: 9 out of range") != std::string::npos);
}

TEST_CASE("demo: deterministic for a seed") {
    gp::DemoCollector a(7), b(7);
    a.set_scenario("ml");
    b.set_scenario("ml");
    for (int i = 0; i < 5; ++i) {
        const gp::Snapshot sa = a.sample(), sb = b.sample();
        CHECK(sa.cpu.total == sb.cpu.total);
        CHECK(sa.gpus[0].util == sb.gpus[0].util);
    }
    const gp::Snapshot s = a.sample();
    CHECK(s.cpu.cores.size() == 16);
    REQUIRE(s.gpus.size() == 2);
    CHECK(s.gpus[0].vendor == gp::GpuVendor::Nvidia);
    CHECK(s.gpus[1].integrated);
    CHECK(s.gpu_procs.size() == 10);
}

// Writes text dumps when GPULSE_RENDER_DIR is set (no-op otherwise).
TEST_CASE("panels: render dumps (GPULSE_RENDER_DIR)") {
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
    for (const auto& sz : {std::pair{170, 45}, std::pair{80, 44}}) {
        gp::DemoCollector demo(1);
        demo.set_scenario("game");
        gp::History hist;
        const gp::Snapshot snap = feed(demo, hist, 20);
        const gp::Painter p = render(sz.first, sz.second, snap, hist);
        std::ofstream out(std::string(dir) + "/task-8-render-" + std::to_string(sz.first) + "x" +
                              std::to_string(sz.second) + ".txt",
                          std::ios::binary);
        out << p.text() << '\n';
    }
}

TEST_CASE("panels: cpu temperature in the cpu title, hidden when absent") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    snap.cpu.temp_c = 54;
    gp::Painter p = render(170, 45, snap, hist);
    int y = row_of(p, "54°C");
    REQUIRE(y >= 0);
    CHECK(p.row_text(y).find("cpu") != std::string::npos);

    gp::Config cfg;
    cfg.temp_unit = gp::Config::TempUnit::F;
    p = render(170, 45, snap, hist, cfg);
    y = row_of(p, "129°F");
    REQUIRE(y >= 0);
    CHECK(p.row_text(y).find("cpu") != std::string::npos);

    snap.cpu.temp_c.reset();
    p = render(170, 45, snap, hist);
    y = row_of(p, " GHz");  // the cpu title row
    REQUIRE(y >= 0);
    CHECK(p.row_text(y).find("°") == std::string::npos);
}

namespace {
gp::DiskSample disk(const char* name, double used_gib, double total_gib) {
    gp::DiskSample d;
    d.name = name;
    d.used = static_cast<uint64_t>(used_gib * 1024 * 1024 * 1024);
    d.total = static_cast<uint64_t>(total_gib * 1024 * 1024 * 1024);
    return d;
}
}  // namespace

TEST_CASE("panels: disk labels use the last mount path component") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    snap.disks = {disk("/", 10, 100), disk("/home", 20, 200), disk("/mnt/backup", 30, 300)};
    gp::Painter p = render(120, 32, snap, hist);
    for (const char* label : {"home ", "backup "}) CHECK_MESSAGE(row_of(p, label) >= 0, label);
    const int root = row_of(p, "10/100G");
    REQUIRE(root >= 0);
    CHECK(p.row_text(root).find(" /  ") != std::string::npos);
    CHECK(row_of(p, "/mn") < 0);

    snap.disks = {disk("/", 10, 100), disk("/media/a-very-long-volume-name", 40, 400)};
    p = render(120, 32, snap, hist);
    CHECK(row_of(p, "a-very-… ") >= 0);  // capped at 8 glyphs (utf8_truncate ellipsis)
    CHECK(row_of(p, "a-very-l") < 0);
}

namespace {
// First column >= from on row y where the cells spell `ascii`, -1 when none.
int col_of(const gp::Painter& p, int y, const std::string& ascii, int from = 0) {
    for (int x = from; x + static_cast<int>(ascii.size()) <= p.cols(); ++x) {
        bool ok = true;
        for (std::size_t i = 0; ok && i < ascii.size(); ++i) ok = p.at(x + static_cast<int>(i), y).glyph == std::string(1, ascii[i]);
        if (ok) return x;
    }
    return -1;
}
// First column >= from on row y holding glyph `g`, -1 when none.
int glyph_col(const gp::Painter& p, int y, const std::string& g, int from) {
    for (int x = from; x < p.cols(); ++x)
        if (p.at(x, y).glyph == g) return x;
    return -1;
}
}  // namespace

TEST_CASE("panels: disk meter and percent use used_frac when present") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    gp::DiskSample d = disk("/", 50, 100);
    snap.disks = {d};
    gp::Painter p = render(120, 32, snap, hist);
    CHECK(row_of(p, "50% 50/100G") >= 0);  // used / total

    d.used_frac = 0.526;  // df: root-reserved blocks excluded
    snap.disks = {d};
    p = render(120, 32, snap, hist);
    CHECK(row_of(p, "53% 50/100G") >= 0);
    CHECK(row_of(p, "50% 50/100G") < 0);
}

TEST_CASE("panels: disk read/write sub-row aligns with the label column") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    // {label, label column width}: the column fits the longest label + 1, min 4.
    for (const auto& [name, label, label_w] :
         {std::tuple{"C:", "C:", 4}, std::tuple{"/mnt/backup", "backup", 7}}) {
        gp::DiskSample d = disk(name, 30, 300);
        d.read_bps = 1e6;
        d.write_bps = 2e6;
        snap.disks = {d};
        const gp::Painter p = render(170, 60, snap, hist);
        const int gauge = row_of(p, "30/300G");
        REQUIRE_MESSAGE(gauge >= 0, name);
        const int lx = col_of(p, gauge, std::string(label) + " ");
        REQUIRE_MESSAGE(lx >= 0, name);
        const int sub = gauge + 1;
        CHECK_MESSAGE(glyph_col(p, sub, "▼", lx) == lx + label_w, name);  // under the gauge start
        CHECK_MESSAGE(col_of(p, sub, "read ", lx) == lx + label_w + 2, name);
        CHECK_MESSAGE(glyph_col(p, sub, "▲", lx) == lx + label_w + 17, name);
        CHECK_MESSAGE(col_of(p, sub, "write ", lx) == lx + label_w + 19, name);
    }
}

TEST_CASE("panels: windows drive labels keep the 4-cell column") {
    gp::DemoCollector demo(1);
    gp::History hist;
    gp::Snapshot snap = feed(demo, hist, 5);
    snap.disks = {disk("C:", 10, 100), disk("D:", 20, 200)};
    const gp::Painter p = render(120, 32, snap, hist);
    for (const char* label : {"C:  ■", "D:  ■"}) CHECK_MESSAGE(row_of(p, label) >= 0, label);
}
