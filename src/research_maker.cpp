// The market making study of RESEARCH.md: all variants in one pass over a session.
//   research_maker SESSION MODEL [--csv FILE]
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>

#include "maker.hpp"
#include "predictor.hpp"
#include "runner.hpp"

using namespace q;

namespace {
// Feeds every variant exactly what a live strategy would see.
struct Lab final : Strategy {
    Lab(const FrozenModel& m, std::vector<std::vector<MarketMaker>>& out) : model(m), makers(out) {
        ticks.keep = false;
        ticks.on_sample = [this](Context& c, int s, const TickSample& t, int64_t) {
            const auto& head = model.heads.find(names[static_cast<size_t>(s)])->second[1];  // 5 seconds
            const double p = head.m.predict(t.x.data());
            for (MarketMaker& k : makers[static_cast<size_t>(s)]) k.on_forecast(c.now_ns, p);
        };
    }
    std::string spec() const override { return "maker_lab"; }
    void on_start(const std::vector<std::string>& n) override {
        names = n;
        ticks.on_start(n);
        makers.assign(n.size(), {});
        for (auto& v : makers)
            for (int64_t ms : {10, 50, 200})
                for (int kind : {0, 1, 2})
                    for (double d : {0.0, 0.5, 1.0, 2.0, 4.0}) {
                        MakerParams p;
                        p.distance_bps = d; p.lean = kind > 0; p.use_model = kind > 1; p.latency_ms = ms;
                        v.emplace_back(p);
                    }
        books.assign(n.size(), nullptr);
        market.assign(n.size(), {});
    }
    void on_book(Context& c, int s, const OrderBook& b) override {
        if (!b.two_sided()) return;
        ticks.on_book(c, s, b);
        books[static_cast<size_t>(s)] = &b;
        Market& m = market[static_cast<size_t>(s)];
        const double mid = to_double(b.bids.at(0).px + b.asks.at(0).px) / 2;
        for (; !m.waiting.empty() && m.waiting.front().due_ns <= c.now_ns; m.waiting.pop_front()) {
            const auto& w = m.waiting.front();
            m.gain += w.qty * (mid - w.px);
            m.volume += std::abs(w.qty) * w.px;
        }
        for (MarketMaker& k : makers[static_cast<size_t>(s)]) k.on_book(b, c.now_ns, engine->last_event_us());
    }
    void on_trade(Context& c, int s, const Trade& t) override {
        ticks.on_trade(c, s, t);
        if (const OrderBook* b = books[static_cast<size_t>(s)])
        {
            for (MarketMaker& k : makers[static_cast<size_t>(s)]) k.on_trade(*b, t, c.now_ns, engine->last_event_us());
            market[static_cast<size_t>(s)].waiting.push_back({c.now_ns + 5'000'000'000, to_double(t.px), (t.buyer_is_maker ? 1 : -1) * to_double(t.qty)});
        }
    }
    void on_book_lost(Context& c, int s) override {
        ticks.on_book_lost(c, s);
        books[static_cast<size_t>(s)] = nullptr;
        market[static_cast<size_t>(s)].waiting.clear();
        for (MarketMaker& k : makers[static_cast<size_t>(s)]) k.on_lost(c.now_ns);
    }
    void on_order_done(Context&, const OrderResult&) override {}

    // A check that does not depend on our simulation: what the resting side of every
    // trade in the market had gained or lost five seconds later.
    struct Market {
        struct Waiting { int64_t due_ns; double px, qty; };
        std::deque<Waiting> waiting;
        double gain = 0, volume = 0;
    };
    std::vector<Market> market;
    const FrozenModel& model;
    std::vector<std::vector<MarketMaker>>& makers;
    std::vector<std::string> names;
    std::vector<const OrderBook*> books;
    TickSampler ticks;
    const Engine* engine = nullptr;
};
}  // namespace

int main(int argc, char** argv) {
    if (argc != 3 && !(argc == 5 && std::string(argv[3]) == "--csv")) { std::fprintf(stderr, "usage: research_maker SESSION MODEL [--csv FILE]\n"); return 2; }
    try {
        const FrozenModel model = FrozenModel::load(argv[2]);
        std::vector<std::vector<MarketMaker>> makers;
        auto lab = std::make_unique<Lab>(model, makers);
        Lab* l = lab.get();
        Runner run(std::move(lab), {}, {});
        l->engine = &run.engine();
        int64_t last = 0;
        read_session(argv[1], [&](const Record& r) { run.on_record(r); last = r.mono_ns; });
        std::string out = "symbol,distance_bps,kind,latency_ms,fills,volume,pnl_before_fees,break_even_bps,se_bps,edge_bps,after_5s_bps,closing_volume\n";
        for (size_t s = 0; s < makers.size(); ++s)
            for (MarketMaker& k : makers[s]) {
                k.on_lost(last);
                const MakerParams& p = k.params();
                const MakerStats& t = k.stats();
                char b[300];
                std::snprintf(b, sizeof b, "%s,%.1f,%s,%lld,%llu,%.0f,%.4f,%.4f,%.4f,%.4f,%.4f,%.0f\n", l->names[s].c_str(), p.distance_bps,
                              p.use_model ? "lean+model" : p.lean ? "lean" : "plain", static_cast<long long>(p.latency_ms), static_cast<unsigned long long>(t.fills),
                              t.volume, t.pnl(), t.break_even_bps(), t.break_even_se(), t.volume > 0 ? 1e4 * t.edge / t.volume : 0,
                              t.after_5s_volume > 0 ? 1e4 * t.after_5s / t.after_5s_volume : 0, t.closing_volume);
                out += b;
            }
        for (size_t s = 0; s < makers.size(); ++s)
            std::printf("%s: all resting orders in the market, 5 s after the trade: %+.3f bps\n", l->names[s].c_str(), 1e4 * l->market[s].gain / l->market[s].volume);
        if (argc == 5) { std::ofstream f(argv[4]); f << out; if (!f.flush()) throw std::runtime_error("cannot write the CSV file"); }
        else std::fputs(out.c_str(), stdout);
    } catch (const std::exception& e) { std::fprintf(stderr, "research_maker: %s\n", e.what()); return 1; }
}
