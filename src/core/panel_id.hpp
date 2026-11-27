#pragma once

#include <array>
#include <optional>
#include <string_view>

namespace gp {

enum class PanelId { Cpu, Gpu, Mem, Io, Procs };

inline constexpr std::array<PanelId, 5> kAllPanels{PanelId::Cpu, PanelId::Gpu, PanelId::Mem,
                                                   PanelId::Io, PanelId::Procs};

// "cpu" "gpu" "mem" "io" "procs"
constexpr std::string_view to_string(PanelId p) {
    switch (p) {
        case PanelId::Cpu: return "cpu";
        case PanelId::Gpu: return "gpu";
        case PanelId::Mem: return "mem";
        case PanelId::Io: return "io";
        case PanelId::Procs: return "procs";
    }
    return "";
}

constexpr std::optional<PanelId> panel_from_string(std::string_view s) {
    for (PanelId p : kAllPanels)
        if (to_string(p) == s) return p;
    return std::nullopt;
}

}  // namespace gp
