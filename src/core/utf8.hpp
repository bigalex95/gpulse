#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace gp {

// Splits into code points. A malformed or truncated sequence yields its lead byte
// as a one-byte glyph, so any input is accepted.
std::vector<std::string_view> utf8_glyphs(std::string_view s);

// Display width in cells = number of glyphs (every glyph gpulse draws is 1 cell).
std::size_t utf8_width(std::string_view s);

// Unchanged if it fits; "" for width 0; otherwise the first width-1 glyphs + "…".
std::string utf8_truncate(std::string_view s, std::size_t width);

#ifdef _WIN32
// UTF-16 -> UTF-8 via WideCharToMultiByte(CP_UTF8).
std::string wide_to_utf8(std::wstring_view w);
#endif

}  // namespace gp
