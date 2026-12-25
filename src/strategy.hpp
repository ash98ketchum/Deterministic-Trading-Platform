// Strategy interface and strategies.
//
// Rules that keep a strategy deterministic: decide only from the arguments of
// the callbacks and from own state. No clocks, no randomness, no I/O.
#pragma once
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "messages.hpp"
#include "order_book.hpp"
#include "params.hpp"
#include "simulator.hpp"

namespace q {

// A line for the journal that is not an order. The fields map to its columns.
struct Note {
    const char* event;
    uint64_t id;
    int symbol;
    bool up;
    int64_t px, qty;
    std::string text;
};

// What a callback may see and do.
class Context {
public:
    Context(int64_t now, std::vector<Order>& out, std::vector<Note>* notes = nullptr) : now_ns(now), out_(out), notes_(notes) {}
    const int64_t now_ns;  // recorded monotonic receive time; only differences are meaningful
    void send(const Order& o) { out_.push_back(o); }
    void note(Note n) { if (notes_) notes_->push_back(std::move(n)); }
private:
    std::vector<Order>& out_;
    std::vector<Note>* notes_;
};

class Strategy {
public:
    virtual ~Strategy() = default;
    // Full configuration including defaults; make_strategy(spec()) rebuilds it.
    virtual std::string spec() const = 0;
    virtual void on_start(const std::vector<std::string>& symbols) = 0;
    virtual void on_book(Context&, int symbol, const OrderBook&) = 0;
    virtual void on_trade(Context&, int /*symbol*/, const Trade&) {}
    // The book is unusable until the next on_book (gap, disconnect, bad audit).
    virtual void on_book_lost(Context&, int symbol) = 0;
    // Exactly one per order, once the exchange has dealt with it.
    virtual void on_order_done(Context&, const OrderResult&) = 0;
    // Short progress text for people; empty for strategies that trade.
    virtual std::string summary() const { return ""; }
};

// Example strategy that exercises the framework; it is NOT a researched edge.
// Holds at most one position per symbol: buys when resting bids outweigh asks
// near the top of the book, sells everything when asks outweigh bids.
class ImbalanceStrategy final : public Strategy {
public:
    struct Params {
        int64_t levels = 5;
        int64_t threshold_ppm = 600'000;  // |bids - asks| / (bids + asks)
        int64_t cooldown_ms = 1000;       // per symbol
        int64_t notional = 100;           // quote currency per order
    };
    explicit ImbalanceStrategy(Params p) : p_(p) {
        if (p.levels < 1 || p.levels > 1000 || p.threshold_ppm < 0 || p.threshold_ppm > 1'000'000 ||
            p.cooldown_ms < 0 || p.cooldown_ms > 86'400'000 || p.notional < 1 || p.notional > 1'000'000)
            throw std::runtime_error("imbalance: parameter out of range");
    }
    std::string spec() const override {
        return "imbalance:levels=" + std::to_string(p_.levels) + ",threshold_ppm=" + std::to_string(p_.threshold_ppm) +
               ",cooldown_ms=" + std::to_string(p_.cooldown_ms) + ",notional=" + std::to_string(p_.notional);
    }
    void on_start(const std::vector<std::string>& symbols) override { state_.assign(symbols.size(), {}); }

    void on_book(Context& c, int sym, const OrderBook& b) override {
        State& s = state_[static_cast<size_t>(sym)];
        if (!b.two_sided() || s.waiting || c.now_ns < s.ready_at) return;
        __int128 bid = 0, ask = 0;
        for (size_t i = 0; i < static_cast<size_t>(p_.levels); ++i) {
            if (i < b.bids.size()) bid += b.bids.at(i).qty;
            if (i < b.asks.size()) ask += b.asks.at(i).qty;
        }
        const auto ppm = static_cast<int64_t>((bid - ask) * 1'000'000 / (bid + ask));
        if (ppm < p_.threshold_ppm && ppm > -p_.threshold_ppm) return;
        const bool buy = ppm > 0;
        // Leftovers worth less than 10 are too small to sell; ignore them.
        const bool holding = static_cast<__int128>(s.position) * b.bids.at(0).px >= static_cast<__int128>(10) * kScale * kScale;
        if (buy == holding) return;
        const int64_t px = buy ? b.asks.at(0).px : b.bids.at(0).px;  // price that trades now
        constexpr int64_t kStep = 10'000;  // 0.0001 units
        const int64_t qty = buy ? static_cast<int64_t>(static_cast<__int128>(p_.notional) * kScale * kScale / px) / kStep * kStep
                                : s.position;
        if (qty == 0) return;
        c.send({sym, buy ? OrderSide::Buy : OrderSide::Sell, px, qty, ppm});
        s.waiting = true;
        s.ready_at = c.now_ns + p_.cooldown_ms * 1'000'000;
    }
    void on_book_lost(Context&, int) override {}  // keeps no book-derived state
    void on_order_done(Context&, const OrderResult& r) override {
        State& s = state_[static_cast<size_t>(r.symbol)];
        s.waiting = false;
        s.position += r.side == OrderSide::Buy ? r.filled : -r.filled;
    }

private:
    struct State { int64_t ready_at = INT64_MIN, position = 0; bool waiting = false; };
    Params p_;
    std::vector<State> state_;
};

// "name" or "name:key=integer,key=integer"
inline std::unique_ptr<Strategy> make_strategy(std::string_view spec) {
    const size_t colon = spec.find(':');
    const std::string_view name = spec.substr(0, colon);
    if (name != "imbalance") throw std::runtime_error("unknown strategy: " + std::string(name));

    ImbalanceStrategy::Params p;
    if (colon != std::string_view::npos)
        parse_params(spec.substr(colon + 1), {{"levels", &p.levels}, {"threshold_ppm", &p.threshold_ppm},
                                              {"cooldown_ms", &p.cooldown_ms}, {"notional", &p.notional}});
    return std::make_unique<ImbalanceStrategy>(p);
}

}  // namespace q
