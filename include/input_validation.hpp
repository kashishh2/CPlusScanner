#pragma once

#include <charconv>
#include <string_view>
#include <system_error>

namespace cisscanner {

inline bool parse_bounded_decimal(std::string_view value, int minimum,
                                  int maximum, int& result) noexcept {
    if (value.empty() || minimum > maximum) return false;
    int parsed = 0;
    const auto conversion =
        std::from_chars(value.data(), value.data() + value.size(), parsed, 10);
    if (conversion.ec != std::errc{} ||
        conversion.ptr != value.data() + value.size() ||
        parsed < minimum || parsed > maximum) {
        return false;
    }
    result = parsed;
    return true;
}

} // namespace cisscanner
