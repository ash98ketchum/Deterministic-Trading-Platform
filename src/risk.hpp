// The risk gate: every order passes through it, and nothing a strategy does can
// go around it. Like the rest of the engine it sees only recorded data, so a
// replay refuses the same orders and stops at the same moment.
//
// Limits refuse single orders. The kill switch stops trading for the rest of the
// run; it is pulled by a person or by losses, a runaway strategy or a failed book
// audit, and by default sells what is held. There is no way to reset it.
//
// Spot and long-only: a sell can only reduce risk, so size and position limits
// apply to buys. A position that has grown must always be sellable.
#pragma once
#include <deque>
#include <map>
#include <optional>
#include <string>

#include "order_book.hpp"
#include "params.hpp"
#include "simulator.hpp"

namespace q {

struct RiskParams {  // money in whole units of the quote currency
    int64_t max_order = 1'000;      // value of one buy
    int64_t max_position = 2'000;   // per symbol, including buys on their way
    int64_t max_exposure = 5'000;   // all symbols together, likewise
    int64_t collar_ppm = 5'000;     // how far past the best price a limit may be
    int64_t max_orders = 60;        // in any 60 seconds
    int64_t max_blocked = 20;       // refused in any 60 seconds before the kill switch trips
    int64_t max_age_ms = 2'000;     // of the market data an order is based on
    int64_t max_loss = 100;         // since the start, after fees: kill
    int64_t max_drawdown = 200;     // from the highest account value: kill
    int64_t flatten = 1;            // 1: sell everything when killed, 0: keep it

    std::string spec() const {
        std::string s;
        RiskParams copy = *this;
        for (const auto& [k, v] : copy.keys()) s += (s.empty() ? "" : ",") + std::string(k) + '=' + std::to_string(*v);
        return s;
    }
    static RiskParams parse(std::string_view s) {
        RiskParams p;
        parse_params(s, p.keys());
        for (const auto& [k, v] : p.keys())
            if (*v < (k == "flatten" || k == "collar_ppm" ? 0 : 1) || *v > (k == "flatten" ? 1 : k == "collar_ppm" ? 100'000 : 1'000'000'000))
                throw std::runtime_error("risk: " + std::string(k) + " out of range");
        return p;
    }

private:
    ParamKeys keys() {
        return {{"max_order", &max_order}, {"max_position", &max_position}, {"max_exposure", &max_exposure}, {"collar_ppm", &collar_ppm},
                {"max_orders", &max_orders}, {"max_blocked", &max_blocked}, {"max_age_ms", &max_age_ms}, {"max_loss", &max_loss},
                {"max_drawdown", &max_drawdown}, {"flatten", &flatten}};
    }
};

class RiskGate {
public:
    RiskGate() = default;
    RiskGate(RiskParams p, size_t symbols) : p_(p), syms_(symbols) {}

    void on_book(int symbol, const OrderBook& b, int64_t now_ns) {
        Sym& s = at(symbol);
        s.live = b.two_sided();
        if (!s.live) return;
        s.bid = b.bids.at(0).px;
        s.ask = b.asks.at(0).px;
        s.seen_ns = now_ns;
    }
    void on_book_lost(int symbol) { at(symbol).live = false; }

    // Null if the order may go out, otherwise the reason why not.
    // lag_ns: age of the newest exchange message, by the wall clock.
    const char* check(const Order& o, int64_t now_ns, int64_t lag_ns, const Simulator& sim) {
        const char* why = refuse(o, now_ns, lag_ns, sim);
        if (!why) return nullptr;
        ++blocked_[why];
        // Missing or old data is not the strategy's fault.
        if (why != kKilled && why != kNoBook && why != kStale) {
            expire(recent_blocks_, now_ns);
            recent_blocks_.push_back(now_ns);
            if (static_cast<int64_t>(recent_blocks_.size()) > p_.max_blocked) kill("runaway");
        }
        return why;
    }

    void sent(uint64_t id, const Order& o, int64_t now_ns, bool by_gate) {
        recent_orders_.push_back(now_ns);
        const __int128 v = o.side == OrderSide::Buy ? value(o.px, o.qty) : 0;
        open_[id] = {v, by_gate};
        at(o.symbol).buying += v;
        ++at(o.symbol).open;
    }
    // Returns whether the finished order was the gate's own.
    bool done(const OrderResult& r) {
        const auto it = open_.find(r.order);
        if (it == open_.end()) throw std::runtime_error("risk: an order finished that was never approved");
        const Open o = it->second;
        open_.erase(it);
        at(r.symbol).buying -= o.value;
        --at(r.symbol).open;
        return o.by_gate;
    }

    // Losses, checked with every record.
    void watch(const Simulator& sim) {
        if (-sim.pnl() >= p_.max_loss * kScale) kill("max_loss");
        if (sim.stats().max_drawdown >= p_.max_drawdown * kScale) kill("max_drawdown");
    }
    void kill(const char* reason) { if (reason_.empty()) reason_ = reason; }
    bool killed() const { return !reason_.empty(); }
    const std::string& kill_reason() const { return reason_; }

    // After a kill: the order that sells the holding, once nothing is in flight.
    // Called with every record, so it retries until only dust is left.
    std::optional<Order> flatten(int symbol, const OrderBook& b, int64_t now_ns, int64_t lag_ns, const Simulator& sim) const {
        const Sym& s = syms_.at(static_cast<size_t>(symbol));
        const int64_t qty = sim.position(symbol);
        if (!p_.flatten || !killed() || qty <= 0 || s.open || bad_data(s, now_ns, lag_ns)) return {};
        int64_t px = s.bid;  // the lowest price on display that the collar allows
        for (size_t i = 0; i < b.bids.size() && b.bids.at(i).px >= lowest(s); ++i) px = b.bids.at(i).px;
        if (value(px, qty) < static_cast<__int128>(sim.params().min_notional) * kScale) return {};
        return Order{symbol, OrderSide::Sell, px, qty, 0};
    }

    const RiskParams& params() const { return p_; }
    const std::map<std::string, uint64_t>& blocked() const { return blocked_; }

private:
    static constexpr const char *kKilled = "killed", *kNoBook = "no_book", *kStale = "stale_data";
    struct Sym {
        bool live = false;
        int64_t bid = 0, ask = 0, seen_ns = 0;
        __int128 buying = 0;  // value of buys on their way
        uint64_t open = 0;    // orders on their way
    };
    struct Open { __int128 value; bool by_gate; };

    Sym& at(int s) { return syms_.at(static_cast<size_t>(s)); }
    static __int128 value(int64_t px, int64_t qty) { return (static_cast<__int128>(px) * qty + kScale - 1) / kScale; }
    static void expire(std::deque<int64_t>& d, int64_t now_ns) {
        while (!d.empty() && now_ns - d.front() >= 60'000'000'000) d.pop_front();
    }
    const char* bad_data(const Sym& s, int64_t now_ns, int64_t lag_ns) const {
        const int64_t max = p_.max_age_ms * 1'000'000;
        if (!s.live) return kNoBook;
        return now_ns - s.seen_ns > max || lag_ns > max || lag_ns < -max ? kStale : nullptr;  // negative: our clock is wrong
    }
    int64_t lowest(const Sym& s) const { return s.bid - static_cast<int64_t>(static_cast<__int128>(s.bid) * p_.collar_ppm / 1'000'000); }

    const char* refuse(const Order& o, int64_t now_ns, int64_t lag_ns, const Simulator& sim) {
        if (killed()) return kKilled;
        if (o.symbol < 0 || static_cast<size_t>(o.symbol) >= syms_.size() || o.px <= 0 || o.qty <= 0) return "invalid";
        const Sym& s = at(o.symbol);
        if (const char* why = bad_data(s, now_ns, lag_ns)) return why;
        const auto money = [](int64_t whole) { return static_cast<__int128>(whole) * kScale; };
        if (o.side == OrderSide::Buy) {
            const __int128 v = value(o.px, o.qty);
            if (v > money(p_.max_order)) return "order_size";
            if (o.px > s.ask + static_cast<__int128>(s.ask) * p_.collar_ppm / 1'000'000) return "price";
            const auto held = [&](size_t i) { return value(syms_[i].ask, sim.position(static_cast<int>(i))) + syms_[i].buying; };
            if (held(static_cast<size_t>(o.symbol)) + v > money(p_.max_position)) return "position";
            __int128 all = v;
            for (size_t i = 0; i < syms_.size(); ++i) all += held(i);
            if (all > money(p_.max_exposure)) return "exposure";
        } else {
            if (o.qty > sim.position(o.symbol)) return "oversell";
            if (o.px < lowest(s)) return "price";
        }
        expire(recent_orders_, now_ns);
        return static_cast<int64_t>(recent_orders_.size()) >= p_.max_orders ? "rate" : nullptr;
    }

    RiskParams p_;
    std::vector<Sym> syms_;
    std::map<uint64_t, Open> open_;
    std::deque<int64_t> recent_orders_, recent_blocks_;
    std::map<std::string, uint64_t> blocked_;
    std::string reason_;
};

}  // namespace q
