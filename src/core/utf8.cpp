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

namespace gp {

namespace {

// Length of the well-formed sequence starting at s[i], or 1 if malformed.
std::size_t seq_len(std::string_view s, std::size_t i) {
    const auto c = static_cast<unsigned char>(s[i]);
    std::size_t n = 1;
    if (c >= 0xC2 && c <= 0xDF) n = 2;
    else if (c >= 0xE0 && c <= 0xEF) n = 3;
    else if (c >= 0xF0 && c <= 0xF4) n = 4;
    else return 1;
    if (i + n > s.size()) return 1;
    for (std::size_t k = 1; k < n; ++k)
        if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return 1;
    return n;
}

}  // namespace

std::vector<std::string_view> utf8_glyphs(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t n = seq_len(s, i);
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

std::size_t utf8_width(std::string_view s) {
    std::size_t w = 0;
    for (std::size_t i = 0; i < s.size(); i += seq_len(s, i)) ++w;
    return w;
}

std::string utf8_truncate(std::string_view s, std::size_t width) {
    if (utf8_width(s) <= width) return std::string(s);
    if (width == 0) return {};
    std::size_t i = 0;
    for (std::size_t g = 0; g + 1 < width; ++g) i += seq_len(s, i);
    std::string out(s.substr(0, i));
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
