#if defined(__APPLE__)

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "collect/collector.hpp"
#include "collect/gpu/gpu_merge.hpp"
#include "collect/mac/cf_util.hpp"

namespace gp {

namespace {

using mac::CfRef;
using mac::cf_number;
using mac::cf_to_i64;
using mac::IoRef;

// Trailing NULs and whitespace off a registry string.
std::string trimmed(std::string s) {
    while (!s.empty() && (s.back() == '\0' || s.back() == ' ' || s.back() == '\n' || s.back() == '\t'))
        s.pop_back();
    const auto first = s.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : s.substr(first);
}

// CFString (Apple Silicon AGX "model") or CFData of NUL-terminated bytes (the PCI
// device "model" on Intel Macs) -> UTF-8; "" for any other type or on failure.
std::string cf_to_string(CFTypeRef v) {
    if (!v) return {};
    if (CFGetTypeID(v) == CFStringGetTypeID()) {
        const auto str = static_cast<CFStringRef>(v);
        const CFIndex max = CFStringGetMaximumSizeForEncoding(CFStringGetLength(str), kCFStringEncodingUTF8);
        if (max == kCFNotFound || max < 0) return {};
        std::string buf(static_cast<std::size_t>(max) + 1, '\0');
        if (!CFStringGetCString(str, buf.data(), static_cast<CFIndex>(buf.size()), kCFStringEncodingUTF8)) return {};
        buf.resize(std::char_traits<char>::length(buf.c_str()));
        return trimmed(std::move(buf));
    }
    if (CFGetTypeID(v) == CFDataGetTypeID()) {
        const auto data = static_cast<CFDataRef>(v);
        const CFIndex len = CFDataGetLength(data);
        const UInt8* bytes = CFDataGetBytePtr(data);
        if (len <= 0 || !bytes) return {};
        std::string s(reinterpret_cast<const char*>(bytes), static_cast<std::size_t>(len));
        if (const auto nul = s.find('\0'); nul != std::string::npos) s.resize(nul);
        return trimmed(std::move(s));
    }
    return {};
}

// Registry property found on `entry` or any ancestor in the IOService plane
// (Create rule: the returned reference is owned).
CfRef search_up(io_registry_entry_t entry, CFStringRef key) {
    return CfRef(IORegistryEntrySearchCFProperty(entry, kIOServicePlane, key, kCFAllocatorDefault,
                                                 kIORegistryIterateRecursively | kIORegistryIterateParents));
}

struct Accel {
    IoRef service;  // IOAccelerator service, owned for the collector's lifetime
    std::string name;
    GpuVendor vendor = GpuVendor::Other;
    bool integrated = false;
    std::optional<int64_t> vram_total_mb;  // static: "VRAM,totalMB" of the PCI device
};

class MacGpuCollector final : public GpuCollector {
public:
    MacGpuCollector() {
        try {
            enumerate();
        } catch (...) {
            // Out of memory at start-up: keep what was enumerated.
        }
    }

    void sample(Snapshot& snap, bool include_procs) override {
        snap.gpus.clear();
        if (include_procs) snap.gpu_procs.clear();  // macOS v1: no per-process GPU data
        try {
            snap.gpus.reserve(accels_.size());
            for (const auto& a : accels_) {
                GpuSample g;
                g.name = a.name;
                g.vendor = a.vendor;
                g.integrated = a.integrated;
                read_stats(a, g);
                snap.gpus.push_back(std::move(g));
            }
        } catch (...) {
            // Allocation failure: keep whatever was filled; never let it escape.
        }
    }

private:
    void enumerate() {
        CFMutableDictionaryRef match = IOServiceMatching("IOAccelerator");
        if (!match) return;
        io_iterator_t it_raw = IO_OBJECT_NULL;
        // Consumes `match` (also on failure). MACH_PORT_NULL selects the default main port.
        if (IOServiceGetMatchingServices(MACH_PORT_NULL, match, &it_raw) != KERN_SUCCESS) return;
        const IoRef it(it_raw);
        while (true) {
            IoRef svc(IOIteratorNext(it.get()));
            if (svc.get() == IO_OBJECT_NULL) break;
            Accel a;
            const CfRef model = search_up(svc.get(), CFSTR("model"));
            a.name = cf_to_string(model.get());
            if (a.name.empty()) a.name = "GPU";
            a.vendor = vendor_from_name(a.name);
            // Apple Silicon (unified memory) and Intel iGPUs are integrated; AMD/NVIDIA
            // GPUs in Macs are discrete.
            a.integrated = a.vendor == GpuVendor::Apple || a.vendor == GpuVendor::Intel;
            const CfRef vram = search_up(svc.get(), CFSTR("VRAM,totalMB"));
            a.vram_total_mb = cf_to_i64(vram.get());
            a.service = std::move(svc);
            accels_.push_back(std::move(a));
        }
        // Discrete first (index 0 = primary), enumeration order otherwise.
        std::stable_partition(accels_.begin(), accels_.end(), [](const Accel& a) { return !a.integrated; });
    }

    // Fresh "PerformanceStatistics" dictionary of the service; metrics stay hidden when
    // it is missing (driver without statistics) or not a dictionary.
    static void read_stats(const Accel& a, GpuSample& g) {
        const CfRef stats(
            IORegistryEntryCreateCFProperty(a.service.get(), CFSTR("PerformanceStatistics"), kCFAllocatorDefault, 0));
        CFDictionaryRef dict = nullptr;
        if (stats.get() && CFGetTypeID(stats.get()) == CFDictionaryGetTypeID())
            dict = static_cast<CFDictionaryRef>(stats.get());
        apply_accel_stats(g, cf_number(dict, CFSTR("Device Utilization %")),
                          cf_number(dict, CFSTR("In use system memory")), cf_number(dict, CFSTR("vramUsedBytes")),
                          a.vram_total_mb);
    }

    std::vector<Accel> accels_;
};

}  // namespace

std::unique_ptr<GpuCollector> make_mac_gpu_collector() { return std::make_unique<MacGpuCollector>(); }

std::unique_ptr<GpuCollector> GpuCollector::create() { return make_mac_gpu_collector(); }

}  // namespace gp

#endif  // __APPLE__
