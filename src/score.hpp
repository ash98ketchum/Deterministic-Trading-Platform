// Scores prediction journals. It trusts nothing it can recompute: outcomes come
// from the logged prices, and every score needs an earlier matching prediction.
#pragma once
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "runner.hpp"
#include "stats.hpp"
#include "ticks.hpp"

namespace q {

struct Bucket { int64_t start_s = 0; int64_t right = 0, scored = 0; };

struct Score {
    int64_t predictions = 0, flat = 0, voided = 0, pending = 0, in_training = 0;
    BlockMean hit, strong_hit, up, edge;  // blocks of 2 minutes
    BlockMean move_bps, strong_move_bps;  // in the predicted direction, flat ones included
    std::map<int64_t, std::pair<int64_t, int64_t>> minutes;  // wall minute -> right, scored
};

class Scoreboard {
public:
    using Key = std::pair<std::string, int64_t>;  // symbol, horizon in ms

    explicit Scoreboard(int64_t trained_until_ns) : trained_until_(trained_until_ns) {}

    // Strategy line of a journal, e.g. "predict:models/x.model,id=..."
    static std::string strategy_of(const std::string& path) {
        std::ifstream f(path);
        std::string line;
        const std::string p = "# strategy ";
        if (!std::getline(f, line) || !line.starts_with(p)) throw std::runtime_error(path + " is not a journal");
        return line.substr(p.size());
    }

    void add(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        std::string line;
        for (int i = 0; i < 4; ++i) std::getline(f, line);
        if (!f || line != kJournalColumns) throw std::runtime_error(path + " is not a journal");
        std::map<std::pair<int64_t, int64_t>, Open> open;  // id, horizon
        for (int64_t n = 5; std::getline(f, line) && !f.eof(); ++n) {  // eof: last line is still being written
            if (line.starts_with("#") || line.starts_with("kill,")) continue;  // a kill stops orders, not predictions
            try { on_line(line, open); }
            catch (const std::exception& e) { throw std::runtime_error(path + " line " + std::to_string(n) + ": " + e.what()); }
        }
        for (const auto& [k, o] : open) if (!o.training) ++scores[{o.symbol, k.second}].pending;
    }

    // Call once, after the last add().
    void finish() {
        for (auto& [key, s] : scores) {
            const bool guess_up = s.up.mean() >= 0.5;
            for (const auto& [block, hit, up] : results_[key]) s.edge.add(block, hit - static_cast<double>(up == guess_up));
        }
    }

    std::map<Key, Score> scores;

private:
    struct Open { std::string symbol; bool up, strong, training; int64_t mono; };
    struct Result { int64_t block; double hit; bool up; };

    static int64_t number(std::string_view s) {
        int64_t v = 0;
        const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
        if (ec != std::errc{} || p != s.data() + s.size()) throw std::runtime_error("bad number");
        return v;
    }
    void on_line(const std::string& line, std::map<std::pair<int64_t, int64_t>, Open>& open) {
        std::string_view c[11], rest = line;
        for (size_t i = 0; i < 11; ++i) {
            const size_t k = rest.find(',');
            if ((k == std::string_view::npos) != (i == 10)) throw std::runtime_error("wrong number of columns");
            c[i] = rest.substr(0, k);
            if (i < 10) rest.remove_prefix(k + 1);
        }
        const int64_t mono = number(c[3]), wall = number(c[4]), px = number(c[7]), horizon = number(c[8]);
        const std::pair<int64_t, int64_t> id{number(c[1]), horizon};
        const std::string symbol(c[5]);
        const bool up = c[6] == "up";
        if (!up && c[6] != "down") throw std::runtime_error("bad direction");
        Score& s = scores[{symbol, horizon}];
        if (c[0] == "predict") {
            if (!seen_.insert({symbol, horizon, wall}).second) throw std::runtime_error("the same prediction appears twice");
            const bool training = wall <= trained_until_;
            if (!open.emplace(id, Open{symbol, up, c[10].ends_with(";strong"), training, mono}).second) throw std::runtime_error("prediction id reused");
            ++(training ? s.in_training : s.predictions);
            return;
        }
        const auto it = open.find(id);
        if (it == open.end() || it->second.symbol != symbol || it->second.up != up) throw std::runtime_error("no matching earlier prediction");
        const Open o = it->second;
        open.erase(it);
        if (c[0] == "void") { if (!o.training) ++s.voided; return; }
        if (c[0] != "score") throw std::runtime_error("unknown event");
        if (mono < o.mono + horizon * 1'000'000 + TickSampler::kDelay) throw std::runtime_error("scored before its horizon had passed");
        const size_t semi = c[10].find(';');
        if (semi == std::string_view::npos || px <= 0) throw std::runtime_error("bad score");
        const int64_t exit = number(c[10].substr(semi + 1));
        const std::string_view truth = exit == px ? "flat" : (exit > px) == up ? "right" : "wrong";
        if (c[10].substr(0, semi) != truth) throw std::runtime_error("logged outcome does not match its prices");
        if (o.training) return;

        const int64_t block = wall / 120'000'000'000;
        const double move = (static_cast<double>(exit) / static_cast<double>(px) - 1) * 1e4 * (up ? 1 : -1);
        s.move_bps.add(block, move);
        if (o.strong) s.strong_move_bps.add(block, move);
        if (truth == "flat") { ++s.flat; return; }
        const double hit = truth == "right";
        s.hit.add(block, hit);
        s.up.add(block, exit > px);
        if (o.strong) s.strong_hit.add(block, hit);
        results_[{symbol, horizon}].push_back({block, hit, exit > px});
        auto& m = s.minutes[wall / 60'000'000'000];
        m.first += truth == "right";
        ++m.second;
    }

    int64_t trained_until_;
    std::set<std::tuple<std::string, int64_t, int64_t>> seen_;
    std::map<Key, std::vector<Result>> results_;
};

// Joins minutes into at most about 48 equal intervals.
inline std::vector<Bucket> buckets(const Score& s, int64_t width_min) {
    std::map<int64_t, Bucket> b;
    for (const auto& [m, v] : s.minutes) {
        Bucket& x = b[m / width_min];
        x.start_s = m / width_min * width_min * 60;
        x.right += v.first;
        x.scored += v.second;
    }
    std::vector<Bucket> r;
    for (const auto& [_, x] : b) r.push_back(x);
    return r;
}

}  // namespace q
