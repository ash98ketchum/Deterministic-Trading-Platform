// The order book study of RESEARCH.md: fit on one session, measure on another.
#include <cstdio>
#include <memory>

#include "runner.hpp"
#include "stats.hpp"
#include "ticks.hpp"

using namespace q;

static std::unique_ptr<TickSampler> sample(const char* dir) {
    struct Forward final : Strategy {  // the runner owns its strategy; we keep the samples
        explicit Forward(TickSampler& t) : t(t) {}
        TickSampler& t;
        std::string spec() const override { return t.spec(); }
        void on_start(const std::vector<std::string>& s) override { t.on_start(s); }
        void on_book(Context& c, int s, const OrderBook& b) override { t.on_book(c, s, b); }
        void on_trade(Context& c, int s, const Trade& x) override { t.on_trade(c, s, x); }
        void on_book_lost(Context& c, int s) override { t.on_book_lost(c, s); }
        void on_order_done(Context&, const OrderResult&) override {}
    };
    auto t = std::make_unique<TickSampler>();
    Runner run(std::make_unique<Forward>(*t), {}, {});
    read_session(dir, [&](const Record& r) { run.on_record(r); });
    return t;
}

int main(int argc, char** argv) {
    if (argc != 3) { std::fprintf(stderr, "usage: research_ticks TRAIN_SESSION TEST_SESSION\n"); return 2; }
    try {
        const auto train = sample(argv[1]), test = sample(argv[2]);
        std::printf("symbol   hold  samples  no move | corr train  corr  | right, all calls  right, top 5%%   move, top 5%% (bps)  | better than one-way guess\n");
        for (size_t s = 0; s < test->names.size(); ++s)
            for (size_t h = 0; h < kHorizons; ++h) {
                std::vector<double> X, y;
                for (const auto& v : train->samples[s]) { X.insert(X.end(), v.x.begin(), v.x.end()); y.push_back(v.move[h]); }
                const LinearModel m = fit_ridge(X, y, kTickFeatures, 0.01);
                const auto look = [&](const std::vector<TickSample>& v) {
                    std::vector<Observation> o;
                    for (const auto& i : v) o.push_back({i.t_ns / 120'000'000'000, m.predict(i.x.data()), i.move[h]});  // 2-minute blocks
                    return measure(o);
                };
                const Quality a = look(train->samples[s]), b = look(test->samples[s]);
                std::printf("%s %4llds  %6zu   %4.1f%%  |  %+.3f    %+.3f  | %.1f%% +- %.1f     %.1f%% +- %.1f     %+.3f +- %.3f  | %+.1f%% +- %.1f\n", test->names[s].c_str(),
                            static_cast<long long>(kHorizonsMs[h] / 1000), test->samples[s].size(), 100 * b.zero_share, a.correlation, b.correlation,
                            100 * b.hit_all.mean(), 100 * b.hit_all.se(), 100 * b.hit_top.mean(), 100 * b.hit_top.se(), b.move_top.mean(), b.move_top.se(), 100 * b.edge.mean(), 100 * b.edge.se());
            }
        // Lead-lag: does the other symbol's order book help? Same samples for both models.
        if (test->names.size() == 2) {
            std::printf("\nsymbol   hold  samples | corr own book  with the other coin's | right, own book  with the other coin's    difference\n");
            struct Row { std::array<double, 2 * kTickFeatures> x; double move; int64_t t; };
            const auto pair = [](const TickSampler& t, size_t s, size_t h) {
                std::vector<Row> r;
                const auto &own = t.samples[s], &other = t.samples[1 - s];
                size_t j = 0;
                for (const auto& o : own) {
                    while (j + 1 < other.size() && other[j + 1].t_ns <= o.t_ns) ++j;  // the latest one we would have had
                    if (other.empty() || other[j].t_ns > o.t_ns || o.t_ns - other[j].t_ns > 1'500'000'000) continue;
                    Row w{{}, o.move[h], o.t_ns};
                    std::copy(o.x.begin(), o.x.end(), w.x.begin());
                    std::copy(other[j].x.begin(), other[j].x.end(), w.x.begin() + kTickFeatures);
                    r.push_back(w);
                }
                return r;
            };
            for (size_t s = 0; s < 2; ++s)
                for (size_t h = 0; h < 2; ++h) {
                    const auto a = pair(*train, s, h), b = pair(*test, s, h);
                    std::vector<Observation> seen[2];
                    for (size_t wide : {0, 1}) {
                        const size_t k = (wide + 1) * kTickFeatures;
                        std::vector<double> X, y;
                        for (const Row& r : a) { X.insert(X.end(), r.x.begin(), r.x.begin() + static_cast<std::ptrdiff_t>(k)); y.push_back(r.move); }
                        const LinearModel m = fit_ridge(X, y, k, 0.01);
                        for (const Row& r : b) seen[wide].push_back({r.t / 120'000'000'000, m.predict(r.x.data()), r.move});
                    }
                    BlockMean gain;
                    for (size_t i = 0; i < b.size(); ++i)
                        if (b[i].move != 0) gain.add(seen[0][i].block, ((seen[1][i].pred > 0) == (b[i].move > 0)) - static_cast<double>((seen[0][i].pred > 0) == (b[i].move > 0)));
                    const Quality own = measure(seen[0]), both = measure(seen[1]);
                    std::printf("%s %4llds  %6zu |    %+.3f          %+.3f             |   %.2f%%            %.2f%%             %+.2f%% +- %.2f\n", test->names[s].c_str(),
                                static_cast<long long>(kHorizonsMs[h] / 1000), b.size(), own.correlation, both.correlation, 100 * own.hit_all.mean(), 100 * both.hit_all.mean(), 100 * gain.mean(), 100 * gain.se());
                }
        }
    } catch (const std::exception& e) { std::fprintf(stderr, "research_ticks: %s\n", e.what()); return 1; }
}
