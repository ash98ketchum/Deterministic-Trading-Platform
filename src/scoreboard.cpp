// Scores prediction journals and optionally writes a self-contained web page.
//   scoreboard JOURNAL.csv... [--html OUT.html] [--every SECONDS]
// --every keeps rescoring while a live run is writing its journal.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <thread>

#include "predictor.hpp"
#include "score.hpp"
#include "scoreboard_page.hpp"

using namespace q;

static volatile std::sig_atomic_t g_stop = 0;

// A live run creates the file a moment before it writes the four header lines.
static bool started(const std::string& journal) {
    std::ifstream f(journal);
    std::string line;
    for (int i = 0; i < 4; ++i) if (!std::getline(f, line) || f.eof()) return false;
    return true;
}

static std::string utc(int64_t ns) {
    const time_t t = static_cast<time_t>(ns / 1'000'000'000);
    tm g{};
    gmtime_r(&t, &g);
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M UTC", &g);
    return b;
}

// The recorder writes its journal next to the recording; replay writes elsewhere.
static bool is_live(const std::string& journal) {
    const auto dir = std::filesystem::absolute(journal).parent_path();
    for (const auto& e : std::filesystem::directory_iterator(dir))
        if (e.path().string().ends_with(".qrec.zst")) return std::filesystem::path(journal).filename() == "journal.csv";
    return false;
}

static std::string json(const Scoreboard& b, const FrozenModel& m, const std::string& model_path, bool live, int64_t every) {
    const auto num = [](double v) { char t[32]; std::snprintf(t, sizeof t, "%.6g", v); return std::string(t); };
    const auto pct = [&](const BlockMean& x) { return "[" + num(100 * x.mean()) + "," + (x.enough_blocks() ? num(100 * x.se()) : "null") + "," + std::to_string(x.count()) + "]"; };
    int64_t lo = INT64_MAX, hi = 0;
    for (const auto& [_, s] : b.scores) if (!s.minutes.empty()) { lo = std::min(lo, s.minutes.begin()->first); hi = std::max(hi, s.minutes.rbegin()->first); }
    int64_t width = 1440;
    for (int64_t w : {360, 180, 60, 30, 10, 5, 1}) if ((hi - lo) / w < 48) width = w;
    std::string r = "{\"model\":\"" + std::filesystem::path(model_path).filename().string() + "\",\"id\":\"" + m.id + "\",\"trained_until\":\"" +
                    utc(m.trained_until_ns) + "\",\"updated\":\"" + utc(static_cast<int64_t>(std::time(nullptr)) * 1'000'000'000) + "\",\"live\":" +
                    (live ? "true" : "false") + ",\"every\":" + std::to_string(every) + ",\"width_min\":" + std::to_string(width) + ",\"rows\":[";
    bool first = true;
    for (const auto& [key, s] : b.scores) {
        for (char c : key.first) if (!std::isalnum(static_cast<unsigned char>(c))) throw std::runtime_error("bad symbol");
        r += std::string(first ? "" : ",") + "{\"symbol\":\"" + key.first + "\",\"seconds\":" + std::to_string(key.second / 1000) + ",\"predictions\":" +
             std::to_string(s.predictions) + ",\"flat\":" + std::to_string(s.flat) + ",\"lost\":" + std::to_string(s.voided) + ",\"pending\":" +
             std::to_string(s.pending) + ",\"training\":" + std::to_string(s.in_training) + ",\"hit\":" + pct(s.hit) + ",\"strong\":" + pct(s.strong_hit) +
             ",\"edge\":" + pct(s.edge) + ",\"move\":[" + num(s.move_bps.mean()) + "," + num(s.move_bps.se()) + "],\"strong_move\":[" +
             num(s.strong_move_bps.mean()) + "," + num(s.strong_move_bps.se()) + "],\"series\":[";
        bool f2 = true;
        for (const Bucket& k : buckets(s, width)) {
            r += std::string(f2 ? "" : ",") + "[" + std::to_string(k.start_s) + "," + std::to_string(k.right) + "," + std::to_string(k.scored) + "]";
            f2 = false;
        }
        r += "]}";
        first = false;
    }
    return r + "]}";
}

int main(int argc, char** argv) {
    std::signal(SIGINT, [](int) { g_stop = 1; });
    std::signal(SIGTERM, [](int) { g_stop = 1; });
    try {
        std::vector<std::string> journals;
        std::string html;
        int64_t every = 0;
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--html" && i + 1 < argc) html = argv[++i];
            else if (a == "--every" && i + 1 < argc) every = std::stoll(argv[++i]);
            else if (a.starts_with("--")) throw std::runtime_error("unknown option " + a);
            else journals.push_back(a);
        }
        if (journals.empty()) { std::fprintf(stderr, "usage: scoreboard JOURNAL.csv... [--html OUT.html] [--every SECONDS]\n"); return 2; }
        do {
            if (every && !std::all_of(journals.begin(), journals.end(), started)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            const std::string spec = Scoreboard::strategy_of(journals[0]);
            for (const auto& j : journals) if (Scoreboard::strategy_of(j) != spec) throw std::runtime_error("the journals come from different models");
            const auto strategy = make_any_strategy(spec);  // fails if the model file was changed
            if (!spec.starts_with("predict:")) throw std::runtime_error("not a prediction journal");
            const std::string model_path = spec.substr(8, spec.find(",id=") - 8);
            const FrozenModel m = FrozenModel::load(model_path);
            Scoreboard b(m.trained_until_ns);
            for (const auto& j : journals) b.add(j);
            b.finish();
            const bool live = std::all_of(journals.begin(), journals.end(), is_live);
            std::printf("%s\n", live ? "live: calls were logged before their outcomes" : "replay of recorded data, not a live run");

            std::printf("model %s  id %s  trained until %s\n", model_path.c_str(), m.id.c_str(), utc(m.trained_until_ns).c_str());
            std::printf("symbol   ahead  predicted  no move  lost |  scored   right            vs one-way guess | strong calls right     avg move, strong\n");
            int64_t training = 0;
            for (const auto& [k, s] : b.scores) {
                training += s.in_training;
                const auto pm = [](const BlockMean& x) { char t[16]; std::snprintf(t, sizeof t, x.enough_blocks() ? "%.2f" : "?", 100 * x.se()); return std::string(t); };
                std::printf("%s %3llds  %9lld  %7lld %5lld | %7lld   %.2f%% +- %-4s   %+.2f%% +- %-4s  | %.2f%% of %-6lld       %+.3f bps\n", k.first.c_str(),
                            static_cast<long long>(k.second / 1000), static_cast<long long>(s.predictions), static_cast<long long>(s.flat),
                            static_cast<long long>(s.voided), static_cast<long long>(s.hit.count()), 100 * s.hit.mean(), pm(s.hit).c_str(), 100 * s.edge.mean(),
                            pm(s.edge).c_str(), 100 * s.strong_hit.mean(), static_cast<long long>(s.strong_hit.count()), s.strong_move_bps.mean());
            }
            for (const auto& [_, s] : b.scores) if (s.hit.count() && !s.hit.enough_blocks()) { std::printf("?: under about 20 minutes of data, too little to judge\n"); break; }
            if (training) std::printf("left out: %lld predictions made on training data\n", static_cast<long long>(training));
            std::fflush(stdout);
            if (!html.empty()) {
                std::string page = kPage;
                const std::string mark = "/*DATA*/null";
                page.replace(page.find(mark), mark.size(), json(b, m, model_path, live, every));
                const std::string ref = "<!--REFRESH-->";
                page.replace(page.find(ref), ref.size(), every ? "<meta http-equiv=\"refresh\" content=\"" + std::to_string(every) + "\">" : "");
                std::ofstream f(html + ".part", std::ios::binary);
                if (!(f << page << std::flush)) throw std::runtime_error("cannot write " + html);
                f.close();
                std::filesystem::rename(html + ".part", html);
            }
            for (int64_t t = 0; t < every * 10 && !g_stop; ++t) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        } while (every && !g_stop);
    } catch (const std::exception& e) { std::fprintf(stderr, "scoreboard: %s\n", e.what()); return 1; }
}
