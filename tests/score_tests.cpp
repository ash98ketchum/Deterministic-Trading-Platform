#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <random>

#include "predictor.hpp"
#include "score.hpp"

using namespace q;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define THROWS(x) do { ++checks; bool t = false; try { (void)(x); } catch (const std::exception&) { t = true; } \
    if (!t) { ++failures; std::printf("FAIL %s:%d  no throw: %s\n", __FILE__, __LINE__, #x); } } while (0)

static const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("score_test_" + std::to_string(getpid()));
static constexpr int64_t S = 1'000'000'000;

static std::string row(const char* event, int id, int64_t t, const char* side, int64_t px, int64_t ms, const std::string& note) {
    return std::string(event) + ',' + std::to_string(id) + ",0," + std::to_string(t) + ',' + std::to_string(t) + ",AAA," + side + ',' +
           std::to_string(px) + ',' + std::to_string(ms) + ",0," + note + '\n';
}
static Scoreboard score(const std::string& body, int64_t trained_until = 0) {
    static int n = 0;
    const auto path = dir / ("j" + std::to_string(n++));
    std::ofstream(path) << "# strategy predict:x,id=1\n# sim \n# risk \n" << kJournalColumns << '\n' << body;
    Scoreboard b(trained_until);
    b.add(path);
    b.finish();
    return b;
}

static void by_hand() {
    const std::string log =
        row("predict", 0, 10 * S, "up", 100, 1000, "+0.5;strong") + row("score", 0, 12 * S, "up", 10000, 1000, "right;10001") +
        row("predict", 1, 13 * S, "up", 100, 1000, "+0.1") + row("score", 1, 15 * S, "up", 10000, 1000, "wrong;9998") +
        row("predict", 2, 16 * S, "down", 100, 1000, "-0.1") + row("score", 2, 18 * S, "down", 10000, 1000, "right;9999") +
        row("predict", 3, 19 * S, "down", 100, 1000, "-0.1") + row("score", 3, 21 * S, "down", 10000, 1000, "flat;10000") +
        row("predict", 4, 22 * S, "down", 100, 1000, "-0.1") + row("void", 4, 23 * S, "down", 0, 1000, "data_lost") +
        row("predict", 5, 24 * S, "down", 100, 1000, "-0.1") + "score,5,0,1";  // still being written
    const auto b = score(log);
    const Score& s = b.scores.at({"AAA", 1000});
    CHECK(s.predictions == 6 && s.flat == 1 && s.voided == 1 && s.pending == 1);
    CHECK(s.hit.count() == 3 && std::abs(s.hit.mean() - 2.0 / 3) < 1e-12);
    CHECK(s.strong_hit.count() == 1 && s.strong_hit.mean() == 1);
    // +1, -2, +1, 0 bps in the predicted direction
    CHECK(s.move_bps.count() == 4 && std::abs(s.move_bps.mean()) < 1e-9);
    // Two of three moves were down, so always "down" also gets 2 of 3.
    CHECK(std::abs(s.edge.mean()) < 1e-12);
    // Anything predicted up to the end of training is left out.
    const auto t = score(log, 13 * S);
    CHECK(t.scores.at({"AAA", 1000}).in_training == 2 && t.scores.at({"AAA", 1000}).hit.count() == 1);
}

static void tampering_is_caught() {
    const std::string p = row("predict", 0, 10 * S, "up", 100, 1000, "+0.5");
    THROWS(score(row("score", 0, 12 * S, "up", 10000, 1000, "right;10001")));            // never predicted
    THROWS(score(p + row("score", 0, 12 * S, "up", 10000, 1000, "right;9999")));         // wrong called right
    THROWS(score(p + row("score", 0, 12 * S, "down", 10000, 1000, "right;9999")));       // direction changed afterwards
    THROWS(score(p + row("score", 0, 11 * S, "up", 10000, 1000, "right;10001")));        // too early
    THROWS(score(p + p));                                                                // repeated
    THROWS(score(p + row("predict", 1, 10 * S, "up", 100, 1000, "+0.5")));               // same moment twice
    THROWS(score("predict,0,0\n"));
    THROWS(score(p + row("score", 0, 12 * S, "up", 10000, 1000, "right;10001") + row("score", 0, 12 * S, "up", 10000, 1000, "right;10001")));
}

static FrozenModel tiny() {
    FrozenModel m;
    m.trained_until_ns = 1;
    m.notes = {"test"};
    std::mt19937 rng(4);
    std::normal_distribution<double> g;
    for (Head& h : m.heads["AAA"]) {
        h.strong = 0.3;
        h.m.bias = 0.001;
        for (size_t i = 0; i < kTickFeatures; ++i) { h.m.mean.push_back(g(rng) / 10); h.m.sd.push_back(1 + std::abs(g(rng))); h.m.w.push_back(g(rng) / 7); }
    }
    return m;
}

static void model_files() {
    const FrozenModel m = tiny();
    const FrozenModel r = FrozenModel::parse(m.text());
    CHECK(r.text() == m.text() && r.heads.at("AAA")[1].m.w == m.heads.at("AAA")[1].m.w);  // exact
    std::string changed = m.text();
    changed[changed.size() - 5] = changed[changed.size() - 5] == '1' ? '2' : '1';
    CHECK(FrozenModel::hash(changed) != r.id);
    const auto path = (dir / "m.model").string();
    std::ofstream(path) << m.text();
    CHECK(make_any_strategy("predict:" + path)->spec() == "predict:" + path + ",id=" + r.id);
    CHECK(make_any_strategy(make_any_strategy("predict:" + path)->spec())->spec().ends_with(r.id));
    THROWS(make_any_strategy("predict:" + path + ",id=0000000000000000"));
    THROWS(FrozenModel::parse("model 1\n"));
    THROWS(FrozenModel::parse(m.text().substr(0, m.text().size() / 2)));
}

// Runs the predictor on a random walk with a hole in it.
static std::vector<std::string> predict(int books) {
    std::vector<std::string> out;
    Predictor p("x", FrozenModel::parse(tiny().text()));
    p.on_start({"AAA"});
    std::mt19937 rng(8);
    std::vector<Order> orders;
    std::vector<Note> notes;
    int64_t mid = 100 * kScale;
    for (int i = 0; i < books; ++i) {
        const int64_t t = i * 100'000'000LL;
        Context c(t, orders, &notes);
        if (i == 1200) p.on_book_lost(c, 0);
        if (rng() % 3 == 0) mid += (static_cast<int64_t>(rng() % 3) - 1) * 1'000'000;
        OrderBook b;
        b.bids.set(mid - 1'000'000, (1 + rng() % 9) * kScale);
        b.asks.set(mid + 1'000'000, (1 + rng() % 9) * kScale);
        p.on_book(c, 0, b);
        p.on_trade(c, 0, {0, i, mid, static_cast<int64_t>(1 + rng() % 5) * kScale, rng() % 2 == 0});
        for (const Note& n : notes) out.push_back(row(n.event, static_cast<int>(n.id), t, n.up ? "up" : "down", n.px, n.qty, n.text));
        notes.clear();
    }
    CHECK(orders.empty());
    return out;
}

static void predictor() {
    const auto a = predict(2500), b = predict(2500), half = predict(1100);
    CHECK(a == b);
    CHECK(half.size() < a.size() && std::equal(half.begin(), half.end(), a.begin()));  // no look-ahead
    std::string log;
    for (const auto& l : a) log += l;
    const auto sb = score(log);  // also checks order, timing and every outcome
    const Score &one = sb.scores.at({"AAA", 1000}), &five = sb.scores.at({"AAA", 5000});
    CHECK(one.predictions == 60 + 70 && five.predictions == one.predictions);  // seconds 60-119 and 180-249
    CHECK(one.voided == 1 && five.voided == 5);                                // open when the data was lost
    CHECK(one.pending == 1 && five.pending == 5);
    CHECK(one.hit.count() + one.flat == one.predictions - 2);
}

int main() {
    std::filesystem::create_directories(dir);
    by_hand(); tampering_is_caught(); model_files(); predictor();
    std::filesystem::remove_all(dir);
    std::printf("%d scoreboard checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
