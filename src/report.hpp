#pragma once
#include <cinttypes>
#include <cstdio>

#include "engine.hpp"
#include "risk.hpp"
#include "simulator.hpp"
#include "strategy.hpp"

namespace q {

inline void print_report(const Engine& e) {
    for (const auto& [sym, b] : e.books()) {
        const SymbolStats& s = b.stats();
        std::printf("%s: %s\n", sym.c_str(), b.live() ? "book live" : "book NOT live");
        if (b.live() && b.book().two_sided()) {
            const Level &bid = b.book().bids.at(0), &ask = b.book().asks.at(0);
            std::printf("  top of book      %.8f x %.8f | %.8f x %.8f\n", to_double(bid.qty), to_double(bid.px),
                        to_double(ask.px), to_double(ask.qty));
        }
        std::printf("  depth updates    %" PRIu64 " applied, %" PRIu64 " stale, %" PRIu64 " gaps\n", s.depth_updates,
                    s.stale_updates, s.depth_gaps);
        std::printf("  snapshots        %" PRIu64 " used, %" PRIu64 " too old\n", s.snapshots, s.snapshots_too_old);
        std::printf("  trades           %" PRIu64 ", %" PRIu64 " missing, %" PRIu64 " out of order\n", s.trades,
                    s.trades_missing, s.trades_out_of_order);
        std::printf("  book audits      %" PRIu64 " ok, %" PRIu64 " FAILED, %" PRIu64 " inconclusive, %" PRIu64 " also refreshed the book\n",
                    s.checks_ok, s.checks_failed, s.checks_skipped, s.refreshes);
        std::printf("  crossed books    %" PRIu64 "\n", s.crossed);
    }
    std::printf("connections: %" PRIu64 ", other messages: %" PRIu64 "\n", e.connections(), e.other_messages());
    std::printf("hash: %016" PRIx64 "\n", e.hash());
}

inline void print_trading(const Simulator& s) {
    const SimStats& t = s.stats();
    const auto n = [&](Status x) { return t.by_status[static_cast<size_t>(x)]; };
    const auto pct = [&](uint64_t w) { return t.closes ? 100.0 * static_cast<double>(w) / static_cast<double>(t.closes) : 0.0; };
    std::printf("SIMULATED trading (%s)\n", s.params().spec().c_str());
    std::printf("  orders           %" PRIu64 ": %" PRIu64 " filled, %" PRIu64 " partial, %" PRIu64 " unfilled, %" PRIu64
                " no data, %" PRIu64 " rejected, %" PRIu64 " in flight\n", t.orders, n(Status::Filled), n(Status::Partial), n(Status::Unfilled),
                n(Status::NoData), n(Status::NoCash) + n(Status::NoAsset) + n(Status::TooSmall), s.in_flight());
    std::printf("  volume           %.2f in %" PRIu64 " fills\n", to_double(t.volume), t.fills);
    std::printf("  P&L before fees  %+.8f\n", to_double(s.pnl_before_fees()));
    std::printf("  fees paid        %.8f\n", to_double(t.fees));
    std::printf("  P&L after fees   %+.8f (max drawdown %.2f)\n", to_double(s.pnl()), to_double(t.max_drawdown));
    std::printf("  winning sells    %.1f%% before fees, %.1f%% after fees, of %" PRIu64 "\n", pct(t.wins_before_fees),
                pct(t.wins_after_fees), t.closes);
}

inline void print_risk(const RiskGate& g) {
    std::printf("risk limits (%s)\n", g.params().spec().c_str());
    uint64_t total = 0;
    std::string why;
    for (const auto& [k, n] : g.blocked()) { total += n; why += (why.empty() ? ": " : ", ") + std::to_string(n) + ' ' + k; }
    std::printf("  orders refused   %" PRIu64 "%s\n", total, why.c_str());
    std::printf("  kill switch      %s\n", g.killed() ? ("PULLED: " + g.kill_reason()).c_str() : "not pulled");
}

inline void print_strategy(const Strategy& s, const Simulator& sim, const RiskGate& risk) {
    if (s.summary().empty()) { print_trading(sim); print_risk(risk); }
    else std::printf("%s\n", s.summary().c_str());
}

}  // namespace q
