// Re-runs a recorded session, optionally with a strategy.
//   --verify  rebuild the strategy that ran live and require the same journal
#include <chrono>
#include <fstream>

#include "predictor.hpp"
#include "report.hpp"
#include "runner.hpp"

int main(int argc, char** argv) {
    try {
        std::string dir, spec, sim, risk, out;
        bool verify = false;
        uint64_t max_records = UINT64_MAX;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            auto value = [&]() -> std::string {
                if (i + 1 >= argc) throw std::runtime_error("missing value for " + a);
                return argv[++i];
            };
            if (a == "--strategy") spec = value();
            else if (a == "--sim") sim = value();
            else if (a == "--risk") risk = value();
            else if (a == "--journal") out = value();
            else if (a == "--max-records") max_records = std::stoull(value());
            else if (a == "--verify") verify = true;
            else if (dir.empty() && !a.starts_with("--")) dir = a;
            else throw std::runtime_error("unexpected argument: " + a);
        }
        if (dir.empty()) {
            std::fprintf(stderr, "usage: replay <session> [--strategy SPEC] [--sim SPEC] [--risk SPEC] [--journal FILE] [--max-records N] [--verify]\n");
            return 2;
        }

        std::ifstream live;
        if (verify) {
            if (!spec.empty() || !sim.empty() || !risk.empty()) throw std::runtime_error("--verify takes all settings from the session");
            live.open(std::filesystem::path(dir) / "journal.csv");
            const auto setting = [&](const std::string& prefix) {
                std::string line;
                if (!std::getline(live, line) || !line.starts_with(prefix)) throw std::runtime_error("session has no valid journal.csv");
                return line.substr(prefix.size());
            };
            spec = setting("# strategy ");
            sim = setting("# sim ");
            risk = setting("# risk ");
            setting(q::kJournalColumns);
        }
        std::ofstream csv;
        uint64_t mismatches = 0;
        std::string first_mismatch;
        q::Runner run;
        if (!spec.empty()) {
            auto s = q::make_any_strategy(spec);
            const auto params = q::SimParams::parse(sim);
            const auto limits = q::RiskParams::parse(risk);
            if (!out.empty()) {
                csv.open(out);
                csv << q::journal_header(*s, params, limits);
            }
            run.set_strategy(std::move(s), params, [&](const std::string& line) {
                if (csv.is_open()) csv << line << '\n';
                if (!verify) return;
                std::string want;
                if (!std::getline(live, want)) want = "(nothing)";
                if (want != line && mismatches++ == 0) first_mismatch = "  live:   " + want + "\n  replay: " + line;
            }, limits);
        } else if (!out.empty() || !sim.empty() || !risk.empty()) {
            throw std::runtime_error("--journal, --sim and --risk need --strategy");
        }

        const auto t0 = std::chrono::steady_clock::now();
        uint64_t used = 0;
        const auto r = q::read_session(dir, [&](const q::Record& rec) { if (used < max_records) { ++used; run.on_record(rec); } });
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        q::print_report(run.engine());
        if (run.strategy()) {
            std::printf("strategy: %s\n", run.strategy()->spec().c_str());
            q::print_strategy(*run.strategy(), run.sim(), run.risk());
        }
        std::printf("replayed %llu records from %d file(s) in %.3f s\n", static_cast<unsigned long long>(used), r.files, s);
        if (r.truncated_files) std::printf("WARNING: %d file(s) end mid-write (recorder crashed?)\n", r.truncated_files);
        if (csv.is_open() && !csv.flush()) throw std::runtime_error("cannot write " + out);
        if (verify) {
            uint64_t extra = 0;
            std::string hash;
            for (std::string line; std::getline(live, line);) {
                if (line.starts_with("# hash ")) hash = line;
                else ++extra;
            }
            if (!mismatches && !hash.empty() && hash != q::journal_footer(run.engine())) {
                std::printf("NOT VERIFIED: same orders, but the order books differed\n  live:   %s\n  replay: %s\n", hash.c_str(),
                            q::journal_footer(run.engine()).c_str());
                return 1;
            }
            if (mismatches || extra) {
                std::printf("NOT VERIFIED: %llu different, %llu only in the live log\n%s\n", static_cast<unsigned long long>(mismatches),
                            static_cast<unsigned long long>(extra), first_mismatch.c_str());
                if (!mismatches) std::printf("  (expected after a crash: the last seconds of market data were not saved)\n");
                return 1;
            }
            std::printf("VERIFIED: live and replay produced the same %llu journal lines%s\n", static_cast<unsigned long long>(run.journal_lines()),
                        hash.empty() ? " (no final hash: the live run did not finish cleanly)" : " and the same book hash");
        }
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "replay failed: %s\n", ex.what());
        return 1;
    }
}
