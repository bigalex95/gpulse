#pragma once

#include <optional>
#include <string>
#include <vector>

#include "config/config.hpp"
#include "core/history.hpp"
#include "core/snapshot.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"

namespace gp {

struct UiState {
    int selected_proc = 0;  // clamped to the visible process list at draw time
    bool options_open = false;
    int options_row = 0;
    std::vector<std::string> warnings;  // config/theme warnings; footer shows the first
    int tick = 0;                       // header dot blinks on tick parity
    std::optional<std::string> clock;   // fixed "HH:MM:SS" (tests); empty -> local time
    int gpu_count = 0;                  // GPUs in the latest snapshot (options "gpu" row)
    bool have_sample = false;           // a collector sample arrived (else: draw boxes only)
};

struct DrawCtx {
    Painter& p;
    const Theme& th;
    const Config& cfg;
    const Snapshot& snap;
    const History& hist;
    UiState& ui;
};

// Ports of the mockup's drawCPU/drawGPU/drawMem/drawIO/drawProcs/drawHeader/drawFooter.
// Each panel draws its box into `r` and degrades like the mockup at small sizes.
void draw_cpu(DrawCtx& c, Rect r);
void draw_gpu(DrawCtx& c, Rect r);
void draw_mem(DrawCtx& c, Rect r);
void draw_io(DrawCtx& c, Rect r);
void draw_procs(DrawCtx& c, Rect r);
void draw_header(DrawCtx& c);  // row 0
void draw_footer(DrawCtx& c);  // last row

// GPU indices with the primary first: Config::gpu "auto" -> the first non-integrated
// GPU (index 0 when all are integrated), a numeric index in
// range -> that GPU, anything else (e.g. an index beyond the GPU count) -> the auto
// choice; the rest keep their order. Empty when there is no GPU.
std::vector<std::size_t> gpu_order(const Config& cfg, const Snapshot& snap);

// "NVIDIA GeForce RTX 3050 Laptop GPU" -> "GeForce RTX 3050 Laptop",
// "AMD Radeon 680M Graphics" -> "Radeon 680M".
std::string gpu_display_name(const std::string& name);

// Short adapter tag for the process list: the first word containing a digit
// ("3050", "680M"), at most 5 glyphs; "gpu<index>" when there is none.
std::string gpu_tag(const Snapshot& snap, int gpu_index);

}  // namespace gp
