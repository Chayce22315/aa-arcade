#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "gameplay/Match.hpp"
#include "gameplay/Modes.hpp"
#include "net/Protocol.hpp"

// The lobby's messages (over the reliable channel, host <-> guests) and the room's line-up. The host
// owns the line-up and rebroadcasts it whenever it changes; guests only ask (ready, name, vote).
namespace spindle::net {

// 8 characters, A-Z and 0-9: fits above the narrowest lane at the HUD's name size, and the initials
// wheel (A-Z, 0-9) can enter it on a cabinet with no keyboard.
inline constexpr std::size_t kMaxNameLength = 8;
inline constexpr std::size_t kMaxBuildLength = 128;
inline constexpr std::size_t kMaxSetupText = 8 * 1024; // the match setup (a replay without presses)
inline constexpr std::size_t kMaxPackText = 48 * 1024; // a custom level pack, when the host plays one
inline constexpr std::size_t kMaxDropPresses = 4096;
inline constexpr std::uint8_t kNoSlot = 0xFF;

// Uppercased, A-Z and 0-9 only, at most kMaxNameLength; "P1".."P4" (by station) when nothing is left.
std::string sanitizeName(std::string_view raw, int station);
bool validName(std::string_view name);

enum class Emote : std::uint8_t { Hello, GoodGame, Wow, Oops };
inline constexpr int kEmoteCount = 4;

enum class SeatKind : std::uint8_t { Empty, Human, Cpu };

struct Seat {
    SeatKind kind = SeatKind::Empty;
    std::uint8_t slot = kNoSlot; // the relay slot of the device playing it (a CPU's is the host's)
    std::string name;
    bool ready = false;          // CPUs are always ready
    std::int8_t vote = -1;       // a gameplay::ModeId, -1 = none yet
    std::uint8_t level = 0;      // a CPU's skill, 0 for humans (the host's choice; the UI gives it meaning)
    bool operator==(const Seat&) const = default;
};

struct Roster {
    std::array<Seat, kWireStations> seats{};
    bool matchRunning = false;
    std::uint8_t watchers = 0; // a bit per relay slot whose device watches (no seat, no input)
    bool operator==(const Roster&) const = default;

    int watching() const; // how many devices watch

    int occupied() const;
    int humans() const;
    // The station a device's player sits at.
    std::optional<int> stationOf(std::uint8_t slot) const;
    std::optional<int> firstFree() const;
    // Every human is ready (and there are at least two players).
    bool allReady() const;
};

// Everything a device needs to build the same match as the host.
struct MatchSetup {
    std::string build;
    gameplay::ModeId mode = gameplay::ModeId::Battle;
    gameplay::MatchConfig config;
    std::vector<gameplay::ParticipantSpec> participants;
};
// The match setup as text, in the replay format (a replay header with no presses).
std::string encodeSetup(const MatchSetup& setup);
std::optional<MatchSetup> decodeSetup(std::string_view text, std::string* error = nullptr);

struct StartInfo {
    std::uint16_t epoch = 0;                    // numbers this match, so stale input from the last one is ignored
    std::string setup;                          // encodeSetup()
    std::array<std::uint8_t, kWireStations> owners{kNoSlot, kNoSlot, kNoSlot, kNoSlot}; // relay slot per station
    std::string pack;                           // the host's level pack text, empty for the built-in levels
    bool operator==(const StartInfo&) const = default;
};

struct DropPress {
    std::uint32_t tick = 0;
    std::uint8_t count = 0;
    bool operator==(const DropPress&) const = default;
};

// Station `station` leaves the match at tick `endTick`: it forfeits there and has no input after it.
// Carries its presses from `base` (the least any player had of them) so everyone can finish its input.
struct DropInfo {
    std::uint8_t station = 0;
    std::uint32_t endTick = 0;
    std::uint32_t base = 0;
    std::vector<DropPress> presses;
    bool operator==(const DropInfo&) const = default;
};

enum class RefuseReason : std::uint8_t { BuildMismatch, RoomFull, MatchRunning };

enum class LobbyType : std::uint8_t {
    Hello = 1,  // guest -> host: my build and name
    Welcome,    // host -> guest: your station
    Refuse,     // host -> guest: you cannot play here (then the guest leaves)
    RosterSync, // host -> all: the line-up
    Ready,      // guest -> host
    Name,       // guest -> host
    Vote,       // guest -> host
    Start,      // host -> all: the match starts
    EmoteSent,  // anyone -> host -> all
    Leave,      // guest -> host: I am going (the relay also says so)
    Drop,       // host -> all: a station leaves the match at a tick
    BackToLobby,// host -> all: the match is over, back to the line-up
    Watch       // guest -> host: my build and name, and I only watch (Welcome's station is then kNoSlot)
};

struct LobbyMessage {
    LobbyType type = LobbyType::Hello;
    std::string build;               // Hello, Watch
    std::string name;                // Hello, Name, Watch
    std::uint8_t station = 0;        // Welcome (kNoSlot: you watch), EmoteSent
    RefuseReason refuse = RefuseReason::RoomFull;
    Roster roster;                   // RosterSync
    bool ready = false;              // Ready
    std::int8_t vote = -1;           // Vote
    StartInfo start;                 // Start
    Emote emote = Emote::Hello;      // EmoteSent
    DropInfo drop;                   // Drop
    std::uint16_t epoch = 0;         // BackToLobby
};

std::vector<std::uint8_t> encodeLobby(const LobbyMessage& m);
std::optional<LobbyMessage> decodeLobby(std::span<const std::uint8_t> data);

} // namespace spindle::net
