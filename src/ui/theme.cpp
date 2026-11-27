#include "ui/theme.hpp"

#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <system_error>

namespace gp {

namespace {

Rgb H(const char* s) { return parse_hex(s).value_or(Rgb{0, 0, 0}); }

Gradient G(std::initializer_list<const char*> hexes) {
    Gradient g;
    for (const char* h : hexes) g.stops.push_back(H(h));
    return g;
}

Theme make_aurora() {
    Theme t;
    t.name = "aurora";
    t.bg = H("#0a0d14"); t.fg = H("#c5cde0"); t.dim = H("#5c6680"); t.faint = H("#1c2232");
    t.title = H("#ffffff"); t.sel = H("#1e2844"); t.accent = H("#7af0c1");
    t.border = {H("#2ec4b6"), H("#9b5de5"), H("#f9c74f"), H("#4cc9f0"), H("#f15bb5")};
    t.cpu = G({"#2ec4b6", "#90f1a0", "#f9c74f", "#f94160"});
    t.gpu = G({"#4cc9f0", "#7b6cff", "#c77dff", "#f15bb5"});
    t.vram = G({"#5e60ce", "#9b5de5", "#f15bb5"});
    t.mem = G({"#f9c74f", "#f8961e", "#f94144"});
    t.temp = G({"#4cc9f0", "#90f1a0", "#f9c74f", "#f94144"});
    t.pwr = G({"#90f1a0", "#f9c74f", "#f94144"});
    t.net = G({"#4cc9f0", "#5e60ce"});
    t.net_up = G({"#f15bb5", "#f9c74f"});
    t.disk = G({"#2ec4b6", "#f9c74f", "#f94144"});
    t.cache = H("#33639b"); t.nv = H("#76b900"); t.amd = H("#ff4d5e"); t.intel = H("#3b82f6");
    return t;
}

Theme make_btop() {
    Theme t;
    t.name = "btop";
    t.bg = H("#0c0c0c"); t.fg = H("#cccccc"); t.dim = H("#6a6a6a"); t.faint = H("#262626");
    t.title = H("#eeeeee"); t.sel = H("#5a1c1c"); t.accent = H("#ff5f5f");
    t.border = {H("#556d59"), H("#6a5a8a"), H("#6c6c4b"), H("#5c588d"), H("#805252")};
    t.cpu = G({"#77ca9b", "#cbc06c", "#dc4c4c"});
    t.gpu = G({"#4897d4", "#5474e8", "#f750ff"});
    t.vram = G({"#4897d4", "#5474e8", "#f750ff"});
    t.mem = G({"#d9626d", "#ff4769"});
    t.temp = G({"#4897d4", "#5474e8", "#ff40b6"});
    t.pwr = G({"#77ca9b", "#cbc06c", "#dc4c4c"});
    t.net = G({"#4897d4", "#5474e8", "#f750ff"});
    t.net_up = G({"#cbc06c", "#dc4c4c"});
    t.disk = G({"#77ca9b", "#cbc06c", "#dc4c4c"});
    t.cache = H("#2a6db3"); t.nv = H("#76b900"); t.amd = H("#e05555"); t.intel = H("#3b82f6");
    return t;
}

Theme make_nord() {
    Theme t;
    t.name = "nord";
    t.bg = H("#2e3440"); t.fg = H("#d8dee9"); t.dim = H("#7b88a1"); t.faint = H("#3b4252");
    t.title = H("#eceff4"); t.sel = H("#434c5e"); t.accent = H("#88c0d0");
    t.border = {H("#88c0d0"), H("#b48ead"), H("#ebcb8b"), H("#81a1c1"), H("#bf616a")};
    t.cpu = G({"#a3be8c", "#ebcb8b", "#d08770", "#bf616a"});
    t.gpu = G({"#88c0d0", "#81a1c1", "#b48ead"});
    t.vram = G({"#81a1c1", "#b48ead"});
    t.mem = G({"#ebcb8b", "#d08770", "#bf616a"});
    t.temp = G({"#88c0d0", "#a3be8c", "#ebcb8b", "#bf616a"});
    t.pwr = G({"#a3be8c", "#ebcb8b", "#bf616a"});
    t.net = G({"#88c0d0", "#5e81ac"});
    t.net_up = G({"#b48ead", "#ebcb8b"});
    t.disk = G({"#a3be8c", "#ebcb8b", "#bf616a"});
    t.cache = H("#5e81ac"); t.nv = H("#a3be8c"); t.amd = H("#bf616a"); t.intel = H("#3b82f6");
    return t;
}

std::string_view trim(std::string_view s) {
    const char* ws = " \t\r\n";
    auto b = s.find_first_not_of(ws);
    if (b == std::string_view::npos) return {};
    auto e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

Rgb* color_field(Theme& t, std::string_view k) {
    if (k == "bg") return &t.bg;
    if (k == "fg") return &t.fg;
    if (k == "dim") return &t.dim;
    if (k == "faint") return &t.faint;
    if (k == "title") return &t.title;
    if (k == "sel") return &t.sel;
    if (k == "accent") return &t.accent;
    if (k == "cache") return &t.cache;
    if (k == "nv") return &t.nv;
    if (k == "amd") return &t.amd;
    if (k == "intel") return &t.intel;
    if (k == "border_cpu") return &t.border.cpu;
    if (k == "border_gpu") return &t.border.gpu;
    if (k == "border_mem") return &t.border.mem;
    if (k == "border_io") return &t.border.io;
    if (k == "border_procs") return &t.border.procs;
    return nullptr;
}

Gradient* gradient_field(Theme& t, std::string_view k) {
    if (k == "grad_cpu") return &t.cpu;
    if (k == "grad_gpu") return &t.gpu;
    if (k == "grad_vram") return &t.vram;
    if (k == "grad_mem") return &t.mem;
    if (k == "grad_temp") return &t.temp;
    if (k == "grad_pwr") return &t.pwr;
    if (k == "grad_net") return &t.net;
    if (k == "grad_net_up") return &t.net_up;
    if (k == "grad_disk") return &t.disk;
    return nullptr;
}

}  // namespace

Rgb Gradient::at(double t) const { return gradient(stops, t); }

const std::vector<Theme>& builtin_themes() {
    static const std::vector<Theme> themes{make_aurora(), make_btop(), make_nord()};
    return themes;
}

std::optional<Theme> parse_theme(std::string_view text, std::string name,
                                 std::vector<std::string>& errors) {
    Theme t = builtin_themes().front();
    t.name = std::move(name);
    bool any_valid = false;
    int line_no = 0;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);  // UTF-8 BOM

    while (!text.empty()) {
        auto nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        ++line_no;

        line = trim(line);
        if (line.empty() || line.front() == '#') continue;

        const std::string where = t.name + ":" + std::to_string(line_no) + ": ";
        auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            errors.push_back(where + "expected 'key = value'");
            continue;
        }
        std::string_view key = trim(line.substr(0, eq));
        std::string_view value = trim(line.substr(eq + 1));

        if (Rgb* c = color_field(t, key)) {
            if (auto rgb = parse_hex(value)) {
                *c = *rgb;
                any_valid = true;
            } else {
                errors.push_back(where + "invalid color for '" + std::string(key) + "'");
            }
        } else if (Gradient* g = gradient_field(t, key)) {
            std::vector<Rgb> stops;
            bool ok = true;
            std::istringstream in{std::string(value)};
            std::string tok;
            while (in >> tok) {
                auto rgb = parse_hex(tok);
                if (!rgb) {
                    ok = false;
                    break;
                }
                stops.push_back(*rgb);
            }
            if (ok && stops.size() >= 2 && stops.size() <= 4) {
                g->stops = std::move(stops);
                any_valid = true;
            } else {
                errors.push_back(where + "gradient '" + std::string(key) +
                                 "' needs 2-4 hex colors");
            }
        } else {
            errors.push_back(where + "unknown key '" + std::string(key) + "'");
        }
    }

    if (!any_valid) return std::nullopt;
    return t;
}

std::vector<Theme> load_user_themes(const std::filesystem::path& dir,
                                    std::vector<std::string>* warnings) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && it->path().extension() == ".theme")
            files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());

    std::vector<Theme> themes;
    for (const auto& p : files) {
        std::ifstream f(p, std::ios::binary);
        if (!f) continue;
        std::ostringstream ss;
        ss << f.rdbuf();
        std::vector<std::string> errors;
        const auto u8 = p.stem().u8string();  // UTF-8, safe for non-ASCII names
        std::string name(u8.begin(), u8.end());
        auto t = parse_theme(ss.str(), name, errors);
        if (warnings) {
            warnings->insert(warnings->end(), errors.begin(), errors.end());
            if (!t) warnings->push_back(name + ": no valid theme keys, skipped");
        }
        if (t) themes.push_back(std::move(*t));
    }
    return themes;
}

}  // namespace gp
