#pragma once

#include <filesystem>

namespace gp {

// Windows: %APPDATA%\<APP_NAME>; elsewhere $XDG_CONFIG_HOME/<APP_NAME> or
// $HOME/.config/<APP_NAME>. Empty when none is set (config is then not read or
// written; never a relative directory).
std::filesystem::path config_dir();

// config_dir() / "<APP_NAME>.conf"; empty when config_dir() is.
std::filesystem::path config_file();

}  // namespace gp
