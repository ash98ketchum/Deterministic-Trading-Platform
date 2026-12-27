// Slow trend rule on BTC and ETH, long or cash: rules, candle account, statistics.
// Implements research/03_specification.md; section numbers below refer to it.
// Pure: no clock, no files, no global state. The same functions serve the
// backtest, the controls and the forward test. Money is in USDT, scaled 1e8.
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "fixed.hpp"

namespace q::trend {

inline constexpr int64_t kHour = 3'600'000, kDay = 24 * kHour, kPpm = 1'000'000;
inline constexpr size_t kCoins = 2;  // BTC first: also the order of simultaneous fills
inline constexpr std::array<const char*, kCoins> kSymbols{"BTCUSDT", "ETHUSDT"};
inline constexpr std::array<int64_t, kCoins> kStep{1'000, 10'000};
inline constexpr int64_t kMinOrder = 10 * kScale, kMaxWeight = 500'000;
template <class T> using PerCoin = std::array<T, kCoins>;

// Days are counted from 1970-01-01.
constexpr int64_t day_of(int y, unsigned m, unsigned d) {
    return std::chrono::sys_days(std::chrono::year(y) / static_cast<int>(m) / static_cast<int>(d)).time_since_epoch().count();
}
inline std::chrono::year_month_day civil(int64_t day) { return std::chrono::sys_days(std::chrono::days(day)); }
inline std::string date(int64_t day) {
    const auto c = civil(day);
    char b[32];
    std::snprintf(b, sizeof b, "%04d-%02u-%02u", static_cast<int>(c.year()), static_cast<unsigned>(c.month()), static_cast<unsigned>(c.day()));
    return b;
}
inline constexpr int64_t kFirstDay = day_of(2017, 8, 18), kFirstEvaluated = day_of(2018, 9, 1);
inline constexpr int64_t kSeal = day_of(2026, 10, 23);  // sealed from here to the day before F0
inline constexpr int64_t kNever = day_of(9999, 1, 1);

// a * b / c for non-negative numbers, rounded down or up.
inline int64_t mul_div(int64_t a, int64_t b, int64_t c, bool up = false) {
    if (a < 0 || b < 0 || c <= 0) throw std::runtime_error("trend: negative number in a product");
    const __int128 v = (static_cast<__int128>(a) * b + (up ? c - 1 : 0)) / c;
    if (v > INT64_MAX) throw std::runtime_error("trend: overflow");
    return static_cast<int64_t>(v);
}

// ---------------------------------------------------------------- candles (1.3, 4)

struct Candle {
    int64_t t = 0, open = 0, high = 0, low = 0, close = 0, volume = 0;
    bool operator==(const Candle&) const = default;
    // Finished candles only: unfinished ones are never stored.
    bool valid() const { return volume > 0 && open > 0 && close > 0 && t % kHour == 0; }
};
using Candles = std::vector<Candle>;  // sorted by open time
using Market = PerCoin<Candles>;

inline void sort_candles(Candles& c) {
    std::sort(c.begin(), c.end(), [](const Candle& a, const Candle& b) { return a.t < b.t; });
    for (size_t i = 1; i < c.size(); ++i)
        if (c[i].t == c[i - 1].t) throw std::runtime_error("two candles with open time " + std::to_string(c[i].t));
}

// Open times of valid candles that moved more than 2x or below half of the previous valid close.
inline std::vector<int64_t> jumps(const Candles& c) {
    std::vector<int64_t> r;
    int64_t last = 0;
    for (const Candle& k : c) {
        if (!k.valid()) continue;
        const auto far = [&](int64_t px) { const __int128 a = px, b = last; return last > 0 && (a > 2 * b || 2 * a < b); };
        if (far(k.open) || far(k.close)) r.push_back(k.t);
        last = k.close;
    }
    return r;
}

struct Gaps { int64_t gaps = 0, hours = 0, longest = 0, zero_volume = 0; };
inline Gaps count_gaps(const Candles& c) {
    Gaps g;
    for (size_t i = 0; i < c.size(); ++i) {
        g.zero_volume += c[i].volume == 0;
        const int64_t h = i ? (c[i].t - c[i - 1].t) / kHour - 1 : 0;
        if (h > 0) { ++g.gaps; g.hours += h; g.longest = std::max(g.longest, h); }
    }
    return g;
}

// First valid candle with open time in [from, to], or null.
inline const Candle* first_valid(const Candles& c, int64_t from, int64_t to) {
    auto i = std::lower_bound(c.begin(), c.end(), from, [](const Candle& k, int64_t t) { return k.t < t; });
    for (; i != c.end() && i->t <= to; ++i) if (i->valid()) return &*i;
    return nullptr;
}

struct Closes {
    int64_t first = 0;
    PerCoin<std::vector<int64_t>> c, no_data;  // closes by day; days without a valid candle
    int64_t last() const { return first + static_cast<int64_t>(c[0].size()) - 1; }
    PerCoin<int64_t> at(int64_t day) const { return {c[0].at(static_cast<size_t>(day - first)), c[1].at(static_cast<size_t>(day - first))}; }
};

inline Closes daily_closes(const Market& m, int64_t first, int64_t last, int64_t shift_hours = 0) {
    Closes r;
    r.first = first;
    for (size_t k = 0; k < kCoins; ++k) {
        const auto& v = m[k];
        size_t i = 0;
        for (int64_t d = first; d <= last; ++d) {
            const int64_t from = d * kDay + shift_hours * kHour;
            int64_t close = 0;
            while (i < v.size() && v[i].t < from) ++i;
            for (; i < v.size() && v[i].t < from + kDay; ++i) if (v[i].valid()) close = v[i].close;
            if (!close) {
                if (r.c[k].empty()) throw std::runtime_error(std::string(kSymbols[k]) + ": no valid candle on the first day");
                close = r.c[k].back();
                r.no_data[k].push_back(d);
            }
            r.c[k].push_back(close);
        }
    }
    return r;
}

// ---------------------------------------------------------------- signal (2, 8)

struct Params {
    std::vector<int> lookbacks{5, 10, 20, 30, 60, 90, 150, 250, 360};
    int64_t target_ppm = 250'000, window = 90;
    int64_t band = 20;        // percent of the target weight; -1: no band, trade every day
    int64_t fee = 1'000, slip = 100;
    int64_t late_slip = 0;    // extra when the fill is not at the first allowed hour
    int64_t first_hour = 1;   // of the fill; 25 means 01:00 on the next day
    int64_t shift_hours = 0;  // start of the day
    PerCoin<bool> use{true, true};
    int64_t cash = 10'000 * kScale;

    std::string spec() const {
        std::string s = "lookbacks=";
        for (size_t i = 0; i < lookbacks.size(); ++i) s += (i ? "/" : "") + std::to_string(lookbacks[i]);
        const auto add = [&](const char* k, int64_t v) { s += std::string(",") + k + '=' + std::to_string(v); };
        add("target_ppm", target_ppm); add("window", window); add("band_percent", band); add("fee_ppm", fee); add("slip_ppm", slip);
        add("late_slip_ppm", late_slip); add("first_hour", first_hour); add("shift_hours", shift_hours);
        add("btc", use[0]); add("eth", use[1]); add("cash", cash / kScale); add("min_order", kMinOrder / kScale);
        add("max_weight_ppm", kMaxWeight); add("btc_step", kStep[0]); add("eth_step", kStep[1]);
        return s;
    }
};

// One trend model. c holds the closes up to and including today.
struct Model {
    int64_t n;
    int64_t stop2 = 0;
    bool hold = false;
    void step(const int64_t* c, int64_t count) {
        if (count < n) return;
        const auto [lo, hi] = std::minmax_element(c + count - n, c + count);
        const int64_t now = c[count - 1], mid2 = *hi + *lo;
        if (now == *hi) { stop2 = hold ? std::max(stop2, mid2) : mid2; hold = true; }
        else if (hold && 2 * now <= stop2) hold = false;  // the stop as built up to yesterday
        else if (hold) stop2 = std::max(stop2, mid2);
    }
};

inline double sigma_of(const std::vector<double>& r) {
    const double n = static_cast<double>(r.size());
    double sum = 0.0, ss = 0.0;
    for (double x : r) sum += x;
    const double m = sum / n;
    for (double x : r) ss += (x - m) * (x - m);
    return std::sqrt(ss / (n - 1) * 365);
}
inline int64_t scale_of(double sigma, int64_t target_ppm = 250'000) {
    const double target = static_cast<double>(target_ppm) / 1e6;
    return sigma <= target ? kPpm : static_cast<int64_t>(target / sigma * 1e6);
}
inline int64_t weight_of(int64_t scale, int votes, int64_t models = 9) {
    return mul_div(kMaxWeight * scale, votes, models * kPpm);
}

struct Signal { bool ready = false; int votes = 0; int64_t scale = 0; bool above200 = false; };

inline std::vector<Signal> signals(const std::vector<int64_t>& c, const Params& p) {
    std::vector<Signal> out(c.size());
    std::vector<Model> models;
    for (int n : p.lookbacks) models.push_back({n});
    const int64_t longest = std::max<int64_t>({*std::max_element(p.lookbacks.begin(), p.lookbacks.end()), p.window + 1, 200});
    std::vector<double> r;
    for (int64_t t = 0; t < static_cast<int64_t>(c.size()); ++t) {
        Signal& s = out[static_cast<size_t>(t)];
        for (Model& m : models) { m.step(c.data(), t + 1); s.votes += m.hold; }
        s.ready = t + 1 >= longest;
        if (!s.ready) continue;
        r.clear();
        for (int64_t u = t - p.window + 1; u <= t; ++u) r.push_back(static_cast<double>(c[static_cast<size_t>(u)]) / static_cast<double>(c[static_cast<size_t>(u - 1)]) - 1);
        s.scale = scale_of(sigma_of(r), p.target_ppm);
        __int128 sum = 0;
        for (int64_t u = t - 199; u <= t; ++u) sum += c[static_cast<size_t>(u)];
        s.above200 = static_cast<__int128>(200) * c[static_cast<size_t>(t)] > sum;
    }
    return out;
}

// ---------------------------------------------------------------- account (2.4, 3, 9.3)

struct Account { int64_t cash = 0; PerCoin<int64_t> qty{}; };

struct Target {
    PerCoin<int64_t> w{};
    PerCoin<int> votes{};  // a change trades at once, whatever the band says
    PerCoin<int64_t> scale{};
};

// Band: section 2.4. Exact: M, every day, no band, minimum or step. Once: a single purchase.
enum class Style : uint8_t { Band, Exact, Once };

struct Decision { PerCoin<int64_t> order{}, current{}; };  // order: signed quantity, 0 = none

inline Decision decide(const Account& a, const PerCoin<int64_t>& close, const Target& t, const PerCoin<int>& done, const Params& p, Style style = Style::Band) {
    Decision r;
    PerCoin<int64_t> v;
    int64_t total = a.cash;
    for (size_t k = 0; k < kCoins; ++k) total += v[k] = mul_div(a.qty[k], close[k], kScale);
    for (size_t k = 0; k < kCoins; ++k) {
        const int64_t w = t.w[k], cur = r.current[k] = mul_div(v[k], kPpm, total), step = style == Style::Exact ? 1 : kStep[k];
        const int64_t full = mul_div(mul_div(total, w, kPpm), kScale, close[k]) / step * step - a.qty[k];
        int64_t& q = r.order[k];
        if (w == 0) q = -a.qty[k];
        else if (style == Style::Exact || t.votes[k] != done[k]) q = full;
        else if (style == Style::Band && 100 * std::abs(w - cur) > p.band * w) q = full;
        if (style != Style::Exact && mul_div(std::abs(q), close[k], kScale) < kMinOrder) q = 0;
    }
    return r;
}

struct Fill {
    int64_t day, t;
    size_t coin;
    int64_t qty, open, px, value, fee, slippage;  // qty is signed; slippage is rounded down
    double share;                                 // of the candle's volume * open
};

inline int64_t fee_of(int64_t value, const Params& p) { return mul_div(value, p.fee, kPpm, true); }
inline int64_t sell_price(int64_t px, int64_t slip) { return mul_div(px, kPpm - slip, kPpm); }

// Fills a signed order at the open of `at`, or returns false when there is too little cash.
inline bool fill(Account& a, size_t coin, int64_t qty, const Candle& at, int64_t slip, const Params& p, Fill& f, bool exact = false) {
    const int64_t step = exact ? 1 : kStep[coin];
    const bool buy = qty > 0;
    int64_t n = std::abs(qty);
    const int64_t px = buy ? mul_div(at.open, kPpm + slip, kPpm, true) : sell_price(at.open, slip);
    const auto cost = [&](int64_t x) { const int64_t v = mul_div(px, x, kScale, true); return v + fee_of(v, p); };
    if (buy && cost(n) > a.cash) {
        int64_t lo = 0, hi = (n + step - 1) / step;  // lo steps are affordable, hi steps are not
        while (hi - lo > 1) { const int64_t mid = lo + (hi - lo) / 2; (cost(mid * step) <= a.cash ? lo : hi) = mid; }
        n = lo * step;
        if (n == 0 || (!exact && mul_div(px, n, kScale, true) < kMinOrder)) return false;
    }
    const int64_t v = mul_div(px, n, kScale, buy), fee = fee_of(v, p);
    a.cash += buy ? -v - fee : v - fee;
    a.qty[coin] += buy ? n : -n;
    if (a.cash < 0 || a.qty[coin] < 0) throw std::runtime_error("trend: cash or quantity below zero");
    f = {0, at.t, coin, buy ? n : -n, at.open, px, v, fee, mul_div(std::abs(px - at.open), n, kScale),
         static_cast<double>(v) / (static_cast<double>(at.volume) / static_cast<double>(kScale) * static_cast<double>(at.open))};
    return true;
}

using Targets = std::function<Target(int64_t signal_day)>;

struct Span {
    int64_t first, last;
    int64_t f0 = kNever;         // the forward test starts here; sealed before it
    int64_t decide_to = kNever;  // forward test: the last day that may be decided so far
    Style style = Style::Band;
    bool drawdown_stop = false;
    PerCoin<int64_t> max_weight{kMaxWeight, kMaxWeight};
};

struct DayValue { int64_t day, equity; PerCoin<int64_t> weight; };  // on the last day: equity after, weight before the final sale

struct Run {
    Account account;
    std::vector<DayValue> days;
    std::vector<Fill> fills;
    int64_t start = 0, stopped = 0;           // stopped: day of the drawdown stop, 0 = never
    int64_t last_decision = 0, cancelled = 0;
    int64_t sale_value = 0, sale_cost = 0;    // of the final sale
    std::string journal;

    int64_t final_equity() const { return days.empty() ? start : days.back().equity; }
    std::vector<int64_t> equity() const { std::vector<int64_t> v; for (const auto& d : days) v.push_back(d.equity); return v; }
    PerCoin<int64_t> average_weight() const {
        PerCoin<int64_t> w{};
        for (const auto& d : days) for (size_t k = 0; k < kCoins; ++k) w[k] += d.weight[k];
        if (!days.empty()) for (auto& x : w) x /= static_cast<int64_t>(days.size());
        return w;
    }
};

inline void check_seal(const Span& s, const Params& p) {
    const int64_t shift = p.shift_hours * kHour;
    if (s.first > s.last) throw std::runtime_error("trend: empty period");
    if (s.first * kDay + shift < s.f0 * kDay && (s.last + 1) * kDay + shift > kSeal * kDay)
        throw std::runtime_error("trend: the period contains sealed days (" + date(kSeal) + " up to the day before the forward test)");
}

inline Run simulate(const Market& m, const Closes& c, const Params& p, const Span& s, const Targets& targets) {
    check_seal(s, p);
    Run r;
    r.start = r.account.cash = p.cash;
    int64_t peak = p.cash;
    Account& a = r.account;
    PerCoin<int> done{};         // votes at the last decision that was carried out
    PerCoin<int64_t> waiting{};  // decided yesterday, filled today: only when first_hour is a day later
    const bool next_day = p.first_hour >= 24;
    const auto put = [&](const char* kind, int64_t d, std::initializer_list<std::string> v) {
        r.journal += std::string(kind) + ',' + date(d);
        for (const auto& x : v) r.journal += ',' + x;
        r.journal += '\n';
    };
    const auto str = [](int64_t v) { return std::to_string(v); };

    for (int64_t d = s.first; d <= s.last && d <= s.decide_to; ++d) {
        const int64_t signal_day = d - 1;  // the last complete day
        Target t = targets(signal_day);
        if (r.stopped) t.w = {};
        for (size_t k = 0; k < kCoins; ++k) if (t.w[k] < 0 || t.w[k] > s.max_weight[k]) throw std::runtime_error("trend: target weight outside the limit");
        if (t.w[0] + t.w[1] > kPpm) throw std::runtime_error("trend: target weights above 100%");
        const auto close = c.at(signal_day);
        Account seen = a;  // as if yesterday's waiting orders had filled at the close, without costs
        for (size_t k = 0; k < kCoins; ++k) if (waiting[k]) {
            waiting[k] = std::max(waiting[k], -a.qty[k]);  // binds only when an earlier waiting buy failed
            seen.qty[k] += waiting[k];
            seen.cash -= waiting[k] > 0 ? mul_div(waiting[k], close[k], kScale, true) : -mul_div(-waiting[k], close[k], kScale);
        }
        const Decision x = decide(seen, close, t, done, p, s.style);
        r.last_decision = d;
        for (size_t k = 0; k < kCoins; ++k)
            put("decision", d, {kSymbols[k], str(close[k]), str(t.votes[k]), str(done[k]), str(t.scale[k]), str(t.w[k]), str(x.current[k]), str(x.order[k])});
        if (d == s.decide_to) return r;  // the day is not complete yet: fills and value follow later
        for (size_t k = 0; k < kCoins; ++k) if (!x.order[k] || next_day) done[k] = t.votes[k];
        const PerCoin<int64_t> due = next_day ? waiting : x.order;
        waiting = next_day ? x.order : PerCoin<int64_t>{};

        struct Due { size_t coin; int64_t qty; const Candle* at; };
        std::vector<Due> now;
        const int64_t start = d * kDay + p.shift_hours * kHour, from = start + p.first_hour % 24 * kHour;
        for (size_t k = 0; k < kCoins; ++k) if (due[k]) now.push_back({k, due[k], first_valid(m[k], from, start + 23 * kHour)});
        std::stable_sort(now.begin(), now.end(), [](const Due& l, const Due& o) {
            const auto key = [](const Due& v) { return std::pair(v.at ? v.at->t : INT64_MAX, v.qty > 0); };
            return key(l) < key(o);
        });
        for (const Due& o : now) {
            Fill f{};
            const char* why = !o.at ? "no_candle" : nullptr;
            if (!why && !fill(a, o.coin, o.qty, *o.at, p.slip + (o.at->t > from ? p.late_slip : 0), p, f, s.style == Style::Exact)) why = "no_cash";
            if (why) { ++r.cancelled; if (next_day) done[o.coin] = -1; put("cancel", d, {kSymbols[o.coin], str(o.qty), why}); continue; }
            if (!next_day) done[o.coin] = t.votes[o.coin];
            f.day = d;
            r.fills.push_back(f);
            put("fill", d, {kSymbols[o.coin], str(f.t), str(f.qty), str(f.px), str(f.value), str(f.fee), str(a.cash)});
        }
        const auto end = c.at(d);
        int64_t e = a.cash;
        PerCoin<int64_t> v;
        for (size_t k = 0; k < kCoins; ++k) e += v[k] = mul_div(a.qty[k], end[k], kScale);
        DayValue y{d, e, {}};
        for (size_t k = 0; k < kCoins; ++k) y.weight[k] = mul_div(v[k], kPpm, e);
        r.days.push_back(y);
        put("value", d, {str(a.cash), str(a.qty[0]), str(a.qty[1]), str(e)});
        peak = std::max(peak, e);
        if (s.drawdown_stop && !r.stopped && e <= peak - e) { r.stopped = d; put("drawdown_stop", d, {str(peak)}); }
        if (d == s.last) {
            int64_t cash = a.cash;
            for (size_t k = 0; k < kCoins; ++k) {
                const int64_t px = sell_price(end[k], p.slip), g = mul_div(px, a.qty[k], kScale), fee = fee_of(g, p);
                cash += g - fee;
                r.sale_value += g;
                r.sale_cost += fee + mul_div(end[k] - px, a.qty[k], kScale);
            }
            r.days.back().equity = cash;
        }
    }
    return r;
}

// ---------------------------------------------------------------- portfolios (5)

enum class Rule : uint8_t { S, M, V, H, B, A200, Cash };
inline constexpr std::array<const char*, 7> kRuleNames{"S trend rule", "M constant mix", "V vol. scaling", "H buy and hold", "B Bitcoin only", "A200 average", "Cash"};

struct Prepared {  // everything that depends on closes but not on the account
    Closes closes;
    PerCoin<std::vector<Signal>> sig;
    Prepared(const Market& m, int64_t first, int64_t last, const Params& p) : closes(daily_closes(m, first, last, p.shift_hours)) {
        for (size_t k = 0; k < kCoins; ++k) sig[k] = signals(closes.c[k], p);
    }
};

inline Run run_rule(Rule rule, const Market& m, const Prepared& x, const Params& p, Span s, const PerCoin<int64_t>& mix = {}) {
    s.drawdown_stop = rule == Rule::S;
    s.style = rule == Rule::M ? Style::Exact : rule == Rule::H || rule == Rule::B ? Style::Once : Style::Band;
    if (rule == Rule::B) s.max_weight = {kPpm, 0};
    if (rule == Rule::M) s.max_weight = {kPpm, kPpm};  // S may have grown above 50% of the account (5)
    const int64_t models = static_cast<int64_t>(p.lookbacks.size());
    return simulate(m, x.closes, p, s, [&](int64_t day) {
        Target t;
        if (rule == Rule::M) t.w = mix;
        if (rule == Rule::H) { t.votes = {1, 1}; t.w = {kMaxWeight, kMaxWeight}; }
        if (rule == Rule::B) { t.votes = {1, 0}; t.w = {kPpm, 0}; }
        if (rule == Rule::S || rule == Rule::V || rule == Rule::A200)
            for (size_t k = 0; k < kCoins; ++k) {
                const Signal& g = x.sig[k].at(static_cast<size_t>(day - x.closes.first));
                if (!g.ready) throw std::runtime_error("trend: not enough history on " + date(day));
                if (!p.use[k]) continue;
                t.scale[k] = g.scale;
                t.votes[k] = rule == Rule::S ? g.votes : rule == Rule::V ? 1 : g.above200;
                t.w[k] = rule == Rule::S ? weight_of(g.scale, g.votes, models) : rule == Rule::V ? mul_div(kMaxWeight, g.scale, kPpm) : g.above200 ? kMaxWeight : 0;
            }
        return t;
    });
}

// M must really have had the exposure of S: within 1% of it, or 500 ppm (section 5).
inline bool comparable(const PerCoin<int64_t>& s, const PerCoin<int64_t>& m) {
    for (size_t k = 0; k < kCoins; ++k) if (std::abs(m[k] - s[k]) > std::max<int64_t>(s[k] / 100, 500)) return false;
    return true;
}

// ---------------------------------------------------------------- statistics (7)

inline double sharpe(const std::vector<double>& r) {
    if (r.size() < 2) return 0;
    const double n = static_cast<double>(r.size());
    double sum = 0.0, ss = 0.0;
    for (double x : r) sum += x;
    const double m = sum / n;
    for (double x : r) ss += (x - m) * (x - m);
    const double sd = std::sqrt(ss / (n - 1));
    return sd > 0 ? m / sd * std::sqrt(365.0) : 0;
}
inline std::vector<double> returns(int64_t start, const std::vector<int64_t>& e) {
    std::vector<double> r;
    for (int64_t v : e) { r.push_back(static_cast<double>(v) / static_cast<double>(start) - 1); start = v; }
    return r;
}
// x^y for x >= 0, y >= 0 with only * and sqrt, so that it is the same on every computer.
inline double power(double x, double y) {
    double r = 1, whole = std::floor(y), part = y - whole;
    for (; whole > 0; --whole) r *= x;
    for (int i = 0; i < 50 && part > 0; ++i) { x = std::sqrt(x); part *= 2; if (part >= 1) { r *= x; part -= 1; } }
    return r;
}

struct Metrics {
    int64_t days = 0, longest_drawdown = 0;
    double net = 0, yearly = 0, volatility = 0, sharpe = 0, mdd = 0, worst = 0;
};
inline Metrics measure(int64_t start, const std::vector<int64_t>& e) {
    Metrics m;
    m.days = static_cast<int64_t>(e.size());
    if (e.empty()) return m;
    const auto r = returns(start, e);
    int64_t peak = start, under = 0;
    for (size_t i = 0; i < e.size(); ++i) {
        under = e[i] < peak ? under + 1 : 0;
        peak = std::max(peak, e[i]);
        m.longest_drawdown = std::max(m.longest_drawdown, under);
        m.mdd = std::max(m.mdd, 1 - static_cast<double>(e[i]) / static_cast<double>(peak));
        m.worst = std::min(m.worst, r[i]);
    }
    m.net = static_cast<double>(e.back()) / static_cast<double>(start) - 1;
    m.yearly = power(1 + m.net, 365.0 / static_cast<double>(m.days)) - 1;
    m.volatility = r.size() > 1 ? sigma_of(r) : 0;
    m.sharpe = sharpe(r);
    return m;
}

struct Boot { int64_t block = 0, exceed = 0; double d = 0, p = 1, lo = 0, hi = 0, se = 0; };

// Paired stationary bootstrap of Sharpe(s) - Sharpe(other). All rivals see the same resampled days,
// exactly as if each had been run alone, because the generator starts from the same seed.
inline std::vector<Boot> bootstrap(const std::vector<double>& s, const std::vector<std::vector<double>>& rivals, uint64_t block, size_t reps = 10'000) {
    const size_t n = s.size();
    std::vector<Boot> out(rivals.size());
    std::vector<std::vector<double>> stars(rivals.size());
    for (size_t j = 0; j < rivals.size(); ++j) {
        if (rivals[j].size() != n || n < 2) throw std::runtime_error("bootstrap: the series do not match");
        out[j].block = static_cast<int64_t>(block);
        out[j].d = sharpe(s) - sharpe(rivals[j]);
    }
    std::mt19937_64 g(20261226 + block);
    std::vector<size_t> days(n);
    std::vector<double> x(n);
    const auto star = [&](const std::vector<double>& v) { for (size_t i = 0; i < n; ++i) x[i] = v[days[i]]; return sharpe(x); };
    for (size_t rep = 0; rep < reps; ++rep) {
        size_t i = g() % n;
        for (size_t& day : days) { day = i; if (g() % block == 0) i = g() % n; else i = (i + 1) % n; }
        const double a = star(s);
        for (size_t j = 0; j < rivals.size(); ++j) {
            stars[j].push_back(a - star(rivals[j]));
            out[j].exceed += stars[j].back() - out[j].d >= out[j].d;
        }
    }
    for (size_t j = 0; j < rivals.size(); ++j) {
        auto& v = stars[j];
        std::sort(v.begin(), v.end());
        out[j].p = static_cast<double>(1 + out[j].exceed) / static_cast<double>(reps + 1);
        out[j].lo = v.at(reps / 20 - 1);        // number 500 of 10,000
        out[j].hi = v.at(reps - reps / 20);     // number 9,501
        double sum = 0.0, ss = 0.0;
        for (double w : v) sum += w;
        for (double w : v) ss += (w - sum / static_cast<double>(reps)) * (w - sum / static_cast<double>(reps));
        out[j].se = std::sqrt(ss / static_cast<double>(reps - 1));
    }
    return out;
}

inline constexpr double kHistoricalLimit = 0.0125, kForwardLimit = 0.04;  // 7.3

// ---------------------------------------------------------------- verdict (7.4)

struct Evidence {
    double net_s = 0, over_v = 0;           // conditions without M
    bool stopped = false;
    bool valid = true;                      // M within the tolerance, with base and with pessimistic costs
    double d = 0, mdd_s = 0, mdd_m = 0;
    double p = 1, limit = 0, d_pessimistic = 0;
};
enum class Verdict : uint8_t { Fail, NotValid, Inconclusive, Pass };  // the least favourable first (6.4)
inline constexpr std::array<const char*, 4> kVerdicts{"FAIL", "NOT VALID", "INCONCLUSIVE", "PASS"};
struct Judgement { Verdict verdict; std::vector<std::string> reasons, unmet; };  // unmet: missing for PASS only

inline Judgement judge(const Evidence& e) {
    std::vector<std::string> alone, with_m, weak;
    const auto when = [](std::vector<std::string>& v, bool c, const char* why) { if (c) v.push_back(why); };
    when(alone, !(e.net_s > 0), "the net return was not above zero");
    when(alone, !(e.over_v > 0), "the trend signal added nothing to volatility scaling");
    when(alone, e.stopped, "the drawdown stop was triggered");
    if (e.valid) {
        when(with_m, !(e.d > 0), "the risk-adjusted result was not better than that of the constant mix");
        when(with_m, !(e.mdd_s < e.mdd_m), "the largest fall was not smaller than that of the constant mix");
        when(weak, !(e.p <= e.limit), "the difference is within what chance can produce");
        when(weak, !(e.mdd_s <= 0.80 * e.mdd_m), "the largest fall was not at least a fifth smaller");
        when(weak, !(e.d_pessimistic > 0), "the advantage disappears with pessimistic costs");
    }
    const bool fail = !alone.empty();
    alone.insert(alone.end(), with_m.begin(), with_m.end());  // every failed condition is reported
    if (fail || !with_m.empty()) return {Verdict::Fail, alone, weak};
    if (!e.valid) return {Verdict::NotValid, {}, {}};
    if (weak.empty()) return {Verdict::Pass, {}, {}};
    return {Verdict::Inconclusive, weak, {}};
}

}  // namespace q::trend
