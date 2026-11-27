#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

#include "app/cli.hpp"
#include "app_info.hpp"
#include "platform/launcher.hpp"

namespace {

#ifdef _WIN32
std::string read_file(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
#endif

bool contains(const std::string& s, const std::string& part) {
    return s.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("launcher: font size validation") {
    CHECK_FALSE(gp::valid_font_size(5));
    CHECK(gp::valid_font_size(6));
    CHECK(gp::valid_font_size(10));
    CHECK(gp::valid_font_size(32));
    CHECK_FALSE(gp::valid_font_size(33));
    CHECK_FALSE(gp::valid_font_size(-1));
}

TEST_CASE("launcher: out-of-range font size is rejected with exit code 2") {
    // Returns before touching any file.
    CHECK(gp::install_shortcut(5) == 2);
    CHECK(gp::install_shortcut(33) == 2);
}

TEST_CASE("launcher: Windows Terminal fragment") {
    const std::string j = gp::make_wt_fragment("C:\\a b\\gpulse.exe", 9);
    const std::string name(gp::kAppName);
    CHECK(j.front() == '{');
    CHECK(j.back() == '}');
    CHECK(contains(j, "\"profiles\":[{"));
    CHECK(contains(j, "\"name\":\"" + name + "\""));
    CHECK(contains(j, "\"size\":9"));
    CHECK(contains(j, "\"commandline\":\"\\\"C:\\\\a b\\\\gpulse.exe\\\"\""));
    CHECK(contains(j, "\"icon\":\"C:\\\\a b\\\\gpulse.exe\""));
    CHECK(contains(j, "\"padding\":\"2\""));
    CHECK(contains(j, "\"closeOnExit\":\"always\""));
    CHECK(contains(j, "\"hidden\":false"));
}

TEST_CASE("launcher: JSON escaping") {
    CHECK(gp::json_escape("a\"b\\c") == "a\\\"b\\\\c");
    CHECK(gp::json_escape(std::string("x\ny\t\x01", 5)) == "x\\u000ay\\u0009\\u0001");
    // Non-ASCII stays UTF-8 (Windows Terminal reads UTF-8).
    CHECK(gp::json_escape("C:\\Users\\\xD0\x90\xD0\xBB\xD0\xB8") ==
          "C:\\\\Users\\\\\xD0\x90\xD0\xBB\xD0\xB8");
    CHECK(gp::json_escape("") == "");
}

TEST_CASE("cli: shortcut flags") {
    auto o = gp::parse_cli({"--install-shortcut"});
    CHECK(o.error.empty());
    CHECK(o.install_shortcut);
    CHECK_FALSE(o.font_size);

    o = gp::parse_cli({"--install-shortcut", "--font-size", "12"});
    CHECK(o.error.empty());
    CHECK(o.install_shortcut);
    CHECK(o.font_size == 12);

    o = gp::parse_cli({"--font-size", "40", "--install-shortcut"});
    CHECK(o.error.empty());  // range is checked by install_shortcut (exit 2)
    CHECK(o.font_size == 40);

    o = gp::parse_cli({"--uninstall-shortcut"});
    CHECK(o.error.empty());
    CHECK(o.uninstall_shortcut);

    CHECK_FALSE(gp::parse_cli({"--font-size", "12"}).error.empty());  // needs --install-shortcut
    CHECK_FALSE(gp::parse_cli({"--install-shortcut", "--font-size"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--install-shortcut", "--font-size", "big"}).error.empty());
    CHECK_FALSE(
        gp::parse_cli({"--install-shortcut", "--font-size", "--uninstall-shortcut"}).error.empty());
    CHECK_FALSE(gp::parse_cli({"--install-shortcut", "--uninstall-shortcut"}).error.empty());
}

#ifdef _WIN32

TEST_CASE("launcher: install and uninstall into a temp directory") {
    namespace fs = std::filesystem;
    const fs::path base = fs::temp_directory_path() / "gpulse_launcher_test";
    std::error_code ec;
    fs::remove_all(base, ec);

    gp::detail::LauncherPaths paths;
    paths.fragment_file = base / "Fragments" / "app" / "app.json";
    paths.shortcut = base / "Programs" / "app.lnk";
    paths.wt_exe = base / "no-wt" / "wt.exe";  // missing: fallback shortcut
    const fs::path exe = base / fs::path(u8"bin А") / "app.exe";  // non-ASCII directory

    std::ostringstream out;
    REQUIRE(gp::detail::install_shortcut_at(paths, exe, 11, out) == 0);
    CHECK(fs::exists(paths.fragment_file));
    CHECK(fs::exists(paths.shortcut));
    const std::string json = read_file(paths.fragment_file);
    CHECK(json.rfind("\xEF\xBB\xBF", 0) != 0);  // no BOM
    CHECK(contains(json, "\"size\":11"));
    CHECK(contains(json, "bin \xD0\x90"));  // UTF-8 path
    CHECK(contains(out.str(), "Pin to taskbar"));
    CHECK(contains(out.str(), "console"));  // wt.exe missing -> console-font note

    // Bad font size: nothing written.
    CHECK(gp::detail::install_shortcut_at(paths, exe, 99, out) == 2);

    CHECK(gp::detail::uninstall_shortcut_at(paths, out) == 0);
    CHECK_FALSE(fs::exists(paths.fragment_file));
    CHECK_FALSE(fs::exists(paths.fragment_file.parent_path()));
    CHECK_FALSE(fs::exists(paths.shortcut));
    // Missing files are ignored, and said so.
    std::ostringstream none;
    CHECK(gp::detail::uninstall_shortcut_at(paths, none) == 0);
    CHECK(contains(none.str(), "Nothing to remove"));

    // wt.exe present: no console-font note.
    fs::create_directories(paths.wt_exe.parent_path());
    std::ofstream(paths.wt_exe) << "stub";
    std::ostringstream out2;
    REQUIRE(gp::detail::install_shortcut_at(paths, exe, 10, out2) == 0);
    CHECK(fs::exists(paths.shortcut));
    CHECK_FALSE(contains(out2.str(), "console"));
    CHECK(gp::detail::uninstall_shortcut_at(paths, out2) == 0);

    fs::remove_all(base, ec);
}

TEST_CASE("launcher: failed shortcut removes the profile again") {
    namespace fs = std::filesystem;
    const fs::path base = fs::temp_directory_path() / "gpulse_launcher_fail_test";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base);
    std::ofstream(base / "blocker") << "a file, not a directory";

    gp::detail::LauncherPaths paths;
    paths.fragment_file = base / "Fragments" / "app" / "app.json";
    paths.shortcut = base / "blocker" / "app.lnk";  // parent is a file: cannot be created
    paths.wt_exe = base / "no-wt" / "wt.exe";
    std::ostringstream out;
    CHECK(gp::detail::install_shortcut_at(paths, base / "app.exe", 11, out) == 1);
    CHECK(contains(out.str(), "cannot create"));
    CHECK(contains(out.str(), "removed"));
    CHECK_FALSE(fs::exists(paths.fragment_file));
    fs::remove_all(base, ec);
}

TEST_CASE("launcher: uninstall without %LOCALAPPDATA%/%APPDATA% is an error") {
    std::ostringstream out;
    CHECK(gp::detail::uninstall_shortcut_at({}, out) == 1);
    CHECK(contains(out.str(), "%LOCALAPPDATA%"));
}

#endif
