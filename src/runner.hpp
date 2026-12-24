// Drives a strategy, the risk gate and the simulated exchange from recorded or
// live Records.
// Live paper trading and replay
// both go through Runner::on_record, so there is one code path to trust.
#pragma once
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"
#include "risk.hpp"
#include "simulator.hpp"
#include "strategy.hpp"

namespace q {

// The journal holds everything that happened, one line per event:
//   order  the strategy decided; note = its signal
//   fill   one price level was taken
//   done   the order is finished; qty = total filled, note = outcome
//   blocked  the risk gate refused the order; note = reason
//   kill   trading stopped for good; note = reason. Orders refused after this are
//          counted, not listed. Orders noted "flatten" are the gate selling holdings.
// A predictor writes these instead (qty = horizon in milliseconds):
//   predict  price = mid price now, note = expected move in bps
//   score    price = entry mid price, note = outcome;exit mid price
//   void     the outcome is unknown because market data was lost
inline constexpr const char* kJournalColumns = "event,order,record,mono_ns,wall_ns,symbol,side,price_e8,qty_e8,fee_e8,note";

inline std::string journal_header(const Strategy& s, const SimParams& p, const RiskParams& k) {
    return "# strategy " + s.spec() + "\n# sim " + p.spec() + "\n# risk " + k.spec() + '\n' + kJournalColumns + '\n';
}

// Last line of a journal that was finished cleanly. The hash covers every book
// change, so it also catches differences that did not lead to an order.
inline std::string journal_footer(const Engine& e) {
    char b[40];
    std::snprintf(b, sizeof b, "# hash %016llx", static_cast<unsigned long long>(e.hash()));
    return b;
}

class Runner {
public:
    // Receives journal lines, without a newline.
    using Sink = std::function<void(const std::string&)>;

    Runner() = default;
    Runner(std::unique_ptr<Strategy> s, SimParams p, Sink sink, RiskParams k = {}) { set_strategy(std::move(s), p, std::move(sink), k); }

    // Before the first record only.
    void set_strategy(std::unique_ptr<Strategy> s, SimParams p, Sink sink, RiskParams k = {}) {
        strategy_ = std::move(s);
        params_ = p;
        limits_ = k;
        sink_ = std::move(sink);
    }

    void on_record(const Record& r) {
        engine_.on_record(r);
        ++records_;
        if (!strategy_) return;
        if (r.type == RecType::Meta) {
            syms_.clear();
            std::vector<std::string> names;
            for (const auto& [name, book] : engine_.books()) {
                syms_.push_back({name, &book});  // map nodes never move
                names.push_back(name);
            }
            sim_ = Simulator(params_, syms_.size());
            risk_ = RiskGate(limits_, syms_.size());
            strategy_->on_start(names);
            return;
        }
        Context ctx(r.mono_ns, orders_, &notes_);
        // Refusals reach the strategy with the next record, like an exchange's
        // answer would, so it cannot loop on them within one record.
        for (const OrderResult& x : std::exchange(refused_, {})) strategy_->on_order_done(ctx, x);
        uint64_t bad_audits = 0;
        for (size_t i = 0; i < syms_.size(); ++i) {
            Sym& s = syms_[i];
            const int id = static_cast<int>(i);
            bad_audits += s.book->stats().checks_failed;
            if (s.book->live() && (!s.was_live || s.book->last_id() != s.seen)) {
                s.seen = s.book->last_id();
                // The exchange acts first: earlier orders meet this book before
                // the strategy can react to it.
                sim_.on_book(id, s.book->book(), r.mono_ns, fills_, results_);
                report_fills(r);
                for (const OrderResult& x : results_)
                    if (!risk_.done(x)) strategy_->on_order_done(ctx, x);  // the gate's own orders are not the strategy's
                results_.clear();
                risk_.on_book(id, s.book->book(), r.mono_ns);
                strategy_->on_book(ctx, id, s.book->book());
            } else if (!s.book->live() && s.was_live) {
                risk_.on_book_lost(id);
                strategy_->on_book_lost(ctx, id);
            }
            s.was_live = s.book->live();
            if (engine_.trade_book() == s.book) strategy_->on_trade(ctx, id, engine_.trade());
        }
        for (const Note& n : notes_) line(n.event, n.id, r, n.symbol, n.up ? "up" : "down", n.px, n.qty, 0, n.text);
        notes_.clear();
        const int64_t lag = r.wall_ns - engine_.last_event_us() * 1000;
        if (r.type == RecType::Kill) risk_.kill("manual");
        if (bad_audits) risk_.kill("bad_audit");
        risk_.watch(sim_);
        report_kill(r);
        for (const Order& o : orders_) {
            const char* why = risk_.check(o, r.mono_ns, lag, sim_);
            if (!why) { submit(o, r, std::to_string(o.signal), false); continue; }
            refused_.push_back({orders_sent_, o.symbol, o.side, 0, Status::Blocked});
            if (!kill_reported_) line("blocked", orders_sent_, r, o.symbol, name(o.side), o.px, o.qty, 0, why);
            ++orders_sent_;
            report_kill(r);
        }
        orders_.clear();
        for (size_t i = 0; i < syms_.size() && risk_.killed(); ++i)
            if (const auto o = risk_.flatten(static_cast<int>(i), syms_[i].book->book(), r.mono_ns, lag, sim_)) submit(*o, r, "flatten", true);
    }

    Engine& engine() { return engine_; }
    const Engine& engine() const { return engine_; }
    const Strategy* strategy() const { return strategy_.get(); }
    const Simulator& sim() const { return sim_; }
    const RiskGate& risk() const { return risk_; }
    uint64_t journal_lines() const { return lines_; }

private:
    struct Sym {
        std::string name;
        const SymbolBook* book;
        bool was_live = false;
        int64_t seen = -1;
    };
    void submit(const Order& o, const Record& r, const std::string& note, bool by_gate) {
        line("order", orders_sent_, r, o.symbol, name(o.side), o.px, o.qty, 0, note);
        risk_.sent(orders_sent_, o, r.mono_ns, by_gate);
        sim_.submit(orders_sent_++, o, r.mono_ns);
    }
    void report_kill(const Record& r) {
        if (!risk_.killed() || kill_reported_) return;
        kill_reported_ = true;
        line("kill", 0, r, -1, "", 0, 0, 0, risk_.kill_reason());
    }
    static const char* name(OrderSide s) { return s == OrderSide::Buy ? "buy" : "sell"; }
    void report_fills(const Record& r) {
        for (const Fill& f : fills_) line("fill", f.order, r, f.symbol, name(f.side), f.px, f.qty, f.fee, "");
        for (const OrderResult& x : results_) line("done", x.order, r, x.symbol, name(x.side), 0, x.filled, 0, to_string(x.status));
        fills_.clear();
    }
    void line(const char* event, uint64_t order, const Record& r, int sym, const char* side, int64_t px, int64_t qty, int64_t fee,
              const std::string& note) {
        ++lines_;
        if (!sink_) return;
        std::string s = std::string(event) + ',' + std::to_string(order);
        for (int64_t v : {static_cast<int64_t>(records_ - 1), r.mono_ns, r.wall_ns}) s += ',' + std::to_string(v);
        s += ',' + (sym >= 0 && static_cast<size_t>(sym) < syms_.size() ? syms_[static_cast<size_t>(sym)].name : "") + ',' + side;
        for (int64_t v : {px, qty, fee}) s += ',' + std::to_string(v);
        sink_(s + ',' + note);
    }

    Engine engine_;
    std::unique_ptr<Strategy> strategy_;
    Sink sink_;
    std::vector<Sym> syms_;
    std::vector<Order> orders_;
    std::vector<Note> notes_;
    std::vector<Fill> fills_;
    std::vector<OrderResult> results_, refused_;
    SimParams params_;
    Simulator sim_;
    RiskParams limits_;
    RiskGate risk_;
    bool kill_reported_ = false;
    uint64_t records_ = 0, orders_sent_ = 0, lines_ = 0;
};

}  // namespace q
