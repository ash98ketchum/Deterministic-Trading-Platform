// "key=integer,key=integer" configuration strings.
#pragma once
#include <charconv>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace q {

using ParamKeys = std::map<std::string_view, int64_t*>;

inline void parse_params(std::string_view s, const ParamKeys& keys) {
    while (!s.empty()) {
        const size_t comma = s.find(',');
        const std::string_view item = s.substr(0, comma);
        const size_t eq = item.find('=');
        const auto it = keys.find(item.substr(0, eq));
        if (eq == std::string_view::npos || it == keys.end()) throw std::runtime_error("bad parameter: " + std::string(item));
        const std::string_view v = item.substr(eq + 1);
        const auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), *it->second);
        if (ec != std::errc{} || end != v.data() + v.size()) throw std::runtime_error("bad parameter: " + std::string(item));
        s = comma == std::string_view::npos ? std::string_view{} : s.substr(comma + 1);
    }
}

}  // namespace q
