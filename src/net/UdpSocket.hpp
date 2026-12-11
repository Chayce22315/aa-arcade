#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "net/Transport.hpp"

// Non-blocking UDP over BSD sockets (Winsock on Windows), plus host name lookups that run on a worker
// thread so the game never stalls on DNS. No SDL: the relay server uses the same code.
namespace spindle::net {

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket();
    UdpSocket(UdpSocket&& o) noexcept;
    UdpSocket& operator=(UdpSocket&& o) noexcept;
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    // A client socket for this address family on an ephemeral port.
    bool open(Endpoint::Kind family);
    // A server socket bound to `local` (address and port). dualStack: an IPv6 socket that also takes
    // IPv4 (their addresses come back as plain IPv4 endpoints).
    bool bind(const Endpoint& local, bool dualStack);
    bool isOpen() const { return handle_ != kInvalid; }
    void close();

    bool sendTo(const Endpoint& to, std::span<const std::uint8_t> data);
    // The next datagram (larger than kMaxDatagram ones are dropped), if any.
    std::optional<Datagram> receiveFrom();
    // Blocks until a datagram is waiting or timeoutMs passes (the relay's loop). True = readable.
    bool wait(int timeoutMs);
    Endpoint localEndpoint() const;
    const std::string& error() const { return error_; }

private:
    static constexpr std::intptr_t kInvalid = -1;
    bool setup(int family);
    std::intptr_t handle_ = kInvalid; // SOCKET on Windows, int elsewhere
    int family_ = 0;
    std::string error_;
};

class UdpTransport final : public Transport {
public:
    explicit UdpTransport(UdpSocket socket) : socket_(std::move(socket)) {}
    bool send(const Endpoint& to, std::span<const std::uint8_t> data) override { return socket_.sendTo(to, data); }
    std::optional<Datagram> receive() override { return socket_.receiveFrom(); }
    UdpSocket& socket() { return socket_; }

private:
    UdpSocket socket_;
};

struct ResolveResult {
    bool ok = false;
    std::vector<Endpoint> endpoints; // IPv4 first
    std::string error;
};

// Blocking lookup (the relay's start-up; the game uses Resolver).
ResolveResult resolveNow(const std::string& host, std::uint16_t port);

// "host:port", "host", "[v6]:port" or "[v6]". Port 0 when none is given.
struct HostPort {
    std::string host;
    std::uint16_t port = 0;
};
std::optional<HostPort> splitHostPort(std::string_view text);
// The relay to use: the [Online] server setting, else the one built in (spindle::kBuiltInRelay), with
// port 47100 when none is given. nullopt when that text is empty or not a valid host[:port].
std::optional<HostPort> relayAddress(std::string_view setting, std::string_view builtIn);

// A lookup on a worker thread. The thread is detached and owns its own state, so dropping a Resolver
// while a slow lookup is still running never blocks.
class Resolver {
public:
    void start(const std::string& host, std::uint16_t port);
    bool pending() const;
    // The result once !pending(); an empty failed result before start().
    ResolveResult result() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace spindle::net
