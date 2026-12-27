// Trend rule: section 9.5 of research/03_specification.md. All prices here are made up,
// except in the separate mode "real-data", which checks downloaded candles and nothing else.
// Git is used only in a temporary folder. Commits and tags of this project are never touched.
#include <sys/wait.h>

#include <unistd.h>

#include <cstdlib>

static int flushed = 0;  // the program's calls of fsync are counted
static int counted_fsync(int fd) { ++flushed; return ::fsync(fd); }

#define main trend_main
#define fsync counted_fsync
#include "trend.cpp"
#undef fsync
#undef main

using namespace q;
using namespace q::trend;

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
template <class F> static bool throws(F&& f, const std::string& part = "") {
    try { f(); } catch (const std::exception& e) {
        if (std::string(e.what()).find(part) != std::string::npos) return true;
        std::printf("other error: %s\n", e.what());
    }
    return false;
}
static bool near(double a, double b, double e) { return std::abs(a - b) <= e; }
static constexpr int64_t U = kScale;

static Candle candle(int64_t day, int64_t hour, int64_t open, int64_t close, int64_t volume = 1'000'000 * U) {
    return {day * kDay + hour * kHour, open, std::max(open, close), std::min(open, close), close, volume};
}
static std::string on(const Run& r, const std::string& kind, int64_t day) {
    std::string s;
    for (const auto& l : split(r.journal, '\n')) if (l.starts_with(kind + ',' + date(day))) s += l + '\n';
    return s;
}
static Targets fixed(PerCoin<int64_t> w) { return [=](int64_t) { Target t; t.w = w; t.votes = {1, 1}; return t; }; }

// Hourly prices that wander.
static Market random_market(int64_t first, int64_t last, uint64_t seed) {
    std::mt19937_64 g(seed);
    Market m;
    PerCoin<int64_t> px{10'000 * U, 500 * U};
    for (int64_t d = first; d <= last; ++d)
        for (int64_t h = 0; h < 24; ++h)
            for (size_t k = 0; k < kCoins; ++k) {
                const int64_t drift = (d / 60) % 2 ? 6 : -5;
                const auto move = [&] { return px[k] / 10'000 * (static_cast<int64_t>(g() % 161) - 80 + drift); };
                const int64_t open = px[k] + move() / 20;
                px[k] = std::clamp(px[k] + move(), 50 * U, 900'000 * U);
                m[k].push_back(candle(d, h, open, px[k]));
            }
    return m;
}

// ---------------------------------------------------------------- 3: worked examples

static void example_model() {  // 10.1
    const std::vector<int64_t> c{100, 102, 101, 105, 104, 103, 103, 106};
    Model m{3};
    std::string s;
    std::vector<int64_t> stops;
    for (size_t i = 0; i < c.size(); ++i) { m.step(c.data(), static_cast<int64_t>(i) + 1); s += m.hold ? 'H' : '-'; stops.push_back(m.stop2); }
    CHECK(s == "---HH--H" && stops[3] == 206 && stops[4] == 206 && stops[7] == 209);
    // Nine models vote, and the state runs on without a reset.
    std::vector<int64_t> up;
    for (int64_t i = 0; i < 400; ++i) up.push_back((1000 + i) * U);
    const auto sig = signals(up, Params{});
    CHECK(!sig[358].ready && sig[359].ready && sig[399].votes == 9 && sig[100].votes == 6 && sig[399].above200);
}

static void example_scale() {  // 10.2
    const auto alternate = [](double a) { std::vector<double> r; for (int i = 0; i < 90; ++i) r.push_back(i % 2 ? -a : a); return r; };
    const double a = sigma_of(alternate(0.01)), b = sigma_of(alternate(0.02)), c = sigma_of(alternate(0.04));
    CHECK(near(a, 0.192120, 5e-7) && near(b, 0.384240, 5e-7) && near(c, 0.768480, 5e-7));
    CHECK(scale_of(a) == 1'000'000 && scale_of(b) == 650'634 && scale_of(c) == 325'317);
    CHECK(weight_of(650'634, 6) == 216'878);
    CHECK(scale_of(sigma_of(std::vector<double>(90, 0.0))) == 1'000'000 && scale_of(0.25) == 1'000'000);
    CHECK(weight_of(1'000'000, 9) == 500'000 && weight_of(1'000'000, 0) == 0 && weight_of(1'000'000, 7, 7) == 500'000);
}

static void example_orders() {  // 10.3
    const Market m{Candles{candle(0, 23, 50'000 * U, 50'000 * U), candle(1, 1, 50'100 * U, 51'000 * U), candle(2, 1, 51'000 * U, 51'000 * U)},
                   Candles{candle(0, 23, 2'500 * U, 2'500 * U), candle(1, 1, 2'490 * U, 2'450 * U), candle(2, 1, 2'450 * U, 2'450 * U)}};
    const Closes c = daily_closes(m, 0, 2);
    const auto go = [&](int64_t last) { return simulate(m, c, Params{}, {.first = 1, .last = last, .style = Style::Once}, fixed({250'000, 150'000})); };
    const Run r = go(2);
    CHECK(r.fills.size() == 2);
    const Fill &b = r.fills.at(0), &e = r.fills.at(1);
    CHECK(b.coin == 0 && b.qty == 5'000'000 && b.px == 5'010'501'000'000 && b.value == 250'525'050'000 && b.fee == 250'525'050);
    CHECK(e.coin == 1 && e.qty == 60'000'000 && e.px == 249'024'900'000 && e.value == 149'414'940'000 && e.fee == 149'414'940);
    CHECK(r.account.cash == 599'660'070'010 && r.days.at(0).equity == 1'001'660'070'010);
    CHECK(r.days.at(0).weight[0] == 254'577 && r.days.at(0).weight[1] == 146'756);
    const Run last = go(1);
    CHECK(last.final_equity() == 1'001'217'910'210 && last.days.at(0).weight == r.days.at(0).weight);
    CHECK(on(last, "value", 1).ends_with(",1001660070010\n") && last.sale_value > 0 && last.sale_cost > 0 && last.fills.size() == 2);  // journal: before the sale
    CHECK(last.days[0].equity == r.days[0].equity - last.sale_cost);

    // Band: exactly 20% away is still inside. Weight cur, target 200,000, account 10,000 USDT.
    const auto order = [](int64_t cur, int votes, int done, Params p = {}) {
        const Account a{10'000 * U - cur * U / 100, {cur * U / 10'000, 0}};  // one BTC costs 100
        const Decision x = decide(a, {100 * U, U}, {{200'000, 0}, {votes, 0}, {}}, {done, 0}, p);
        CHECK(x.current[0] == cur);
        return x.order[0];
    };
    CHECK(order(160'000, 5, 5) == 0 && order(240'000, 5, 5) == 0 && order(159'999, 5, 5) > 0 && order(240'001, 5, 5) < 0);
    CHECK(order(190'000, 5, 4) == U && order(210'000, 5, 6) == -U && order(200'000, 5, 4) == 0);
    Params none, wide;
    none.band = -1; wide.band = 40;
    CHECK(order(190'000, 5, 5, none) == U && order(120'000, 5, 5, wide) == 0 && order(280'000, 5, 5, wide) == 0 && order(119'999, 5, 5, wide) > 0 && order(280'001, 5, 5, wide) < 0);
}

struct Expected { Rule rule; size_t fills; int64_t equity; double sharpe, mdd; };

static void example_run() {  // 10.6
    int64_t x = 20261226;
    const auto next = [&] { return x = x * 48271 % 2147483647; };
    Market m;
    PerCoin<int64_t> p{10'000 * U, 500 * U};
    for (int64_t t = 0; t < 600; ++t)
        for (size_t k = 0; k < kCoins; ++k) {
            const int64_t a = next() % 41, open = t ? mul_div(p[k], 10'000 + a - 20, 10'000) : p[k];
            const int64_t b = next() % 601;
            p[k] = mul_div(p[k], 10'000 + b - 300 + (t / 100 % 2 ? -20 : 25), 10'000);
            m[k].push_back(candle(t, 1, open, p[k]));
        }
    CHECK(p[0] == 1'665'539'174'213 && p[1] == 19'663'613'653);
    const Params base;
    const Prepared q(m, 0, 599, base);
    const Signal &b = q.sig[0][399], &e = q.sig[1][399];
    CHECK(b.votes == 5 && b.scale == 701'693 && weight_of(b.scale, b.votes) == 194'914 && e.votes == 0 && e.scale == 716'109);
    const Table t = evaluate(m, q, base, {.first = 400, .last = 599});
    const auto& f = t.of(Rule::S).fills;
    const auto cash = [&](size_t n) { int64_t c = base.cash; for (size_t i = 0; i < n; ++i) c += f[i].qty > 0 ? -f[i].value - f[i].fee : f[i].value - f[i].fee; return c; };
    CHECK(f[0].day == 400 && f[0].coin == 0 && f[0].qty == 16'437'000 && f[0].px == 1'188'069'466'986 && cash(1) == 804'521'738'732);
    CHECK(f[1].day == 402 && f[1].coin == 0 && f[1].qty == -3'011'000 && f[1].px == 1'165'495'681'703 && cash(2) == 839'579'720'633);
    CHECK(f[2].day == 402 && f[2].coin == 1 && f[2].qty == 200'160'000 && f[2].px == 19'466'143'251 && cash(3) == 800'577'324'868);
    CHECK(t.of(Rule::S).account.cash == 1'051'181'702'501 && t.of(Rule::S).account.qty[0] == 5'970'000 && t.of(Rule::S).account.qty[1] == 0);
    CHECK(t.s[0] == 231'573 && t.s[1] == 113'176 && t.m[0] == 231'883 && t.m[1] == 113'154 && t.valid);
    for (const Expected& want : {Expected{Rule::S, 114, 1'150'505'025'186, 2.6520361643, 0.0791186512}, {Rule::M, 400, 1'091'918'320'916, 1.8314566436, 0.0991336605}, {Rule::V, 4, 1'163'908'503'392, 1.6042287046, 0.2087658790},
                                 {Rule::H, 2, 1'211'421'362'998, 1.5082435033, 0.2905320099}, {Rule::B, 1, 1'398'945'784'176, 2.0210576810, 0.2465402309}, {Rule::A200, 17, 1'059'704'523'910, 0.6186918535, 0.2622427035}, {Rule::Cash, 0, 1'000'000'000'000, 0, 0}}) {
        const Run& r = t.of(want.rule);
        const Metrics k = whole(r);
        const bool ok = r.fills.size() == want.fills && r.final_equity() == want.equity && near(k.sharpe, want.sharpe, 1e-9) && near(k.mdd, want.mdd, 1e-9);
        if (!ok) std::printf("%s: %zu fills, %s, Sharpe %.10f, MDD %.10f\n", kRuleNames[static_cast<size_t>(want.rule)], r.fills.size(), money(r.final_equity()).c_str(), k.sharpe, k.mdd);
        CHECK(ok);
    }
    Params costly;
    costly.slip = 1'000;
    const Table c = evaluate(m, q, costly, {.first = 400, .last = 599}, Set::OnlySAndM);
    CHECK(c.of(Rule::S).fills.size() == 114 && c.of(Rule::S).final_equity() == 1'144'495'691'727 && near(whole(c.of(Rule::S)).sharpe, 2.5544452417, 1e-9));
    CHECK(c.s[0] == 231'597 && c.s[1] == 113'187 && c.of(Rule::M).final_equity() == 1'090'413'429'289 && near(whole(c.of(Rule::M)).sharpe, 1.8028147116, 1e-9));
}

static Market falling(int64_t days) {  // 10.7
    Market m;
    PerCoin<int64_t> p{50'000 * U, 2'500 * U};
    for (int64_t d = 0; d < days; ++d) for (size_t k = 0; k < kCoins; ++k) { const int64_t open = p[k]; if (d) p[k] = mul_div(p[k], 99, 100); m[k].push_back(candle(d, 1, open, p[k])); }
    return m;
}

static void example_small_weights() {  // 10.7 and the first part of test 8
    const Market m = falling(100);
    const Params p;
    const Prepared x(m, 0, 99, p);
    const auto go = [&](int64_t w) { return run_rule(Rule::M, m, x, p, {.first = 1, .last = 99}, {w, w}); };
    struct Row { int64_t w, btc, eth, equity; };
    for (const Row& r : {Row{100, 98, 98, 999'801'381'911}, {1'000, 989, 990, 998'015'438'306}, {20'000, 19'807, 19'807, 961'042'224'866}, {60'000, 59'471, 59'471, 887'587'276'673}}) {
        const Run got = go(r.w);
        CHECK(got.average_weight()[0] == r.btc && got.average_weight()[1] == r.eth && got.fills.size() == 198 && got.final_equity() == r.equity);
    }
    for (int64_t w : {0, 1'000, 20'000, 60'000, 500'000}) CHECK(comparable({w, w}, go(w).average_weight()));
    CHECK(go(0).fills.empty());
}

static void example_statistics() {  // 10.4, 10.5
    CHECK(near(sharpe({0.01, -0.02, 0.03}), 5.06103103, 1e-8));
    CHECK(near(measure(10'000'000, {10'100'000, 9'898'000, 10'194'940}).mdd, 0.02, 1e-8));
    CHECK(sharpe({0, 0, 0}) == 0 && sharpe({0.1}) == 0);
    CHECK(near(power(2, 0.5), std::sqrt(2.0), 1e-14) && near(power(1.7, 2.37), std::pow(1.7, 2.37), 1e-12) && near(power(0.4, 0.6403), std::pow(0.4, 0.6403), 1e-13) && power(0, 0.5) == 0);
    const Metrics k = measure(100, {110, 105, 108, 120, 90, 121});
    CHECK(k.longest_drawdown == 2 && near(k.mdd, 0.25, 1e-15) && near(k.worst, -0.25, 1e-15) && near(k.net, 0.21, 1e-12) && measure(100, {}).days == 0);
    std::vector<double> a, b;
    for (int i = 0; i < 200; ++i) { a.push_back((((i * 37) % 101) - 48) / 5000.0); b.push_back((((i * 53) % 97) - 47) / 5000.0); }
    int64_t most = 0;
    for (const auto& [block, n] : {std::pair<uint64_t, int64_t>{10, 1506}, {20, 1095}, {60, 453}}) {
        const auto r = bootstrap(a, {b, a}, block);
        CHECK(near(r[0].d, 0.908530245, 1e-9) && r[0].exceed == n);
        CHECK(r[0].lo < r[0].d && r[0].hi > r[0].d && r[0].se > 0);
        CHECK(r[1].d == 0 && r[1].exceed == 10'000 && r[1].p == 1);  // against itself
        most = std::max(most, r[0].exceed);
    }
    CHECK(near(static_cast<double>(1 + most) / 10'001, 0.150685, 5e-7));
    CHECK(throws([&] { bootstrap(a, {{0.1}}, 10); }, "do not match"));
}

// ---------------------------------------------------------------- 1, 2: no look-ahead

static void look_ahead_cut() {
    const Market m = random_market(0, 519, 1);
    const Params p;
    const Run full = run_rule(Rule::S, m, Prepared(m, 0, 519, p), p, {.first = 400, .last = 519});
    CHECK(full.fills.size() > 30);
    for (int64_t d = 455; d < 515; ++d) {  // the data ends with day d; day d + 1 can be decided but not filled
        Market part = m;
        for (auto& c : part) std::erase_if(c, [&](const Candle& k) { return k.t >= (d + 1) * kDay; });
        const Run r = run_rule(Rule::S, part, Prepared(part, 0, d, p), p, {.first = 400, .last = 519, .decide_to = d + 1});
        CHECK(full.journal.starts_with(r.journal) && r.last_decision == d + 1 && on(r, "decision", d + 1) == on(full, "decision", d + 1));
        CHECK(on(r, "value", d) == on(full, "value", d) && !on(r, "value", d).empty());
    }
}

static void look_ahead_change() {
    const Market m = random_market(0, 519, 2);
    const Params p;
    const auto run = [&](const Market& x) { return run_rule(Rule::S, x, Prepared(x, 0, 519, p), p, {.first = 400, .last = 519}); };
    const Run full = run(m);
    std::mt19937_64 g(3);
    int moved = 0, filled = 0;
    for (int64_t d = 420; d < 480; ++d) {
        Market later = m, midnight = m;
        const int64_t f = 60 + static_cast<int64_t>(g() % 100);
        const auto change = [&](Candle& k) { for (int64_t* v : {&k.open, &k.high, &k.low, &k.close}) *v = *v / 100 * f; k.volume /= 2; };
        for (auto& c : later) for (Candle& k : c) if (k.t >= d * kDay) change(k);
        for (auto& c : midnight) for (Candle& k : c) if (k.t == d * kDay) change(k);
        const Run a = run(later), b = run(midnight);
        CHECK(on(a, "decision", d) == on(full, "decision", d));
        CHECK(on(b, "decision", d) == on(full, "decision", d) && on(b, "fill", d) == on(full, "fill", d));
        moved += a.journal != full.journal;
        filled += !on(full, "fill", d).empty();
    }
    CHECK(moved == 60 && filled > 10);  // the change was really seen later, and there were fills to compare
}

// 9: the mutant must fail test 2 in the comparison of decisions, not by crashing.
static int expect_mutant(const std::string& program) {
    FILE* f = popen((program + " look_ahead_change 2>&1").c_str(), "r");
    std::string out;
    char b[4096];
    for (size_t n; f && (n = std::fread(b, 1, sizeof b, f)) > 0;) out.append(b, n);
    const int status = f ? pclose(f) : -1;
    const bool caught = WIFEXITED(status) && WEXITSTATUS(status) == 1 && out.find("on(a, \"decision\", d) == on(full, \"decision\", d)") != std::string::npos &&
                        out.find(" trend checks, ") != std::string::npos && out.find("Sanitizer") == std::string::npos;
    std::printf("mutation check: deciding with C(d) instead of C(d-1) %s\n", caught ? "is caught" : "was NOT caught");
    return caught ? 0 : 1;
}

// ---------------------------------------------------------------- 4: bad data

static void bad_data() {
    const auto flat = [](int64_t days) {
        Market m;
        for (int64_t d = 0; d < days; ++d) for (int64_t h = 0; h < 24; ++h) { m[0].push_back(candle(d, h, 100 * U + h, 100 * U + d * 100 + h)); m[1].push_back(candle(d, h, 10 * U + h, 10 * U + d * 100 + h)); }
        return m;
    };
    const auto drop = [](Candles& c, int64_t from, int64_t to) { std::erase_if(c, [&](const Candle& k) { return k.t >= from && k.t <= to; }); };
    const auto find = [](Candles& c, int64_t d, int64_t h) -> Candle& { return *std::find_if(c.begin(), c.end(), [&](const Candle& k) { return k.t == d * kDay + h * kHour; }); };
    const auto buy = [&](const Market& m, Params q = {}) { return simulate(m, daily_closes(m, 0, 3), q, {.first = 1, .last = 1}, fixed({300'000, 300'000})); };
    const auto close = [&](const Market& m) { return daily_closes(m, 0, 3).at(1); };

    Market m = flat(4);
    CHECK(close(m)[0] == 100 * U + 123);
    CHECK(daily_closes(m, 0, 2, 8).at(1)[0] == 100 * U + 207);      // a day from 08:00 to 08:00
    find(m[0], 1, 23).volume = 0;                                   // no volume at 23:00: the close is that of 22:00
    CHECK(close(m)[0] == 100 * U + 122 && close(m)[1] == 10 * U + 123);
    drop(m[0], kDay + 22 * kHour, kDay + 22 * kHour);               // a missing hour as well
    CHECK(close(m)[0] == 100 * U + 121);
    find(m[0], 1, 21).open = 0;                                     // a price of zero is not valid
    CHECK(close(m)[0] == 100 * U + 120);
    find(m[0], 1, 20).t += 1;                                       // nor is a candle off the hour
    CHECK(close(m)[0] == 100 * U + 119);

    m = flat(4);
    find(m[0], 1, 1).volume = 0;                                    // fill hour without volume: next valid candle, coins separately
    Run r = buy(m);
    CHECK(r.fills.size() == 2 && r.fills[0].coin == 1 && r.fills[0].t == kDay + kHour && r.fills[1].coin == 0 && r.fills[1].t == kDay + 2 * kHour);
    Params late; late.late_slip = 5'000;
    r = buy(m, late);
    CHECK(r.fills[1].px == mul_div(r.fills[1].open, 1'005'100, kPpm, true) && r.fills[0].px == mul_div(r.fills[0].open, 1'000'100, kPpm, true));
    drop(m[0], kDay + 2 * kHour, kDay + 22 * kHour);
    CHECK(buy(m).fills.at(1).t == kDay + 23 * kHour);
    drop(m[0], kDay + 23 * kHour, kDay + 23 * kHour);               // only 00:00 traded: cancelled
    r = buy(m);
    CHECK(r.fills.size() == 1 && r.cancelled == 1 && on(r, "cancel", 1).ends_with("no_candle\n") && close(m)[0] == 100 * U + 100);
    drop(m[0], kDay, kDay);                                         // a day without data
    const Closes c = daily_closes(m, 0, 3);
    CHECK(c.at(1)[0] == c.at(0)[0] && c.no_data[0] == std::vector<int64_t>{1} && c.no_data[1].empty());
    drop(m[0], 0, kDay);
    CHECK(throws([&] { daily_closes(m, 0, 3); }, "first day"));

    m = flat(4);
    CHECK(jumps(m[0]).empty() && count_gaps(m[0]).gaps == 0);
    find(m[0], 2, 5).open = 300 * U;                                // three times the price
    find(m[1], 2, 6).close = 4 * U;                                 // then the next open is more than double
    CHECK(jumps(m[0]) == std::vector<int64_t>{2 * kDay + 5 * kHour} && jumps(m[1]).size() == 2);
    CHECK(jump_text(m) == "BTCUSDT 1970-01-03 05:00:00, ETHUSDT 1970-01-03 06:00:00, ETHUSDT 1970-01-03 07:00:00");  // named, in warning and claim
    CHECK(jump_warning(m).starts_with("WARNING") && jump_claim(m).find("BTCUSDT 1970-01-03 05:00:00") != std::string::npos && jump_claim(flat(4)).empty() && jump_warning(flat(4)).empty());
    find(m[0], 2, 23).close = 300 * U;
    CHECK(daily_closes(m, 0, 3).at(2)[0] == 300 * U);               // and used as received
    const Candles edge{candle(0, 0, 100, 100), candle(0, 1, 200, 200), candle(0, 2, 100, 100), candle(0, 3, 201, 100), candle(0, 4, 49, 100)};
    CHECK((jumps(edge) == std::vector<int64_t>{3 * kHour, 4 * kHour}));  // exactly 2x and exactly half are accepted

    const std::string row = "3600000,1.5,2,1,1.75,10,3,4\n", head = kKlineHeader;
    CHECK(parse_candles(head + row, "x").at(0) == (Candle{kHour, 3 * U / 2, 2 * U, U, 7 * U / 4, 10 * U}));
    CHECK(throws([&] { parse_candles(head + row + row, "x"); }, "two candles") && throws([&] { parse_candles(head + "3600000,1,1,1\n", "x"); }, "bad candle row"));
    CHECK(throws([&] { parse_candles(head + row.substr(0, row.size() - 1), "x"); }, "incomplete") && throws([&] { parse_candles(row, "x"); }, "no candle file"));
    m = flat(4);
    drop(m[0], kDay, kDay + 32 * kHour);
    CHECK(count_gaps(m[0]).gaps == 1 && count_gaps(m[0]).hours == 33 && count_gaps(m[0]).longest == 33);
    const auto k = parse_klines(R"([[0,"1.0","2","0.5","1.5","7",3599999,"9",12,"3.5","1","0"],[3600000,"1","1","1","1","0",7199999,"0",0,"0","0","0"]])");
    CHECK(k.size() == 2 && k[0].row == "0,1.0,2,0.5,1.5,7,12,3.5" && k[1].close_ms == 7'199'999 && parse_server_time(R"({"serverTime":5})") == 5);
    CHECK(throws([] { parse_klines(R"([[0,"1.0","2")"); }) && throws([] { parse_klines(R"({"code":-1})"); }) && throws([] { parse_server_time("{}"); }));

    // Of an answer, only candles that closed before the server time are kept.
    Forward w;
    w.m[0] = {candle(0, 0, U, U)};
    const auto seen = merge(w, 0, 0, parse_klines(R"([[0,"1","1","1","1","1000000",3599999,"9",1,"1","1","0"],[3600000,"1","1","1","1","5",7199999,"9",1,"1","1","0"],[7200000,"1","1","1","1","5",10799999,"9",1,"1","1","0"]])"), 7'300'000);
    CHECK(w.m[0].size() == 2 && w.m[0].back().t == kHour && seen == 2 * kHour && w.differences.empty());
}

// ---------------------------------------------------------------- 5: seal (the account's own check)

static void seal() {
    const int64_t f0 = kSeal + 70;
    const Market m = random_market(kSeal - 5, f0 + 5, 4);
    const Closes c = daily_closes(m, kSeal - 5, f0 + 5);
    const auto go = [&](int64_t first, int64_t last, int64_t start = kNever, int64_t shift = 0) {
        Params p;
        p.shift_hours = shift;
        return simulate(m, c, p, {.first = first, .last = last, .f0 = start}, fixed({0, 0})).days.size();
    };
    int refused = 0;
    for (int64_t d = kSeal; d < f0; ++d) refused += throws([&] { go(d, d, f0); }, "sealed") && throws([&] { go(d, d); }, "sealed") && throws([&] { go(kSeal - 2, d, f0); }, "sealed") && throws([&] { go(d, f0 + 1, f0); }, "sealed");
    CHECK(refused == 70);
    CHECK(go(kSeal - 3, kSeal - 1) == 3 && go(f0, f0 + 3, f0) == 4 && throws([&] { go(f0, f0 + 3); }, "sealed"));
    for (int64_t h : {8, 16}) CHECK(throws([&] { go(kSeal - 3, kSeal - 1, f0, h); }, "sealed") && go(kSeal - 3, kSeal - 2, f0, h) == 2);
    CHECK(date(kSeal) == "2026-10-23" && date(kLastHistorical) == "2026-10-22" && kLastHistorical - day_of(2025, 4, 1) + 1 == 570 && day_of(2025, 3, 31) - kFirstEvaluated + 1 == 2404);
    CHECK(date(kFirstDay + 359) == "2018-08-12");
}

// ---------------------------------------------------------------- 6: account

static void account() {
    for (int64_t hour : {1, 25}) {
        std::mt19937_64 g(static_cast<uint64_t>(6 + hour));
        Market m;
        PerCoin<int64_t> px{20'000 * U, 700 * U};
        for (int64_t d = 0; d <= 10'000; ++d)
            for (size_t k = 0; k < kCoins; ++k)
                for (int64_t h : {0, 1, 2, 23}) {
                    const int64_t open = px[k];
                    px[k] = std::clamp(px[k] / 1000 * (950 + static_cast<int64_t>(g() % 101)) + static_cast<int64_t>(g() % 1000), k ? 20 * U : 500 * U, k ? 9'000 * U : 300'000 * U);
                    if (d && ((h == 1 && g() % 10 == 0) || (h == 2 && g() % 3 == 0) || (h == 23 && g() % 3 == 0))) continue;
                    m[k].push_back(candle(d, h, open, px[k]));
                }
        const Closes c = daily_closes(m, 0, 10'000);
        Params p;
        p.slip = 2'000; p.first_hour = hour; p.cash = 10'000'000 * U;
        std::mt19937_64 w(7);
        const Run r = simulate(m, c, p, {.first = 1, .last = 10'000}, [&](int64_t) {
            const auto one = [&] { const uint64_t x = w() % 8; return x == 0 ? 0 : x == 1 ? kMaxWeight : static_cast<int64_t>(w() % (kMaxWeight + 1)); };
            Target t;
            for (auto& x : t.w) x = one();
            for (auto& v : t.votes) v = static_cast<int>(w() % 3);
            return t;
        });
        Account a{p.cash, {}};
        int64_t before = p.cash, worst = 0;
        size_t f = 0;
        bool ok = true;
        for (const auto& day : r.days) {
            __int128 exact = 0;  // value change without rounding, in units of 1e-16
            int64_t n = 0;
            PerCoin<int> per_coin{};
            for (size_t k = 0; k < kCoins; ++k) exact += static_cast<__int128>(a.qty[k]) * (c.at(day.day)[k] - c.at(day.day - 1)[k]);
            for (; f < r.fills.size() && r.fills[f].day == day.day; ++f, ++n) {
                const Fill& x = r.fills[f];
                exact += static_cast<__int128>(x.qty) * (c.at(day.day)[x.coin] - x.open);     // price gain since the fill
                exact -= static_cast<__int128>(std::abs(x.qty)) * std::abs(x.px - x.open);    // slippage, from the rounded price
                exact -= static_cast<__int128>(x.fee) * U;
                a.cash += x.qty > 0 ? -x.value - x.fee : x.value - x.fee;
                a.qty[x.coin] += x.qty;
                ok &= a.cash >= 0 && a.qty[x.coin] >= 0 && x.qty % kStep[x.coin] == 0 && ++per_coin[x.coin] == 1 && x.t >= day.day * kDay + kHour && x.t < (day.day + 1) * kDay;
            }
            if (day.day == 10'000) break;  // the last value includes the final sale
            const __int128 off = static_cast<__int128>(day.equity - before) * U - exact;
            ok &= (off < 0 ? -off : off) <= static_cast<__int128>(n + 2) * U;
            worst = std::max(worst, static_cast<int64_t>((off < 0 ? -off : off) / U));
            before = day.equity;
        }
        CHECK(ok && f == r.fills.size() && r.days.size() == 10'000);
        CHECK(r.fills.size() > 10'000 && r.cancelled > 50 && worst >= 1);
        CHECK(a.cash == r.account.cash && a.qty == r.account.qty);
    }
    // Too little cash: the largest affordable multiple of the step, or nothing below 10 USDT.
    const Params p;
    const Candle at = candle(0, 1, 100 * U, 100 * U);
    Fill f{};
    Account a{50 * U, {}};
    CHECK(fill(a, 0, U, at, 100, p, f) && f.qty % 1000 == 0 && f.value + f.fee <= 50 * U && a.cash >= 0);
    const int64_t more = mul_div(f.px, f.qty + 1000, U, true);
    CHECK(more + fee_of(more, p) > 50 * U);
    Account poor{10 * U, {}};
    CHECK(!fill(poor, 0, U, at, 100, p, f) && poor.cash == 10 * U && poor.qty[0] == 0);
    CHECK(throws([&] { Account none{0, {5, 0}}; fill(none, 0, -6, at, 100, p, f); }, "below zero"));
    CHECK(throws([&] { simulate({Candles{at}, Candles{at}}, daily_closes({Candles{at}, Candles{at}}, 0, 1), p, {.first = 1, .last = 1}, fixed({kMaxWeight + 1, 0})); }, "outside the limit"));
    // Orders below 10 USDT are dropped, also when everything is to be sold.
    CHECK(decide({5'000 * U, {U / 10 - 1, 0}}, {100 * U, U}, {}, {}, p).order[0] == 0 && decide({5'000 * U, {U / 10, 0}}, {100 * U, U}, {}, {}, p).order[0] == -U / 10);
}

// ---------------------------------------------------------------- files

static void files() {
    const fs::path dir = fs::temp_directory_path() / ("trend_tests: a b " + std::to_string(getpid()));  // the real folder has a colon and spaces, too
    fs::remove_all(dir);
    Config c;
    c.root = dir;
    const fs::path file = dir / "x" / "f.csv";
    int before = -1;                                                // flushed to the disk before the rename, the folder after it
    c.after_write = [&](const std::string& s) { if (s == "f.csv.part") before = flushed; };
    flushed = 0;
    write_file(c, file, "old\n");
    CHECK(before == 1 && flushed == 2);
    c.after_write = nullptr;
    append(c, file, "more\n");
    CHECK(read_file(file) == "old\nmore\n" && read_file(dir / "none", true).empty() && throws([&] { read_file(dir / "none"); }, "cannot read"));
    CHECK(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    int steps = 0;
    for (int stop = 1; stop <= 3; ++stop) {                         // killed before the rename, after it, not at all
        write_file(c, file, "old\n");
        std::fflush(stdout);
        const pid_t child = fork();
        if (child == 0) {
            int n = 0;
            c.after_write = [&](const std::string&) { if (++n == stop) _exit(9); };
            write_file(c, file, "new and longer\n");
            _exit(0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        steps += WIFEXITED(status) && WEXITSTATUS(status) == 9;
        CHECK(read_file(file) == (stop == 1 ? "old\n" : "new and longer\n"));
    }
    CHECK(steps == 2);
    {
        const Lock held(c);
        CHECK(throws([&] { const Lock second(c); }, "another copy"));
    }
    CHECK(!throws([&] { const Lock again(c); }));
    fs::remove_all(dir);
}

// ---------------------------------------------------------------- 8: controls and verdict

static void controls() {
    const Market m = falling(12);
    const Closes c = daily_closes(m, 0, 11);
    // A changed vote trades although the weight is inside the band; an unchanged one does not.
    const auto go = [&](const Market& x, Style style, auto votes) {
        return simulate(x, c, Params{}, {.first = 1, .last = 9, .style = style}, [&](int64_t day) { Target t; t.w = {200'000 + 1'000 * votes(day), 0}; t.votes = {votes(day), 0}; return t; });
    };
    const auto change = [](int64_t day) { return day < 4 ? 5 : 6; };
    const Run r = go(m, Style::Band, change);
    CHECK(r.fills.size() == 2 && r.fills[0].day == 1 && r.fills[1].day == 5);
    // Cancelled: tried again on the next day, for the entry and for the change.
    Market gap = m;
    std::erase_if(gap[0], [](const Candle& k) { return k.t / kDay == 1 || k.t / kDay == 5; });
    const auto again = [&](Style style) { return simulate(gap, daily_closes(gap, 0, 11), Params{}, {.first = 1, .last = 9, .style = style}, [&](int64_t day) { Target t; t.w = {200'000 + 1'000 * change(day), 0}; t.votes = {change(day), 0}; return t; }); };
    const Run a = again(Style::Band);
    CHECK(a.cancelled == 2 && a.fills.size() == 2 && a.fills[0].day == 2 && a.fills[1].day == 6);
    // Buy and hold: until the first fill, then never.
    const Run h = go(m, Style::Once, [](int64_t) { return 1; }), late = simulate(gap, daily_closes(gap, 0, 11), Params{}, {.first = 1, .last = 9, .style = Style::Once}, fixed({500'000, 0}));
    CHECK(h.fills.size() == 1 && h.fills[0].day == 1 && late.fills.size() == 1 && late.fills[0].day == 2 && late.cancelled == 1);
    // Next-day fill: the decision in between counts on the order; after a cancelled one it trades again.
    Params next;
    next.first_hour = 25;
    const Run n = simulate(gap, daily_closes(gap, 0, 11), next, {.first = 4, .last = 9}, fixed({200'000, 0}));
    CHECK(n.cancelled == 1 && n.fills.size() == 1 && n.fills[0].day == 7 && on(n, "decision", 5).find(",0\n") != std::string::npos);
    // An exit sells everything, also inside the band.
    const Run out = simulate(m, c, Params{}, {.first = 1, .last = 9}, [](int64_t day) { Target t; if (day < 4) { t.w = {200'000, 0}; t.votes = {5, 0}; } return t; });
    CHECK(out.fills.size() == 2 && out.fills[1].qty == -out.fills[0].qty && out.account.qty[0] == 0);
    // B may hold 100% Bitcoin and no Ether; the others at most half per coin.
    const auto limit = [&](PerCoin<int64_t> w, PerCoin<int64_t> most) { return throws([&] { simulate(m, c, Params{}, {.first = 1, .last = 2, .max_weight = most}, fixed(w)); }, "limit"); };
    CHECK(!limit({500'000, 500'000}, {kMaxWeight, kMaxWeight}) && limit({500'001, 0}, {kMaxWeight, kMaxWeight}) && !limit({kPpm, 0}, {kPpm, 0}) && limit({kPpm, 1}, {kPpm, 0}) && limit({-1, 0}, {kPpm, 0}));
    CHECK(throws([&] { simulate(m, c, Params{}, {.first = 1, .last = 2, .max_weight = {kPpm, kPpm}}, fixed({600'000, 400'001})); }, "above 100%"));

    // Drawdown stop: exactly 50% below the peak, before the final sale, for good.
    Market crash{Candles{}, Candles{}};
    for (int64_t d = 0; d < 6; ++d) { const int64_t px = d < 3 ? 100 * U : d == 3 ? 100 * U : 400 * U; crash[0].push_back(candle(d, 1, px, d == 3 ? 1 * U : px)); crash[1].push_back(candle(d, 1, 10 * U, d == 3 ? U / 10 : 10 * U)); }
    const Closes cc = daily_closes(crash, 0, 5);
    const Run s = simulate(crash, cc, Params{}, {.first = 1, .last = 5, .drawdown_stop = true}, fixed({500'000, 500'000}));
    CHECK(s.stopped == 3 && !on(s, "drawdown_stop", 3).empty() && s.account.qty[0] == 0 && s.account.qty[1] == 0 && on(s, "fill", 5).empty());
    CHECK(simulate(crash, cc, Params{}, {.first = 1, .last = 5}, fixed({500'000, 500'000})).stopped == 0);
    const auto falls_to = [](int64_t px) {
        Market x{Candles{candle(0, 1, 100 * U, 100 * U), candle(1, 1, 100 * U, px)}, Candles{candle(0, 1, 10 * U, 10 * U), candle(1, 1, 10 * U, 10 * U)}};
        Params free;
        free.fee = 0; free.slip = 0;
        return simulate(x, daily_closes(x, 0, 1), free, {.first = 1, .last = 1, .drawdown_stop = true, .max_weight = {kPpm, 0}}, fixed({kPpm, 0})).stopped;
    };
    CHECK(falls_to(50 * U) == 1 && falls_to(50 * U + 1) == 0);

    // Tolerance of M: 1% of S or 500 ppm, whichever is larger.
    CHECK(comparable({200'000, 1'000}, {202'000, 1'500}) && !comparable({200'000, 0}, {202'001, 0}) && !comparable({0, 1'000}, {0, 499}) && comparable({50'000, 0}, {49'500, 500}) && !comparable({199'999, 0}, {201'999, 0}));
}

static void verdicts() {
    const Evidence good{.net_s = 0.1, .over_v = 0.1, .stopped = false, .valid = true, .d = 0.5, .mdd_s = 0.08, .mdd_m = 0.10, .p = 0.04, .limit = 0.04, .d_pessimistic = 0.1};
    const auto with = [&](auto change) { Evidence e = good; change(e); return judge(e); };
    const auto is = [](const Judgement& j, Verdict v, size_t reasons, const std::string& part = "") { return j.verdict == v && j.reasons.size() == reasons && joined(j.reasons).find(part) != std::string::npos; };
    CHECK(is(judge(good), Verdict::Pass, 0));                                                              // p and 0.80 exactly at the limit
    CHECK(is(with([](Evidence& e) { e.net_s = 0; }), Verdict::Fail, 1, "net return"));
    CHECK(is(with([](Evidence& e) { e.over_v = 0; }), Verdict::Fail, 1, "volatility scaling"));
    CHECK(is(with([](Evidence& e) { e.stopped = true; }), Verdict::Fail, 1, "drawdown stop"));
    CHECK(is(with([](Evidence& e) { e.valid = false; }), Verdict::NotValid, 0));
    CHECK(is(with([](Evidence& e) { e.valid = false; e.d = -1; e.p = 1; }), Verdict::NotValid, 0));
    CHECK(is(with([](Evidence& e) { e.valid = false; e.net_s = -1; }), Verdict::Fail, 1, "net return"));   // tested first
    CHECK(is(with([](Evidence& e) { e.d = 0; }), Verdict::Fail, 1, "risk-adjusted"));
    CHECK(is(with([](Evidence& e) { e.mdd_s = 0.10; }), Verdict::Fail, 1, "largest fall"));                // equal is not smaller
    CHECK(is(with([](Evidence& e) { e.mdd_s = e.mdd_m = 0; }), Verdict::Fail, 1, "largest fall"));         // also when both are zero
    CHECK(is(with([](Evidence& e) { e.p = 0.040001; }), Verdict::Inconclusive, 1, "chance"));
    CHECK(is(with([](Evidence& e) { e.mdd_s = 0.0800001; }), Verdict::Inconclusive, 1, "a fifth"));
    CHECK(is(with([](Evidence& e) { e.d_pessimistic = 0; }), Verdict::Inconclusive, 1, "pessimistic"));
    CHECK(is(with([](Evidence& e) { e.p = 1; e.d_pessimistic = -1; e.mdd_s = 0.09; }), Verdict::Inconclusive, 3));
    const Judgement all = with([](Evidence& e) { e = {.net_s = -1, .over_v = -1, .stopped = true, .valid = true, .d = -1, .mdd_s = 1, .mdd_m = 0.5, .p = 1, .limit = 0.04, .d_pessimistic = -1}; });
    CHECK(is(all, Verdict::Fail, 5) && all.unmet.size() == 3);                                             // every failed condition is named
    CHECK(kHistoricalLimit == 0.0125 && kForwardLimit == 0.04);

    Table t;
    t.s = {200'000, 100'000}; t.m = {210'000, 100'000};
    const std::string mix = "a constant mix with the same average exposure. ";
    const Judgement chance{Verdict::Inconclusive, {"the difference is within what chance can produce"}, {}}, bad{Verdict::Fail, {"one", "two"}, {}};
    CHECK(wording({Verdict::Pass, {}, {}}, false, t) == "On past prices whose general path we already knew, the trend rule had a better risk-adjusted result and a smaller largest fall than " + mix + "This is promising, not proof. It does not show that the rule beats holding Bitcoin.");
    CHECK(wording(bad, false, t) == "On past prices, the trend rule did not meet our conditions: one; two. This gives no support for using it. The test is weak, so it does not prove that the rule is useless.");
    CHECK(wording(chance, false, t) == "On past prices, the trend rule looked better than a constant mix with the same exposure, but the difference is within what chance can produce. No conclusion can be drawn.");
    CHECK(wording({Verdict::NotValid, {}, {}}, false, t) == "On past prices, no fair comparison was possible: the average exposure was 30.00% (BTC 20.00%, ETH 10.00%) for the trend rule and 31.00% (BTC 21.00%, ETH 10.00%) for the constant mix. There is no verdict.");
    CHECK(wording({Verdict::Pass, {}, {}}, true, t) == "On 730 days recorded after the rules were frozen, the trend rule had a better risk-adjusted result and a smaller largest fall than " + mix + "This is one period of simulated trading. It is no guarantee for the future.");
    CHECK(wording(bad, true, t) == "On 730 days of new data, the trend rule did not meet our conditions: one; two. We do not recommend it. The test is weak, so it does not prove that the rule is useless.");
    CHECK(wording(chance, true, t) == "On 730 days of new data, the result is not distinguishable from chance or missed a condition: the difference is within what chance can produce. No conclusion can be drawn.");
    CHECK(wording({Verdict::NotValid, {}, {}}, true, t).starts_with("On 730 days of new data, no fair comparison was possible: "));
    CHECK(less_than_h(0.1, 0.2) == " The trend rule returned less than buy and hold: 10.00% against 20.00%." && less_than_h(0.2, 0.2).empty());

    CHECK(least_favourable({"PASS", "FAIL", "", "PASS"}) == 1u && least_favourable({"FAIL", "FAIL", "NOT VALID"}) == 1u && least_favourable({"PASS", "INCONCLUSIVE", "NOT VALID"}) == 2u && !least_favourable({"", ""}));
    CHECK(throws([] { least_favourable({"GOOD"}); }, "unknown verdict"));

    CHECK(variants().size() == 19);
    std::set<std::string> different{Params{}.spec()};
    for (const Variant& v : variants()) different.insert(v.p.spec());
    CHECK(different.size() == 20);
    CHECK(!weak_period({"", 0, 0, true, 4}) && weak_period({"", 0, 0, true, 5}) && weak_period({"", 0, 0, false, 0}));
}

// A real run in which M misses the exposure of S: huge moves between the fill and the close.
static void not_comparable() {
    Market m;
    PerCoin<int64_t> px{100'000 * U, 5'000 * U};
    for (int64_t d = 0; d < 415; ++d)
        for (size_t k = 0; k < kCoins; ++k) {
            const int64_t open = px[k];
            px[k] = d < 410 ? mul_div(px[k], d % 2 ? 9'940 : 10'030, 10'000) : mul_div(px[k], 18, 10);
            m[k].push_back(candle(d, 1, open, px[k]));
        }
    const Params p;
    const Prepared x(m, 0, 414, p);
    const Span s{.first = 400, .last = 414};
    const Table t = evaluate(m, x, p, s);
    CHECK(!t.valid && whole(t.of(Rule::S)).net > 0);
    const Final f = final_verdict(m, x, s, t, kForwardLimit, true);
    CHECK(f.judgement.verdict == Verdict::NotValid && f.text.find("OUTSIDE THE TOLERANCE") != std::string::npos && f.claim.find("no fair comparison was possible") != std::string::npos);
    std::vector<Period> q{{"test", 400, 414}};
    const std::string rows = variant_rows(m, 0, 414, kNever, q);
    CHECK(rows.find("not comparable, counted as D <= 0") != std::string::npos && !q[0].good && q[0].fallen > 0);
}

// ---------------------------------------------------------------- folders for the commands

struct Folder {  // the real one has a colon and a space, too
    fs::path dir;
    explicit Folder(const std::string& name) : dir(fs::temp_directory_path() / ("trend_tests: " + name + " " + std::to_string(getpid()))) { fs::remove_all(dir); fs::create_directories(dir); }
    ~Folder() { std::error_code e; fs::remove_all(dir, e); }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
};
static std::string row_text(const Candle& x) { return std::to_string(x.t) + ',' + money(x.open) + ',' + money(x.high) + ',' + money(x.low) + ',' + money(x.close) + ',' + money(x.volume) + ",1," + money(x.volume / 2) + '\n'; }

static Market few_hours(int64_t first, int64_t last, uint64_t seed) {  // seven candles a day are enough
    Market m = random_market(first, last, seed);
    for (auto& c : m) std::erase_if(c, [](const Candle& k) { const int64_t h = k.t % kDay / kHour; return h > 2 && h != 8 && h != 16 && h < 22; });
    return m;
}
static void put_history(const fs::path& root, const Market& m) {
    for (size_t k = 0; k < kCoins; ++k) {
        std::string s = kKlineHeader;
        for (const Candle& x : m[k]) if (x.t < kSeal * kDay) s += row_text(x);
        write_file(Config{}, root / kHistory[k], s);
    }
}
static constexpr int64_t kF0 = day_of(2027, 1, 5);
static Freeze freeze(int64_t n, int64_t day, const std::string& reason) { return {n, day * 86'400 + 3'600, std::string(40, static_cast<char>('a' + n)), reason}; }
static Frozen frozen(std::vector<Freeze> all, size_t at) { return {std::move(all), at, kF0, "head"}; }
static Frozen first_freeze() { return frozen({freeze(1, kF0 - 8, "first")}, 0); }
static bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
static size_t count(const std::string& s, const std::string& part) { size_t n = 0; for (size_t i = 0; (i = s.find(part, i)) != std::string::npos; i += part.size()) ++n; return n; }

// ---------------------------------------------------------------- 5: freeze, in a temporary repository

static void freezes() {
    const Folder f("repository");
    Config c;
    c.root = f.dir;
    const auto sh = [&](const std::string& args, int64_t day = kF0 - 8, int hour = 23) {
        const std::string at = date(day) + "T" + fmt("%02d", hour) + ":59:00Z";
        const std::string all = "cd '" + f.dir.string() + "' && GIT_COMMITTER_DATE=" + at + " GIT_AUTHOR_DATE=" + at + " GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 git -c user.name=test -c user.email=test@example.invalid " + args + " >/dev/null 2>&1";
        return std::system(all.c_str()) == 0;
    };
    const auto build = [&] { c.built_from.clear(); for (const char* s : kSources) c.built_from += (c.built_from.empty() ? "" : " ") + git(c, std::string("hash-object -- '") + s + "'"); };
    const std::vector<std::string> commands{"dev", "historical", "whole", "robustness", "paper", "report", "verify"};
    const auto refused = [&](const std::string& why) {
        size_t n = 0;
        for (const auto& cmd : commands) n += throws([&] { run(c, cmd); }, why);
        return n == commands.size() && !fs::exists(c.research("run_log.csv"));
    };
    for (const char* s : kSources) write_file(c, f.dir / s, std::string("text of ") + s + '\n');
    for (const char* s : kHistory) write_file(c, f.dir / s, std::string("candles of ") + s + '\n');
    CHECK(refused("git failed"));                                            // no repository
    CHECK(sh("init -q") && sh("add -A") && sh("commit -q -m one"));
    build();
    CHECK(refused("need a freeze"));                                         // no tag
    CHECK(sh("tag freeze-1") && refused("not an annotated tag"));
    CHECK(sh("tag -d freeze-1") && sh("tag -a freeze-1 -m 'first version'") && load_freezes(c, true).f0 == kF0);
    CHECK(date(kF0 - 8) == "2026-12-28" && git(c, "rev-parse HEAD") == load_freezes(c, false).head);
    for (std::vector<const char*> list : {std::vector<const char*>(std::begin(kSources), std::end(kSources)), std::vector<const char*>(kHistory.begin(), kHistory.end())})
        for (const char* s : list) {                                         // each guarded file, one after the other
            const std::string text = read_file(f.dir / s);
            write_file(c, f.dir / s, text + "x");
            const std::string built = c.built_from;
            CHECK(refused("not those of any"));
            build();
            CHECK(refused("not those of any"));                              // building again does not help
            c.built_from = built;
            write_file(c, f.dir / s, text);
        }
    CHECK(!throws([&] { load_freezes(c, true); }));
    const std::string built = c.built_from;
    c.built_from = "";
    CHECK(refused("not built from"));
    c.built_from = built.substr(0, built.size() - 1) + (built.back() == '0' ? '1' : '0');
    CHECK(refused("not built from"));
    c.built_from = built;
    write_file(c, f.dir / "src" / "other.cpp", "unrelated\n");               // unrelated work and later commits are allowed
    CHECK(sh("add -A") && sh("commit -q -m two", kF0 + 3));
    write_file(c, f.dir / "src" / "other.cpp", "changed\n");
    CHECK(load_freezes(c, true).head != load_freezes(c, true).now().commit && load_freezes(c, true).f0 == kF0);

    write_file(c, f.dir / "src/trend.cpp", "corrected\n");                   // freeze-2 after F0
    CHECK(sh("add -A") && sh("commit -q -m three", kF0 + 40));
    CHECK(sh("tag freeze-2") && refused("not those of any"));                // a lightweight tag is no freeze
    CHECK(sh("tag -d freeze-2") && sh("tag -a freeze-2 -m 'wrong rounding' -m 'second line'", kF0 + 40) && refused("not built from"));
    build();
    const Frozen two = load_freezes(c, true);
    CHECK(two.at == 1 && two.f0 == kF0 && two.all.size() == 2 && two.counts(0) && two.counts(1) && two.all[1].reason == "wrong rounding second line");
    CHECK(sh("tag -d freeze-2") && sh("tag -a freeze-2 -m ''") && throws([&] { load_freezes(c, true); }, "must give the reason"));
    CHECK(sh("tag -d freeze-2") && sh("tag -a freeze-2 -m 'wrong rounding'"));
    write_file(c, f.dir / "src/trend.cpp", "text of src/trend.cpp\n");       // a copy at freeze-1: past and report, but no paper
    build();
    CHECK(load_freezes(c, false).at == 0 && throws([&] { run(c, "paper"); }, "freeze-2 exists"));
    CHECK(sh("tag -a freeze-4 -m later") && throws([&] { load_freezes(c, false); }, "tag is missing") && sh("tag -d freeze-4"));
    CHECK(sh("tag -a freeze-3 -m same") && load_freezes(c, false).at == 0 && sh("tag -d freeze-3"));
    CHECK(sh("tag -a freeze-3 freeze-1^{} -m 'back to the first'") && load_freezes(c, true).at == 2);  // the highest that matches
    for (int64_t day : {kSeal - 8, kSeal - 7}) {                             // F0 is after the first sealed day
        for (const char* t : {"freeze-1", "freeze-2", "freeze-3"}) sh(std::string("tag -d ") + t);
        CHECK(sh("commit -q --allow-empty -a -m early", day) && sh("tag -a freeze-1 -m first"));
        CHECK(throws([&] { load_freezes(c, true); }, "begin in the sealed days") == (day == kSeal - 8));
    }
    CHECK(!frozen({freeze(1, kF0 - 8, ""), freeze(2, kF0 - 1, "early")}, 1).counts(0) && frozen({freeze(1, kF0 - 8, ""), freeze(2, kF0, "late")}, 1).counts(0));
}

// ---------------------------------------------------------------- past prices, all commands (made-up prices)

static void past_commands() {
    const Folder f("past");
    Config c;
    c.root = f.dir;
    c.clock_ms = [] { return day_of(2026, 12, 29) * kDay + 5 * kHour; };
    Market m = random_market(kFirstDay, kSeal - 1, 11);
    for (auto& v : m) std::erase_if(v, [](const Candle& k) { const int64_t h = k.t % kDay / kHour; return h != 1 && h != 2 && h != 8 && h != 23; });
    put_history(f.dir, m);
    const Frozen one = first_freeze();
    const auto log = [&] { return read_file(c.research("run_log.csv"), true); };
    for (const char* cmd : {"whole", "robustness"}) CHECK(throws([&] { run_past(c, cmd, one); }, "until the historical test of freeze-1"));
    CHECK(log().empty());

    const std::string dev = run_past(c, "dev", one);
    CHECK(has(dev, "2018-09-01 to 2025-03-31, 2404 days") && has(dev, "no verdict") && !has(dev, "verdict: ") && !has(dev, "p = ") && read_file(c.research("development-freeze-1.txt")) == dev);
    CHECK(log() == "utc,command,freeze,head_commit\n2026-12-29 05:00:00,dev,freeze-1,head\n");
    CHECK(count(dev, "sha256") == 4 && has(dev, "gaps") && has(dev, "Final sale") && has(dev, "Largest order"));

    // Killed right after the log line: the line stays, no result exists.
    std::fflush(stdout);
    if (const pid_t child = fork(); child == 0) { c.after_write = [](const std::string& s) { if (s == "run_log.csv") _exit(9); }; run_past(c, "historical", one); _exit(0); }
    else { int status = 0; waitpid(child, &status, 0); CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 9); }
    CHECK(count(log(), "historical") == 1 && !fs::exists(c.research("historical-freeze-1.txt")));

    const fs::path file = c.research("historical-freeze-1.txt");
    const std::string first = run_past(c, "historical", one);
    CHECK(has(first, "2025-04-01 to 2026-10-22, 570 days") && has(first, "limit 0.0125") && count(first, "\nverdict: ") == 1 && has(first, "90% interval") && !has(first, "full claim: ") && has(field(first, "claim so far: "), "It is not yet checked whether this result is fragile") && !has(first, "This test was run"));
    CHECK(count(log(), ",historical,") == 2 && read_file(file) == first);
    fs::remove(file);
    CHECK(run_past(c, "historical", one) == first);                           // a deleted result gives the same bytes, and a log line
    write_file(c, file, "stored\n");
    CHECK(run_past(c, "historical", one) == "stored\n" && read_file(file) == "stored\n" && count(log(), ",historical,") == 4);  // never overwritten

    // Several freezes: the least favourable verdict counts, and all are listed.
    write_file(c, file, "verdict: PASS\nnet return of S: 7.00%\nclaim: a good one.\n");
    const Frozen two = frozen({freeze(1, kF0 - 8, "first"), freeze(2, kF0 - 6, "wrong rounding")}, 1);
    const std::string second = run_past(c, "historical", two), verdict = field(second, "verdict: ");
    CHECK(verdict != "PASS" && has(second, "counting verdict: " + verdict + " (freeze-2)"));
    CHECK(has(second, "This test was run 2 times because of program errors. The least favourable verdict counts. All verdicts: freeze-1, PASS, net return of S 7.00%, first version; freeze-2, " + verdict));
    write_file(c, file, "verdict: FAIL\nnet return of S: -7.00%\nclaim: a bad one.\n");
    write_file(c, c.research("historical-freeze-2.txt"), "verdict: PASS\nnet return of S: 1.00%\nclaim: better.\n");
    CHECK(has(historical_claim(c, two, read_file(c.research("historical-freeze-2.txt"))), "counting verdict: FAIL (freeze-1)\nfull claim: a bad one. This test was run 2 times"));
    write_file(c, file, first);

    const std::string all = run_past(c, "whole", one);
    CHECK(has(all, "2018-09-01 to 2026-10-22, 2974 days") && !has(all, "verdict: ") && has(all, "no verdict"));
    const std::string list = run_past(c, "robustness", one);
    CHECK(count(list, "\nlookbacks ") == 9 && count(list, "S as specified") == 3 && count(list, "\nbad data ") == 3 && count(list, "\nregime ") == 10 && count(list, "\nyear ") == 9 && count(list, "\nfrom 20") == 5 && count(list, " alone: ") == 3);
    CHECK(has(list, "regime 2019-06-27 2020-02-14") && has(list, "regime 2020-02-15 2020-03-12") && has(list, "regime 2025-10-07 2026-10-22") && has(list, "fragile: "));
    CHECK(has(field(list, "full claim: "), "The result is fragile") == has(list, "fragile: yes") && !field(list, "full claim: ").empty());

    std::vector<Candle> bad = m[0];                                            // a jump is named in the claim, and the run goes on
    bad.at(bad.size() - 40).close = bad.at(bad.size() - 40).close * 3;
    put_history(f.dir, {bad, m[1]});
    fs::remove(c.research("historical-freeze-1.txt"));
    const std::string jump = run_past(c, "historical", one);
    CHECK(has(jump, "WARNING: the price more than doubled") && has(field(jump, "claim: "), "used as received: BTCUSDT 2026-10-"));
    bad.pop_back();
    put_history(f.dir, {bad, m[1]});
    CHECK(throws([&] { run_past(c, "dev", one); }, "must reach the end"));
}

// ---------------------------------------------------------------- 7, 8: forward test with a fake exchange

struct Exchange {
    Market m;
    int64_t now = 0, delay = 300;  // the candles are answered a moment after the server time
    bool clock = true, coins = true, second = true;
    int calls = 0;

    HttpResponse operator()(const std::string& target) {
        ++calls;
        if (target == "/api/v3/time") return clock ? HttpResponse{200, "", "{\"serverTime\":" + std::to_string(now) + "}"} : HttpResponse{503, "", ""};
        const auto value = [&](const std::string& key) { const size_t i = target.find(key + "=") + key.size() + 1; return target.substr(i, target.find('&', i) - i); };
        const size_t k = value("symbol") == kSymbols[0] ? 0 : 1;
        if (!coins || (k && !second)) return {500, "", ""};
        const int64_t from = number(value("startTime")), limit = number(value("limit"));
        std::string s = "[";
        int64_t n = 0;
        for (auto i = std::lower_bound(m[k].begin(), m[k].end(), from, [](const Candle& x, int64_t t) { return x.t < t; }); i != m[k].end() && i->t <= now + delay && n < limit; ++i, ++n) {
            Candle x = *i;
            if (x.t + kHour > now + delay) { x.close = x.close / 3 * 2; x.low = std::min(x.low, x.close); x.volume /= 5; }  // unfinished: still changing
            const auto q = [](int64_t v) { return "\"" + money(v) + "\""; };
            s += (n ? ",[" : "[") + std::to_string(x.t) + ',' + q(x.open) + ',' + q(x.high) + ',' + q(x.low) + ',' + q(x.close) + ',' + q(x.volume) + ',' + std::to_string(x.t + kHour - 1) + ",\"1\",1,\"0.5\",\"1\",\"0\"]";
        }
        return {200, "", s + "]"};
    }
};

struct Lab {
    Folder folder;
    Exchange x;
    Config c;
    Frozen z = first_freeze();
    Lab(const std::string& name, const Market& m) : folder(name) {
        x.m = m;
        c.root = folder.dir;
        c.first_day = m[0].front().t / kDay;
        c.get = [this](const std::string& t) { return x(t); };
        c.clock_ms = [] { return int64_t{1}; };
        put_history(folder.dir, m);
    }
    Lab(const Lab& o, const std::string& name) : folder(name), x(o.x), z(o.z) {
        fs::copy(o.folder.dir, folder.dir, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        c.root = folder.dir;
        c.first_day = o.c.first_day;
        c.get = [this](const std::string& t) { return x(t); };
        c.clock_ms = o.c.clock_ms;
    }
    static int64_t at(int64_t day, int64_t minute = 10) { return day * kDay + minute * 60'000; }
    std::string paper_at(int64_t ms) { x.now = ms; return paper(c, z); }
    std::string report_at(int64_t ms) { x.now = ms; return report(c, z); }
    std::string file(const std::string& n) const { return read_file(c.research("forward") / n, true); }
    std::string journal() const { return file("journal-" + z.now().name() + ".csv"); }
    void put(const std::string& n, const std::string& s) { write_file(Config{}, c.research("forward") / n, s); }
    void kill(const std::string& s) { write_file(Config{}, c.data() / "KILL_FORWARD", s); }
    void drop(size_t k, int64_t from, int64_t to) { std::erase_if(x.m[k], [&](const Candle& q) { return q.t >= from && q.t < to; }); }
    std::string state() const {  // what a crash must not change; seen.csv may hold a repeated row
        return journal() + "|" + file("BTCUSDT_1h.csv") + "|" + file("ETHUSDT_1h.csv") + "|" + file("events.csv") + "|" + file("decisions-" + z.now().name() + ".csv") + "|" + file("differences.log");
    }
};
static const Market& long_market() { static const Market m = few_hours(kSeal - 380, kF0 + 740, 21); return m; }
static Market until(int64_t day) { Market m = long_market(); for (auto& c : m) std::erase_if(c, [&](const Candle& k) { return k.t >= day * kDay; }); return m; }

static void forward_steps() {
    const Market m = until(kF0 + 40);
    Lab day_by_day("steps", m);
    for (int64_t d = kF0 - 3; d <= kF0 + 12; ++d) {
        const std::string text = day_by_day.paper_at(Lab::at(d));
        CHECK(has(text, "The forward test is running. Day " + std::to_string(std::max<int64_t>(0, d - kF0)) + " of 730. No conclusion yet.") && has(text, kUnpublished) && !has(text, "Many decisions") && !has(text, "Sharpe difference") && !has(text, " p = "));
    }
    const std::string journal = day_by_day.journal();
    CHECK(count(journal, "decision,") == 26 && count(journal, "value,") == 12 && count(journal, "fill,") > 0 && has(journal, "# f0 2027-01-05"));
    CHECK(count(day_by_day.file("decisions-freeze-1.csv"), ",on_time") == 26 && day_by_day.file("differences.log").empty());
    CHECK(has(verify(day_by_day.c, day_by_day.z), "bytes identical"));
    // The same functions as in the backtest: one run over the true prices gives the same lines.
    const Params p;
    CHECK(has(journal, run_rule(Rule::S, m, Prepared(m, kSeal - 380, kF0 + 11, p), p, {.first = kF0, .last = last_day(kF0), .f0 = kF0, .decide_to = kF0 + 12}).journal));

    // One late run gives the same trades; only the times differ.
    Lab late("late", m);
    const std::string text = late.paper_at(Lab::at(kF0 + 12));
    CHECK(late.journal() == journal && count(late.file("decisions-freeze-1.csv"), ",late") == 24 && has(text, "Many decisions were calculated afterwards by the frozen program."));
    Lab hour("hour", m);
    hour.paper_at(Lab::at(kF0, 4));                                           // before 00:05 nothing is decided
    CHECK(!has(hour.journal(), "decision,"));
    hour.paper_at(Lab::at(kF0, 5));
    CHECK(count(hour.journal(), "decision,") == 2 && !has(hour.journal(), "fill,") && count(hour.file("decisions-freeze-1.csv"), ",on_time") == 2);
    hour.paper_at(Lab::at(kF0 + 1, 60));                                      // 01:00 is late
    CHECK(count(hour.file("decisions-freeze-1.csv"), ",late") == 2);
    hour.paper_at(Lab::at(kF0 + 1, 61));
    CHECK(count(hour.file("decisions-freeze-1.csv"), ",late") == 2);          // each decision has one row

    // Failed requests change nothing, whichever fails.
    const std::string before = hour.state() + hour.file("seen.csv");
    for (int fail = 0; fail < 3; ++fail) {
        hour.x.clock = fail != 0; hour.x.coins = fail != 1; hour.x.second = fail != 2;
        CHECK(throws([&] { hour.paper_at(Lab::at(kF0 + 2)); }, fail ? "http 500" : "no server time") && hour.state() + hour.file("seen.csv") == before);
    }
    hour.x.clock = hour.x.coins = hour.x.second = true;
    const Lock held(hour.c);
    CHECK(throws([&] { hour.paper_at(Lab::at(kF0 + 2)); }, "another copy"));
}

// Kills the program after each write of one run, starts it again, and compares with a run without a crash.
static void crash_everywhere(const Lab& start, int64_t ms, int64_t later, const std::string& name, int stops) {
    Lab whole_run(start, name + " whole"), only_later(start, name + " later");
    only_later.paper_at(later);
    whole_run.paper_at(ms);
    const std::string once = whole_run.state();
    whole_run.paper_at(later);
    int crashed = 0;
    for (int stop = 1; stop < 40; ++stop) {
        Lab b(start, name + " crash");
        std::fflush(stdout);
        const pid_t child = fork();
        if (child == 0) {
            int n = 0;
            b.c.after_write = [&](const std::string&) { if (++n == stop) _exit(9); };
            try { b.paper_at(ms); } catch (const std::exception&) { _exit(3); }
            _exit(0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && (WEXITSTATUS(status) == 9 || WEXITSTATUS(status) == 0));
        if (WEXITSTATUS(status) == 0) break;
        ++crashed;
        Lab next(b, name + " next");
        b.paper_at(ms);
        CHECK(b.state() == once);                                              // at the same time
        // Or only at the next run. If the crash came before anything was recorded, that is as if the first run never was.
        const bool recorded = !next.file("events.csv").empty() || next.file("seen.csv") != start.file("seen.csv");
        const Lab& want = recorded ? whole_run : only_later;
        next.paper_at(later);
        CHECK(next.journal() == want.journal());
        CHECK(next.file("events.csv") == want.file("events.csv"));
        CHECK(next.file("BTCUSDT_1h.csv") == want.file("BTCUSDT_1h.csv") && next.file("ETHUSDT_1h.csv") == want.file("ETHUSDT_1h.csv"));
    }
    CHECK(crashed == stops);                                                   // two for each file: before and after the rename
}

static void forward_restart() {
    Lab a("restart", until(kF0 + 40));
    for (int64_t d = kF0 - 1; d <= kF0 + 4; ++d) a.paper_at(Lab::at(d));
    crash_everywhere(a, Lab::at(kF0 + 5), Lab::at(kF0 + 6), "normal", 14);
    Lab k(a, "restart kill");
    k.kill("I lost interest, sorry\nsecond line\n");
    crash_everywhere(k, Lab::at(kF0 + 9), Lab::at(kF0 + 10), "kill", 16);
    Lab l(a, "restart loss");
    l.drop(1, (kF0 + 5) * kDay, (kF0 + 40) * kDay);
    l.paper_at(Lab::at(kF0 + 6));
    crash_everywhere(l, Lab::at(kF0 + 14), Lab::at(kF0 + 15), "loss", 10);
}

static void forward_kill() {
    Lab a("kill", until(kF0 + 40));
    a.kill("too early\n");
    a.x.now = Lab::at(kF0 - 1);
    const std::string none = a.state();
    CHECK(throws([&] { paper(a.c, a.z); }, "KILL NOT RECORDED: the test begins on 2027-01-05") && a.state() == none && a.file("seen.csv").empty());
    fs::remove(a.c.data() / "KILL_FORWARD");
    write_file(Config{}, a.c.root / "data" / "KILL", "stop the recorder\n");  // another program's file has no effect
    for (int64_t d = kF0; d <= kF0 + 3; ++d) a.paper_at(Lab::at(d));
    CHECK(a.file("events.csv").empty());
    Lab free(a, "kill free");
    for (const char* empty : {"", "\n", "  \nreason in line two\n"}) {
        a.kill(empty);
        const std::string s = a.state();
        CHECK(throws([&] { a.paper_at(Lab::at(kF0 + 4)); }, "must give the reason") && a.state() == s);
    }
    a.kill("a pause, then no more\n");
    a.x.clock = false;
    CHECK(throws([&] { a.paper_at(Lab::at(kF0 + 9)); }, "KILL NOT RECORDED") && a.file("events.csv").empty());
    a.x.clock = true;
    a.x.coins = false;                                                         // a failed download does not delay it
    CHECK(throws([&] { a.paper_at(Lab::at(kF0 + 9)); }, "http 500") && a.file("events.csv") == "kill," + std::to_string(Lab::at(kF0 + 9)) + "," + date(kF0 + 10) + ",a pause, then no more\n");
    a.x.coins = true;
    fs::remove(a.c.data() / "KILL_FORWARD");                                   // too late to take it back
    const std::string open = (a.paper_at(Lab::at(kF0 + 9, 20)), a.report_at(Lab::at(kF0 + 9, 30)));
    CHECK(has(open, "stopped by hand after 9 of 730 days. It counts as failed. Reason given: a pause, then no more.") && has(open, "not complete yet") && a.file("verdict-freeze-1.txt").empty());
    CHECK(has(a.paper_at(Lab::at(kF0 + 13)), "ended after 10 of 730 days"));
    free.paper_at(Lab::at(kF0 + 13));
    const std::string j = a.journal();
    CHECK(free.journal().starts_with(j) && count(j, "decision,") == 20 && count(j, "value,") == 10 && !has(j, date(kF0 + 10)));  // the pause changed no trade
    const int calls = a.x.calls;
    a.paper_at(Lab::at(kF0 + 14));
    CHECK(a.x.calls == calls + 1 && a.journal() == j);                         // finished: no more downloads
    const std::string r = a.report_at(Lab::at(kF0 + 14));
    CHECK(has(a.file("verdict-freeze-1.txt"), "verdict: FAIL") && has(r, "full claim: The forward test was stopped by hand after 10 of 730 days. It counts as failed. Reason given: a pause, then no more.") && has(r, "Net return and largest fall") && !has(r, "p = "));
}

static void forward_data() {
    // 01:59:59.5, and the answer already holds the 02:00 candle.
    Lab a("hour change", until(kF0 + 40));
    a.paper_at(Lab::at(kF0));
    a.x.delay = 800;
    a.paper_at((kF0 * kDay) + 2 * kHour - 500);
    CHECK(!has(a.file("BTCUSDT_1h.csv"), std::to_string(kF0 * kDay + kHour) + ",") && a.file("seen.csv").ends_with(std::to_string(kF0 * kDay + kHour) + "\n"));
    a.x.delay = 300;
    a.paper_at(Lab::at(kF0 + 1));
    CHECK(has(a.file("BTCUSDT_1h.csv"), std::to_string(kF0 * kDay + kHour) + ",") && a.file("differences.log").empty());
    for (const auto& l : split(a.journal(), '\n')) if (l.starts_with("fill,")) CHECK(split(l, ',')[3] == std::to_string(kF0 * kDay + kHour));

    // Changed and late candles: ours stay, and the difference is logged.
    Lab b(a, "changes");
    const std::string stored = b.file("ETHUSDT_1h.csv");
    for (Candle& k : b.x.m[1]) if (k.t == kF0 * kDay + 8 * kHour) k.close += 5;
    b.paper_at(Lab::at(kF0 + 2));
    CHECK(b.file("ETHUSDT_1h.csv").starts_with(stored) && has(b.file("differences.log"), "was changed by the exchange, ours is kept") && count(b.file("differences.log"), "\n") == 1);
    b.paper_at(Lab::at(kF0 + 2, 20));
    CHECK(count(b.file("differences.log"), "\n") == 1);                        // noted once
    Lab gap(a, "late candle");
    const Market full = gap.x.m;
    gap.drop(0, (kF0 + 1) * kDay + kHour, (kF0 + 1) * kDay + 9 * kHour);
    gap.paper_at(Lab::at(kF0 + 2));
    gap.x.m = full;                                                            // the exchange adds them afterwards
    gap.paper_at(Lab::at(kF0 + 3));
    CHECK(count(gap.file("differences.log"), "came too late, not used") == 3 && !has(gap.file("BTCUSDT_1h.csv"), std::to_string((kF0 + 1) * kDay + kHour) + ","));
    CHECK(has(verify(gap.c, gap.z), "bytes identical"));

    // An outage: the decision waits for both coins and is late, the fill moves.
    Lab o(a, "outage");
    o.drop(0, (kF0 + 2) * kDay, (kF0 + 2) * kDay + 8 * kHour);
    o.drop(1, (kF0 + 2) * kDay, (kF0 + 2) * kDay + 8 * kHour);
    o.paper_at(Lab::at(kF0 + 2));
    CHECK(!has(o.journal(), "decision," + date(kF0 + 2)));
    o.paper_at(Lab::at(kF0 + 2, 500));
    CHECK(has(o.journal(), "decision," + date(kF0 + 2)) && count(o.file("decisions-freeze-1.csv"), ",late") == 2);

    // Data loss: exactly 168 hours are allowed, for one coin as for both.
    const int64_t stop = (kF0 + 3) * kDay;
    for (int64_t extra : {0, 1}) {
        Lab l(a, "loss");
        l.x.m[0] = until(kF0 + 40)[0];
        Candle again = candle(0, 0, 500 * U, 500 * U);
        again.t = stop + (168 + extra) * kHour;                                // last candle 23:00, so T is 168 hours after midnight
        l.drop(1, stop, INT64_MAX);
        l.x.m[1].push_back(again);
        for (int64_t h = 1; h < 24 * 5; ++h) { again.t += kHour; l.x.m[1].push_back(again); }
        l.paper_at(Lab::at(kF0 + 3));
        CHECK(l.file("events.csv").empty());
        l.paper_at(Lab::at(kF0 + 12));
        if (!extra) { CHECK(l.file("events.csv").empty()); continue; }
        CHECK(l.file("events.csv") == "data_loss," + std::to_string(Lab::at(kF0 + 12)) + "," + date(kF0 + 10) + ",ETHUSDT\n");
        const std::string r = l.report_at(Lab::at(kF0 + 12));
        CHECK(has(r, "full claim: The forward test ended after 11 of 730 days because market data was missing for more than 7 days. It has no verdict.") && has(l.file("verdict-freeze-1.txt"), "verdict: NO VERDICT"));
        CHECK(count(l.journal(), "value,") == 11);
    }
    // One coin stops for good: the last day is the last one known to be complete; a decision for the next day stays.
    Lab l(a, "loss for good");
    l.drop(1, stop + 2 * kHour, INT64_MAX);
    l.paper_at(Lab::at(kF0 + 3));
    CHECK(count(l.journal(), "decision,") == 8);
    l.paper_at(Lab::at(kF0 + 13));
    CHECK(has(l.file("events.csv"), "," + date(kF0 + 2) + ",ETHUSDT") && count(l.journal(), "decision,") == 8 && count(l.journal(), "value,") == 3);
    CHECK(has(l.report_at(Lab::at(kF0 + 13)), "ended after 3 of 730 days because market data"));
    // Not running the program is not data loss, and a stored journal is never replaced.
    Lab pause(a, "pause");
    pause.paper_at(Lab::at(kF0 + 30));
    CHECK(pause.file("events.csv").empty());
    std::string j = pause.journal();
    j[j.size() - 3] = j[j.size() - 3] == '1' ? '2' : '1';
    pause.put("journal-freeze-1.csv", j);
    CHECK(throws([&] { pause.paper_at(Lab::at(kF0 + 31)); }, "does not continue") && pause.journal() == j);
    CHECK(throws([&] { verify(pause.c, pause.z); }, "differs from the stored candles at byte") && throws([&] { pause.report_at(Lab::at(kF0 + 31)); }, "journal differs"));

    // Seal: closes of the sealed days are in the candle files only, except in the decision for F0.
    std::set<std::string> secret;
    const Closes c = daily_closes(a.x.m, kSeal - 380, kF0);
    for (int64_t d = kSeal; d < kF0; ++d) for (int64_t v : c.at(d)) { secret.insert(std::to_string(v)); secret.insert(money(v)); }
    std::string open = a.report_at(Lab::at(kF0 + 1)) + a.file("report-freeze-1.txt") + a.file("decisions-freeze-1.csv") + a.file("differences.log") + read_file(a.c.research("run_log.csv")), journal = a.journal();
    int found = 0;
    for (const auto& line : split(journal, '\n')) if (!line.starts_with("decision," + date(kF0))) open += line + '\n';
    for (const auto& s : secret) found += has(open, s);
    CHECK(found == 0 && secret.size() == 4u * static_cast<size_t>(kF0 - kSeal));
    for (int64_t d = kSeal; d < kF0; ++d) CHECK(!has(journal, date(d)));
}

static void forward_reports() {
    Lab a("reports", long_market());
    const auto claim = [](const std::string& s) { return field(s, "full claim: "); };
    CHECK(has(claim(a.report_at(Lab::at(kF0 - 2))), "The forward test is running. Day 0 of 730."));
    a.paper_at(Lab::at(kF0));
    a.paper_at(Lab::at(kF0 + 10));
    CHECK(has(claim(a.report_at(Lab::at(kF0 + 41))), "The forward test is running. Day 10 of 730. No conclusion yet."));                  // 31 days
    CHECK(has(claim(a.report_at(Lab::at(kF0 + 42))), "The forward test has had no update since " + date(kF0 + 10) + ". Day 10 of 730. No conclusion."));  // 32 days
    CHECK(has(claim(a.report_at(Lab::at(kF0 + 759))), "no update since") && a.file("verdict-freeze-1.txt").empty() && !has(a.file("report-freeze-1.txt"), "p = "));
    {
        Lab b(a, "abandoned");
        const std::string r = b.report_at(Lab::at(kF0 + 760, 0));
        CHECK(has(claim(r), "The forward test was abandoned. Last update: day 10 of 730. It counts as failed.") && has(b.file("verdict-freeze-1.txt"), "verdict: FAIL"));
        CHECK(b.report_at(Lab::at(kF0 + 770)) != r && has(b.file("verdict-freeze-1.txt"), "server time " + date(kF0 + 760)));             // written once
    }
    {   // without the server time there is no report, unless the source is closed and a notice proves it
        Lab b(a, "closed");
        b.x.clock = false;
        b.c.clock_ms = [] { return Lab::at(kF0 + 20); };
        const std::string notice = "We close.\n", ok = "closed " + date(kF0 + 12) + "\nevidence https://example.invalid/notice\nnotice_sha256 " + sha256(notice) + "\n";
        const auto refused = [&](const std::string& why) { return throws([&] { report(b.c, b.z); }, why) && b.file("verdict-freeze-1.txt").empty(); };
        CHECK(refused("no server time, so no report"));
        b.put("source_closed.txt", ok);
        CHECK(refused("no evidence"));
        b.put("source_closed_notice.txt", notice + " ");
        CHECK(refused("hash of the notice"));
        b.put("source_closed_notice.txt", notice);
        b.put("source_closed.txt", "closed " + date(kF0 + 9) + ok.substr(ok.find('\n')));
        CHECK(refused("answered after the closing date"));
        b.put("source_closed.txt", ok);
        Lab online(b, "closed online"), old(b, "closed old clock");
        const std::string r = report(b.c, b.z);
        CHECK(has(r, "time from local clock") && has(r, "server time " + date(kF0 + 20)) && has(claim(r), "The forward test ended after 10 of 730 days because the data source closed. It has no verdict."));
        CHECK(has(b.file("verdict-freeze-1.txt"), "time from local clock") && has(b.file("verdict-freeze-1.txt"), "verdict: NO VERDICT"));
        online.x.clock = true;
        CHECK(!has(online.report_at(Lab::at(kF0 + 21)), "time from local clock") && has(online.file("verdict-freeze-1.txt"), "NO VERDICT"));
        old.put("source_closed.txt", "closed " + date(kF0 + 10) + ok.substr(ok.find('\n')));
        old.c.clock_ms = [] { return int64_t{5}; };                            // a clock that is behind: the last server time counts
        CHECK(has(report(old.c, old.z), "server time " + date(kF0 + 10)));
        Lab wrong(a, "closed wrong");                                          // not accepted, but the server answers: the usual table
        wrong.put("source_closed.txt", "closed " + date(kF0 + 12) + "\n");
        const std::string w = wrong.report_at(Lab::at(kF0 + 20));
        CHECK(has(w, "source_closed.txt is not accepted: no evidence") && has(claim(w), "is running"));
    }

    CHECK(has(a.paper_at(Lab::at(kF0 + 730)), "ended after 730 of 730 days") && !has(a.file("report-freeze-1.txt"), "Sharpe difference") && !has(a.file("report-freeze-1.txt"), "verdict: "));
    a.kill("after the end\n");
    a.paper_at(Lab::at(kF0 + 731));
    CHECK(a.file("events.csv").empty() && count(a.journal(), "value,") == 730 && count(a.journal(), "decision,") == 1460);                // complete: the kill is ignored
    Lab last_day_kill("kill on the last day", long_market());
    last_day_kill.kill("too late\n");
    last_day_kill.paper_at(Lab::at(kF0 + 729));
    CHECK(last_day_kill.file("events.csv").empty());
    {   // all 730 days stored, first report on day 760: abandoned, never a pass
        Lab b(a, "day 760");
        b.put("could-not-finish-freeze-1.txt", "a placeholder\n");
        CHECK(has(claim(b.report_at(Lab::at(kF0 + 760, 0))), "The forward test was abandoned. Last update: day 730 of 730. It counts as failed.") && has(b.file("verdict-freeze-1.txt"), "verdict: FAIL") && !has(b.file("verdict-freeze-1.txt"), "p = "));
    }
    const std::string done = a.report_at(Lab::at(kF0 + 759, 1439)), stored = a.file("verdict-freeze-1.txt"), verdict = field(stored, "verdict: ");
    CHECK(has(stored, "limit 0.04") && count(stored, "\nlookbacks ") == 3 && count(stored, "S as specified") == 1 && has(stored, "fragile: ") && has(done, "counting verdict: " + verdict + " (freeze-1)"));
    CHECK(claim(done).starts_with(field(stored, "claim: ")) && has(claim(done), "On 730 ") && has(claim(done), "90% interval") && has(claim(done), "Many decisions were calculated afterwards") && has(claim(done), kUnpublished) && !has(claim(done), "was corrected"));
    CHECK(has(stored, "server time " + date(kF0 + 759)) && (a.report_at(Lab::at(kF0 + 900)), a.file("verdict-freeze-1.txt") == stored));  // stays
    // Rows on the forward days: the shifted days end one day earlier, and nothing sealed is needed.
    const Run r = run_rule(Rule::H, a.x.m, Prepared(a.x.m, a.c.first_day, last_day(kF0) - 1, variants()[14].p), variants()[14].p, {.first = kF0, .last = last_day(kF0) - 1, .f0 = kF0});
    CHECK(r.days.size() == 729 && variants()[14].p.shift_hours == 8);

    // A corrected program after F0: the least favourable verdict counts, all versions are listed.
    a.z = frozen({freeze(1, kF0 - 8, "first"), freeze(2, kF0 - 2, "typing error"), freeze(3, kF0 + 100, "wrong rounding")}, 2);
    fs::remove(a.c.research("forward") / "verdict-freeze-1.txt");
    fs::remove(a.c.data() / "KILL_FORWARD");
    a.put("decisions-freeze-1.csv", "");
    const auto v2 = [&](const std::string& v) { a.put("verdict-freeze-2.txt", "verdict: " + v + "\nnet return of S: 3.00%\nclaim: claim of two.\n"); };
    const auto v3 = [&](const std::string& v) { a.put("verdict-freeze-3.txt", "verdict: " + v + "\nnet return of S: 4.00%\nclaim: claim of three.\n"); };
    const auto go = [&] { return claim(a.report_at(Lab::at(kF0 + 800))); };
    a.put("report-freeze-2.txt", "net return of S: 3.00%\n");
    v3("PASS");
    CHECK(go().starts_with("The 730 days are complete, but the verdict of program version(s) freeze-2 is still missing. No conclusion yet."));  // freeze-1 does not count
    v3("FAIL");
    CHECK(go().starts_with("claim of three. The verdict of program version(s) freeze-2 is missing."));                                     // one FAIL is final at once
    v3("PASS");
    a.put("could-not-finish-freeze-2.txt", "it stopped on day 300\n");
    CHECK(go().starts_with("claim of three. The rules were not published") && has(go(), "could not finish: it stopped on day 300"));
    v2("NOT VALID");
    const std::string text = go();
    CHECK(text.starts_with("claim of two.") && has(text, " The program was corrected 1 times after the start. The least favourable verdict counts. All versions: freeze-2, " + date(kF0 - 2) + ", typing error, net return of S 3.00%, NOT VALID; freeze-3, " + date(kF0 + 100) + ", wrong rounding, net return of S "));
    CHECK(!has(text, "freeze-1,"));
    v2("PASS");
    CHECK(go().starts_with("claim of three."));                                                                                             // equal: the newest
    a.z.at = 0;
    CHECK(throws([&] { a.report_at(Lab::at(kF0 + 800)); }, "does not count"));
}

static void forward_correction() {  // freeze-2 after F0 continues with the same candles
    Lab a("correction", until(kF0 + 40));
    for (int64_t d = kF0; d <= kF0 + 5; ++d) a.paper_at(Lab::at(d));
    const std::string journal = a.journal(), old = a.file("decisions-freeze-1.csv");
    // Decisions that the first program wrote differently do not count as on time.
    std::string changed;
    for (const auto& row : split(old, '\n')) { const auto v = split(row, ','); changed += (v[0] == date(kF0 + 2) ? v[0] + ',' + v[1] + ",7," + v[3] + ',' + v[4] : row) + '\n'; }
    a.put("decisions-freeze-1.csv", changed);
    a.z = frozen({freeze(1, kF0 - 8, "first"), freeze(2, kF0 + 5, "wrong rounding")}, 1);
    const std::string text = a.paper_at(Lab::at(kF0 + 6));
    CHECK(a.journal().starts_with(journal) && a.file("journal-freeze-1.csv") == journal && a.file("decisions-freeze-1.csv") == changed && !has(a.journal(), "freeze"));
    const std::string now = a.file("decisions-freeze-2.csv");
    CHECK(count(now, ",late") == 2 && count(now, ",on_time") == 12 && has(now, date(kF0 + 3) + ",BTCUSDT,") && has(now, "," + std::to_string(Lab::at(kF0 + 3)) + ",on_time"));
    CHECK(has(text, "The program was corrected 1 times after the start.") && has(text, "freeze-1, " + date(kF0 - 8) + ", first version, net return of S ") && has(text, "no verdict yet"));
}

// ---------------------------------------------------------------- issues 32 to 41 of the validation

template <class F> static void crash_at(Lab& a, const std::string& file, F&& f) {  // the program dies right after this file is stored
    std::fflush(stdout);
    if (const pid_t child = fork(); child == 0) { a.c.after_write = [&](const std::string& s) { if (s == file) _exit(9); }; try { f(); } catch (const std::exception&) { _exit(3); } _exit(0); }
    else { int status = 0; waitpid(child, &status, 0); CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 9); }
}
static Market calm(int64_t first, int64_t last) {
    Market m;
    PerCoin<int64_t> px{10'000 * U, 500 * U};
    for (int64_t d = first; d <= last; ++d)
        for (int64_t h : {0, 1, 2, 8, 16, 23})
            for (size_t k = 0; k < kCoins; ++k) { const int64_t open = px[k]; px[k] = mul_div(px[k], 100'040 + ((d + h) % 2 ? 3 : -3), 100'000); m[k].push_back(candle(d, h, open, px[k])); }
    return m;
}

static void heavy_coin() {  // 32: S holds more than half in one coin
    Market m = calm(0, 519);
    for (auto& x : m[0]) if (x.t >= 402 * kDay) { x.open *= 3; x.high *= 3; x.low *= 3; x.close *= 3; }  // Bitcoin triples while S holds it
    Params wide;                                                               // a band so wide that S does not sell
    wide.band = 100'000;
    const Prepared x(m, 0, 519, wide);
    const Table t = evaluate(m, x, wide, {.first = 400, .last = 519});
    CHECK(t.s[0] > 600'000 && t.s[1] < 300'000 && t.valid && !t.of(Rule::M).fills.empty());
    CHECK(run_rule(Rule::M, m, x, wide, {.first = 400, .last = 519}, {600'000, 400'000}).average_weight()[0] > 590'000);
    CHECK(throws([&] { run_rule(Rule::M, m, x, wide, {.first = 400, .last = 519}, {600'000, 400'001}); }, "above 100%"));

    Lab a("calm", calm(kSeal - 380, kF0 + 20));
    for (int64_t d = kF0; d <= kF0 + 4; ++d) CHECK(has(a.paper_at(Lab::at(d)), "Day " + std::to_string(d - kF0) + " of 730"));
    CHECK(number(split(split(field(a.file("report-freeze-1.txt"), "average weight in ppm: S "), ',')[0], ' ')[0]) > 500'000);
    a.kill("stop\n");
    Lab b(a, "calm without M");
    a.paper_at(Lab::at(kF0 + 4, 20));
    a.paper_at(Lab::at(kF0 + 6));
    CHECK(has(a.report_at(Lab::at(kF0 + 6)), "stopped by hand after 5 of 730 days") && has(a.file("verdict-freeze-1.txt"), "verdict: FAIL"));
    b.c.before_m = [] { throw std::runtime_error("trend: some reason"); };     // M never blocks a report or an ending
    CHECK(has(b.paper_at(Lab::at(kF0 + 4, 20)), "The constant mix could not be calculated: trend: some reason"));
    b.paper_at(Lab::at(kF0 + 6));
    const std::string r = field(b.report_at(Lab::at(kF0 + 6)), "full claim: ");
    CHECK(has(r, "It counts as failed.") && has(r, "The constant mix could not be calculated") && !has(r, "for the mix") && has(b.file("verdict-freeze-1.txt"), "verdict: FAIL"));
}

static void interrupted_ending() {  // 33, 38
    Lab a("interrupted", until(kF0 + 40));
    for (int64_t d = kF0; d <= kF0 + 3; ++d) a.paper_at(Lab::at(d));
    const Market full = a.x.m;
    a.drop(1, (kF0 + 3) * kDay + 2 * kHour, INT64_MAX);
    Lab whole_run(a, "interrupted whole");
    whole_run.paper_at(Lab::at(kF0 + 11));
    CHECK(whole_run.file("events.csv").starts_with("data_loss," + std::to_string(Lab::at(kF0 + 11))));
    crash_at(a, "seen.csv", [&] { a.paper_at(Lab::at(kF0 + 11)); });
    CHECK(a.file("events.csv").empty());
    for (int way = 0; way < 4; ++way) {
        Lab b(a, "interrupted next");
        if (way == 1) b.kill("I want to stop\n");
        if (way == 2) b.x.m = full;                                            // the exchange adds the missing hours
        if (way == 3) CHECK(has(b.report_at(Lab::at(kF0 + 12)), "because market data was missing"));  // the report knows it, too
        b.paper_at(Lab::at(kF0 + 12));
        CHECK(b.file("events.csv") == whole_run.file("events.csv") && b.journal() == whole_run.journal() && b.file("ETHUSDT_1h.csv") == whole_run.file("ETHUSDT_1h.csv"));
        CHECK(has(b.report_at(Lab::at(kF0 + 12)), "counting verdict: NO VERDICT"));
    }
    Lab c(a, "interrupted offline");                                           // also if the next download fails
    c.x.coins = false;
    c.kill("stop\n");
    c.paper_at(Lab::at(kF0 + 12));
    CHECK(c.file("events.csv") == whole_run.file("events.csv"));

    // A decision that the journal held at 00:10 was written at 00:10.
    Lab d("on time", until(kF0 + 40));
    d.paper_at(Lab::at(kF0 - 1));
    crash_at(d, "journal-freeze-1.csv", [&] { d.paper_at(Lab::at(kF0)); });
    Lab e(d, "on time again");
    d.paper_at(Lab::at(kF0, 70));
    CHECK(count(d.file("decisions-freeze-1.csv"), "," + std::to_string(Lab::at(kF0)) + ",on_time\n") == 2 && !has(d.file("decisions-freeze-1.csv"), "late"));
    for (const char* file : {"seen.csv", "run_log.csv"}) {                     // a second crash does not change that
        Lab g(e, "on time, second crash");
        crash_at(g, file, [&] { g.paper_at(Lab::at(kF0, 70)); });
        g.paper_at(Lab::at(kF0, 90));
        CHECK(g.file("decisions-freeze-1.csv") == d.file("decisions-freeze-1.csv"));
    }
    Lab f("not yet written", until(kF0 + 40));                                 // but a crash before the journal: late
    f.paper_at(Lab::at(kF0 - 1));
    crash_at(f, "seen.csv", [&] { f.paper_at(Lab::at(kF0)); });
    f.paper_at(Lab::at(kF0, 70));
    CHECK(count(f.file("decisions-freeze-1.csv"), "," + std::to_string(Lab::at(kF0, 70)) + ",late\n") == 2);
}

static void missing_days() {  // 37
    Lab a("no data", until(kF0 + 40));
    a.drop(0, (kF0 + 2) * kDay, (kF0 + 3) * kDay);
    a.drop(0, (kF0 - 4) * kDay, (kF0 - 3) * kDay);                             // before the test: not an evaluated day
    a.drop(1, (kF0 - 4) * kDay, (kF0 - 3) * kDay);
    const std::string text = a.paper_at(Lab::at(kF0 + 5));
    CHECK(has(text, "no data on evaluated days (close carried forward): 1 days BTC, 0 days ETH") && has(text, "no data (close carried forward): 0 days BTC, 0 days ETH"));
}

static void missing_results() {  // 34, 36, 41
    const Folder f("missing");
    Config c;
    c.root = f.dir;
    const Frozen z = frozen({freeze(1, kF0 - 8, "first"), freeze(2, kF0 + 5, "wrong rounding")}, 1);
    const auto result = [](const char* v) { return std::string("verdict: ") + v + "\nnet return of S: 1.00%\nclaim: claim of two.\n"; };
    const auto claim = [&](const char* v) { return historical_claim(c, z, result(v)); };
    CHECK(has(claim("PASS"), "full claim: claim of two. All versions: freeze-1, no result, first version"));   // never run
    write_file(c, c.research("run_log.csv"), "utc,command,freeze,head_commit\n2026-12-29 05:00:00,historical,freeze-1,head\n");
    CHECK(has(claim("PASS"), "full claim: There is no final claim: the historical result of freeze-1 is in the run log, but its file is missing.") && !has(claim("PASS"), "claim of two."));
    CHECK(has(claim("FAIL"), "full claim: claim of two. The historical result of freeze-1 is missing.") && has(claim("FAIL"), "This test was run 2 times"));
    write_file(c, c.research("could-not-finish-historical-freeze-1.txt"), "out of memory\n");
    CHECK(has(claim("PASS"), "full claim: claim of two. This test was run 2 times") && has(claim("PASS"), "freeze-1, could not finish: out of memory, first version"));
    write_file(c, c.research("historical-freeze-1.txt"), "verdict: NOT VALID\nnet return of S: 1.00%\nclaim: claim of one.\n");
    CHECK(has(claim("PASS"), "counting verdict: NOT VALID (freeze-1)\nfull claim: claim of one."));
    write_file(c, c.research("run_log.csv"), "utc,command,freeze,head_commit\n2026-12-29 05:00:00,historical,freeze-12,head\n");
    fs::remove(c.research("historical-freeze-1.txt"));
    fs::remove(c.research("could-not-finish-historical-freeze-1.txt"));
    CHECK(has(claim("PASS"), "full claim: claim of two. All versions"));       // freeze-12 is not freeze-1

    CHECK(is_fragile({{"", 0, 0, true, 5}}) && !is_fragile({{"", 0, 0, true, 4}}) && !is_fragile({{"", 0, 0, false, 19}}));
    CHECK(is_fragile({{"", 0, 0, true, 0}, {"", 0, 0, false, 0}}) && is_fragile({{"", 0, 0, true, 0}, {"", 0, 0, true, 5}}) && !is_fragile({{"", 0, 0, true, 4}, {"", 0, 0, true, 4}}) && !is_fragile({{"", 0, 0, false, 0}, {"", 0, 0, false, 0}}));

    // A data loss ends the test for every version. Only a FAIL counts before it.
    Lab a("loss and versions", until(kF0 + 40));
    a.paper_at(Lab::at(kF0 + 3));
    a.drop(1, (kF0 + 3) * kDay + 2 * kHour, INT64_MAX);
    a.z = z;
    a.paper_at(Lab::at(kF0 + 13));
    const auto now = [&] { return field(a.report_at(Lab::at(kF0 + 13)), "full claim: "); };
    const std::string loss = "The forward test ended after 3 of 730 days because market data was missing for more than 7 days. It has no verdict.";
    CHECK(now().starts_with(loss) && has(now(), " The verdict of program version(s) freeze-1 is missing."));
    for (const char* v : {"PASS", "INCONCLUSIVE", "NOT VALID"}) { a.put("verdict-freeze-1.txt", std::string("verdict: ") + v + "\nclaim: other.\n"); CHECK(now().starts_with(loss) && !has(now(), "is missing.")); }
    a.put("verdict-freeze-2.txt", "verdict: PASS\nclaim: other.\n");
    CHECK(now().starts_with(loss));
    a.put("verdict-freeze-1.txt", "verdict: FAIL\nclaim: a failure.\n");
    CHECK(now().starts_with("a failure."));
}

// ---------------------------------------------------------------- 39: cases that no test saw before

static Market noise(int64_t first, int64_t last, uint64_t seed) {
    std::mt19937_64 g(seed);
    Market m;
    PerCoin<int64_t> px{10'000 * U, 500 * U};
    for (int64_t d = first; d <= last; ++d)
        for (int64_t h : {0, 1, 2, 8, 9, 10, 16, 17, 18, 23})
            for (size_t k = 0; k < kCoins; ++k) { const int64_t open = px[k]; px[k] = mul_div(px[k], 10'000 + static_cast<int64_t>(g() % 241) - 120, 10'000); m[k].push_back(candle(d, h, open, px[k])); }
    return m;
}

static void account_details() {
    Params free;
    free.fee = 0; free.slip = 0;
    // Two orders in the same hour: the sale comes first and pays for the purchase, although Bitcoin is first in the list.
    Market flat;
    for (int64_t d = 0; d < 12; ++d) for (int64_t h : {0, 1, 9, 17, 23}) { flat[0].push_back(candle(d, h, 100 * U, 100 * U)); flat[1].push_back(candle(d, h, 10 * U, 10 * U)); }
    const Closes c = daily_closes(flat, 0, 11);
    const Run swap = simulate(flat, c, free, {.first = 1, .last = 2, .max_weight = {kPpm, kPpm}}, [](int64_t day) { Target t; t.w = day ? PerCoin<int64_t>{kPpm, 0} : PerCoin<int64_t>{0, kPpm}; t.votes = {1, 1}; return t; });
    CHECK(swap.fills.size() == 3 && swap.fills[1].coin == 1 && swap.fills[1].qty < 0 && swap.fills[2].coin == 0 && swap.fills[2].qty == 100 * U && swap.cancelled == 0);
    CHECK(swap.days[0].weight[1] == kPpm && swap.days[1].weight[0] == kPpm);   // all in one coin is exactly 100%
    // The fill hour moves with the start of the day.
    for (int64_t shift : {0, 8, 16}) {
        Params p;
        p.shift_hours = shift;
        const Run r = simulate(flat, daily_closes(flat, 0, 10, shift), p, {.first = 3, .last = 3}, fixed({300'000, 0}));
        CHECK(r.fills.size() == 1 && r.fills[0].t == 3 * kDay + (shift + 1) * kHour);
    }
    // M buys less than 10 USDT when cash is short; the others do not.
    const Candle at = candle(0, 1, 100 * U, 100 * U, 1'000 * U);
    Fill f{};
    Account m{5 * U, {}}, s{5 * U, {}}, big{1'000 * U, {}};
    CHECK(fill(m, 0, U, at, 100, Params{}, f, true) && f.value + f.fee <= 5 * U && f.value > 49 * U / 10 && !fill(s, 0, U, at, 100, Params{}, f));
    CHECK(fill(big, 0, 2 * U, at, 100, Params{}, f) && near(f.share, 200.02 / 100'000, 1e-12));  // share of the traded value of the candle

    // A new vote that needs no order counts as carried out: a later move inside the band does not trade.
    Market up;
    for (int64_t d = 0; d < 10; ++d) { const int64_t px = d < 5 ? 100 * U : 108 * U; up[0].push_back(candle(d, 1, px, px)); up[1].push_back(candle(d, 1, 10 * U, 10 * U)); }
    const auto votes = [](int64_t w5, int64_t w6) { return [=](int64_t day) { Target t; t.w = {day < 3 ? w5 : w6, 0}; t.votes = {day < 3 ? 5 : 6, 0}; return t; }; };
    CHECK(simulate(up, daily_closes(up, 0, 9), free, {.first = 1, .last = 9}, votes(200'000, 200'000)).fills.size() == 1);
    // A cancelled next-day order is tried again, also inside the band.
    Market gap = falling(12);
    std::erase_if(gap[0], [](const Candle& k) { return k.t / kDay == 5; });
    Params next;
    next.first_hour = 25;
    const Run n = simulate(gap, daily_closes(gap, 0, 11), next, {.first = 1, .last = 10}, votes(205'000, 206'000));
    CHECK(n.cancelled == 1 && !on(n, "cancel", 5).empty() && n.fills.size() == 2 && n.fills[0].day == 2 && n.fills[1].day == 7);
}

static void rule_details() {
    // The average rule needs a close above its average, not at it.
    Params p;
    CHECK(!signals(std::vector<int64_t>(400, 100 * U), p)[399].above200);
    const Market m = calm(0, 409);
    // The weight is a share of the models that exist, and a coin that is switched off is never bought.
    const Params seven = variants()[0].p, btc = variants()[16].p, eth = variants()[17].p;
    const Span s{.first = 400, .last = 409};
    CHECK(on(run_rule(Rule::S, m, Prepared(m, 0, 409, seven), seven, s), "decision", 400).find(",7,0,1000000,500000,0,") != std::string::npos);
    const auto coins = [&](Rule r, const Params& q) { PerCoin<int> n{}; for (const Fill& f : run_rule(r, m, Prepared(m, 0, 409, q), q, s).fills) ++n[f.coin]; return n; };
    for (Rule r : {Rule::S, Rule::V}) CHECK(coins(r, btc)[0] > 0 && coins(r, btc)[1] == 0 && coins(r, eth)[0] == 0 && coins(r, eth)[1] > 0);

    // The drawdown stop of S: set by run_rule for S only, stays in the later days, and is a failed condition.
    Market crash = calm(0, 419);
    for (auto& c : crash) for (auto& x : c) if (x.t >= 405 * kDay + 23 * kHour) for (int64_t* v : {&x.open, &x.high, &x.low, &x.close}) *v /= 100;
    const Prepared x(crash, 0, 419, p);
    const Span q{.first = 400, .last = 419};
    const Table t = evaluate(crash, x, p, q);
    CHECK(t.of(Rule::S).stopped == 405 && t.of(Rule::S).account.qty == (PerCoin<int64_t>{}) && has(table_text(t, p, true), "Drawdown stop of S on " + date(405)));
    for (Rule r : {Rule::M, Rule::V, Rule::H, Rule::B, Rule::A200}) CHECK(t.of(r).stopped == 0);
    const Final f = final_verdict(crash, x, q, t, kForwardLimit, true);
    CHECK(f.judgement.verdict == Verdict::Fail && has(joined(f.judgement.reasons), "the drawdown stop was triggered"));

    // The variants of section 8: name, changed settings.
    const std::vector<std::array<std::string, 3>> want{
        {"without 5 and 10", "lookbacks=5/10/20/", "lookbacks=20/"}, {"without 250 and 360", "/150/250/360,", "/150,"}, {"all times 0.8", "5/10/20/30/60/90/150/250/360", "4/8/16/24/48/72/120/200/288"},
        {"20%", "target_ppm=250000", "target_ppm=200000"}, {"30%", "target_ppm=250000", "target_ppm=300000"}, {"60 days", "window=90", "window=60"}, {"120 days", "window=90", "window=120"},
        {"none", "band_percent=20", "band_percent=-1"}, {"40%", "band_percent=20", "band_percent=40"}, {"pessimistic", ",slip_ppm=100,", ",slip_ppm=1000,"}, {"stress", ",slip_ppm=100,", ",slip_ppm=2000,"},
        {"d 00:00", "first_hour=1,", "first_hour=0,"}, {"d 02:00", "first_hour=1,", "first_hour=2,"}, {"d+1 01:00", "first_hour=1,", "first_hour=25,"}, {"08:00", "shift_hours=0", "shift_hours=8"}, {"16:00", "shift_hours=0", "shift_hours=16"},
        {"BTC only", "eth=1", "eth=0"}, {"ETH only", "btc=1", "btc=0"}, {"late fill +5000 ppm", "late_slip_ppm=0", "late_slip_ppm=5000"}};
    const auto all = variants();
    CHECK(all.size() == 19 && want.size() == 19);
    for (size_t i = 0; i < want.size(); ++i) {
        std::string spec = Params{}.spec();
        spec.replace(spec.find(want[i][1]), want[i][1].size(), want[i][2]);
        CHECK(all.at(i).name == want[i][0] && all.at(i).p.spec() == spec);
    }
}

static void statistics_details() {
    CHECK(measure(100, {100, 100, 90, 90, 100}).longest_drawdown == 2);        // a day at the old peak is not in a drawdown
    // The bootstrap again, written directly from section 7.2.
    std::mt19937_64 data(5);
    std::vector<double> a, b;
    for (int i = 0; i < 50; ++i) { a.push_back(static_cast<double>(data() % 1000) / 1e4 - 0.045); b.push_back(static_cast<double>(data() % 1000) / 1e4 - 0.05); }
    for (uint64_t block : {10, 20}) {
        const size_t reps = 200;
        std::mt19937_64 g(20261226 + block);
        std::vector<double> star;
        for (size_t rep = 0; rep < reps; ++rep) {
            std::vector<double> x, y;
            size_t i = g() % a.size();
            for (size_t day = 0; day < a.size(); ++day) { x.push_back(a[i]); y.push_back(b[i]); i = g() % block == 0 ? g() % a.size() : (i + 1) % a.size(); }
            star.push_back(sharpe(x) - sharpe(y));
        }
        const double d = sharpe(a) - sharpe(b);
        const auto exceed = std::count_if(star.begin(), star.end(), [&](double v) { return v - d >= d; });
        std::sort(star.begin(), star.end());
        const Boot r = bootstrap(a, {b}, block, reps)[0];
        CHECK(r.lo == star[9] && r.hi == star[190] && star[8] < star[9] && star[9] < star[10] && star[189] < star[190] && star[190] < star[191]);  // numbers 10 and 191 of 200
        CHECK(r.exceed == exceed && r.p == static_cast<double>(1 + exceed) / 201.0);
    }
    // The largest p of the three block lengths counts, also when it is the first.
    const Market m = noise(0, 419, 1);
    const Params p;
    const Prepared x(m, 0, 419, p);
    const Table t = evaluate(m, x, p, {.first = 400, .last = 419});
    const Intervals v = intervals(t, true);
    std::vector<double> ps;
    for (const auto& line : split(v.text, '\n')) if (line.starts_with("S - M")) ps.push_back(std::stod(line.substr(line.rfind(' '))));
    CHECK(ps.size() == 3 && ps[0] > ps[1] && ps[1] > ps[2] && near(v.worst.p, ps[0], 1e-6) && v.worst.block == 10);

    // Pessimistic costs: M must be comparable there, too, with weights calculated again.
    Market up = calm(0, 409);
    for (auto& k : up[0]) if (k.t >= 402 * kDay) for (int64_t* q : {&k.open, &k.high, &k.low, &k.close}) *q = *q / 1000 * 1172;
    const Prepared y(up, 0, 409, p);
    const Span s{.first = 400, .last = 409};
    Params costly;
    costly.slip = 1'000;
    const Table base = evaluate(up, y, p, s), worse = evaluate(up, y, costly, s);
    CHECK(base.valid && !worse.valid);
    const Final f = final_verdict(up, y, s, base, kForwardLimit, true);
    CHECK(f.judgement.reasons.size() == 1 && f.judgement.unmet.empty());       // nothing is said about M
    CHECK(has(f.text, fmt("D with pessimistic costs: %+.3f; ", whole(worse.of(Rule::S)).sharpe - whole(worse.of(Rule::M)).sharpe) + weights(worse)));

    // Result per year: 1 January belongs to the new year.
    Table years;
    Run& r = years.run[static_cast<size_t>(Rule::S)];
    r.start = 100 * U;
    for (const auto& [day, value] : {std::pair{day_of(2024, 12, 31), int64_t{110}}, {day_of(2025, 1, 1), 132}, {day_of(2025, 1, 2), 132}}) r.days.push_back({day, value * U, {}});
    CHECK(has(table_text(years, p, false), "\nresult per year      2024     2025\nS trend rule       10.00%   20.00%\n"));
}

static void file_details() {
    {   // the historical file ends before the seal, our own file begins after it
        Lab a("borders", until(kF0 + 10));
        a.paper_at(Lab::at(kF0));
        const std::string good = a.file("BTCUSDT_1h.csv");
        a.put("BTCUSDT_1h.csv", kKlineHeader + row_text(candle(kSeal - 1, 23, U, U)) + good.substr(std::string(kKlineHeader).size()));
        CHECK(throws([&] { a.paper_at(Lab::at(kF0 + 1)); }, "overlaps the historical file"));
        a.put("BTCUSDT_1h.csv", good);
        const fs::path history = a.folder.dir / kHistory[0];
        write_file(Config{}, history, read_file(history) + row_text(candle(kSeal, 0, U, U)));
        CHECK(throws([&] { a.paper_at(Lab::at(kF0 + 1)); }, "sealed") && throws([&] { run_past(a.c, "dev", a.z); }, "sealed"));
    }
    {   // answers that do not join what is stored, or are out of order
        const auto body = [](const std::vector<int64_t>& hours) { std::string s; for (int64_t h : hours) s += (s.empty() ? "[" : ",") + fmt("[%lld,\"1\",\"1\",\"1\",\"1\",\"1\",%lld,\"1\",1,\"1\",\"1\",\"0\"]", static_cast<long long>(h * kHour), static_cast<long long>((h + 1) * kHour - 1)); return s + "]"; };
        const Candles stored{candle(0, 5, U, U), candle(0, 6, U, U)};
        std::vector<std::vector<int64_t>> pages;
        Config c;
        size_t at = 0;
        c.get = [&](const std::string&) { return HttpResponse{200, "", body(pages.at(at++))}; };
        const auto go = [&](std::vector<std::vector<int64_t>> v) { pages = std::move(v); at = 0; return download(c, 0, stored).size(); };
        CHECK(go({{5, 6, 7}}) == 3 && go({{6, 8}}) == 2);                      // a gap inside one answer is believed
        CHECK(throws([&] { go({{7, 8}}); }, "does not join"));
        CHECK(throws([&] { go({{5, 7, 6}}); }, "out of order") && throws([&] { go({{5, 6, 6}}); }, "out of order") && throws([&] { go({{4, 5, 6}}); }, "out of order"));
        std::vector<int64_t> full;
        for (int64_t h = 5; h < 5 + kPage; ++h) full.push_back(h);
        CHECK(go({full, {full.back(), full.back() + 1}}) == static_cast<size_t>(kPage) + 1);
        CHECK(throws([&] { go({full, {full.back() + 1}}); }, "does not join"));
    }
    {   // A finished candle that an earlier answer had skipped is too late, although it is newer than all stored ones.
        // Prices of the sealed days are not written to the log; later ones are.
        for (int64_t day : {kF0 - 2, kF0 + 2}) {
            Lab a("skipped", until(kF0 + 10));
            const Market full = a.x.m;
            a.drop(0, day * kDay + 23 * kHour, (day + 1) * kDay);
            a.paper_at(Lab::at(day + 1));
            a.x.m = full;
            for (Candle& k : a.x.m[1]) if (k.t == day * kDay + 8 * kHour) k.high += U;
            a.paper_at(Lab::at(day + 1, 20));
            const std::string log = a.file("differences.log"), t = std::to_string(day * kDay + 23 * kHour) + ",";
            CHECK(!has(a.file("BTCUSDT_1h.csv"), t) && has(log, "BTCUSDT " + date(day) + " 23:00:00 came too late, not used: ") && has(log, "ETHUSDT " + date(day) + " 08:00:00 was changed by the exchange"));
            CHECK(count(log, "(values not shown)") == (day < kF0 ? 3u : 0u) && count(log, " close ") == (day < kF0 ? 0u : 3u));
        }
    }
}

static void ending_details() {
    const auto market = [](int64_t btc, int64_t eth) { Market m; for (int64_t d = kF0; d <= std::max(btc, eth); ++d) { if (d <= btc) m[0].push_back(candle(d, 23, U, U)); if (d <= eth) m[1].push_back(candle(d, 23, U, U)); } return m; };
    const auto seen = [](int64_t d) { return Seen{Lab::at(d), {d * kDay, d * kDay}}; };
    Forward w;
    w.m = market(kF0 + 4, kF0 + 1);                                            // both coins are lost, Ether first
    w.seen = {seen(kF0 + 3), seen(kF0 + 20)};
    CHECK(find_loss(kF0, w) == "data_loss," + std::to_string(Lab::at(kF0 + 20)) + ',' + date(kF0 + 9) + ",ETHUSDT\n");
    w.m = market(kF0 + 1, kF0 + 4);
    CHECK(find_loss(kF0, w) == "data_loss," + std::to_string(Lab::at(kF0 + 20)) + ',' + date(kF0 + 9) + ",BTCUSDT\n");
    w.m = market(kF0 + 800, kF0 + 720);                                        // T is on the day before the last one, then on the last one
    w.seen = {seen(kF0 + 740)};
    CHECK(find_loss(kF0, w) == "data_loss," + std::to_string(Lab::at(kF0 + 740)) + ',' + date(kF0 + 728) + ",ETHUSDT\n");
    w.m = market(kF0 + 800, kF0 + 721);
    CHECK(find_loss(kF0, w).empty());                                          // the test is complete

    w.events = "kill,5," + date(kF0 + 9) + ",first, with a comma\ndata_loss,6," + date(kF0 + 3) + ",ETHUSDT\n";  // only the first line counts
    read_event(kF0, w);
    CHECK(w.event == "kill" && w.reason == "first, with a comma" && w.last == kF0 + 8 && w.event_ms == 5);

    const Folder f("closing");
    Config c;
    c.root = f.dir;
    w.dir = f.dir;
    w.seen = {seen(kF0)};
    write_file(c, f.dir / "source_closed_notice.txt", "end\n");
    write_file(c, f.dir / "source_closed.txt", "closed " + date(kF0 + 5) + "\nevidence https://example.invalid\nnotice_sha256 " + sha256("end\n") + "\n");
    CHECK(source_closed(w, kF0 + 5) == "" && source_closed(w, kF0 + 4) == "the closing date is in the future");

    // Below 90% on time, not at it, the sentence is added.
    for (int good : {17, 18}) {
        Forward q;
        q.last = last_day(kF0);
        q.decisions = kDecisionsHeader;
        for (int i = 0; i < 20; ++i) q.decisions += std::string("d,c,1,2,") + (i < good ? "on_time\n" : "late\n");
        CHECK(has(progress(c, kF0, q).notes, "Many decisions were calculated afterwards") == (good == 17));
    }
}

static void fragile_claims() {
    {   // forward: a complete test whose advantage is gone in 6 of 19 variants
        Lab a("fragile", noise(kSeal - 380, kF0 + 740, 26));
        a.paper_at(Lab::at(kF0 + 731));
        const std::string text = a.report_at(Lab::at(kF0 + 731)), own = a.file("verdict-freeze-1.txt");
        CHECK(has(own, "forward: D of S is above 0; D <= 0 in 6 of 19 variants\nfragile: yes\n") && has(field(own, "claim: "), kFragile) && has(field(text, "full claim: "), kFragile));
    }
    // Historical: strong in its own period, but not in the whole one.
    const Folder f("fragile past");
    Config c;
    c.root = f.dir;
    std::mt19937_64 g(1);
    Market m;
    PerCoin<int64_t> px{10'000 * U, 500 * U};
    for (int64_t d = kFirstDay; d < kSeal; ++d) {
        const int64_t drift = d >= day_of(2025, 1, 1) ? ((d / 100) % 2 ? 14 : -14) : ((d / 3) % 2 ? 90 : -86);  // short swings, then long ones
        for (int64_t h : {1, 2, 8, 23}) for (size_t k = 0; k < kCoins; ++k) { const int64_t open = px[k]; px[k] = std::clamp(mul_div(px[k], 10'000 + drift + static_cast<int64_t>(g() % 201) - 100, 10'000), 50 * U, 900'000 * U); m[k].push_back(candle(d, h, open, px[k])); }
    }
    put_history(f.dir, m);
    write_file(c, c.research("historical-freeze-1.txt"), "verdict: PASS\nnet return of S: 1.00%\nclaim: a good one.\n");
    const std::string list = robustness(c, first_freeze(), m);
    CHECK(has(list, "historical: D of S is above 0; D <= 0 in 0 of 19 variants\nwhole: D of S is not above 0") && has(list, "\nfragile: yes\n") && field(list, "full claim: ") == std::string("a good one.") + kFragile);
}

static void two_versions() {  // 42, 43
    // A decision gets the time of the run that wrote the journal, also when that run stored no row in seen.csv.
    Lab a("two crashes", until(kF0 + 40));
    for (int64_t d = kF0; d <= kF0 + 1; ++d) a.paper_at(Lab::at(d));
    Lab lost(a, "two crashes, loss");
    lost.drop(1, (kF0 + 3) * kDay + 2 * kHour, INT64_MAX);
    a.paper_at(Lab::at(kF0 + 2));
    crash_at(lost, "seen.csv", [&] { lost.paper_at(Lab::at(kF0 + 11)); });
    crash_at(lost, "journal-freeze-1.csv", [&] { lost.paper_at(Lab::at(kF0 + 15)); });
    lost.paper_at(Lab::at(kF0 + 16));
    const std::string rows = lost.file("decisions-freeze-1.csv");
    CHECK(count(rows, "," + std::to_string(Lab::at(kF0 + 15)) + ",late\n") == 2 && !has(rows, std::to_string(Lab::at(kF0 + 11))) && !has(rows, std::to_string(Lab::at(kF0 + 16))));
    a.kill("stop\n");
    a.paper_at(Lab::at(kF0 + 2, 20));
    a.paper_at(Lab::at(kF0 + 3));
    a.z = frozen({freeze(1, kF0 - 8, "first"), freeze(2, kF0 + 8, "wrong rounding")}, 1);
    crash_at(a, "journal-freeze-2.csv", [&] { a.paper_at(Lab::at(kF0 + 9)); });
    fs::remove(a.c.research("forward") / "decisions-freeze-1.csv");
    a.paper_at(Lab::at(kF0 + 10));
    CHECK(count(a.file("decisions-freeze-2.csv"), "," + std::to_string(Lab::at(kF0 + 9)) + ",late\n") == 6 && count(a.file("decisions-freeze-2.csv"), "\n") == 7);
    // The log has whole seconds. The exact time comes from seen.csv, if that run stored a row.
    Lab exact("milliseconds", until(kF0 + 40));
    crash_at(exact, "journal-freeze-1.csv", [&] { exact.paper_at(Lab::at(kF0) + 7); });
    exact.paper_at(Lab::at(kF0, 20));
    CHECK(count(exact.file("decisions-freeze-1.csv"), "," + std::to_string(Lab::at(kF0) + 7) + ",on_time\n") == 2);
    // Only `paper` runs of this freeze count, not a report or another version that came later.
    write_file(exact.c, exact.c.research("run_log.csv"), "utc,command,freeze,head_commit\n2027-01-06 01:02:03,paper,freeze-1,head\n2027-01-07 00:10:00,report,freeze-1,head\n2027-01-08 00:10:00,paper,freeze-2,head\n");
    CHECK(last_run(exact.c, exact.z, Forward{}) == (kF0 + 1) * kDay + 3'723'000 && !last_run(lost.c, frozen({freeze(3, kF0, "")}, 0), Forward{}));
    // A row that an earlier version wrote late does not count: the time of this version stands.
    Lab b("late before", until(kF0 + 40));
    b.paper_at(Lab::at(kF0, 90));
    b.z = a.z;
    b.paper_at(Lab::at(kF0 + 1, 90));
    CHECK(count(b.file("decisions-freeze-1.csv"), ",late\n") == 2 && count(b.file("decisions-freeze-2.csv"), "," + std::to_string(Lab::at(kF0 + 1, 90)) + ",late\n") == 4);

    // The fragile sentence belongs to the version whose verdict counts.
    const Folder f("fragile versions");
    Config c;
    c.root = f.dir;
    const auto claim = [&](const char* one, const char* two, const char* old, bool fragile) {
        write_file(c, c.research("historical-freeze-1.txt"), std::string("verdict: ") + one + "\nclaim: one.\n");
        write_file(c, c.research("historical-freeze-2.txt"), std::string("verdict: ") + two + "\nclaim: two.\n");
        write_file(c, c.research("robustness-freeze-1.txt"), old);
        return robust_claim(c, a.z, fragile);
    };
    CHECK(claim("INCONCLUSIVE", "PASS", "fragile: yes\n", false).starts_with("one.") && claim("INCONCLUSIVE", "PASS", "fragile: yes\n", false).ends_with(kFragile));
    CHECK(claim("FAIL", "INCONCLUSIVE", "fragile: no\n", true).starts_with("one.") && !has(claim("FAIL", "INCONCLUSIVE", "fragile: no\n", true), "fragile"));
    CHECK(claim("PASS", "INCONCLUSIVE", "fragile: no\n", true).starts_with("two.") && claim("PASS", "INCONCLUSIVE", "fragile: no\n", true).ends_with(kFragile) && !has(claim("PASS", "PASS", "fragile: yes\n", false), "fragile"));
    CHECK(claim("FAIL", "PASS", "", true).ends_with(" It is not known whether this result is fragile: the robustness check of freeze-1 is missing."));
    write_file(c, c.research("run_log.csv"), ",historical,freeze-1,head\n");
    fs::remove(c.research("historical-freeze-1.txt"));
    CHECK(robust_claim(c, a.z, true).starts_with("There is no final claim") && !has(robust_claim(c, a.z, true), "fragile"));

    // Final states when another version has a verdict.
    b.put("verdict-freeze-1.txt", "verdict: PASS\nclaim: other.\n");
    Lab closed(b, "closed, two versions");
    CHECK(!has(b.report_at(Lab::at(kF0 + 760)), "abandoned") && b.file("verdict-freeze-2.txt").empty());
    closed.put("source_closed_notice.txt", "end\n");
    closed.put("source_closed.txt", "closed " + date(kF0 + 5) + "\nevidence https://example.invalid\nnotice_sha256 " + sha256("end\n") + "\n");
    for (int written = 0; written < 2; ++written) {                            // also if this version has another verdict file
        const std::string r = closed.report_at(Lab::at(kF0 + 6));
        CHECK(has(r, "counting verdict: NO VERDICT\n") && field(r, "full claim: ").starts_with("The forward test ended after 1 of 730 days because the data source closed."));
        closed.put("verdict-freeze-2.txt", "verdict: PASS\nclaim: other.\n");
    }
}

static void other_details() {  // 44
    // A new high never lowers the stop.
    Model m{3};
    const std::vector<int64_t> c{1000, 1010, 1100, 1080, 1060, 1080, 1075};
    for (size_t i = 0; i < c.size(); ++i) { m.step(c.data(), static_cast<int64_t>(i) + 1); CHECK(m.hold == (i >= 2 && i < 6)); }
    CHECK(m.stop2 == 2160);
    CHECK(jumps({candle(0, 0, U, U), candle(0, 1, 9 * U, 9 * U, 0), candle(0, 2, U, U)}).empty());  // no volume: no jump there or back

    // 168 hours are allowed, also before the first candle. A candle without volume is no data.
    Forward w;
    const auto after = [&](int64_t hours) { const int64_t t = kF0 * kDay + hours * kHour; w.seen = {{t + 600'000, {t, t}}}; return find_loss(kF0, w); };
    CHECK(after(168).empty() && !after(169).empty());
    for (auto& v : w.m) v = {candle(kF0, 0, U, U), candle(kF0, 9, U, U, 0)};
    CHECK(after(169).empty() && !after(170).empty());

    w.seen.clear();
    w.last = last_day(kF0);
    w.m[0] = {candle(kF0, 0, U, U), candle(kF0, 1, 3 * U, 3 * U)};
    CHECK(has(progress(Config{}, kF0, w).notes, "used as received: BTCUSDT " + date(kF0) + " 01:00:00"));

    for (const double share : {0.001, 0.0011}) {                               // an order above 0.1% of its candle
        Table t;
        Run& r = t.run[0];
        r.start = U;
        r.days.push_back({400, U, {}});
        r.fills.push_back({400, 0, 0, 1, U, U, U, 0, 0, share});
        CHECK(has(table_text(t, Params{}, false), "WARNING: above 0.1%") == (share > 0.001));
    }

    // A shifted variant ends one day earlier, not two.
    const Market x = noise(0, 419, 1);
    std::vector<Period> q{{"test", 400, 419}};
    const std::string rows = variant_rows(x, 0, 419, kNever, q);
    const Params p = variants()[14].p;
    const auto net = [&](int64_t last) { return pct(whole(evaluate(x, Prepared(x, 0, last, p), p, {.first = 400, .last = last}, Set::OnlySAndM).of(Rule::S)).net); };
    std::string row;
    for (const auto& line : split(rows, '\n')) if (has(line, " 08:00 ")) row = line;
    CHECK(has(row, " " + net(418) + " ") && net(418) != net(417));

    // A waiting purchase is counted in the cash rounded up: one unit more or less changes this weight.
    Market flat;
    for (int64_t d = 0; d < 3; ++d) { flat[0].push_back(candle(d, 1, 100 * U - 1, 100 * U - 1)); flat[1].push_back(candle(d, 1, U, U)); }
    Params next;
    next.first_hour = 25;
    next.cash = 5'000'009'999;
    CHECK(has(on(simulate(flat, daily_closes(flat, 0, 2), next, {.first = 1, .last = 2}, fixed({500'000, 0})), "decision", 2), ",500000,499999,0\n"));

    // One variant (start 08:00) has D above 0 but no comparable mix: it counts as fallen.
    std::vector<Period> z{{"test", 400, 403}};
    const std::string odd = variant_rows(noise(0, 403, 4), 0, 403, kNever, z);
    size_t up = 0;
    for (const auto& line : split(odd, '\n')) up += has(line, "not comparable") && line.find('+', 45) < 55;
    CHECK(up == 1 && z[0].fallen == 19);
}

// ---------------------------------------------------------------- 10: real candles, no results

static void real_data() {
    const Config c;
    Data d;
    const char* folder = std::getenv("TREND_DATA");  // before the freeze: data/trend; afterwards the frozen files
    if (folder) for (size_t k = 0; k < kCoins; ++k) d.m[k] = parse_candles(read_file(fs::path(folder) / (std::string(kSymbols[k]) + "_1h.csv")), folder);
    else d = load_history(c);
    std::printf("%s", d.notes.c_str());
    const Closes closes = daily_closes(d.m, kFirstDay, kSeal - 1);
    for (size_t k = 0; k < kCoins; ++k) {
        std::map<int64_t, int> hours;
        for (const Candle& x : d.m[k]) if (x.valid()) ++hours[x.t / kDay];
        int64_t compared = 0, different = 0, gaps = 0, different_gaps = 0;
        for (int64_t from = kFirstDay; from < kSeal;) {
            const HttpResponse r = c.get("/api/v3/klines?symbol=" + std::string(kSymbols[k]) + "&interval=1d&limit=1000&startTime=" + std::to_string(from * kDay) + "&endTime=" + std::to_string(kSeal * kDay - 1));
            if (r.status != 200) throw NetError("http " + std::to_string(r.status));
            const auto page = parse_klines(r.body);
            if (page.empty()) break;
            for (const Kline& x : page) {
                const int64_t day = x.open_ms / kDay;
                const bool same = parse_row(x.row).close == closes.at(day)[k];
                if (hours[day] == 24) { ++compared; different += !same; } else { ++gaps; different_gaps += !same; }
            }
            from = page.back().open_ms / kDay + 1;
        }
        std::printf("%s: %lld full days compared with 1d candles, %lld different; %lld days with gaps, %lld different\n", kSymbols[k], static_cast<long long>(compared), static_cast<long long>(different), static_cast<long long>(gaps), static_cast<long long>(different_gaps));
        CHECK(compared >= 100 && different == 0);
    }
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "expect-mutant" && argc == 3) return expect_mutant(argv[2]);
    try {
        if (mode == "real-data") real_data();
        else {
            const std::pair<const char*, void (*)()> all[] = {
                {"example_model", example_model}, {"example_scale", example_scale}, {"example_orders", example_orders}, {"example_statistics", example_statistics}, {"example_run", example_run}, {"example_small_weights", example_small_weights}, 
                {"look_ahead_cut", look_ahead_cut}, {"look_ahead_change", look_ahead_change}, {"bad_data", bad_data}, {"seal", seal}, {"account", account}, {"files", files}, 
                {"controls", controls}, {"verdicts", verdicts}, {"not_comparable", not_comparable}, {"freezes", freezes}, {"past_commands", past_commands}, 
                {"forward_steps", forward_steps}, {"forward_restart", forward_restart}, {"forward_kill", forward_kill}, {"forward_data", forward_data}, {"forward_reports", forward_reports}, {"forward_correction", forward_correction},
                {"heavy_coin", heavy_coin}, {"interrupted_ending", interrupted_ending}, {"missing_days", missing_days}, {"missing_results", missing_results},
                {"account_details", account_details}, {"rule_details", rule_details}, {"statistics_details", statistics_details}, {"file_details", file_details}, {"ending_details", ending_details}, {"fragile_claims", fragile_claims}, {"two_versions", two_versions}, {"other_details", other_details}};
            int ran = 0;
            for (const auto& [name, test] : all) { if (!mode.empty() && mode != name) continue; ++ran; const int before = checks; test(); std::printf("  %-22s %d checks\n", name, checks - before); std::fflush(stdout); }
            if (!ran) { std::fprintf(stderr, "unknown test\n"); return 2; }
        }
    } catch (const std::exception& e) { ++failures; std::printf("FAILED: %s\n", e.what()); }
    std::printf("%d trend checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
