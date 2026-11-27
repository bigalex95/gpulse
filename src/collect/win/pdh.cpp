#ifdef _WIN32

#include "collect/win/pdh.hpp"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

namespace gp {

namespace {
constexpr DWORD kFmt = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100;

bool valid(DWORD cstatus) {
    return cstatus == PDH_CSTATUS_VALID_DATA || cstatus == PDH_CSTATUS_NEW_DATA;
}
}  // namespace

PdhQuery::PdhQuery() {
    PDH_HQUERY q = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &q) == ERROR_SUCCESS) query_ = q;
}

PdhQuery::~PdhQuery() {
    if (query_) PdhCloseQuery(static_cast<PDH_HQUERY>(query_));
}

bool PdhQuery::add(std::wstring_view english_path, std::string key) {
    if (!query_) return false;
    const std::wstring path(english_path);
    PDH_HCOUNTER c = nullptr;
    if (PdhAddEnglishCounterW(static_cast<PDH_HQUERY>(query_), path.c_str(), 0, &c) != ERROR_SUCCESS)
        return false;
    counters_.emplace_back(std::move(key), c);
    return true;
}

bool PdhQuery::collect() {
    return query_ && PdhCollectQueryData(static_cast<PDH_HQUERY>(query_)) == ERROR_SUCCESS;
}

void* PdhQuery::find(std::string_view key) const {
    for (const auto& [k, c] : counters_)
        if (k == key) return c;
    return nullptr;
}

std::optional<double> PdhQuery::value(std::string_view key) const {
    auto* c = find(key);
    if (!c) return std::nullopt;
    PDH_FMT_COUNTERVALUE v{};
    if (PdhGetFormattedCounterValue(static_cast<PDH_HCOUNTER>(c), kFmt, nullptr, &v) != ERROR_SUCCESS ||
        !valid(v.CStatus))
        return std::nullopt;
    return v.doubleValue;
}

PdhQuery::Array PdhQuery::array(std::string_view key) const {
    Array out;
    array(key, out);
    return out;
}

bool PdhQuery::array(std::string_view key, Array& out) const {
    std::size_t n = 0;  // elements of `out` filled so far (reused, not reallocated)
    bool ok = false;
    if (auto* c = find(key)) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            DWORD bytes = static_cast<DWORD>(buf_.size());
            DWORD count = 0;
            auto* items =
                buf_.empty() ? nullptr : reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf_.data());
            const PDH_STATUS st = PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(c), kFmt,
                                                               &bytes, &count, items);
            if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
                if (bytes > buf_.size()) buf_.resize(bytes);  // grows only, never shrinks
                continue;
            }
            if (st != ERROR_SUCCESS) break;
            ok = true;
            for (DWORD i = 0; i < count; ++i) {
                if (!valid(items[i].FmtValue.CStatus)) continue;
                if (n < out.size()) {
                    out[n].first.assign(items[i].szName);
                    out[n].second = items[i].FmtValue.doubleValue;
                } else {
                    out.emplace_back(items[i].szName, items[i].FmtValue.doubleValue);
                }
                ++n;
            }
            break;
        }
    }
    out.resize(n);
    return ok;
}

}  // namespace gp

#endif  // _WIN32
