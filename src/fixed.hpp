// Prices and quantities are integers scaled by 1e8. No floating point ever
// enters the book, so comparisons are exact and replays are bit-identical.
#pragma once
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace q {

inline constexpr int64_t kScale = 100'000'000;

inline int64_t parse_fixed(std::string_view s) {
    int64_t v = 0;
    int decimals = -1;  // -1 until '.' is seen
    bool digit = false;
    for (char c : s) {
        if (c == '.') {
            if (decimals >= 0) throw std::runtime_error("fixed: two decimal points");
            decimals = 0;
            continue;
        }
        if (c < '0' || c > '9') throw std::runtime_error("fixed: bad character");
        digit = true;
        if (decimals == 8) {
            if (c != '0') throw std::runtime_error("fixed: more than 8 decimals");
            continue;
        }
        if (__builtin_mul_overflow(v, 10, &v) || __builtin_add_overflow(v, c - '0', &v))
            throw std::runtime_error("fixed: overflow");
        if (decimals >= 0) ++decimals;
    }
    if (!digit) throw std::runtime_error("fixed: no digits");
    for (int i = decimals < 0 ? 0 : decimals; i < 8; ++i)
        if (__builtin_mul_overflow(v, 10, &v)) throw std::runtime_error("fixed: overflow");
    return v;
}

// Display only.
inline double to_double(int64_t v) { return static_cast<double>(v) / kScale; }

}  // namespace q
