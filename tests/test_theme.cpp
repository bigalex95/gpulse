#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/color.hpp"
#include "ui/theme.hpp"

namespace {
gp::Rgb hex(const char* s) { return *gp::parse_hex(s); }
const gp::Theme& aurora() { return gp::builtin_themes().front(); }
}  // namespace

TEST_CASE("builtin themes: three in order with mockup values") {
    const auto& t = gp::builtin_themes();
    REQUIRE(t.size() == 3);
    CHECK(t[0].name == "aurora");
    CHECK(t[1].name == "btop");
    CHECK(t[2].name == "nord");
    CHECK(t[0].bg == hex("#0a0d14"));
    CHECK(t[1].cpu.stops.size() == 3);
    CHECK(t[0].border.procs == hex("#f15bb5"));
    CHECK(t[0].net_up.stops == std::vector<gp::Rgb>{hex("#f15bb5"), hex("#f9c74f")});
    CHECK(t[2].nv == hex("#a3be8c"));
    for (const auto& th : t) CHECK(th.intel == hex("#3b82f6"));
}

TEST_CASE("Gradient::at interpolates stops") {
    gp::Gradient g{{hex("#000000"), hex("#ffffff")}};
    CHECK(g.at(0.0) == hex("#000000"));
    CHECK(g.at(1.0) == hex("#ffffff"));
}

TEST_CASE("parse_theme: missing keys inherit from aurora") {
    std::vector<std::string> errors;
    auto t = gp::parse_theme("# comment\nbg = #101010\n", "mine", errors);
    REQUIRE(t.has_value());
    CHECK(errors.empty());
    CHECK(t->name == "mine");
    CHECK(t->bg == hex("#101010"));
    CHECK(t->fg == aurora().fg);
    CHECK(t->cpu.stops == aurora().cpu.stops);
}

TEST_CASE("parse_theme: bad hex records error and inherits") {
    std::vector<std::string> errors;
    auto t = gp::parse_theme("bg = #101010\nfg = red\n", "x", errors);
    REQUIRE(t.has_value());
    CHECK(errors.size() == 1);
    CHECK(t->fg == aurora().fg);
}

TEST_CASE("parse_theme: gradient with 5 colors is an error") {
    std::vector<std::string> errors;
    auto t = gp::parse_theme(
        "bg = #101010\ngrad_cpu = #000000 #111111 #222222 #333333 #444444\n", "x", errors);
    REQUIRE(t.has_value());
    CHECK(errors.size() == 1);
    CHECK(t->cpu.stops == aurora().cpu.stops);
}

TEST_CASE("parse_theme: valid gradient and border keys") {
    std::vector<std::string> errors;
    auto t = gp::parse_theme("grad_net_up = #000000 #ffffff\nborder_io = #123456\n", "x", errors);
    REQUIRE(t.has_value());
    CHECK(errors.empty());
    CHECK(t->net_up.stops == std::vector<gp::Rgb>{hex("#000000"), hex("#ffffff")});
    CHECK(t->border.io == hex("#123456"));
}

TEST_CASE("parse_theme: no valid key yields nullopt") {
    std::vector<std::string> errors;
    CHECK_FALSE(gp::parse_theme("# only comments\n\nfoo = #000000\nfg = red\n", "x", errors));
    CHECK_FALSE(errors.empty());
}

TEST_CASE("load_user_themes reads *.theme files named by stem") {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "gpulse_theme_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir / "dark.theme") << "bg = #010203\n";
    std::ofstream(dir / "ignored.txt") << "bg = #010203\n";
    auto themes = gp::load_user_themes(dir);
    fs::remove_all(dir);
    REQUIRE(themes.size() == 1);
    CHECK(themes[0].name == "dark");
    CHECK(themes[0].bg == hex("#010203"));
    CHECK(gp::load_user_themes(dir / "missing").empty());
}

TEST_CASE("parse_theme: unknown key is an error") {
    std::vector<std::string> errors;
    auto t = gp::parse_theme("bg = #101010\nbogus = #000000\n", "x", errors);
    REQUIRE(t.has_value());
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].find("bogus") != std::string::npos);
}

TEST_CASE("parse_theme: leading UTF-8 BOM is stripped") {
    std::vector<std::string> errors;
    auto t = gp::parse_theme("\xEF\xBB\xBF" "bg = #101010\n", "x", errors);
    REQUIRE(t.has_value());
    CHECK(errors.empty());
    CHECK(t->bg == hex("#101010"));
}

TEST_CASE("load_user_themes reports warnings and skips files without valid keys") {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "gpulse_theme_warn_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir / "bad.theme") << "fg = red\n";
    std::ofstream(dir / "bom.theme", std::ios::binary) << "\xEF\xBB\xBF" "bg = #010203\n";
    std::vector<std::string> warnings;
    auto themes = gp::load_user_themes(dir, &warnings);
    fs::remove_all(dir);
    REQUIRE(themes.size() == 1);
    CHECK(themes[0].name == "bom");
    CHECK(themes[0].bg == hex("#010203"));
    REQUIRE(warnings.size() == 2);  // invalid color + skipped file
    CHECK(warnings[0].starts_with("bad:"));
    CHECK(warnings[1].find("skipped") != std::string::npos);
}
