// One-minute bars and the features of the bar study.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace q {

struct Bars {
    std::vector<int64_t> open_ms;
    std::vector<double> open, close, volume, buy;

    static Bars load(const std::string& path) {
        Bars b;
        std::ifstream f(path);
        std::string line;
        if (!std::getline(f, line) || !line.starts_with("open_ms,")) throw std::runtime_error("cannot read " + path);
        while (std::getline(f, line)) {
            double v[8];
            const char* p = line.c_str();
            for (double& x : v) { char* e; x = std::strtod(p, &e); if (e == p) throw std::runtime_error("bad row in " + path); p = *e ? e + 1 : e; }
            b.add(static_cast<int64_t>(v[0]), v[1], v[4], v[5], v[7]);
        }
        return b;
    }
    void add(int64_t t, double o, double c, double vol, double taker_buy) {
        if (!open_ms.empty() && t != open_ms.back() + 60'000) throw std::runtime_error("bars are not contiguous");
        open_ms.push_back(t); open.push_back(o); close.push_back(c); volume.push_back(vol); buy.push_back(taker_buy);
    }
    size_t size() const { return open.size(); }
};

inline constexpr size_t kBarFeatures = 20;
inline constexpr size_t kWarmup = 1441;  // minutes of history a feature row needs
using BarRow = std::array<double, kBarFeatures>;

// Features at the close of bar t, using bars up to and including t only.
class BarFeatures {
public:
    BarFeatures(const Bars& own, const Bars& other) : a_(own), b_(other), t0_(own.open_ms.front()) {
        if (own.open_ms != other.open_ms) throw std::runtime_error("bars of the two symbols do not line up");
    }
    double sigma(size_t t) const { return a_.sigma(t, 1440); }  // of one-minute log returns
    BarRow at(size_t t) const {
        BarRow x{};
        size_t i = 0;
        const double s = sigma(t), so = b_.sigma(t, 1440);
        for (size_t k : {1, 5, 15, 60, 240, 1440}) x[i++] = a_.ret(t, k) / (s * std::sqrt(static_cast<double>(k)));
        for (size_t k : {1, 5, 15, 60, 240}) x[i++] = a_.flow(t, k);
        x[i++] = std::log((a_.vol(t, 60) / 60 + 1e-9) / (a_.vol(t, 1440) / 1440 + 1e-9));
        x[i++] = std::log(a_.sigma(t, 60) / s);
        for (size_t k : {5, 15, 60}) x[i++] = b_.ret(t, k) / (so * std::sqrt(static_cast<double>(k)));
        for (size_t k : {5, 60}) x[i++] = b_.flow(t, k);
        const double day = static_cast<double>((t0_ / 60'000 + static_cast<int64_t>(t)) % 1440) / 1440 * 2 * M_PI;
        x[i++] = std::sin(day);
        x[i++] = std::cos(day);
        return x;
    }

private:
    struct Sums {
        explicit Sums(const Bars& b) : lc(b.size() + 1), r2(b.size() + 1), v(b.size() + 1), buy(b.size() + 1) {
            for (size_t i = 0; i < b.size(); ++i) {
                lc[i + 1] = std::log(b.close[i]);
                const double r = i ? lc[i + 1] - lc[i] : 0;
                r2[i + 1] = r2[i] + r * r; v[i + 1] = v[i] + b.volume[i]; buy[i + 1] = buy[i] + b.buy[i];
            }
        }
        double ret(size_t t, size_t k) const { return lc[t + 1] - lc[t + 1 - k]; }
        double vol(size_t t, size_t k) const { return v[t + 1] - v[t + 1 - k]; }
        double sigma(size_t t, size_t k) const { return std::sqrt(std::max(0.0, r2[t + 1] - r2[t + 1 - k]) / static_cast<double>(k)) + 1e-6; }
        double flow(size_t t, size_t k) const { const double q = vol(t, k); return q > 0 ? 2 * (buy[t + 1] - buy[t + 1 - k]) / q - 1 : 0; }
        std::vector<double> lc, r2, v, buy;  // index i + 1 belongs to bar i
    };
    Sums a_, b_;
    int64_t t0_;
};

// Log return of buying at the open after bar t and selling h minutes later.
inline double forward_return(const Bars& b, size_t t, size_t h) { return std::log(b.open[t + 1 + h] / b.open[t + 1]); }

struct Trades { int64_t n = 0, wins = 0; double gross_bps = 0, net_bps = 0; };

// Long only, one position at a time, held for h minutes.
template <class Predict>
Trades trade_bars(const Bars& b, size_t from, size_t to, size_t h, double enter_bps, double cost_bps, Predict&& predict_bps) {
    Trades r;
    for (size_t t = from; t + 1 + h < to;) {
        if (predict_bps(t) <= enter_bps) { ++t; continue; }
        const double g = (b.open[t + 1 + h] / b.open[t + 1] - 1) * 1e4;
        ++r.n; r.gross_bps += g; r.net_bps += g - cost_bps; r.wins += g > cost_bps;
        t += h;
    }
    return r;
}

}  // namespace q
