#include <doctest/doctest.h>

#include <climits>
#include <string>
#include <vector>

#include <ftxui/screen/screen.hpp>
#include <ftxui/screen/string.hpp>

#include "core/color.hpp"
#include "core/utf8.hpp"
#include "ui/painter.hpp"
#include "ui/screen_copy.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace {
const gp::Theme& aurora() { return gp::builtin_themes().front(); }
std::string rep(const char* g, int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += g;
    return s;
}
}  // namespace

TEST_CASE("utf8: glyphs, width, truncate") {
    CHECK(gp::utf8_width("Привет") == 6);
    CHECK(gp::utf8_glyphs("aП…").size() == 3);
    CHECK(gp::utf8_truncate("Привет.exe", 5) == "Прив…");
    CHECK(gp::utf8_truncate("Привет.exe", 10) == "Привет.exe");
    CHECK(gp::utf8_truncate("abc", 0) == "");
    CHECK(gp::utf8_truncate("abcdef", 1) == "…");
    // stray / truncated bytes count as one glyph each and never crash
    const std::string bad = std::string("a\xff") + "\xd0";
    CHECK(gp::utf8_width(bad) == 3);
    CHECK(gp::utf8_truncate(bad, 2) == "a…");
}

TEST_CASE("utf8: glyph_width follows ftxui::string_width") {
    // Every non-control code point in the BMP and the emoji/CJK-ext planes.
    auto enc = [](char32_t cp) {
        std::string s;
        if (cp < 0x80) s += static_cast<char>(cp);
        else if (cp < 0x800) {
            s += static_cast<char>(0xC0 | (cp >> 6));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            s += static_cast<char>(0xE0 | (cp >> 12));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (cp >> 18));
            s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        return s;
    };
    int mismatches = 0;
    for (char32_t cp = 0xA0; cp < 0x30000; ++cp) {
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        const std::string s = enc(cp);
        if (gp::glyph_width(cp) != ftxui::string_width(s)) ++mismatches;
        if (static_cast<int>(gp::utf8_width(s)) != ftxui::string_width(s)) ++mismatches;
    }
    CHECK(mismatches == 0);
    CHECK(gp::glyph_width(char32_t{0x1F680}) == 2);  // rocket: wide in FTXUI
    CHECK(gp::glyph_width(char32_t{0x2705}) == 2);   // check mark button
    CHECK(gp::glyph_width(char32_t{0x200D}) == 1);   // ZWJ is not combining in FTXUI
    CHECK(gp::glyph_width(char32_t{0x09}) == 1);     // controls draw as U+FFFD
    CHECK(gp::glyph_width(char32_t{0x9B}) == 1);
}

TEST_CASE("utf8: double-width glyphs and combining marks") {
    CHECK(gp::glyph_width(char32_t{0x61}) == 1);     // a
    CHECK(gp::glyph_width(char32_t{0x0301}) == 0);   // combining acute
    CHECK(gp::glyph_width(char32_t{0x65E5}) == 2);   // CJK
    CHECK(gp::glyph_width(char32_t{0xAC00}) == 2);   // Hangul
    CHECK(gp::glyph_width(char32_t{0xFF21}) == 2);   // fullwidth A
    CHECK(gp::glyph_width(char32_t{0x1F600}) == 2);  // emoji
    CHECK(gp::glyph_width(char32_t{0x20000}) == 2);  // CJK ext B
    CHECK(gp::glyph_width(char32_t{0x2500}) == 1);   // box drawing
    CHECK(gp::glyph_width(char32_t{0x28FF}) == 1);   // braille
    CHECK(gp::glyph_width(char32_t{0x2026}) == 1);   // ellipsis
    CHECK(gp::glyph_width(char32_t{0x0416}) == 1);   // Cyrillic
    CHECK(gp::utf8_width("日本") == 4);
    CHECK(gp::utf8_width("e\xCC\x81") == 1);  // e + U+0301
    CHECK(gp::utf8_truncate("日本語.exe", 5) == "日本…");
    CHECK(gp::utf8_truncate("日本語.exe", 10) == "日本語.exe");
    CHECK(gp::utf8_truncate("日本語", 4) == "日…");  // never splits a glyph
    CHECK(gp::utf8_width(gp::utf8_truncate("日本語", 4)) <= 4);
}

TEST_CASE("utf8: invalid sequences decode as U+FFFD") {
    const std::string_view fffd = "\xEF\xBF\xBD";
    auto check_all_fffd = [&](std::string_view s) {
        const auto g = gp::utf8_glyphs(s);
        REQUIRE_FALSE(g.empty());
        for (const auto x : g) CHECK(x == fffd);
    };
    check_all_fffd("\xC0\xAF");          // overlong '/'
    check_all_fffd("\xE0\x80\xAF");      // overlong 3-byte
    check_all_fffd("\xED\xA0\x80");      // UTF-16 surrogate
    check_all_fffd("\xF0\x80\x80\xAF");  // overlong 4-byte
    check_all_fffd("\xF4\x90\x80\x80");  // > U+10FFFF
    check_all_fffd("\xFF");
    check_all_fffd("\t");                // controls are sanitized too
    check_all_fffd("\n");
    check_all_fffd("\x1B");
    check_all_fffd("\x7F");
    check_all_fffd("\xC2\x85");          // C1 NEL
    CHECK(gp::utf8_glyphs("\xC2\x85").size() == 1);
    CHECK(gp::utf8_width("a\tb") == 3);
    CHECK(gp::utf8_truncate("a\xFF", 5) == "a\xEF\xBF\xBD");  // fits: sanitized copy
    CHECK(gp::utf8_truncate("a\x1B[31m", 10) == "a\xEF\xBF\xBD[31m");
    CHECK(gp::utf8_glyphs("\xC0\xAF").size() == 2);
    const auto mixed = gp::utf8_glyphs("a\xFFП");
    REQUIRE(mixed.size() == 3);
    CHECK(mixed[0] == "a");
    CHECK(mixed[1] == fffd);
    CHECK(mixed[2] == "П");
    gp::Painter p(3, 1);
    p.put(0, 0, "\xC0z", {1, 1, 1});
    CHECK(p.at(0, 0).glyph == fffd);
    CHECK(p.at(1, 0).glyph == "z");
}

#ifdef _WIN32
TEST_CASE("utf8: wide_to_utf8") {
    CHECK(gp::wide_to_utf8(L"\x041f\x0440\x0438") == "При");
    CHECK(gp::wide_to_utf8(L"") == "");
}
#endif

TEST_CASE("painter: put clips silently and returns cells advanced") {
    gp::Painter p(4, 2);
    CHECK(p.cols() == 4);
    CHECK(p.rows() == 2);
    CHECK(p.put(-2, 0, "ab", {1, 2, 3}) == 2);
    CHECK(p.row_text(0) == "    ");
    CHECK(p.put(4, 0, "xyz", {1, 2, 3}) == 3);
    CHECK(p.put(0, -1, "xyz", {1, 2, 3}) == 3);
    CHECK(p.put(0, 2, "xyz", {1, 2, 3}) == 3);
    CHECK(p.put(INT_MIN, INT_MAX, "xyz", {1, 2, 3}) == 3);
    CHECK(p.text() == "    \n    ");
    CHECK(p.put(-1, 1, "абвгде", {9, 9, 9}) == 6);
    CHECK(p.row_text(1) == "бвгд");
    CHECK(p.at(0, 1).fg == gp::Rgb{9, 9, 9});
}

TEST_CASE("painter: wide glyphs take two cells") {
    gp::Painter p(10, 2);
    CHECK(p.put(9, 0, "日", {1, 1, 1}) == 2);  // would cross the right edge
    CHECK(p.at(9, 0).glyph == " ");
    CHECK(gp::utf8_width(p.row_text(0)) == 10);
    CHECK(p.put(0, 1, "日x", {1, 1, 1}) == 3);  // returns cells advanced
    CHECK(p.at(0, 1).glyph == "日");
    CHECK(p.at(1, 1).glyph == "");
    CHECK(p.at(2, 1).glyph == "x");
    CHECK(p.row_text(1) == "日x       ");
    CHECK(gp::utf8_width(p.row_text(1)) == 10);
    CHECK(p.put(-1, 0, "日y", {1, 1, 1}) == 3);  // left half clipped
    CHECK(p.at(0, 0).glyph == " ");
    CHECK(p.at(1, 0).glyph == "y");
}

TEST_CASE("painter: overwriting half of a wide glyph leaves no orphan") {
    gp::Painter p(6, 1);
    p.put(0, 0, "日本", {1, 1, 1});  // cells 0-1, 2-3
    p.put(1, 0, "a", {2, 2, 2});      // into the continuation of 日
    CHECK(p.at(0, 0).glyph == " ");
    CHECK(p.at(1, 0).glyph == "a");
    CHECK(p.at(2, 0).glyph == "本");
    p.put(2, 0, "b", {2, 2, 2});      // into the lead of 本
    CHECK(p.at(2, 0).glyph == "b");
    CHECK(p.at(3, 0).glyph == " ");
    CHECK(p.row_text(0) == " ab   ");
    p.put(0, 0, "日本", {1, 1, 1});
    p.put(1, 0, "語", {3, 3, 3});      // straddles both
    CHECK(p.row_text(0) == " 語   ");  // " " + 語(2) + 3 spaces = 6 cells
    CHECK(gp::utf8_width(p.row_text(0)) == 6);
}

TEST_CASE("painter: combining marks join the previous cell") {
    gp::Painter p(4, 1);
    CHECK(p.put(0, 0, "e\xCC\x81x", {1, 1, 1}) == 2);
    CHECK(p.at(0, 0).glyph == "e\xCC\x81");
    CHECK(p.at(1, 0).glyph == "x");
    CHECK(p.put(0, 0, "\xCC\x81z", {1, 1, 1}) == 1);  // nothing before x=0: dropped
    CHECK(p.at(0, 0).glyph == "z");
    CHECK(p.put(1, 0, "\xCC\x81", {1, 1, 1}) == 0);  // previous cell not from this put
    CHECK(p.at(0, 0).glyph == "z");
    CHECK(p.at(1, 0).glyph == "x");
    p.put(2, 0, "日\xEF\xB8\x8F", {1, 1, 1});  // VS16 after a wide glyph
    CHECK(p.at(2, 0).glyph == "日\xEF\xB8\x8F");
    CHECK(p.at(3, 0).glyph == "");
    CHECK(gp::utf8_width(p.row_text(0)) == 4);
}

namespace {
// Paints through the app's copy path into an ftxui::Screen and returns
// Screen::ToString() split into rows with the SGR escapes removed.
std::vector<std::string> render_rows(const gp::Painter& p) {
    ftxui::Screen screen(p.cols(), p.rows());
    gp::copy_to_screen(p, screen, 0, 0, gp::Rgb{0, 0, 0});
    const std::string raw = screen.ToString();
    std::vector<std::string> rows(1);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\x1B' && i + 1 < raw.size() && raw[i + 1] == '[') {
            i += 2;
            while (i < raw.size() && !(raw[i] >= 0x40 && raw[i] <= 0x7E)) ++i;
        } else if (raw[i] == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n') {
            rows.emplace_back();
            ++i;
        } else {
            rows.back() += raw[i];
        }
    }
    return rows;
}
}  // namespace

TEST_CASE("painter: wide and joiner glyphs survive the ftxui::Screen path") {
    const int W = 8;
    gp::Painter p(W, 7);
    const gp::Rgb fg{200, 200, 200};
    p.put(0, 0, "日x", fg);
    p.put(0, 1, "\xF0\x9F\x9A\x80x", fg);       // rocket U+1F680 + x
    p.put(0, 2, "a\xE2\x80\x8D" "b", fg);       // a ZWJ b
    p.put(0, 3, "\xF0\x9F\x96\xA5x", fg);       // desktop computer U+1F5A5 + x
    p.put(0, 4, "\xE2\x9C\x85x", fg);           // U+2705 + x
    p.put(W - 1, 5, "日", fg);                  // clipped at the right edge
    p.put(0, 6, "П─⣿…e\xCC\x81z", fg);          // Cyrillic, box, braille, combining
    const auto rows = render_rows(p);
    REQUIRE(rows.size() == 7);
    CHECK(rows[0].find('x') != std::string::npos);
    CHECK(rows[1].find('x') != std::string::npos);
    CHECK(rows[2].find('b') != std::string::npos);
    CHECK(rows[3].find('x') != std::string::npos);
    CHECK(rows[4].find('x') != std::string::npos);
    CHECK(rows[6].find('z') != std::string::npos);
    for (int y = 0; y < 7; ++y) {
        CAPTURE(y);
        CHECK(ftxui::string_width(rows[static_cast<std::size_t>(y)]) == W);
        CHECK(ftxui::string_width(p.row_text(y)) == W);
        CHECK(gp::utf8_width(p.row_text(y)) == static_cast<std::size_t>(W));
    }
}

TEST_CASE("painter: bg kept unless given") {
    gp::Painter p(3, 1);
    p.set_bg(-5, 0, 100, {7, 7, 7});
    p.put(0, 0, "a", {1, 1, 1});
    CHECK(p.at(0, 0).bg == gp::Rgb{7, 7, 7});
    p.put(1, 0, "b", {1, 1, 1}, gp::Rgb{2, 2, 2}, true);
    CHECK(p.at(1, 0).bg == gp::Rgb{2, 2, 2});
    CHECK(p.at(1, 0).bold);
    CHECK(p.at(2, 0).bg == gp::Rgb{7, 7, 7});
}

TEST_CASE("box: rounded corners and title") {
    gp::Painter p(10, 4);
    const auto& t = aurora();
    gp::draw_box(p, {0, 0, 10, 4}, t.border.cpu, t, "cpu", 1);
    CHECK(p.at(0, 0).glyph == "╭");
    CHECK(p.at(9, 0).glyph == "╮");
    CHECK(p.at(0, 3).glyph == "╰");
    CHECK(p.at(9, 3).glyph == "╯");
    CHECK(p.row_text(0).find("cpu") != std::string::npos);
    CHECK(p.row_text(0) == "╭─┤¹cpu├─╮");
    CHECK(p.at(1, 1).glyph == " ");
    CHECK(p.at(9, 1).glyph == "│");
}

TEST_CASE("box: right and bottom labels only when they fit") {
    const auto& t = aurora();
    gp::Painter p(30, 3);
    gp::draw_box(p, {0, 0, 30, 3}, t.border.cpu, t, "cpu", 1, "R1", "B1");
    CHECK(p.row_text(0) == "╭─┤¹cpu├" + rep("─", 16) + "┤R1├─╮");
    CHECK(p.row_text(2) == "╰" + rep("─", 23) + "┤B1├─╯");
    gp::Painter q(12, 3);
    gp::draw_box(q, {0, 0, 12, 3}, t.border.cpu, t, "cpu", 1, "toolong", "toolongbottom");
    CHECK(q.row_text(0) == "╭─┤¹cpu├" + rep("─", 3) + "╮");
    CHECK(q.row_text(2) == "╰" + rep("─", 10) + "╯");
}

TEST_CASE("meter: filled cells coloured, rest faint") {
    gp::Painter p(10, 1);
    const auto& t = aurora();
    gp::draw_meter(p, 0, 0, 10, 0.5, t.cpu, t);
    int lit = 0;
    for (int i = 0; i < 10; ++i) {
        CHECK(p.at(i, 0).glyph == "■");
        if (p.at(i, 0).fg != t.faint) ++lit;
    }
    CHECK(lit == 5);
    CHECK(p.at(0, 0).fg == t.cpu.at(0.05));
}

TEST_CASE("spark: right aligned levels") {
    gp::Painter p(5, 1);
    const auto& t = aurora();
    const std::vector<double> d{0.0, 0.5, 1.0};
    gp::draw_spark(p, 0, 0, 5, d, t.cpu);
    CHECK(p.row_text(0) == "  ▁▅█");
}

TEST_CASE("graph: braille dots") {
    const auto& t = aurora();
    {
        gp::Painter p(1, 1);
        const std::vector<double> d{1.0, 0.0};
        gp::draw_graph(p, {0, 0, 1, 1}, d, t.cpu);
        CHECK(p.at(0, 0).glyph == "⡇");
    }
    {
        gp::Painter p(1, 1);
        const std::vector<double> d{1.0, 0.0};
        gp::draw_graph(p, {0, 0, 1, 1}, d, t.cpu, true);
        CHECK(p.at(0, 0).glyph == "⡇");
    }
    {
        gp::Painter p(1, 1);
        const std::vector<double> d{0.25, 0.25};
        gp::draw_graph(p, {0, 0, 1, 1}, d, t.cpu);
        CHECK(p.at(0, 0).glyph == "⣀");
    }
    {
        gp::Painter p(1, 2);
        const std::vector<double> d{0.004, 0.25};
        gp::draw_graph(p, {0, 0, 1, 2}, d, t.cpu);
        CHECK(p.at(0, 0).glyph == " ");
        CHECK(p.at(0, 1).glyph == "⢠");  // right column, 2 of 8 dots
    }
}

TEST_CASE("graph: block style") {
    const auto& t = aurora();
    gp::Painter p(3, 2);
    const std::vector<double> d{1.0, 0.25, 0.0};
    gp::draw_graph(p, {0, 0, 3, 2}, d, t.cpu, false, 1, false);
    CHECK(p.row_text(0) == "█  ");
    CHECK(p.row_text(1) == "█▄ ");
    gp::Painter q(3, 2);
    gp::draw_graph(q, {0, 0, 3, 2}, d, t.cpu, true, 1, false);
    CHECK(q.row_text(0) == "█▀ ");
    CHECK(q.row_text(1) == "█  ");
}

TEST_CASE("gauge: label, meter, value") {
    gp::Painter p(20, 1);
    const auto& t = aurora();
    gp::draw_gauge(p, 0, 0, 20, "TEMP", 0.5, t.temp, "58C", t);
    CHECK(p.row_text(0) == "TEMP " + rep("■", 11) + " 58C");
    CHECK(p.at(19, 0).bold);
}

TEST_CASE("widgets: oversized and degenerate rects stay inside a 3x2 painter") {
    const auto& t = aurora();
    const std::vector<double> d(600, 0.7);
    const gp::Rect rects[] = {{-5, -5, 50, 40}, {0, 0, 1000, 1000}, {2, 1, 9999, 9999},
                              {-100, 0, 3, 2},  {0, 0, 0, 0},       {0, 0, -4, -4},
                              {1, 1, INT_MAX, INT_MAX}, {INT_MIN, INT_MIN, INT_MAX, INT_MAX}};
    for (const auto& r : rects) {
        gp::Painter p(3, 2);
        gp::draw_box(p, r, t.border.cpu, t, "cpu", 1, "right", "bottom");
        gp::draw_box(p, r, t.border.cpu, t, "cpu", 99);
        gp::draw_meter(p, r.x, r.y, r.w, 0.5, t.cpu, t);
        gp::draw_spark(p, r.x, r.y, r.w, d, t.cpu);
        gp::draw_graph(p, r, d, t.cpu);
        gp::draw_graph(p, r, d, t.cpu, true);
        gp::draw_graph(p, r, d, t.cpu, false, 1, false);
        gp::draw_graph(p, r, d, t.cpu, true, 0, false);
        gp::draw_gauge(p, r.x, r.y, r.w, "LABEL", 0.5, t.cpu, "100%", t);
        CHECK(p.cols() == 3);
        CHECK(p.rows() == 2);
        CHECK(gp::utf8_width(p.row_text(0)) == 3);
        CHECK(gp::utf8_width(p.row_text(1)) == 3);
    }
}
