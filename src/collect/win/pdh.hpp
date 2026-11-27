#pragma once

#ifdef _WIN32

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gp {

// Thin RAII wrapper over a PDH query. Counters are always added by their English
// path (PdhAddEnglishCounterW), so it works on localized Windows. Rate counters
// have no value until the second collect(); value()/array() return empty then.
class PdhQuery {
public:
    PdhQuery();
    ~PdhQuery();
    PdhQuery(const PdhQuery&) = delete;
    PdhQuery& operator=(const PdhQuery&) = delete;

    bool add(std::wstring_view english_path, std::string key);
    bool collect();
    std::optional<double> value(std::string_view key) const;
    using Array = std::vector<std::pair<std::wstring, double>>;
    // Wildcard counters: (instance name, value) pairs; empty when not ready.
    Array array(std::string_view key) const;
    // Same, into `out`, reusing its elements and their string buffers: no heap
    // traffic per sample once the instance set is stable. False (out empty) on error.
    bool array(std::string_view key, Array& out) const;

private:
    void* find(std::string_view key) const;

    void* query_ = nullptr;
    std::vector<std::pair<std::string, void*>> counters_;
    mutable std::vector<unsigned char> buf_;  // reused by array()
};

}  // namespace gp

#endif  // _WIN32
