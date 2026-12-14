#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Where datagrams come from and go to, and the interface every transport implements: real UDP
// (UdpTransport) or the in-memory network the tests and the self-test use (SimNetwork).
namespace spindle::net {

struct Endpoint {
    enum class Kind : std::uint8_t { None, Ipv4, Ipv6, Memory };
    Kind kind = Kind::None;
    std::array<std::uint8_t, 16> addr{}; // IPv4: the first 4 bytes; memory: a 32-bit id in the first 4
    std::uint16_t port = 0;              // host byte order

    bool valid() const { return kind != Kind::None; }
    // The same machine, whatever the port (per-address rate limits).
    bool sameHost(const Endpoint& o) const { return kind == o.kind && addr == o.addr; }
    Endpoint hostOnly() const {
        Endpoint e = *this;
        e.port = 0;
        return e;
    }
    // 127.0.0.0/8 or ::1: this machine.
    bool isLoopback() const;
    std::string toString() const;
    static Endpoint memory(std::uint32_t id);
    static Endpoint ipv4(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d, std::uint16_t port);
    bool operator==(const Endpoint&) const = default;
};

struct EndpointHash {
    std::size_t operator()(const Endpoint& e) const;
};

struct Datagram {
    Endpoint from;
    std::vector<std::uint8_t> data;
};

// The largest datagram anything in spindle sends or accepts (the relay's limit; well under any MTU).
inline constexpr std::size_t kMaxDatagram = 512;

class Transport {
public:
    virtual ~Transport() = default;
    // Fire and forget; false only when the datagram could not even be handed to the network.
    virtual bool send(const Endpoint& to, std::span<const std::uint8_t> data) = 0;
    // The next datagram waiting, if any (never blocks).
    virtual std::optional<Datagram> receive() = 0;
};

} // namespace spindle::net
