// Records live Binance spot market data and maintains order books from it.
// Uses Binance's public market-data-only hosts: no account, no API key.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>

#include "net.hpp"
#include "predictor.hpp"
#include "report.hpp"
#include "runner.hpp"

using namespace q;

namespace {

constexpr const char* kWsHost = "data-stream.binance.vision";
constexpr const char* kRestHost = "data-api.binance.vision";

volatile std::sig_atomic_t g_stop = 0;

int64_t wall_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
int64_t mono_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Fetches REST snapshots on its own thread so the stream is never blocked.
class SnapshotFetcher {
public:
    struct Job { std::string symbol; RecType type; };
    struct Result { Job job; std::string body; };

    SnapshotFetcher() : thread_([this] { run(); }) {}
    ~SnapshotFetcher() {
        { std::lock_guard l(m_); stop_ = true; }
        cv_.notify_all();
        thread_.join();
    }
    void request(Job j) {
        { std::lock_guard l(m_); jobs_.push_back(std::move(j)); }
        cv_.notify_all();
    }
    bool poll(Result& r) {
        std::lock_guard l(m_);
        if (results_.empty()) return false;
        r = std::move(results_.front());
        results_.pop_front();
        return true;
    }

private:
    using Clock = std::chrono::steady_clock;

    void run() {
        std::unique_lock l(m_);
        for (;;) {
            cv_.wait(l, [this] { return stop_ || !jobs_.empty(); });
            if (stop_) return;
            Job j = std::move(jobs_.front());
            jobs_.pop_front();
            int wait_s = 1;
            for (;;) {  // a build snapshot is retried until it succeeds
                if (!wait_for_budget(l, j.type == RecType::Check ? 50 : 250)) return;
                l.unlock();
                std::string body, error;
                int pause = wait_s;
                try {
                    HttpResponse h = https_get(kRestHost, "/api/v3/depth?symbol=" + j.symbol + "&limit=" + (j.type == RecType::Check ? "1000" : "5000"));
                    if (h.status == 200) {
                        parse_snapshot(h.body);  // reject garbage before it is recorded
                        body = std::move(h.body);
                    } else {
                        error = "http " + std::to_string(h.status);
                        if (h.status == 429 || h.status == 418) {  // rate limited: obey the server
                            const std::string ra = header(h.head, "Retry-After");
                            pause = std::max(60, ra.empty() ? 0 : std::atoi(ra.c_str()));
                        }
                    }
                } catch (const std::exception& e) {
                    error = e.what();
                }
                l.lock();
                if (error.empty()) { results_.push_back({std::move(j), std::move(body)}); break; }
                std::fprintf(stderr, "snapshot %s: %s, waiting %d s\n", j.symbol.c_str(), error.c_str(), pause);
                if (cv_.wait_for(l, std::chrono::seconds(pause), [this] { return stop_; })) return;
                if (j.type != RecType::Snapshot) break;  // audits are periodic anyway
                wait_s = std::min(wait_s * 2, 30);
            }
        }
    }
    // Binance allows 6000 request weight per minute per IP; stay at half.
    bool wait_for_budget(std::unique_lock<std::mutex>& l, int weight) {
        for (;;) {
            const auto now = Clock::now();
            while (!spent_.empty() && now - spent_.front().first > std::chrono::seconds(60)) spent_.pop_front();
            int total = weight;
            for (auto& s : spent_) total += s.second;
            if (total <= 3000) { spent_.emplace_back(now, weight); return !stop_; }
            if (cv_.wait_for(l, std::chrono::seconds(1), [this] { return stop_; })) return false;
        }
    }

    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::deque<Result> results_;
    std::deque<std::pair<Clock::time_point, int>> spent_;
    bool stop_ = false;
    std::thread thread_;  // last: starts after everything above exists
};

// Fixed-size latency histogram, 1 us buckets up to 20 ms.
class Histogram {
public:
    void add(int64_t ns) { ++n_; ++b_[static_cast<size_t>(std::clamp<int64_t>(ns / 1000, 0, 19'999))]; }
    int64_t percentile_us(double p) const {
        uint64_t seen = 0;
        const auto want = static_cast<uint64_t>(p * static_cast<double>(n_));
        for (size_t i = 0; i < b_.size(); ++i) if ((seen += b_[i]) > want) return static_cast<int64_t>(i);
        return static_cast<int64_t>(b_.size());
    }
private:
    std::vector<uint64_t> b_ = std::vector<uint64_t>(20'000);
    uint64_t n_ = 0;
};

struct Options {
    std::string symbols = "BTCUSDT,ETHUSDT";
    std::string out = "data";
    std::string strategy;     // empty: record only
    std::string sim;          // simulated exchange settings
    std::string risk;         // risk limits
    int64_t seconds = 0;      // 0: until Ctrl-C
    int64_t check_every = 60;
    int64_t refresh_every = 300;
    int64_t drop_every = 0;   // fault injection: discard one message every N seconds
    int64_t cut_every = 0;    // fault injection: cut the connection every N seconds
};

Options parse_args(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (i + 1 >= argc) throw std::runtime_error("bad or incomplete option: " + a);
        const std::string v = argv[++i];
        if (a == "--symbols") o.symbols = v;
        else if (a == "--out") o.out = v;
        else if (a == "--strategy") o.strategy = v;
        else if (a == "--sim") o.sim = v;
        else if (a == "--risk") o.risk = v;
        else if (a == "--seconds") o.seconds = std::stoll(v);
        else if (a == "--check-every") o.check_every = std::stoll(v);
        else if (a == "--refresh-every") o.refresh_every = std::stoll(v);
        else if (a == "--test-drop-every") o.drop_every = std::stoll(v);
        else if (a == "--test-cut-every") o.cut_every = std::stoll(v);
        else throw std::runtime_error("unknown option: " + a);
    }
    if ((!o.sim.empty() || !o.risk.empty()) && o.strategy.empty()) throw std::runtime_error("--sim and --risk need --strategy");
    for (char& c : o.symbols) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != ',') throw std::runtime_error("bad symbol list");
    }
    return o;
}

class App {
public:
    explicit App(Options o) : opt_(checked(std::move(o))), writer_(session_dir()) {
        if (!opt_.strategy.empty()) start_strategy();
        put(RecType::Meta, "", opt_.symbols);
        std::string sep;
        target_ = "/stream?streams=";
        for (const auto& [s, _] : engine_.books()) {
            target_ += sep + lower(s) + "@depth@100ms/" + lower(s) + "@trade";
            sep = "/";
        }
        target_ += "&timeUnit=MICROSECOND";
        std::printf("recording %s to %s\n", opt_.symbols.c_str(), dir_.c_str());
    }

    void run() {
        start_ = next_status_ = next_drop_ = next_cut_ = mono_ns();
        next_status_ += 10 * kSec;
        next_check_ = start_ + std::min<int64_t>(opt_.check_every, 10) * kSec;
        next_refresh_ = start_ + opt_.refresh_every * kSec;
        next_drop_ += opt_.drop_every * kSec;
        int backoff = 1;
        while (!done()) {
            bool connected = false;
            try {
                WsClient ws(kWsHost, "443", target_);
                connected = true;
                put(RecType::Connected, "", kWsHost);
                next_cut_ = mono_ns() + opt_.cut_every * kSec;
                const int64_t t0 = mono_ns();
                stream(ws);
                if (mono_ns() - t0 > 60 * kSec) backoff = 1;
            } catch (const NetError& e) {
                std::fprintf(stderr, "connection: %s\n", e.what());
                if (connected) { put(RecType::Disconnected, "", e.what()); backoff = 1; }
                for (int64_t end = mono_ns() + backoff * kSec; !done() && mono_ns() < end; look_for_kill(mono_ns()))
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                backoff = std::min(backoff * 2, 30);
            }
        }
        writer_.flush();
        if (runner_.strategy() && !(journal_ << journal_footer(engine_) << std::endl)) throw std::runtime_error("cannot write journal.csv");
        std::printf("\n");
        print_report(engine_);
        if (runner_.strategy()) print_strategy(*runner_.strategy(), runner_.sim(), runner_.risk());
        std::printf("recorded %.1f MB raw, %.1f MB on disk\n", writer_.raw_bytes / 1e6, writer_.disk_bytes / 1e6);
        std::printf("our processing time per message: p50 %lld us, p99 %lld us, p99.9 %lld us\n",
                    ll(proc_.percentile_us(.5)), ll(proc_.percentile_us(.99)), ll(proc_.percentile_us(.999)));
        std::printf("verify with: ./build/replay %s%s\n", dir_.c_str(), runner_.strategy() ? " --verify" : "");
    }

private:
    static constexpr int64_t kSec = 1'000'000'000;
    static long long ll(int64_t v) { return v; }

    std::filesystem::path session_dir() {
        const time_t t = std::time(nullptr);
        tm g{};
        gmtime_r(&t, &g);
        char b[32];
        std::strftime(b, sizeof b, "%Y%m%dT%H%M%SZ", &g);
        dir_ = std::filesystem::path(opt_.out) / (std::string(b) + "_" + std::to_string(getpid()));
        return dir_;
    }
    static std::filesystem::path kill_file(const Options& o) { return std::filesystem::path(o.out) / "KILL"; }
    static Options checked(Options o) {
        if (!o.strategy.empty() && std::filesystem::exists(kill_file(o)))
            throw std::runtime_error("the kill switch is on: " + kill_file(o).string() + " exists. Delete it to allow trading again");
        return o;
    }
    // The kill file stops trading in every run that writes to the same folder.
    void look_for_kill(int64_t now) {
        if (!runner_.strategy() || runner_.risk().killed() || now < next_kill_look_) return;
        next_kill_look_ = now + kSec / 10;
        std::error_code e;
        if (std::filesystem::exists(kill_file(opt_), e) || e) put(RecType::Kill, "", e ? "cannot check the kill file" : "kill file");
    }
    void start_strategy() {
        auto s = make_any_strategy(opt_.strategy);
        const SimParams p = SimParams::parse(opt_.sim);
        const RiskParams k = RiskParams::parse(opt_.risk);
        journal_.open(dir_ / "journal.csv");
        journal_ << journal_header(*s, p, k) << std::flush;
        runner_.set_strategy(std::move(s), p, [this](const std::string& line) {
            // Flushed every time, so a crash cannot hide an order that was sent.
            if (!(journal_ << line << '\n' << std::flush)) throw std::runtime_error("cannot write journal.csv");
            if (line.starts_with("kill,")) std::fprintf(stderr, "KILL SWITCH PULLED: %s. No more orders in this run.\n", line.substr(line.rfind(',') + 1).c_str());
        }, k);
    }
    bool done() const { return g_stop || (opt_.seconds && mono_ns() - start_ >= opt_.seconds * kSec); }

    // The only way anything reaches the engine: record first, then process.
    void put(RecType type, std::string_view symbol, std::string_view payload) {
        const Record r{type, wall_ns(), mono_ns(), symbol, payload};
        writer_.append(r);
        if (type == RecType::Kill) writer_.flush();
        runner_.on_record(r);
    }

    void stream(WsClient& ws) {
        std::string msg;
        int64_t last_msg = mono_ns();
        while (!done()) {
            const auto got = ws.recv(msg);
            const int64_t now = mono_ns();
            look_for_kill(now);
            if (got == WsClient::Message) {
                last_msg = now;
                if (opt_.drop_every && now >= next_drop_ && msg.find("@depth") != std::string::npos) {
                    next_drop_ = now + opt_.drop_every * kSec;
                    std::fprintf(stderr, "test: dropped one depth message\n");
                } else {
                    put(RecType::Stream, "", msg);
                    proc_.add(mono_ns() - now);
                }
            } else if (now - last_msg > 10 * kSec) {
                throw NetError("no data for 10 s");
            }
            if (opt_.cut_every && now >= next_cut_) throw NetError("test: connection cut");

            SnapshotFetcher::Result r;
            while (fetcher_.poll(r)) put(r.job.type, r.job.symbol, r.body);
            for (std::string& s : engine_.take_snapshot_requests()) fetcher_.request({std::move(s), RecType::Snapshot});
            if (opt_.check_every && now >= next_check_) {
                next_check_ = now + opt_.check_every * kSec;
                for (const auto& [s, b] : engine_.books()) if (b.live()) fetcher_.request({s, RecType::Check});
            }
            if (opt_.refresh_every && now >= next_refresh_) {
                next_refresh_ = now + opt_.refresh_every * kSec;
                for (const auto& [s, b] : engine_.books()) if (b.live()) fetcher_.request({s, RecType::Refresh});
            }
            if (now >= next_status_) { next_status_ = now + 10 * kSec; status(); }
        }
    }

    void status() const {
        for (const auto& [s, b] : engine_.books()) {
            const SymbolStats& t = b.stats();
            const bool ok = b.live() && b.book().two_sided();
            std::printf("%-9s %-7s bid %.2f ask %.2f | updates %llu gaps %llu | trades %llu missing %llu | audits %llu ok %llu bad\n",
                        s.c_str(), ok ? "live" : "syncing", ok ? to_double(b.book().bids.at(0).px) : 0.0,
                        ok ? to_double(b.book().asks.at(0).px) : 0.0, ull(t.depth_updates), ull(t.depth_gaps),
                        ull(t.trades), ull(t.trades_missing), ull(t.checks_ok), ull(t.checks_failed));
        }
        if (runner_.strategy() && !runner_.strategy()->summary().empty()) std::printf("%s\n", runner_.strategy()->summary().c_str());
        else if (runner_.strategy())
            std::printf("simulated P&L after fees %+.4f, %llu orders%s\n", to_double(runner_.sim().pnl()), ull(runner_.sim().stats().orders),
                        runner_.risk().killed() ? (", KILLED: " + runner_.risk().kill_reason()).c_str() : "");
        std::fflush(stdout);
    }
    static unsigned long long ull(uint64_t v) { return v; }

    Options opt_;
    std::filesystem::path dir_;
    RecordWriter writer_;
    std::ofstream journal_;
    Runner runner_;
    Engine& engine_ = runner_.engine();
    SnapshotFetcher fetcher_;
    Histogram proc_;
    std::string target_;
    int64_t start_ = 0, next_status_ = 0, next_check_ = 0, next_refresh_ = 0, next_drop_ = 0, next_cut_ = 0, next_kill_look_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGINT, [](int) { g_stop = 1; });
    std::signal(SIGTERM, [](int) { g_stop = 1; });
    std::signal(SIGPIPE, SIG_IGN);
    // Closing the terminal stops the recorder cleanly, unless it was started
    // detached (scripts/record_detached.sh), where hang-ups stay ignored.
    if (std::signal(SIGHUP, SIG_IGN) != SIG_IGN) std::signal(SIGHUP, [](int) { g_stop = 1; });
    try {
        App(parse_args(argc, argv)).run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "recorder failed: %s\n", e.what());
        return 1;
    }
}
