#include <cstdio>
#include <random>

#include "bars.hpp"
#include "boost.hpp"
#include "stats.hpp"
#include "ticks.hpp"

using namespace q;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static void regression() {
    std::mt19937 rng(1);
    std::normal_distribution<double> g;
    std::vector<double> X, y;
    for (int i = 0; i < 20000; ++i) {
        const double a = g(rng), b = 0.5 * a + g(rng), c = 3 + 2 * g(rng);
        X.insert(X.end(), {a, b, c});
        y.push_back(1 + 2 * a - 3 * b + 0.5 * c + g(rng));
    }
    const auto m = fit_ridge(X, y, 3, 1e-9);
    CHECK(std::abs(m.w[0] / m.sd[0] - 2) < 0.05 && std::abs(m.w[1] / m.sd[1] + 3) < 0.05 && std::abs(m.w[2] / m.sd[2] - 0.5) < 0.05);
    const double x[3] = {1, 1, 1};
    CHECK(std::abs(m.predict(x) - 0.5) < 0.1);
}

static void block_errors() {
    BlockMean b;  // blocks with means 0 and 1: two observations, not 200
    for (int i = 0; i < 100; ++i) { b.add(0, 0); b.add(1, 1); }
    CHECK(b.mean() == 0.5 && std::abs(b.se() - 0.5) < 1e-9 && b.count() == 200);
}

// strength 0: random walk. Otherwise the next minute follows aggressive buying.
static Bars market(uint32_t seed, size_t n, double strength) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> g;
    std::uniform_real_distribution<double> u(0.1, 0.9);
    Bars b;
    double p = 100, share = 0.5;
    for (size_t i = 0; i < n; ++i) {
        const double o = p;
        p *= std::exp(5e-4 * (g(rng) + strength * (share - 0.5)));
        share = u(rng);
        const double v = 1 + std::abs(g(rng));
        b.add(static_cast<int64_t>(i) * 60'000, o, p, v, v * share);
    }
    return b;
}

static Quality study(double strength, uint32_t seed) {
    const Bars a = market(seed, 60'000, strength), o = market(seed + 100, 60'000, 0);
    const BarFeatures f(a, o);
    std::vector<double> X, y;
    for (size_t t = kWarmup; t < 40'000; ++t) { const auto x = f.at(t); X.insert(X.end(), x.begin(), x.end()); y.push_back(forward_return(a, t, 1) / f.sigma(t)); }
    const auto m = fit_ridge(X, y, kBarFeatures, 0.01);
    std::vector<Observation> v;
    for (size_t t = 40'010; t + 3 < a.size(); ++t) { const auto x = f.at(t); v.push_back({static_cast<int64_t>(t / 1440), m.predict(x.data()), forward_return(a, t, 1) * 1e4}); }
    return measure(v);
}

static void drift_is_not_skill() {
    std::vector<Observation> v;  // rises 60% of the time, and we always say "up"
    for (int i = 0; i < 1000; ++i) v.push_back({i / 10, 1.0 + i * 1e-6, i % 5 < 3 ? 1.0 : -1.0});
    const Quality q = measure(v);
    CHECK(std::abs(q.hit_all.mean() - 0.6) < 1e-9 && q.edge.mean() == 0);
}

static void finds_signal_but_not_noise() {
    const Quality s = study(1.0, 5);
    CHECK(s.correlation > 0.15 && s.hit_all.mean() > 0.54);
    int alarms = 0;
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        const Quality n = study(0, seed);
        alarms += std::abs(n.hit_all.mean() - 0.5) > 3 * n.hit_all.se();
        CHECK(std::abs(n.correlation) < 0.03);
    }
    CHECK(alarms <= 1);
}

static void bars_do_not_see_the_future() {
    const Bars full = market(9, 4000, 0), other = market(10, 4000, 0);
    const BarFeatures f(full, other);
    bool same = true;
    for (size_t t : {1441u, 2000u, 3000u}) {
        Bars a, b;
        for (size_t i = 0; i <= t; ++i) {
            a.add(full.open_ms[i], full.open[i], full.close[i], full.volume[i], full.buy[i]);
            b.add(other.open_ms[i], other.open[i], other.close[i], other.volume[i], other.buy[i]);
        }
        same &= BarFeatures(a, b).at(t) == f.at(t);
    }
    CHECK(same);
}

static void trading_rule() {
    Bars b;
    for (int i = 0; i < 10; ++i) b.add(i * 60'000, 100 + i, 100, 1, 1);
    // Signal at bar 1: buy at open 2 (102), sell 3 minutes later at open 5 (105).
    const auto r = trade_bars(b, 0, 10, 3, 20, 20, [](size_t t) { return t == 1 || t == 3 ? 21.0 : 0.0; });
    CHECK(r.n == 1 && std::abs(r.gross_bps - 3.0 / 102 * 1e4) < 1e-6 && std::abs(r.gross_bps - r.net_bps - 20) < 1e-6 && r.wins == 1);
}

static void tick_targets() {
    TickSampler s;
    s.on_start({"A"});
    std::vector<Order> none;
    const auto book = [](double mid) {
        OrderBook b;
        const int64_t m = static_cast<int64_t>(std::llround(mid * 1e8));
        b.bids.set(m - 1'000'000, 3 * kScale);
        b.asks.set(m + 1'000'000, 1 * kScale);
        return b;
    };
    // Mid is 100 + seconds / 10, one book every 100 ms, for 200 s; hole at 150 s.
    for (int i = 0; i <= 2000; ++i) {
        const int64_t t = i * 100'000'000LL;
        Context c(t, none);
        if (i == 1500) s.on_book_lost(c, 0);
        s.on_book(c, 0, book(100 + i / 100.0));
    }
    const auto& v = s.samples[0];
    // Samples need 60 s before and 60.2 s after without a hole: 60 s to 89 s.
    CHECK(v.size() == 30 && v.front().t_ns == 60'000'000'000 && v.back().t_ns == 89'000'000'000);
    CHECK(std::abs(v[0].entry - 106.02) < 1e-9);                       // price at 60.2 s
    CHECK(std::abs(v[0].move[0] - (106.12 / 106.02 - 1) * 1e4) < 1e-6);  // 1 s later
    CHECK(std::abs(v[0].move[4] - (112.02 / 106.02 - 1) * 1e4) < 1e-6);  // 60 s later
    CHECK(std::abs(v[0].x[0] - 0.5) < 1e-12);                          // (3 - 1) / 4
    CHECK(std::abs(v[0].x[5] - (106.0 / 105.9 - 1) * 1e4) < 1e-6);     // return over the last second
}

// Trees find a combination that a straight line cannot, and nothing in noise.
static void boosted_trees() {
    std::mt19937 rng(5);
    const auto unit = [&] { return static_cast<double>(rng()) / 4294967296.0 - 0.5; };
    std::vector<double> X, y, noise;
    for (int i = 0; i < 6000; ++i) {
        const double a = unit(), b = unit(), c = unit();
        X.insert(X.end(), {a, b, c});
        y.push_back((a > 0) == (b > 0) ? 1 : -1);
        noise.push_back(unit());
    }
    const auto corr = [&](const auto& m, const std::vector<double>& t) {
        std::vector<Observation> o;
        for (size_t i = 3000; i < 6000; ++i) o.push_back({static_cast<int64_t>(i / 100), m.predict(&X[i * 3]), t[i]});
        return measure(o).correlation;
    };
    const std::vector<double> X1(X.begin(), X.begin() + 9000), y1(y.begin(), y.begin() + 3000), n1(noise.begin(), noise.begin() + 3000);
    BoostedTrees m, again, none;
    m.fit(X1, y1, 3); again.fit(X1, y1, 3); none.fit(X1, n1, 3);
    CHECK(corr(m, y) > 0.9);
    CHECK(std::abs(corr(fit_ridge(X1, y1, 3, 0.01), y)) < 0.1);
    CHECK(std::abs(corr(none, noise)) < 0.08);
    bool same = true;
    for (size_t i = 0; i < 6000; ++i) same &= m.predict(&X[i * 3]) == again.predict(&X[i * 3]);
    CHECK(same);
    // One tree at full rate gives exactly the average of each side.
    std::vector<double> x, step;
    for (int i = 0; i < 1000; ++i) { x.push_back(i % 2); step.push_back(i % 2 ? 7 : 3); }
    BoostedTrees one;
    one.fit(x, step, 1, {1, 1, 10, 1.0});
    const double lo = 0, hi = 1;
    CHECK(std::abs(one.predict(&lo) - 3) < 1e-9 && std::abs(one.predict(&hi) - 7) < 1e-9);
}

int main() {
    boosted_trees();
    regression(); block_errors(); drift_is_not_skill(); finds_signal_but_not_noise(); bars_do_not_see_the_future(); trading_rule(); tick_targets();
    std::printf("%d research checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
