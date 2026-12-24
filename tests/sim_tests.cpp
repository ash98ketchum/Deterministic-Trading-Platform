// Every expected number below was worked out by hand.
#include <cstdio>
#include <random>

#include "simulator.hpp"

using namespace q;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define THROWS(x) do { ++checks; bool t = false; try { (void)(x); } catch (const std::exception&) { t = true; } \
    if (!t) { ++failures; std::printf("FAIL %s:%d  no throw: %s\n", __FILE__, __LINE__, #x); } } while (0)

static constexpr int64_t ms = 1'000'000;
static int64_t F(const char* s) { return parse_fixed(s); }

struct Lv { const char *px, *qty; };
static OrderBook book(std::vector<Lv> bids, std::vector<Lv> asks) {
    OrderBook b;
    for (Lv l : bids) b.bids.set(F(l.px), F(l.qty));
    for (Lv l : asks) b.asks.set(F(l.px), F(l.qty));
    return b;
}
struct Bench {
    explicit Bench(const char* spec = "") : sim(SimParams::parse(spec), 1) {}
    Simulator sim;
    std::vector<Fill> fills;
    std::vector<OrderResult> done;
    uint64_t id = 0;
    void send(OrderSide s, const char* px, const char* qty, int64_t t) { sim.submit(id++, {0, s, F(px), F(qty), 0}, t); }
    void see(const OrderBook& b, int64_t t) { fills.clear(); done.clear(); sim.on_book(0, b, t, fills, done); }
};
static constexpr auto Buy = OrderSide::Buy;
static constexpr auto Sell = OrderSide::Sell;

static void partial_fill_and_fees() {
    Bench x;
    const auto b = book({{"100", "10"}}, {{"101", "1"}, {"102", "2"}, {"103", "5"}});
    x.send(Buy, "102", "4", 0);
    x.see(b, 199 * ms);
    CHECK(x.done.empty() && x.sim.cash() == F("10000"));  // has not arrived yet
    x.see(b, 200 * ms);
    // 1 @ 101 + 2 @ 102 = 305, fee 0.305; 103 is beyond the limit
    CHECK(x.fills.size() == 2 && x.fills[0].px == F("101") && x.fills[0].qty == F("1") && x.fills[0].fee == F("0.101"));
    CHECK(x.fills[1].px == F("102") && x.fills[1].qty == F("2") && x.fills[1].fee == F("0.204"));
    CHECK(x.done.size() == 1 && x.done[0].status == Status::Partial && x.done[0].filled == F("3"));
    CHECK(x.sim.cash() == F("9694.695") && x.sim.position(0) == F("3"));
    // Worth 3 * 100 = 300 at the bid, minus 0.3 to sell: 9994.395
    CHECK(x.sim.equity() == F("9994.395") && x.sim.stats().max_drawdown == F("5.605"));
    CHECK(x.sim.pnl_before_fees() == -F("5"));  // paid 305 for something worth 300
}

static void liquidity_is_used_once() {
    Bench x("latency_ms=0");
    const auto b = book({{"100", "10"}}, {{"101", "2"}});
    x.send(Buy, "101", "1.5", 0);
    x.see(b, 0);
    CHECK(x.done[0].status == Status::Filled);
    x.send(Buy, "101", "1.5", 1);
    x.see(b, 1);  // only 0.5 is left
    CHECK(x.done[0].status == Status::Partial && x.done[0].filled == F("0.5"));
    x.send(Buy, "101", "1", 2);
    x.see(b, 2);
    CHECK(x.done[0].status == Status::Unfilled);
    x.send(Buy, "101", "1", 3);
    x.see(book({{"100", "10"}}, {{"101", "3"}}), 3);  // the exchange changed the level
    CHECK(x.done[0].status == Status::Filled);
}

static void round_trip() {
    Bench x("latency_ms=0");
    x.send(Buy, "100", "1", 0);
    x.see(book({{"99", "5"}}, {{"100", "5"}}), 0);    // pays 100 + 0.1
    x.send(Buy, "110", "1", 1);
    x.see(book({{"109", "5"}}, {{"110", "5"}}), 1);   // pays 110 + 0.11; average 105
    x.send(Sell, "105.1", "1", 2);
    x.see(book({{"105.1", "5"}}, {{"106", "5"}}), 2); // +0.1 before fees, -0.1101 after
    CHECK(x.sim.stats().closes == 1 && x.sim.stats().wins_before_fees == 1 && x.sim.stats().wins_after_fees == 0);
    x.send(Sell, "120", "1", 3);
    x.see(book({{"120", "0.4"}, {"119", "9"}}, {{"121", "5"}}), 3);  // sells 0.4 only: limit is 120
    CHECK(x.done[0].status == Status::Partial && x.sim.position(0) == F("0.6"));
    CHECK(x.sim.stats().closes == 2 && x.sim.stats().wins_after_fees == 1);
    // cash 10000 - 100.1 - 110.11 + 105.1 - 0.1051 + 48 - 0.048
    CHECK(x.sim.cash() == F("9942.7369"));
    CHECK(x.sim.stats().fees == F("0.3631") && x.sim.stats().volume == F("363.1"));
    // plus 0.6 @ 120 = 72 less 0.072
    CHECK(x.sim.equity() == F("10014.6649") && x.sim.pnl() == F("14.6649"));
    CHECK(x.sim.pnl_before_fees() == F("15.1"));
}

static void price_moved_and_outages() {
    Bench x;
    x.send(Buy, "101", "1", 0);
    x.see(book({{"101", "5"}}, {{"102", "5"}}), 250 * ms);
    CHECK(x.done[0].status == Status::Unfilled && x.sim.cash() == F("10000"));
    x.send(Buy, "101", "1", 300 * ms);
    x.see(book({{"100", "5"}}, {{"101", "5"}}), 1501 * ms);  // due at 500 ms, more than 1 s without data
    CHECK(x.done[0].status == Status::NoData && x.sim.cash() == F("10000"));
    x.send(Buy, "102", "1", 2000 * ms);
    x.see(book({{"99", "5"}}, {{"100", "5"}}), 2200 * ms);   // a better price is passed on to us
    CHECK(x.fills.size() == 1 && x.fills[0].px == F("100"));
}

static void rejections() {
    Bench x("latency_ms=0,cash=100");
    const auto b = book({{"100", "5"}}, {{"100.5", "5"}});
    x.send(Sell, "100", "1", 0);        // nothing to sell
    x.send(Buy, "100", "1", 0);         // 100 + 0.1 fee is more than we have
    x.send(Buy, "100.5", "0.04", 0);    // worth 4.02, minimum is 5
    x.send(Buy, "100.5", "0.9", 0);     // 90.45 + 0.09045 is fine
    x.send(Buy, "100.5", "0.9", 0);     // cash is gone now
    x.see(b, 0);
    CHECK(x.done.size() == 5 && x.done[0].status == Status::NoAsset && x.done[1].status == Status::NoCash);
    CHECK(x.done[2].status == Status::TooSmall && x.done[3].status == Status::Filled && x.done[4].status == Status::NoCash);
    CHECK(x.sim.cash() == F("9.45955"));
    THROWS(x.send(Buy, "0", "1", 0));
    THROWS(SimParams::parse("fee_ppm=-1"));
    THROWS(SimParams::parse("fees=1"));
    CHECK(SimParams::parse(SimParams{}.spec()).spec() == SimParams{}.spec());
}

// Random orders and books. The account is recomputed from the fills alone.
static void random_accounting() {
    std::mt19937 rng(3);
    bool limits = true, solvent = true, books_agree = true, no_free_liquidity = true;
    uint64_t fills = 0;
    for (int round = 0; round < 30; ++round) {
        Bench x("cash=1000,latency_ms=1");
        __int128 cash = static_cast<__int128>(1000) * kScale * kScale;  // exact, scaled 1e16
        int64_t pos = 0, fees = 0;
        std::map<uint64_t, Order> sent;
        for (int i = 0; i < 400; ++i) {
            const int64_t mid = 9'000'000'000 + static_cast<int64_t>(rng() % 200) * 10'000'000;
            OrderBook b;
            for (int k = 1; k <= 5; ++k) {
                b.bids.set(mid - k * 1'234'567, 1 + rng() % 200'000'000);
                b.asks.set(mid + k * 1'234'567, 1 + rng() % 200'000'000);
            }
            x.see(b, i * 2 * ms);
            std::map<int64_t, int64_t> took;
            for (const Fill& f : x.fills) {
                const Order& o = sent.at(f.order);
                const bool buy = f.side == Buy;
                limits &= buy ? f.px <= o.px : f.px >= o.px;
                took[f.px] += f.qty;
                cash += (buy ? -1 : 1) * static_cast<__int128>(f.px) * f.qty - static_cast<__int128>(f.fee) * kScale;
                pos += buy ? f.qty : -f.qty;
                fees += f.fee;
                ++fills;
            }
            for (size_t k = 0; k < 5; ++k) {
                if (auto t = took.find(b.asks.at(k).px); t != took.end()) no_free_liquidity &= t->second <= b.asks.at(k).qty;
                if (auto t = took.find(b.bids.at(k).px); t != took.end()) no_free_liquidity &= t->second <= b.bids.at(k).qty;
            }
            // Rounding may cost us up to 1e-8 per fill, and must never pay us.
            const __int128 diff = cash - static_cast<__int128>(x.sim.cash()) * kScale;
            books_agree &= diff >= 0 && diff <= static_cast<__int128>(fills) * kScale && pos == x.sim.position(0) && fees == x.sim.stats().fees;
            solvent &= x.sim.cash() >= 0 && x.sim.position(0) >= 0;
            const bool buy = rng() % 2;
            const Order o{0, buy ? Buy : Sell, mid + (buy ? 1 : -1) * static_cast<int64_t>(rng() % 20'000'000), 1 + static_cast<int64_t>(rng() % 300'000'000), 0};
            sent[x.id] = o;
            x.sim.submit(x.id++, o, i * 2 * ms);
        }
    }
    CHECK(limits);
    CHECK(solvent);
    CHECK(books_agree);
    CHECK(no_free_liquidity);
    CHECK(fills > 1000);
}

int main() {
    partial_fill_and_fees(); liquidity_is_used_once(); round_trip(); price_moved_and_outages(); rejections(); random_accounting();
    std::printf("%d simulator checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
