// Hand-made exchange messages and a random market for the tests.
#pragma once
#include <random>
#include <string>
#include <vector>

#include "record.hpp"

namespace q {

struct Rec { RecType type; int64_t t; std::string sym, body; };
using Lines = std::vector<std::string>;

inline std::string depth(const std::string& s, int64_t U, int64_t u, const std::string& b, const std::string& a, int64_t t = 0) {
    return R"({"stream":"x","data":{"e":"depthUpdate","E":)" + std::to_string(t / 1000) + R"(,"s":")" + s + R"(","U":)" + std::to_string(U) + R"(,"u":)" +
           std::to_string(u) + R"(,"b":[)" + b + R"(],"a":[)" + a + "]}}";
}
inline std::string lvl(int px, int qty) { return "[\"" + std::to_string(px) + "\",\"" + std::to_string(qty) + "\"]"; }
inline std::string snap(int64_t id, const std::string& b, const std::string& a) {
    return R"({"lastUpdateId":)" + std::to_string(id) + R"(,"bids":[)" + b + R"(],"asks":[)" + a + "]}";
}
inline std::string trade(const std::string& s, int64_t id, int px, int64_t t = 0) {
    return R"({"stream":"x","data":{"e":"trade","E":)" + std::to_string(t / 1000) + R"(,"s":")" + s + R"(","t":)" + std::to_string(id) + R"(,"p":")" +
           std::to_string(px) + R"(","q":"1","m":false}})";
}

// Random but reproducible market with gaps, disconnects, trades and rebuilds.
inline std::vector<Rec> market(uint32_t seed, int n) {
    std::mt19937 rng(seed);
    std::vector<Rec> v{{RecType::Meta, 0, "", "AAA,BBB"}, {RecType::Connected, 1, "", ""}};
    const std::string names[2] = {"AAA", "BBB"};
    int64_t id[2] = {100, 100}, tid[2] = {1, 1}, t = 1;
    int quiet[2] = {0, 0};  // updates to send before the next snapshot
    bool need[2] = {true, true}, asked[2] = {false, false};
    auto side = [&](int lo) { std::string s; for (int i = 0; i < 5; ++i) s += (i ? "," : "") + lvl(lo + i, 1 + rng() % 9); return s; };
    for (int i = 0; i < n; ++i) {
        t += 1 + rng() % 200'000'000;
        const int k = rng() % 2;
        const int what = rng() % 100;
        if (what < 30) { v.push_back({RecType::Stream, t, "", trade(names[k], tid[k]++, 100, t)}); continue; }
        if (what == 30) {
            v.push_back({RecType::Disconnected, t, "", "x"});
            for (int j : {0, 1})  // a snapshot requested earlier arrives too late
                if (need[j] && asked[j]) v.push_back({RecType::Snapshot, t + 1, names[j], snap(id[j], side(95), side(100))});
            v.push_back({RecType::Connected, t + 1, "", ""});
            for (int j : {0, 1}) { asked[j] = false; id[j] += 7; need[j] = true; quiet[j] = 2; }
            continue;
        }
        if (what < 33) { id[k] += 5; need[k] = true; quiet[k] = 2; }  // lose updates
        const int64_t U = id[k] + 1, u = U + rng() % 4;
        v.push_back({RecType::Stream, t, "", depth(names[k], U, u, side(95), side(100), t)});
        id[k] = u;
        if (need[k]) asked[k] = true;
        if (need[k] && quiet[k]-- <= 0) {
            v.push_back({RecType::Snapshot, t + 1, names[k], snap(id[k], side(95), side(100))});
            need[k] = asked[k] = false;
        }
    }
    return v;
}

}  // namespace q
