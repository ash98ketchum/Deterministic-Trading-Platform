#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>

#include "engine.hpp"
#include "net.hpp"
#include "record.hpp"

using namespace q;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define THROWS(x) do { ++checks; bool t = false; try { (void)(x); } catch (const std::exception&) { t = true; } \
    if (!t) { ++failures; std::printf("FAIL %s:%d  no throw: %s\n", __FILE__, __LINE__, #x); } } while (0)

static DepthUpdate upd(int64_t U, int64_t u, std::vector<Level> b, std::vector<Level> a = {}) {
    return DepthUpdate{0, U, u, std::move(b), std::move(a)};
}

static void fixed() {
    CHECK(parse_fixed("45139.11000000") == 4513911000000);
    CHECK(parse_fixed("0.00000001") == 1);
    CHECK(parse_fixed("7") == 700000000);
    CHECK(parse_fixed("1.0000000000") == 100000000);
    THROWS(parse_fixed(""));
    THROWS(parse_fixed("."));
    THROWS(parse_fixed("-1"));
    THROWS(parse_fixed("1.2.3"));
    THROWS(parse_fixed("0.000000001"));
    THROWS(parse_fixed("99999999999999999999"));
}

static void book_basic() {
    OrderBook b;
    b.load({{100, 1}, {99, 2}}, {{101, 3}, {102, 4}});
    CHECK(b.bids.at(0) == (Level{100, 1}));
    CHECK(b.asks.at(0) == (Level{101, 3}));
    b.apply({{100, 0}, {98, 5}}, {{101, 9}});
    CHECK(b.bids.at(0) == (Level{99, 2}));
    CHECK(b.bids.size() == 2);
    CHECK(b.asks.at(0) == (Level{101, 9}));
    b.apply({{50, 0}}, {});  // removing an unknown level is normal
    CHECK(b.bids.size() == 2);
    b.apply({{101, 1}}, {});
    CHECK(b.crossed());
}

// Compare the array-based side against std::map on random operations.
static void book_random() {
    std::mt19937 rng(7);
    Side<true> bid;
    Side<false> ask;
    std::map<int64_t, int64_t, std::greater<>> mb;
    std::map<int64_t, int64_t> ma;
    bool ok = true;
    for (int i = 0; i < 20000; ++i) {
        const int64_t px = rng() % 300, qty = rng() % 3;
        bid.set(px, qty); ask.set(px, qty);
        if (qty) { mb[px] = qty; ma[px] = qty; } else { mb.erase(px); ma.erase(px); }
        if (i % 50) continue;
        ok &= bid.size() == mb.size() && ask.size() == ma.size();
        size_t d = 0;
        for (auto [p, v] : mb) ok &= bid.at(d++) == Level{p, v};
        d = 0;
        for (auto [p, v] : ma) ok &= ask.at(d++) == Level{p, v};
    }
    CHECK(ok);
}

static void sync_rules() {
    const Snapshot snap{100, {{10, 1}}, {{20, 1}}};
    {   // Buffered updates: old dropped, overlapping one applied, then contiguous.
        SymbolBook s;
        CHECK(!s.take_snapshot_request());  // nothing buffered yet
        s.on_update(upd(90, 95, {{10, 9}}));
        CHECK(s.take_snapshot_request());
        CHECK(!s.take_snapshot_request());  // only one in flight
        s.on_update(upd(96, 103, {{11, 2}}));
        s.on_update(upd(104, 105, {{12, 3}}));
        s.on_snapshot(snap);
        CHECK(s.live() && s.last_id() == 105);
        CHECK(s.book().bids.at(0) == (Level{12, 3}) && s.book().bids.size() == 3);
        CHECK(s.book().bids.at(2) == (Level{10, 1}));
        CHECK(s.stats().stale_updates == 1 && s.stats().depth_updates == 2);

        s.on_update(upd(107, 108, {{13, 1}}));  // 106 is missing
        CHECK(!s.live() && s.stats().depth_gaps == 1);
        CHECK(s.take_snapshot_request());
        s.on_snapshot({107, {{13, 7}}, {{20, 1}}});
        CHECK(s.live() && s.last_id() == 108 && s.book().bids.at(0) == (Level{13, 1}));
    }
    {   // Snapshot older than the buffer must be refused and requested again.
        SymbolBook s;
        s.on_update(upd(200, 201, {}));
        CHECK(s.take_snapshot_request());
        s.on_snapshot(snap);
        CHECK(!s.live() && s.stats().snapshots_too_old == 1 && s.take_snapshot_request());
    }
    {   // A gap inside the buffer.
        SymbolBook s;
        s.on_update(upd(101, 102, {}));
        s.on_update(upd(105, 106, {}));
        s.on_snapshot(snap);
        CHECK(!s.live() && s.stats().depth_gaps == 1);
        CHECK(s.take_snapshot_request());
        s.on_snapshot({104, {{10, 1}}, {{20, 1}}});
        CHECK(s.live() && s.last_id() == 106);
    }
    {   // Disconnect and crossed book both force a rebuild.
        SymbolBook s;
        s.on_snapshot(snap);
        CHECK(s.live());
        s.on_update(upd(101, 101, {{25, 1}}));
        CHECK(!s.live() && s.stats().crossed == 1);
        s.on_disconnect();
        CHECK(!s.live() && !s.take_snapshot_request());
    }
}

static void snapshot_across_disconnect() {
    SymbolBook s;
    s.on_update(upd(101, 101, {}));
    CHECK(s.take_snapshot_request());
    s.on_disconnect();
    s.on_snapshot({101, {{10, 1}}, {{20, 1}}});  // requested before the disconnect
    CHECK(!s.live() && s.stats().snapshots_too_old == 1);
    s.on_update(upd(150, 151, {}));
    CHECK(s.take_snapshot_request());
    s.on_snapshot({150, {{11, 1}}, {{20, 1}}});
    CHECK(s.live() && s.last_id() == 151 && s.stats().depth_gaps == 0);
}

static void audits() {
    auto fresh = [] {
        SymbolBook s;
        s.on_snapshot({100, {{10, 1}}, {{20, 1}}});
        s.on_update(upd(101, 103, {{11, 1}}));
        s.on_update(upd(104, 106, {{12, 1}}));
        return s;
    };
    auto a = fresh();  // snapshot id inside an already applied update
    a.on_check({102, {{11, 1}, {10, 1}}, {{20, 1}}});
    CHECK(a.stats().checks_ok == 1 && a.live());
    auto b = fresh();  // snapshot is ahead of us: wait for the update that covers it
    b.on_check({108, {{12, 1}, {11, 1}, {10, 5}}, {{20, 1}}});
    CHECK(b.stats().checks_ok == 0 && b.stats().checks_failed == 0);
    b.on_update(upd(107, 109, {{10, 5}}));
    CHECK(b.stats().checks_ok == 1);
    auto c = fresh();  // a wrong quantity must be caught and force a rebuild
    c.on_check({106, {{12, 1}, {11, 1}, {10, 2}}, {{20, 1}}});
    CHECK(c.stats().checks_failed == 1 && !c.live());
    auto d = fresh();  // too old to compare
    d.on_check({50, {{10, 1}}, {{20, 1}}});
    CHECK(d.stats().checks_skipped == 1 && d.live());
}

// The price leaves the range the first snapshot covered: levels that never
// changed are missing until a refresh brings them in.
static void refreshes() {
    const auto start = [] {
        SymbolBook s;
        s.on_snapshot({100, {{10, 1}}, {{20, 1}}});           // knows nothing above 20
        s.on_update(upd(101, 101, {{11, 1}}));
        return s;
    };
    const Snapshot full{101, {{11, 1}, {10, 1}}, {{20, 1}}};
    auto a = start();
    a.on_check(Snapshot(full), true);
    CHECK(a.stats().checks_ok == 1 && a.stats().refreshes == 1 && a.live() && a.last_id() == 101);
    a.on_update(upd(102, 102, {{12, 1}}));                     // continues without a gap
    CHECK(a.live() && a.stats().depth_gaps == 0 && a.book().bids.at(0) == (Level{12, 1}));

    // More than 100 levels: the far ones are not audited, but must be renewed.
    std::vector<Level> near, all;
    for (int64_t p = 20; p < 120; ++p) near.push_back({p, 1});
    all = near;
    all.push_back({150, 7});
    SymbolBook b;
    b.on_snapshot({100, {{10, 1}}, near});
    b.on_update(upd(101, 101, {}));
    b.on_check({103, {{10, 1}, {9, 4}}, all}, true);           // ahead of us: waits
    CHECK(b.stats().refreshes == 0 && b.book().asks.size() == 100);
    b.on_update(upd(102, 103, {{9, 4}}));
    CHECK(b.stats().refreshes == 1 && b.book().asks.size() == 101 && b.book().asks.at(100) == (Level{150, 7}));
    b.on_check({103, {{10, 1}, {9, 4}}, all});                 // a plain audit replaces nothing
    CHECK(b.stats().refreshes == 1 && b.stats().checks_ok == 2);

    auto c = start();                                          // a refresh must not hide a wrong book
    c.on_check({101, {{11, 2}, {10, 1}}, {{20, 1}}}, true);
    CHECK(c.stats().checks_failed == 1 && c.stats().refreshes == 0 && !c.live());
    auto d = start();                                          // lost data in between: ignored
    d.on_check(Snapshot(full), true);
    d.on_disconnect();
    d.on_check(Snapshot(full), true);
    CHECK(!d.live() && d.stats().refreshes == 1 && d.stats().checks_skipped == 1);
}

static void trades() {
    SymbolBook s;
    for (int64_t id : {5, 6, 9, 9}) s.on_trade({0, id, 1, 1, false});
    CHECK(s.stats().trades == 4 && s.stats().trades_missing == 2 && s.stats().trades_out_of_order == 1);
}

static void json() {
    auto m = parse_stream(R"({"stream":"btcusdt@depth@100ms","data":{"e":"depthUpdate","E":17,"s":"BTCUSDT","U":1,"u":3,"b":[["10.5","0"]],"a":[],"new":{"x":[1,null]}}})");
    CHECK(m.kind == StreamMessage::Depth && m.symbol == "BTCUSDT" && m.depth.last_id == 3);
    CHECK(m.depth.bids.size() == 1 && m.depth.bids[0] == (Level{1050000000, 0}) && m.depth.asks.empty());
    m = parse_stream(R"({"stream":"x","data":{"e":"trade","E":1,"s":"BTCUSDT","t":9,"p":"1.5","q":"2","T":1,"m":true,"M":true}})");
    CHECK(m.kind == StreamMessage::TradeKind && m.trade.id == 9 && m.trade.buyer_is_maker);
    CHECK(parse_stream(R"({"result":null,"id":1})").kind == StreamMessage::Other);
    THROWS(parse_stream(R"({"data":{"e":"depthUpdate","s":"X","U":1,"u":3,"b":[]}})"));
    THROWS(parse_stream(R"({"data":{"e":"trade")"));
    THROWS(parse_stream(R"({"data":{}} x)"));
    THROWS(parse_snapshot(R"({"code":-1003,"msg":"Too many requests"})"));
    const std::string s = R"({"stream":"a","data":{"e":"trade","E":1,"s":"B","t":9,"p":"1.5","q":"2","m":true}})";
    for (size_t i = 0; i < s.size(); ++i) {  // every truncation fails cleanly
        const std::string cut = s.substr(0, i);
        THROWS(parse_stream(cut));
    }
}

static void websocket() {
    CHECK(ws_accept("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");  // RFC 6455 example
    std::string wire("\x01\x03Hel", 5);
    wire += std::string("\x89\x01!", 3);       // ping between fragments
    wire += std::string("\x80\x02lo", 4);
    wire += std::string("\x81\x7e\x01\x00", 4) + std::string(256, 'z');
    WsParser p;
    std::vector<std::string> got;
    for (char c : wire) {  // one byte at a time
        p.feed(&c, 1);
        WsParser::Op op;
        std::string m;
        while (p.next(op, m)) got.push_back(std::to_string(op) + ":" + m);
    }
    CHECK(got.size() == 3 && got[0] == "9:!" && got[1] == "1:Hello" && got[2] == "1:" + std::string(256, 'z'));
    CHECK(decode_chunked("4\r\nWiki\r\n5\r\npedia\r\n0\r\n\r\n") == "Wikipedia");
}

static void recording() {
    const auto dir = std::filesystem::temp_directory_path() / ("qrec_test_" + std::to_string(getpid()));
    std::filesystem::remove_all(dir);
    const int64_t hour = 3'600'000'000'000;
    const std::string big(300'000, 'x');
    {
        RecordWriter w(dir);
        for (int i = 0; i < 10; ++i) w.append({RecType::Stream, i < 6 ? 0 : hour, i, "BTCUSDT", big});
        w.append({RecType::Disconnected, hour, 11, "", "bye"});
    }
    int n = 0;
    bool same = true;
    auto r = read_session(dir, [&](const Record& x) {
        if (n < 10) same &= x.type == RecType::Stream && x.mono_ns == n && x.symbol == "BTCUSDT" && x.payload == big;
        else same &= x.type == RecType::Disconnected && x.payload == "bye";
        ++n;
    });
    CHECK(same && n == 11 && r.files == 2 && r.truncated_files == 0);

    // Cut the tail off the last file, as a crash would.
    std::vector<std::filesystem::path> files;
    for (auto& e : std::filesystem::directory_iterator(dir)) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::filesystem::resize_file(files.back(), std::filesystem::file_size(files.back()) - 5);
    r = read_session(dir, [](const Record&) {});
    CHECK(r.truncated_files == 1 && r.records >= 6);

    // Damage in the middle must be reported, not skipped.
    {
        std::fstream f(files.front(), std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(40);
        f.write("\xff\xff\xff\xff", 4);
    }
    THROWS(read_session(dir, [](const Record&) {}));
    std::filesystem::remove_all(dir);
}

int main() {
    fixed(); book_basic(); book_random(); sync_rules(); snapshot_across_disconnect(); audits(); refreshes(); trades(); json(); websocket(); recording();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
