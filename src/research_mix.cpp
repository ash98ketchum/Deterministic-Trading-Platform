// The mixture study of RESEARCH.md: linear model, boosted trees and their average.
//   research_mix TRAIN_SESSION TEST_SESSION
#include <cstdio>
#include <memory>

#include "boost.hpp"
#include "runner.hpp"
#include "stats.hpp"
#include "ticks.hpp"

using namespace q;

namespace {
constexpr size_t kWide = 2 * kTickFeatures;
struct Row { std::array<double, kWide> x; std::array<double, kHorizons> move; int64_t t; };
struct Data { std::vector<std::string> names; std::vector<std::vector<Row>> rows; };

Data load(const char* dir) {
    struct Forward final : Strategy {  // the runner owns its strategy; we keep the samples
        explicit Forward(TickSampler& s) : t(s) {}
        TickSampler& t;
        std::string spec() const override { return t.spec(); }
        void on_start(const std::vector<std::string>& s) override { t.on_start(s); }
        void on_book(Context& c, int s, const OrderBook& b) override { t.on_book(c, s, b); }
        void on_trade(Context& c, int s, const Trade& x) override { t.on_trade(c, s, x); }
        void on_book_lost(Context& c, int s) override { t.on_book_lost(c, s); }
        void on_order_done(Context&, const OrderResult&) override {}
    };
    TickSampler t;
    Runner run(std::make_unique<Forward>(t), {}, {});
    read_session(dir, [&](const Record& r) { run.on_record(r); });
    if (t.names.size() != 2) throw std::runtime_error("needs a session with two symbols");
    Data d{t.names, std::vector<std::vector<Row>>(2)};
    for (size_t s = 0; s < 2; ++s) {
        const auto& other = t.samples[1 - s];
        size_t j = 0;
        for (const TickSample& o : t.samples[s]) {
            while (j + 1 < other.size() && other[j + 1].t_ns <= o.t_ns) ++j;  // the latest one we would have had
            if (other.empty() || other[j].t_ns > o.t_ns || o.t_ns - other[j].t_ns > 1'500'000'000) continue;
            Row r{{}, o.move, o.t_ns};
            std::copy(o.x.begin(), o.x.end(), r.x.begin());
            std::copy(other[j].x.begin(), other[j].x.end(), r.x.begin() + kTickFeatures);
            d.rows[s].push_back(r);
        }
    }
    return d;
}

struct Result { double right[3]; BlockMean top[3]; double corr[3]; double all = 0, largest = 0; BlockMean extra; };

Result study(const Row* a, size_t na, const Row* b, size_t nb, size_t h) {
    std::vector<double> X, y;
    for (size_t i = 0; i < na; ++i) { X.insert(X.end(), a[i].x.begin(), a[i].x.end()); y.push_back(a[i].move[h]); }
    const LinearModel line = fit_ridge(X, y, kWide, 0.01);
    BoostedTrees trees;
    trees.fit(X, y, kWide);
    std::vector<double> p[3], size;
    for (size_t i = 0; i < nb; ++i) {
        const double l = line.predict(b[i].x.data()), t = trees.predict(b[i].x.data());
        p[0].push_back(l); p[1].push_back(t); p[2].push_back((l + t) / 2);
        size.push_back(std::abs(b[i].move[h]));
    }
    Result r;
    const auto cut = [](std::vector<double> v) {  // exceeded by the largest 1%
        for (double& x : v) x = std::abs(x);
        const auto c = v.begin() + static_cast<std::ptrdiff_t>(0.99 * static_cast<double>(v.size()));
        std::nth_element(v.begin(), c, v.end());
        return *c;
    };
    double limit[3];
    for (int m = 0; m < 3; ++m) {
        std::vector<Observation> o;
        limit[m] = cut(p[m]);
        for (size_t i = 0; i < nb; ++i) {
            const int64_t block = b[i].t / 120'000'000'000;
            o.push_back({block, p[m][i], b[i].move[h]});
            if (std::abs(p[m][i]) >= limit[m]) r.top[m].add(block, p[m][i] > 0 ? b[i].move[h] : -b[i].move[h]);
        }
        const Quality q = measure(o);
        r.right[m] = 100 * q.hit_all.mean();
        r.corr[m] = q.correlation;
    }
    const double big = cut(size);
    double n = 0;
    for (double v : size) { r.all += v / static_cast<double>(nb); if (v >= big) { r.largest += v; ++n; } }
    r.largest /= n;
    // Both pick about the same number of calls, so the gains can be compared block by block.
    for (size_t i = 0; i < nb; ++i) {
        const auto gain = [&](int m) { return std::abs(p[m][i]) >= limit[m] ? (p[m][i] > 0 ? 1 : -1) * b[i].move[h] : 0; };
        r.extra.add(b[i].t / 120'000'000'000, 100 * (gain(2) - gain(0)));  // per call: 1% of rows are calls
    }
    return r;
}

void print(const std::string& sym, size_t h, const Result& r) {
    std::printf("%s %3llds | right %5.2f%% %5.2f%% %5.2f%% | corr %+.3f %+.3f %+.3f | strongest 1%%: %+.2f +- %.2f  %+.2f +- %.2f  %+.2f +- %.2f | mixture - linear %+.2f +- %.2f | perfect: all %.2f, largest 1%% %.1f\n", sym.c_str(),
                static_cast<long long>(kHorizonsMs[h] / 1000), r.right[0], r.right[1], r.right[2], r.corr[0], r.corr[1], r.corr[2], r.top[0].mean(), r.top[0].se(), r.top[1].mean(),
                r.top[1].se(), r.top[2].mean(), r.top[2].se(), r.extra.mean(), r.extra.se(), r.all, r.largest);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) { std::fprintf(stderr, "usage: research_mix TRAIN_SESSION TEST_SESSION\n"); return 2; }
    try {
        const Data a = load(argv[1]), b = load(argv[2]);
        std::printf("Moves in bps, before costs. Three numbers: linear, trees, mixture.\n");
        size_t chosen[2] = {};
        for (size_t s = 0; s < 2; ++s) {
            const auto& v = a.rows[s];
            const size_t cut = v.size() * 7 / 10, gap = 70;  // rows whose targets reach into the second part
            double best = -1e9;
            for (size_t h = 0; h < kHorizons; ++h) {
                const Result r = study(v.data(), cut, v.data() + cut + gap, v.size() - cut - gap, h);
                std::printf("choice "); print(a.names[s], h, r);
                if (r.top[2].mean() > best) { best = r.top[2].mean(); chosen[s] = h; }
            }
        }
        for (size_t s = 0; s < 2; ++s)
            for (size_t h = 0; h < kHorizons; ++h) {
                std::printf(h == chosen[s] ? "TEST * " : "test   ");
                print(b.names[s], h, study(a.rows[s].data(), a.rows[s].size(), b.rows[s].data(), b.rows[s].size(), h));
            }
    } catch (const std::exception& e) { std::fprintf(stderr, "research_mix: %s\n", e.what()); return 1; }
}
