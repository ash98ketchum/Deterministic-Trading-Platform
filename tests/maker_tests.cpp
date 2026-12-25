// Resting orders: queue position, latency, post-only, accounting.
#include <cstdio>
#include <random>

#include "maker.hpp"

using namespace q;

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

constexpr int64_t kMs = 1'000'000, U = 100'000'000;
static OrderBook book(std::vector<Level> b, std::vector<Level> a) { OrderBook o; o.load(b, a); return o; }
static Trade sell(int64_t px, int64_t qty, int64_t us = 10) { return {us, 1, px, qty, true}; }
static Trade buy(int64_t px, int64_t qty, int64_t us = 10) { return {us, 1, px, qty, false}; }
static bool near(double a, double b, double e = 1e-9) { return std::abs(a - b) < e; }

static void queue() {
    const auto b = book({{100, 5}, {99, 7}}, {{102, 4}});
    CHECK(displayed_at(b.bids, 99, true) == 7 && displayed_at(b.bids, 98, true) == 0 && displayed_at(b.asks, 102, false) == 4 && displayed_at(b.asks, 101, false) == 0);
    const auto rest = [&](int64_t px, bool is_buy = true) { RestingSide s{is_buy, {}, {}}; s.action = {0, px, 3}; s.act(b, 0, 10, true); return s; };
    auto s = rest(100);
    CHECK(s.live && s.live->ahead == 5);
    CHECK(s.on_trade(buy(100, 50)) == 0);           // wrong direction
    CHECK(s.on_trade(sell(101, 50)) == 0);          // better price than ours
    CHECK(s.on_trade(sell(100, 50, 9)) == 0);       // happened before we were there
    CHECK(s.on_trade(sell(100, 4)) == 0 && s.live->ahead == 1);
    CHECK(s.on_trade(sell(100, 3)) == 2 && s.live->left == 1 && s.live->ahead == 0);
    CHECK(s.on_trade(sell(100, 9)) == 1);
    s.tidy();
    CHECK(!s.live);
    auto t = rest(100);                             // traded through: all of it
    CHECK(t.on_trade(sell(99, 1)) == 3);
    auto c = rest(100);                             // cancels are behind us until less is shown
    CHECK(c.on_book(book({{100, 9}}, {{102, 4}})) == 0 && c.live->ahead == 5);
    CHECK(c.on_book(book({{100, 2}}, {{102, 4}})) == 0 && c.live->ahead == 2);
    CHECK(c.on_book(book({{99, 2}}, {{100, 4}})) == 3);  // the other side reached our price
    auto alone = rest(101);                         // a new price level: first in the queue
    CHECK(alone.live->ahead == 0 && alone.on_trade(sell(101, 1)) == 1);
    auto a = rest(102, false);
    CHECK(a.live->ahead == 4 && a.on_trade(sell(102, 9)) == 0 && a.on_trade(buy(102, 5)) == 1 && a.on_trade(buy(103, 1)) == 2);
    auto r = rest(102);                             // would trade at once
    CHECK(!r.live && r.rejected == 1);
}

static void latency() {
    const auto b = book({{100, 5}}, {{102, 4}});
    RestingSide s{true, {}, {}};
    s.action = {100, 101, 3};
    s.act(b, 99, 0, true);
    CHECK(!s.live && s.action);
    s.act(b, 100, 0, false);
    CHECK(!s.live && s.action);                     // a trade says nothing about the current book: wait
    s.act(b, 100, 0, true);
    CHECK(s.live && !s.action);
    s.action = {200, 0, 0};                         // a cancel on its way does not protect us
    s.act(b, 150, 0, false);
    CHECK(s.on_trade(sell(101, 1)) == 1);
    s.act(b, 200, 0, false);
    CHECK(!s.live && s.on_trade(sell(101, 9)) == 0);
}

static void quoting() {
    MakerParams p;
    p.distance_bps = 100; p.latency_ms = 100; p.tick = U / 100;
    const auto b = book({{100 * U, 50 * U}}, {{100 * U + p.tick * 2, 50 * U}});  // mid 100.01
    MarketMaker m(p);
    m.on_book(b, 0, 0);
    CHECK(!m.bid().live && m.bid().action);
    m.on_book(b, 100 * kMs, 100'000);
    CHECK(m.bid().live && m.bid().live->px == 99 * U && m.ask().live->px == 101 * U + 2 * p.tick);  // rounded away from us
    m.on_trade(b, sell(98 * U, U, 200'000), 150 * kMs, 200'000);
    CHECK(m.stats().fills == 1 && m.position() > U && !m.bid().live);
    const double q = to_double(m.position());
    CHECK(near(m.stats().pnl(), q * 1.01) && near(m.stats().volume, q * 99) && near(m.stats().edge, q * 1.01));
    const auto low = book({{98 * U, U}}, {{98 * U + p.tick * 2, U}});  // the price falls by 2
    m.on_book(low, 200 * kMs, 250'000);
    CHECK(near(m.stats().pnl(), q * (98.01 - 99)));
    m.on_book(low, 5'200 * kMs, 5'000'000);
    CHECK(near(m.stats().after_5s, q * (98.01 - 99)));
    m.on_lost(5'300 * kMs);                         // closed at the bid
    CHECK(m.position() == 0 && !m.ask().live && near(m.stats().pnl(), q * (98 - 99)) && near(m.stats().closing_volume, q * 98));
    m.on_book(b, 9'000 * kMs, 9'000'000);           // nothing is carried across the hole
    CHECK(near(m.stats().pnl(), q * (98 - 99)));

    // The model moves both quotes; an old forecast does not.
    p.use_model = true;
    MarketMaker f(p);
    f.on_forecast(0, 50);
    f.on_book(b, 0, 0);
    CHECK(f.bid().action->px > 99 * U + 40 * p.tick && f.ask().action->px > 101 * U + 40 * p.tick);
    MarketMaker g(p);
    g.on_forecast(0, 50);
    g.on_book(b, 2'000 * kMs, 0);
    CHECK(g.bid().action->px == 99 * U);
}

// Random market: limits hold, the parts of the profit add up, and equal input gives equal output.
static void random_market() {
    for (int kind = 0; kind < 3; ++kind)
        for (uint32_t seed = 1; seed <= 4; ++seed) {
            MakerParams p;
            p.distance_bps = seed % 2 ? 0 : 0.2; p.lean = kind > 0; p.use_model = kind > 1; p.latency_ms = 50 * seed;
            MarketMaker a(p), b(p);
            std::mt19937 rng(seed);
            const auto below = [&](int64_t n) { return 1 + static_cast<int64_t>(rng()) % n; };
            int64_t mid = 50'000 * 100, t = 0;
            double worst = 0;
            bool ok = true;
            OrderBook o;
            for (int i = 0; i < 20'000; ++i) {
                t += (rng() % 60) * kMs;
                if (rng() % 3 == 0 || i == 0) {
                    mid += static_cast<int64_t>(rng() % 401) - 200;
                    std::vector<Level> bids, asks;
                    for (int k = 0; k < 40; ++k) { bids.push_back({(mid - k) * p.tick, below(1'000'000)}); asks.push_back({(mid + 1 + k) * p.tick, below(1'000'000)}); }
                    o.load(bids, asks);
                    const double forecast = static_cast<double>(rng() % 5) - 2;
                    if (rng() % 10 == 0) for (auto* m : {&a, &b}) m->on_forecast(t, forecast);
                    for (auto* m : {&a, &b}) m->on_book(o, t, t / 1000);
                } else {
                    const bool s = rng() % 2;
                    const Trade x{t / 1000, i, (mid + (s ? 0 : 1) + static_cast<int64_t>(rng() % 61) - 30) * p.tick, below(3'000'000), s};
                    for (auto* m : {&a, &b}) m->on_trade(o, x, t, t / 1000);
                }
                const double now = to_double(a.position());
                worst = std::max(worst, std::abs(now) * static_cast<double>(mid) / 100);
                ok &= a.position() == b.position();
            }
            const double before = a.stats().pnl();
            a.on_lost(t); b.on_lost(t);
            CHECK(ok && a.stats().fills > 100 && a.stats().fills == b.stats().fills && a.stats().pnl() == b.stats().pnl());
            CHECK(worst < 1.25 * p.max_value);      // the limit, plus fills that arrive before a cancel
            CHECK(a.position() == 0 && a.stats().pnl() <= before + 1e-9);
            double v = 0;
            for (const auto& [_, k] : a.stats().blocks) v += k.volume;
            CHECK(near(v, a.stats().volume, 1e-6 * v));
        }
}

int main() {
    queue(); latency(); quoting(); random_market();
    std::printf("%d maker checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
