// Aggregated (price -> quantity) limit order book.
//
// Each side is one sorted contiguous array with the BEST price at the back.
// Most updates land near the best price, so inserts and erases move few
// elements, and reading the top of book is a single load.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace q {

struct Level {
    int64_t px;
    int64_t qty;
    bool operator==(const Level&) const = default;
};

template <bool IsBid>
class Side {
public:
    // qty is the new absolute quantity at px; zero removes the level.
    void set(int64_t px, int64_t qty) {
        auto it = std::lower_bound(v_.begin(), v_.end(), px, [](const Level& l, int64_t p) {
            return IsBid ? l.px < p : l.px > p;
        });
        const bool found = it != v_.end() && it->px == px;
        if (qty == 0) {
            if (found) v_.erase(it);
        } else if (found) {
            it->qty = qty;
        } else {
            v_.insert(it, Level{px, qty});
        }
    }
    void clear() { v_.clear(); }
    bool empty() const { return v_.empty(); }
    size_t size() const { return v_.size(); }
    // depth 0 is the best level.
    const Level& at(size_t depth) const { return v_[v_.size() - 1 - depth]; }

private:
    std::vector<Level> v_;
};

class OrderBook {
public:
    Side<true> bids;
    Side<false> asks;

    void load(const std::vector<Level>& b, const std::vector<Level>& a) {
        bids.clear();
        asks.clear();
        apply(b, a);
    }
    void apply(const std::vector<Level>& b, const std::vector<Level>& a) {
        for (const Level& l : b) bids.set(l.px, l.qty);
        for (const Level& l : a) asks.set(l.px, l.qty);
    }
    bool two_sided() const { return !bids.empty() && !asks.empty(); }
    bool crossed() const { return two_sided() && bids.at(0).px >= asks.at(0).px; }
};

inline bool same_top(const OrderBook& a, const OrderBook& b, size_t depth) {
    auto same = [depth](const auto& x, const auto& y) {
        for (size_t i = 0; i < depth; ++i) {
            const bool hx = i < x.size(), hy = i < y.size();
            if (hx != hy) return false;
            if (!hx) return true;
            if (!(x.at(i) == y.at(i))) return false;
        }
        return true;
    };
    return same(a.bids, b.bids) && same(a.asks, b.asks);
}

}  // namespace q
