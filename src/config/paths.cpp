#include "config/paths.hpp"

#include <cstdlib>
#include <string>

#include "app_info.hpp"

namespace gp {

namespace {
std::filesystem::path app_name() { return std::filesystem::path(std::string(kAppName)); }
}  // namespace

std::filesystem::path config_dir() {
#ifdef _WIN32
    // The wide environment (_wdupenv_s) keeps non-ASCII user profile paths intact.
    wchar_t* appdata = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&appdata, &len, L"APPDATA") == 0 && appdata) {
        std::filesystem::path base(appdata);
        std::free(appdata);
        if (!base.empty()) return base / app_name();
    }
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        return std::filesystem::path(xdg) / app_name();
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home) / ".config" / app_name();
#endif
    return {};  // never a relative dir: that would write into the current directory
}

std::filesystem::path config_file() {
    const std::filesystem::path dir = config_dir();
    if (dir.empty()) return {};
    return dir / (std::string(kAppName) + ".conf");
}

}  // namespace gp
