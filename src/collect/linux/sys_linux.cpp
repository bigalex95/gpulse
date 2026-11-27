#if defined(__linux__)

#include "collect/collector.hpp"

namespace gp {

// Temporary stubs so Linux links. The real system collector arrives in Task 3;
// GpuCollector::create moves to gpu_linux.cpp in Task 4.
std::unique_ptr<SystemCollector> SystemCollector::create() { return nullptr; }
std::unique_ptr<GpuCollector> GpuCollector::create() { return nullptr; }
std::string process_name(uint32_t pid) { return "pid " + std::to_string(pid); }
void trim_working_set() {}

}  // namespace gp

#endif  // __linux__
