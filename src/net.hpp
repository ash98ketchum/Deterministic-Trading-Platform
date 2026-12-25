// TLS socket, HTTPS GET and a websocket (RFC 6455) client on top of OpenSSL.
#pragma once
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace q {

struct NetError : std::runtime_error { using std::runtime_error::runtime_error; };

class TlsSocket {
public:
    // Reads time out after 200 ms so that callers can do other work.
    TlsSocket(const std::string& host, const std::string& port) {
        addrinfo hints{}, *list = nullptr;
        hints.ai_socktype = SOCK_STREAM;
        if (int rc = getaddrinfo(host.c_str(), port.c_str(), &hints, &list); rc != 0)
            throw NetError("dns " + host + ": " + gai_strerror(rc));
        std::unique_ptr<addrinfo, void (*)(addrinfo*)> guard(list, freeaddrinfo);
        for (addrinfo* a = list; a && fd_ < 0; a = a->ai_next) fd_ = try_connect(*a);
        if (fd_ < 0) throw NetError("cannot connect to " + host);
        try {
            const int one = 1;
            setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            set_timeout(5000);
            ssl_ = SSL_new(context());
            if (!ssl_ || SSL_set_fd(ssl_, fd_) != 1 || SSL_set_tlsext_host_name(ssl_, host.c_str()) != 1 ||
                SSL_set1_host(ssl_, host.c_str()) != 1)
                throw NetError("tls setup failed");
            if (SSL_connect(ssl_) != 1) throw NetError("tls handshake with " + host + ": " + ssl_error());
            set_timeout(200);
        } catch (...) {
            close();
            throw;
        }
    }
    ~TlsSocket() { close(); }
    TlsSocket(const TlsSocket&) = delete;
    TlsSocket& operator=(const TlsSocket&) = delete;

    // >0 bytes read, 0 timeout, -1 peer closed the connection.
    int read(char* p, int n) {
        ERR_clear_error();
        const int r = SSL_read(ssl_, p, n);
        if (r > 0) return r;
        switch (SSL_get_error(ssl_, r)) {
            case SSL_ERROR_WANT_READ:
            case SSL_ERROR_WANT_WRITE: return 0;
            case SSL_ERROR_ZERO_RETURN: return -1;
            default: throw NetError("read: " + ssl_error());
        }
    }
    void write(std::string_view s) {
        ERR_clear_error();
        for (int tries = 0; tries < 25; ++tries) {
            const int r = SSL_write(ssl_, s.data(), static_cast<int>(s.size()));
            if (r == static_cast<int>(s.size())) return;
            const int e = SSL_get_error(ssl_, r);
            if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) break;
        }
        throw NetError("write: " + ssl_error());
    }

private:
    static SSL_CTX* context() {
        static SSL_CTX* ctx = [] {
            SSL_CTX* c = SSL_CTX_new(TLS_client_method());
            if (!c) throw NetError("SSL_CTX_new failed");
            SSL_CTX_set_min_proto_version(c, TLS1_2_VERSION);
            SSL_CTX_set_verify(c, SSL_VERIFY_PEER, nullptr);
            SSL_CTX_set_default_verify_paths(c);
            return c;
        }();
        return ctx;
    }
    static std::string ssl_error() {
        const unsigned long e = ERR_get_error();
        if (!e) return errno ? strerror(errno) : "connection lost";
        char b[256];
        ERR_error_string_n(e, b, sizeof b);
        return b;
    }
    static int try_connect(const addrinfo& a) {
        const int fd = socket(a.ai_family, a.ai_socktype, a.ai_protocol);
        if (fd < 0) return -1;
        const int flags = fcntl(fd, F_GETFL);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        bool ok = ::connect(fd, a.ai_addr, a.ai_addrlen) == 0;
        if (!ok && errno == EINPROGRESS) {
            pollfd p{fd, POLLOUT, 0};
            int err = 0;
            socklen_t len = sizeof err;
            ok = poll(&p, 1, 5000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0;
        }
        if (!ok) { ::close(fd); return -1; }
        fcntl(fd, F_SETFL, flags);
        return fd;
    }
    void set_timeout(int ms) {
        const timeval tv{ms / 1000, (ms % 1000) * 1000};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    void close() {
        if (ssl_) SSL_free(ssl_);
        if (fd_ >= 0) ::close(fd_);
        ssl_ = nullptr;
        fd_ = -1;
    }
    int fd_ = -1;
    SSL* ssl_ = nullptr;
};

inline std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

// Value of an HTTP header, or "" when absent. `head` includes the status line.
inline std::string header(std::string_view head, const std::string& name) {
    const std::string h = lower(head);
    size_t p = h.find("\r\n" + lower(name) + ":");
    if (p == std::string::npos) return "";
    p += name.size() + 3;
    size_t e = h.find("\r\n", p);
    if (e == std::string::npos) e = h.size();
    while (p < e && head[p] == ' ') ++p;
    while (e > p && head[e - 1] == ' ') --e;
    return std::string(head.substr(p, e - p));
}

inline std::string decode_chunked(std::string_view s) {
    std::string out;
    for (;;) {
        const size_t e = s.find("\r\n");
        if (e == std::string_view::npos) throw NetError("http: bad chunk");
        const size_t n = std::stoul(std::string(s.substr(0, e)), nullptr, 16);
        s.remove_prefix(e + 2);
        if (n == 0) return out;
        if (s.size() < n + 2) throw NetError("http: truncated chunk");
        out.append(s.substr(0, n));
        s.remove_prefix(n + 2);
    }
}

struct HttpResponse { int status = 0; std::string head, body; };

inline HttpResponse https_get(const std::string& host, const std::string& target) {
    TlsSocket s(host, "443");
    s.write("GET " + target + " HTTP/1.1\r\nHost: " + host +
            "\r\nUser-Agent: md-recorder\r\nAccept: application/json\r\nConnection: close\r\n\r\n");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    std::string data;
    char buf[16384];
    size_t head_end = std::string::npos;
    size_t want = std::string::npos;
    for (;;) {
        if (std::chrono::steady_clock::now() > deadline) throw NetError("http: timed out");
        const int n = s.read(buf, sizeof buf);
        if (n < 0) break;
        data.append(buf, static_cast<size_t>(n));
        if (head_end == std::string::npos && (head_end = data.find("\r\n\r\n")) != std::string::npos) {
            const std::string cl = header(std::string_view(data).substr(0, head_end), "Content-Length");
            if (!cl.empty()) want = head_end + 4 + std::stoul(cl);
        }
        if (want != std::string::npos && data.size() >= want) break;
    }
    if (head_end == std::string::npos || data.size() < 12) throw NetError("http: no response");
    if (want != std::string::npos && data.size() < want) throw NetError("http: truncated body");
    HttpResponse r;
    r.head = data.substr(0, head_end);
    r.status = std::stoi(data.substr(9, 3));
    r.body = data.substr(head_end + 4);
    if (lower(header(r.head, "Transfer-Encoding")) == "chunked") r.body = decode_chunked(r.body);
    return r;
}

inline std::string base64(const unsigned char* p, int n) {
    std::string r(static_cast<size_t>(4 * ((n + 2) / 3)), '\0');
    EVP_EncodeBlock(reinterpret_cast<unsigned char*>(r.data()), p, n);
    return r;
}

inline std::string ws_accept(const std::string& key) {
    const std::string s = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    unsigned char d[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(s.data()), s.size(), d);
    return base64(d, SHA_DIGEST_LENGTH);
}

// Incremental parser for server-to-client websocket frames.
class WsParser {
public:
    enum Op : uint8_t { Continuation = 0, Text = 1, Binary = 2, Close = 8, Ping = 9, Pong = 10 };
    static constexpr uint64_t kMaxMessage = 32u << 20;

    void feed(const char* p, size_t n) {
        if (off_ > 0 && off_ == buf_.size()) { buf_.clear(); off_ = 0; }
        else if (off_ > (1u << 20)) { buf_.erase(0, off_); off_ = 0; }
        buf_.append(p, n);
    }
    // Extracts one complete message; fragments are joined.
    bool next(Op& op, std::string& out) {
        for (;;) {
            const size_t have = buf_.size() - off_;
            const auto* b = reinterpret_cast<const unsigned char*>(buf_.data() + off_);
            if (have < 2) return false;
            const bool fin = b[0] & 0x80;
            const uint8_t code = b[0] & 0x0f;
            if (b[0] & 0x70) throw NetError("ws: reserved bits set");
            if (b[1] & 0x80) throw NetError("ws: server frame is masked");
            uint64_t len = b[1] & 0x7f;
            const size_t ext = len == 126 ? 2 : len == 127 ? 8 : 0;
            if (have < 2 + ext) return false;
            if (ext) len = 0;
            for (size_t i = 0; i < ext; ++i) len = len << 8 | b[2 + i];
            if (len > kMaxMessage || msg_.size() + len > kMaxMessage) throw NetError("ws: message too large");
            if (have < 2 + ext + len) return false;
            const std::string_view body(buf_.data() + off_ + 2 + ext, static_cast<size_t>(len));
            off_ += 2 + ext + static_cast<size_t>(len);
            if (code >= 8) {  // control frames may arrive between fragments
                if (!fin || len > 125) throw NetError("ws: bad control frame");
                op = static_cast<Op>(code);
                out.assign(body);
                return true;
            }
            if ((code == Continuation) != in_message_) throw NetError("ws: bad fragment order");
            if (code != Continuation) { msg_op_ = static_cast<Op>(code); in_message_ = true; }
            msg_.append(body);
            if (!fin) continue;
            in_message_ = false;
            op = msg_op_;
            out.swap(msg_);
            msg_.clear();
            return true;
        }
    }

private:
    std::string buf_, msg_;
    size_t off_ = 0;
    bool in_message_ = false;
    Op msg_op_ = Text;
};

class WsClient {
public:
    WsClient(const std::string& host, const std::string& port, const std::string& target) : s_(host, port) {
        unsigned char k[16];
        if (RAND_bytes(k, sizeof k) != 1) throw NetError("ws: no randomness");
        const std::string key = base64(k, sizeof k);
        s_.write("GET " + target + " HTTP/1.1\r\nHost: " + host + ":" + port +
                 "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " +
                 key + "\r\n\r\n");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        std::string data;
        char buf[4096];
        size_t end;
        while ((end = data.find("\r\n\r\n")) == std::string::npos) {
            if (std::chrono::steady_clock::now() > deadline) throw NetError("ws: handshake timed out");
            const int n = s_.read(buf, sizeof buf);
            if (n < 0) throw NetError("ws: closed during handshake");
            data.append(buf, static_cast<size_t>(n));
        }
        const std::string_view head = std::string_view(data).substr(0, end);
        if (!head.starts_with("HTTP/1.1 101")) throw NetError("ws: refused: " + std::string(head.substr(0, head.find('\r'))));
        if (header(head, "Sec-WebSocket-Accept") != ws_accept(key)) throw NetError("ws: bad accept key");
        parser_.feed(data.data() + end + 4, data.size() - end - 4);
    }

    enum Result { Message, Timeout };
    // Throws NetError when the connection ends for any reason.
    Result recv(std::string& out) {
        for (;;) {
            WsParser::Op op;
            while (parser_.next(op, out)) {
                if (op == WsParser::Text) return Message;
                if (op == WsParser::Ping) send(WsParser::Pong, out);
                if (op == WsParser::Close) throw NetError("ws: server closed the stream");
            }
            char buf[65536];
            const int n = s_.read(buf, sizeof buf);
            if (n == 0) return Timeout;
            if (n < 0) throw NetError("ws: connection closed");
            parser_.feed(buf, static_cast<size_t>(n));
        }
    }

private:
    void send(WsParser::Op op, std::string_view body) {  // body <= 125 bytes
        unsigned char mask[4];
        if (RAND_bytes(mask, sizeof mask) != 1) throw NetError("ws: no randomness");
        std::string f{static_cast<char>(0x80 | op), static_cast<char>(0x80 | body.size())};
        f.append(reinterpret_cast<char*>(mask), 4);
        for (size_t i = 0; i < body.size(); ++i) f.push_back(static_cast<char>(body[i] ^ mask[i % 4]));
        s_.write(f);
    }
    TlsSocket s_;
    WsParser parser_;
};

}  // namespace q
