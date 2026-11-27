#include "core/history.hpp"

namespace gp {

namespace {

const RingBuffer<double>& empty_buffer() {
    static const RingBuffer<double> empty;
    return empty;
}

const RingBuffer<double>& at_or_empty(const std::vector<RingBuffer<double>>& v, std::size_t i) {
    return i < v.size() ? v[i] : empty_buffer();
}

}  // namespace

void History::push(const Snapshot& snap) {
    // No cores = no CPU data (first frame, or no collector): total is not a real 0.
    if (!snap.cpu.cores.empty()) cpu_.push(snap.cpu.total);

    if (cores_.size() < snap.cpu.cores.size()) cores_.resize(snap.cpu.cores.size());
    for (std::size_t i = 0; i < snap.cpu.cores.size(); ++i) cores_[i].push(snap.cpu.cores[i]);

    if (gpu_util_.size() < snap.gpus.size()) {
        gpu_util_.resize(snap.gpus.size());
        gpu_vram_.resize(snap.gpus.size());
    }
    for (std::size_t i = 0; i < snap.gpus.size(); ++i) {
        const GpuSample& g = snap.gpus[i];
        if (g.util) gpu_util_[i].push(*g.util);
        if (g.vram_used && g.vram_total && *g.vram_total > 0)
            gpu_vram_[i].push(static_cast<double>(*g.vram_used) / static_cast<double>(*g.vram_total));
    }

    if (snap.mem.total > 0)
        mem_.push(static_cast<double>(snap.mem.used) / static_cast<double>(snap.mem.total));

    if (snap.net) {
        net_rx_.push(snap.net->rx_bps);
        net_tx_.push(snap.net->tx_bps);
    }
}

const RingBuffer<double>& History::core(std::size_t i) const { return at_or_empty(cores_, i); }
const RingBuffer<double>& History::gpu_util(std::size_t gpu) const { return at_or_empty(gpu_util_, gpu); }
const RingBuffer<double>& History::gpu_vram(std::size_t gpu) const { return at_or_empty(gpu_vram_, gpu); }

}  // namespace gp
