// The risk gate is tested against strategies that try to break it. The limits are
// checked from the journal alone, with arithmetic that shares no code with the gate.
#include <cstdio>
#include <functional>
#include <map>
#include <random>
#include <sstream>

#include "market.hpp"
#include "runner.hpp"

using namespace q;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define THROWS(x) do { ++checks; bool t = false; try { (void)(x); } catch (const std::exception&) { t = true; } \
    if (!t) { ++failures; std::printf("FAIL %s:%d  no throw: %s\n", __FILE__, __LINE__, #x); } } while (0)

static constexpr int64_t ms = 1'000'000, S = 1000 * ms;
static constexpr auto Buy = OrderSide::Buy;
static constexpr auto Sell = OrderSide::Sell;

// ---- single limits, by hand -------------------------------------------------

struct Bench {
    explicit Bench(const char* risk, const char* sim_spec = "latency_ms=0") : gate(RiskParams::parse(risk), 2), sim(SimParams::parse(sim_spec), 2) {
        for (int s : {0, 1}) see(s, 100, 101, 0);
    }
    RiskGate gate;
    Simulator sim;
    uint64_t id = 0;
    int64_t lag = 0;
    void see(int s, int bid, int ask, int64_t t) {
        OrderBook b;
        b.bids.set(bid * kScale, 1000 * kScale);
        b.asks.set(ask * kScale, 1000 * kScale);
        std::vector<Fill> f;
        std::vector<OrderResult> r;
        sim.on_book(s, b, t, f, r);
        for (const auto& x : r) gate.done(x);
        gate.on_book(s, b, t);
        gate.watch(sim);
    }
    // Quantities in hundredths. Returns "" if the order was sent.
    std::string send(int s, OrderSide side, int px, int64_t qty100, int64_t t) {
        const Order o{s, side, px * kScale, qty100 * (kScale / 100), 0};
        if (const char* why = gate.check(o, t, lag, sim)) return why;
        gate.sent(id, o, t, false);
        sim.submit(id++, o, t);
        return "";
    }
};

static void size_position_exposure() {
    Bench x("max_order=202,max_position=404,max_exposure=606,collar_ppm=100000");
    CHECK(x.send(0, Buy, 101, 201, 0) == "order_size");         // 203.01
    CHECK(x.send(0, Buy, 101, 200, 0).empty());                 // exactly 202
    CHECK(x.send(0, Buy, 101, 200, 0).empty());                 // 404, none of it filled yet
    CHECK(x.send(0, Buy, 101, 1, 0) == "position");             // buys on their way count
    CHECK(x.send(1, Buy, 101, 200, 0).empty());                 // 606 in total
    CHECK(x.send(1, Buy, 101, 1, 0) == "exposure");
    for (int s : {0, 1}) x.see(s, 100, 101, 1);
    CHECK(x.sim.position(0) == 4 * kScale && x.sim.position(1) == 2 * kScale);
    CHECK(x.send(0, Buy, 101, 1, 2) == "position" && x.send(1, Buy, 101, 1, 2) == "exposure");  // the same once filled
    // After the price doubled the holding is over every limit. It must still be sellable, in one order.
    x.see(0, 200, 202, 3);
    CHECK(x.send(0, Buy, 202, 1, 4) == "position");
    CHECK(x.send(0, Sell, 200, 401, 4) == "oversell");
    CHECK(x.send(0, Sell, 200, 400, 4).empty());
}

static void price_rate_and_garbage() {
    Bench x("collar_ppm=10000,max_orders=3,max_blocked=1000,max_order=1000000,max_position=1000000,max_exposure=1000000");
    CHECK(x.send(0, Buy, 103, 1, 0) == "price");                // 101 * 1.01 = 102.01
    CHECK(x.send(0, Buy, 102, 100, 0).empty());
    x.see(0, 100, 101, 1);
    CHECK(x.send(0, Sell, 98, 1, 1) == "price" && x.send(0, Sell, 99, 1, 1).empty());
    for (const Order& o : {Order{0, Buy, 0, 1, 0}, Order{0, Buy, 1, -1, 0}, Order{0, Sell, -5, 1, 0}, Order{2, Buy, 1, 1, 0}, Order{-1, Buy, 1, 1, 0}})
        CHECK(std::string(x.gate.check(o, 2, 0, x.sim)) == "invalid");
    CHECK(std::string(x.gate.check({0, Buy, INT64_MAX, INT64_MAX, 0}, 2, 0, x.sim)) == "order_size");
    CHECK(std::string(x.gate.check({0, Sell, INT64_MAX, INT64_MAX, 0}, 2, 0, x.sim)) == "oversell");
    CHECK(x.send(0, Buy, 101, 1, 1 * S).empty());
    CHECK(x.send(0, Buy, 101, 1, 1 * S) == "rate");             // three in the last minute
    x.see(0, 100, 101, 60 * S);
    CHECK(x.send(0, Buy, 101, 1, 60 * S - 1) == "rate");
    CHECK(x.send(0, Buy, 101, 1, 60 * S).empty());              // the first one is now 60 s old
    x.see(0, 100, 101, 60 * S + 1);
    CHECK(x.send(0, Buy, 101, 1, 60 * S + 1).empty() && x.send(0, Buy, 101, 1, 60 * S + 1) == "rate");
}

static void old_or_missing_data() {
    Bench x("max_age_ms=1000,max_blocked=1");
    CHECK(x.send(0, Buy, 101, 1, 1000 * ms).empty());
    CHECK(x.send(0, Buy, 101, 1, 1001 * ms) == "stale_data");   // this book has not changed for too long
    x.see(1, 100, 101, 1001 * ms);
    CHECK(x.send(0, Buy, 101, 1, 1001 * ms) == "stale_data");   // another symbol does not help
    x.see(0, 100, 101, 1001 * ms);
    CHECK(x.send(0, Buy, 101, 1, 1001 * ms).empty());
    x.lag = 1001 * ms;  CHECK(x.send(0, Buy, 101, 1, 1001 * ms) == "stale_data");  // received just now, but sent long ago
    x.lag = -1001 * ms; CHECK(x.send(0, Buy, 101, 1, 1001 * ms) == "stale_data");  // our clock is wrong
    x.lag = 0;
    x.gate.on_book_lost(0);
    CHECK(x.send(0, Buy, 101, 1, 1001 * ms) == "no_book");
    CHECK(!x.gate.killed());  // none of this was the strategy's fault
}

static void loss_limits() {
    Bench x("max_loss=100,max_drawdown=150,max_order=9000,max_position=9000,max_exposure=9000", "latency_ms=0,fee_ppm=0");
    CHECK(x.send(0, Buy, 101, 5000, 0).empty());                // 50 units for 5050
    x.see(0, 100, 101, 1);                                      // -50
    CHECK(!x.gate.killed());
    x.see(0, 99, 101, 2);                                       // exactly -100
    CHECK(x.gate.kill_reason() == "max_loss");
    CHECK(x.send(0, Buy, 101, 1, 2) == "killed" && x.send(0, Sell, 99, 1, 2) == "killed");
    x.see(0, 200, 201, 3);                                      // recovering does not switch it back on
    CHECK(x.gate.kill_reason() == "max_loss");

    Bench y("max_loss=100,max_drawdown=150,max_order=9000,max_position=9000,max_exposure=9000", "latency_ms=0,fee_ppm=0");
    CHECK(y.send(0, Buy, 101, 5000, 0).empty());
    y.see(0, 100, 101, 1);
    y.see(0, 105, 106, 1);                                      // +200
    y.see(0, 103, 104, 2);                                      // -100 from the top
    CHECK(!y.gate.killed());
    y.see(0, 102, 103, 3);                                      // -150, though still in profit
    CHECK(y.gate.kill_reason() == "max_drawdown" && y.sim.pnl() == 50 * kScale);
}

// ---- whole runs -------------------------------------------------------------

struct Line { std::string event; uint64_t id, rec; int64_t mono; std::string sym, side; int64_t px, qty, fee; std::string note; };
static Line split(const std::string& s) {
    std::vector<std::string> c;
    std::stringstream in(s);
    for (std::string x; std::getline(in, x, ',');) c.push_back(x);
    c.resize(11);
    return {c[0], std::stoull(c[1]), std::stoull(c[2]), std::stoll(c[3]), c[5], c[6], std::stoll(c[7]), std::stoll(c[8]), std::stoll(c[9]), c[10]};
}

// Calls back with everything it sees; does whatever the test wants.
struct Script final : Strategy {
    using F = std::function<void(Context&, int, const OrderBook&)>;
    explicit Script(F f, std::map<uint64_t, int>* answers = nullptr) : f(std::move(f)), answers(answers) {}
    F f;
    std::map<uint64_t, int>* answers;
    std::string spec() const override { return "script"; }
    void on_start(const std::vector<std::string>&) override {}
    void on_book(Context& c, int s, const OrderBook& b) override { f(c, s, b); }
    void on_book_lost(Context&, int) override {}
    void on_order_done(Context&, const OrderResult& r) override { if (answers) ++(*answers)[r.order]; }
};

struct Run { std::vector<Line> lines; std::vector<std::string> raw; Simulator sim; RiskGate gate; };
static Run play(const std::vector<Rec>& recs, std::unique_ptr<Strategy> s, const std::string& risk, const std::string& sim = "") {
    Run out;
    Runner r(std::move(s), SimParams::parse(sim), [&](const std::string& l) { out.raw.push_back(l); out.lines.push_back(split(l)); }, RiskParams::parse(risk));
    for (const Rec& x : recs) r.on_record({x.type, x.t + 1000, x.t, x.sym, x.body});
    out.sim = r.sim();
    out.gate = r.risk();
    return out;
}

// Sends nonsense: any side, size, price and symbol, often many at once.
static std::unique_ptr<Strategy> hostile(uint32_t seed, std::map<uint64_t, int>* answers = nullptr) {
    auto rng = std::make_shared<std::mt19937>(seed);
    return std::make_unique<Script>([rng](Context& c, int, const OrderBook&) {
        auto& r = *rng;
        for (int n = r() % 3 ? 0 : 1 + r() % 4; n > 0; --n) {
            const int kind = r() % 40;
            if (kind == 0) { c.send({static_cast<int>(r() % 5) - 1, Buy, static_cast<int64_t>(r()) - 2'000'000'000, static_cast<int64_t>(r()) - 2'000'000'000, 0}); continue; }
            if (kind == 1) { c.send({0, r() % 2 ? Buy : Sell, INT64_MAX, INT64_MAX, 0}); continue; }
            c.send({static_cast<int>(r() % 2), r() % 5 < 3 ? Buy : Sell, static_cast<int64_t>(94 + r() % 13) * kScale, static_cast<int64_t>(1 + r() % 150) * (kScale / 100), 0});
        }
    }, answers);
}

static void hostile_strategies_stay_inside() {
    bool size = true, held_ok = true, all_ok = true, rate = true, solvent = true, after_kill = true, answered = true, same = true;
    uint64_t sent = 0, kills = 0;
    std::map<std::string, uint64_t> why;
    double most = 0;
    for (uint32_t seed = 1; seed <= 60; ++seed) {
        const auto m = market(seed, 800);
        const std::string risk = "max_order=110,max_position=300,max_exposure=450,max_orders=40,max_blocked=1000000,collar_ppm=20000,max_loss=" + std::string(seed % 2 ? "3" : "1000");
        std::map<uint64_t, int> answers;
        const Run r = play(m, hostile(seed, &answers), risk);
        same &= r.raw == play(m, hostile(seed), risk).raw;
        // Worst case held, at cost: every buy at its limit until it is done, then what it really paid.
        std::map<std::string, double> qty, way;
        std::map<uint64_t, Line> open;
        std::vector<int64_t> times;
        bool killed = false;
        uint64_t strategy_orders = 0;
        for (const Line& l : r.lines) {
            if (l.event == "kill") { killed = true; ++kills; ++why["kill " + l.note]; }
            if (l.event == "blocked") { ++why[l.note]; ++strategy_orders; }
            if (l.event == "order") {
                const double v = static_cast<double>(l.px) / 1e8 * static_cast<double>(l.qty) / 1e8;
                const bool gate_order = l.note == "flatten";
                strategy_orders += !gate_order;
                if (killed) after_kill &= gate_order && l.side == "sell";
                if (!gate_order) {
                    ++sent;
                    times.push_back(l.mono);
                    if (times.size() > 40) rate &= l.mono - times[times.size() - 41] >= 60 * S;
                }
                open[l.id] = l;
                if (l.side == "buy") {
                    size &= v <= 110 + 1e-6;
                    way[l.sym] += v;
                    // 100 is the lowest possible ask here, so this can only underestimate the holding.
                    const double h = qty[l.sym] * 100 + way[l.sym], all = (qty["AAA"] + qty["BBB"]) * 100 + way["AAA"] + way["BBB"];
                    held_ok &= h <= 300 + 1e-6;
                    all_ok &= all <= 450 + 1e-6;
                    most = std::max(most, all);
                }
            }
            if (l.event == "fill") qty[l.sym] += (l.side == "buy" ? 1 : -1) * static_cast<double>(l.qty) / 1e8;
            if (l.event == "done") {
                const Line& o = open.at(l.id);
                if (o.side == "buy") way[o.sym] -= static_cast<double>(o.px) / 1e8 * static_cast<double>(o.qty) / 1e8;
                open.erase(l.id);
            }
            solvent &= qty["AAA"] > -1e-9 && qty["BBB"] > -1e-9;
        }
        // Every order that was not still in flight got exactly one answer.
        for (const auto& [id, n] : answers) answered &= n == 1;
        if (!killed) answered &= answers.size() + r.sim.in_flight() + 8 >= strategy_orders && answers.size() <= strategy_orders;
    }
    CHECK(size); CHECK(held_ok); CHECK(all_ok); CHECK(rate); CHECK(solvent); CHECK(after_kill); CHECK(answered); CHECK(same);
    CHECK(sent > 1000 && kills > 5 && most > 400);  // the limits were really reached
    for (const char* k : {"invalid", "order_size", "position", "exposure", "price", "oversell", "rate"}) CHECK(why[k] > 10);
    CHECK(why["kill max_loss"] > 0);
}

static void runaway_is_stopped() {
    // A thousand bad orders in one go.
    std::vector<Rec> r{{RecType::Meta, 0, "", "AAA"}, {RecType::Snapshot, 1, "AAA", snap(1, lvl(100, 9), lvl(101, 9))}};
    for (int i = 2; i < 50; ++i) r.push_back({RecType::Stream, i * 100 * ms, "", depth("AAA", i, i, lvl(100, 1 + i % 9), "", i * 100 * ms)});
    const auto burst = [](Context& c, int, const OrderBook&) { for (int i = 0; i < 1000; ++i) c.send({0, Buy, 500 * kScale, kScale, 0}); };
    const Run x = play(r, std::make_unique<Script>(burst), "max_blocked=20,max_age_ms=100000");
    CHECK(x.lines.size() == 22 && x.lines[20].event == "blocked" && x.lines[21].event == "kill" && x.lines[21].note == "runaway");
    CHECK(x.gate.blocked().at("killed") == 49 * 1000 - 21 && x.sim.stats().orders == 0);
}

static std::vector<Rec> steady(int n) {
    std::vector<Rec> r{{RecType::Meta, 0, "", "AAA"}, {RecType::Snapshot, 0, "AAA", snap(1, lvl(100, 1), lvl(101, 5))}};
    for (int i = 1; i <= n; ++i) r.push_back({RecType::Stream, i * 100 * ms, "", depth("AAA", i + 1, i + 1, lvl(100, 1 + i % 5), lvl(101, 5 + i % 2), i * 100 * ms)});
    return r;
}

static void manual_kill_sells_everything() {
    auto r = steady(60);
    const auto buy3 = [](Context& c, int, const OrderBook&) { c.send({0, Buy, 101 * kScale, 3 * kScale, 0}); };
    // Pulled 50 ms after the first order: that one still fills and must be sold too.
    r.insert(r.begin() + 3, {RecType::Kill, 150 * ms, "", "kill file"});
    const Run x = play(r, std::make_unique<Script>(buy3), "max_age_ms=1000000");
    size_t k = 0;
    while (x.lines[k].event != "kill") ++k;
    CHECK(x.lines[k].note == "manual" && x.lines[k].mono == 150 * ms && x.lines[k].rec == 3);
    int64_t bought = 0, sold = 0, sells = 0;
    for (size_t i = 0; i < x.lines.size(); ++i) {
        const Line& l = x.lines[i];
        if (l.event == "fill") (l.side == "buy" ? bought : sold) += l.qty;
        if (i > k && l.event == "order") { CHECK(l.side == "sell" && l.note == "flatten" && l.px == 100 * kScale); ++sells; }
    }
    CHECK(bought >= 3 * kScale && sold == bought && x.sim.position(0) == 0);
    CHECK(sells > 1);  // the bid was too small for one order, so it kept trying
    const Run keep = play(r, std::make_unique<Script>(buy3), "max_age_ms=1000000,flatten=0");
    CHECK(keep.sim.position(0) == bought);
    // Seen by a strategy that does not trade: only noted.
    const Run idle = play(r, std::make_unique<Script>([](Context&, int, const OrderBook&) {}), "");
    CHECK(idle.lines.size() == 1 && idle.lines[0].event == "kill");
}

static void failed_audit_kills() {
    auto r = steady(30);
    const int64_t t = r.back().t;
    r.push_back({RecType::Check, t + 1, "AAA", snap(31, lvl(100, 1), lvl(101, 5))});
    const auto idle = [] { return std::make_unique<Script>([](Context&, int, const OrderBook&) {}); };
    CHECK(play(r, idle(), "").lines.empty());                                            // matches
    r.back().body = snap(31, lvl(99, 1), lvl(101, 5));
    const Run x = play(r, idle(), "");
    CHECK(x.lines.size() == 1 && x.lines[0].note == "bad_audit");
}

static void flatten_waits_for_good_data() {
    auto r = steady(8);
    const auto once = [n = 0](Context& c, int, const OrderBook&) mutable { if (n++ == 0) c.send({0, Buy, 101 * kScale, kScale, 0}); };
    int64_t t = r.back().t;
    r.push_back({RecType::Disconnected, t + 1, "", "x"});
    r.push_back({RecType::Kill, t + 2, "", "kill file"});
    const Run dark = play(r, std::make_unique<Script>(once), "");
    CHECK(dark.lines.back().event == "kill" && dark.sim.position(0) == kScale);          // blind: does nothing
    t += 5 * S;
    r.push_back({RecType::Connected, t, "", ""});
    r.push_back({RecType::Stream, t, "", depth("AAA", 50, 50, lvl(100, 7), "", t)});
    r.push_back({RecType::Snapshot, t, "AAA", snap(50, lvl(100, 7), lvl(101, 7))});
    for (int i = 1; i < 5; ++i) r.push_back({RecType::Stream, t + i * 100 * ms, "", depth("AAA", 50 + i, 50 + i, lvl(100, 7 + i), "", t + i * 100 * ms)});
    CHECK(play(r, std::make_unique<Script>(once), "").sim.position(0) == 0);             // sees again: sells
}

static void specs() {
    const std::string d = RiskParams{}.spec();
    CHECK(RiskParams::parse("").spec() == d && RiskParams::parse(d).spec() == d);
    CHECK(RiskParams::parse("max_loss=7").max_loss == 7);
    for (const char* s : {"max_loss=0", "max_loss=-1", "max_loss=x", "nope=1", "flatten=2", "collar_ppm=100001", "max_order=1000000001", "max_age_ms=0"})
        THROWS(RiskParams::parse(s));
}

int main() {
    size_position_exposure(); price_rate_and_garbage(); old_or_missing_data(); loss_limits(); hostile_strategies_stay_inside();
    runaway_is_stopped(); manual_kill_sells_everything(); failed_audit_kills(); flatten_waits_for_good_data(); specs();
    std::printf("%d risk checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
