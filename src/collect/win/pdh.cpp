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

std::vector<std::pair<std::wstring, double>> PdhQuery::array(std::string_view key) const {
    std::vector<std::pair<std::wstring, double>> out;
    auto* c = find(key);
    if (!c) return out;
    for (int attempt = 0; attempt < 2; ++attempt) {
        DWORD bytes = static_cast<DWORD>(buf_.size());
        DWORD count = 0;
        auto* items = buf_.empty() ? nullptr : reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf_.data());
        const PDH_STATUS st = PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(c), kFmt, &bytes,
                                                           &count, items);
        if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
            buf_.resize(bytes);
            continue;
        }
        if (st != ERROR_SUCCESS) return out;
        out.reserve(count);
        for (DWORD i = 0; i < count; ++i)
            if (valid(items[i].FmtValue.CStatus))
                out.emplace_back(items[i].szName, items[i].FmtValue.doubleValue);
        return out;
    }
    return out;
}

}  // namespace gp

#endif  // _WIN32
