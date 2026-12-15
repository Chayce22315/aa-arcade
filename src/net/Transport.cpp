#include "net/Transport.hpp"

#include <format>

namespace spindle::net {

std::string Endpoint::toString() const {
    switch (kind) {
    case Kind::None: return "none";
    case Kind::Ipv4: return std::format("{}.{}.{}.{}:{}", addr[0], addr[1], addr[2], addr[3], port);
    case Kind::Ipv6: {
        std::string s = "[";
        for (int i = 0; i < 8; ++i)
            s += std::format("{}{:x}", i ? ":" : "", (static_cast<unsigned>(addr[static_cast<std::size_t>(2 * i)]) << 8) | addr[static_cast<std::size_t>(2 * i + 1)]);
        return s + std::format("]:{}", port);
    }
    case Kind::Memory: {
        const std::uint32_t id = static_cast<std::uint32_t>(addr[0]) | (static_cast<std::uint32_t>(addr[1]) << 8) |
                                 (static_cast<std::uint32_t>(addr[2]) << 16) | (static_cast<std::uint32_t>(addr[3]) << 24);
        return std::format("mem:{}", id);
    }
    }
    return "none";
}

bool Endpoint::isLoopback() const {
    if (kind == Kind::Ipv4) return addr[0] == 127;
    if (kind != Kind::Ipv6) return false;
    for (std::size_t i = 0; i < 15; ++i)
        if (addr[i] != 0) return false;
    return addr[15] == 1;
}

Endpoint Endpoint::memory(std::uint32_t id) {
    Endpoint e;
    e.kind = Kind::Memory;
    for (int i = 0; i < 4; ++i) e.addr[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(id >> (8 * i));
    return e;
}

Endpoint Endpoint::ipv4(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d, std::uint16_t port) {
    Endpoint e;
    e.kind = Kind::Ipv4;
    e.addr[0] = a;
    e.addr[1] = b;
    e.addr[2] = c;
    e.addr[3] = d;
    e.port = port;
    return e;
}

std::size_t EndpointHash::operator()(const Endpoint& e) const {
    std::uint64_t h = 0xCBF29CE484222325ULL ^ static_cast<std::uint64_t>(e.kind);
    for (std::uint8_t b : e.addr) {
        h ^= b;
        h *= 0x100000001B3ULL;
    }
    h ^= e.port;
    h *= 0x100000001B3ULL;
    return static_cast<std::size_t>(h ^ (h >> 32));
}

} // namespace spindle::net
