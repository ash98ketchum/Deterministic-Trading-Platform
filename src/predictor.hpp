// A frozen model and the strategy that applies it. It predicts, once per second
// and for every symbol, whether the mid price will be higher or lower after 1
// and 5 seconds. It never trades.
//
// The model is a text file. Its id is the start of the file's SHA-256, is part of
// the strategy's spec, and is checked on loading, so a journal is tied to exactly
// one model:  shasum -a 256 models/NAME.model
#pragma once
#include <cstdlib>
#include <openssl/evp.h>
#include <utility>

#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "stats.hpp"
#include "ticks.hpp"

namespace q {

inline constexpr size_t kPredicted = 2;  // the first horizons of kHorizonsMs: 1 s and 5 s

struct Head {
    LinearModel m;
    double strong = 0;  // |prediction| exceeded by 5% of the training predictions
};

struct FrozenModel {
    std::string id;
    int64_t trained_until_ns = 0;  // wall clock; later predictions are out of sample
    std::vector<std::string> notes;
    std::map<std::string, std::array<Head, kPredicted>, std::less<>> heads;

    static std::string hash(const std::string& s) {
        unsigned char d[EVP_MAX_MD_SIZE];
        unsigned n = 0;
        if (EVP_Digest(s.data(), s.size(), d, &n, EVP_sha256(), nullptr) != 1) throw std::runtime_error("sha256 failed");
        std::string r;
        for (int i = 0; i < 8; ++i) { char b[3]; std::snprintf(b, sizeof b, "%02x", d[i]); r += b; }
        return r;
    }
    std::string text() const {  // hexadecimal floats: exact
        std::string s = "model 1\ntrained_until_ns " + std::to_string(trained_until_ns) + '\n';
        for (const auto& n : notes) s += "note " + n + '\n';
        const auto num = [&](double v) { char b[40]; std::snprintf(b, sizeof b, " %a", v); s += b; };
        for (const auto& [sym, hs] : heads)
            for (size_t h = 0; h < kPredicted; ++h) {
                s += "head " + sym + ' ' + std::to_string(kHorizonsMs[h]);
                num(hs[h].strong); num(hs[h].m.bias);
                for (const auto* v : {&hs[h].m.mean, &hs[h].m.sd, &hs[h].m.w}) for (double x : *v) num(x);
                s += '\n';
            }
        return s;
    }
    static FrozenModel parse(const std::string& s) {
        FrozenModel r;
        r.id = hash(s);
        std::istringstream in(s);
        std::string line;
        if (!std::getline(in, line) || line != "model 1") throw std::runtime_error("not a model file");
        std::map<std::string, size_t> seen;
        while (std::getline(in, line)) {
            std::istringstream f(line);
            std::string kind;
            f >> kind;
            if (kind == "trained_until_ns") f >> r.trained_until_ns;
            else if (kind == "note") r.notes.push_back(line.substr(5));
            else if (kind == "head") {
                std::string sym, word;
                int64_t ms = 0;
                f >> sym >> ms;
                std::vector<double> v;
                while (f >> word) v.push_back(std::strtod(word.c_str(), nullptr));
                const size_t h = seen[sym]++;
                if (h >= kPredicted || ms != kHorizonsMs[h] || v.size() != 2 + 3 * kTickFeatures) throw std::runtime_error("model: bad head");
                Head& o = r.heads[sym][h];
                o.strong = v[0];
                o.m.bias = v[1];
                auto p = v.begin() + 2;
                for (auto* d : {&o.m.mean, &o.m.sd, &o.m.w}) { d->assign(p, p + kTickFeatures); p += kTickFeatures; }
            } else throw std::runtime_error("model: unknown line");
        }
        for (const auto& [_, n] : seen) if (n != kPredicted) throw std::runtime_error("model: missing head");
        if (r.heads.empty() || r.trained_until_ns <= 0) throw std::runtime_error("model: incomplete");
        return r;
    }
    static FrozenModel load(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        std::stringstream b;
        b << f.rdbuf();
        if (!f) throw std::runtime_error("cannot read model " + path);
        return parse(b.str());
    }
};

class Predictor final : public Strategy {
public:
    Predictor(std::string path, FrozenModel m) : path_(std::move(path)), model_(std::move(m)) {
        ticks_.keep = false;
        ticks_.on_sample = [this](Context& c, int s, const TickSample& t, int64_t mid) {
            for (size_t h = 0; h < kPredicted; ++h) {
                const Head& head = (*heads_[static_cast<size_t>(s)])[h];
                const double p = head.m.predict(t.x.data());
                char b[48];
                std::snprintf(b, sizeof b, "%+.6f%s", p, std::abs(p) >= head.strong ? ";strong" : "");
                open_[{t.id, h}] = p > 0;
                c.note({"predict", t.id, s, p > 0, mid, kHorizonsMs[h], b});
            }
        };
        ticks_.on_target = [this](Context& c, int s, const TickSample& t, size_t h, int64_t mid) {
            if (h >= kPredicted) return;
            const bool up = take(t.id, h);
            const char* r = mid == t.entry_e8 ? "flat" : (mid > t.entry_e8) == up ? "right" : "wrong";
            Tally& y = tally_[static_cast<size_t>(s)][h];
            y.scored += mid != t.entry_e8;
            y.right += *r == 'r';
            c.note({"score", t.id, s, up, t.entry_e8, kHorizonsMs[h], std::string(r) + ';' + std::to_string(mid)});
        };
        ticks_.on_void = [this](Context& c, int s, const TickSample& t) {
            for (size_t h = t.filled; h < kPredicted; ++h) c.note({"void", t.id, s, take(t.id, h), 0, kHorizonsMs[h], "data_lost"});
        };
    }
    std::string spec() const override { return "predict:" + path_ + ",id=" + model_.id; }
    void on_start(const std::vector<std::string>& symbols) override {
        ticks_.on_start(symbols);
        names_ = symbols;
        tally_.assign(symbols.size(), {});
        for (const auto& s : symbols) {
            const auto it = model_.heads.find(s);
            if (it == model_.heads.end()) throw std::runtime_error("model was not trained on " + s);
            heads_.push_back(&it->second);
        }
    }
    void on_book(Context& c, int s, const OrderBook& b) override { ticks_.on_book(c, s, b); }
    void on_trade(Context& c, int s, const Trade& t) override { ticks_.on_trade(c, s, t); }
    void on_book_lost(Context& c, int s) override { ticks_.on_book_lost(c, s); }
    void on_order_done(Context&, const OrderResult&) override {}
    std::string summary() const override {
        std::string r = "right so far:";
        for (size_t s = 0; s < names_.size(); ++s)
            for (size_t h = 0; h < kPredicted; ++h) {
                const Tally& t = tally_[s][h];
                char b[80];
                std::snprintf(b, sizeof b, "%s %s %" PRId64 "s %.1f%% of %" PRIu64, s + h ? "," : "", names_[s].c_str(), kHorizonsMs[h] / 1000,
                              t.scored ? 100.0 * static_cast<double>(t.right) / static_cast<double>(t.scored) : 0.0, t.scored);
                r += b;
            }
        return r;
    }

private:
    struct Tally { uint64_t scored = 0, right = 0; };
    bool take(uint64_t id, size_t h) {
        const auto it = open_.find({id, h});
        const bool up = it->second;
        open_.erase(it);
        return up;
    }
    std::string path_;
    FrozenModel model_;
    TickSampler ticks_;
    std::vector<const std::array<Head, kPredicted>*> heads_;
    std::vector<std::string> names_;
    std::vector<std::array<Tally, kPredicted>> tally_;
    std::map<std::pair<uint64_t, size_t>, bool> open_;  // direction of unresolved predictions
};

// Everything make_strategy knows, plus "predict:FILE" or "predict:FILE,id=ID".
inline std::unique_ptr<Strategy> make_any_strategy(const std::string& spec) {
    if (!spec.starts_with("predict:")) return make_strategy(spec);
    const size_t c = spec.find(",id=");
    const std::string path = spec.substr(8, c == std::string::npos ? c : c - 8);
    if (path.find_first_of(",\n") != std::string::npos) throw std::runtime_error("bad model path");
    FrozenModel m = FrozenModel::load(path);
    if (c != std::string::npos && spec.substr(c + 4) != m.id)
        throw std::runtime_error("model " + path + " has changed: expected id " + spec.substr(c + 4) + ", found " + m.id);
    return std::make_unique<Predictor>(path, std::move(m));
}

}  // namespace q
