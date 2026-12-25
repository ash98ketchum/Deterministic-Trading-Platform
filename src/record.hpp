// On-disk event log. Everything the engine ever sees goes through here, in the
// exact order it was processed.
//
// A file is a series of independent zstd frames (one per flush, checksummed),
// so a crash loses at most the last unflushed few seconds. Inside, records are:
//   u32 body_len | u8 type | u8 sym_len | i64 wall_ns | i64 mono_ns | sym | payload
// Integers are little-endian (native on every platform this targets).
#pragma once
#include <utility>
#include <zstd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace q {

enum class RecType : uint8_t {
    Meta = 0,          // payload: comma-separated symbols
    Connected = 1,
    Stream = 2,        // payload: raw websocket text
    Snapshot = 3,      // payload: raw REST body, used to build the book
    Check = 4,         // payload: raw REST body, used to audit the book
    Disconnected = 5,  // payload: reason
    Kill = 6,          // someone pulled the kill switch; payload: how
    Refresh = 7,       // payload: raw REST body, audits the book and then replaces it
};

struct Record {
    RecType type;
    int64_t wall_ns = 0;
    int64_t mono_ns = 0;
    std::string_view symbol;
    std::string_view payload;
};

inline constexpr size_t kRecHeader = 18;
inline constexpr size_t kMaxBody = 64u << 20;

struct FileCloser { void operator()(FILE* f) const { if (f) std::fclose(f); } };
using File = std::unique_ptr<FILE, FileCloser>;

class RecordWriter {
public:
    explicit RecordWriter(std::filesystem::path dir) : dir_(std::move(dir)), ctx_(ZSTD_createCCtx()) {
        std::filesystem::create_directories(dir_);
        ZSTD_CCtx_setParameter(ctx_, ZSTD_c_compressionLevel, 3);
        ZSTD_CCtx_setParameter(ctx_, ZSTD_c_checksumFlag, 1);
    }
    ~RecordWriter() {
        try { flush(); } catch (const std::exception& e) { std::fprintf(stderr, "final flush failed: %s\n", e.what()); }
        ZSTD_freeCCtx(ctx_);
    }
    RecordWriter(const RecordWriter&) = delete;
    RecordWriter& operator=(const RecordWriter&) = delete;

    void append(const Record& r) {
        const int64_t hour = r.wall_ns / 3'600'000'000'000;
        if (!file_ || hour != hour_) { flush(); open(r.wall_ns); hour_ = hour; }
        if (buf_.empty()) first_mono_ = r.mono_ns;
        const uint32_t body = static_cast<uint32_t>(kRecHeader + r.symbol.size() + r.payload.size());
        put(&body, 4);
        const uint8_t type = static_cast<uint8_t>(r.type), sl = static_cast<uint8_t>(r.symbol.size());
        put(&type, 1); put(&sl, 1);
        put(&r.wall_ns, 8); put(&r.mono_ns, 8);
        put(r.symbol.data(), r.symbol.size());
        put(r.payload.data(), r.payload.size());
        if (buf_.size() >= (1u << 20) || r.mono_ns - first_mono_ >= 5'000'000'000) flush();
    }
    void flush() {
        if (buf_.empty()) return;
        out_.resize(ZSTD_compressBound(buf_.size()));
        const size_t n = ZSTD_compress2(ctx_, out_.data(), out_.size(), buf_.data(), buf_.size());
        if (ZSTD_isError(n)) throw std::runtime_error(ZSTD_getErrorName(n));
        if (std::fwrite(out_.data(), 1, n, file_.get()) != n || std::fflush(file_.get()) != 0)
            throw std::runtime_error("record: write failed (disk full?)");
        raw_bytes += buf_.size();
        disk_bytes += n;
        buf_.clear();
        if (std::filesystem::space(dir_).available < (2ull << 30))
            throw std::runtime_error("record: less than 2 GB of disk left, stopping");
    }
    uint64_t raw_bytes = 0, disk_bytes = 0;

private:
    void put(const void* p, size_t n) { const char* c = static_cast<const char*>(p); buf_.insert(buf_.end(), c, c + n); }
    void open(int64_t wall_ns) {
        const time_t t = static_cast<time_t>(wall_ns / 1'000'000'000);
        tm g{};
        gmtime_r(&t, &g);
        char ts[32], name[64];
        std::strftime(ts, sizeof ts, "%Y%m%dT%H%M%SZ", &g);
        std::snprintf(name, sizeof name, "%06d_%s.qrec.zst", index_++, ts);
        file_.reset(std::fopen((dir_ / name).c_str(), "wbx"));  // x: never overwrite
        if (!file_) throw std::runtime_error("record: cannot create " + (dir_ / name).string());
    }
    std::filesystem::path dir_;
    ZSTD_CCtx* ctx_;
    File file_;
    int64_t hour_ = -1, first_mono_ = 0;
    int index_ = 0;
    std::vector<char> buf_, out_;
};

struct ReadResult { uint64_t records = 0; int files = 0; int truncated_files = 0; };

// Calls fn(const Record&) for every record of a session directory, in order.
template <class F>
ReadResult read_session(const std::filesystem::path& dir, F&& fn) {
    std::vector<std::filesystem::path> files;
    for (const auto& e : std::filesystem::directory_iterator(dir))
        if (e.path().string().ends_with(".qrec.zst")) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    if (files.empty()) throw std::runtime_error("no .qrec.zst files in " + dir.string());

    ReadResult res;
    std::unique_ptr<ZSTD_DCtx, size_t (*)(ZSTD_DCtx*)> ctx(ZSTD_createDCtx(), ZSTD_freeDCtx);
    std::vector<char> in(1 << 17), chunk(1 << 17), buf;
    for (const auto& path : files) {
        File f(std::fopen(path.c_str(), "rb"));
        if (!f) throw std::runtime_error("cannot open " + path.string());
        ZSTD_DCtx_reset(ctx.get(), ZSTD_reset_session_only);
        buf.clear();
        size_t last = 0, n;
        while ((n = std::fread(in.data(), 1, in.size(), f.get())) > 0) {
            ZSTD_inBuffer ib{in.data(), n, 0};
            bool full = false;
            while (ib.pos < ib.size || full) {
                ZSTD_outBuffer ob{chunk.data(), chunk.size(), 0};
                last = ZSTD_decompressStream(ctx.get(), &ob, &ib);
                if (ZSTD_isError(last)) throw std::runtime_error(path.string() + ": corrupt: " + ZSTD_getErrorName(last));
                full = ob.pos == ob.size;
                buf.insert(buf.end(), chunk.data(), chunk.data() + ob.pos);
                size_t off = 0;
                while (buf.size() - off >= 4) {
                    uint32_t body;
                    std::memcpy(&body, buf.data() + off, 4);
                    if (body < kRecHeader || body > kMaxBody) throw std::runtime_error(path.string() + ": bad record length");
                    if (buf.size() - off - 4 < body) break;
                    const char* p = buf.data() + off + 4;
                    const size_t sl = static_cast<uint8_t>(p[1]);
                    if (kRecHeader + sl > body) throw std::runtime_error(path.string() + ": bad symbol length");
                    Record r{static_cast<RecType>(p[0]), 0, 0, {}, {}};
                    std::memcpy(&r.wall_ns, p + 2, 8);
                    std::memcpy(&r.mono_ns, p + 10, 8);
                    r.symbol = {p + kRecHeader, sl};
                    r.payload = {p + kRecHeader + sl, body - kRecHeader - sl};
                    fn(static_cast<const Record&>(r));
                    ++res.records;
                    off += 4 + body;
                }
                buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(off));
            }
        }
        if (std::ferror(f.get())) throw std::runtime_error("read error in " + path.string());
        // A crash mid-write leaves an unfinished frame at the end of a file.
        if (last != 0 || !buf.empty()) ++res.truncated_files;
        ++res.files;
    }
    return res;
}

}  // namespace q
