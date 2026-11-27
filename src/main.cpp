#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "app/app.hpp"
#include "app/cli.hpp"
#include "app/sampler.hpp"
#include "collect/collector.hpp"
#include "app_info.hpp"
#include "collect/demo.hpp"
#include "config/config.hpp"
#include "config/paths.hpp"
#include "ui/theme.hpp"

namespace {

void print_version() {
    std::cout << gp::kAppName << ' ' << gp::kVersion << '\n';
}

void print_help(std::ostream& out) {
    out << gp::kAppName << ' ' << gp::kVersion << " - terminal system monitor with GPU\n"
        << "\n"
        << "Usage: " << gp::kAppName << " [options]\n"
        << "\n"
        << "Options:\n"
        << "  --demo [SCENARIO]  Show simulated data: idle, work (default), game, ml\n"
        << "  --theme NAME       Theme for this run (aurora, btop, nord or a user theme)\n"
        << "  --interval MS      Refresh interval for this run, 250-5000\n"
        << "  --config PATH      Use this config file instead of the default\n"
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
        std::unique_ptr<gp::SystemCollector> sys;
        std::unique_ptr<gp::GpuCollector> gpu;
    };
    return [st = std::make_shared<Real>()](gp::Snapshot& snap, bool include_procs) {
        if (!st->created) {
            st->created = true;
            st->sys = gp::SystemCollector::create();
            st->gpu = gp::GpuCollector::create();
        }
        if (st->sys) st->sys->sample(snap);
        if (st->gpu) st->gpu->sample(snap, include_procs);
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

    const std::filesystem::path cfg_path = cli.config ? *cli.config : gp::config_file();
    gp::ConfigLoad load = gp::load_config_file(cfg_path);
    std::vector<std::string> warnings = std::move(load.warnings);
    // First run: write the defaults so the file exists to edit (before CLI overrides,
    // which apply to this run only).
    std::error_code ec;
    if (!std::filesystem::exists(cfg_path, ec) && !ec && !gp::save_config_file(cfg_path, load.cfg))
        warnings.push_back("config: cannot create the config file");
    std::vector<gp::Theme> themes =
        gp::merge_themes(gp::load_user_themes(gp::config_dir() / "themes", &warnings));
    const gp::Config on_disk = load.cfg;
    gp::Config cfg = load.cfg;
    gp::apply_overrides(cli, cfg, themes, warnings);

    return gp::run_app(cfg, cfg_path, make_source(cli), std::move(themes), std::move(warnings),
                       on_disk);
}
