#include <doctest/doctest.h>

#include <array>
#include <map>
#include <string>
#include <vector>

#include "core/panel_id.hpp"
#include "ui/layout.hpp"
#include "ui/painter.hpp"

using gp::PanelId;
using gp::Rect;

namespace {
using Map = std::map<PanelId, Rect>;
const std::array<bool, 5> kAll{true, true, true, true, true};
const std::vector<PanelId> kDefaultOrder{PanelId::Cpu, PanelId::Gpu, PanelId::Mem, PanelId::Io,
                                         PanelId::Procs};

bool overlap(const Rect& a, const Rect& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

// Every rect is non-degenerate, inside [0,cols)x[1,rows-1), pairwise disjoint, and
// only visible panels appear.
void check_invariants(const Map& m, int cols, int rows, const std::array<bool, 5>& vis) {
    INFO("size ", cols, "x", rows);
    for (const auto& [id, r] : m) {
        INFO("panel ", std::string(gp::to_string(id)));
        CHECK(vis[static_cast<int>(id)]);
        CHECK(r.w > 0);
        CHECK(r.h > 0);
        CHECK(r.x >= 0);
        CHECK(r.y >= 1);
        CHECK(r.x + r.w <= cols);
        CHECK(r.y + r.h <= rows - 1);
    }
    for (auto a = m.begin(); a != m.end(); ++a)
        for (auto b = std::next(a); b != m.end(); ++b) {
            INFO(std::string(gp::to_string(a->first)), " vs ", std::string(gp::to_string(b->first)));
            CHECK_FALSE(overlap(a->second, b->second));
        }
}

void check_all_visible_present(const Map& m, const std::array<bool, 5>& vis) {
    for (PanelId p : gp::kAllPanels)
        if (vis[static_cast<int>(p)]) {
            INFO("panel ", std::string(gp::to_string(p)));
            CHECK(m.count(p) == 1);
        }
}

std::array<bool, 5> mask_to_visible(int mask) {
    std::array<bool, 5> v{};
    for (int i = 0; i < 5; ++i) v[i] = (mask >> i) & 1;
    return v;
}
}  // namespace

TEST_CASE("layout: invariants and presence across sizes") {
    struct Size { int c, r; bool roomy; };
    const Size sizes[] = {{170, 45, true}, {120, 32, true}, {109, 40, true},
                          {80, 44, true},  {60, 14, true},  {20, 5, false}};
    for (const auto& s : sizes) {
        const Map m = gp::compute_layout(s.c, s.r, kAll, kDefaultOrder);
        check_invariants(m, s.c, s.r, kAll);
        if (s.roomy) check_all_visible_present(m, kAll);
        else CHECK_FALSE(m.empty());
    }
}

TEST_CASE("layout: rows < 5 returns empty") {
    for (int r = 0; r < 5; ++r) CHECK(gp::compute_layout(170, r, kAll, kDefaultOrder).empty());
    CHECK(gp::compute_layout(0, 45, kAll, kDefaultOrder).empty());
    CHECK(gp::compute_layout(-5, -5, kAll, kDefaultOrder).empty());
}

TEST_CASE("layout: two columns at 170x45") {
    const Map m = gp::compute_layout(170, 45, kAll, kDefaultOrder);
    REQUIRE(m.size() == 5);
    CHECK(m.at(PanelId::Cpu).x == 0);
    CHECK(m.at(PanelId::Gpu).x == 85);
    CHECK(m.at(PanelId::Cpu).w == 85);
    CHECK(m.at(PanelId::Gpu).w == 85);
    // bh = 43; cpu round(43*5/9)=24, mem|io gets the remaining 19.
    CHECK(m.at(PanelId::Cpu).y == 1);
    CHECK(m.at(PanelId::Cpu).h == 24);
    CHECK(m.at(PanelId::Procs).y == 25);
    CHECK(m.at(PanelId::Procs).h == 19);
    // mem|io: 85 >= 70 -> side by side, split round(85*.5)=43.
    CHECK(m.at(PanelId::Mem).x == 0);
    CHECK(m.at(PanelId::Mem).w == 43);
    CHECK(m.at(PanelId::Io).x == 43);
    CHECK(m.at(PanelId::Io).w == 42);
    CHECK(m.at(PanelId::Mem).y == m.at(PanelId::Io).y);
}

TEST_CASE("layout: 109 cols is one column") {
    const Map m = gp::compute_layout(109, 40, kAll, kDefaultOrder);
    REQUIRE(m.size() == 5);
    // One column: every rect starts at x==0 except io, which sits right of mem because
    // the mockup puts mem|io side by side when the memio rect is >= 70 wide.
    for (const auto& [id, r] : m)
        if (id != PanelId::Io) CHECK(r.x == 0);
    CHECK(m.at(PanelId::Cpu).x == 0);
    CHECK(m.at(PanelId::Cpu).w == 109);
    CHECK(m.at(PanelId::Mem).x == 0);
    CHECK(m.at(PanelId::Mem).w == 55);
    CHECK(m.at(PanelId::Io).x == 55);
}

TEST_CASE("layout: narrow one column stacks mem over io, all x==0") {
    const Map m = gp::compute_layout(60, 40, kAll, kDefaultOrder);
    REQUIRE(m.size() == 5);
    for (const auto& [id, r] : m) {
        CHECK(r.x == 0);
        CHECK(r.w == 60);
    }
    CHECK(m.at(PanelId::Io).y == m.at(PanelId::Mem).y + m.at(PanelId::Mem).h);
}

TEST_CASE("layout: hidden right column gives width to left") {
    std::array<bool, 5> vis = kAll;
    vis[static_cast<int>(PanelId::Gpu)] = false;
    vis[static_cast<int>(PanelId::Procs)] = false;
    const Map m = gp::compute_layout(170, 45, vis, kDefaultOrder);
    REQUIRE(m.count(PanelId::Cpu) == 1);
    CHECK(m.at(PanelId::Cpu).w == 170);
    CHECK(m.count(PanelId::Gpu) == 0);
    CHECK(m.count(PanelId::Procs) == 0);
}

TEST_CASE("layout: hidden left column gives width to right") {
    std::array<bool, 5> vis{false, true, false, false, true};
    const Map m = gp::compute_layout(170, 45, vis, kDefaultOrder);
    REQUIRE(m.size() == 2);
    CHECK(m.at(PanelId::Gpu).x == 0);
    CHECK(m.at(PanelId::Gpu).w == 170);
}

TEST_CASE("layout: only one of mem/io takes the whole memio rect") {
    std::array<bool, 5> vis{true, true, false, true, true};
    const Map m = gp::compute_layout(170, 45, vis, kDefaultOrder);
    REQUIRE(m.count(PanelId::Io) == 1);
    CHECK(m.at(PanelId::Io).x == 0);
    CHECK(m.at(PanelId::Io).w == 85);
}

TEST_CASE("layout: order applies in one-column mode") {
    const std::vector<PanelId> order{PanelId::Procs, PanelId::Cpu, PanelId::Gpu, PanelId::Mem,
                                     PanelId::Io};
    const Map m = gp::compute_layout(80, 44, kAll, order);
    REQUIRE(m.size() == 5);
    CHECK(m.at(PanelId::Procs).y == 1);
    CHECK(m.at(PanelId::Procs).y < m.at(PanelId::Cpu).y);
    check_invariants(m, 80, 44, kAll);
}

TEST_CASE("layout: order with missing ids and duplicates") {
    // Missing ids are appended in default order; duplicates ignored.
    const std::vector<PanelId> order{PanelId::Io, PanelId::Io, PanelId::Procs};
    const Map m = gp::compute_layout(80, 44, kAll, order);
    REQUIRE(m.size() == 5);
    check_invariants(m, 80, 44, kAll);
    // memio (at Io's position) first, then procs, then cpu, gpu.
    CHECK(m.at(PanelId::Mem).y == 1);
    CHECK(m.at(PanelId::Procs).y > m.at(PanelId::Io).y);
    CHECK(m.at(PanelId::Cpu).y > m.at(PanelId::Procs).y);
    CHECK(m.at(PanelId::Gpu).y > m.at(PanelId::Cpu).y);

    const Map e = gp::compute_layout(80, 44, kAll, {});
    REQUIRE(e.size() == 5);
    CHECK(e.at(PanelId::Cpu).y == 1);
    CHECK(e.at(PanelId::Gpu).y > e.at(PanelId::Cpu).y);
}

TEST_CASE("layout: all hidden gives empty map") {
    const std::array<bool, 5> none{};
    CHECK(gp::compute_layout(170, 45, none, kDefaultOrder).empty());
    CHECK(gp::compute_layout(80, 44, none, kDefaultOrder).empty());
}

TEST_CASE("layout: every hidden subset keeps invariants") {
    for (int mask = 0; mask < 32; ++mask) {
        const auto vis = mask_to_visible(mask);
        INFO("mask ", mask);
        for (auto [c, r] : {std::pair{170, 45}, std::pair{80, 44}}) {
            const Map m = gp::compute_layout(c, r, vis, kDefaultOrder);
            check_invariants(m, c, r, vis);
            check_all_visible_present(m, vis);
        }
    }
}

TEST_CASE("layout: tiny sizes never produce degenerate or overlapping rects") {
    for (int c = 1; c <= 130; c += 3)
        for (int r = 0; r <= 12; ++r)
            for (int mask = 0; mask < 32; ++mask) {
                const auto vis = mask_to_visible(mask);
                const Map m = gp::compute_layout(c, r, vis, kDefaultOrder);
                check_invariants(m, c, r, vis);
                if (r >= 5 && mask != 0) CHECK_FALSE(m.empty());
            }
}
