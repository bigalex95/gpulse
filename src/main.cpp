#include <iostream>
#include <string_view>

#include "app_info.hpp"

namespace {

void print_version() {
    std::cout << gp::kAppName << ' ' << gp::kVersion << '\n';
}

void print_help() {
    std::cout << gp::kAppName << ' ' << gp::kVersion << " - terminal system monitor with GPU\n"
              << "\n"
              << "Usage: " << gp::kAppName << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  --version   Print version and exit\n"
              << "  --help      Print this help and exit\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--version") {
        print_version();
        return 0;
    }
    print_help();
    return 0;
}
