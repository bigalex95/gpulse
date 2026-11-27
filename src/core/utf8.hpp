#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace gp {

// Terminal cells for one code point, taken from ftxui::string_width so it matches the
// table FTXUI's Screen::ToString uses to skip a wide glyph's tail cell: 0 for
// combining marks, 2 for wide/fullwidth (incl. emoji), else 1. Control code points
// (C0, DEL, C1), surrogates and values > U+10FFFF are drawn as U+FFFD: width 1.
int glyph_width(char32_t cp);

// First code point of `glyph` (U+FFFD if malformed or a control, 0 if empty).
char32_t utf8_codepoint(std::string_view glyph);

// Splits into code points. Each byte of a malformed, overlong, surrogate or
// truncated sequence, and each control code point (tab, newline, ESC, C1...), yields
// one U+FFFD glyph ("\xEF\xBF\xBD"), so every returned glyph is safe to draw.
std::vector<std::string_view> utf8_glyphs(std::string_view s);

// Display width in cells = sum of glyph_width over the code points.
std::size_t utf8_width(std::string_view s);

// Sanitized (as utf8_glyphs) copy if it fits; "" for width 0; otherwise the longest glyph prefix of
// width <= width-1 + "…" (never splits a glyph, so a wide glyph may leave a gap).
std::string utf8_truncate(std::string_view s, std::size_t width);

#ifdef _WIN32
// UTF-16 -> UTF-8 via WideCharToMultiByte(CP_UTF8).
std::string wide_to_utf8(std::wstring_view w);
#endif

}  // namespace gp
