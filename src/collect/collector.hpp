#pragma once

#include <memory>

#include "core/snapshot.hpp"

namespace gp {

// Fills the system part of a Snapshot: cpu, mem, disks, net, battery, uptime.
// Rate metrics need two samples; create() primes the baseline, so the first
// sample() taken >= ~100 ms later already has rates.
class SystemCollector {
public:
    // nullptr when the platform has no collector (callers treat it as "no system data").
    static std::unique_ptr<SystemCollector> create();
    virtual ~SystemCollector();
    virtual void sample(Snapshot& snap) = 0;
};

}  // namespace gp
