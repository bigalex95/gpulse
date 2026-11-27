#include "config/config.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <system_error>

namespace gp {

namespace {

constexpr std::string_view kBom = "\xEF\xBB\xBF";

struct KeyInfo {
    std::string_view key;
    std::string_view comment;
};

// Order used when appending missing keys.
constexpr KeyInfo kKeys[] = {
    {"theme", "# Color theme: aurora, btop, nord or a user theme name"},
    {"interval_ms", "# Refresh interval in milliseconds (250-5000)"},
    {"shown_panels", "# Visible panels, space separated: cpu gpu mem io procs"},
    {"panel_order", "# Panel order in one-column mode, space separated"},
    {"graph_style", "# Graph style: braille or block"},
    {"temp_unit", "# Temperature unit: c or f"},
    {"gpu", "# GPU to show: auto or adapter index (0, 1, ...)"},
    {"font_size", "# Font size used by --install-shortcut (6-32)"},
};

std::string_view trim(std::string_view s) {
    const char* ws = " \t\r\n";
    auto b = s.find_first_not_of(ws);
    if (b == std::string_view::npos) return {};
    auto e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

// Splits off the next line (without '\n'); `text` advances past it.
std::string_view next_line(std::string_view& text) {
    auto nl = text.find('\n');
    std::string_view line = text.substr(0, nl);
    text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    return line;
}

// Returns the key of a "key = value" line, or empty for comments/blank/malformed.
std::string_view line_key(std::string_view line, std::string_view* value = nullptr) {
    line = trim(line);
    if (line.empty() || line.front() == '#') return {};
    auto eq = line.find('=');
    if (eq == std::string_view::npos) return {};
    if (value) *value = trim(line.substr(eq + 1));
    return trim(line.substr(0, eq));
}

std::vector<std::string_view> split_ws(std::string_view s) {
    std::vector<std::string_view> out;
    while (true) {
        auto b = s.find_first_not_of(" \t");
        if (b == std::string_view::npos) break;
        s.remove_prefix(b);
        auto e = s.find_first_of(" \t");
        out.push_back(s.substr(0, e));
        if (e == std::string_view::npos) break;
        s.remove_prefix(e);
    }
    return out;
}

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return r;
}

std::string join_panels(const std::vector<PanelId>& v) {
    std::string r;
    for (PanelId p : v) {
        if (!r.empty()) r += ' ';
        r += to_string(p);
    }
    return r;
}

std::string value_of(const Config& c, std::string_view key) {
    if (key == "theme") return c.theme;
    if (key == "interval_ms") return std::to_string(c.interval_ms);
    if (key == "shown_panels") {
        std::vector<PanelId> shown;
        for (PanelId p : kAllPanels)
            if (c.visible[static_cast<size_t>(p)]) shown.push_back(p);
        return join_panels(shown);
    }
    if (key == "panel_order") return join_panels(c.panel_order);
    if (key == "graph_style") return c.graph_style == Config::GraphStyle::Block ? "block" : "braille";
    if (key == "temp_unit") return c.temp_unit == Config::TempUnit::F ? "f" : "c";
    if (key == "gpu") return c.gpu;
    if (key == "font_size") return std::to_string(c.font_size);
    return {};
}

bool is_known(std::string_view key) {
    return std::any_of(std::begin(kKeys), std::end(kKeys),
                       [&](const KeyInfo& k) { return k.key == key; });
}

class Parser {
public:
    ConfigLoad out;

    void handle(std::string_view key, std::string_view value) {
        Config& c = out.cfg;
        const Config d;
        if (key == "theme") {
            if (value.empty()) return empty(key, d.theme);
            c.theme = std::string(value);
        } else if (key == "gpu") {
            if (value.empty()) return empty(key, d.gpu);
            // "auto" (any case) or a non-negative adapter index.
            if (lower(value) == "auto") {
                c.gpu = "auto";
                return;
            }
            int idx = -1;
            const auto [p, ec] = std::from_chars(value.data(), value.data() + value.size(), idx);
            if (ec == std::errc{} && p == value.data() + value.size() && idx >= 0) {
                c.gpu = std::to_string(idx);
            } else {
                c.gpu = d.gpu;
                warn(key, value, "is not auto or a GPU index", d.gpu);
            }
        } else if (key == "interval_ms") {
            int_in_range(key, value, 250, 5000, c.interval_ms, d.interval_ms);
        } else if (key == "font_size") {
            int_in_range(key, value, 6, 32, c.font_size, d.font_size);
        } else if (key == "graph_style") {
            const auto v = lower(value);
            if (v == "braille") c.graph_style = Config::GraphStyle::Braille;
            else if (v == "block") c.graph_style = Config::GraphStyle::Block;
            else warn(key, value, "is not braille or block", "braille");
        } else if (key == "temp_unit") {
            const auto v = lower(value);
            if (v == "c") c.temp_unit = Config::TempUnit::C;
            else if (v == "f") c.temp_unit = Config::TempUnit::F;
            else warn(key, value, "is not c or f", "c");
        } else if (key == "shown_panels") {
            shown_panels(value);
        } else if (key == "panel_order") {
            panel_order(value);
        }
        // Unknown keys: ignored here, preserved by write_config.
    }

private:
    void warn(std::string_view key, std::string_view value, std::string_view problem,
              std::string_view def) {
        out.warnings.push_back(std::string(key) + ": " + std::string(value) + " " +
                               std::string(problem) + ", using " + std::string(def));
    }
    void empty(std::string_view key, std::string_view def) {
        out.warnings.push_back(std::string(key) + ": empty value, using " + std::string(def));
    }

    void int_in_range(std::string_view key, std::string_view value, int lo, int hi, int& dst,
                      int def) {
        if (value.empty()) return empty(key, std::to_string(def));
        int v = 0;
        auto [p, ec] = std::from_chars(value.data(), value.data() + value.size(), v);
        if (ec == std::errc::result_out_of_range ||
            (ec == std::errc{} && p == value.data() + value.size() && (v < lo || v > hi))) {
            dst = def;
            return warn(key, value,
                        "out of range (" + std::to_string(lo) + "-" + std::to_string(hi) + ")",
                        std::to_string(def));
        }
        if (ec != std::errc{} || p != value.data() + value.size()) {
            dst = def;
            return warn(key, value, "is not a number", std::to_string(def));
        }
        dst = v;
    }

    void shown_panels(std::string_view value) {
        const std::string def = "cpu gpu mem io procs";
        const auto names = split_ws(value);
        if (names.empty()) return empty("shown_panels", def);
        std::array<bool, 5> vis{};
        for (auto n : names) {
            auto p = panel_from_string(lower(n));
            if (!p) {
                out.cfg.visible = Config{}.visible;
                return warn("shown_panels", value,
                            "contains unknown panel '" + std::string(n) + "'", def);
            }
            vis[static_cast<size_t>(*p)] = true;
        }
        out.cfg.visible = vis;
    }

    void panel_order(std::string_view value) {
        const std::string def = "cpu gpu mem io procs";
        const auto names = split_ws(value);
        if (names.empty()) return empty("panel_order", def);
        std::vector<PanelId> order;
        for (auto n : names) {
            auto p = panel_from_string(lower(n));
            if (!p) {
                out.cfg.panel_order = Config{}.panel_order;
                return warn("panel_order", value,
                            "contains unknown panel '" + std::string(n) + "'", def);
            }
            if (std::find(order.begin(), order.end(), *p) != order.end()) {
                out.cfg.panel_order = Config{}.panel_order;
                return warn("panel_order", value,
                            "lists '" + std::string(n) + "' twice", def);
            }
            order.push_back(*p);
        }
        // Panels not mentioned keep their default relative order at the end.
        for (PanelId p : kAllPanels)
            if (std::find(order.begin(), order.end(), p) == order.end()) order.push_back(p);
        out.cfg.panel_order = std::move(order);
    }
};

}  // namespace

ConfigLoad parse_config(std::string_view text) {
    if (text.starts_with(kBom)) text.remove_prefix(kBom.size());
    Parser parser;
    while (!text.empty()) {
        std::string_view value;
        std::string_view key = line_key(next_line(text), &value);
        if (!key.empty()) parser.handle(key, value);
    }
    return std::move(parser.out);
}

std::string write_config(const Config& cfg, std::string_view original_text) {
    if (original_text.starts_with(kBom)) original_text.remove_prefix(kBom.size());
    const std::string_view eol =
        original_text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";

    std::string out;
    std::vector<std::string_view> written;
    std::string_view text = original_text;
    while (!text.empty()) {
        std::string_view line = next_line(text);
        if (line.ends_with('\r')) line.remove_suffix(1);
        std::string_view key = line_key(line);
        if (!key.empty() && is_known(key)) {
            out += key;
            out += " = ";
            out += value_of(cfg, key);
            written.push_back(key);
        } else {
            out += line;
        }
        out += eol;
    }

    for (const KeyInfo& k : kKeys) {
        if (std::find(written.begin(), written.end(), k.key) != written.end()) continue;
        if (!out.empty()) out += eol;
        out += k.comment;
        out += eol;
        out += k.key;
        out += " = ";
        out += value_of(cfg, k.key);
        out += eol;
    }
    return out;
}

ConfigLoad load_config_file(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return {};
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        ConfigLoad l;
        const auto u8 = file.u8string();
        l.warnings.push_back("config: cannot read " + std::string(u8.begin(), u8.end()) +
                             ", using defaults");
        return l;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return parse_config(ss.str());
}

bool save_config_file(const std::filesystem::path& file, const Config& cfg) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (file.has_parent_path()) {
        fs::create_directories(file.parent_path(), ec);
        if (ec) return false;
    }

    std::string original;
    if (fs::exists(file, ec)) {
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        original = ss.str();
    }

    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const std::string text = write_config(cfg, original);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, file, ec);  // replaces an existing file atomically
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace gp
