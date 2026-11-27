#pragma once

#include <cstddef>
#include <vector>

#include "core/ring_buffer.hpp"
#include "core/snapshot.hpp"

namespace gp {

// Rolling metric history fed by Snapshots. Per-core and per-GPU buffers grow
// on demand; a missing value pushes nothing. Accessors for an index without a
// buffer return a shared empty buffer.
class History {
public:
    void push(const Snapshot& snap);

    const RingBuffer<double>& cpu() const { return cpu_; }
    const RingBuffer<double>& core(std::size_t i) const;
    const RingBuffer<double>& gpu_util(std::size_t gpu) const;
    const RingBuffer<double>& gpu_vram(std::size_t gpu) const;  // used / total
    const RingBuffer<double>& mem() const { return mem_; }      // used / total
    const RingBuffer<double>& net_rx() const { return net_rx_; }
    const RingBuffer<double>& net_tx() const { return net_tx_; }

    std::size_t core_count() const { return cores_.size(); }
    std::size_t gpu_count() const { return gpu_util_.size(); }

private:
    RingBuffer<double> cpu_;
    std::vector<RingBuffer<double>> cores_;
    std::vector<RingBuffer<double>> gpu_util_;
    std::vector<RingBuffer<double>> gpu_vram_;
    RingBuffer<double> mem_;
    RingBuffer<double> net_rx_;
    RingBuffer<double> net_tx_;
};

}  // namespace gp
