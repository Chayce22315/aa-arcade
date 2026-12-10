#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "net/Transport.hpp"

// spindle's wire format (docs/ONLINE.md "Protocol"). Two layers:
//  - relay packets, between a game and the relay: make a room, join one by its code, keep alive, and
//    DATA, which the relay forwards to other players in the room;
//  - peer packets, carried inside DATA between the players themselves: the reliable lobby channel and
//    the match's input stream.
// Every decoder checks every length and value and returns nullopt for anything malformed; nothing
// from the network is trusted.
namespace spindle::net {

inline constexpr std::uint8_t kMagic0 = 'S';
inline constexpr std::uint8_t kMagic1 = 'N';
inline constexpr std::uint8_t kProtocolVersion = 1;
inline constexpr std::size_t kHeaderSize = 4; // magic, version, type
// CREATE and JOIN are padded to this size, and no reply to a request without a token is bigger, so
// the relay can never be used to amplify traffic towards a spoofed address.
inline constexpr std::size_t kHandshakeSize = 32;
inline constexpr std::size_t kDataOverhead = kHeaderSize + 8 + 1; // header, token, recipients
inline constexpr std::size_t kMaxPayload = 480;                   // peer packet bytes inside one DATA
static_assert(kDataOverhead + kMaxPayload <= kMaxDatagram);
inline constexpr int kMaxPeers = 4;         // a room holds the host and up to three guests
inline constexpr int kWireStations = 4;     // gameplay::kMaxStations (checked where both are visible)
inline constexpr std::uint16_t kDefaultRelayPort = 47100;

// Room codes: 6 letters, no vowels (no words, rude or otherwise) and no look-alikes (no I, L/1, O/0
// confusion: I, O and U are vowels anyway). 20^6 = 64 million codes.
inline constexpr std::size_t kCodeLength = 6;
inline constexpr std::string_view kCodeAlphabet = "BCDFGHJKLMNPQRSTVWXZ";
bool validRoomCode(std::string_view code);
// Uppercases and drops spaces and dashes ("kq7-x" style typing); empty when the result is not a code.
std::string normalizeRoomCode(std::string_view text);

// ---------------------------------------------------------------- relay packets

enum class RelayType : std::uint8_t {
    Create = 1, // game -> relay: a new room, I host it
    Created,    // relay -> game: the room's code, my token and slot
    Join,       // game -> relay: let me into this room
    Joined,     // relay -> game: my token and slot
    Error,      // relay -> game: why a request failed
    Data,       // game -> relay: forward this payload to these slots
    Relayed,    // relay -> game: a payload from that slot
    Ping,       // game -> relay: still here (once a second)
    Pong,       // relay -> game: the room as it is now
    Leave,      // game -> relay: I am gone
    RoomUpdate  // relay -> game: who is in the room changed (or it closed)
};

enum class RelayError : std::uint8_t {
    None,
    NoSuchRoom,  // wrong code (or the room closed)
    RoomFull,    // four players already
    RateLimited, // too many requests from this address
    ServerFull,  // the relay is at its room limit
    BadVersion,  // a different spindle protocol
    BadToken     // not (or no longer) in a room
};

enum class RoomClose : std::uint8_t { Open, HostLeft, Expired, Shutdown };

struct RelayPacket {
    RelayType type = RelayType::Ping;
    std::uint32_t nonce = 0;           // Create, Created, Join, Joined, Error: matches a reply to its request
    std::string code;                  // Created, Join, Joined
    std::uint64_t token = 0;           // Created, Joined, Data, Ping, Leave
    std::uint8_t index = 0;            // Created, Joined: your slot; Relayed: the sender's slot
    std::uint8_t peers = 0;            // Created, Joined, Pong, RoomUpdate: one bit per occupied slot
    std::uint8_t host = 0;             // ... and the host's slot
    std::uint8_t toMask = 0;           // Data: one bit per recipient slot
    std::uint32_t stamp = 0;           // Ping, Pong: echoed back for the round-trip time
    RelayError error = RelayError::None;
    RoomClose closed = RoomClose::Open;
    std::vector<std::uint8_t> payload; // Data, Relayed
};

std::vector<std::uint8_t> encodeRelay(const RelayPacket& p);
std::optional<RelayPacket> decodeRelay(std::span<const std::uint8_t> data);

struct RelayHeader {
    std::uint8_t version = 0;
    RelayType type = RelayType::Ping;
};
// The header alone (magic checked), so the relay can tell a newer client to update.
std::optional<RelayHeader> peekRelayHeader(std::span<const std::uint8_t> data);

// ---------------------------------------------------------------- peer packets

enum class PeerType : std::uint8_t {
    Reliable = 1, // one fragment of a lobby message
    Ack,          // the reliable channel's acknowledgement alone
    Inputs,       // the match's input stream, sync and hash reports
    Ping,         // lobby round-trip time
    Pong
};

inline constexpr std::size_t kMaxFragmentData = 400;
inline constexpr std::uint32_t kMaxInputSpan = 256; // ticks of one station's input in one packet
inline constexpr int kMaxPressesPerTick = 64;       // like replays

struct ReliableFragment {
    std::uint32_t seq = 0;  // per channel, one per fragment
    bool last = false;      // the message ends with this fragment
    std::uint32_t ack = 0;  // the next sequence number the sender expects from us
    std::vector<std::uint8_t> data;
};

struct InputPress {
    std::uint16_t offset = 0; // ticks after StationInput::start
    std::uint8_t count = 0;   // presses fed into that tick (1..64)
    bool operator==(const InputPress&) const = default;
};

// One station's presses for ticks [start, start + length): ticks not listed had none.
struct StationInput {
    std::uint8_t station = 0;
    std::uint32_t start = 0;
    std::uint16_t length = 0;
    std::vector<InputPress> presses;
    bool operator==(const StationInput&) const = default;
};

struct InputsPacket {
    std::uint16_t epoch = 0;  // which match (stale packets from the last one are ignored)
    std::uint32_t tick = 0;   // the sender's simulation tick (time sync)
    std::uint32_t stamp = 0;  // the sender's clock in ms
    // For each slot: the last stamp the sender heard from that slot and how long ago (ms), so every
    // receiver can work out its round-trip time from a broadcast.
    std::array<std::uint32_t, kMaxPeers> echo{};
    std::array<std::uint16_t, kMaxPeers> echoAge{};
    // For each station: how many ticks of its input the sender has (its acknowledgement).
    std::array<std::uint32_t, kWireStations> confirmed{};
    bool hasHash = false; // the sender's state hash at a confirmed tick (desync check)
    std::uint32_t hashTick = 0;
    std::uint64_t hash = 0;
    std::uint8_t drops = 0; // how many drops the sender had applied when it hashed (hashes compare only at equal counts)
    std::vector<StationInput> stations;
    bool operator==(const InputsPacket&) const = default;
};

struct PeerPacket {
    PeerType type = PeerType::Ack;
    ReliableFragment fragment; // Reliable
    std::uint32_t ack = 0;     // Ack
    InputsPacket inputs;       // Inputs
    std::uint32_t stamp = 0;   // Ping, Pong
};

std::vector<std::uint8_t> encodePeer(const PeerPacket& p);
std::optional<PeerPacket> decodePeer(std::span<const std::uint8_t> data);
// The encoded size of a station's input (for packing a packet under kMaxPayload).
std::size_t encodedSize(const StationInput& s);
inline constexpr std::size_t kInputsFixedSize = 1 + 2 + 4 + 4 + kMaxPeers * 6 + kWireStations * 4 + 1 + 4 + 8 + 1 + 1;

} // namespace spindle::net
