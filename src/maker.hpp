// Market making on recorded data: resting orders with a queue position, and a
// quoting rule. Research only: it is not connected to the live recorder or the
// risk gate. The assumptions are listed in RESEARCH.md ("Market making").
#pragma once
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>

#include "fixed.hpp"
#include "messages.hpp"
#include "order_book.hpp"

namespace q {

template <class BookSide>
int64_t displayed_at(const BookSide& s, int64_t px, bool bids) {
    size_t lo = 0, hi = s.size();  // depth 0 is the best price
    while (lo < hi) {
        const size_t m = (lo + hi) / 2;
        const int64_t p = s.at(m).px;
        if (p == px) return s.at(m).qty;
        if (bids ? p > px : p < px) lo = m + 1; else hi = m;
    }
    return 0;
}

// One side of our quotes: at most one resting order and one action on its way.
struct RestingSide {
    bool buy;
    struct Live { int64_t px, left, ahead, since_event_us; };
    struct Action { int64_t due_ns, px, qty; };  // cancels what rests; px 0: place nothing new
    std::optional<Live> live;
    std::optional<Action> action;
    uint64_t rejected = 0;

    // The action takes effect at the exchange. Later messages already reflect it.
    // Trades arrive at once but the book only every 100 ms, so between two books we
    // cannot know whether a new order would still rest. A cancel therefore works on
    // time, and a new order waits for the next book (fresh).
    void act(const OrderBook& b, int64_t now_ns, int64_t event_us, bool fresh) {
        if (!action || action->due_ns > now_ns) return;
        live.reset();
        if (action->px && !fresh) return;
        const Action a = *action;
        action.reset();
        if (!a.px || a.qty <= 0) return;
        if (buy ? a.px >= b.asks.at(0).px : a.px <= b.bids.at(0).px) { ++rejected; return; }  // post-only
        live = Live{a.px, a.qty, buy ? displayed_at(b.bids, a.px, true) : displayed_at(b.asks, a.px, false), event_us};
    }
    // Both return the quantity filled, always at live->px.
    int64_t on_trade(const Trade& t) {
        if (!live || t.buyer_is_maker != buy || t.event_us < live->since_event_us) return 0;
        if (buy ? t.px > live->px : t.px < live->px) return 0;
        if (t.px != live->px) return take(live->left);  // traded through us
        const int64_t past = t.qty - live->ahead;
        live->ahead = std::max<int64_t>(0, -past);
        return past > 0 ? take(std::min(past, live->left)) : 0;
    }
    int64_t on_book(const OrderBook& b) {
        if (!live) return 0;
        if (buy ? b.asks.at(0).px <= live->px : b.bids.at(0).px >= live->px) return take(live->left);
        live->ahead = std::min(live->ahead, buy ? displayed_at(b.bids, live->px, true) : displayed_at(b.asks, live->px, false));
        return 0;
    }
    // Call after booking a fill: a fully filled order is gone.
    void tidy() { if (live && live->left == 0) live.reset(); }

private:
    int64_t take(int64_t n) { live->left -= n; return n; }
};

struct MakerParams {
    double distance_bps = 1;    // of each quote from the fair price
    bool lean = false;          // shift quotes against the position
    bool use_model = false;     // shift the fair price by the model's expected move
    int64_t latency_ms = 200;
    double order_value = 100, max_value = 1000;  // quote currency
    int64_t tick = 1'000'000;   // 0.01

    std::string name() const {
        char b[80];
        std::snprintf(b, sizeof b, "%.1fbps,%s,%lldms", distance_bps, use_model ? "lean+model" : lean ? "lean" : "plain", static_cast<long long>(latency_ms));
        return b;
    }
};

struct MakerStats {
    uint64_t fills = 0;
    double volume = 0, closing_volume = 0;    // resting fills; closing at the market after data loss
    double edge = 0;                          // fill price against the mid price at that moment
    double after_5s = 0, after_5s_volume = 0; // the same, against the mid price 5 seconds later
    struct Block { double pnl = 0, volume = 0; };
    std::map<int64_t, Block> blocks;          // 10 minutes

    double pnl() const { double s = 0; for (const auto& [_, b] : blocks) s += b.pnl; return s; }  // before fees
    // Profit before fees per traded value: the maker fee at which nothing is left.
    double break_even_bps() const { return volume > 0 ? 1e4 * pnl() / volume : 0; }
    double break_even_se() const {
        if (volume <= 0 || blocks.size() < 2) return 0;
        double s = 0;
        const double r = pnl() / volume, n = static_cast<double>(blocks.size());
        for (const auto& [_, b] : blocks) s += std::pow(b.pnl - r * b.volume, 2);
        return 1e4 * std::sqrt(s * n / (n - 1)) / volume;
    }
};

// Quotes one symbol with one set of parameters.
class MarketMaker {
public:
    explicit MarketMaker(MakerParams p) : p_(p) {}

    // expected_bps: the model's forecast; expires after two seconds.
    void on_forecast(int64_t now_ns, double expected_bps) { forecast_ = expected_bps; forecast_ns_ = now_ns; }

    void on_book(const OrderBook& b, int64_t now_ns, int64_t event_us) {
        if (!b.two_sided()) return;
        bid_px_ = b.bids.at(0).px;
        ask_px_ = b.asks.at(0).px;
        const double mid = to_double(bid_px_ + ask_px_) / 2;
        mark(mid, now_ns);
        for (RestingSide* s : {&bid_, &ask_}) {
            s->act(b, now_ns, event_us, true);
            fill(*s, s->live ? s->live->px : 0, s->on_book(b), now_ns);
        }
        quote(mid, now_ns);
    }
    void on_trade(const OrderBook& b, const Trade& t, int64_t now_ns, int64_t event_us) {
        if (mid_ == 0 || !b.two_sided()) return;
        for (RestingSide* s : {&bid_, &ask_}) {
            s->act(b, now_ns, event_us, false);
            fill(*s, s->live ? s->live->px : 0, s->on_trade(t), now_ns);
        }
    }
    // Orders are dropped and the position is closed at the last known prices.
    void on_lost(int64_t now_ns) {
        for (RestingSide* s : {&bid_, &ask_}) { s->live.reset(); s->action.reset(); }
        if (mid_ != 0 && position_ != 0) {
            const double q = to_double(position_), px = to_double(position_ > 0 ? bid_px_ : ask_px_);
            block(now_ns).pnl += q * (px - mid_);
            stats_.closing_volume += std::abs(q) * px;
            position_ = 0;
        }
        mid_ = 0;
        waiting_.clear();
    }

    int64_t position() const { return position_; }
    const MakerParams& params() const { return p_; }
    const MakerStats& stats() const { return stats_; }
    const RestingSide& bid() const { return bid_; }
    const RestingSide& ask() const { return ask_; }

private:
    struct Waiting { int64_t due_ns; double px, qty; };  // qty is signed

    MakerStats::Block& block(int64_t now_ns) { return stats_.blocks[now_ns / 600'000'000'000]; }

    void mark(double mid, int64_t now_ns) {
        if (mid_ != 0) block(now_ns).pnl += to_double(position_) * (mid - mid_);
        mid_ = mid;
        while (!waiting_.empty() && waiting_.front().due_ns <= now_ns) {
            const Waiting& w = waiting_.front();
            stats_.after_5s += w.qty * (mid - w.px);
            stats_.after_5s_volume += std::abs(w.qty) * w.px;
            waiting_.pop_front();
        }
    }
    void fill(RestingSide& s, int64_t px_e8, int64_t qty_e8, int64_t now_ns) {
        if (qty_e8 > 0) {
            const double px = to_double(px_e8), qty = s.buy ? to_double(qty_e8) : -to_double(qty_e8);
            position_ += s.buy ? qty_e8 : -qty_e8;
            const double gain = qty * (mid_ - px), v = std::abs(qty) * px;
            MakerStats::Block& b = block(now_ns);
            b.pnl += gain;
            b.volume += v;
            stats_.edge += gain;
            stats_.volume += v;
            ++stats_.fills;
            waiting_.push_back({now_ns + 5'000'000'000, px, qty});
        }
        s.tidy();
    }
    void quote(double mid, int64_t now_ns) {
        const double held = to_double(position_) * mid / p_.max_value;  // -1 to 1, about
        double shift = p_.use_model && now_ns - forecast_ns_ < 2'000'000'000 ? forecast_ : 0;
        if (p_.lean || p_.use_model) shift -= held * std::max(p_.distance_bps, 0.5);
        const double fair = mid * (1 + shift / 1e4), d = p_.distance_bps / 1e4;
        // Never worse than asked for by the distance, never better than one tick inside the other side.
        const auto down = [&](double x) { return static_cast<int64_t>(std::floor(x * 1e8 / static_cast<double>(p_.tick) + 1e-6)) * p_.tick; };
        const auto up = [&](double x) { return static_cast<int64_t>(std::ceil(x * 1e8 / static_cast<double>(p_.tick) - 1e-6)) * p_.tick; };
        const double room = p_.order_value / p_.max_value;
        want(bid_, held + room <= 1 + 1e-9 ? std::min(down(fair * (1 - d)), ask_px_ - p_.tick) : 0, mid, now_ns);
        want(ask_, held - room >= -1 - 1e-9 ? std::max(up(fair * (1 + d)), bid_px_ + p_.tick) : 0, mid, now_ns);
    }
    void want(RestingSide& s, int64_t px, double mid, int64_t now_ns) {
        if (s.action) return;  // one action at a time
        if (!s.live && !px) return;
        if (s.live && px) {    // small differences are not worth losing the place in the queue
            const double off = std::abs(to_double(px - s.live->px)) / mid * 1e4;
            if (off <= 0.25 * p_.distance_bps) return;
        }
        constexpr int64_t kStep = 1'000;  // 0.00001 coins
        const int64_t qty = px ? static_cast<int64_t>(p_.order_value / to_double(px) * 1e8) / kStep * kStep : 0;
        s.action = RestingSide::Action{now_ns + p_.latency_ms * 1'000'000, px, qty};
    }

    MakerParams p_;
    RestingSide bid_{true, {}, {}}, ask_{false, {}, {}};
    int64_t position_ = 0, bid_px_ = 0, ask_px_ = 0;
    double mid_ = 0, forecast_ = 0;
    int64_t forecast_ns_ = INT64_MIN / 2;
    std::deque<Waiting> waiting_;
    MakerStats stats_;
};

}  // namespace q
