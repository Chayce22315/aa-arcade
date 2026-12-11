#include "net/UdpSocket.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601 // WSAPoll needs Vista or later
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "net/Protocol.hpp"

namespace spindle::net {
namespace {

#if defined(_WIN32)
using Native = SOCKET;
using IoLen = int;
struct WinsockInit {
    bool ok = false;
    WinsockInit() {
        WSADATA data;
        ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~WinsockInit() {
        if (ok) WSACleanup();
    }
};
bool winsock() {
    static WinsockInit init;
    return init.ok;
}
int lastError() { return WSAGetLastError(); }
bool wouldBlock(int e) { return e == WSAEWOULDBLOCK; }
#else
using Native = int;
using IoLen = std::size_t;
int lastError() { return errno; }
bool wouldBlock(int e) { return e == EAGAIN || e == EWOULDBLOCK; }
#endif

Native native(std::intptr_t h) { return static_cast<Native>(h); }

std::string describe(const char* what, int code) {
#if defined(_WIN32)
    return std::string(what) + " failed (winsock error " + std::to_string(code) + ")";
#else
    return std::string(what) + " failed: " + std::strerror(code);
#endif
}

// Endpoint -> sockaddr for a socket of `family` (an IPv4 endpoint on an IPv6 socket becomes ::ffff:a.b.c.d).
socklen_t toSockaddr(const Endpoint& e, int family, sockaddr_storage& out) {
    std::memset(&out, 0, sizeof out);
    if (family == AF_INET) {
        if (e.kind != Endpoint::Kind::Ipv4) return 0;
        auto* a = reinterpret_cast<sockaddr_in*>(&out);
        a->sin_family = AF_INET;
        a->sin_port = htons(e.port);
        std::memcpy(&a->sin_addr, e.addr.data(), 4);
        return sizeof(sockaddr_in);
    }
    auto* a = reinterpret_cast<sockaddr_in6*>(&out);
    a->sin6_family = AF_INET6;
    a->sin6_port = htons(e.port);
    if (e.kind == Endpoint::Kind::Ipv6) {
        std::memcpy(&a->sin6_addr, e.addr.data(), 16);
    } else if (e.kind == Endpoint::Kind::Ipv4) {
        std::array<std::uint8_t, 16> mapped{};
        mapped[10] = 0xFF;
        mapped[11] = 0xFF;
        std::memcpy(mapped.data() + 12, e.addr.data(), 4);
        std::memcpy(&a->sin6_addr, mapped.data(), 16);
    } else {
        return 0;
    }
    return sizeof(sockaddr_in6);
}

Endpoint fromSockaddr(const sockaddr_storage& s) {
    Endpoint e;
    if (s.ss_family == AF_INET) {
        const auto* a = reinterpret_cast<const sockaddr_in*>(&s);
        e.kind = Endpoint::Kind::Ipv4;
        std::memcpy(e.addr.data(), &a->sin_addr, 4);
        e.port = ntohs(a->sin_port);
    } else if (s.ss_family == AF_INET6) {
        const auto* a = reinterpret_cast<const sockaddr_in6*>(&s);
        std::array<std::uint8_t, 16> raw{};
        std::memcpy(raw.data(), &a->sin6_addr, 16);
        const bool mapped = std::all_of(raw.begin(), raw.begin() + 10, [](std::uint8_t b) { return b == 0; }) && raw[10] == 0xFF && raw[11] == 0xFF;
        if (mapped) {
            e.kind = Endpoint::Kind::Ipv4;
            std::memcpy(e.addr.data(), raw.data() + 12, 4);
        } else {
            e.kind = Endpoint::Kind::Ipv6;
            e.addr = raw;
        }
        e.port = ntohs(a->sin6_port);
    }
    return e;
}

} // namespace

UdpSocket::~UdpSocket() { close(); }

UdpSocket::UdpSocket(UdpSocket&& o) noexcept : handle_(o.handle_), family_(o.family_), error_(std::move(o.error_)) { o.handle_ = kInvalid; }

UdpSocket& UdpSocket::operator=(UdpSocket&& o) noexcept {
    if (this != &o) {
        close();
        handle_ = o.handle_;
        family_ = o.family_;
        error_ = std::move(o.error_);
        o.handle_ = kInvalid;
    }
    return *this;
}

void UdpSocket::close() {
    if (handle_ == kInvalid) return;
#if defined(_WIN32)
    closesocket(native(handle_));
#else
    ::close(native(handle_));
#endif
    handle_ = kInvalid;
}

bool UdpSocket::setup(int family) {
    close();
#if defined(_WIN32)
    if (!winsock()) {
        error_ = "winsock could not start";
        return false;
    }
#endif
    const Native s = ::socket(family, SOCK_DGRAM, IPPROTO_UDP);
#if defined(_WIN32)
    if (s == INVALID_SOCKET) {
#else
    if (s < 0) {
#endif
        error_ = describe("socket", lastError());
        return false;
    }
    handle_ = static_cast<std::intptr_t>(s);
    family_ = family;
#if defined(_WIN32)
    u_long on = 1;
    ioctlsocket(s, static_cast<long>(FIONBIO), &on); // the macro is unsigned, the parameter signed
    // Without this a port-unreachable reply to an earlier send fails the next recvfrom.
    constexpr DWORD kSioUdpConnReset = 0x9800000Cu; // SIO_UDP_CONNRESET: _WSAIOW(IOC_VENDOR, 12)
    BOOL reset = FALSE;
    DWORD bytes = 0;
    WSAIoctl(s, kSioUdpConnReset, &reset, sizeof reset, nullptr, 0, &bytes, nullptr, nullptr);
#else
    const int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
    return true;
}

bool UdpSocket::open(Endpoint::Kind family) {
    if (family != Endpoint::Kind::Ipv4 && family != Endpoint::Kind::Ipv6) {
        error_ = "not an IP address family";
        return false;
    }
    return setup(family == Endpoint::Kind::Ipv4 ? AF_INET : AF_INET6);
}

bool UdpSocket::bind(const Endpoint& local, bool dualStack) {
    const int family = local.kind == Endpoint::Kind::Ipv4 && !dualStack ? AF_INET : AF_INET6;
    if (!setup(family)) return false;
    if (family == AF_INET6) {
        int v6only = dualStack ? 0 : 1;
        setsockopt(native(handle_), IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6only), sizeof v6only);
    }
    sockaddr_storage addr;
    Endpoint where = local;
    if (dualStack && local.kind == Endpoint::Kind::Ipv4 && std::all_of(local.addr.begin(), local.addr.begin() + 4, [](std::uint8_t b) { return b == 0; })) {
        where.kind = Endpoint::Kind::Ipv6; // 0.0.0.0 dual-stack = ::
        where.addr = {};
    }
    const socklen_t len = toSockaddr(where, family, addr);
    if (len == 0 || ::bind(native(handle_), reinterpret_cast<const sockaddr*>(&addr), len) != 0) {
        error_ = describe("bind", lastError());
        close();
        return false;
    }
    return true;
}

bool UdpSocket::sendTo(const Endpoint& to, std::span<const std::uint8_t> data) {
    if (handle_ == kInvalid || data.size() > kMaxDatagram) return false;
    sockaddr_storage addr;
    const socklen_t len = toSockaddr(to, family_, addr);
    if (len == 0) return false;
    const auto sent = ::sendto(native(handle_), reinterpret_cast<const char*>(data.data()), static_cast<IoLen>(data.size()), 0,
                               reinterpret_cast<const sockaddr*>(&addr), len);
    return sent >= 0 && static_cast<std::size_t>(sent) == data.size();
}

std::optional<Datagram> UdpSocket::receiveFrom() {
    if (handle_ == kInvalid) return std::nullopt;
    std::array<std::uint8_t, 2048> buf;
    for (int guard = 0; guard < 64; ++guard) {
        sockaddr_storage from;
        socklen_t fromLen = sizeof from;
        const auto n = ::recvfrom(native(handle_), reinterpret_cast<char*>(buf.data()), static_cast<IoLen>(buf.size()), 0,
                                  reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n < 0) {
            const int e = lastError();
#if defined(_WIN32)
            if (e == WSAECONNRESET || e == WSAEMSGSIZE) continue; // a stale ICMP reply or an oversized datagram
#endif
            if (!wouldBlock(e)) error_ = describe("recvfrom", e);
            return std::nullopt;
        }
        if (static_cast<std::size_t>(n) > kMaxDatagram) continue; // never ours
        Datagram d;
        d.from = fromSockaddr(from);
        d.data.assign(buf.begin(), buf.begin() + n);
        return d;
    }
    return std::nullopt;
}

bool UdpSocket::wait(int timeoutMs) {
    if (handle_ == kInvalid) return false;
#if defined(_WIN32)
    WSAPOLLFD p{};
    p.fd = native(handle_);
    p.events = POLLRDNORM;
    return WSAPoll(&p, 1, timeoutMs) > 0;
#else
    pollfd p{};
    p.fd = native(handle_);
    p.events = POLLIN;
    return ::poll(&p, 1, timeoutMs) > 0;
#endif
}

Endpoint UdpSocket::localEndpoint() const {
    if (handle_ == kInvalid) return {};
    sockaddr_storage addr;
    socklen_t len = sizeof addr;
    if (getsockname(native(handle_), reinterpret_cast<sockaddr*>(&addr), &len) != 0) return {};
    return fromSockaddr(addr);
}

ResolveResult resolveNow(const std::string& host, std::uint16_t port) {
    ResolveResult r;
#if defined(_WIN32)
    if (!winsock()) {
        r.error = "winsock could not start";
        return r;
    }
#endif
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* list = nullptr;
    const std::string service = std::to_string(port);
    const int rc = getaddrinfo(host.c_str(), service.c_str(), &hints, &list);
    if (rc != 0 || !list) {
#if defined(_WIN32)
        r.error = "could not look up " + host + " (error " + std::to_string(rc) + ")";
#else
        r.error = "could not look up " + host + ": " + gai_strerror(rc);
#endif
        return r;
    }
    std::vector<Endpoint> v4, v6;
    for (addrinfo* a = list; a; a = a->ai_next) {
        if (!a->ai_addr || a->ai_addrlen > sizeof(sockaddr_storage)) continue;
        sockaddr_storage s{};
        std::memcpy(&s, a->ai_addr, a->ai_addrlen);
        const Endpoint e = fromSockaddr(s);
        auto& bucket = e.kind == Endpoint::Kind::Ipv4 ? v4 : v6;
        if (e.valid() && std::find(bucket.begin(), bucket.end(), e) == bucket.end()) bucket.push_back(e);
    }
    freeaddrinfo(list);
    r.endpoints = v4;
    r.endpoints.insert(r.endpoints.end(), v6.begin(), v6.end());
    r.ok = !r.endpoints.empty();
    if (!r.ok) r.error = "no address for " + host;
    return r;
}

std::optional<HostPort> splitHostPort(std::string_view text) {
    HostPort hp;
    std::string_view portText;
    if (!text.empty() && text.front() == '[') {
        const std::size_t close = text.find(']');
        if (close == std::string_view::npos || close == 1) return std::nullopt;
        hp.host = std::string(text.substr(1, close - 1));
        const std::string_view rest = text.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':') return std::nullopt;
            portText = rest.substr(1);
            if (portText.empty()) return std::nullopt;
        }
    } else {
        const std::size_t colon = text.rfind(':');
        if (colon != std::string_view::npos && text.find(':') != colon) return std::nullopt; // a bare IPv6 needs brackets
        hp.host = std::string(text.substr(0, colon));
        if (colon != std::string_view::npos) {
            portText = text.substr(colon + 1);
            if (portText.empty()) return std::nullopt;
        }
    }
    if (hp.host.empty() || hp.host.size() > 253) return std::nullopt;
    for (char c : hp.host)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':' || c == '_'))
            return std::nullopt;
    if (!portText.empty()) {
        unsigned value = 0;
        const auto [p, ec] = std::from_chars(portText.data(), portText.data() + portText.size(), value);
        if (ec != std::errc{} || p != portText.data() + portText.size() || value == 0 || value > 65535) return std::nullopt;
        hp.port = static_cast<std::uint16_t>(value);
    }
    return hp;
}

std::optional<HostPort> relayAddress(std::string_view setting, std::string_view builtIn) {
    const std::string_view text = setting.empty() ? builtIn : setting;
    if (text.empty()) return std::nullopt;
    auto hp = splitHostPort(text);
    if (hp && hp->port == 0) hp->port = kDefaultRelayPort;
    return hp;
}

struct Resolver::State {
    mutable std::mutex mutex;
    bool done = false;
    ResolveResult result;
};

void Resolver::start(const std::string& host, std::uint16_t port) {
    auto state = std::make_shared<State>();
    state_ = state;
    std::thread([state, host, port] {
        ResolveResult r = resolveNow(host, port);
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->result = std::move(r);
        state->done = true;
    }).detach();
}

bool Resolver::pending() const {
    if (!state_) return false;
    const std::lock_guard<std::mutex> lock(state_->mutex);
    return !state_->done;
}

ResolveResult Resolver::result() const {
    if (!state_) return {};
    const std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->done ? state_->result : ResolveResult{};
}

} // namespace spindle::net
