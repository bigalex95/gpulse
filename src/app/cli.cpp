#include "app/cli.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>

namespace gp {

namespace {

constexpr std::array<std::string_view, 4> kScenarios{"idle", "work", "game", "ml"};

bool parse_int(const std::string& s, int& out) {
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

}  // namespace

CliOptions parse_cli(const std::vector<std::string>& args) {
    CliOptions o;
    auto fail = [&o](std::string msg) {
        if (o.error.empty()) o.error = std::move(msg);
    };
    o.config_cmd = !args.empty() && args[0] == "config";
    for (std::size_t i = o.config_cmd ? 1 : 0; i < args.size() && o.error.empty(); ++i) {
        const std::string& a = args[i];
        if (o.config_cmd && a != "--config") {
            fail("config: unexpected argument '" + a + "' (only --config PATH)");
            continue;  // loop stops: error is set
        }
        const bool has_value = i + 1 < args.size();
        auto value = [&]() -> const std::string* {
            if (!has_value || args[i + 1].rfind("--", 0) == 0) {
                fail(a + " needs a value");
                return nullptr;
            }
            return &args[++i];
        };
        if (a == "--help" || a == "-h") {
            o.help = true;
        } else if (a == "--version") {
            o.version = true;
        } else if (a == "--demo") {
            o.demo = "work";
            if (has_value && args[i + 1].rfind("-", 0) != 0) {
                const std::string& s = args[++i];
                if (std::find(kScenarios.begin(), kScenarios.end(), s) == kScenarios.end())
                    fail("--demo: unknown scenario '" + s + "' (idle|work|game|ml)");
                o.demo = s;
            }
        } else if (a == "--theme") {
            if (const auto* v = value()) o.theme = *v;
        } else if (a == "--interval") {
            if (const auto* v = value()) {
                int ms = 0;
                if (parse_int(*v, ms)) o.interval_ms = ms;
                else o.bad_interval = *v;
            }
        } else if (a == "--config") {
            if (const auto* v = value()) o.config = std::filesystem::path(*v);  // argv code page
        } else if (a == "--install-shortcut") {
            o.install_shortcut = true;
        } else if (a == "--uninstall-shortcut") {
            o.uninstall_shortcut = true;
        } else if (a == "--print-config-path") {
            o.print_config_path = true;
        } else if (a == "--font-size") {
            if (const auto* v = value()) {
                int n = 0;
                if (parse_int(*v, n)) o.font_size = n;
                else fail("--font-size: '" + *v + "' is not a number");
            }
        } else {
            fail("unknown option '" + a + "'");
        }
    }
    if (o.error.empty() && o.font_size && !o.install_shortcut)
        fail("--font-size is only valid with --install-shortcut");
    if (o.error.empty() && o.install_shortcut && o.uninstall_shortcut)
        fail("--install-shortcut and --uninstall-shortcut exclude each other");
    return o;
}

std::vector<Theme> merge_themes(std::vector<Theme> user) {
    std::vector<Theme> all = builtin_themes();
    for (Theme& t : user) {
        const auto it = std::find_if(all.begin(), all.end(),
                                     [&](const Theme& b) { return b.name == t.name; });
        if (it != all.end()) *it = std::move(t);
        else all.push_back(std::move(t));
    }
    return all;
}

void apply_overrides(const CliOptions& cli, Config& cfg, const std::vector<Theme>& themes,
                     std::vector<std::string>& warnings) {
    if (cli.bad_interval)
        warnings.push_back("--interval: " + *cli.bad_interval + " is not a number, using " +
                           std::to_string(cfg.interval_ms));
    if (cli.interval_ms) {
        const int ms = std::clamp(*cli.interval_ms, 250, 5000);
        if (ms != *cli.interval_ms)
            warnings.push_back("--interval: " + std::to_string(*cli.interval_ms) +
                               " out of range (250-5000), using " + std::to_string(ms));
        cfg.interval_ms = ms;
    }
    auto known = [&](const std::string& name) {
        return std::any_of(themes.begin(), themes.end(),
                           [&](const Theme& t) { return t.name == name; });
    };
    if (cli.theme) {
        if (known(*cli.theme)) {
            cfg.theme = *cli.theme;
        } else {
            warnings.push_back("--theme: " + *cli.theme + " not found, using aurora");
            cfg.theme = "aurora";
        }
    } else if (!known(cfg.theme)) {
        warnings.push_back("theme: " + cfg.theme + " not found, using aurora");
        cfg.theme = "aurora";
    }
}

}  // namespace gp
