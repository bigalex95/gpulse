#pragma once

#include <filesystem>

namespace gp {

// Windows: %APPDATA%\<APP_NAME>; elsewhere $XDG_CONFIG_HOME/<APP_NAME> or
// $HOME/.config/<APP_NAME>. Falls back to a relative <APP_NAME> if none is set.
std::filesystem::path config_dir();

// config_dir() / "<APP_NAME>.conf"
std::filesystem::path config_file();

}  // namespace gp
