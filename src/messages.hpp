// Binance market-data messages and a small, strict JSON reader for them.
#pragma once
#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "fixed.hpp"
#include "order_book.hpp"

namespace q {

struct DepthUpdate {
    int64_t event_us = 0;
    int64_t first_id = 0;  // "U"
    int64_t last_id = 0;   // "u"
    std::vector<Level> bids, asks;
};

struct Snapshot {
    int64_t last_id = 0;
    std::vector<Level> bids, asks;
};

struct Trade {
    int64_t event_us = 0;
    int64_t id = 0;
    int64_t px = 0, qty = 0;
    bool buyer_is_maker = false;  // true: the aggressor was a seller
};

class Json {
public:
    explicit Json(std::string_view s) : p_(s.data()), end_(s.data() + s.size()) {}

    bool consume(char c) {
        ws();
        if (p_ < end_ && *p_ == c) { ++p_; return true; }
        return false;
    }
    void expect(char c) {
        if (!consume(c)) throw std::runtime_error(std::string("json: expected ") + c);
    }
    // Raw contents; escapes are left as they are (none occur in fields we use).
    std::string_view string() {
        expect('"');
        const char* b = p_;
        while (p_ < end_ && *p_ != '"') p_ += (*p_ == '\\') ? 2 : 1;
        if (p_ >= end_) throw std::runtime_error("json: unterminated string");
        return {b, static_cast<size_t>(p_++ - b)};
    }
    int64_t integer() {
        ws();
        int64_t v = 0;
        auto [ptr, ec] = std::from_chars(p_, end_, v);
        if (ec != std::errc{}) throw std::runtime_error("json: expected integer");
        p_ = ptr;
        return v;
    }
    bool boolean() {
        ws();
        std::string_view r(p_, static_cast<size_t>(end_ - p_));
        if (r.starts_with("true")) { p_ += 4; return true; }
        if (r.starts_with("false")) { p_ += 5; return false; }
        throw std::runtime_error("json: expected boolean");
    }
    void skip(int depth = 0) {
        if (depth > 32) throw std::runtime_error("json: too deep");
        ws();
        if (p_ >= end_) throw std::runtime_error("json: unexpected end");
        if (*p_ == '"') { string(); return; }
        if (*p_ == '{') { object([&](std::string_view) { skip(depth + 1); }); return; }
        if (*p_ == '[') { array([&] { skip(depth + 1); }); return; }
        const char* b = p_;
        while (p_ < end_ && *p_ != ',' && *p_ != '}' && *p_ != ']' && *p_ > ' ') ++p_;
        if (p_ == b) throw std::runtime_error("json: expected value");
    }
    template <class F> void object(F&& on_key) {
        expect('{');
        if (consume('}')) return;
        do {
            std::string_view k = string();
            expect(':');
            on_key(k);
        } while (consume(','));
        expect('}');
    }
    template <class F> void array(F&& on_item) {
        expect('[');
        if (consume(']')) return;
        do on_item(); while (consume(','));
        expect(']');
    }
    void levels(std::vector<Level>& out) {
        array([&] {
            expect('[');
            Level l{};
            l.px = parse_fixed(string());
            expect(',');
            l.qty = parse_fixed(string());
            expect(']');
            out.push_back(l);
        });
    }
    void finish() {
        ws();
        if (p_ != end_) throw std::runtime_error("json: trailing data");
    }

private:
    void ws() { while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) ++p_; }
    const char* p_;
    const char* end_;
};

inline Snapshot parse_snapshot(std::string_view s) {
    Snapshot r;
    bool id = false, b = false, a = false;
    Json j(s);
    j.object([&](std::string_view k) {
        if (k == "lastUpdateId") { r.last_id = j.integer(); id = true; }
        else if (k == "bids") { j.levels(r.bids); b = true; }
        else if (k == "asks") { j.levels(r.asks); a = true; }
        else j.skip();
    });
    j.finish();
    if (!id || !b || !a) throw std::runtime_error("snapshot: missing field");
    return r;
}

struct StreamMessage {
    enum Kind { Other, Depth, TradeKind } kind = Other;
    std::string_view symbol;
    DepthUpdate depth;
    Trade trade;
};

// {"stream":"btcusdt@trade","data":{...}}
inline StreamMessage parse_stream(std::string_view s) {
    StreamMessage m;
    std::string_view type;
    int64_t E = 0, U = -1, u = -1, t = -1, px = -1, qty = -1;
    bool maker = false, hb = false, ha = false, hm = false;
    Json j(s);
    j.object([&](std::string_view top) {
        if (top != "data") { j.skip(); return; }
        j.object([&](std::string_view k) {
            if (k == "e") type = j.string();
            else if (k == "s") m.symbol = j.string();
            else if (k == "E") E = j.integer();
            else if (k == "U") U = j.integer();
            else if (k == "u") u = j.integer();
            else if (k == "t") t = j.integer();
            else if (k == "p") px = parse_fixed(j.string());
            else if (k == "q") qty = parse_fixed(j.string());
            else if (k == "m") { maker = j.boolean(); hm = true; }
            else if (k == "b") { j.levels(m.depth.bids); hb = true; }
            else if (k == "a") { j.levels(m.depth.asks); ha = true; }
            else j.skip();
        });
    });
    j.finish();
    if (type == "depthUpdate") {
        if (U < 0 || u < U || !hb || !ha) throw std::runtime_error("depth: missing field");
        m.kind = StreamMessage::Depth;
        m.depth.event_us = E; m.depth.first_id = U; m.depth.last_id = u;
    } else if (type == "trade") {
        if (t < 0 || px < 0 || qty < 0 || !hm) throw std::runtime_error("trade: missing field");
        m.kind = StreamMessage::TradeKind;
        m.trade = {E, t, px, qty, maker};
    }
    return m;
}

}  // namespace q
