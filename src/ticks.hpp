// Features from the live order book, sampled once per second.
#pragma once
#include <array>
#include <cmath>
#include <deque>
#include <functional>
#include <vector>

#include "strategy.hpp"

namespace q {

inline constexpr size_t kTickFeatures = 12;
inline constexpr int64_t kHorizonsMs[] = {1000, 5000, 10'000, 30'000, 60'000};
inline constexpr size_t kHorizons = 5;

struct TickSample {
    int64_t t_ns = 0;
    std::array<double, kTickFeatures> x{};
    std::array<double, kHorizons> move{};  // bps, from the entry price
    double entry = 0;
    int64_t entry_e8 = 0;  // the same price, exact
    uint64_t id = 0;
    size_t filled = 0;
};

// A Strategy that never trades: it sees exactly what a strategy would see.
class TickSampler final : public Strategy {
public:
    static constexpr int64_t kSec = 1'000'000'000, kDelay = 200'000'000;
    std::string spec() const override { return "sampler"; }
    void on_start(const std::vector<std::string>& s) override { names = s; st_.clear(); st_.resize(s.size()); samples.assign(s.size(), {}); }
    void on_order_done(Context&, const OrderResult&) override {}
    // A hole in the data: drop everything whose window or target crosses it.
    void on_book_lost(Context& c, int s) override {
        State& a = st_[static_cast<size_t>(s)];
        if (on_void) for (const TickSample& o : a.open) on_void(c, s, o);
        a = State{};
    }

    void on_trade(Context& c, int s, const Trade& t) override {
        State& a = st_[static_cast<size_t>(s)];
        if (a.hist.empty()) return;
        const double q = to_double(t.qty);
        (t.buyer_is_maker ? a.sold : a.bought) += q;
        (void)c;
    }
    void on_book(Context& c, int s, const OrderBook& b) override {
        if (!b.two_sided()) return;
        State& a = st_[static_cast<size_t>(s)];
        const Level bid = b.bids.at(0), ask = b.asks.at(0);
        const double bp = to_double(bid.px), ap = to_double(ask.px), bq = to_double(bid.qty), aq = to_double(ask.qty), mid = (bp + ap) / 2;
        if (!a.hist.empty()) {  // order flow imbalance at the best prices (Cont, Kukanov, Stoikov)
            if (bid.px >= a.bid.px) a.ofi += bq;
            if (bid.px <= a.bid.px) a.ofi -= to_double(a.bid.qty);
            if (ask.px <= a.ask.px) a.ofi -= aq;
            if (ask.px >= a.ask.px) a.ofi += to_double(a.ask.qty);
        }
        a.bid = bid; a.ask = ask;
        const int64_t mid_e8 = (bid.px + ask.px) / 2;  // exact: ticks are even at this scale
        a.hist.push_back({c.now_ns, mid, a.ofi, a.bought, a.sold});
        while (a.hist.size() > 2 && a.hist[1].t <= c.now_ns - 61 * kSec) a.hist.pop_front();

        for (TickSample& o : a.open) {  // targets of earlier samples
            if (o.entry == 0 && c.now_ns >= o.t_ns + kDelay) { o.entry = mid; o.entry_e8 = mid_e8; }
            while (o.entry > 0 && o.filled < kHorizons && c.now_ns >= o.t_ns + kDelay + kHorizonsMs[o.filled] * 1'000'000)
            {
                o.move[o.filled++] = (mid / o.entry - 1) * 1e4;
                if (on_target) on_target(c, s, o, o.filled - 1, mid_e8);
            }
        }
        while (!a.open.empty() && a.open.front().filled == kHorizons) {
            if (keep) samples[static_cast<size_t>(s)].push_back(a.open.front());
            a.open.pop_front();
        }

        if (c.now_ns < a.next || c.now_ns - a.hist.front().t < 60 * kSec) return;
        a.next = c.now_ns + kSec;
        TickSample n;
        n.t_ns = c.now_ns;
        size_t i = 0;
        const auto imbalance = [&](size_t d) {
            double x = 0, y = 0;
            for (size_t k = 0; k < d; ++k) { if (k < b.bids.size()) x += to_double(b.bids.at(k).qty); if (k < b.asks.size()) y += to_double(b.asks.at(k).qty); }
            return (x - y) / (x + y);
        };
        for (size_t d : {1, 5, 20}) n.x[i++] = imbalance(d);
        const Point& now = a.hist.back();
        const Point& m = back(a, c.now_ns - 60 * kSec);
        const double volume = now.bought + now.sold - m.bought - m.sold + 1e-9;
        for (int64_t w : {1, 5, 30}) {
            const Point& p = back(a, c.now_ns - w * kSec);
            n.x[i++] = (now.ofi - p.ofi) / volume;
            n.x[i++] = (now.bought - p.bought - now.sold + p.sold) / volume;
            n.x[i++] = (mid / p.mid - 1) * 1e4;
        }
        n.id = next_id_++;
        if (on_sample) on_sample(c, s, n, mid_e8);
        a.open.push_back(n);
    }

    std::vector<std::string> names;
    std::vector<std::vector<TickSample>> samples;  // per symbol, complete ones only
    bool keep = true;                              // false: do not collect samples
    // Hooks: features just taken; one target just became known; data was lost.
    std::function<void(Context&, int, const TickSample&, int64_t mid_e8)> on_sample;
    std::function<void(Context&, int, const TickSample&, size_t horizon, int64_t mid_e8)> on_target;
    std::function<void(Context&, int, const TickSample&)> on_void;

private:
    struct Point { int64_t t; double mid, ofi, bought, sold; };
    struct State {
        std::deque<Point> hist;
        std::deque<TickSample> open;
        Level bid{}, ask{};
        double ofi = 0, bought = 0, sold = 0;
        int64_t next = 0;
    };
    // Latest point at or before time t.
    static const Point& back(const State& a, int64_t t) {
        auto it = std::upper_bound(a.hist.begin(), a.hist.end(), t, [](int64_t v, const Point& p) { return v < p.t; });
        return it == a.hist.begin() ? *it : *(it - 1);
    }
    std::vector<State> st_;
    uint64_t next_id_ = 0;
};

}  // namespace q
