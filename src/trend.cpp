// Trend rule: backtests, robustness list and forward test. See research/03_specification.md.
//   trend dev | historical | whole | robustness     past prices from research/history/
//   trend paper                                     one update of the forward test (needs the network)
//   trend report                                    its status or verdict (asks only for the server time)
//   trend verify                                    recomputes its journal from the stored candles
// Run it from the project folder. Prices are scored only when the guarded files are those of an
// annotated tag freeze-N. Simulated money; no orders, no account.
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <charconv>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>

#include "klines.hpp"
#include "net.hpp"
#include "trend.hpp"

#ifndef TREND_IDS
#define TREND_IDS ""  // git blob ids of the sources this binary was built from; set by the Makefile
#endif

namespace q::trend {

namespace fs = std::filesystem;
inline constexpr int64_t kLastHistorical = day_of(2026, 10, 22), kForwardDays = 730, kDeadline = 760, kPage = 1000;

// Section 6.3. The Makefile builds the ids of the sources, in this order, into the program.
inline constexpr const char* kSources[] = {"research/03_specification.md", "Makefile", "src/trend.cpp", "src/trend.hpp", "src/klines.hpp", "src/fixed.hpp",
                                           "src/messages.hpp", "src/order_book.hpp", "src/net.hpp", "src/history.cpp"};
inline constexpr PerCoin<const char*> kHistory{"research/history/BTCUSDT_1h.csv", "research/history/ETHUSDT_1h.csv"};

struct Config {
    fs::path root = ".";
    std::string built_from = TREND_IDS;
    int64_t first_day = kFirstDay;                         // tests use a short history
    std::function<HttpResponse(const std::string&)> get = [](const std::string& t) { return https_get("data-api.binance.vision", t); };
    // Dates lines of the run log, and stands in for the server when the source is closed (9.4). Decides no trade.
    std::function<int64_t()> clock_ms = [] { return static_cast<int64_t>(std::time(nullptr)) * 1000; };
    std::function<void(const std::string&)> after_write;   // tests stop the program here
    std::function<void()> before_m = [] {};                // tests make the constant mix fail here
    fs::path data() const { return root / "data" / "trend"; }
    fs::path research(const std::string& name) const { return root / "research" / name; }
};

// ---------------------------------------------------------------- files

static std::string fmt(const char* f, auto... v) {
    char b[1024];
    std::snprintf(b, sizeof b, f, v...);
    return b;
}
static std::string pct(double v) { return fmt("%.2f%%", 100 * v); }
static std::string money(int64_t v) { return fmt("%lld.%08lld", static_cast<long long>(v / kScale), static_cast<long long>(v % kScale)); }

static std::string read_file(const fs::path& p, bool optional = false) {
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        if (optional && !fs::exists(p)) return "";
        throw std::runtime_error("cannot read " + p.string());
    }
    std::ostringstream s;
    s << f.rdbuf();
    if (f.bad()) throw std::runtime_error("cannot read " + p.string());
    return s.str();
}

// Temporary file, flush to disk, rename: a crash leaves the old or the new file, never half of one.
static void write_file(const Config& c, const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    const std::string tmp = p.string() + ".part";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) throw std::runtime_error("cannot write " + tmp);
    size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n <= 0) { ::close(fd); throw std::runtime_error("cannot write " + tmp); }
        done += static_cast<size_t>(n);
    }
    const bool ok = ::fsync(fd) == 0;
    if (::close(fd) != 0 || !ok) throw std::runtime_error("cannot write " + tmp);
    if (c.after_write) c.after_write(p.filename().string() + ".part");
    fs::rename(tmp, p);
    if (const int dir = ::open(p.parent_path().c_str(), O_RDONLY); dir >= 0) { ::fsync(dir); ::close(dir); }
    if (c.after_write) c.after_write(p.filename().string());
}
static void append(const Config& c, const fs::path& p, const std::string& text) { write_file(c, p, read_file(p, true) + text); }

static std::string sha256(const std::string& s) {
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned n = 0;
    if (EVP_Digest(s.data(), s.size(), d, &n, EVP_sha256(), nullptr) != 1) throw std::runtime_error("sha256 failed");
    std::string r;
    for (unsigned i = 0; i < n; ++i) r += fmt("%02x", d[i]);
    return r;
}

class Lock {  // one program at a time; the system releases it when the process ends
public:
    explicit Lock(const Config& c) {
        fs::create_directories(c.data());
        fd_ = ::open((c.data() / "lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (fd_ < 0) throw std::runtime_error("cannot open the lock file");
        if (flock(fd_, LOCK_EX | LOCK_NB) != 0) { ::close(fd_); throw std::runtime_error("another copy is running"); }
    }
    ~Lock() { ::close(fd_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
private:
    int fd_;
};

static std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> v;
    std::istringstream f(s);
    for (std::string x; std::getline(f, x, by);) v.push_back(x);
    return v;
}
static int64_t number(const std::string& s) {
    int64_t v = 0;
    const auto [p, e] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (e != std::errc{} || p != s.data() + s.size()) throw std::runtime_error("bad number: " + s);
    return v;
}
static int64_t parse_date(const std::string& s) {
    int y = 0;
    unsigned m = 0, d = 0;
    if (std::sscanf(s.c_str(), "%4d-%2u-%2u", &y, &m, &d) != 3 || date(day_of(y, m, d)) != s) throw std::runtime_error("bad date: " + s);
    return day_of(y, m, d);
}
static std::string utc(int64_t ms) { return date(ms / kDay) + fmt(" %02lld:%02lld:%02lld", static_cast<long long>(ms % kDay / kHour), static_cast<long long>(ms % kHour / 60'000), static_cast<long long>(ms % 60'000 / 1000)); }

static Candle parse_row(const std::string& row) {
    const auto v = split(row, ',');
    if (v.size() != 8) throw std::runtime_error("bad candle row: " + row);
    return {number(v[0]), parse_fixed(v[1]), parse_fixed(v[2]), parse_fixed(v[3]), parse_fixed(v[4]), parse_fixed(v[5])};
}
static Candles parse_candles(const std::string& text, const std::string& name) {
    if (!text.starts_with(kKlineHeader)) throw std::runtime_error("no candle file: " + name);
    if (text.back() != '\n') throw std::runtime_error("incomplete last row in " + name);
    Candles c;
    for (const auto& row : split(text.substr(std::string(kKlineHeader).size()), '\n')) c.push_back(parse_row(row));
    sort_candles(c);
    return c;
}

// ---------------------------------------------------------------- freeze (6.3, 9.1)

struct Freeze {
    int64_t number = 0, committed_s = 0;
    std::string commit, reason;  // reason: the tag message, one line
    std::string name() const { return "freeze-" + std::to_string(number); }
};
struct Frozen {
    std::vector<Freeze> all;  // freeze-1, freeze-2, ...
    size_t at = 0;            // the one this program and these files belong to
    int64_t f0 = 0;
    std::string head;
    const Freeze& now() const { return all.at(at); }
    // For the forward test a freeze does not count if the next one came before F0 (6.4).
    bool counts(size_t i) const { return i + 1 == all.size() || all[i + 1].committed_s >= f0 * 86'400; }
};

static std::string git(const Config& c, const std::string& args) {
    const std::string root = c.root.string();
    if (root.find('\'') != std::string::npos) throw std::runtime_error("the folder name contains a quote");
    FILE* p = popen(("git -C '" + root + "' " + args + " 2>/dev/null").c_str(), "r");
    if (!p) throw std::runtime_error("cannot run git");
    std::string out;
    char b[4096];
    for (size_t n; (n = std::fread(b, 1, sizeof b, p)) > 0;) out.append(b, n);
    if (pclose(p) != 0) throw std::runtime_error("refused: git failed: " + args);
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}

// Everything that must hold before a real price is scored. There is no option to switch it off.
static Frozen load_freezes(const Config& c, bool newest_only) {
    Frozen z;
    std::set<int64_t> tags;
    for (const auto& t : split(git(c, "tag -l 'freeze-*'"), '\n'))
        if (const std::string n = t.substr(7); !n.empty() && n[0] != '0' && n.size() < 10 && n.find_first_not_of("0123456789") == std::string::npos) tags.insert(number(n));
    if (tags.empty()) throw std::runtime_error("refused: real prices need a freeze, the annotated tag freeze-1");
    if (*tags.rbegin() != static_cast<int64_t>(tags.size())) throw std::runtime_error("refused: a freeze tag is missing; the tags must be freeze-1, freeze-2, ...");

    // Ids of files, separated by spaces.
    const auto ids = [&](std::string command, const std::string& before, const auto& files, const char* otherwise = "") {
        for (const char* f : files) command += " '" + before + f + "'";
        std::string r = git(c, command + otherwise);
        std::replace(r.begin(), r.end(), '\n', ' ');
        return r;
    };
    std::vector<const char*> guarded(std::begin(kSources), std::end(kSources));
    guarded.insert(guarded.end(), kHistory.begin(), kHistory.end());
    const std::string sources = ids("hash-object --", "", kSources), present = ids("hash-object --", "", guarded);
    std::optional<size_t> match;
    for (int64_t n : tags) {
        Freeze f;
        f.number = n;
        const std::string ref = "refs/tags/" + f.name();
        const bool annotated = git(c, "cat-file -t " + ref) == "tag";
        if (n == 1 && !annotated) throw std::runtime_error("refused: freeze-1 is not an annotated tag");
        f.commit = git(c, "rev-parse --verify '" + ref + "^{commit}'");
        f.committed_s = number(git(c, "show -s --format=%ct " + f.commit));
        f.reason = git(c, "for-each-ref --format='%(contents:subject) %(contents:body)' " + ref);
        std::replace(f.reason.begin(), f.reason.end(), '\n', ' ');
        if (annotated && n > 1 && f.reason.empty()) throw std::runtime_error("refused: the message of " + f.name() + " must give the reason");
        if (annotated && ids("rev-parse", f.commit + ':', guarded, " 2>/dev/null || echo none") == present) match = z.all.size();
        z.all.push_back(f);
    }
    if (!match) throw std::runtime_error("refused: the guarded files (6.3) are not those of any annotated freeze tag");
    if (newest_only && *match + 1 != z.all.size()) throw std::runtime_error("refused: these files belong to " + z.all[*match].name() + ", but " + z.all.back().name() + " exists");
    if (c.built_from != sources) throw std::runtime_error("refused: this program was not built from the present sources; run make");
    z.at = *match;
    z.f0 = z.all[0].committed_s / 86'400 + 8;
    if (z.f0 <= kSeal) throw std::runtime_error("refused: the forward test would begin in the sealed days");
    z.head = git(c, "rev-parse HEAD");
    return z;
}

static void log_run(const Config& c, const std::string& command, const Frozen& z, int64_t now_ms) {
    const auto path = c.research("run_log.csv");
    append(c, path, (fs::exists(path) ? "" : "utc,command,freeze,head_commit\n") + utc(now_ms) + ',' + command + ',' + z.now().name() + ',' + z.head + '\n');
}
static fs::path result_path(const Config& c, const std::string& name, const Freeze& f) { return c.research(name + "-" + f.name() + ".txt"); }
// The rest of the first line that starts with `key`, or "".
static std::string field(const std::string& text, const std::string& key) {
    for (const auto& line : split(text, '\n')) if (line.starts_with(key)) return line.substr(key.size());
    return "";
}
// The least favourable verdict counts, the newest among equals (6.4). Empty entries are skipped.
static std::optional<size_t> least_favourable(const std::vector<std::string>& v) {
    static const std::vector<std::string> order{"FAIL", "NO VERDICT", "NOT VALID", "INCONCLUSIVE", "PASS"};
    std::optional<size_t> r;
    size_t best = order.size();
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i].empty()) continue;
        const size_t rank = static_cast<size_t>(std::find(order.begin(), order.end(), v[i]) - order.begin());
        if (rank == order.size()) throw std::runtime_error("unknown verdict in a result file: " + v[i]);
        if (rank <= best) { best = rank; r = i; }
    }
    return r;
}

// ---------------------------------------------------------------- historical data (1.2, 4)

struct Data {
    Market m;
    std::string notes;  // printed with every result
};

// A jump is used as received, but every claim names it (4).
static std::string jump_text(const Market& m) {
    std::string s;
    for (size_t k = 0; k < kCoins; ++k) for (int64_t t : jumps(m[k])) s += (s.empty() ? "" : ", ") + std::string(kSymbols[k]) + ' ' + utc(t);
    return s;
}
static std::string jump_warning(const Market& m) { const auto s = jump_text(m); return s.empty() ? "" : "WARNING: the price more than doubled or halved, used as received: " + s + '\n'; }
static std::string jump_claim(const Market& m) { const auto s = jump_text(m); return s.empty() ? "" : " The price more than doubled or halved from one candle to the next, and was used as received: " + s + "."; }

static Data load_history(const Config& c) {
    Data d;
    for (size_t k = 0; k < kCoins; ++k) {
        const auto path = c.root / kHistory[k];
        const std::string text = read_file(path);
        const auto& v = d.m[k] = parse_candles(text, path.string());
        if (v.empty() || v.front().t < c.first_day * kDay || v.front().t >= (c.first_day + 1) * kDay) throw std::runtime_error(path.string() + " must start on " + date(c.first_day));
        if (v.back().t >= kSeal * kDay) throw std::runtime_error(path.string() + " contains sealed days");
        if (v.back().t != kSeal * kDay - kHour) throw std::runtime_error(path.string() + " must reach the end of " + date(kSeal - 1));
        const Gaps g = count_gaps(v);
        d.notes += fmt("%s  sha256 %s\n         %zu candles, %lld gaps (%lld hours, longest %lld), %lld without volume\n", kSymbols[k], sha256(text).c_str(), v.size(),
                       static_cast<long long>(g.gaps), static_cast<long long>(g.hours), static_cast<long long>(g.longest), static_cast<long long>(g.zero_volume));
    }
    const Closes closes = daily_closes(d.m, c.first_day, kSeal - 1);
    d.notes += fmt("no data (close carried forward): %zu days BTC, %zu days ETH\n", closes.no_data[0].size(), closes.no_data[1].size()) + jump_warning(d.m);
    return d;
}

// ---------------------------------------------------------------- results (5, 7, 8)

struct Table {
    std::array<Run, 7> run;
    PerCoin<int64_t> s{}, m{};  // average weights really held; s is also M's target
    bool valid = false;
    const Run& of(Rule r) const { return run[static_cast<size_t>(r)]; }
};

enum class Set : uint8_t { All, OnlySAndM, WithoutM };
static Table evaluate(const Market& m, const Prepared& x, const Params& p, const Span& s, Set set = Set::All) {
    Table t;
    const auto go = [&](Rule r) { t.run[static_cast<size_t>(r)] = run_rule(r, m, x, p, s, t.s); };
    go(Rule::S);
    t.s = t.of(Rule::S).average_weight();
    if (set != Set::WithoutM) {
        go(Rule::M);
        t.m = t.of(Rule::M).average_weight();
        t.valid = comparable(t.s, t.m);
    }
    if (set != Set::OnlySAndM) for (Rule r : {Rule::V, Rule::H, Rule::B, Rule::A200, Rule::Cash}) go(r);
    return t;
}
static Metrics whole(const Run& r) { return measure(r.start, r.equity()); }

// The days from .. to of a run, as if they were a period of their own.
static Metrics part(const Run& r, int64_t from, int64_t to) {
    int64_t start = r.start;
    std::vector<int64_t> e;
    for (const auto& d : r.days) { if (d.day < from) start = d.equity; else if (d.day <= to) e.push_back(d.equity); }
    return measure(start, e);
}
static std::string ppm(int64_t w) { return pct(static_cast<double>(w) / 1e6); }
static std::string exposure(const PerCoin<int64_t>& w) { return ppm(w[0] + w[1]) + " (BTC " + ppm(w[0]) + ", ETH " + ppm(w[1]) + ")"; }
static std::string weights(const Table& t) {
    return fmt("average weight in ppm: S %lld BTC, %lld ETH; M %lld BTC, %lld ETH: %s", static_cast<long long>(t.s[0]), static_cast<long long>(t.s[1]), static_cast<long long>(t.m[0]), static_cast<long long>(t.m[1]),
               t.valid ? "inside the tolerance" : "OUTSIDE THE TOLERANCE");
}

// Without Sharpe and volatility while the forward test is running: D must not be readable before the end.
static std::string table_text(const Table& t, const Params& p, bool with_sharpe) {
    std::string s = "portfolio            net  yearly  volat. Sharpe     MDD  longest  exposure  turnover  fills  fees+slippage  worst day\n";
    double share = 0;
    for (size_t i = 0; i < t.run.size(); ++i) {
        const Run& r = t.run[i];
        if (r.days.empty()) continue;  // M could not be calculated
        const Metrics m = whole(r);
        double equity = 0, held = 0, traded = 0, cost = 0;
        for (const auto& d : r.days) { equity += to_double(d.equity); held += static_cast<double>(d.weight[0] + d.weight[1]) / 1e6; }
        for (const auto& f : r.fills) { traded += to_double(f.value); cost += to_double(f.fee + f.slippage); share = std::max(share, f.share); }
        const double n = static_cast<double>(m.days);
        s += fmt("%-15s %8s %7s %7s %6s %7s %6lldd %9s %8.1fx %6zu %14.2f %10s\n", kRuleNames[i], pct(m.net).c_str(), pct(m.yearly).c_str(), with_sharpe ? pct(m.volatility).c_str() : "-", with_sharpe ? fmt("%.2f", m.sharpe).c_str() : "-",
                 pct(m.mdd).c_str(), static_cast<long long>(m.longest_drawdown), pct(held / n).c_str(), traded / (equity / n) / (n / 365), r.fills.size(), cost, pct(m.worst).c_str());
    }
    s += "\nFinal sale (in the result, not in fills, turnover, fees or exposure), value and cost:\n";
    for (size_t i = 0; i < t.run.size(); ++i) if (!t.run[i].days.empty()) s += fmt("  %-15s %12.2f %8.2f\n", kRuleNames[i], to_double(t.run[i].sale_value), to_double(t.run[i].sale_cost));
    s += (t.of(Rule::M).days.empty() ? "" : weights(t) + '\n') + fmt("Largest order: %.5f%% of the traded value of its candle%s\n", 100 * share, share > 0.001 ? "  WARNING: above 0.1%" : "");
    if (const int64_t d = t.of(Rule::S).stopped) s += "Drawdown stop of S on " + date(d) + '\n';
    s += "\nresult per year ";
    const auto& days = t.of(Rule::S).days;
    const int y0 = static_cast<int>(civil(days.front().day).year()), y1 = static_cast<int>(civil(days.back().day).year());
    for (int y = y0; y <= y1; ++y) s += fmt("%9d", y);
    for (size_t i = 0; i < t.run.size(); ++i) {
        if (t.run[i].days.empty()) continue;
        s += fmt("\n%-16s", kRuleNames[i]);
        for (int y = y0; y <= y1; ++y) s += fmt("%9s", pct(part(t.run[i], day_of(y, 1, 1), day_of(y, 12, 31)).net).c_str());
    }
    return s + "\n(first and last year may be incomplete)\nSettings: " + p.spec() + '\n';
}

struct Intervals { std::string text; Boot worst; };  // worst: S - M with the largest p

static Intervals intervals(const Table& t, bool with_p) {
    const auto r = [&](Rule x) { return returns(t.of(x).start, t.of(x).equity()); };
    const std::vector<std::vector<double>> rivals{r(Rule::M), r(Rule::V), r(Rule::H)};
    Intervals v;
    v.worst.p = 0;
    v.text = "Sharpe difference         D  block    90% interval      standard error" + std::string(with_p ? "         p\n" : "\n");
    std::array<std::vector<Boot>, 3> b;
    for (size_t i = 0; i < 3; ++i) b[i] = bootstrap(r(Rule::S), rivals, std::array<uint64_t, 3>{10, 20, 60}[i]);
    for (size_t j = 0; j < 3; ++j)
        for (const auto& k : b) {
            v.text += fmt("S - %-14s %+9.3f  %5lld  %+7.3f to %+7.3f  %14.3f", std::array<const char*, 3>{"M (primary)", "V", "H"}[j], k[j].d, static_cast<long long>(k[j].block), k[j].lo, k[j].hi, k[j].se);
            v.text += with_p && j == 0 ? fmt("  %.6f\n", k[j].p) : "\n";
        }
    for (const auto& k : b) if (k[0].p > v.worst.p) v.worst = k[0];
    return v;
}

static std::string joined(const std::vector<std::string>& v) { std::string s; for (const auto& x : v) s += (s.empty() ? "" : "; ") + x; return s; }
static std::string less_than_h(double s, double h) { return s < h ? " The trend rule returned less than buy and hold: " + pct(s) + " against " + pct(h) + "." : ""; }

// The exact sentences of section 7.6 for a complete test.
static std::string wording(const Judgement& j, bool forward, const Table& t) {
    const std::string why = joined(j.reasons), weak = " The test is weak, so it does not prove that the rule is useless.";
    if (j.verdict == Verdict::NotValid)
        return std::string(forward ? "On 730 days of new data" : "On past prices") + ", no fair comparison was possible: the average exposure was " + exposure(t.s) + " for the trend rule and " + exposure(t.m) + " for the constant mix. There is no verdict.";
    if (forward) switch (j.verdict) {
        case Verdict::Pass: return "On 730 days recorded after the rules were frozen, the trend rule had a better risk-adjusted result and a smaller largest fall than a constant mix with the same average exposure. This is one period of simulated trading. It is no guarantee for the future.";
        case Verdict::Fail: return "On 730 days of new data, the trend rule did not meet our conditions: " + why + ". We do not recommend it." + weak;
        default: return "On 730 days of new data, the result is not distinguishable from chance or missed a condition: " + why + ". No conclusion can be drawn.";
    }
    switch (j.verdict) {
        case Verdict::Pass: return "On past prices whose general path we already knew, the trend rule had a better risk-adjusted result and a smaller largest fall than a constant mix with the same average exposure. This is promising, not proof. It does not show that the rule beats holding Bitcoin.";
        case Verdict::Fail: return "On past prices, the trend rule did not meet our conditions: " + why + ". This gives no support for using it." + weak;
        default: return "On past prices, the trend rule looked better than a constant mix with the same exposure, but " + why + ". No conclusion can be drawn.";
    }
}

struct Final { Judgement judgement; std::string text, claim, numbers; };  // claim: wording and the sentence about H

static Final final_verdict(const Market& m, const Prepared& x, const Span& s, const Table& t, double limit, bool forward) {
    Params costly;
    costly.slip = 1'000;
    const Table c = evaluate(m, x, costly, s, Set::OnlySAndM);
    const Intervals v = intervals(t, true);
    const Metrics a = whole(t.of(Rule::S)), b = whole(t.of(Rule::M));
    const double h = whole(t.of(Rule::H)).net;
    Evidence e;
    e.net_s = a.net; e.over_v = a.sharpe - whole(t.of(Rule::V)).sharpe; e.stopped = t.of(Rule::S).stopped != 0;
    e.valid = t.valid && c.valid;
    e.d = a.sharpe - b.sharpe; e.mdd_s = a.mdd; e.mdd_m = b.mdd;
    e.p = v.worst.p; e.limit = limit; e.d_pessimistic = whole(c.of(Rule::S)).sharpe - whole(c.of(Rule::M)).sharpe;
    Final f;
    f.judgement = judge(e);
    f.text = v.text + fmt("p = %.6f (largest of the three), limit %g\nD with pessimistic costs: %+.3f; ", e.p, limit, e.d_pessimistic) + weights(c) + "\n\n";
    for (const auto& r : f.judgement.reasons) f.text += "condition: " + r + '\n';
    for (const auto& r : f.judgement.unmet) f.text += "also missing for a pass: " + r + '\n';
    f.claim = wording(f.judgement, forward, t) + less_than_h(a.net, h);
    f.numbers = fmt(" [D %+.3f, 90%% interval %+.3f to %+.3f, p = %.4f with limit %g; largest fall %s for the rule and %s for the mix; ", e.d, v.worst.lo, v.worst.hi, e.p, limit, pct(a.mdd).c_str(), pct(b.mdd).c_str()) +
                "net return " + pct(a.net) + " for the rule and " + pct(h) + " for buy and hold; average exposure " + exposure(t.s) + " for the rule and " + exposure(t.m) + " for the mix.]";
    return f;
}

struct Variant { std::string group, name; Params p; };

static std::vector<Variant> variants() {
    std::vector<Variant> v;
    const auto add = [&](const char* group, const char* name, auto change) { Params p; change(p); v.push_back({group, name, p}); };
    add("lookbacks", "without 5 and 10", [](Params& p) { p.lookbacks = {20, 30, 60, 90, 150, 250, 360}; });
    add("lookbacks", "without 250 and 360", [](Params& p) { p.lookbacks = {5, 10, 20, 30, 60, 90, 150}; });
    add("lookbacks", "all times 0.8", [](Params& p) { p.lookbacks = {4, 8, 16, 24, 48, 72, 120, 200, 288}; });
    add("target", "20%", [](Params& p) { p.target_ppm = 200'000; });
    add("target", "30%", [](Params& p) { p.target_ppm = 300'000; });
    add("window", "60 days", [](Params& p) { p.window = 60; });
    add("window", "120 days", [](Params& p) { p.window = 120; });
    add("band", "none", [](Params& p) { p.band = -1; });
    add("band", "40%", [](Params& p) { p.band = 40; });
    add("cost", "pessimistic", [](Params& p) { p.slip = 1'000; });
    add("cost", "stress", [](Params& p) { p.slip = 2'000; });
    add("fill", "d 00:00", [](Params& p) { p.first_hour = 0; });
    add("fill", "d 02:00", [](Params& p) { p.first_hour = 2; });
    add("fill", "d+1 01:00", [](Params& p) { p.first_hour = 25; });
    add("day start", "08:00", [](Params& p) { p.shift_hours = 8; });
    add("day start", "16:00", [](Params& p) { p.shift_hours = 16; });
    add("coins", "BTC only", [](Params& p) { p.use = {true, false}; });
    add("coins", "ETH only", [](Params& p) { p.use = {false, true}; });
    add("bad data", "late fill +5000 ppm", [](Params& p) { p.late_slip = 5'000; });
    return v;
}

struct Period { const char* name; int64_t first, last; bool good = false; int fallen = 0; };  // good: D of S above 0; fallen: variants with D <= 0
static constexpr const char* kFragile = " The result is fragile: it disappears under small changes or in the longer period.";
static bool weak_period(const Period& p) { return !p.good || p.fallen >= 5; }
// The first period is that of the claim; a historical claim also looks at the whole period (8).
static bool is_fragile(const std::vector<Period>& p) { return p[0].good && std::any_of(p.begin(), p.end(), weak_period); }

// S and the 19 variants in each period. `end`: last day of the data that may be used.
static std::string variant_rows(const Market& m, int64_t first_day, int64_t end, int64_t f0, std::vector<Period>& periods) {
    std::string s = "group      variant               period              D    MDD S    MDD M     net S  fills\n";
    auto all = variants();
    all.insert(all.begin(), {"base", "S as specified", Params{}});
    for (size_t i = 0; i < all.size(); ++i) {
        const Params& p = all[i].p;
        const int64_t last = p.shift_hours ? end - 1 : end;  // a shifted day ends after midnight
        const Prepared x(m, first_day, last, p);
        for (Period& q : periods) {
            const Table t = evaluate(m, x, p, {.first = q.first, .last = std::min(q.last, last), .f0 = f0}, Set::OnlySAndM);
            const Metrics a = whole(t.of(Rule::S)), b = whole(t.of(Rule::M));
            const double d = a.sharpe - b.sharpe;
            const bool up = t.valid && d > 0;
            s += fmt("%-10s %-21s %-12s %+8.3f %8s %8s %9s %6zu%s\n", all[i].group.c_str(), all[i].name.c_str(), q.name, d, pct(a.mdd).c_str(), pct(b.mdd).c_str(), pct(a.net).c_str(), t.of(Rule::S).fills.size(),
                     t.valid ? "" : "  not comparable, counted as D <= 0");
            if (i == 0) q.good = up; else q.fallen += !up;
        }
    }
    for (const Period& q : periods) s += fmt("%s: D of S is %s 0; D <= 0 in %d of %zu variants\n", q.name, q.good ? "above" : "not above", q.fallen, all.size() - 1);
    return s;
}

// All historical results up to this freeze (6.4, 7.6). `newest` is the text of this one. A run that is in the
// log but has no result file blocks the claim, unless there is a FAIL, which nothing can improve.
static std::string historical_claim(const Config& c, const Frozen& z, const std::string& newest) {
    const std::string log = read_file(c.research("run_log.csv"), true);
    std::vector<std::string> verdicts, claims;
    std::string list, missing;
    size_t runs = 0;
    for (size_t i = 0; i <= z.at; ++i) {
        const Freeze& f = z.all[i];
        const std::string text = i == z.at ? newest : read_file(result_path(c, "historical", f), true), error = read_file(result_path(c, "could-not-finish-historical", f), true);
        const bool ran = log.find(",historical," + f.name() + ",") != std::string::npos;
        verdicts.push_back(field(text, "verdict: "));
        claims.push_back(field(text, "claim: "));
        runs += ran || !text.empty() || !error.empty();
        if (ran && text.empty() && error.empty()) missing += (missing.empty() ? "" : ", ") + f.name();
        list += (i ? "; " : "") + f.name() + ", " + (!text.empty() ? verdicts.back() + ", net return of S " + field(text, "net return of S: ") : !error.empty() ? "could not finish: " + error.substr(0, error.find('\n')) : ran ? "result missing" : "no result") + ", " + (i ? f.reason : "first version");
    }
    const auto w = least_favourable(verdicts);
    if (!w) throw std::runtime_error("there is no historical result");
    std::string claim = claims[*w];
    if (!missing.empty() && verdicts[*w] != "FAIL") claim = "There is no final claim: the historical result of " + missing + " is in the run log, but its file is missing. Run it again; it gives the same result.";
    else if (!missing.empty()) claim += " The historical result of " + missing + " is missing.";
    return "counting verdict: " + verdicts[*w] + " (" + z.all[*w].name() + ")\nfull claim: " + claim +
           (runs > 1 ? " This test was run " + std::to_string(runs) + " times because of program errors. The least favourable verdict counts. All verdicts: " + list + "." : z.at ? " All versions: " + list + "." : "") + '\n';
}

// The final historical claim. `fragile` is the result of this freeze; if the verdict of an earlier one counts, its own check does.
static std::string robust_claim(const Config& c, const Frozen& z, bool fragile) {
    const std::string all = historical_claim(c, z, read_file(result_path(c, "historical", z.now()))), claim = field(all, "full claim: ");
    if (claim.starts_with("There is no final claim")) return claim;
    for (size_t i = 0; i < z.at; ++i)
        if (field(all, "counting verdict: ").ends_with("(" + z.all[i].name() + ")")) {
            const std::string old = field(read_file(result_path(c, "robustness", z.all[i]), true), "fragile: ");
            if (old.empty()) return claim + " It is not known whether this result is fragile: the robustness check of " + z.all[i].name() + " is missing.";
            fragile = old == "yes";
        }
    return claim + (fragile ? kFragile : "");
}

static std::string robustness(const Config& c, const Frozen& z, const Market& m) {
    std::vector<Period> periods{{"development", kFirstEvaluated, day_of(2025, 3, 31)}, {"historical", day_of(2025, 4, 1), kLastHistorical}, {"whole", kFirstEvaluated, kLastHistorical}};
    std::string s = variant_rows(m, c.first_day, kLastHistorical, kNever, periods);
    const bool fragile = is_fragile({periods[1], periods[2]});
    s += std::string("fragile: ") + (fragile ? "yes" : "no") + '\n';
    s += "full claim: " + robust_claim(c, z, fragile) + '\n';

    const Params p;
    const Prepared x(m, c.first_day, kLastHistorical, p);
    const auto d_of = [](const Table& t, double d) { return t.valid ? fmt("%+8.3f", d) : std::string("     n/c"); };
    s += "\nother start dates, to " + date(kLastHistorical) + ", base costs (n/c: not comparable)\n";
    for (int y = 2019; y <= 2023; ++y) {
        const Table t = evaluate(m, x, p, {.first = day_of(y, 9, 1), .last = kLastHistorical}, Set::OnlySAndM);
        const Metrics a = whole(t.of(Rule::S)), b = whole(t.of(Rule::M));
        s += fmt("from %d-09-01  D %s  MDD %8s %8s  net S %9s  net M %9s  fills %4zu\n", y, d_of(t, a.sharpe - b.sharpe).c_str(), pct(a.mdd).c_str(), pct(b.mdd).c_str(), pct(a.net).c_str(), pct(b.net).c_str(), t.of(Rule::S).fills.size());
    }
    const Table t = evaluate(m, x, p, {.first = kFirstEvaluated, .last = kLastHistorical});
    s += "\nparts of the whole-period run                            D    MDD S    MDD M     net S     net M     net H\n";
    const auto row = [&](const std::string& name, int64_t from, int64_t to) {
        const Metrics a = part(t.of(Rule::S), from, to), b = part(t.of(Rule::M), from, to), h = part(t.of(Rule::H), from, to);
        s += fmt("%-49s %s %8s %8s %9s %9s %9s\n", name.c_str(), d_of(t, a.sharpe - b.sharpe).c_str(), pct(a.mdd).c_str(), pct(b.mdd).c_str(), pct(a.net).c_str(), pct(b.net).c_str(), pct(h.net).c_str());
    };
    for (int y = 2018; y <= 2026; ++y) row("year " + std::to_string(y), day_of(y, 1, 1), day_of(y, 12, 31));
    const std::pair<const char*, int64_t> regimes[] = {{"end of the long fall", day_of(2018, 12, 15)}, {"recovery", day_of(2019, 6, 26)}, {"false starts, sideways", day_of(2020, 2, 14)}, {"crash", day_of(2020, 3, 12)}, {"strong rise", day_of(2021, 4, 13)},
        {"deep fall", day_of(2021, 7, 20)}, {"second peak", day_of(2021, 11, 8)}, {"long fall", day_of(2022, 11, 21)}, {"long, calmer rise", day_of(2025, 10, 6)}, {"fall", kLastHistorical}};
    int64_t from = kFirstEvaluated;
    for (const auto& [name, to] : regimes) { row("regime " + date(from) + " " + date(to) + " " + name, from, to); from = to + 1; }
    for (int64_t d : {day_of(2020, 3, 12), day_of(2022, 5, 13), day_of(2025, 10, 10)}) {
        s += date(d) + " alone: ";
        for (Rule r : {Rule::S, Rule::M, Rule::H}) s += fmt(" %c %s", kRuleNames[static_cast<size_t>(r)][0], pct(part(t.of(r), d, d).net).c_str());
        s += '\n';
    }
    return s;
}

static std::string heading(const std::string& what, const Freeze& f, const std::string& notes) {
    return "trend " + what + "  " + f.name() + ' ' + f.commit + "\nSimulated money, costs included. Past or simulated results do not predict the future.\n" + notes + '\n';
}

// dev, historical, whole, robustness. The same freeze always gives the same bytes.
static std::string run_past(const Config& c, const std::string& command, const Frozen& z) {
    const Lock lock(c);
    const Freeze& f = z.now();
    const fs::path historical = result_path(c, "historical", f);
    if ((command == "whole" || command == "robustness") && !fs::exists(historical)) throw std::runtime_error("refused until the historical test of " + f.name() + " has been run");
    log_run(c, command, z, c.clock_ms());  // before anything is calculated
    if (command == "historical" && fs::exists(historical)) return read_file(historical);
    const Data d = load_history(c);
    std::string text = heading(command, f, d.notes);
    if (command == "robustness") text += robustness(c, z, d.m);
    else {
        const Params p;
        const Span s{.first = command == "historical" ? day_of(2025, 4, 1) : kFirstEvaluated, .last = command == "dev" ? day_of(2025, 3, 31) : kLastHistorical};
        const Prepared x(d.m, c.first_day, s.last, p);
        const Table t = evaluate(d.m, x, p, s);
        text += date(s.first) + " to " + date(s.last) + ", " + std::to_string(s.last - s.first + 1) + " days\n\n" + table_text(t, p, true);
        text += "Journal of S: sha256 " + sha256(t.of(Rule::S).journal) + "\nJournal of M: sha256 " + sha256(t.of(Rule::M).journal) + "\n\n";
        if (command == "historical") {
            const Final v = final_verdict(d.m, x, s, t, kHistoricalLimit, false);
            text += v.text + "verdict: " + kVerdicts[static_cast<size_t>(v.judgement.verdict)] + "\nnet return of S: " + pct(whole(t.of(Rule::S)).net) + "\nclaim: " + v.claim + v.numbers + jump_claim(d.m) + '\n';
            std::string so_far = historical_claim(c, z, text);
            so_far.replace(so_far.find("full claim: "), 12, "claim so far: ");
            so_far.insert(so_far.size() - 1, " It is not yet checked whether this result is fragile (section 8). \"trend robustness\" checks it and gives the final claim.");
            text += so_far;
        } else text += intervals(t, false).text + "Context only: no p-value and no verdict for this period.\n";
    }
    write_file(c, command == "historical" ? historical : result_path(c, command == "dev" ? "development" : command, f), text);
    return text;
}

// ---------------------------------------------------------------- forward test (9.3, 9.4)
//
// research/forward/ holds what all freezes share, append-only; everything else is recomputed from it.
//   BTCUSDT_1h.csv, ETHUSDT_1h.csv   finished candles from 2026-10-23 on
//   seen.csv                         per run: server time and how far each answer reached
//   events.csv                       what ended the test early; only the first line counts
// journal-freeze-N.csv is a function of these. decisions-freeze-N.csv and differences.log are records.

struct Seen { int64_t server_ms; PerCoin<int64_t> t; };

struct Forward {
    fs::path dir;
    PerCoin<std::string> text;
    Market m;                 // historical candles followed by our own
    std::vector<Seen> seen;
    std::string seen_text, events, journal, decisions, differences;
    bool unsaved = false;     // events: proved by the stored files, but not in events.csv after an interrupted run
    std::string event;        // "", "kill", "data_loss" or "source_closed"
    std::string reason;
    int64_t last = 0;         // last day of the test
    int64_t event_ms = 0;
    fs::path own(const char* name, const Freeze& f, const char* type = ".txt") const { return dir / (std::string(name) + "-" + f.name() + type); }
};
static constexpr const char* kSeenHeader = "server_ms,btc_seen_ms,eth_seen_ms\n";
static constexpr const char* kDecisionsHeader = "day,symbol,order,first_written_server_ms,status\n";

static int64_t last_day(int64_t f0) { return f0 + kForwardDays - 1; }
// The newest day that may be decided after the first n runs. The day before it is complete.
static int64_t decidable(const std::vector<Seen>& v, size_t n) {
    int64_t d = 0;
    for (size_t i = 0; i < n; ++i) d = std::max(d, std::min({v[i].server_ms - 5 * 60'000, v[i].t[0], v[i].t[1]}) / kDay);
    return d;
}
static int64_t decidable(const Forward& w) { return decidable(w.seen, w.seen.size()); }
static bool finished(int64_t f0, const Forward& w) { return w.last < f0 || decidable(w) > w.last; }
static int64_t days_done(int64_t f0, const Forward& w) { return std::max<int64_t>(0, std::min(w.last, decidable(w) - 1) - f0 + 1); }

static void read_event(int64_t f0, Forward& w) {
    w.last = last_day(f0);
    if (w.events.empty()) return;
    const std::string line = w.events.substr(0, w.events.find('\n'));
    const auto v = split(line, ',');
    if (v.size() < 4 || (v[0] != "kill" && v[0] != "data_loss")) throw std::runtime_error("bad line in events.csv: " + line);
    const int64_t last = parse_date(v[2]) - (v[0] == "kill");  // a kill stores the first day without a decision
    if (last >= last_day(f0)) return;                          // the test is complete
    w.event = v[0];
    w.event_ms = number(v[1]);
    w.last = last;
    w.reason = line.substr(v[0].size() + v[1].size() + v[2].size() + 3);
}

// More than 168 hours without a valid candle, once an answer has proved it (9.4). Returns the line for
// events.csv or "". It uses the first run that proves it.
static std::string find_loss(int64_t f0, const Forward& w) {
    std::optional<std::pair<size_t, int64_t>> first;  // run, end of the waiting time
    size_t coin = 0;
    for (size_t k = 0; k < kCoins; ++k) {
        int64_t limit = f0 * kDay + 168 * kHour;
        for (const Candle& x : w.m[k]) if (x.valid() && x.t >= f0 * kDay) { if (x.t > limit) break; limit = x.t + 169 * kHour; }
        for (size_t i = 0; i < w.seen.size(); ++i)
            if (std::max(w.seen[i].t[0], w.seen[i].t[1]) > limit) {
                if (!first || std::pair(i, limit) < *first) { first = std::pair(i, limit); coin = k; }
                break;
            }
    }
    if (!first) return "";
    const int64_t last = std::max(f0 - 1, std::min(first->second / kDay, decidable(w.seen, first->first + 1) - 1));
    if (last >= last_day(f0)) return "";
    return "data_loss," + std::to_string(w.seen[first->first].server_ms) + ',' + date(last) + ',' + kSymbols[coin] + '\n';
}

static Forward load_forward(const Config& c, const Frozen& z, const Data& past) {
    Forward w;
    w.dir = c.research("forward");
    w.m = past.m;
    for (size_t k = 0; k < kCoins; ++k) {
        const auto path = w.dir / (std::string(kSymbols[k]) + "_1h.csv");
        w.text[k] = read_file(path, true);
        if (w.text[k].empty()) w.text[k] = kKlineHeader;
        const Candles own = parse_candles(w.text[k], path.string());
        if (!own.empty() && own.front().t < kSeal * kDay) throw std::runtime_error(path.string() + " overlaps the historical file");
        w.m[k].insert(w.m[k].end(), own.begin(), own.end());
    }
    w.seen_text = read_file(w.dir / "seen.csv", true);
    if (w.seen_text.empty()) w.seen_text = kSeenHeader;
    const auto rows = split(w.seen_text, '\n');
    for (size_t i = 1; i < rows.size(); ++i) {
        const auto v = split(rows[i], ',');
        if (v.size() != 3) throw std::runtime_error("bad row in seen.csv");
        w.seen.push_back({number(v[0]), {number(v[1]), number(v[2])}});
    }
    w.events = read_file(w.dir / "events.csv", true);
    if (w.events.empty()) { w.events = find_loss(z.f0, w); w.unsaved = !w.events.empty(); }
    read_event(z.f0, w);
    w.journal = read_file(w.own("journal", z.now(), ".csv"), true);
    w.decisions = read_file(w.own("decisions", z.now(), ".csv"), true);
    if (w.decisions.empty()) w.decisions = kDecisionsHeader;
    w.differences = read_file(w.dir / "differences.log", true);
    return w;
}

static int64_t server_time(const Config& c) {
    const HttpResponse r = c.get("/api/v3/time");
    if (r.status != 200) throw NetError("http " + std::to_string(r.status));
    return parse_server_time(r.body);
}

// Asks for candles from the 48th-last stored one on. Throws unless the answers join up without a hole,
// so that a gap is believed only when one answer shows the hours on both sides of it.
static std::vector<Kline> download(const Config& c, size_t coin, const Candles& stored) {
    const std::string name = kSymbols[coin];
    std::vector<Kline> all;
    int64_t from = stored[stored.size() - std::min<size_t>(48, stored.size())].t;
    for (;;) {
        const HttpResponse r = c.get("/api/v3/klines?symbol=" + name + "&interval=1h&limit=" + std::to_string(kPage) + "&startTime=" + std::to_string(from));
        if (r.status != 200) throw NetError("http " + std::to_string(r.status));
        const auto page = parse_klines(r.body);
        if (page.empty() || page.size() > static_cast<size_t>(kPage)) throw NetError(name + ": unusable answer");
        for (size_t i = 0; i < page.size(); ++i)
            if (page[i].open_ms < from || (i && page[i].open_ms <= page[i - 1].open_ms)) throw NetError(name + ": candles out of order");
        if (all.empty() ? page.front().open_ms > stored.back().t : page.front().open_ms != from) throw NetError(name + ": the answer does not join the stored candles");
        for (const auto& k : page) if (all.empty() || k.open_ms > all.back().open_ms) all.push_back(k);
        if (page.size() < static_cast<size_t>(kPage)) return all;
        from = page.back().open_ms;
    }
}

// Adds finished candles in memory. Returns the "seen" value: how far this answer reached. A candle that
// opened after the server time does not count, or the one before it would be too late in the next run.
static int64_t merge(Forward& w, int64_t f0, size_t coin, const std::vector<Kline>& answer, int64_t server_ms) {
    Candles& have = w.m[coin];
    const int64_t last = have.back().t;
    int64_t limit = last;
    for (const Seen& s : w.seen) limit = std::max(limit, s.t[coin]);
    const auto note = [&](int64_t t, const std::string& what) {
        const std::string line = std::string(kSymbols[coin]) + ' ' + utc(t) + ' ' + what + '\n';
        if (w.differences.find(line) == std::string::npos) w.differences += "seen " + utc(server_ms) + ": " + line;
    };
    const auto values = [&](const Candle& x) {  // sealed prices are not repeated in a log
        return x.t < f0 * kDay ? std::string("(values not shown)") : "open " + money(x.open) + " high " + money(x.high) + " low " + money(x.low) + " close " + money(x.close) + " volume " + money(x.volume);
    };
    std::map<int64_t, Candle> theirs;
    for (const Kline& k : answer) {
        if (k.close_ms >= server_ms) continue;
        const Candle x = parse_row(k.row);
        theirs[x.t] = x;
        if (std::binary_search(have.begin(), have.end(), x, [](const Candle& a, const Candle& b) { return a.t < b.t; })) continue;
        if (x.t < limit) note(x.t, "came too late, not used: " + values(x));
        else { have.push_back(x); w.text[coin] += k.row + '\n'; }
    }
    for (const Candle& x : have) {
        if (x.t < answer.front().open_ms || x.t > last) continue;
        const auto i = theirs.find(x.t);
        if (i == theirs.end()) note(x.t, "is stored but missing from a new answer");
        else if (i->second != x) note(x.t, "was changed by the exchange, ours is kept: " + values(x) + " -> " + values(i->second));
    }
    return std::min(answer.back().open_ms, server_ms / kHour * kHour);
}

static std::string recompute(const Config& c, int64_t f0, const Forward& w) {
    const Params p;
    const std::string head = "# trend forward test, rule S, simulated money\n# " + p.spec() + "\n# f0 " + date(f0) + '\n';
    int64_t last = w.last, to = decidable(w);
    if (w.event == "data_loss") {  // the next day may have been decided before the loss was known; it stays, without effect
        size_t n = 0;
        while (n < w.seen.size() && w.seen[n].server_ms < w.event_ms) ++n;
        if (decidable(w.seen, n) > last) to = ++last;
    }
    if (last < f0 || to < f0) return head;
    const Prepared x(w.m, c.first_day, std::min(to - 1, last), p);
    return head + run_rule(Rule::S, w.m, x, p, {.first = f0, .last = last, .f0 = f0, .decide_to = to}).journal;
}

// Rows for decisions of the journal that have none yet. If an earlier freeze wrote the same day, coin
// and order on time, that row counts (9.4).
static void add_decisions(const Frozen& z, Forward& w, int64_t server_ms) {
    std::set<std::string> known;
    std::map<std::string, std::string> before;
    const auto key = [](const std::string& row) { const auto v = split(row, ','); return v.at(0) + ',' + v.at(1) + ',' + v.at(2); };
    for (const auto& row : split(w.decisions, '\n')) known.insert(key(row));
    for (size_t i = 0; i < z.at; ++i)
        for (const auto& row : split(read_file(w.own("decisions", z.all[i], ".csv"), true), '\n'))
            if (row.ends_with(",on_time")) before.emplace(key(row), row);
    for (const auto& line : split(w.journal, '\n')) {
        if (!line.starts_with("decision,")) continue;
        const auto v = split(line, ',');
        const std::string k = v.at(1) + ',' + v.at(2) + ',' + v.back();
        if (known.contains(k)) continue;
        const auto old = before.find(k);
        w.decisions += (old != before.end() ? old->second : k + ',' + std::to_string(server_ms) + (server_ms < parse_date(v[1]) * kDay + kHour ? ",on_time" : ",late")) + '\n';
    }
}

// ---------------------------------------------------------------- forward reports and claims (7.6)

static constexpr const char* kUnpublished = " The rules were not published before the test began. Outsiders cannot check the date, or whether other versions were tried.";

struct Progress { int64_t x = 0; std::string text, net = "none", h, numbers, notes; };  // h, numbers, notes: for the claim

// What may be shown before the end: results of the portfolios, but neither D nor p.
static Progress progress(const Config& c, int64_t f0, const Forward& w) {
    Progress g;
    g.x = days_done(f0, w);
    size_t good = 0, all = 0;
    const auto rows = split(w.decisions, '\n');
    for (size_t i = 1; i < rows.size(); ++i) { ++all; good += rows[i].ends_with(",on_time"); }
    g.text = "Forward test from " + date(f0) + " to " + date(last_day(f0)) + fmt("\nDecisions written before 01:00 of their day: %zu of %zu", good, all) + (all ? " (" + pct(static_cast<double>(good) / static_cast<double>(all)) + ")\n" : "\n");
    g.text += jump_warning(w.m);
    if (w.event == "kill") g.text += "A stop by hand is stored. Last day: " + date(w.last) + ". Reason: " + w.reason + '\n';
    if (w.event == "data_loss") g.text += "Market data was missing for more than 7 days (" + w.reason + "). Last day: " + date(w.last) + '\n';
    if (w.event == "source_closed") g.text += "The source was closed. Last complete day: " + date(w.last) + '\n';
    if (g.x) {
        const Params p;
        const Span s{.first = f0, .last = f0 + g.x - 1, .f0 = f0};
        const Prepared x(w.m, c.first_day, s.last, p);
        for (size_t k = 0; k < kCoins; ++k) g.text += (k ? ", " : "no data on evaluated days (close carried forward): ") + std::to_string(std::count_if(x.closes.no_data[k].begin(), x.closes.no_data[k].end(), [&](int64_t d) { return d >= f0; })) + (k ? " days ETH\n" : " days BTC");
        Table t;
        std::string no_m;  // M never blocks a report or an ending (9.3)
        try { c.before_m(); t = evaluate(w.m, x, p, s); }
        catch (const std::exception& e) { no_m = std::string(" The constant mix could not be calculated: ") + e.what() + "."; t = evaluate(w.m, x, p, s, Set::WithoutM); }
        const auto one = [&](Rule r) { const Metrics m = whole(t.of(r)); return pct(m.net) + " and " + pct(m.mdd); };
        g.text += "\nUp to " + date(s.last) + ", as if all were sold there:\n" + table_text(t, p, false);
        g.net = pct(whole(t.of(Rule::S)).net);
        g.h = less_than_h(whole(t.of(Rule::S)).net, whole(t.of(Rule::H)).net);
        g.numbers = " [Net return and largest fall: " + one(Rule::S) + " for the rule, " + (no_m.empty() ? one(Rule::M) + " for the mix, " : "") + one(Rule::H) + " for buy and hold; average exposure " + exposure(t.s) + " for the rule" + (no_m.empty() ? " and " + exposure(t.m) + " for the mix" : "") + ".]" + no_m;
    }
    if (10 * good < 9 * all) g.notes = " Many decisions were calculated afterwards by the frozen program.";
    g.notes += jump_claim(w.m);
    return g;
}

// Corrections made after F0, with all versions that count.
static std::string corrections(const Frozen& z, const Forward& w, const std::string& own_net) {
    std::string list;
    int64_t n = 0;
    for (size_t i = 0; i < z.all.size(); ++i) {
        const Freeze& f = z.all[i];
        n += i && f.committed_s >= z.f0 * 86'400;
        if (!z.counts(i)) continue;
        std::string verdict = field(read_file(w.own("verdict", f), true), "verdict: ");
        if (verdict.empty()) { const std::string e = read_file(w.own("could-not-finish", f), true); verdict = e.empty() ? "no verdict yet" : "could not finish: " + e.substr(0, e.find('\n')); }
        const std::string net = i == z.at ? own_net : field(read_file(w.own("report", f), true), "net return of S: ");
        list += (list.empty() ? "" : "; ") + f.name() + ", " + date(f.committed_s / 86'400) + ", " + (i ? f.reason : "first version") + ", net return of S " + (net.empty() ? "not reported" : net) + ", " + verdict;
    }
    return n ? " The program was corrected " + std::to_string(n) + " times after the start. The least favourable verdict counts. All versions: " + list + "." : "";
}

static std::string sources_text(const Data& past, const Forward& w, int64_t server) {
    return past.notes + "forward candles: BTC sha256 " + sha256(w.text[0]) + "\n                 ETH sha256 " + sha256(w.text[1]) + "\nserver time " + utc(server) + '\n';
}
static std::string of_730(int64_t x) { return std::to_string(x) + " of 730"; }

// Server time of the last `paper` run of this freeze that got as far as the journal, or nothing. The log has
// whole seconds; the exact time is in seen.csv if that run stored a row.
static std::optional<int64_t> last_run(const Config& c, const Frozen& z, const Forward& w) {
    std::optional<int64_t> t;
    for (const auto& line : split(read_file(c.research("run_log.csv"), true), '\n')) {
        const auto v = split(line, ',');
        if (v.size() == 4 && v[1] == "paper" && v[2] == z.now().name()) t = parse_date(v[0].substr(0, 10)) * kDay + number(v[0].substr(11, 2)) * kHour + number(v[0].substr(14, 2)) * 60'000 + number(v[0].substr(17, 2)) * 1000;
    }
    if (t && !w.seen.empty() && w.seen.back().server_ms / 1000 == *t / 1000) t = w.seen.back().server_ms;
    return t;
}

static std::string paper(const Config& c, const Frozen& z) {
    const Lock lock(c);
    const Data past = load_history(c);
    Forward old = load_forward(c, z, past), w = old;
    const fs::path kill = c.data() / "KILL_FORWARD";
    const bool stop = fs::exists(kill) && w.events.empty() && !finished(z.f0, w);

    int64_t server = 0;
    try { server = server_time(c); }
    catch (const std::exception& e) { throw std::runtime_error(std::string("no server time: ") + e.what() + (stop ? ". KILL NOT RECORDED" : "")); }

    // First finish what an interrupted run left open, with its own server time: a data loss that it had proved, and
    // the times of decisions that its journal already holds.
    if (w.unsaved) write_file(c, w.dir / "events.csv", w.events);
    if (const auto t = last_run(c, z, w)) add_decisions(z, w, *t);
    if (w.decisions != old.decisions) write_file(c, w.own("decisions", z.now(), ".csv"), old.decisions = w.decisions);

    if (stop) {  // needs no candles, so a failed download cannot delay it
        std::string reason = read_file(kill);
        reason = reason.substr(0, reason.find('\n'));
        while (!reason.empty() && (reason.back() == '\r' || reason.back() == ' ')) reason.pop_back();
        if (reason.empty()) throw std::runtime_error("KILL NOT RECORDED: the first line of " + kill.string() + " must give the reason");
        if (server < z.f0 * kDay) throw std::runtime_error("KILL NOT RECORDED: the test begins on " + date(z.f0) + ", nothing runs yet; remove " + kill.string());
        w.events = "kill," + std::to_string(server) + ',' + date(server / kDay + 1) + ',' + reason + '\n';
        read_event(z.f0, w);
        if (w.event.empty()) w.events.clear();  // on or after the last day: the test is complete, the kill is ignored
        else write_file(c, w.dir / "events.csv", w.events);
    }
    if (!finished(z.f0, w)) {
        PerCoin<std::vector<Kline>> answer;
        for (size_t k = 0; k < kCoins; ++k) answer[k] = download(c, k, w.m[k]);  // both, before anything is stored
        Seen seen{server, {}};
        for (size_t k = 0; k < kCoins; ++k) seen.t[k] = merge(w, z.f0, k, answer[k], server);
        w.seen.push_back(seen);
        w.seen_text += std::to_string(server) + ',' + std::to_string(seen.t[0]) + ',' + std::to_string(seen.t[1]) + '\n';
        if (w.differences != old.differences) write_file(c, w.dir / "differences.log", w.differences);
        for (size_t k = 0; k < kCoins; ++k)
            if (w.text[k] != old.text[k]) write_file(c, w.dir / (std::string(kSymbols[k]) + "_1h.csv"), w.text[k]);
        write_file(c, w.dir / "seen.csv", w.seen_text);
    }
    if (w.events.empty())
        if (const std::string line = find_loss(z.f0, w); !line.empty()) {
            w.events = line;
            read_event(z.f0, w);
            write_file(c, w.dir / "events.csv", w.events);
        }
    log_run(c, "paper", z, server);

    w.journal = recompute(c, z.f0, w);
    if (!w.journal.starts_with(old.journal)) throw std::runtime_error("the recomputed journal does not continue the stored one; the journal was not changed");
    if (w.journal != old.journal) write_file(c, w.own("journal", z.now(), ".csv"), w.journal);
    add_decisions(z, w, server);
    if (w.decisions != old.decisions) write_file(c, w.own("decisions", z.now(), ".csv"), w.decisions);

    const Progress g = progress(c, z.f0, w);
    std::string text = heading("paper", z.now(), sources_text(past, w, server)) + g.text + "\nnet return of S: " + g.net + "\nfull claim: ";
    text += finished(z.f0, w) ? "The forward test has ended after " + of_730(g.x) + " days. Its status is given by \"trend report\". No conclusion yet."
                              : "The forward test is running. Day " + of_730(g.x) + ". No conclusion yet.";
    text += g.h + g.numbers + g.notes + kUnpublished + corrections(z, w, g.net) + '\n';
    write_file(c, w.own("report", z.now()), text);
    return text;
}

// A closed source ends the test only with the operator's public notice (9.4). Returns why the file is not
// accepted, "" if it is, or nothing if there is no such file.
static std::optional<std::string> source_closed(const Forward& w, int64_t today) {
    const std::string text = read_file(w.dir / "source_closed.txt", true), notice = read_file(w.dir / "source_closed_notice.txt", true);
    if (text.empty()) return std::nullopt;
    if (field(text, "evidence ").empty() || notice.empty()) return "no evidence";
    if (field(text, "notice_sha256 ") != sha256(notice)) return "the hash of the notice does not match";
    const int64_t closed = parse_date(field(text, "closed "));
    if (closed > today) return "the closing date is in the future";
    for (const Seen& s : w.seen) if (s.server_ms / kDay > closed) return "the source answered after the closing date";
    return "";
}

static std::string report(const Config& c, const Frozen& z) {
    const Lock lock(c);
    if (!z.counts(z.at)) throw std::runtime_error(z.now().name() + " was replaced before the test began and does not count");
    int64_t server = 0;
    std::string error;
    try { server = server_time(c); } catch (const std::exception& e) { error = e.what(); }
    const int64_t f0 = z.f0;
    const Data past = load_history(c);
    Forward w = load_forward(c, z, past);
    if (!error.empty()) { server = c.clock_ms(); for (const Seen& s : w.seen) server = std::max(server, s.server_ms); }
    const int64_t today = server / kDay;
    const auto closed = source_closed(w, today);
    if (!error.empty() && closed != "") throw std::runtime_error("no server time, so no report: " + error + (closed ? "; source_closed.txt is not accepted: " + *closed : ""));
    log_run(c, "report", z, server);
    if (!recompute(c, f0, w).starts_with(w.journal)) throw std::runtime_error("the stored journal differs from the stored candles");
    if (const int64_t last = std::max(f0 - 1, decidable(w) - 1); w.event.empty() && closed == "" && last < last_day(f0)) { w.event = "source_closed"; w.last = last; }

    const Progress g = progress(c, f0, w);
    const fs::path file = w.own("verdict", z.now());
    std::string own = read_file(file, true);
    bool any = false;
    for (const Freeze& f : z.all) any |= fs::exists(w.own("verdict", f));

    std::string text = heading("report", z.now(), sources_text(past, w, server) + (error.empty() ? "" : "time from local clock\n")) + g.text, claim;
    if (closed && closed != "") text += "source_closed.txt is not accepted: " + *closed + '\n';
    const std::string loss = "The forward test ended after " + of_730(g.x) + " days because " + (w.event == "source_closed" ? "the data source closed" : "market data was missing for more than 7 days") + ". It has no verdict.";
    if (own.empty()) {  // the table of 7.6: the first row that applies
        std::string verdict, detail;
        bool final = true;  // a status that later data cannot change
        if (w.event == "kill") {
            verdict = "FAIL";
            final = finished(f0, w) || today >= f0 + kDeadline || closed == "";
            claim = "The forward test was stopped by hand after " + of_730(g.x) + " days. It counts as failed. Reason given: " + w.reason + ".";
        } else if (!w.event.empty()) {
            verdict = "NO VERDICT";
            claim = loss;
        } else if (today >= f0 + kDeadline && !any) {
            verdict = "FAIL";
            claim = "The forward test was abandoned. Last update: day " + of_730(g.x) + ". It counts as failed.";
        } else if (g.x == kForwardDays) {
            const Params p;
            const Span s{.first = f0, .last = last_day(f0), .f0 = f0};
            const Prepared x(w.m, c.first_day, s.last, p);
            const Table t = evaluate(w.m, x, p, s);
            const Final v = final_verdict(w.m, x, s, t, kForwardLimit, true);
            std::vector<Period> period{{"forward", s.first, s.last}};
            const std::string rows = variant_rows(w.m, c.first_day, s.last, f0, period);
            const bool fragile = is_fragile(period);
            verdict = kVerdicts[static_cast<size_t>(v.judgement.verdict)];
            detail = table_text(t, p, true) + '\n' + v.text + rows + "fragile: " + (fragile ? "yes" : "no") + '\n';
            claim = v.claim + v.numbers + (fragile ? kFragile : "") + g.notes;
        } else {
            final = false;
            const int64_t update = w.seen.empty() ? f0 * kDay : w.seen.back().server_ms;
            claim = server - update > 31 * kDay ? "The forward test has had no update since " + date(update / kDay) + ". Day " + of_730(g.x) + ". No conclusion."
                                                : "The forward test is running. Day " + of_730(g.x) + ". No conclusion yet.";
        }
        if (detail.empty()) claim += g.h + g.numbers + g.notes;
        if (final) {
            own = heading("verdict", z.now(), "server time " + utc(server) + (error.empty() ? "\n" : " (time from local clock)\n")) + detail + "verdict: " + verdict + "\nnet return of S: " + g.net + "\nclaim: " + claim + '\n';
            write_file(c, file, own);  // once
        } else if (!verdict.empty()) text += "The last day is not complete yet. Run \"trend paper\" again after it.\n";
    }
    if (!own.empty()) {
        text += "\n---- " + file.filename().string() + '\n' + own + "----\n";
        std::vector<std::string> verdicts, claims;
        std::string missing;
        for (size_t i = 0; i < z.all.size(); ++i) {
            const std::string v = z.counts(i) ? read_file(w.own("verdict", z.all[i]), true) : "";
            verdicts.push_back(field(v, "verdict: "));
            claims.push_back(field(v, "claim: "));
            if (!v.empty() && verdicts.back().empty()) throw std::runtime_error("no verdict in the verdict file of " + z.all[i].name());
            if (z.counts(i) && v.empty() && !fs::exists(w.own("could-not-finish", z.all[i]))) missing += (missing.empty() ? "" : ", ") + z.all[i].name();
        }
        const size_t worst = least_favourable(verdicts).value();
        const bool fail = verdicts[worst] == "FAIL", lost = !fail && (w.event == "data_loss" || w.event == "source_closed");  // a loss ends the test for all versions
        if (!fail && !lost && g.x == kForwardDays && !missing.empty()) claim = "The 730 days are complete, but the verdict of program version(s) " + missing + " is still missing. No conclusion yet.";
        else {
            text += "counting verdict: " + (lost ? "NO VERDICT" : verdicts[worst] + " (" + z.all[worst].name() + ")") + '\n';
            claim = (lost ? loss + g.h + g.numbers + g.notes : claims[worst]) + (missing.empty() ? "" : " The verdict of program version(s) " + missing + " is missing.");
        }
    }
    text += "\nnet return of S: " + g.net + "\nfull claim: " + claim + kUnpublished + corrections(z, w, g.net) + '\n';
    write_file(c, w.own("report", z.now()), text);
    return text;
}

static std::string verify(const Config& c, const Frozen& z) {
    const Lock lock(c);
    const Forward w = load_forward(c, z, load_history(c));
    if (w.journal.empty()) throw std::runtime_error("there is no forward journal of " + z.now().name() + " yet");
    log_run(c, "verify", z, c.clock_ms());
    const std::string again = recompute(c, z.f0, w);
    if (again == w.journal) return "verified: " + std::to_string(again.size()) + " bytes identical, journal sha256 " + sha256(again) + '\n';
    if (again.starts_with(w.journal)) throw std::runtime_error("the journal is correct but behind the stored candles (interrupted run): run \"trend paper\" again");
    size_t i = 0;
    while (i < again.size() && i < w.journal.size() && again[i] == w.journal[i]) ++i;
    throw std::runtime_error("the journal differs from the stored candles at byte " + std::to_string(i));
}

static std::string run(const Config& c, const std::string& command) {
    const Frozen z = load_freezes(c, command == "paper");
    if (command == "paper") return paper(c, z);
    if (command == "report") return report(c, z);
    if (command == "verify") return verify(c, z);
    return run_past(c, command, z);
}

}  // namespace q::trend

int main(int argc, char** argv) {
    using namespace q::trend;
    const std::string command = argc == 2 ? argv[1] : "";
    if (!std::set<std::string>{"dev", "historical", "whole", "robustness", "paper", "report", "verify"}.contains(command)) {
        std::fprintf(stderr, "usage: trend dev|historical|whole|robustness|paper|report|verify\n");
        return 2;
    }
    try { std::printf("%s", run(Config{}, command).c_str()); return 0; }
    catch (const std::exception& e) { std::fprintf(stderr, "trend: %s\n", e.what()); return 1; }
}
