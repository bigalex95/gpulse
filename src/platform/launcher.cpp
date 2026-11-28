#include "platform/launcher.hpp"

#include <cstdio>
#include <iostream>

#include "app_info.hpp"

namespace gp {

bool valid_font_size(int size) { return size >= 6 && size <= 32; }

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
            out += buf;
        } else {
            out += ch;
        }
    }
    return out;
}

std::string make_wt_fragment(const std::filesystem::path& exe, int font_size) {
    const std::u8string u8 = exe.u8string();
    const std::string path = json_escape(std::string_view(
        reinterpret_cast<const char*>(u8.data()), u8.size()));
    std::string j;
    j += "{\"profiles\":[{";
    j += "\"name\":\"" + json_escape(kAppName) + "\",";
    j += "\"commandline\":\"\\\"" + path + "\\\"\",";
    j += "\"icon\":\"" + path + "\",";
    j += "\"font\":{\"size\":" + std::to_string(font_size) + "},";
    j += "\"padding\":\"2\",";
    j += "\"closeOnExit\":\"always\",";
    j += "\"hidden\":false";
    j += "}]}";
    return j;
}

#ifndef _WIN32
int install_shortcut(int font_size) {
    if (!valid_font_size(font_size)) {
        std::cerr << kAppName << ": --font-size " << font_size << " out of range (6-32)\n";
        return 2;
    }
    std::cerr << kAppName << ": --install-shortcut is only supported on Windows\n";
    return 1;
}

int uninstall_shortcut() {
    std::cerr << kAppName << ": --uninstall-shortcut is only supported on Windows\n";
    return 1;
}

bool shortcut_installed() { return false; }
#endif

}  // namespace gp
