// Simulated spot exchange and cash account.
//
// Model, chosen to be pessimistic where the data leaves a choice:
//  * An order executes against the first book received at least `latency_ms`
//    after it was sent. latency_ms is a full round trip (order out, data back),
//    so that book already reflects the moment the order reached the exchange.
//  * Orders are immediate-or-cancel limits: they take displayed quantity from
//    the best price up to their limit, and the rest is cancelled.
//  * Quantity we took stays unavailable until the exchange changes that level,
//    so the same displayed liquidity is never used twice.
//  * No borrowing: buys need cash including fees, sells need the asset.
//  * Every rounding goes against us. Money is in quote currency, scaled 1e8.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "fixed.hpp"
#include "order_book.hpp"
#include "params.hpp"

namespace q {

enum class OrderSide : uint8_t { Buy, Sell };

// An immediate-or-cancel limit order.
struct Order {
    int symbol;
    OrderSide side;
    int64_t px, qty;
    int64_t signal;  // strategy-defined value that explains the decision
};

enum class Status : uint8_t { Filled, Partial, Unfilled, NoData, NoCash, NoAsset, TooSmall, Blocked };  // Blocked: by the risk gate

inline const char* to_string(Status s) {
    constexpr const char* names[] = {"filled", "partial", "unfilled", "no_data", "no_cash", "no_asset", "too_small", "blocked"};
    return names[static_cast<size_t>(s)];
}

struct Fill { uint64_t order; int symbol; OrderSide side; int64_t px, qty, fee; };
struct OrderResult { uint64_t order; int symbol; OrderSide side; int64_t filled; Status status; };

struct SimParams {
    int64_t fee_ppm = 1000;     // 0.1 %: Binance spot, no discounts
    int64_t latency_ms = 200;
    int64_t cash = 10'000;
    int64_t min_notional = 5;   // smallest order value the exchange accepts

    std::string spec() const {
        return "fee_ppm=" + std::to_string(fee_ppm) + ",latency_ms=" + std::to_string(latency_ms) +
               ",cash=" + std::to_string(cash) + ",min_notional=" + std::to_string(min_notional);
    }
    static SimParams parse(std::string_view s) {
        SimParams p;
        parse_params(s, {{"fee_ppm", &p.fee_ppm}, {"latency_ms", &p.latency_ms}, {"cash", &p.cash}, {"min_notional", &p.min_notional}});
        if (p.fee_ppm < 0 || p.fee_ppm > 100'000 || p.latency_ms < 0 || p.latency_ms > 60'000 || p.cash < 1 ||
            p.cash > 1'000'000'000 || p.min_notional < 0 || p.min_notional > p.cash)
            throw std::runtime_error("sim: parameter out of range");
        return p;
    }
};

struct SimStats {
    uint64_t orders = 0, fills = 0;
    uint64_t by_status[8] = {};
    int64_t fees = 0, volume = 0;
    uint64_t closes = 0;             // sell orders that filled at least partly
    uint64_t wins_before_fees = 0, wins_after_fees = 0;
    int64_t max_drawdown = 0;
};

class Simulator {
public:
    static constexpr int64_t kMaxWaitNs = 1'000'000'000;  // no book for this long: give up

    Simulator() = default;
    Simulator(SimParams p, size_t symbols) : p_(p), cash_(p.cash * kScale), peak_(cash_), syms_(symbols) {}

    void submit(uint64_t id, const Order& o, int64_t now_ns) {
        if (o.px <= 0 || o.qty <= 0) throw std::runtime_error("sim: order needs a positive price and quantity");
        syms_.at(static_cast<size_t>(o.symbol)).pending.push_back({id, o, now_ns + p_.latency_ms * 1'000'000});
        ++stats_.orders;
    }

    void on_book(int symbol, const OrderBook& b, int64_t now_ns, std::vector<Fill>& fills, std::vector<OrderResult>& results) {
        Sym& s = syms_.at(static_cast<size_t>(symbol));
        while (!s.pending.empty() && s.pending.front().due_ns <= now_ns) {
            const Pending o = s.pending.front();
            s.pending.pop_front();
            int64_t filled = 0;
            const Status st = now_ns - o.due_ns > kMaxWaitNs ? Status::NoData : execute(s, o, b, fills, filled);
            ++stats_.by_status[static_cast<size_t>(st)];
            results.push_back({o.id, symbol, o.order.side, filled, st});
        }
        if (!b.bids.empty()) s.bid = b.bids.at(0).px;
        const int64_t e = equity();
        peak_ = std::max(peak_, e);
        stats_.max_drawdown = std::max(stats_.max_drawdown, peak_ - e);
    }

    int64_t cash() const { return cash_; }
    uint64_t in_flight() const {
        uint64_t n = 0;
        for (const Sym& s : syms_) n += s.pending.size();
        return n;
    }
    int64_t position(int symbol) const { return syms_.at(static_cast<size_t>(symbol)).qty; }
    // Account value if everything were sold at the last best bid, after fees.
    int64_t equity() const {
        int64_t e = cash_;
        for (const Sym& s : syms_) {
            const int64_t v = value(s.bid, s.qty, false);
            e += v - fee(v);
        }
        return e;
    }
    int64_t pnl() const { return equity() - p_.cash * kScale; }
    int64_t pnl_before_fees() const {
        int64_t e = cash_ + stats_.fees;
        for (const Sym& s : syms_) e += value(s.bid, s.qty, false);
        return e - p_.cash * kScale;
    }
    const SimStats& stats() const { return stats_; }
    const SimParams& params() const { return p_; }

private:
    struct Pending { uint64_t id; Order order; int64_t due_ns; };
    struct Taken { int64_t displayed, used; };
    struct Sym {
        std::deque<Pending> pending;
        int64_t qty = 0, bid = 0;
        int64_t cost = 0, cost_with_fees = 0;  // of the quantity held
        std::map<int64_t, Taken> taken_bids, taken_asks;
    };

    static int64_t value(int64_t px, int64_t qty, bool round_up) {
        const __int128 v = (static_cast<__int128>(px) * qty + (round_up ? kScale - 1 : 0)) / kScale;
        if (v > INT64_MAX) throw std::runtime_error("sim: value overflow");
        return static_cast<int64_t>(v);
    }
    int64_t fee(int64_t v) const {
        return static_cast<int64_t>((static_cast<__int128>(v) * p_.fee_ppm + 999'999) / 1'000'000);
    }

    Status execute(Sym& s, const Pending& p, const OrderBook& b, std::vector<Fill>& fills, int64_t& filled) {
        const Order& o = p.order;
        const bool buy = o.side == OrderSide::Buy;
        const int64_t v = value(o.px, o.qty, buy);
        if (v < p_.min_notional * kScale) return Status::TooSmall;
        if (buy && v + fee(v) > cash_) return Status::NoCash;
        if (!buy && o.qty > s.qty) return Status::NoAsset;
        int64_t gain = 0, gain_after_fees = 0;
        if (buy) take(s, p, b.asks, s.taken_asks, fills, filled, gain, gain_after_fees);
        else take(s, p, b.bids, s.taken_bids, fills, filled, gain, gain_after_fees);
        if (!buy && filled > 0) {
            ++stats_.closes;
            stats_.wins_before_fees += gain > 0;
            stats_.wins_after_fees += gain_after_fees > 0;
        }
        return filled == o.qty ? Status::Filled : filled > 0 ? Status::Partial : Status::Unfilled;
    }

    template <class BookSide>
    void take(Sym& s, const Pending& p, const BookSide& side, std::map<int64_t, Taken>& taken, std::vector<Fill>& fills,
              int64_t& filled, int64_t& gain, int64_t& gain_after_fees) {
        const Order& o = p.order;
        const bool buy = o.side == OrderSide::Buy;
        for (size_t i = 0; i < side.size() && filled < o.qty; ++i) {
            const Level l = side.at(i);
            if (buy ? l.px > o.px : l.px < o.px) break;
            Taken& t = taken[l.px];
            if (t.displayed != l.qty) t = {l.qty, 0};
            const int64_t n = std::min(o.qty - filled, l.qty - t.used);
            if (n <= 0) continue;
            const int64_t v = value(l.px, n, buy), f = fee(v);
            if (buy) {
                if (v + f > cash_) break;  // rounding across many levels
                cash_ -= v + f;
                s.qty += n;
                s.cost += v;
                s.cost_with_fees += v + f;
            } else {
                const auto part = [&](int64_t c) { return static_cast<int64_t>(static_cast<__int128>(c) * n / s.qty); };
                const int64_t c = part(s.cost), cf = part(s.cost_with_fees);
                cash_ += v - f;
                s.qty -= n;
                s.cost -= c;
                s.cost_with_fees -= cf;
                gain += v - c;
                gain_after_fees += v - f - cf;
            }
            t.used += n;
            filled += n;
            stats_.fees += f;
            stats_.volume += v;
            ++stats_.fills;
            fills.push_back({p.id, o.symbol, o.side, l.px, n, f});
        }
    }

    SimParams p_;
    int64_t cash_ = 0, peak_ = 0;
    std::vector<Sym> syms_;
    SimStats stats_;
};

}  // namespace q
