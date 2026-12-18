#include "net/WebSocketTransport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <random>
#include <vector>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include "assets/EmbeddedAssets.hpp"
#include "net/Protocol.hpp"

namespace spindle::net {

Endpoint webSocketRelayEndpoint() { return Endpoint::memory(0x57534B54u); }

namespace {
std::mutex& tlsLock();
int parseBuiltInRoots(mbedtls_x509_crt& chain);
} // namespace

std::size_t builtInRootCount() {
    const std::lock_guard<std::mutex> lock(tlsLock());
    mbedtls_x509_crt chain;
    mbedtls_x509_crt_init(&chain);
    std::size_t count = 0;
    if (parseBuiltInRoots(chain) >= 0)
        for (const mbedtls_x509_crt* c = &chain; c && c->raw.len > 0; c = c->next) ++count;
    mbedtls_x509_crt_free(&chain);
    return count;
}

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kConnectTimeout = std::chrono::seconds(10);
constexpr auto kWriteTimeout = std::chrono::seconds(3);
constexpr int kPollMs = 4;            // how long the connection waits for data between sends
constexpr std::size_t kMaxPending = 512;
constexpr std::size_t kMaxIncoming = 4096;
constexpr std::size_t kMaxMessage = 4096; // relay packets are at most kMaxDatagram
constexpr std::string_view kCreateRoute = "/v1/create";
constexpr std::string_view kRoomRoute = "/v1/room/";     // JOIN <code>
constexpr std::string_view kRejoinRoute = "/v1/rejoin/"; // back in a seat after a lost connection
// The relay closes with 1000 when it is done with this connection (the room closed, a refused
// request); any other close (a restart, 1012, or going away, 1001) is worth coming back from.
constexpr std::uint16_t kCloseNormal = 1000;

// ---------------------------------------------------------------- sockets

#if defined(_WIN32)
using Sock = SOCKET;
const Sock kNoSock = INVALID_SOCKET;
using AddrLen = int;
using IoLen = int;
int lastError() { return WSAGetLastError(); }
bool wouldBlock(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR; }
void closeSock(Sock s) { closesocket(s); }
bool startNetwork() {
    static const bool ok = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}
#else
using Sock = int;
constexpr Sock kNoSock = -1;
using AddrLen = socklen_t;
using IoLen = std::size_t;
int lastError() { return errno; }
bool wouldBlock(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINPROGRESS || e == EINTR; }
void closeSock(Sock s) { ::close(s); }
bool startNetwork() { return true; }
#endif

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL; // a closed peer must not kill the game with SIGPIPE
#else
constexpr int kSendFlags = 0;
#endif

void prepare(Sock s) {
    int one = 1;
#if defined(_WIN32)
    u_long on = 1;
    ioctlsocket(s, static_cast<long>(FIONBIO), &on); // the macro is unsigned, the parameter signed
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#if defined(SO_NOSIGPIPE)
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); // Apple: no MSG_NOSIGNAL
#endif
#endif
    // Small packets 20 to 60 times a second: never hold them back to fill a segment.
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
}

enum class Wait { Read, Write };

// True when the socket is ready (or has an error to report) within timeoutMs.
bool waitFor(Sock s, Wait w, int timeoutMs) {
#if defined(_WIN32)
    WSAPOLLFD p{};
    p.fd = s;
    p.events = static_cast<SHORT>(w == Wait::Read ? POLLRDNORM : POLLWRNORM);
    return WSAPoll(&p, 1, timeoutMs) > 0;
#else
    pollfd p{};
    p.fd = s;
    p.events = static_cast<short>(w == Wait::Read ? POLLIN : POLLOUT);
    return ::poll(&p, 1, timeoutMs) > 0;
#endif
}

int msLeft(Clock::time_point deadline) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return static_cast<int>(std::clamp<long long>(left, 0, 50));
}

Sock connectTcp(const std::string& host, std::uint16_t port, Clock::time_point deadline, const std::atomic<bool>& stop, std::string& error) {
    if (!startNetwork()) {
        error = "winsock could not start";
        return kNoSock;
    }
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list = nullptr;
    const std::string service = std::to_string(port);
    if (getaddrinfo(host.c_str(), service.c_str(), &hints, &list) != 0 || !list) {
        error = "could not look up " + host;
        return kNoSock;
    }
    Sock result = kNoSock;
    for (addrinfo* a = list; a && result == kNoSock && !stop; a = a->ai_next) {
        const Sock s = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == kNoSock) continue;
        prepare(s);
        if (::connect(s, a->ai_addr, static_cast<AddrLen>(a->ai_addrlen)) != 0) {
            if (!wouldBlock(lastError())) {
                error = "could not connect to " + host + " (error " + std::to_string(lastError()) + ")";
                closeSock(s);
                continue;
            }
            bool ready = false;
            while (!ready && !stop && Clock::now() < deadline) ready = waitFor(s, Wait::Write, msLeft(deadline));
            int soError = 0;
            AddrLen len = sizeof soError;
            if (!ready || getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &len) != 0 || soError != 0) {
                error = ready ? "could not connect to " + host + " (error " + std::to_string(soError) + ")" : "connecting to " + host + " timed out";
                closeSock(s);
                continue;
            }
        }
        result = s;
    }
    freeaddrinfo(list);
    return result;
}

// ---------------------------------------------------------------- TLS

// Mbed TLS is built without its threading layer, and its PSA crypto core (TLS 1.3) has global state:
// every call into it, from any connection's thread, holds this lock. Calls never block on the network
// (the sockets are non-blocking), so the lock is held for microseconds. Never destroyed: a detached
// connection thread may still be finishing when the program exits.
std::mutex& tlsLock() {
    static auto* m = new std::mutex;
    return *m;
}

std::string tlsError(int code) {
    char buf[160] = {};
    mbedtls_strerror(code, buf, sizeof buf);
    return buf;
}

// The built-in roots: the embedded PEM ends with a NUL, which Mbed TLS's PEM parsing wants counted.
// Returns Mbed TLS's result (negative: nothing usable; positive: that many certificates skipped).
int parseBuiltInRoots(mbedtls_x509_crt& chain) {
    const auto pem = assets::findEmbedded("certs/cacert.pem");
    if (!pem) return MBEDTLS_ERR_X509_FILE_IO_ERROR;
    return mbedtls_x509_crt_parse(&chain, pem->data(), pem->size() + 1);
}

// One transport's random generator and, for wss://, its trust and TLS settings.
class TlsSetup {
public:
    TlsSetup() {
        const std::lock_guard<std::mutex> lock(tlsLock());
        mbedtls_entropy_init(&entropy_);
        mbedtls_ctr_drbg_init(&drbg_);
        mbedtls_x509_crt_init(&cas_);
        mbedtls_ssl_config_init(&conf_);
        static bool psaReady = false;
        if (!psaReady) psaReady = psa_crypto_init() == PSA_SUCCESS;
        static constexpr char kPersonal[] = "spindle websocket";
        rngReady_ = psaReady && mbedtls_ctr_drbg_seed(&drbg_, mbedtls_entropy_func, &entropy_, reinterpret_cast<const unsigned char*>(kPersonal),
                                                       sizeof kPersonal - 1) == 0;
    }
    ~TlsSetup() {
        const std::lock_guard<std::mutex> lock(tlsLock());
        mbedtls_ssl_config_free(&conf_);
        mbedtls_x509_crt_free(&cas_);
        mbedtls_ctr_drbg_free(&drbg_);
        mbedtls_entropy_free(&entropy_);
    }
    TlsSetup(const TlsSetup&) = delete;
    TlsSetup& operator=(const TlsSetup&) = delete;

    void random(std::uint8_t* out, std::size_t n) {
        if (rngReady_) {
            const std::lock_guard<std::mutex> lock(tlsLock());
            if (mbedtls_ctr_drbg_random(&drbg_, out, n) == 0) return;
        }
        static thread_local std::random_device device; // only if the OS generator failed
        for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::uint8_t>(device());
    }

    // The client settings for wss://, made once: the built-in roots plus caFile.
    const mbedtls_ssl_config* config(const std::string& caFile, std::string& error) {
        if (configReady_) return &conf_;
        if (!rngReady_) {
            error = "no random generator for TLS";
            return nullptr;
        }
        const std::lock_guard<std::mutex> lock(tlsLock());
        if (parseBuiltInRoots(cas_) < 0) {
            error = "the built-in root certificates did not load";
            return nullptr;
        }
        if (!caFile.empty()) {
            if (const int r = mbedtls_x509_crt_parse_file(&cas_, caFile.c_str()); r != 0) {
                error = "could not load " + caFile + ": " + (r < 0 ? tlsError(r) : std::to_string(r) + " certificates failed");
                return nullptr;
            }
        }
        if (const int r = mbedtls_ssl_config_defaults(&conf_, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT); r != 0) {
            error = tlsError(r);
            return nullptr;
        }
        mbedtls_ssl_conf_authmode(&conf_, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&conf_, &cas_, nullptr);
        mbedtls_ssl_conf_rng(&conf_, mbedtls_ctr_drbg_random, &drbg_);
        mbedtls_ssl_conf_min_tls_version(&conf_, MBEDTLS_SSL_VERSION_TLS1_2);
        static const char* kAlpn[] = {"http/1.1", nullptr};
        mbedtls_ssl_conf_alpn_protocols(&conf_, kAlpn);
        configReady_ = true;
        return &conf_;
    }

private:
    mbedtls_entropy_context entropy_;
    mbedtls_ctr_drbg_context drbg_;
    mbedtls_x509_crt cas_;
    mbedtls_ssl_config conf_;
    bool rngReady_ = false;
    bool configReady_ = false;
};

// ---------------------------------------------------------------- one connection

class Connection {
public:
    explicit Connection(TlsSetup& setup) : setup_(setup) {}
    ~Connection() { teardown(); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    bool open(const WebSocketOptions& options, const std::string& route, const std::atomic<bool>& stop) {
        const Clock::time_point deadline = Clock::now() + kConnectTimeout;
        sock_ = connectTcp(options.url.host, options.url.port, deadline, stop, error_);
        if (sock_ == kNoSock) return false;
        if (options.url.tls && !startTls(options, deadline, stop)) return false;
        std::array<std::uint8_t, 16> nonce{};
        setup_.random(nonce.data(), nonce.size());
        const std::string key = wsKey(nonce);
        const std::string request = wsUpgradeRequest(options.url, route, key, options.userAgent);
        if (!writeAll(std::span(reinterpret_cast<const std::uint8_t*>(request.data()), request.size()), deadline)) return false;
        std::string reply;
        std::array<std::uint8_t, 2048> buf{};
        while (!stop) {
            std::size_t got = 0;
            const Io io = rawRead(buf.data(), buf.size(), got);
            if (io == Io::Done) {
                reply.append(reinterpret_cast<const char*>(buf.data()), got);
                const WsUpgradeReply r = parseUpgradeReply(reply, key);
                if (r.status == WsUpgradeReply::Status::Failed) return fail(r.error);
                if (r.status == WsUpgradeReply::Status::Ok) {
                    reader_.feed(std::span(reinterpret_cast<const std::uint8_t*>(reply.data()) + r.headerBytes, reply.size() - r.headerBytes));
                    return true;
                }
                continue;
            }
            if (io == Io::Closed || io == Io::Failed) return fail(io == Io::Closed ? "the server closed the connection" : error_);
            if (Clock::now() >= deadline) return fail("the server did not answer the upgrade");
            waitFor(sock_, io == Io::WantWrite ? Wait::Write : Wait::Read, msLeft(deadline));
        }
        return fail("stopped");
    }

    // The service menu's network check: TCP, TLS (wss) and a plain GET of the relay's address, timed,
    // stopping at the end of the reply's headers. Nothing is upgraded and no room is made.
    WsProbeTimes probe(const WebSocketOptions& options, const std::atomic<bool>& stop) {
        WsProbeTimes t;
        const auto ms = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        const Clock::time_point start = Clock::now();
        const Clock::time_point deadline = start + kConnectTimeout;
        sock_ = connectTcp(options.url.host, options.url.port, deadline, stop, error_);
        if (sock_ == kNoSock) return t.error = error_, t;
        const Clock::time_point connected = Clock::now();
        t.connectMs = ms(start, connected);
        if (options.url.tls && !startTls(options, deadline, stop)) return t.error = error_, t;
        const Clock::time_point secured = Clock::now();
        t.tlsMs = options.url.tls ? ms(connected, secured) : 0.0;
        const std::string request = wsProbeRequest(options.url, options.userAgent);
        if (!writeAll(std::span(reinterpret_cast<const std::uint8_t*>(request.data()), request.size()), deadline))
            return t.error = error_.empty() ? std::string("sending failed") : error_, t;
        std::string reply;
        std::array<std::uint8_t, 2048> buf{};
        while (!stop) {
            std::size_t got = 0;
            const Io io = rawRead(buf.data(), buf.size(), got);
            if (io == Io::Done) {
                reply.append(reinterpret_cast<const char*>(buf.data()), got);
                if (reply.find("\r\n\r\n") != std::string::npos || reply.size() > 16384) break;
                continue;
            }
            if (io == Io::Closed || io == Io::Failed) break;
            if (Clock::now() >= deadline) return t.error = "the relay did not answer", t;
            waitFor(sock_, io == Io::WantWrite ? Wait::Write : Wait::Read, msLeft(deadline));
        }
        t.replyMs = ms(secured, Clock::now());
        t.status = parseHttpStatus(reply);
        if (t.status == 0) return t.error = reply.empty() ? std::string("the relay closed without answering") : std::string("the relay's answer is not HTTP"), t;
        t.ok = true;
        teardown();
        return t;
    }

    bool sendFrame(WsOpcode op, std::span<const std::uint8_t> payload) {
        std::array<std::uint8_t, 4> mask{};
        setup_.random(mask.data(), mask.size());
        const auto frame = wsClientFrame(op, payload, mask);
        return writeAll(frame, Clock::now() + kWriteTimeout);
    }

    // Reads what arrived (waiting up to waitMs when nothing had), answers pings, and adds binary
    // messages to `out`. False once the connection is gone.
    bool pump(int waitMs, std::vector<std::vector<std::uint8_t>>& out) {
        if (!tlsBuffered()) waitFor(sock_, Wait::Read, waitMs);
        std::array<std::uint8_t, 4096> buf{};
        bool alive = true;
        for (int guard = 0; guard < 256; ++guard) {
            std::size_t got = 0;
            const Io io = rawRead(buf.data(), buf.size(), got);
            if (io == Io::Done) {
                reader_.feed(std::span(buf.data(), got));
                continue;
            }
            if (io == Io::WantWrite) {
                waitFor(sock_, Wait::Write, 10);
                continue;
            }
            if (io == Io::Closed || io == Io::Failed) {
                if (io == Io::Closed) error_ = "the server closed the connection";
                alive = false;
            }
            break;
        }
        while (auto m = reader_.next()) {
            switch (m->op) {
            case WsOpcode::Binary:
                if (m->data.size() <= kMaxDatagram) out.push_back(std::move(m->data));
                break;
            case WsOpcode::Ping:
                if (!sendFrame(WsOpcode::Pong, m->data)) return false;
                break;
            case WsOpcode::Close: {
                const int code = m->data.size() >= 2 ? (m->data[0] << 8) | m->data[1] : 0;
                closedByServer_ = code == kCloseNormal;
                error_ = "the server closed the connection (" + std::to_string(code) + ")";
                sendFrame(WsOpcode::Close, m->data.size() >= 2 ? std::span<const std::uint8_t>(m->data.data(), 2) : std::span<const std::uint8_t>());
                return false;
            }
            default: break; // text and pongs: nothing for us
            }
        }
        if (reader_.failed()) {
            error_ = reader_.error();
            return false;
        }
        return alive;
    }

    // A normal close (1000), best effort.
    void close() {
        static constexpr std::array<std::uint8_t, 2> kNormal = {kCloseNormal >> 8, kCloseNormal & 0xFF};
        if (sock_ != kNoSock) sendFrame(WsOpcode::Close, kNormal);
        teardown();
    }

    bool closedByServer() const { return closedByServer_; }
    const std::string& error() const { return error_; }

private:
    enum class Io { Done, WantRead, WantWrite, Closed, Failed };

    static int bioSend(void* self, const unsigned char* buf, std::size_t len) {
        const Sock s = static_cast<Connection*>(self)->sock_;
        const auto n = ::send(s, reinterpret_cast<const char*>(buf), static_cast<IoLen>(std::min<std::size_t>(len, 1 << 20)), kSendFlags);
        if (n >= 0) return static_cast<int>(n);
        return wouldBlock(lastError()) ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    }
    static int bioRecv(void* self, unsigned char* buf, std::size_t len) {
        const Sock s = static_cast<Connection*>(self)->sock_;
        const auto n = ::recv(s, reinterpret_cast<char*>(buf), static_cast<IoLen>(std::min<std::size_t>(len, 1 << 20)), 0);
        if (n >= 0) return static_cast<int>(n); // 0: the peer closed (Mbed TLS reports CONN_EOF)
        return wouldBlock(lastError()) ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
    }

    bool fail(std::string why) {
        error_ = std::move(why);
        teardown();
        return false;
    }

    bool startTls(const WebSocketOptions& options, Clock::time_point deadline, const std::atomic<bool>& stop) {
        const mbedtls_ssl_config* conf = setup_.config(options.caFile, error_);
        if (!conf) return fail(error_);
        {
            const std::lock_guard<std::mutex> lock(tlsLock());
            mbedtls_ssl_init(&ssl_);
            tls_ = true;
            if (const int r = mbedtls_ssl_setup(&ssl_, conf); r != 0) return error_ = tlsError(r), false;
            // The host name is the server name sent (SNI) and the name its certificate must carry.
            if (const int r = mbedtls_ssl_set_hostname(&ssl_, options.url.host.c_str()); r != 0) return error_ = tlsError(r), false;
            mbedtls_ssl_set_bio(&ssl_, this, bioSend, bioRecv, nullptr);
        }
        while (!stop) {
            int r = 0;
            {
                const std::lock_guard<std::mutex> lock(tlsLock());
                r = mbedtls_ssl_handshake(&ssl_);
            }
            if (r == 0) return true;
            if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
                std::string why = "TLS with " + options.url.host + " failed: " + tlsError(r);
                if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
                    char info[256] = {};
                    {
                        const std::lock_guard<std::mutex> lock(tlsLock());
                        mbedtls_x509_crt_verify_info(info, sizeof info, "", mbedtls_ssl_get_verify_result(&ssl_));
                    }
                    std::string detail = info;
                    std::replace(detail.begin(), detail.end(), '\n', ' ');
                    while (!detail.empty() && detail.back() == ' ') detail.pop_back();
                    if (!detail.empty()) why += " (" + detail + ")";
                }
                return fail(why);
            }
            if (Clock::now() >= deadline) return fail("TLS with " + options.url.host + " timed out");
            waitFor(sock_, r == MBEDTLS_ERR_SSL_WANT_WRITE ? Wait::Write : Wait::Read, msLeft(deadline));
        }
        return fail("stopped");
    }

    bool tlsBuffered() {
        if (!tls_) return false;
        const std::lock_guard<std::mutex> lock(tlsLock());
        return mbedtls_ssl_get_bytes_avail(&ssl_) > 0;
    }

    Io rawWrite(const std::uint8_t* p, std::size_t n, std::size_t& wrote) {
        if (tls_) {
            int r = 0;
            {
                const std::lock_guard<std::mutex> lock(tlsLock());
                r = mbedtls_ssl_write(&ssl_, p, n);
            }
            if (r >= 0) {
                wrote = static_cast<std::size_t>(r);
                return Io::Done;
            }
            if (r == MBEDTLS_ERR_SSL_WANT_WRITE) return Io::WantWrite;
            if (r == MBEDTLS_ERR_SSL_WANT_READ) return Io::WantRead;
            error_ = tlsError(r);
            return Io::Failed;
        }
        const auto sent = ::send(sock_, reinterpret_cast<const char*>(p), static_cast<IoLen>(n), kSendFlags);
        if (sent >= 0) {
            wrote = static_cast<std::size_t>(sent);
            return Io::Done;
        }
        if (wouldBlock(lastError())) return Io::WantWrite;
        error_ = "sending failed (error " + std::to_string(lastError()) + ")";
        return Io::Failed;
    }

    Io rawRead(std::uint8_t* p, std::size_t n, std::size_t& got) {
        if (tls_) {
            for (int guard = 0; guard < 8; ++guard) {
                int r = 0;
                {
                    const std::lock_guard<std::mutex> lock(tlsLock());
                    r = mbedtls_ssl_read(&ssl_, p, n);
                }
                if (r > 0) {
                    got = static_cast<std::size_t>(r);
                    return Io::Done;
                }
                if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF) return Io::Closed;
                if (r == MBEDTLS_ERR_SSL_WANT_READ) return Io::WantRead;
                if (r == MBEDTLS_ERR_SSL_WANT_WRITE) return Io::WantWrite;
#if defined(MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
                if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue; // TLS 1.3 tickets: not used
#endif
                error_ = tlsError(r);
                return Io::Failed;
            }
            return Io::WantRead;
        }
        const auto r = ::recv(sock_, reinterpret_cast<char*>(p), static_cast<IoLen>(n), 0);
        if (r > 0) {
            got = static_cast<std::size_t>(r);
            return Io::Done;
        }
        if (r == 0) return Io::Closed;
        if (wouldBlock(lastError())) return Io::WantRead;
        error_ = "receiving failed (error " + std::to_string(lastError()) + ")";
        return Io::Failed;
    }

    bool writeAll(std::span<const std::uint8_t> data, Clock::time_point deadline) {
        std::size_t done = 0;
        while (done < data.size() && sock_ != kNoSock) {
            std::size_t wrote = 0;
            const Io io = rawWrite(data.data() + done, data.size() - done, wrote);
            if (io == Io::Done) {
                done += wrote;
                continue;
            }
            if (io == Io::Failed || io == Io::Closed) return false;
            if (Clock::now() >= deadline) return error_ = "sending timed out", false;
            waitFor(sock_, io == Io::WantRead ? Wait::Read : Wait::Write, msLeft(deadline));
        }
        return done == data.size();
    }

    void teardown() {
        if (tls_) {
            const std::lock_guard<std::mutex> lock(tlsLock());
            if (sock_ != kNoSock) mbedtls_ssl_close_notify(&ssl_);
            mbedtls_ssl_free(&ssl_);
            tls_ = false;
        }
        if (sock_ != kNoSock) closeSock(sock_);
        sock_ = kNoSock;
    }

    TlsSetup& setup_;
    Sock sock_ = kNoSock;
    bool tls_ = false;
    mbedtls_ssl_context ssl_{};
    WsFrameReader reader_{kMaxMessage};
    bool closedByServer_ = false;
    std::string error_;
};

} // namespace

// ---------------------------------------------------------------- the transport's thread

struct WebSocketTransport::Shared {
    WebSocketOptions options;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::vector<std::uint8_t>> outgoing, incoming;
    std::string lastError;
    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> connected{false};
    std::atomic<int> reconnects{0};
};

namespace {

class Worker {
public:
    explicit Worker(WebSocketTransport::Shared& shared) : sh_(shared) {}

    void run() {
        while (!sh_.stop) {
            takeOutgoing();
            if (!conn_ && !requestPath_.empty() && !pending_.empty() && !serverClosed_ && Clock::now() >= nextAttempt_) connect();
            if (!conn_) {
                std::unique_lock<std::mutex> lock(sh_.mutex);
                sh_.wake.wait_for(lock, std::chrono::milliseconds(20), [this] { return sh_.stop || !sh_.outgoing.empty(); });
                continue;
            }
            flush();
            if (conn_ && leaving_ && pending_.empty()) {
                conn_->close();
                conn_.reset();
                sh_.connected = false;
                requestPath_.clear();
                leaving_ = false;
                continue;
            }
            if (!conn_) continue;
            std::vector<std::vector<std::uint8_t>> in;
            const bool alive = conn_->pump(kPollMs, in);
            deliver(in);
            if (!alive) lost();
        }
        // The game is gone: say goodbye if a LEAVE is still waiting.
        takeOutgoing();
        if (conn_) {
            flush();
            if (conn_) conn_->close();
        }
    }

private:
    void setError(const std::string& e) {
        const std::lock_guard<std::mutex> lock(sh_.mutex);
        sh_.lastError = e;
    }

    void takeOutgoing() {
        std::deque<std::vector<std::uint8_t>> out;
        {
            const std::lock_guard<std::mutex> lock(sh_.mutex);
            out.swap(sh_.outgoing);
        }
        for (auto& pkt : out) {
            const auto header = peekRelayHeader(pkt);
            if (!header) continue;
            if (header->type == RelayType::Create || header->type == RelayType::Join) {
                const auto p = decodeRelay(pkt);
                if (!p) continue;
                const std::string path = p->type == RelayType::Create ? std::string(kCreateRoute) : std::string(kRoomRoute) + p->code;
                if (path != requestPath_ || p->nonce != requestNonce_) {
                    // A new room: start over on its own connection.
                    conn_.reset();
                    pending_.clear();
                    requestPath_ = path;
                    requestNonce_ = p->nonce;
                    roomPath_.clear();
                    serverClosed_ = false;
                    leaving_ = false;
                    failures_ = 0;
                    nextAttempt_ = Clock::now();
                }
                // A retry of the same request: one copy waiting is enough.
                if (std::find(pending_.begin(), pending_.end(), pkt) == pending_.end()) pending_.push_back(std::move(pkt));
                continue;
            }
            if (requestPath_.empty()) continue; // no room: nowhere to send it
            if (header->type == RelayType::Leave) leaving_ = true;
            pending_.push_back(std::move(pkt));
            while (pending_.size() > kMaxPending) pending_.pop_front();
        }
    }

    void connect() {
        auto c = std::make_unique<Connection>(tls_);
        const std::string route = roomPath_.empty() ? requestPath_ : roomPath_;
        if (c->open(sh_.options, route, sh_.stop)) {
            conn_ = std::move(c);
            sh_.connected = true;
            if (!roomPath_.empty()) ++sh_.reconnects; // back into the room after a lost connection
            return;
        }
        setError(c->error());
        retryLater();
    }

    void flush() {
        while (conn_ && !pending_.empty()) {
            if (!conn_->sendFrame(WsOpcode::Binary, pending_.front())) return lost();
            pending_.pop_front();
        }
    }

    void deliver(std::vector<std::vector<std::uint8_t>>& in) {
        for (auto& data : in) {
            const auto header = peekRelayHeader(data);
            if (header && (header->type == RelayType::Created || header->type == RelayType::Joined)) {
                if (const auto p = decodeRelay(data)) {
                    roomPath_ = std::string(kRejoinRoute) + p->code; // a lost connection comes back here
                    failures_ = 0;
                }
            }
            const std::lock_guard<std::mutex> lock(sh_.mutex);
            if (sh_.incoming.size() < kMaxIncoming) sh_.incoming.push_back(std::move(data));
        }
    }

    void lost() {
        if (!conn_) return;
        sh_.connected = false;
        setError(conn_->error());
        serverClosed_ = conn_->closedByServer();
        conn_.reset();
        retryLater();
    }

    void retryLater() {
        ++failures_;
        const int backoffMs = std::min(4000, 250 << std::min(failures_, 4));
        nextAttempt_ = Clock::now() + std::chrono::milliseconds(backoffMs);
    }

    WebSocketTransport::Shared& sh_;
    TlsSetup tls_;
    std::unique_ptr<Connection> conn_;
    std::deque<std::vector<std::uint8_t>> pending_;
    std::string requestPath_; // the CREATE or JOIN this connection is for
    std::uint32_t requestNonce_ = 0;
    std::string roomPath_; // the way back into the room once the relay named it
    bool leaving_ = false;
    bool serverClosed_ = false;
    int failures_ = 0;
    Clock::time_point nextAttempt_{};
};

} // namespace

WsProbeTimes probeWebSocketRelay(const WebSocketOptions& options, const std::atomic<bool>& stop) {
    TlsSetup tls;
    Connection c(tls);
    return c.probe(options, stop);
}

WebSocketTransport::WebSocketTransport(WebSocketOptions options) : shared_(std::make_shared<Shared>()) {
    shared_->options = std::move(options);
    std::shared_ptr<Shared> shared = shared_;
    thread_ = std::thread([shared] {
        {
            Worker worker(*shared);
            worker.run();
        }
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            shared->finished = true;
        }
        shared->wake.notify_all();
    });
}

WebSocketTransport::~WebSocketTransport() {
    shared_->stop = true;
    shared_->wake.notify_all();
    // A connection may be stuck in a DNS lookup that cannot be interrupted: wait a little for the
    // goodbye, then let the thread finish on its own (it owns its state through the shared pointer).
    std::unique_lock<std::mutex> lock(shared_->mutex);
    shared_->wake.wait_for(lock, std::chrono::milliseconds(500), [this] { return shared_->finished.load(); });
    const bool done = shared_->finished;
    lock.unlock();
    if (done)
        thread_.join();
    else
        thread_.detach();
}

bool WebSocketTransport::send(const Endpoint& /*to*/, std::span<const std::uint8_t> data) {
    if (data.empty() || data.size() > kMaxDatagram) return false;
    {
        const std::lock_guard<std::mutex> lock(shared_->mutex);
        if (shared_->outgoing.size() >= kMaxPending) return false;
        shared_->outgoing.emplace_back(data.begin(), data.end());
    }
    shared_->wake.notify_one();
    return true;
}

std::optional<Datagram> WebSocketTransport::receive() {
    const std::lock_guard<std::mutex> lock(shared_->mutex);
    if (shared_->incoming.empty()) return std::nullopt;
    Datagram d;
    d.from = webSocketRelayEndpoint();
    d.data = std::move(shared_->incoming.front());
    shared_->incoming.pop_front();
    return d;
}

std::string WebSocketTransport::lastError() const {
    const std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->lastError;
}

bool WebSocketTransport::connected() const { return shared_->connected; }

int WebSocketTransport::reconnects() const { return shared_->reconnects; }

} // namespace spindle::net
