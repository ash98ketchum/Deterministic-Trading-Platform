// Ridge regression and honest measures of predictive power.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace q {

struct LinearModel {
    std::vector<double> mean, sd, w;
    double bias = 0;
    double predict(const double* x) const {
        double y = bias;
        for (size_t i = 0; i < w.size(); ++i) y += w[i] * std::clamp((x[i] - mean[i]) / sd[i], -5.0, 5.0);
        return y;
    }
};

// X is row-major, n rows of k features. penalty is relative to the data (0.01 = 1%).
inline LinearModel fit_ridge(const std::vector<double>& X, const std::vector<double>& y, size_t k, double penalty) {
    const size_t n = y.size();
    if (n < 10 * k || X.size() != n * k) throw std::runtime_error("fit: not enough data");
    LinearModel m;
    m.mean.assign(k, 0); m.sd.assign(k, 0); m.w.assign(k, 0);
    for (size_t r = 0; r < n; ++r) for (size_t i = 0; i < k; ++i) m.mean[i] += X[r * k + i];
    for (double& v : m.mean) v /= static_cast<double>(n);
    for (size_t r = 0; r < n; ++r) for (size_t i = 0; i < k; ++i) m.sd[i] += std::pow(X[r * k + i] - m.mean[i], 2);
    for (double& v : m.sd) v = std::max(std::sqrt(v / static_cast<double>(n)), 1e-12);
    for (double v : y) m.bias += v;
    m.bias /= static_cast<double>(n);

    std::vector<double> A(k * k), b(k), z(k), zm(k);
    for (size_t r = 0; r < n; ++r) {
        for (size_t i = 0; i < k; ++i) z[i] = std::clamp((X[r * k + i] - m.mean[i]) / m.sd[i], -5.0, 5.0);
        for (size_t i = 0; i < k; ++i) {
            zm[i] += z[i] / static_cast<double>(n);
            b[i] += z[i] * (y[r] - m.bias);
            for (size_t j = 0; j <= i; ++j) A[i * k + j] += z[i] * z[j];
        }
    }
    for (size_t i = 0; i < k; ++i) A[i * k + i] += penalty * static_cast<double>(n);
    for (size_t i = 0; i < k; ++i)  // Cholesky, in place
        for (size_t j = 0; j <= i; ++j) {
            double s = A[i * k + j];
            for (size_t l = 0; l < j; ++l) s -= A[i * k + l] * A[j * k + l];
            if (i == j) { if (s <= 0) throw std::runtime_error("fit: singular"); A[i * k + i] = std::sqrt(s); }
            else A[i * k + j] = s / A[j * k + j];
        }
    for (size_t i = 0; i < k; ++i) { for (size_t l = 0; l < i; ++l) b[i] -= A[i * k + l] * b[l]; b[i] /= A[i * k + i]; }
    for (size_t i = k; i-- > 0;) { for (size_t l = i + 1; l < k; ++l) b[i] -= A[l * k + i] * b[l]; b[i] /= A[i * k + i]; }
    m.w = b;
    for (size_t i = 0; i < k; ++i) m.bias -= m.w[i] * zm[i];
    return m;
}

// Mean with a standard error that treats each block (day, minute...) as one
// observation, because observations inside a block are not independent.
class BlockMean {
public:
    void add(int64_t block, double v) { auto& b = b_[block]; b.first += v; b.second += 1; sum_ += v; n_ += 1; }
    double mean() const { return n_ > 0 ? sum_ / n_ : 0; }
    double se() const {
        double s = 0;
        const double m = mean(), g = static_cast<double>(b_.size());
        for (const auto& [_, b] : b_) s += std::pow(b.first - m * b.second, 2);
        return g > 1 ? std::sqrt(s * g / (g - 1)) / n_ : 0;
    }
    int64_t count() const { return static_cast<int64_t>(n_); }
    // With only a few blocks the standard error itself is meaningless.
    bool enough_blocks() const { return b_.size() >= 10; }
private:
    std::map<int64_t, std::pair<double, double>> b_;
    double sum_ = 0, n_ = 0;
};

struct Observation { int64_t block; double pred, move; };

struct Quality {
    double correlation = 0;
    BlockMean hit_all, hit_top;     // direction right; moves of exactly zero are left out
    BlockMean move_top;             // move in the predicted direction
    double zero_share = 0;
    BlockMean up;                   // share of up moves: what always guessing "up" scores
    BlockMean edge;                 // hit minus the better of always "up" / always "down"
};

// "top" = the 5% of observations with the largest predictions.
inline Quality measure(const std::vector<Observation>& v) {
    Quality q;
    if (v.size() < 20) return q;
    std::vector<double> size;
    double mp = 0, mm = 0, pp = 0, mv = 0, pm = 0;
    const double n = static_cast<double>(v.size());
    for (const auto& o : v) { size.push_back(std::abs(o.pred)); mp += o.pred / n; mm += o.move / n; }
    const auto cut = size.begin() + static_cast<std::ptrdiff_t>(0.95 * n);
    std::nth_element(size.begin(), cut, size.end());
    const double top = *cut;
    for (const auto& o : v) {
        pp += (o.pred - mp) * (o.pred - mp); mv += (o.move - mm) * (o.move - mm); pm += (o.pred - mp) * (o.move - mm);
        const bool is_top = std::abs(o.pred) >= top;
        if (is_top) q.move_top.add(o.block, o.pred > 0 ? o.move : -o.move);
        if (o.move == 0) { q.zero_share += 1 / n; continue; }
        const double hit = (o.pred > 0) == (o.move > 0);
        q.hit_all.add(o.block, hit);
        q.up.add(o.block, o.move > 0);
        if (is_top) q.hit_top.add(o.block, hit);
    }
    const bool guess_up = q.up.mean() >= 0.5;
    for (const auto& o : v)
        if (o.move != 0) q.edge.add(o.block, ((o.pred > 0) == (o.move > 0)) - static_cast<double>((o.move > 0) == guess_up));
    q.correlation = pp > 0 && mv > 0 ? pm / std::sqrt(pp * mv) : 0;
    return q;
}

}  // namespace q
