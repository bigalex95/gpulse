#pragma once

// Shared RAII owners and CFNumber helper for the macOS collectors (sys_mac.cpp,
// gpu_mac.cpp). Apple-only; CMake builds the including files only on APPLE.
#if defined(__APPLE__)

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace gp::mac {

// Owns one CoreFoundation reference from a Copy/Create call; CFRelease on scope exit.
class CfRef {
public:
    explicit CfRef(CFTypeRef r = nullptr) : r_(r) {}
    ~CfRef() {
        if (r_) CFRelease(r_);
    }
    CfRef(const CfRef&) = delete;
    CfRef& operator=(const CfRef&) = delete;
    CFTypeRef get() const { return r_; }

private:
    CFTypeRef r_;
};

// Owns one IOKit object reference (service, iterator); IOObjectRelease on scope
// exit. Objects from IOIteratorNext / IOServiceGetMatchingServices arrive with a
// reference the caller owns, so they are adopted without an extra IOObjectRetain.
// Movable so services can be kept in a vector for the collector's lifetime.
class IoRef {
public:
    explicit IoRef(io_object_t o = IO_OBJECT_NULL) : o_(o) {}
    ~IoRef() { reset(); }
    IoRef(const IoRef&) = delete;
    IoRef& operator=(const IoRef&) = delete;
    IoRef(IoRef&& other) noexcept : o_(std::exchange(other.o_, IO_OBJECT_NULL)) {}
    IoRef& operator=(IoRef&& other) noexcept {
        if (this != &other) {
            reset();
            o_ = std::exchange(other.o_, IO_OBJECT_NULL);
        }
        return *this;
    }
    io_object_t get() const { return o_; }

private:
    void reset() {
        if (o_ != IO_OBJECT_NULL) IOObjectRelease(o_);
        o_ = IO_OBJECT_NULL;
    }
    io_object_t o_;
};

// CFNumber -> int64_t; nullopt when `v` is null or not a CFNumber. Float numbers
// are rounded (CFNumberGetValue returns false for a lossy float->int conversion).
inline std::optional<int64_t> cf_to_i64(CFTypeRef v) {
    if (!v || CFGetTypeID(v) != CFNumberGetTypeID()) return std::nullopt;
    const auto n = static_cast<CFNumberRef>(v);
    if (CFNumberIsFloatType(n)) {
        double d = 0;
        if (!CFNumberGetValue(n, kCFNumberDoubleType, &d) || !std::isfinite(d) || d < -9.2e18 || d > 9.2e18)
            return std::nullopt;
        return static_cast<int64_t>(std::llround(d));
    }
    int64_t out = 0;
    if (!CFNumberGetValue(n, kCFNumberSInt64Type, &out)) return std::nullopt;
    return out;
}

// CFNumber value of `key` in `dict` (Get rule: the value is not owned).
inline std::optional<int64_t> cf_number(CFDictionaryRef dict, CFStringRef key) {
    if (!dict) return std::nullopt;
    return cf_to_i64(CFDictionaryGetValue(dict, key));
}

}  // namespace gp::mac

#endif  // __APPLE__
