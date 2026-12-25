// Downloads complete one-minute bars from Binance's public API into a CSV file.
//   history SYMBOL START_DAY DAYS OUT.csv     (START_DAY as YYYY-MM-DD, UTC)
#include <atomic>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "messages.hpp"
#include "net.hpp"

int main(int argc, char** argv) {
    using namespace q;
    if (argc != 5) { std::fprintf(stderr, "usage: history SYMBOL YYYY-MM-DD DAYS OUT.csv\n"); return 2; }
    try {
        const std::string symbol = argv[1], out = argv[4];
        for (char c : symbol) if (!std::isalnum(static_cast<unsigned char>(c))) throw std::runtime_error("bad symbol");
        tm day{};
        const char* end = strptime(argv[2], "%Y-%m-%d", &day);
        const int64_t days = std::stoll(argv[3]);
        if (!end || *end || days < 1 || days > 2000) throw std::runtime_error("bad date or number of days");
        const int64_t start = static_cast<int64_t>(timegm(&day)) * 1000, minutes = days * 1440;
        if (start + minutes * 60'000 > static_cast<int64_t>(std::time(nullptr)) * 1000) throw std::runtime_error("range is not complete yet");

        const size_t jobs = static_cast<size_t>((minutes + 999) / 1000);
        std::vector<std::string> parts(jobs);
        std::vector<int> rows(jobs);
        std::atomic<size_t> next{0};
        std::atomic<bool> failed{false};
        std::mutex m;
        std::string why;
        auto work = [&] {
            for (size_t j; !failed && (j = next++) < jobs;) {
                const int64_t from = start + static_cast<int64_t>(j) * 60'000'000;
                const int64_t to = std::min(from + 60'000'000, start + minutes * 60'000) - 1;
                const std::string target = "/api/v3/klines?symbol=" + symbol + "&interval=1m&limit=1000&startTime=" +
                                           std::to_string(from) + "&endTime=" + std::to_string(to);
                std::string error;
                for (int attempt = 0; attempt < 5; ++attempt) {
                    if (attempt) std::this_thread::sleep_for(std::chrono::seconds(1 << attempt));
                    try {
                        const HttpResponse r = https_get("data-api.binance.vision", target);
                        if (r.status == 429 || r.status == 418) { attempt = 5; }  // told to slow down: stop
                        if (r.status != 200) throw NetError("http " + std::to_string(r.status));
                        std::string csv;
                        int n = 0;
                        Json js(r.body);
                        js.array([&] {
                            js.expect('[');
                            const int64_t t = js.integer(); js.expect(',');
                            csv += std::to_string(t);
                            for (int k = 0; k < 5; ++k) {  // open high low close volume
                                const std::string_view v = js.string(); js.expect(',');
                                (void)parse_fixed(v);
                                csv += ','; csv += v;
                            }
                            js.skip(); js.expect(',');     // close time
                            js.skip(); js.expect(',');     // quote volume
                            csv += ',' + std::to_string(js.integer()); js.expect(',');
                            const std::string_view buy = js.string(); js.expect(',');
                            (void)parse_fixed(buy);
                            csv += ','; csv += buy; csv += '\n';
                            js.skip(); js.expect(',');
                            js.skip(); js.expect(']');
                            ++n;
                        });
                        js.finish();
                        parts[j] = std::move(csv);
                        rows[j] = n;
                        error.clear();
                        break;
                    } catch (const std::exception& e) { error = e.what(); }
                }
                if (!error.empty()) { std::lock_guard l(m); failed = true; why = error; }
            }
        };
        std::vector<std::thread> pool;
        for (int i = 0; i < 4; ++i) pool.emplace_back(work);
        for (auto& t : pool) t.join();
        if (failed) throw std::runtime_error("download failed: " + why);

        std::filesystem::create_directories(std::filesystem::path(out).parent_path());
        std::ofstream f(out + ".part");
        f << "open_ms,open,high,low,close,volume,trades,taker_buy_volume\n";
        int64_t total = 0;
        for (size_t j = 0; j < jobs; ++j) { f << parts[j]; total += rows[j]; }
        f.close();
        if (!f) throw std::runtime_error("cannot write " + out);
        std::filesystem::rename(out + ".part", out);
        std::printf("%s: %lld bars, %lld missing\n", symbol.c_str(), static_cast<long long>(total), static_cast<long long>(minutes - total));
    } catch (const std::exception& e) { std::fprintf(stderr, "history: %s\n", e.what()); return 1; }
}
