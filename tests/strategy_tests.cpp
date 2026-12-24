#include <unistd.h>

#include <cstdio>
#include <random>

#include "market.hpp"
#include "runner.hpp"

using namespace q;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define THROWS(x) do { ++checks; bool t = false; try { (void)(x); } catch (const std::exception&) { t = true; } \
    if (!t) { ++failures; std::printf("FAIL %s:%d  no throw: %s\n", __FILE__, __LINE__, #x); } } while (0)

static Lines run(const std::vector<Rec>& recs, size_t n, std::unique_ptr<Strategy> s, const char* sim = "") {
    Lines out;
    Runner r(std::move(s), SimParams::parse(sim), [&](const std::string& l) { out.push_back(l); },
             RiskParams::parse("max_age_ms=1000000,max_orders=1000000"));  // the limits have their own tests
    for (size_t i = 0; i < n; ++i) r.on_record({recs[i].type, recs[i].t + 1000, recs[i].t, recs[i].sym, recs[i].body});
    return out;
}

// Writes every callback it gets, to test what strategies are told and when.
struct Probe final : Strategy {
    explicit Probe(Lines& l) : log(l) {}
    Lines& log;
    std::string spec() const override { return "probe"; }
    void on_start(const std::vector<std::string>& s) override { log.push_back("start " + std::to_string(s.size())); }
    void on_book(Context& c, int s, const OrderBook& b) override {
        log.push_back("book " + std::to_string(s) + " @" + std::to_string(c.now_ns) + " bid " + std::to_string(b.bids.at(0).px / kScale));
    }
    void on_trade(Context&, int s, const Trade& t) override { log.push_back("trade " + std::to_string(s) + " " + std::to_string(t.id)); }
    void on_book_lost(Context&, int s) override { log.push_back("lost " + std::to_string(s)); }
    void on_order_done(Context&, const OrderResult&) override {}
};

static void callbacks() {
    const std::vector<Rec> r{
        {RecType::Meta, 0, "", "BBB,AAA"},
        {RecType::Stream, 1, "", depth("AAA", 101, 101, lvl(11, 1), "")},  // buffered: not visible yet
        {RecType::Snapshot, 2, "AAA", snap(100, lvl(10, 1), lvl(20, 1))},  // one event for snapshot + buffer
        {RecType::Stream, 3, "", depth("AAA", 90, 101, lvl(15, 1), "")},   // stale: no event
        {RecType::Stream, 4, "", trade("BBB", 7, 5)},
        {RecType::Stream, 5, "", trade("BBB", 7, 5)},                      // repeated: no event
        {RecType::Stream, 6, "", depth("AAA", 102, 102, lvl(12, 1), "")},
        {RecType::Stream, 7, "", depth("AAA", 105, 105, lvl(13, 1), "")},  // gap
        {RecType::Stream, 8, "", depth("AAA", 106, 106, lvl(14, 1), "")},  // still lost: no event
        {RecType::Snapshot, 9, "AAA", snap(106, lvl(16, 1), lvl(20, 1))},
        {RecType::Disconnected, 10, "", ""},
    };
    Lines log;
    run(r, r.size(), std::make_unique<Probe>(log));
    CHECK((log == Lines{"start 2", "book 0 @2 bid 11", "trade 1 7", "book 0 @6 bid 12", "lost 0", "book 0 @9 bid 16", "lost 0"}));
}

static void imbalance_by_hand() {
    const int64_t ms = 1'000'000;
    const std::vector<Rec> r{
        {RecType::Meta, 0, "", "AAA"},
        {RecType::Snapshot, 0, "AAA", snap(1, lvl(100, 8), lvl(101, 2))},               // (8-2)/10 = 0.6 -> buy
        {RecType::Stream, 199 * ms, "", depth("AAA", 2, 2, lvl(100, 1), lvl(101, 9))},  // still in flight; would be a sell
        {RecType::Stream, 200 * ms, "", depth("AAA", 3, 3, lvl(100, 9), lvl(101, 1))},  // filled; already holding
        {RecType::Stream, 999 * ms, "", depth("AAA", 4, 4, lvl(100, 1), lvl(101, 9))},  // cooling down
        {RecType::Stream, 1000 * ms, "", depth("AAA", 5, 5, lvl(100, 2), lvl(101, 9))}, // -7/11 -> sell all
        {RecType::Stream, 1300 * ms, "", depth("AAA", 6, 6, lvl(100, 7), lvl(101, 7))}, // filled; balanced
    };
    const Lines got = run(r, r.size(), make_strategy("imbalance:levels=1,threshold_ppm=600000,cooldown_ms=1000,notional=100"));
    // buy 0.99 @ 101 = 99.99 + 0.09999 fee;  sell 0.99 @ 100 = 99 - 0.099 fee
    CHECK((got == Lines{"order,0,1,0,1000,AAA,buy,10100000000,99000000,0,600000",
                        "fill,0,3,200000000,200001000,AAA,buy,10100000000,99000000,9999000,",
                        "done,0,3,200000000,200001000,AAA,buy,0,99000000,0,filled",
                        "order,1,5,1000000000,1000001000,AAA,sell,10000000000,99000000,0,-636363",
                        "fill,1,6,1300000000,1300001000,AAA,sell,10000000000,99000000,9900000,",
                        "done,1,6,1300000000,1300001000,AAA,sell,0,99000000,0,filled"}));
}

static void determinism() {
    size_t total = 0;
    bool same = true, prefix = true;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        const auto m = market(seed, 600);
        const std::string spec = "imbalance:levels=3,threshold_ppm=200000,cooldown_ms=100";
        const Lines full = run(m, m.size(), make_strategy(spec));
        total += full.size();
        same &= full == run(m, m.size(), make_strategy(make_strategy(spec)->spec()));
        // No look-ahead: hiding the future must not change any past decision.
        for (size_t cut = 0; cut < m.size(); cut += 37) {
            const Lines part = run(m, cut, make_strategy(spec));
            prefix &= part.size() <= full.size() && std::equal(part.begin(), part.end(), full.begin());
            // ...and nothing decided before the cut may be missing either.
            for (size_t i = part.size(); i < full.size() && i == part.size(); ++i) {
                const std::string& l = full[i];
                const size_t c = l.find(',', l.find(',') + 1);  // third column: record
                prefix &= std::stoull(l.substr(c + 1)) >= cut;
            }
        }
    }
    CHECK(same);
    CHECK(prefix);
    CHECK(total > 500);  // the comparison above is not vacuous
}

// The live program collects snapshot requests, a replay does not. That must not
// make any difference.
static void requests_do_not_matter() {
    bool same = true;
    uint64_t late = 0, live_books = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        Engine a, b;
        for (const Rec& r : market(seed, 600)) {
            const Record rec{r.type, r.t, r.t, r.sym, r.body};
            a.on_record(rec);
            b.on_record(rec);
            if (seed % 2 || r.t % 3) (void)a.take_snapshot_requests();
            same &= a.hash() == b.hash();
        }
        for (const auto& [_, x] : a.books()) { late += x.stats().snapshots_too_old; live_books += x.stats().snapshots; }
    }
    CHECK(same);
    CHECK(late > 5 && live_books > 100);  // late snapshots really occurred
}

static void specs() {
    CHECK(make_strategy("imbalance")->spec() == "imbalance:levels=5,threshold_ppm=600000,cooldown_ms=1000,notional=100");
    for (const char* s : {"", "nope", "imbalance:levels", "imbalance:levels=", "imbalance:levels=x", "imbalance:levels=5x",
                          "imbalance:levels=0", "imbalance:foo=1", "imbalance:threshold_ppm=1000001"})
        THROWS(make_strategy(s));
}

int main() {
    callbacks(); imbalance_by_hand(); determinism(); requests_do_not_matter(); specs();
    std::printf("%d strategy checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
