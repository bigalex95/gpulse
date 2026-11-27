#include "collect/collector.hpp"

namespace gp {

SystemCollector::~SystemCollector() = default;

#ifndef _WIN32
// Portable fallback until the Linux/macOS collectors exist.
std::unique_ptr<SystemCollector> SystemCollector::create() { return nullptr; }
#endif

}  // namespace gp
