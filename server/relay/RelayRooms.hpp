#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "net/Protocol.hpp"
#include "net/Transport.hpp"

// The relay's rooms, with no sockets: datagrams in, datagrams out, time passed in by the caller. The
// spindle_relay server runs it over UDP, the tests and the self-test run it over the in-memory network
// (InProcessRelay). docs/ONLINE.md "Hosting a relay" describes the limits.
namespace spindle::relay {

inline constexpr int kCreatesPerMinute = 5;
inline constexpr int kJoinsPerMinute = 10;
inline constexpr int kPacketsPerSecond = 600;
inline constexpr std::uint64_t kRoomIdleUs = 15ull * 60 * 1'000'000; // no DATA for this long closes a room
inline constexpr std::uint64_t kPeerTimeoutUs = 10ull * 1'000'000;   // nothing from a player for this long drops them
inline constexpr int kDefaultMaxRooms = 4096;
inline constexpr std::size_t kMaxTrackedHosts = 65536; // per-address rate limit entries (bounded memory);
                                                       // loopback sources (a local tunnel) count per port
inline constexpr std::uint64_t kHostForgetUs = 120ull * 1'000'000;

struct RelayLimits {
    int createsPerMinute = kCreatesPerMinute;
    int joinsPerMinute = kJoinsPerMinute;
    int packetsPerSecond = kPacketsPerSecond;
    std::uint64_t roomIdleUs = kRoomIdleUs;
    std::uint64_t peerTimeoutUs = kPeerTimeoutUs;
    int maxRooms = kDefaultMaxRooms;
    std::size_t maxTrackedHosts = kMaxTrackedHosts;
};

struct Outgoing {
    net::Endpoint to;
    std::vector<std::uint8_t> data;
};

// Counts only: the relay never logs addresses, codes or payloads.
struct RelayStats {
    std::uint64_t packetsIn = 0, malformed = 0, rateLimited = 0, forwarded = 0, bytesForwarded = 0;
    std::uint64_t roomsCreated = 0, roomsClosed = 0, joins = 0, refusedJoins = 0, timeouts = 0;
};

class RelayRooms {
public:
    // Random 64-bit values for room codes and tokens (the server uses the OS's generator).
    using Random = std::function<std::uint64_t()>;
    explicit RelayRooms(Random random, RelayLimits limits = {});

    void receive(const net::Endpoint& from, std::span<const std::uint8_t> data, std::uint64_t nowUs, std::vector<Outgoing>& out);
    // Drops silent players and idle rooms, forgets quiet addresses. Call a few times a second.
    void tick(std::uint64_t nowUs, std::vector<Outgoing>& out);
    // Tells every player the relay is going away.
    void shutdown(std::vector<Outgoing>& out);

    std::size_t roomCount() const { return rooms_.size(); }
    std::size_t peerCount() const { return tokens_.size(); }
    std::size_t trackedHosts() const { return hosts_.size(); }
    const RelayStats& stats() const { return stats_; }

private:
    struct Peer {
        bool used = false;
        net::Endpoint addr;
        std::uint64_t token = 0;
        std::uint64_t lastSeenUs = 0;
        std::uint32_t joinNonce = 0; // a repeated JOIN/CREATE (lost reply) gets the same answer
    };
    struct Room {
        std::string code;
        std::array<Peer, net::kMaxPeers> peers{};
        int host = 0;
        std::uint64_t lastDataUs = 0;
    };
    struct Bucket {
        std::uint64_t credit = 0; // microseconds of allowance
        std::uint64_t lastUs = 0;
        bool primed = false; // starts full
        bool take(std::uint64_t nowUs, std::uint64_t cost, std::uint64_t cap);
    };
    struct HostState {
        Bucket packets, creates, joins;
        std::uint64_t lastSeenUs = 0;
    };
    struct Slot {
        std::string code;
        int index = 0;
    };

    HostState* host(const net::Endpoint& from, std::uint64_t nowUs);
    void reply(std::vector<Outgoing>& out, const net::Endpoint& to, const net::RelayPacket& p);
    void error(std::vector<Outgoing>& out, const net::Endpoint& to, std::uint32_t nonce, net::RelayError e);
    void handshake(const net::Endpoint& from, const net::RelayPacket& p, HostState& h, std::uint64_t nowUs, std::vector<Outgoing>& out);
    void withToken(const net::Endpoint& from, const net::RelayPacket& p, std::uint64_t nowUs, std::vector<Outgoing>& out);
    void sendJoined(std::vector<Outgoing>& out, const Room& room, int index, net::RelayType type, std::uint32_t nonce);
    std::uint8_t peerMask(const Room& room) const;
    void broadcastUpdate(std::vector<Outgoing>& out, const Room& room, net::RoomClose closed, int except);
    // Removes a player; closes the room (and tells the rest) when it was the host or the last one.
    void removePeer(Room& room, int index, net::RoomClose hostReason, std::vector<Outgoing>& out);
    void closeRoom(const std::string& code, net::RoomClose why, std::vector<Outgoing>& out);
    std::string newCode();
    std::uint64_t newToken();

    Random random_;
    RelayLimits limits_;
    std::unordered_map<std::string, Room> rooms_;
    std::unordered_map<std::uint64_t, Slot> tokens_;
    std::unordered_map<net::Endpoint, HostState, net::EndpointHash> hosts_;
    RelayStats stats_{};
};

} // namespace spindle::relay
