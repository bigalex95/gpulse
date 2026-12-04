#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "app/app.hpp"
#include "app/cli.hpp"
#include "app/config_cmd.hpp"
#include "app/first_run.hpp"
#include "app/sampler.hpp"
#include "collect/collector.hpp"
#include "app_info.hpp"
#include "collect/demo.hpp"
#include "config/config.hpp"
#include "config/paths.hpp"
#include "platform/launcher.hpp"
#include "platform/tty.hpp"
#include "ui/theme.hpp"

namespace {

void print_version() {
    std::cout << gp::kAppName << ' ' << gp::kVersion << '\n';
}

void print_help(std::ostream& out) {
    out << gp::kAppName << ' ' << gp::kVersion << " - terminal system monitor with GPU\n"
        << "\n"
        << "Usage: " << gp::kAppName << " [options]\n"
        << "       " << gp::kAppName << " config [--config PATH]\n"
        << "\n"
        << "Commands:\n"
        << "  config             Interactive setup wizard for the config file\n"
        << "\n"
        << "Options:\n"
        << "  --demo [SCENARIO]  Show simulated data: idle, work (default), game, ml\n"
        << "  --theme NAME       Theme for this run (aurora, btop, nord or a user theme)\n"
        << "  --interval MS      Refresh interval for this run, 250-5000\n"
        << "  --config PATH      Use this config file instead of the default\n"
        << "  --install-shortcut [--font-size N]\n"
        << "                     Windows: Start-menu shortcut opening a maximised Windows\n"
        << "                     Terminal profile with font size N (6-32, default: config)\n"
        << "  --uninstall-shortcut  Remove that shortcut and profile\n"
        << "  --print-config-path  Print the config file path and exit\n"
        << "  --version          Print version and exit\n"
        << "  --help             Print this help and exit\n"
        << "\n"
        << "Keys: 1-5 panels, t theme, +/- interval, arrows select, o options, q/Esc quit\n";
}

// --demo: simulated data (include_procs ignored). Otherwise the real collectors;
// either may be missing on this platform, and its metrics then stay hidden.
gp::Sampler::Source make_source(const gp::CliOptions& cli) {
    if (cli.demo) {
        auto demo = std::make_shared<gp::DemoCollector>();
        demo->set_scenario(*cli.demo);
        return [demo](gp::Snapshot& snap, bool) { snap = demo->sample(); };
    }
    // Created on the sampler thread at its first sample: the first PDH query in a
    // process costs ~1 s, which must not delay the first frame.
    struct Real {
        bool created = false;
        bool trim_pending = false;
        std::unique_ptr<gp::SystemCollector> sys;
        std::unique_ptr<gp::GpuCollector> gpu;
    };
    return [st = std::make_shared<Real>()](gp::Snapshot& snap, bool include_procs) {
        if (!st->created) {
            st->created = true;
            // Quitting during start-up waits for at most one of these steps.
            st->sys = gp::SystemCollector::create();  // ~1 s: first PDH query in the process
            if (gp::Sampler::stop_requested()) return;
            st->gpu = gp::GpuCollector::create();
            // create() primes the delta counters; sampling right away would give
            // CPU/disk/net rates over a ~20 ms window. 250 ms makes the first
            // sample (which goes into History) a real one.
            if (!gp::Sampler::sleep_for(std::chrono::milliseconds(250))) return;
            st->trim_pending = true;
        }
        if (st->sys) st->sys->sample(snap);
        if (st->gpu) st->gpu->sample(snap, include_procs);
        if (st->trim_pending) {  // start-up pages (PDH/DXGI init) are not needed again
            st->trim_pending = false;
            gp::trim_working_set();
        }
    };
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    const gp::CliOptions cli = gp::parse_cli(args);
    if (!cli.error.empty()) {
        std::cerr << gp::kAppName << ": " << cli.error << "\n\n";
        print_help(std::cerr);
        return 2;
    }
    if (cli.help) {
        print_help(std::cout);
        return 0;
    }
    if (cli.version) {
        print_version();
        return 0;
    }

    // Empty when there is no --config and no config dir (%APPDATA% / HOME unset):
    // defaults are used and nothing is read or written (never into the CWD).
    const std::filesystem::path cfg_path = cli.config ? *cli.config : gp::config_file();
    if (cli.print_config_path) {
        if (cfg_path.empty()) {
            std::cerr << gp::kAppName << ": " << gp::config_cmd_error(gp::ConfigCmdCheck::NoConfigDir)
                      << '\n';
            return 1;
        }
        const std::u8string u8 = cfg_path.u8string();  // string() throws on unmappable chars
        std::cout << std::string(u8.begin(), u8.end()) << '\n';
        return 0;
    }
    std::error_code ec;
    if (cli.config_cmd) {
        const gp::ConfigCmdCheck chk = gp::check_config_cmd(cfg_path, gp::is_interactive_terminal());
        if (chk != gp::ConfigCmdCheck::Ok) {
            std::cerr << gp::kAppName << ": " << gp::config_cmd_error(chk) << '\n';
            return 1;
        }
        // An exists() error (ec set) is not a first run: never save over a file we cannot see.
        const bool first_run = !std::filesystem::exists(cfg_path, ec) && !ec;
        return gp::run_config_command(cfg_path, first_run);
    }

    gp::ConfigLoad load = cfg_path.empty() ? gp::ConfigLoad{} : gp::load_config_file(cfg_path);
    if (cfg_path.empty()) load.warnings.push_back("config dir unavailable");
    if (cli.uninstall_shortcut) return gp::uninstall_shortcut();
    if (cli.install_shortcut) {
        for (const std::string& w : load.warnings) std::cerr << gp::kAppName << ": " << w << '\n';
        return gp::install_shortcut(cli.font_size.value_or(load.cfg.font_size));
    }
    // First run (no file yet): the setup wizard on an interactive terminal, else write the
    // defaults so the file exists to edit (before CLI overrides, which apply to this run only).
    const bool cfg_exists = !cfg_path.empty() && std::filesystem::exists(cfg_path, ec) && !ec;
    // An error from exists() (ec set) counts as present: never overwrite a file we cannot see.
    const gp::Startup startup =
        gp::decide_startup(cli, cfg_path.empty(), cfg_exists || ec, gp::is_interactive_terminal());
    if (startup == gp::Startup::WizardThenMonitor) {
        // Saved, cancelled (defaults saved) or failed: the monitor opens with what is on
        // disk now. Ctrl+C or a signal saves the defaults and exits without the monitor.
        if (gp::run_config_command(cfg_path, true) == gp::kExitInterrupted)
            return gp::kExitInterrupted;
        load = gp::load_config_file(cfg_path);
    }
    std::vector<std::string> warnings = std::move(load.warnings);
    if (startup != gp::Startup::Monitor && !std::filesystem::exists(cfg_path, ec) && !ec &&
        !gp::save_config_file(cfg_path, load.cfg))
        warnings.push_back("config: cannot create the config file");
    const std::filesystem::path cfg_dir = gp::config_dir();
    std::vector<gp::Theme> themes = gp::merge_themes(
        cfg_dir.empty() ? std::vector<gp::Theme>{} : gp::load_user_themes(cfg_dir / "themes", &warnings));
    const gp::Config on_disk = load.cfg;
    gp::Config cfg = load.cfg;
    gp::apply_overrides(cli, cfg, themes, warnings);

    // The monitor draws with escape codes and waits for key presses: on a pipe, a file or
    // /dev/null it would spam the output and never exit, so refuse it.
    if (!gp::is_interactive_terminal()) {
        for (const std::string& w : warnings) std::cerr << gp::kAppName << ": " << w << '\n';
        std::cerr << gp::kAppName << ": the monitor needs an interactive terminal\n";
        return 1;
    }

    // Demo samples instantly: wait for it so the first frame has data. Real
    // collectors need ~1 s to start: draw at once, data follows.
    const auto first_wait = std::chrono::milliseconds(cli.demo ? 100 : 0);
    return gp::run_app(cfg, cfg_path, make_source(cli), std::move(themes), std::move(warnings),
                       on_disk, first_wait);
}
