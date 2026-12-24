// The bar study of RESEARCH.md. Prints training and validation results; the
// final test period is only touched with --final SYMBOL HORIZON THRESHOLD.
#include <cstdio>
#include <cstring>
#include <string>

#include "bars.hpp"
#include "stats.hpp"

using namespace q;
static constexpr double kCost = 20;  // bps per round trip
static constexpr size_t kDay = 1440;

int main(int argc, char** argv) {
    try {
        const std::string names[2] = {"BTCUSDT", "ETHUSDT"};
        const Bars bars[2] = {Bars::load("data/history/BTCUSDT_1m.csv"), Bars::load("data/history/ETHUSDT_1m.csv")};
        const bool final_test = argc == 5 && !std::strcmp(argv[1], "--final");
        if (argc != 1 && !final_test) throw std::runtime_error("usage: research_bars [--final SYMBOL HORIZON THRESHOLD]");
        const size_t train_end = 243 * kDay, val_end = train_end + 61 * kDay, all = bars[0].size();
        if (all != 365 * kDay) throw std::runtime_error("expected 365 days of bars");
        const size_t from = final_test ? val_end : train_end, to = final_test ? all : val_end;

        std::printf("%s period, day %zu to %zu; cost %.0f bps per round trip\n\n", final_test ? "FINAL TEST" : "Validation", from / kDay, to / kDay, kCost);
        std::printf("symbol   hold   corr train  corr  | right, all calls  right, top 5%%  move, top 5%% (bps) | largest predicted | better than one-way guess\n");
        std::string table;
        for (int s = 0; s < 2; ++s) {
            const BarFeatures f(bars[s], bars[1 - s]);
            for (size_t h : {5, 15, 60, 240}) {
                if (final_test && (names[s] != argv[2] || h != std::stoul(argv[3]))) continue;
                const double root = std::sqrt(static_cast<double>(h));
                std::vector<double> X, y;
                for (size_t t = kWarmup; t + 1 + h < train_end; ++t) {  // no target reaches past the split
                    const BarRow x = f.at(t);
                    X.insert(X.end(), x.begin(), x.end());
                    y.push_back(std::clamp(forward_return(bars[s], t, h) / (f.sigma(t) * root), -5.0, 5.0));
                }
                const LinearModel m = fit_ridge(X, y, kBarFeatures, 0.01);
                auto predict = [&](size_t t) { const BarRow x = f.at(t); return m.predict(x.data()) * f.sigma(t) * root * 1e4; };
                auto collect = [&](size_t a, size_t b) {
                    std::vector<Observation> v;
                    for (size_t t = a; t + 1 + h < b; ++t) v.push_back({static_cast<int64_t>(t / kDay), predict(t), forward_return(bars[s], t, h) * 1e4});
                    return v;
                };
                const auto obs = collect(from, to);
                const Quality in = measure(collect(kWarmup, train_end)), out = measure(obs);
                double biggest = 0;
                for (const auto& o : obs) biggest = std::max(biggest, o.pred);
                std::printf("%s %4zum   %+.4f    %+.4f | %.2f%% +- %.2f   %.2f%% +- %.2f   %+.2f +- %.2f     | %5.1f bps         | %+.2f%% +- %.2f\n", names[s].c_str(), h, in.correlation,
                            out.correlation, 100 * out.hit_all.mean(), 100 * out.hit_all.se(), 100 * out.hit_top.mean(), 100 * out.hit_top.se(),
                            out.move_top.mean(), out.move_top.se(), biggest, 100 * out.edge.mean(), 100 * out.edge.se());
                for (double k : {1.0, 1.5, 2.0}) {
                    if (final_test && k != std::stod(argv[4])) continue;
                    const Trades r = trade_bars(bars[s], from, to, h, k * kCost, kCost, predict);
                    char b[200];
                    std::snprintf(b, sizeof b, "%s %4zum   > %.0f bps   %5lld trades   gross %+8.1f   net %+8.1f bps   won %5.1f%%\n", names[s].c_str(), h, k * kCost,
                                  static_cast<long long>(r.n), r.gross_bps, r.net_bps, r.n ? 100.0 * static_cast<double>(r.wins) / static_cast<double>(r.n) : 0);
                    table += b;
                }
            }
        }
        std::printf("\nTrading rule (long only, sums over the period)\n%s", table.c_str());
        for (int s = 0; s < 2; ++s)
            std::printf("%s buy and hold: %+.1f bps\n", names[s].c_str(), (bars[s].open[to - 1] / bars[s].open[from] - 1) * 1e4);
    } catch (const std::exception& e) { std::fprintf(stderr, "research_bars: %s\n", e.what()); return 1; }
}
