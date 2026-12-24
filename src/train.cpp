// Fits the 1 s and 5 s models on recorded sessions and freezes them in a file.
//   train OUT.model [--first-percent N] SESSION...
// --first-percent uses only the first N% (by time) of the last session, so the
// rest of it can serve as a test.
#include <cstdio>

#include "engine.hpp"
#include "predictor.hpp"
#include "runner.hpp"

using namespace q;

struct Collect final : Strategy {  // the runner owns its strategy; the samples outlive it
    explicit Collect(TickSampler& t) : t(t) {}
    TickSampler& t;
    std::string spec() const override { return "collect"; }
    void on_start(const std::vector<std::string>& s) override { t.on_start(s); }
    void on_book(Context& c, int s, const OrderBook& b) override { t.on_book(c, s, b); }
    void on_trade(Context& c, int s, const Trade& x) override { t.on_trade(c, s, x); }
    void on_book_lost(Context& c, int s) override { t.on_book_lost(c, s); }
    void on_order_done(Context&, const OrderResult&) override {}
};

int main(int argc, char** argv) {
    try {
        std::string out;
        std::vector<std::string> sessions;
        double percent = 100;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--first-percent" && i + 1 < argc) percent = std::stod(argv[++i]);
            else if (a.starts_with("--")) throw std::runtime_error("unknown option " + a);
            else if (out.empty()) out = a;
            else sessions.push_back(a);
        }
        if (sessions.empty() || !(percent > 0 && percent <= 100)) { std::fprintf(stderr, "usage: train OUT.model [--first-percent N] SESSION...\n"); return 2; }
        if (std::filesystem::exists(out)) throw std::runtime_error(out + " exists; frozen models are never overwritten");

        FrozenModel m;
        std::map<std::string, std::vector<TickSample>> data;
        for (const std::string& dir : sessions) {
            int64_t end = INT64_MAX;
            if (percent < 100 && dir == sessions.back()) {
                int64_t first = 0, last = 0;
                read_session(dir, [&](const Record& r) { if (!first) first = r.mono_ns; last = r.mono_ns; });
                end = first + static_cast<int64_t>(static_cast<double>(last - first) * percent / 100);
            }
            TickSampler t;
            Runner run(std::make_unique<Collect>(t), {}, {});
            int64_t until = 0;
            uint64_t n = 0;
            read_session(dir, [&](const Record& r) { if (r.mono_ns <= end) { run.on_record(r); until = r.wall_ns; ++n; } });
            m.trained_until_ns = std::max(m.trained_until_ns, until);
            m.notes.push_back("session " + std::filesystem::path(dir).filename().string() + " records " + std::to_string(n) + " " + journal_footer(run.engine()).substr(2));
            for (size_t s = 0; s < t.names.size(); ++s) data[t.names[s]].insert(data[t.names[s]].end(), t.samples[s].begin(), t.samples[s].end());
        }
        for (const auto& [sym, v] : data)
            for (size_t h = 0; h < kPredicted; ++h) {
                std::vector<double> X, y, size;
                for (const auto& s : v) { X.insert(X.end(), s.x.begin(), s.x.end()); y.push_back(s.move[h]); }
                Head& head = m.heads[sym][h];
                head.m = fit_ridge(X, y, kTickFeatures, 0.01);
                for (const auto& s : v) size.push_back(std::abs(head.m.predict(s.x.data())));
                const auto cut = size.begin() + static_cast<std::ptrdiff_t>(0.95 * static_cast<double>(size.size()));
                std::nth_element(size.begin(), cut, size.end());
                head.strong = *cut;
                std::printf("%s %llds: fitted on %zu samples\n", sym.c_str(), static_cast<long long>(kHorizonsMs[h] / 1000), v.size());
            }
        const std::string text = m.text();
        if (FrozenModel::parse(text).text() != text) throw std::runtime_error("model does not survive saving");
        if (const auto p = std::filesystem::path(out).parent_path(); !p.empty()) std::filesystem::create_directories(p);
        std::ofstream f(out, std::ios::binary);
        if (!(f << text << std::flush)) throw std::runtime_error("cannot write " + out);
        std::printf("frozen: %s  id %s\n", out.c_str(), FrozenModel::hash(text).c_str());
    } catch (const std::exception& e) { std::fprintf(stderr, "train: %s\n", e.what()); return 1; }
}
