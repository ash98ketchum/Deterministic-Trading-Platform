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
    } catch (const std::exception& e) { std::fprintf(stderr, "research_ticks: %s\n", e.what()); return 1; }
}
