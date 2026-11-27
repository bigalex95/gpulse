#include "collect/collector.hpp"

namespace gp {

SystemCollector::~SystemCollector() = default;
GpuCollector::~GpuCollector() = default;

#if !defined(_WIN32) && !defined(__linux__) && !defined(__APPLE__)
// Portable fallbacks for platforms without a native collector.
std::unique_ptr<SystemCollector> SystemCollector::create() { return nullptr; }
std::unique_ptr<GpuCollector> GpuCollector::create() { return nullptr; }
std::string process_name(uint32_t pid) { return "pid " + std::to_string(pid); }
void trim_working_set() {}
#endif

}  // namespace gp
