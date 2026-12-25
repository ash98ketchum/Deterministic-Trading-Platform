// Gradient boosted regression trees on binned features. Deterministic: no
// sampling, and ties go to the first feature and the lowest bin.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace q {

struct BoostParams { int trees = 200, depth = 3, min_leaf = 200; double rate = 0.05; };

class BoostedTrees {
public:
    static constexpr int kBins = 32;

    // X is row-major, one row of k features per target.
    void fit(const std::vector<double>& X, const std::vector<double>& y, size_t k, BoostParams p = {}) {
        const size_t n = y.size();
        if (k == 0 || X.size() != n * k || n < 2 * static_cast<size_t>(p.min_leaf) || p.depth < 1 || p.depth > 8) throw std::runtime_error("boost: not enough data");
        k_ = k;
        rate_ = p.rate;
        depth_ = p.depth;
        trees_.clear();
        cuts_.assign(k, {});
        std::vector<uint8_t> bin(n * k);
        for (size_t f = 0; f < k; ++f) {  // equally filled bins
            std::vector<double> v(n);
            for (size_t r = 0; r < n; ++r) v[r] = X[r * k + f];
            std::sort(v.begin(), v.end());
            for (int b = 1; b < kBins; ++b) {
                const double c = v[n * static_cast<size_t>(b) / kBins];
                if (cuts_[f].empty() || c > cuts_[f].back()) cuts_[f].push_back(c);
            }
            for (size_t r = 0; r < n; ++r) bin[r * k + f] = static_cast<uint8_t>(std::upper_bound(cuts_[f].begin(), cuts_[f].end(), X[r * k + f]) - cuts_[f].begin());
        }
        base_ = 0;
        for (double v : y) base_ += v / static_cast<double>(n);
        std::vector<double> rest(n);
        for (size_t r = 0; r < n; ++r) rest[r] = y[r] - base_;

        const size_t inner = (size_t{1} << depth_) - 1, leaves = inner + 1;
        std::vector<uint32_t> node(n);
        struct Cell { double sum = 0; int64_t n = 0; };
        for (int t = 0; t < p.trees; ++t) {
            Tree tree;
            tree.split.assign(inner, {});
            tree.leaf.assign(leaves, 0);
            std::fill(node.begin(), node.end(), 0);
            for (int d = 0; d < depth_; ++d) {
                const size_t first = (size_t{1} << d) - 1, width = size_t{1} << d;
                std::vector<Cell> hist(width * k * kBins);
                for (size_t r = 0; r < n; ++r)
                    for (size_t f = 0; f < k; ++f) {
                        Cell& c = hist[((node[r] - first) * k + f) * kBins + bin[r * k + f]];
                        c.sum += rest[r];
                        ++c.n;
                    }
                for (size_t w = 0; w < width; ++w) {
                    Cell all;
                    for (int b = 0; b < kBins; ++b) { all.sum += hist[w * k * kBins + static_cast<size_t>(b)].sum; all.n += hist[w * k * kBins + static_cast<size_t>(b)].n; }
                    double best = 1e-12;
                    for (size_t f = 0; f < k; ++f) {
                        Cell left;
                        for (int b = 0; b + 1 < kBins; ++b) {
                            const Cell& c = hist[(w * k + f) * kBins + static_cast<size_t>(b)];
                            left.sum += c.sum;
                            left.n += c.n;
                            const int64_t right = all.n - left.n;
                            if (left.n < p.min_leaf || right < p.min_leaf) continue;
                            const double rs = all.sum - left.sum;
                            const double gain = left.sum * left.sum / static_cast<double>(left.n) + rs * rs / static_cast<double>(right) - all.sum * all.sum / static_cast<double>(all.n);
                            if (gain > best) { best = gain; tree.split[first + w] = {static_cast<int>(f), b}; }
                        }
                    }
                }
                for (size_t r = 0; r < n; ++r) {
                    const Split& s = tree.split[node[r]];  // without a split everything goes left
                    node[r] = 2 * node[r] + 1 + (s.feature >= 0 && bin[r * k + static_cast<size_t>(s.feature)] > s.bin);
                }
            }
            std::vector<Cell> sums(leaves);
            for (size_t r = 0; r < n; ++r) { Cell& c = sums[node[r] - inner]; c.sum += rest[r]; ++c.n; }
            for (size_t l = 0; l < leaves; ++l) if (sums[l].n) tree.leaf[l] = rate_ * sums[l].sum / static_cast<double>(sums[l].n);
            for (size_t r = 0; r < n; ++r) rest[r] -= tree.leaf[node[r] - inner];
            trees_.push_back(std::move(tree));
        }
    }
    double predict(const double* x) const {
        double y = base_;
        for (const Tree& t : trees_) {
            size_t i = 0;
            for (int d = 0; d < depth_; ++d) {
                const Split& s = t.split[i];
                // bin > b means x is at or above cut b
                i = 2 * i + 1 + (s.feature >= 0 && static_cast<size_t>(s.bin) < cuts_[static_cast<size_t>(s.feature)].size() && x[s.feature] >= cuts_[static_cast<size_t>(s.feature)][static_cast<size_t>(s.bin)]);
            }
            y += t.leaf[i - t.split.size()];
        }
        return y;
    }

private:
    struct Split { int feature = -1, bin = 0; };
    struct Tree { std::vector<Split> split; std::vector<double> leaf; };
    size_t k_ = 0;
    int depth_ = 0;
    double rate_ = 0, base_ = 0;
    std::vector<std::vector<double>> cuts_;
    std::vector<Tree> trees_;
};

}  // namespace q
