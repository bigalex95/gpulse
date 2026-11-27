#include "ui/svg.hpp"

#include <cmath>
#include <cstdio>

#include "app_info.hpp"

namespace gp {

namespace {

std::string hex(Rgb c) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

void escape_into(std::string& out, const std::string& s) {
    for (char ch : s) {
        switch (ch) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += ch;
        }
    }
}

bool is_wide(const Painter& p, int x, int y) {
    return x + 1 < p.cols() && p.at(x + 1, y).glyph.empty();
}

}  // namespace

std::string painter_to_svg(const Painter& p, const Theme& th, int cell_w, int cell_h) {
    const int w = p.cols() * cell_w;
    const int h = p.rows() * cell_h;
    const int font_size = static_cast<int>(std::lround(cell_h * 0.8));
    const int baseline = static_cast<int>(std::lround(cell_h * 0.78));

    std::string out;
    out.reserve(static_cast<std::size_t>(p.cols()) * p.rows() * 4);
    out += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + std::to_string(w) +
           "\" height=\"" + std::to_string(h) + "\" viewBox=\"0 0 " + std::to_string(w) + " " +
           std::to_string(h) + "\">\n<title>";
    escape_into(out, std::string(kAppName));
    out += "</title>\n<rect width=\"100%\" height=\"100%\" fill=\"" + hex(th.bg) + "\"/>\n";

    // Background runs: equal bg on consecutive cells of a row (theme bg is skipped).
    for (int y = 0; y < p.rows(); ++y) {
        int x = 0;
        while (x < p.cols()) {
            const auto& bg = p.at(x, y).bg;
            int end = x + 1;
            while (end < p.cols() && p.at(end, y).bg == bg) ++end;
            if (bg && *bg != th.bg) {
                out += "<rect x=\"" + std::to_string(x * cell_w) + "\" y=\"" +
                       std::to_string(y * cell_h) + "\" width=\"" +
                       std::to_string((end - x) * cell_w) + "\" height=\"" +
                       std::to_string(cell_h) + "\" fill=\"" + hex(*bg) + "\"/>\n";
            }
            x = end;
        }
    }

    out += "<g font-family=\"Cascadia Mono, Menlo, DejaVu Sans Mono, monospace\" font-size=\"" +
           std::to_string(font_size) + "\" xml:space=\"preserve\" style=\"white-space:pre\">\n";

    auto emit = [&](int x, int y, int cells, const std::string& text, const Cell& style) {
        out += "<text x=\"" + std::to_string(x * cell_w) + "\" y=\"" +
               std::to_string(y * cell_h + baseline) + "\"";
        if (cells > 1) out += " textLength=\"" + std::to_string(cells * cell_w) + "\"";
        out += " fill=\"" + hex(style.fg) + "\"";
        if (style.bold) out += " font-weight=\"bold\"";
        out += ">";
        escape_into(out, text);
        out += "</text>\n";
    };

    // Text runs: width-1 glyphs of equal fg/bold; a single blank cell joins whatever run is
    // open (its colour is invisible); trailing blanks are trimmed. A wide glyph is its
    // own run at its cell x, so it never shifts the glyphs after it.
    for (int y = 0; y < p.rows(); ++y) {
        int x = 0;
        while (x < p.cols()) {
            const Cell& c = p.at(x, y);
            if (c.glyph.empty() || c.glyph == " ") {
                ++x;
                continue;
            }
            if (is_wide(p, x, y)) {
                emit(x, y, 1, c.glyph, c);
                x += 2;
                continue;
            }
            std::string text = c.glyph;
            int cells = 1;   // cells up to the last visible glyph
            int pending = 0; // blanks not yet committed to the run
            int nx = x + 1;
            while (nx < p.cols()) {
                const Cell& n = p.at(nx, y);
                if (n.glyph.empty()) break;
                if (n.glyph == " ") {
                    ++pending;
                    ++nx;
                    continue;
                }
                // Two or more blanks end the run: renderers may collapse whitespace
                // despite xml:space, which would skew textLength spacing.
                if (pending >= 2 || is_wide(p, nx, y) || n.fg != c.fg || n.bold != c.bold)
                    break;
                text.append(static_cast<std::size_t>(pending), ' ');
                text += n.glyph;
                cells += pending + 1;
                pending = 0;
                ++nx;
            }
            emit(x, y, cells, text, c);
            x += cells;
        }
    }
    out += "</g>\n</svg>\n";
    return out;
}

}  // namespace gp
