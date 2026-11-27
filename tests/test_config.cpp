#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "app_info.hpp"
#include "config/config.hpp"
#include "config/paths.hpp"
#include "core/panel_id.hpp"

using gp::Config;
using gp::PanelId;

namespace {
bool has_warning(const gp::ConfigLoad& l, std::string_view needle) {
    for (const auto& w : l.warnings)
        if (w.find(needle) != std::string::npos) return true;
    return false;
}
}  // namespace

TEST_CASE("panel_id: to_string and panel_from_string") {
    CHECK(gp::to_string(PanelId::Cpu) == "cpu");
    CHECK(gp::to_string(PanelId::Gpu) == "gpu");
    CHECK(gp::to_string(PanelId::Mem) == "mem");
    CHECK(gp::to_string(PanelId::Io) == "io");
    CHECK(gp::to_string(PanelId::Procs) == "procs");
    CHECK(gp::panel_from_string("procs") == PanelId::Procs);
    CHECK_FALSE(gp::panel_from_string("disk").has_value());
}

TEST_CASE("parse_config: empty text yields defaults without warnings") {
    auto l = gp::parse_config("");
    CHECK(l.warnings.empty());
    CHECK(l.cfg == Config{});
    CHECK(l.cfg.theme == "aurora");
    CHECK(l.cfg.interval_ms == 1000);
    CHECK(l.cfg.font_size == 10);
    CHECK(l.cfg.gpu == "auto");
    CHECK(l.cfg.graph_style == Config::GraphStyle::Braille);
    CHECK(l.cfg.temp_unit == Config::TempUnit::C);
}

TEST_CASE("parse_config: interval_ms out of range falls back with exact warning") {
    auto l = gp::parse_config("interval_ms = 99999\n");
    CHECK(l.cfg.interval_ms == 1000);
    REQUIRE(l.warnings.size() == 1);
    CHECK(l.warnings[0] == "interval_ms: 99999 out of range (250-5000), using 1000");
}

TEST_CASE("parse_config: valid values for every key") {
    auto l = gp::parse_config(
        "\xEF\xBB\xBF# comment\r\n"
        "theme = nord\r\n"
        "interval_ms = 500\r\n"
        "panel_order = procs cpu gpu mem io\r\n"
        "graph_style = block\r\n"
        "temp_unit = f\r\n"
        "gpu = 1\r\n"
        "font_size = 12\r\n");
    CHECK(l.warnings.empty());
    CHECK(l.cfg.theme == "nord");
    CHECK(l.cfg.interval_ms == 500);
    CHECK(l.cfg.panel_order ==
          std::vector<PanelId>{PanelId::Procs, PanelId::Cpu, PanelId::Gpu, PanelId::Mem,
                               PanelId::Io});
    CHECK(l.cfg.graph_style == Config::GraphStyle::Block);
    CHECK(l.cfg.temp_unit == Config::TempUnit::F);
    CHECK(l.cfg.gpu == "1");
    CHECK(l.cfg.font_size == 12);
}

TEST_CASE("parse_config: shown_panels hides unlisted panels") {
    auto l = gp::parse_config("shown_panels = cpu gpu\n");
    CHECK(l.warnings.empty());
    CHECK(l.cfg.visible == std::array<bool, 5>{true, true, false, false, false});
}

TEST_CASE("parse_config: invalid values fall back with warnings") {
    auto l = gp::parse_config(
        "font_size = 40\n"
        "graph_style = dots\n"
        "temp_unit = k\n"
        "interval_ms = fast\n"
        "panel_order = cpu cpu\n");
    CHECK(l.cfg == Config{});
    CHECK(l.warnings.size() == 5);
    CHECK(has_warning(l, "font_size: 40 out of range (6-32), using 10"));
    CHECK(has_warning(l, "graph_style: dots"));
    CHECK(has_warning(l, "temp_unit: k"));
    CHECK(has_warning(l, "interval_ms: fast"));
    CHECK(has_warning(l, "panel_order: cpu cpu"));
}

TEST_CASE("parse_config: gpu is auto (any case) or a non-negative index") {
    CHECK(gp::parse_config("gpu = AUTO\n").cfg.gpu == "auto");
    CHECK(gp::parse_config("gpu = 0\n").cfg.gpu == "0");
    CHECK(gp::parse_config("gpu = 007\n").cfg.gpu == "7");
    for (const char* bad : {"foo", "-1", "1x", "RTX 3050", "99999999999"}) {
        auto l = gp::parse_config(std::string("gpu = ") + bad + "\n");
        CHECK_MESSAGE(l.cfg.gpu == "auto", bad);
        REQUIRE_MESSAGE(l.warnings.size() == 1, bad);
        CHECK(l.warnings[0] == std::string("gpu: ") + bad + " is not auto or a GPU index, using auto");
    }
}

TEST_CASE("parse_config: unknown keys are not warnings") {
    auto l = gp::parse_config("my_key = 1\n");
    CHECK(l.warnings.empty());
    CHECK(l.cfg == Config{});
}

TEST_CASE("write_config: keeps comments and unknown keys, rewrites known keys") {
    const std::string original = "# note\nmy_key = 1\ntheme = aurora\n";
    Config c;
    c.theme = "nord";
    const std::string out = gp::write_config(c, original);
    CHECK(out.find("# note") != std::string::npos);
    CHECK(out.find("my_key = 1") != std::string::npos);
    CHECK(out.find("theme = nord") != std::string::npos);
    CHECK(out.find("theme = aurora") == std::string::npos);
    CHECK(out.find("# note\nmy_key = 1\ntheme = nord\n") == 0);  // order kept, in place
    auto l = gp::parse_config(out);
    CHECK(l.warnings.empty());
    CHECK(l.cfg == c);
}

TEST_CASE("write_config: appends missing keys with a comment above each") {
    const std::string out = gp::write_config(Config{}, "");
    for (const char* key : {"theme", "interval_ms", "shown_panels", "panel_order",
                            "graph_style", "temp_unit", "gpu", "font_size"}) {
        auto pos = out.find(std::string("\n") + key + " = ");
        REQUIRE_MESSAGE(pos != std::string::npos, key);
        // line before the key line is a comment
        auto prev = out.rfind('\n', pos - 1);
        prev = prev == std::string::npos ? 0 : prev + 1;
        CHECK(out[prev] == '#');
    }
    CHECK(gp::parse_config(out).cfg == Config{});
}

TEST_CASE("write_config: non-default config round-trips") {
    Config c;
    c.theme = "btop";
    c.interval_ms = 250;
    c.visible = {false, true, true, false, true};
    c.panel_order = {PanelId::Io, PanelId::Mem, PanelId::Procs, PanelId::Gpu, PanelId::Cpu};
    c.graph_style = Config::GraphStyle::Block;
    c.temp_unit = Config::TempUnit::F;
    c.gpu = "2";
    c.font_size = 6;
    auto l = gp::parse_config(gp::write_config(c, "theme = nord\n# keep\n"));
    CHECK(l.warnings.empty());
    CHECK(l.cfg == c);
}

TEST_CASE("paths: config_file is <config_dir>/<APP_NAME>.conf") {
    const auto dir = gp::config_dir();
    CHECK(dir.filename() == std::filesystem::path(std::string(gp::kAppName)));
    CHECK(gp::config_file() == dir / (std::string(gp::kAppName) + ".conf"));
}

#ifdef _WIN32
TEST_CASE("paths: no APPDATA gives an empty path, never a relative dir") {
    char* old = nullptr;
    std::size_t len = 0;
    const bool had = _dupenv_s(&old, &len, "APPDATA") == 0 && old != nullptr;
    const std::string saved = had ? old : "";
    std::free(old);
    _putenv_s("APPDATA", "");  // unset
    const auto dir = gp::config_dir();
    const auto file = gp::config_file();
    if (had) _putenv_s("APPDATA", saved.c_str());
    CHECK(dir.empty());
    CHECK(file.empty());
}
#else
TEST_CASE("paths: no XDG_CONFIG_HOME/HOME gives an empty path, never a relative dir") {
    struct Saved {
        const char* name;
        bool had;
        std::string value;
    };
    Saved saved[] = {{"XDG_CONFIG_HOME", false, {}}, {"HOME", false, {}}};
    for (auto& s : saved) {
        if (const char* v = std::getenv(s.name)) {
            s.had = true;
            s.value = v;
        }
        unsetenv(s.name);
    }
    const auto dir = gp::config_dir();
    const auto file = gp::config_file();
    for (const auto& s : saved)
        if (s.had) setenv(s.name, s.value.c_str(), 1);
    CHECK(dir.empty());
    CHECK(file.empty());
}
#endif

TEST_CASE("save_config_file then load_config_file returns the saved config") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "gpulse_config_test";
    fs::remove_all(dir);
    const fs::path file = dir / "sub" / "test.conf";

    CHECK(gp::load_config_file(file).cfg == Config{});  // missing -> defaults
    CHECK(gp::load_config_file(file).warnings.empty());

    Config c;
    c.theme = "nord";
    c.interval_ms = 2000;
    c.visible = {true, false, true, true, false};
    c.temp_unit = Config::TempUnit::F;
    REQUIRE(gp::save_config_file(file, c));
    auto l = gp::load_config_file(file);

    // second save keeps an unknown key added by the user
    { std::ofstream(file, std::ios::app) << "my_key = 1\n"; }
    REQUIRE(gp::save_config_file(file, c));
    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    in.close();
    const bool tmp_left = fs::exists(dir / "sub" / "test.conf.tmp");

    fs::remove_all(dir);
    CHECK(l.warnings.empty());
    CHECK(l.cfg == c);
    CHECK(ss.str().find("my_key = 1") != std::string::npos);
    CHECK_FALSE(tmp_left);
}
