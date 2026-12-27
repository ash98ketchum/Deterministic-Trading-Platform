// Binance candles: one JSON answer to rows of our CSV files.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "messages.hpp"

namespace q {

inline constexpr const char* kKlineHeader = "open_ms,open,high,low,close,volume,trades,taker_buy_volume\n";

struct Kline { int64_t open_ms, close_ms; std::string row; };  // row: without a line end

inline std::vector<Kline> parse_klines(std::string_view body) {
    std::vector<Kline> out;
    Json js(body);
    js.array([&] {
        js.expect('[');
        Kline k{js.integer(), 0, ""}; js.expect(',');
        k.row = std::to_string(k.open_ms);
        for (int i = 0; i < 5; ++i) {  // open high low close volume
            const std::string_view v = js.string(); js.expect(',');
            (void)parse_fixed(v);
            k.row += ','; k.row += v;
        }
        k.close_ms = js.integer(); js.expect(',');
        js.skip(); js.expect(',');     // quote volume
        k.row += ',' + std::to_string(js.integer()); js.expect(',');
        const std::string_view buy = js.string(); js.expect(',');
        (void)parse_fixed(buy);
        k.row += ','; k.row += buy;
        js.skip(); js.expect(',');
        js.skip(); js.expect(']');
        out.push_back(std::move(k));
    });
    js.finish();
    return out;
}

inline int64_t parse_server_time(std::string_view body) {
    int64_t t = 0;
    Json js(body);
    js.object([&](std::string_view k) { if (k == "serverTime") t = js.integer(); else js.skip(); });
    js.finish();
    if (t <= 0) throw std::runtime_error("no server time");
    return t;
}

}  // namespace q
