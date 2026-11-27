#if defined(__APPLE__)

#include "collect/collector.hpp"

namespace gp {

// Temporary stubs so macOS links. The real system collector arrives in Task 6;
// GpuCollector::create moves to gpu_mac.cpp in a later task.
std::unique_ptr<SystemCollector> SystemCollector::create() { return nullptr; }
std::unique_ptr<GpuCollector> GpuCollector::create() { return nullptr; }
std::string process_name(uint32_t pid) { return "pid " + std::to_string(pid); }
void trim_working_set() {}

}  // namespace gp

#endif  // __APPLE__
