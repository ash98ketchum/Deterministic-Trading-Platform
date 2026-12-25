// Deterministic market-data engine.
//
// Input:  a sequence of Records. Output: order books, counters and a hash.
// It performs no I/O, reads no clock and uses no randomness, so the live
// recorder and the replay tool run this same code and must get the same hash.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "messages.hpp"
#include "order_book.hpp"
#include "record.hpp"

namespace q {

struct SymbolStats {
    uint64_t depth_updates = 0;    // applied to the book
    uint64_t stale_updates = 0;    // already covered by the snapshot
    uint64_t depth_gaps = 0;       // missed updates detected -> rebuild
    uint64_t snapshots = 0;        // snapshots that produced a live book
    uint64_t snapshots_too_old = 0;
    uint64_t crossed = 0;          // best bid >= best ask -> rebuild
    uint64_t trades = 0;
    uint64_t trades_missing = 0;   // holes in the trade id sequence
    uint64_t trades_out_of_order = 0;
    uint64_t checks_ok = 0, checks_failed = 0, checks_skipped = 0;
    uint64_t refreshes = 0;        // audits that also renewed the far levels
};

// One symbol's book, built from a REST snapshot plus websocket diffs.
class SymbolBook {
public:
    static constexpr size_t kCheckDepth = 100;
    static constexpr size_t kRecent = 100;       // ~10 s of 100 ms updates
    static constexpr size_t kMaxPending = 6000;  // ~10 min without a snapshot

    bool live() const { return live_; }
    const OrderBook& book() const { return book_; }
    int64_t last_id() const { return last_id_; }
    const SymbolStats& stats() const { return stats_; }

    // True once per needed snapshot; the caller must then deliver one.
    bool take_snapshot_request() {
        if (live_ || in_flight_ || pending_.empty()) return false;
        return in_flight_ = true;
    }

    void on_disconnect() {
        invalidate();
        pending_.clear();
        // A snapshot still on its way predates the updates we are about to
        // miss, so it must not bring the book back to life.
        discard_next_snapshot_ = in_flight_;
    }

    void on_update(DepthUpdate&& u) {
        if (!live_) {
            if (pending_.size() >= kMaxPending) pending_.pop_front();
            pending_.push_back(std::move(u));
            return;
        }
        apply_live(std::move(u));
        resolve_check();
    }

    void on_snapshot(const Snapshot& s) {
        in_flight_ = false;
        if (discard_next_snapshot_) {
            discard_next_snapshot_ = false;
            ++stats_.snapshots_too_old;
            return;
        }
        if (live_) return;
        while (!pending_.empty() && pending_.front().last_id <= s.last_id) {
            ++stats_.stale_updates;
            pending_.pop_front();
        }
        if (!pending_.empty() && pending_.front().first_id > s.last_id + 1) {
            ++stats_.snapshots_too_old;  // updates between it and our buffer are lost
            return;
        }
        book_.load(s.bids, s.asks);
        last_id_ = s.last_id;
        live_ = true;
        ++stats_.snapshots;
        std::deque<DepthUpdate> todo;
        todo.swap(pending_);
        for (DepthUpdate& u : todo) on_update(std::move(u));  // re-buffers after a gap
    }

    // Audit: build a second book from an independent snapshot, bring it to the
    // same update id as ours, and require the top levels to match exactly.
    //
    // refresh: s is a full snapshot; if the audit passes, continue from it. A book
    // only knows the levels its first snapshot covered plus those that changed
    // since, so after a large price move untouched levels would be missing.
    void on_check(Snapshot&& s, bool refresh = false) {
        if (!live_ || check_) { ++stats_.checks_skipped; return; }
        check_ = std::move(s);
        refresh_ = refresh;
        resolve_check();
    }

    // False for a repeated or out-of-order trade, which must not be acted on.
    bool on_trade(const Trade& t) {
        ++stats_.trades;
        if (last_trade_ >= 0) {
            if (t.id <= last_trade_) { ++stats_.trades_out_of_order; return false; }
            stats_.trades_missing += static_cast<uint64_t>(t.id - last_trade_ - 1);
        }
        last_trade_ = t.id;
        return true;
    }

private:
    void invalidate() {
        live_ = false;
        recent_.clear();
        if (check_) { check_.reset(); ++stats_.checks_skipped; }
    }

    void apply_live(DepthUpdate&& u) {
        if (u.last_id <= last_id_) { ++stats_.stale_updates; return; }
        if (u.first_id > last_id_ + 1) {
            ++stats_.depth_gaps;
            invalidate();
            pending_.push_back(std::move(u));
            return;
        }
        book_.apply(u.bids, u.asks);
        last_id_ = u.last_id;
        ++stats_.depth_updates;
        if (book_.crossed()) {
            ++stats_.crossed;
            invalidate();
            return;
        }
        recent_.push_back(std::move(u));
        if (recent_.size() > kRecent) recent_.pop_front();
    }

    void resolve_check() {
        if (!check_ || !live_ || last_id_ < check_->last_id) return;
        const Snapshot s = std::move(*check_);
        check_.reset();
        OrderBook other;
        other.load(s.bids, s.asks);
        int64_t id = s.last_id;
        for (const DepthUpdate& u : recent_) {
            if (u.last_id <= id) continue;
            if (u.first_id > id + 1) break;
            other.apply(u.bids, u.asks);
            id = u.last_id;
        }
        // The snapshot is older than the update history we keep: inconclusive.
        if (id != last_id_) { ++stats_.checks_skipped; return; }
        if (same_top(book_, other, kCheckDepth)) {
            ++stats_.checks_ok;
            if (refresh_) { book_ = std::move(other); ++stats_.refreshes; }
            return;
        }
        ++stats_.checks_failed;
        invalidate();
    }

    OrderBook book_;
    bool live_ = false, in_flight_ = false, discard_next_snapshot_ = false, refresh_ = false;
    int64_t last_id_ = 0, last_trade_ = -1;
    std::deque<DepthUpdate> pending_, recent_;
    std::optional<Snapshot> check_;
    SymbolStats stats_;
};

class Engine {
public:
    void on_record(const Record& r) {
        trade_book_ = nullptr;
        process(r);
        for (auto& [name, b] : books_)
            if (b.take_snapshot_request() && requests_.size() < 1000) requests_.push_back(name);  // replays never collect
    }

    // Snapshots the engine needs. They are decided inside on_record, so whether
    // and when a caller collects them cannot influence the engine.
    std::vector<std::string> take_snapshot_requests() { return std::exchange(requests_, {}); }

    const std::map<std::string, SymbolBook, std::less<>>& books() const { return books_; }
    // Set only while the last record was a new trade.
    const SymbolBook* trade_book() const { return trade_book_; }
    const Trade& trade() const { return trade_; }
    uint64_t hash() const { return hash_; }
    uint64_t connections() const { return connections_; }
    uint64_t other_messages() const { return other_; }
    int64_t last_event_us() const { return last_event_us_; }

private:
    void process(const Record& r) {
        switch (r.type) {
            case RecType::Meta: {
                std::string_view s = r.payload;
                while (!s.empty()) {
                    const size_t c = s.find(',');
                    books_.try_emplace(std::string(s.substr(0, c)));
                    s = c == std::string_view::npos ? std::string_view{} : s.substr(c + 1);
                }
                break;
            }
            case RecType::Connected: ++connections_; break;
            case RecType::Kill: break;  // does not touch the books
            case RecType::Disconnected:
                for (auto& [_, b] : books_) b.on_disconnect();
                break;
            case RecType::Stream: on_stream(r.payload); break;
            case RecType::Snapshot: {
                SymbolBook& b = find(r.symbol);
                b.on_snapshot(parse_snapshot(r.payload));
                mix_book(b);
                break;
            }
            case RecType::Check: find(r.symbol).on_check(parse_snapshot(r.payload)); break;
            case RecType::Refresh: find(r.symbol).on_check(parse_snapshot(r.payload), true); break;
            default: throw std::runtime_error("engine: unknown record type");
        }
    }

    SymbolBook& find(std::string_view s) {
        auto it = books_.find(s);
        if (it == books_.end()) throw std::runtime_error("engine: unknown symbol " + std::string(s));
        return it->second;
    }
    void on_stream(std::string_view payload) {
        StreamMessage m = parse_stream(payload);
        if (m.kind == StreamMessage::Other) { ++other_; return; }
        SymbolBook& b = find(m.symbol);
        if (m.kind == StreamMessage::Depth) {
            last_event_us_ = m.depth.event_us;
            b.on_update(std::move(m.depth));
            mix_book(b);
        } else {
            last_event_us_ = m.trade.event_us;
            if (b.on_trade(m.trade)) { trade_ = m.trade; trade_book_ = &b; }
            mix(m.trade.id); mix(m.trade.px); mix(m.trade.qty); mix(m.trade.buyer_is_maker);
        }
    }
    // FNV-1a over 64-bit words, covering the top 10 levels after every change.
    void mix(int64_t v) { hash_ = (hash_ ^ static_cast<uint64_t>(v)) * 1099511628211ull; hash_ ^= hash_ >> 32; }
    void mix_book(const SymbolBook& b) {
        mix(b.live());
        mix(b.last_id());
        if (!b.live()) return;
        auto side = [this](const auto& s) {
            for (size_t i = 0; i < 10 && i < s.size(); ++i) { mix(s.at(i).px); mix(s.at(i).qty); }
        };
        side(b.book().bids);
        side(b.book().asks);
    }

    std::map<std::string, SymbolBook, std::less<>> books_;
    const SymbolBook* trade_book_ = nullptr;
    Trade trade_;
    uint64_t hash_ = 14695981039346656037ull;
    std::vector<std::string> requests_;
    uint64_t connections_ = 0, other_ = 0;
    int64_t last_event_us_ = 0;
};

}  // namespace q
