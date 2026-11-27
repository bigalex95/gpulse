#include "core/utf8.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <ftxui/screen/string.hpp>

namespace gp {

namespace {

constexpr std::string_view kReplacement = "\xEF\xBF\xBD";  // U+FFFD

bool cont(unsigned char c) { return (c & 0xC0) == 0x80; }

// C0 (incl. tab/newline), DEL and C1: never drawn as-is in a cell.
bool is_control(char32_t cp) { return cp < 0x20 || (cp >= 0x7F && cp < 0xA0); }

// Decodes the sequence at s[i]. Returns its byte length; a malformed, overlong,
// surrogate, out-of-range or truncated sequence consumes one byte and yields U+FFFD.
// A well-formed control code point keeps its length but also yields U+FFFD.
std::size_t decode(std::string_view s, std::size_t i, char32_t& cp) {
    const auto b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80) {
        cp = is_control(b0) ? char32_t{0xFFFD} : char32_t{b0};
        return 1;
    }
    cp = 0xFFFD;
    std::size_t n;
    char32_t v;
    if (b0 >= 0xC2 && b0 <= 0xDF) n = 2, v = b0 & 0x1F;
    else if (b0 >= 0xE0 && b0 <= 0xEF) n = 3, v = b0 & 0x0F;
    else if (b0 >= 0xF0 && b0 <= 0xF4) n = 4, v = b0 & 0x07;
    else return 1;
    if (i + n > s.size()) return 1;
    const auto b1 = static_cast<unsigned char>(s[i + 1]);
    // Second-byte ranges that exclude overlongs, surrogates and > U+10FFFF.
    if ((b0 == 0xE0 && b1 < 0xA0) || (b0 == 0xED && b1 > 0x9F) ||
        (b0 == 0xF0 && b1 < 0x90) || (b0 == 0xF4 && b1 > 0x8F))
        return 1;
    for (std::size_t k = 1; k < n; ++k) {
        const auto b = static_cast<unsigned char>(s[i + k]);
        if (!cont(b)) return 1;
        v = (v << 6) | (b & 0x3F);
    }
    cp = is_control(v) ? char32_t{0xFFFD} : v;
    return n;
}

}  // namespace

int glyph_width(char32_t cp) {
    if (cp >= 0x20 && cp < 0x7F) return 1;  // printable ASCII fast path
    // Controls, surrogates and out-of-range values are drawn as U+FFFD.
    if (is_control(cp) || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) return 1;
    char buf[4];
    std::size_t n;
    if (cp < 0x800) {
        buf[0] = static_cast<char>(0xC0 | (cp >> 6));
        buf[1] = static_cast<char>(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        buf[0] = static_cast<char>(0xE0 | (cp >> 12));
        buf[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = static_cast<char>(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        buf[0] = static_cast<char>(0xF0 | (cp >> 18));
        buf[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = static_cast<char>(0x80 | (cp & 0x3F));
        n = 4;
    }
    // Same table FTXUI's Screen::ToString uses to skip the tail of a wide glyph.
    return ftxui::string_width(std::string_view(buf, n));
}

char32_t utf8_codepoint(std::string_view glyph) {
    if (glyph.empty()) return 0;
    char32_t cp;
    decode(glyph, 0, cp);
    return cp;
}

std::vector<std::string_view> utf8_glyphs(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::size_t i = 0; i < s.size();) {
        char32_t cp;
        const std::size_t n = decode(s, i, cp);
        const bool bad = cp == 0xFFFD && s.substr(i, n) != kReplacement;
        out.push_back(bad ? kReplacement : s.substr(i, n));
        i += n;
    }
    return out;
}

std::size_t utf8_width(std::string_view s) {
    std::size_t w = 0;
    for (std::size_t i = 0; i < s.size();) {
        char32_t cp;
        i += decode(s, i, cp);
        w += static_cast<std::size_t>(glyph_width(cp));
    }
    return w;
}

std::string utf8_truncate(std::string_view s, std::size_t width) {
    const auto glyphs = utf8_glyphs(s);
    std::string out;
    if (utf8_width(s) <= width) {
        for (const auto g : glyphs) out += g;  // sanitized copy
        return out;
    }
    if (width == 0) return {};
    std::size_t used = 0;
    for (const auto g : glyphs) {
        const auto w = static_cast<std::size_t>(glyph_width(utf8_codepoint(g)));
        if (used + w > width - 1) break;
        out += g;
        used += w;
    }
    out += "…";
    return out;
}

#ifdef _WIN32
std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int len = static_cast<int>(w.size());
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), len, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), len, out.data(), n, nullptr, nullptr);
    return out;
}
#endif

}  // namespace gp
